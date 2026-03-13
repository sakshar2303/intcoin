// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <mining/miner.h>

#include <consensus/params.h>
#include <pow/pow.h>
#include <storage/chainstate.h>

#include <chrono>

namespace mining {

// ============================================================================
// Miner
// ============================================================================

Miner::Miner(
    storage::ChainStateManager& chainman,
    const Consensus::Params& params,
    IProofOfWork& pow,
    const MinerConfig& config)
    : m_chainman{chainman}
    , m_params{params}
    , m_pow{pow}
    , m_config{config}
{
    m_stats.nStartTime = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

Miner::~Miner()
{
    Stop();
}

bool Miner::Start()
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (m_mining) {
        return true;  // Already mining
    }

    if (m_config.coinbaseScript.empty()) {
        return false;  // No coinbase script set
    }

    m_shutdown = false;
    m_mining = true;

    // Create initial template
    UpdateTemplate();

    // Start mining threads
    m_threads.clear();
    for (int i = 0; i < m_config.nThreads; ++i) {
        m_threads.emplace_back(&Miner::MiningThread, this, i);
    }

    return true;
}

void Miner::Stop()
{
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (!m_mining) {
            return;
        }
        m_shutdown = true;
        m_mining = false;
    }

    // Wait for threads to finish
    for (auto& thread : m_threads) {
        if (thread.joinable()) {
            thread.join();
        }
    }
    m_threads.clear();
}

void Miner::MiningThread(int threadId)
{
    uint32_t startNonce = static_cast<uint32_t>(threadId) * m_config.nNonceRange;

    while (!m_shutdown) {
        std::shared_ptr<BlockTemplate> tmpl;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            tmpl = m_currentTemplate;
        }

        if (!tmpl) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            continue;
        }

        // Copy the block header for this thread
        CBlockHeader header = tmpl->block;

        // Try to find a valid nonce
        uint32_t endNonce = startNonce + m_config.nNonceRange;
        bool found = false;

        for (uint32_t nonce = startNonce; nonce < endNonce && !m_shutdown; ++nonce) {
            header.nNonce = nonce;

            m_stats.nHashesComputed++;

            if (m_pow.CheckProof(header)) {
                // Found a valid block!
                found = true;

                CBlock block = tmpl->block;
                block.nNonce = nonce;

                m_stats.nBlocksFound++;

                // Notify callback
                if (m_onBlockFound) {
                    m_onBlockFound(block);
                }

                // Submit block
                if (SubmitBlock(block)) {
                    m_stats.nBlocksAccepted++;
                }
                m_stats.nBlocksSubmitted++;

                // Refresh template after finding a block
                {
                    std::lock_guard<std::mutex> lock(m_mutex);
                    UpdateTemplate();
                }

                break;
            }
        }

        if (!found) {
            // Move to next nonce range
            startNonce = endNonce;
            if (startNonce >= 0xFFFFFFFF - m_config.nNonceRange) {
                // Wrapped around, need new template (time/extranonce change)
                std::lock_guard<std::mutex> lock(m_mutex);
                UpdateTemplate();
                startNonce = static_cast<uint32_t>(threadId) * m_config.nNonceRange;
            }
        }

        UpdateHashRate();
    }
}

MiningResult Miner::MineBlock(uint64_t maxAttempts)
{
    MiningResult result;

    // Create template
    BlockTemplateGenerator generator(m_chainman, m_params);
    auto tmpl = generator.CreateSimpleTemplate(m_config.coinbaseScript);

    if (!tmpl || !tmpl->IsValid()) {
        result.strError = "Failed to create block template";
        return result;
    }

    auto startTime = std::chrono::steady_clock::now();

    // Try to find valid nonce
    CBlockHeader header = tmpl->block;
    uint64_t attempts = 0;
    bool found = false;

    for (uint64_t nonce = 0; nonce < 0xFFFFFFFFFFFFFFFFULL; ++nonce) {
        if (maxAttempts > 0 && attempts >= maxAttempts) {
            break;
        }

        header.nNonce = nonce;
        attempts++;
        result.nHashesComputed++;

        if (m_pow.CheckProof(header)) {
            found = true;
            tmpl->block.nNonce = nonce;
            break;
        }
    }

    auto endTime = std::chrono::steady_clock::now();
    result.nElapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
        endTime - startTime).count();

    if (found) {
        result.fSuccess = true;
        result.block = tmpl->block;
    } else {
        result.strError = "No valid nonce found within attempt limit";
    }

    return result;
}

std::vector<uint256> Miner::GenerateBlocks(int nBlocks)
{
    std::vector<uint256> hashes;
    hashes.reserve(nBlocks);

    for (int i = 0; i < nBlocks; ++i) {
        auto result = MineBlock(0);  // Unlimited attempts

        if (!result.IsSuccess()) {
            break;
        }

        if (SubmitBlock(result.block)) {
            hashes.push_back(result.block.GetHash());
        }
    }

    return hashes;
}

MiningStats Miner::GetStats() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_stats;
}

void Miner::ResetStats()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_stats.Reset();
    m_stats.nStartTime = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

void Miner::SetBlockFoundCallback(BlockFoundCallback callback)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_onBlockFound = std::move(callback);
}

std::shared_ptr<BlockTemplate> Miner::GetCurrentTemplate() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_currentTemplate;
}

void Miner::RefreshTemplate()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    UpdateTemplate();
}

void Miner::SetConfig(const MinerConfig& config)
{
    bool wasRunning = m_mining;
    if (wasRunning) {
        Stop();
    }

    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_config = config;
    }

    if (wasRunning) {
        Start();
    }
}

void Miner::SetThreadCount(int nThreads)
{
    MinerConfig newConfig = m_config;
    newConfig.nThreads = nThreads;
    SetConfig(newConfig);
}

void Miner::UpdateTemplate()
{
    BlockTemplateGenerator generator(m_chainman, m_params);

    BlockTemplateOptions options;
    options.coinbaseOutputScript = m_config.coinbaseScript;
    options.coinbaseMessage = m_config.coinbaseMessage;

    m_currentTemplate = generator.CreateNewBlockTemplate(options);
}

bool Miner::SubmitBlock(const CBlock& block)
{
    // Accept the block into the chain
    auto pblock = std::make_shared<const CBlock>(block);
    return m_chainman.AcceptBlock(pblock);
}

void Miner::UpdateHashRate()
{
    static auto lastUpdate = std::chrono::steady_clock::now();
    static uint64_t lastHashes = 0;

    auto now = std::chrono::steady_clock::now();
    auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(
        now - lastUpdate).count();

    if (elapsed >= 5) {  // Update every 5 seconds
        uint64_t currentHashes = m_stats.nHashesComputed;
        uint64_t deltaHashes = currentHashes - lastHashes;

        m_stats.dHashRate = static_cast<double>(deltaHashes) / elapsed;

        lastUpdate = now;
        lastHashes = currentHashes;
    }
}

// ============================================================================
// Factory Function
// ============================================================================

std::unique_ptr<Miner> CreateMiner(
    storage::ChainStateManager& chainman,
    const Consensus::Params& params,
    const CScript& coinbaseScript)
{
    MinerConfig config;
    config.coinbaseScript = coinbaseScript;
    config.nThreads = 1;

    return std::make_unique<Miner>(chainman, params, GetPoW(), config);
}

} // namespace mining
