// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <mining/block_template.h>
#include <mining/coinbase.h>

#include <consensus/deployment.h>
#include <consensus/params.h>
#include <consensus/validation.h>
#include <crypto/interface/hash.h>
#include <mempool/mempool.h>
#include <pow/difficulty.h>
#include <storage/chainstate.h>
#include <util/serialize.h>

#include <algorithm>
#include <chrono>
#include <functional>
#include <limits>
#include <numeric>

namespace mining {

// ============================================================================
// BlockTemplate
// ============================================================================

CAmount BlockTemplate::GetSubsidy(const Consensus::Params& params) const
{
    return params.GetBlockSubsidy(nHeight);
}

CAmount BlockTemplate::GetBlockReward(const Consensus::Params& params) const
{
    return GetSubsidy(params) + nTotalFees;
}

bool BlockTemplate::UpdateCoinbase(const CScript& outputScript,
                                   const std::vector<uint8_t>& extraNonce)
{
    if (block.vtx.empty()) {
        return false;
    }

    // Get the current coinbase transaction
    CMutableTransaction coinbase(*block.vtx[0]);

    // Update the output script
    if (!coinbase.vout.empty()) {
        coinbase.vout[0].scriptPubKey = outputScript;
    }

    // Update extra nonce in scriptSig if provided
    if (!extraNonce.empty() && !coinbase.vin.empty()) {
        // Rebuild scriptSig with new extra nonce
        CScript newScript;
        newScript = HeightScript(nHeight);
        newScript << extraNonce;
        coinbase.vin[0].scriptSig = newScript;
    }

    // Replace coinbase transaction
    block.vtx[0] = MakeTransactionRef(coinbase);

    // Update merkle root
    UpdateMerkleRoot();

    return true;
}

void BlockTemplate::UpdateMerkleRoot()
{
    block.hashMerkleRoot = ::BlockMerkleRoot(block);
}

void BlockTemplate::UpdateTime(int64_t currentTime)
{
    // Block time must be greater than median time past
    int64_t minTime = nMedianTimePast + 1;
    int64_t selectedTime = std::max(currentTime, minTime);

    // SECURITY: Validate bounds before casting to uint32_t
    // Prevent underflow (negative time) and overflow (> UINT32_MAX)
    if (selectedTime < 0) {
        selectedTime = 0;
    }
    if (selectedTime > static_cast<int64_t>(std::numeric_limits<uint32_t>::max())) {
        selectedTime = std::numeric_limits<uint32_t>::max();
    }

    block.nTime = static_cast<uint32_t>(selectedTime);
}

bool BlockTemplate::IsValid() const
{
    // Basic validity checks
    if (block.vtx.empty()) {
        return false;
    }

    if (!block.vtx[0]->IsCoinBase()) {
        return false;
    }

    if (block.hashPrevBlock.IsNull() && nHeight > 0) {
        return false;
    }

    return true;
}

size_t BlockTemplate::GetBlockWeight() const
{
    // Header weight (80 bytes * 4 = 320 WU)
    size_t weight = 80 * WITNESS_SCALE_FACTOR;

    // Transaction count weight (varint, typically 1-3 bytes)
    size_t txCount = block.vtx.size();
    if (txCount < 253) {
        weight += 1 * WITNESS_SCALE_FACTOR;
    } else if (txCount < 65536) {
        weight += 3 * WITNESS_SCALE_FACTOR;
    } else {
        weight += 5 * WITNESS_SCALE_FACTOR;
    }

    // Add transaction weights
    weight += nTotalWeight;

    return weight;
}

// ============================================================================
// TipChangeNotifier
// ============================================================================

void TipChangeNotifier::NotifyTipChanged(const uint256& newTip)
{
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_currentTip = newTip;
    }
    m_cv.notify_all();
}

bool TipChangeNotifier::WaitForTipChange(const uint256& currentTip, int64_t timeout_ms)
{
    std::unique_lock<std::mutex> lock(m_mutex);

    if (timeout_ms <= 0) {
        // Wait indefinitely
        m_cv.wait(lock, [this, &currentTip]() {
            return m_interrupted.load() || m_currentTip != currentTip;
        });
    } else {
        // Wait with timeout
        auto timeout = std::chrono::milliseconds(timeout_ms);
        m_cv.wait_for(lock, timeout, [this, &currentTip]() {
            return m_interrupted.load() || m_currentTip != currentTip;
        });
    }

    return !m_interrupted.load() && m_currentTip != currentTip;
}

uint256 TipChangeNotifier::GetCurrentTip() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_currentTip;
}

void TipChangeNotifier::Interrupt()
{
    m_interrupted.store(true);
    m_cv.notify_all();
}

// ============================================================================
// BlockAssembler
// ============================================================================

BlockAssembler::BlockAssembler(
    storage::ChainStateManager& chainman,
    const Consensus::Params& params,
    mempool::Mempool* mempool,
    const Options& options)
    : m_chainman{chainman}
    , m_params{params}
    , m_mempool{options.use_mempool ? mempool : nullptr}
    , m_options{options}
{
    // Clamp options to valid ranges
    size_t reservedWeight = m_options.GetReservedWeight();
    reservedWeight = std::clamp(reservedWeight, MINIMUM_BLOCK_RESERVED_WEIGHT, DEFAULT_BLOCK_MAX_WEIGHT);
    m_options.block_reserved_weight = reservedWeight;

    m_options.nBlockMaxWeight = std::clamp(m_options.nBlockMaxWeight, reservedWeight, DEFAULT_BLOCK_MAX_WEIGHT);
}

void BlockAssembler::resetBlock()
{
    // Reserve space for fixed-size block header, tx count, and coinbase
    m_nBlockWeight = m_options.GetReservedWeight();
    m_nBlockSigOpsCost = m_options.coinbase_output_max_additional_sigops;

    // These counters do not include coinbase tx
    m_nBlockTx = 0;
    m_nFees = 0;
}

void BlockAssembler::InitializeHeader(
    BlockTemplate& tmpl,
    const storage::CBlockIndex* pindexPrev)
{
    // Compute block version with version bits signaling
    tmpl.block.nVersion = ComputeBlockVersion(m_chainman, m_params, pindexPrev);

    if (pindexPrev) {
        tmpl.hashPrevBlock = pindexPrev->GetBlockHash();
        tmpl.nHeight = pindexPrev->nHeight + 1;
        m_nHeight = tmpl.nHeight;
        tmpl.nMedianTimePast = pindexPrev->GetMedianTimePast();
        tmpl.block.hashPrevBlock = tmpl.hashPrevBlock;
        m_lock_time_cutoff = tmpl.nMedianTimePast;

        // Calculate nBits from difficulty adjustment using Digishield V5
        auto getBlockHeader = [this](int height) -> CBlockHeader {
            const storage::CBlockIndex* pindex = m_chainman.ActiveTip();
            while (pindex && pindex->nHeight > height) {
                pindex = pindex->pprev;
            }
            if (pindex && pindex->nHeight == height) {
                return pindex->GetBlockHeader();
            }
            return CBlockHeader{};
        };

        CBlockHeader lastHeader = pindexPrev->GetBlockHeader();
        tmpl.nBits = GetNextWorkRequiredV5(&lastHeader, tmpl.nHeight, m_params, getBlockHeader);
        tmpl.block.nBits = tmpl.nBits;
    } else {
        // Genesis block
        tmpl.hashPrevBlock.SetNull();
        tmpl.nHeight = 0;
        m_nHeight = 0;
        tmpl.nMedianTimePast = 0;
        m_lock_time_cutoff = 0;
        tmpl.block.hashPrevBlock.SetNull();
        tmpl.nBits = 0x1f00ffff;
        tmpl.block.nBits = tmpl.nBits;
    }

    // Set block time
    auto now = std::chrono::system_clock::now();
    auto timestamp = std::chrono::duration_cast<std::chrono::seconds>(
        now.time_since_epoch()).count();
    tmpl.UpdateTime(timestamp);
}

void BlockAssembler::CreateCoinbase(BlockTemplate& tmpl)
{
    CAmount subsidy = m_params.GetBlockSubsidy(tmpl.nHeight);

    CoinbaseBuilder builder;
    builder.SetHeight(tmpl.nHeight)
           .SetSubsidy(subsidy)
           .SetFees(m_nFees)
           .SetOutputScript(m_options.coinbaseOutputScript);

    if (!m_options.coinbaseMessage.empty()) {
        builder.SetMessage(m_options.coinbaseMessage);
    }

    auto coinbaseTx = builder.Build();

    // Insert coinbase at the beginning
    if (tmpl.block.vtx.empty()) {
        tmpl.block.vtx.push_back(coinbaseTx);
    } else {
        tmpl.block.vtx[0] = coinbaseTx;
    }

    // Add coinbase entry
    TxEntry coinbaseEntry;
    coinbaseEntry.tx = coinbaseTx;
    coinbaseEntry.nFee = 0;
    coinbaseEntry.nSigOpsCost = 0;
    coinbaseEntry.nSize = GetSerializeSize(*coinbaseTx);
    coinbaseEntry.nWeight = coinbaseEntry.nSize * WITNESS_SCALE_FACTOR;

    if (tmpl.vTxEntries.empty()) {
        tmpl.vTxEntries.push_back(coinbaseEntry);
    } else {
        tmpl.vTxEntries[0] = coinbaseEntry;
    }
}

void BlockAssembler::AddToBlock(const TxEntry& entry)
{
    m_pblocktemplate->block.vtx.emplace_back(entry.GetSharedTx());
    m_pblocktemplate->vTxFees.push_back(entry.nFee);
    m_pblocktemplate->vTxSigOpsCost.push_back(entry.GetSigOpCost());
    m_pblocktemplate->vTxEntries.push_back(entry);

    m_nBlockWeight += entry.GetTxWeight();
    ++m_nBlockTx;
    m_nBlockSigOpsCost += entry.GetSigOpCost();
    m_nFees += entry.nFee;

}

bool BlockAssembler::TestChunkBlockLimits(const FeePerWeight& chunk_feerate, int64_t chunk_sigops_cost) const
{
    if (m_nBlockWeight + chunk_feerate.weight >= m_options.nBlockMaxWeight) {
        return false;
    }
    if (m_nBlockSigOpsCost + chunk_sigops_cost >= MAX_BLOCK_SIGOPS_COST) {
        return false;
    }
    return true;
}

bool BlockAssembler::TestChunkTransactions(const std::vector<TxEntry>& txs) const
{
    for (const auto& entry : txs) {
        // Check locktime
        const CTransaction& tx = entry.GetTx();
        if (tx.nLockTime > 0) {
            // If locktime is a block height
            if (tx.nLockTime < 500000000) {
                if (static_cast<int64_t>(tx.nLockTime) > m_nHeight) {
                    return false;
                }
            } else {
                // Locktime is a timestamp
                if (static_cast<int64_t>(tx.nLockTime) > m_lock_time_cutoff) {
                    return false;
                }
            }
        }
    }
    return true;
}

void BlockAssembler::AddTransactionsFromMempool()
{
    if (!m_mempool) {
        return;
    }

    // Get transactions sorted by ancestor fee rate from mempool
    size_t maxSize = m_options.nBlockMaxWeight / WITNESS_SCALE_FACTOR;
    auto txs = m_mempool->GetBlockTemplate(maxSize);

    // Convert min fee rate to int64 for comparison
    int64_t minFeeRatePerVB = static_cast<int64_t>(m_options.blockMinFeeRate * 10000); // In base units per vB

    for (const auto& txRef : txs) {
        // Get entry from mempool
        const mempool::MempoolEntry* mempoolEntry = m_mempool->GetEntry(txRef->GetHash());
        if (!mempoolEntry) continue;

        // Create TxEntry
        TxEntry entry(txRef, mempoolEntry->GetFee(), 0, mempoolEntry->GetTxSize());
        entry.nWeight = mempoolEntry->GetTxWeight();
        entry.nAncestorCount = mempoolEntry->GetAncestorCount();
        entry.nAncestorWeight = mempoolEntry->GetAncestorSize() * WITNESS_SCALE_FACTOR;
        entry.nAncestorFee = mempoolEntry->GetAncestorFee();

        // Check minimum fee rate
        FeePerWeight feerate = entry.GetFeePerWeight();
        if (feerate << minFeeRatePerVB) {
            // Below minimum fee rate - stop (list is sorted)
            break;
        }

        // Check if transaction fits
        if (!TestChunkBlockLimits(feerate, entry.GetSigOpCost())) {
            continue;
        }

        // Check locktime
        std::vector<TxEntry> chunk = {entry};
        if (!TestChunkTransactions(chunk)) {
            continue;
        }

        // Check transaction count limit
        if (m_pblocktemplate->block.vtx.size() >= m_params.nMaxBlockTransactions) {
            break;
        }

        // Add to block
        AddToBlock(entry);

        // Track package feerate
        m_pblocktemplate->m_package_feerates.emplace_back(ToFeePerVSize(entry.GetAncestorFeePerWeight()));
    }
}

std::unique_ptr<BlockTemplate> BlockAssembler::CreateNewBlock()
{
    resetBlock();

    m_pblocktemplate.reset(new BlockTemplate());
    CBlock* pblock = &m_pblocktemplate->block;

    // Add dummy coinbase tx as first transaction
    pblock->vtx.emplace_back();
    m_pblocktemplate->vTxEntries.emplace_back();

    // Get current tip
    const auto* pindexPrev = m_chainman.ActiveTip();

    // Initialize header
    InitializeHeader(*m_pblocktemplate, pindexPrev);

    // Add transactions from mempool
    if (m_mempool) {
        AddTransactionsFromMempool();
    }

    // Update statistics
    m_last_block_num_txs = m_nBlockTx;
    m_last_block_weight = m_nBlockWeight;

    // Create coinbase with collected fees
    CreateCoinbase(*m_pblocktemplate);

    // Update metrics
    m_pblocktemplate->nTotalFees = m_nFees;
    m_pblocktemplate->nTotalSigOpsCost = m_nBlockSigOpsCost;
    m_pblocktemplate->nTotalWeight = m_nBlockWeight;

    // Update merkle root
    m_pblocktemplate->UpdateMerkleRoot();

    // Update block time with difficulty adjustment for testnet
    if (pindexPrev) {
        UpdateTime(pblock, m_params, pindexPrev);
    }

    pblock->nNonce = 0;

    // Optional: test block validity
    if (m_options.test_block_validity) {
        std::string error;
        if (!TestBlockValidity(m_chainman, m_params, *pblock, error)) {
            throw std::runtime_error("TestBlockValidity failed: " + error);
        }
    }

    return std::move(m_pblocktemplate);
}

std::unique_ptr<BlockTemplate> BlockAssembler::CreateSimpleTemplate(
    const CScript& coinbaseScript)
{
    Options options = m_options;
    options.coinbaseOutputScript = coinbaseScript;
    options.use_mempool = false;

    BlockAssembler assembler(m_chainman, m_params, nullptr, options);
    return assembler.CreateNewBlock();
}

// ============================================================================
// WaitAndCreateNewBlock
// ============================================================================

std::unique_ptr<BlockTemplate> WaitAndCreateNewBlock(
    storage::ChainStateManager& chainman,
    const Consensus::Params& params,
    mempool::Mempool* mempool,
    TipChangeNotifier& notifier,
    const std::unique_ptr<BlockTemplate>& current_template,
    const BlockWaitOptions& options,
    const BlockTemplateOptions& assemble_options)
{
    // Calculate current fees from existing template
    CAmount current_fees = -1;
    if (current_template) {
        current_fees = std::accumulate(
            current_template->vTxFees.begin(),
            current_template->vTxFees.end(),
            CAmount{0});
    }

    auto deadline = std::chrono::steady_clock::now();
    if (options.timeout_ms > 0) {
        deadline += std::chrono::milliseconds(options.timeout_ms);
    } else {
        deadline += std::chrono::hours(24 * 365);  // Effectively forever
    }

    const auto tick = std::chrono::milliseconds(1000);  // Check every second

    do {
        auto now = std::chrono::steady_clock::now();
        auto remaining_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            deadline - now).count();

        if (remaining_ms <= 0) {
            return nullptr;  // Timeout
        }

        // Wait for tip change (with tick timeout)
        int64_t wait_ms = std::min(remaining_ms, static_cast<int64_t>(tick.count()));
        uint256 currentTip = current_template ? current_template->hashPrevBlock : uint256();

        bool tipChanged = notifier.WaitForTipChange(currentTip, wait_ms);

        // Check if we should create a new template
        bool shouldCreate = tipChanged;

        if (!shouldCreate && options.fee_threshold < MAX_MONEY && mempool) {
            // Check if fees increased enough
            BlockAssembler assembler(chainman, params, mempool, assemble_options);
            auto new_tmpl = assembler.CreateNewBlock();

            if (new_tmpl) {
                CAmount new_fees = std::accumulate(
                    new_tmpl->vTxFees.begin(),
                    new_tmpl->vTxFees.end(),
                    CAmount{0});

                if (new_fees >= current_fees + options.fee_threshold) {
                    return new_tmpl;
                }
            }
        }

        if (tipChanged) {
            // Tip changed - create new template
            BlockAssembler assembler(chainman, params, mempool, assemble_options);
            return assembler.CreateNewBlock();
        }

    } while (std::chrono::steady_clock::now() < deadline);

    return nullptr;  // Timeout
}

// ============================================================================
// Version Bits Support
// ============================================================================

int32_t ComputeBlockVersion(storage::ChainStateManager& chainman,
                            const Consensus::Params& params,
                            const storage::CBlockIndex* pindexPrev)
{
    // Start with version bits top bits
    int32_t nVersion = Consensus::VERSIONBITS_TOP_BITS;

    // Check each deployment and add signaling bits for STARTED deployments
    for (int i = 0; i < Consensus::NumDeployments(); ++i) {
        const Consensus::DeploymentParams& deployment = params.deployments[i];

        // Skip invalid deployments
        if (deployment.bit < 0 || deployment.bit >= Consensus::VERSIONBITS_NUM_BITS) {
            continue;
        }

        // Check if deployment is in STARTED state
        if (pindexPrev) {
            int64_t medianTime = pindexPrev->GetMedianTimePast();
            int32_t height = pindexPrev->nHeight + 1;

            // Simple check: if we're in the signaling window, add the bit
            if (deployment.Started(medianTime, height) &&
                !deployment.TimedOut(medianTime, height)) {
                // For now, always signal support for started deployments
                // A more sophisticated implementation would track state
                nVersion |= (1 << deployment.bit);
            }
        }
    }

    return nVersion;
}

// ============================================================================
// Block Validation
// ============================================================================

bool TestBlockValidity(storage::ChainStateManager& chainman,
                       const Consensus::Params& params,
                       const CBlock& block,
                       std::string& error)
{
    // Basic structure checks
    if (block.vtx.empty()) {
        error = "Block has no transactions";
        return false;
    }

    if (!block.vtx[0]->IsCoinBase()) {
        error = "First transaction is not coinbase";
        return false;
    }

    // Check coinbase height commitment (BIP34)
    if (block.vtx[0]->vin.empty() || block.vtx[0]->vin[0].scriptSig.empty()) {
        error = "Invalid coinbase scriptSig";
        return false;
    }

    // Check merkle root
    if (block.hashMerkleRoot != BlockMerkleRoot(block)) {
        error = "Merkle root mismatch";
        return false;
    }

    // Check block weight
    size_t blockWeight = 0;
    for (const auto& tx : block.vtx) {
        blockWeight += GetSerializeSize(*tx) * WITNESS_SCALE_FACTOR;
    }
    blockWeight += 80 * WITNESS_SCALE_FACTOR;  // Header

    if (blockWeight > params.nMaxBlockWeight) {
        error = "Block weight exceeds limit";
        return false;
    }

    // Check sigops cost
    int64_t sigops = 0;
    for (const auto& tx : block.vtx) {
        sigops += GetTransactionSigOpCount(*tx);
    }
    if (sigops > params.nMaxBlockSigOps) {
        error = "Sigops exceed limit";
        return false;
    }

    // Check transaction count
    if (block.vtx.size() > params.nMaxBlockTransactions) {
        error = "Transaction count exceeds limit";
        return false;
    }

    return true;
}

// ============================================================================
// Time Functions
// ============================================================================

int64_t GetMinimumTime(const storage::CBlockIndex* pindexPrev,
                       int64_t difficulty_adjustment_interval)
{
    if (!pindexPrev) {
        return 0;
    }

    int64_t min_time = pindexPrev->GetMedianTimePast() + 1;

    // Height of block to be mined
    const int height = pindexPrev->nHeight + 1;

    // Account for BIP94 timewarp rule (prevents timestamp manipulation attacks)
    // Apply at difficulty adjustment boundaries
    if (difficulty_adjustment_interval > 0 && height % difficulty_adjustment_interval == 0) {
        // Maximum allowed timewarp is 2 hours (7200 seconds)
        constexpr int64_t MAX_TIMEWARP = 7200;
        min_time = std::max(min_time, pindexPrev->GetBlockTime() - MAX_TIMEWARP);
    }

    return min_time;
}

int64_t UpdateTime(CBlockHeader* pblock,
                   const Consensus::Params& params,
                   const storage::CBlockIndex* pindexPrev)
{
    int64_t nOldTime = pblock->nTime;

    int64_t minTime = GetMinimumTime(pindexPrev, params.DifficultyAdjustmentInterval());
    auto now = std::chrono::system_clock::now();
    int64_t currentTime = std::chrono::duration_cast<std::chrono::seconds>(
        now.time_since_epoch()).count();

    int64_t nNewTime = std::max(minTime, currentTime);

    if (nOldTime < nNewTime) {
        pblock->nTime = static_cast<uint32_t>(nNewTime);
    }

    // Updating time can change work required on testnet
    if (params.fPowAllowMinDifficultyBlocks) {
        // Recalculate difficulty for testnet using chain index ancestry lookup
        auto getBlockHeader = [&](int height) -> CBlockHeader {
            if (!pindexPrev || height < 0) {
                return CBlockHeader{};
            }
            // Use GetAncestor to walk the chain index efficiently
            // This handles both direct ancestry and height-based lookup
            const storage::CBlockIndex* pindex = pindexPrev->GetAncestor(height);
            if (pindex) {
                return pindex->GetBlockHeader();
            }
            return CBlockHeader{};
        };

        CBlockHeader prevHeader;
        if (pindexPrev) {
            prevHeader = pindexPrev->GetBlockHeader();
        }
        pblock->nBits = GetNextWorkRequiredV5(&prevHeader, pindexPrev->nHeight + 1, params, getBlockHeader);
    }

    return nNewTime - nOldTime;
}

} // namespace mining
