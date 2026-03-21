// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <sync/headerchain.h>
#include <consensus/validation.h>
#include <pow/difficulty.h>
#include <pow/pow.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <future>
#include <set>
#include <thread>

namespace {

// Add two uint256 values (simple carry-chain addition)
void AddUint256(uint256& result, const uint256& a, const uint256& b) {
    uint16_t carry = 0;
    for (size_t i = 0; i < 32; i++) {
        uint16_t sum = static_cast<uint16_t>(a.begin()[i]) +
                       static_cast<uint16_t>(b.begin()[i]) + carry;
        result.begin()[i] = static_cast<uint8_t>(sum & 0xff);
        carry = sum >> 8;
    }
}

// Decode compact (nBits) representation to full target
bool DecodeCompact(uint32_t nBits, uint256& target) {
    // Format: 0x[exp][mantissa]
    // exp is number of bytes, mantissa is the value
    int nSize = nBits >> 24;
    uint32_t nWord = nBits & 0x007fffff;

    // Negative flag
    if (nWord != 0 && (nBits & 0x00800000) != 0) {
        return false;  // Negative targets not allowed
    }

    if (nSize <= 3) {
        nWord >>= 8 * (3 - nSize);
        target = uint256(nWord);
    } else {
        target = uint256(nWord);
        // Shift left by (nSize - 3) bytes
        for (int i = 0; i < nSize - 3; i++) {
            // Multiply by 256
            uint64_t carry = 0;
            for (int j = 0; j < 32; j++) {
                uint64_t val = static_cast<uint64_t>(target.begin()[j]) * 256 + carry;
                target.begin()[j] = static_cast<uint8_t>(val & 0xff);
                carry = val >> 8;
            }
        }
    }

    return true;
}

} // anonymous namespace

namespace blocksync {

// ============================================================================
// CBlockIndex Implementation
// ============================================================================

CBlockIndex::CBlockIndex(const CBlockHeader& header)
    : nVersion(header.nVersion),
      hashPrevBlock(header.hashPrevBlock),
      hashMerkleRoot(header.hashMerkleRoot),
      nTime(header.nTime),
      nBits(header.nBits),
      nNonce(header.nNonce) {}

uint256 CBlockIndex::GetBlockHash() const {
    CBlockHeader header = GetBlockHeader();
    return header.GetHash();
}

CBlockHeader CBlockIndex::GetBlockHeader() const {
    CBlockHeader header;
    header.nVersion = nVersion;
    header.hashPrevBlock = hashPrevBlock;
    header.hashMerkleRoot = hashMerkleRoot;
    header.nTime = nTime;
    header.nBits = nBits;
    header.nNonce = nNonce;
    return header;
}

// ============================================================================
// HeaderChain Implementation
// ============================================================================

HeaderChain::HeaderChain() = default;
HeaderChain::~HeaderChain() = default;

bool HeaderChain::Initialize(const CBlockHeader& genesis, const Consensus::Params& params) {
    std::lock_guard<std::mutex> lock(m_mutex);

    m_params = params;

    // Create genesis index
    uint256 genesisHash = genesis.GetHash();
    auto index = std::make_unique<CBlockIndex>(genesis);
    index->nHeight = 0;
    index->pprev = nullptr;
    index->nChainWork = GetBlockProof(genesis);

    m_genesisIndex = index.get();
    m_bestHeader = index.get();
    m_blockIndex[genesisHash] = std::move(index);

    // Initialize best chain cache
    UpdateBestChainCache();

    return true;
}

CBlockIndex* HeaderChain::AddHeader(const CBlockHeader& header, std::string& error) {
    std::lock_guard<std::mutex> lock(m_mutex);

    // Check if we already have this header
    uint256 hash = header.GetHash();
    auto it = m_blockIndex.find(hash);
    if (it != m_blockIndex.end()) {
        return it->second.get();  // Already have it
    }

    // Check for previous block
    auto prevIt = m_blockIndex.find(header.hashPrevBlock);
    if (prevIt == m_blockIndex.end()) {
        error = "Previous block not found";
        return nullptr;
    }

    CBlockIndex* prev = prevIt->second.get();

    // SECURITY: Validate height is reasonable to prevent integer overflow
    if (prev->nHeight >= MAX_REASONABLE_HEIGHT - 1) {
        error = "Block height exceeds maximum reasonable value";
        return nullptr;
    }

    // Validate header
    if (!CheckHeader(header, error)) {
        return nullptr;
    }

    // SECURITY: Evict old headers if at capacity
    if (m_blockIndex.size() >= MAX_HEADER_CHAIN_SIZE) {
        EvictOldHeaders(MAX_HEADER_CHAIN_SIZE - 1);
    }

    // Create new index entry
    auto index = std::make_unique<CBlockIndex>(header);
    index->nHeight = prev->nHeight + 1;
    index->pprev = prev;
    index->nChainWork = prev->nChainWork;

    // Add work from this block
    uint256 work = GetBlockProof(header);
    uint256 newWork;
    AddUint256(newWork, index->nChainWork, work);
    index->nChainWork = newWork;

    CBlockIndex* result = index.get();
    m_blockIndex[hash] = std::move(index);

    // Update best header if this has more work
    if (m_bestHeader->nChainWork < result->nChainWork) {
        m_bestHeader = result;
        // Invalidate cache - will be rebuilt on next access
        m_cacheValid = false;
    }

    return result;
}

size_t HeaderChain::AddHeaders(const std::vector<CBlockHeader>& headers, std::string& error) {
    size_t accepted = 0;

    for (const auto& header : headers) {
        if (AddHeader(header, error) == nullptr) {
            break;
        }
        accepted++;
    }

    return accepted;
}

CBlockIndex* HeaderChain::GetBlockIndex(const uint256& hash) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_blockIndex.find(hash);
    if (it != m_blockIndex.end()) {
        return it->second.get();
    }
    return nullptr;
}

int HeaderChain::GetHeight() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_bestHeader ? m_bestHeader->nHeight : -1;
}

const uint256& HeaderChain::GetChainWork() const {
    static uint256 zero;
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_bestHeader ? m_bestHeader->nChainWork : zero;
}

CBlockIndex* HeaderChain::FindCommonAncestor(CBlockIndex* a, CBlockIndex* b) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!a || !b) return nullptr;

    // Bring both to the same height
    while (a->nHeight > b->nHeight) {
        a = a->pprev;
    }
    while (b->nHeight > a->nHeight) {
        b = b->pprev;
    }

    // Walk back until we find common ancestor
    while (a != b) {
        a = a->pprev;
        b = b->pprev;
    }

    return a;
}

std::vector<uint256> HeaderChain::GetLocator() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return GetLocator(m_bestHeader);
}

std::vector<uint256> HeaderChain::GetLocator(const CBlockIndex* index) const {
    std::vector<uint256> locator;

    if (!index) return locator;

    int step = 1;

    while (index) {
        locator.push_back(index->GetBlockHash());

        // Move back exponentially
        for (int i = 0; index && i < step; i++) {
            index = index->pprev;
        }

        // Double step after first 10 entries
        if (locator.size() > 10) {
            step *= 2;
        }
    }

    return locator;
}

CBlockIndex* HeaderChain::FindForkPoint(const std::vector<uint256>& locator) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    // Find the first locator hash that we have
    for (const uint256& hash : locator) {
        auto it = m_blockIndex.find(hash);
        if (it != m_blockIndex.end()) {
            return it->second.get();
        }
    }

    return m_genesisIndex;
}

bool HeaderChain::Contains(const uint256& hash) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_blockIndex.count(hash) > 0;
}

std::vector<CBlockHeader> HeaderChain::GetHeaders(const CBlockIndex* start, size_t maxCount) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    std::vector<CBlockHeader> headers;

    if (!start || !m_bestHeader) return headers;

    // Find successor of start on best chain
    // Walk from tip to start, collecting headers
    std::vector<CBlockIndex*> chain;
    CBlockIndex* current = m_bestHeader;

    while (current && current != start && chain.size() <= maxCount) {
        chain.push_back(current);
        current = current->pprev;
    }

    if (current != start) {
        // Start is not an ancestor of best header
        return headers;
    }

    // Reverse to get headers in order
    std::reverse(chain.begin(), chain.end());

    // Limit to maxCount
    size_t count = std::min(chain.size(), maxCount);
    headers.reserve(count);

    for (size_t i = 0; i < count; i++) {
        headers.push_back(chain[i]->GetBlockHeader());
    }

    return headers;
}

bool HeaderChain::CheckHeader(const CBlockHeader& header, std::string& error) const {
    // Find previous block for contextual validation
    auto prevIt = m_blockIndex.find(header.hashPrevBlock);
    const CBlockIndex* prev = (prevIt != m_blockIndex.end()) ? prevIt->second.get() : nullptr;

    return CheckHeaderInternal(header, prev, error);
}

bool HeaderChain::CheckHeaderInternal(const CBlockHeader& header,
                                       const CBlockIndex* prev,
                                       std::string& error) const {
    // Check proof of work using the global PoW instance
    if (mining::GetPoW().IsInitialized()) {
        if (!mining::GetPoW().CheckProof(header)) {
            error = "Invalid proof of work";
            return false;
        }
    }

    // Check timestamp using system_clock (appropriate for absolute time comparison)
    // Note: For relative duration measurements, use steady_clock instead
    auto now = std::chrono::system_clock::now();
    auto nowSeconds = std::chrono::duration_cast<std::chrono::seconds>(
        now.time_since_epoch()).count();
    int64_t maxFutureTime = nowSeconds + 2 * 60 * 60;  // 2 hours in future

    if (header.nTime > static_cast<uint32_t>(maxFutureTime)) {
        error = "Block timestamp too far in the future";
        return false;
    }

    // Validate difficulty transition if we have parent context
    if (prev && !CheckDifficultyTransition(header, prev, error)) {
        return false;
    }

    return true;
}

bool HeaderChain::CheckDifficultyTransition(const CBlockHeader& header,
                                             const CBlockIndex* prev,
                                             std::string& error) const {
    // Skip difficulty validation if no parent or genesis
    if (!prev || prev->nHeight < 0) {
        return true;
    }

    // For the first few blocks, accept any valid difficulty
    // Digishield needs a window of blocks for proper adjustment
    if (prev->nHeight < static_cast<int>(m_params.nDigishieldAveragingWindow)) {
        // Just verify nBits is within valid range (not exceeding powLimit)
        uint256 target = GetTargetFromBits(header.nBits);
        if (target > m_params.powLimit) {
            error = "Difficulty target exceeds powLimit";
            return false;
        }
        return true;
    }

    // Calculate expected difficulty
    int newHeight = prev->nHeight + 1;

    // Build block header retrieval function using our chain data
    auto getBlockHeader = [prev](int height) -> CBlockHeader {
        // Walk back from prev to find the block at the given height
        const CBlockIndex* current = prev;
        while (current && current->nHeight > height) {
            current = current->pprev;
        }
        if (current && current->nHeight == height) {
            return current->GetBlockHeader();
        }
        // Return empty header if not found (shouldn't happen in valid chain)
        return CBlockHeader();
    };

    // Get expected nBits using Digishield V5 algorithm (matches miner)
    // Store header in local variable to avoid taking address of temporary
    CBlockHeader prevHeader = prev->GetBlockHeader();
    uint32_t expectedBits = mining::GetNextWorkRequiredV5(
        &prevHeader,
        newHeight,
        m_params,
        getBlockHeader
    );

    // Compare with header's nBits
    if (header.nBits != expectedBits) {
        // Allow for testnet/regtest special cases
        if (m_params.fPowAllowMinDifficultyBlocks) {
            // On testnet, allow min difficulty if enough time has passed
            // Skip strict validation for flexibility
            uint256 target = GetTargetFromBits(header.nBits);
            if (target > m_params.powLimit) {
                error = "Difficulty target exceeds powLimit";
                return false;
            }
            return true;
        }

        error = "Incorrect proof-of-work difficulty";
        return false;
    }

    return true;
}

uint256 HeaderChain::GetBlockProof(const CBlockHeader& header) const {
    // Delegate to the proper work calculation in pow/difficulty.h
    // This returns a scaled 64-bit approximation, which we convert to uint256
    // for chain work accumulation.
    //
    // The mining::GetBlockProof function computes:
    //   work = (2^64 - 1) / (target_top64 + 1)
    // which preserves relative ordering for fork selection.

    int64_t work64 = mining::GetBlockProof(header.nBits);
    if (work64 <= 0) {
        return uint256();
    }

    // Convert 64-bit work to uint256
    uint256 work;
    uint64_t uwork = static_cast<uint64_t>(work64);
    for (size_t i = 0; i < 8; i++) {
        work.begin()[i] = static_cast<uint8_t>((uwork >> (i * 8)) & 0xff);
    }
    // Remaining bytes are already zero-initialized

    return work;
}

void HeaderChain::EvictOldHeaders(size_t targetSize) {
    // Caller must hold m_mutex
    // SECURITY: Prevents unbounded memory growth from header spam

    if (m_blockIndex.size() <= targetSize) {
        return;
    }

    // Invalidate cache since we're modifying the chain
    m_cacheValid = false;

    // Collect all headers not on the best chain path
    // We keep the best chain intact and evict side chains first
    std::set<uint256> bestChainHashes;
    CBlockIndex* current = m_bestHeader;
    while (current) {
        bestChainHashes.insert(current->GetBlockHash());
        current = current->pprev;
    }

    // Collect candidates for eviction (not on best chain)
    std::vector<std::pair<int, uint256>> evictionCandidates;
    for (const auto& [hash, index] : m_blockIndex) {
        if (bestChainHashes.count(hash) == 0) {
            evictionCandidates.emplace_back(index->nHeight, hash);
        }
    }

    // Sort by height (lowest first - evict oldest)
    std::sort(evictionCandidates.begin(), evictionCandidates.end());

    // Evict until we reach target size
    size_t toEvict = m_blockIndex.size() - targetSize;
    for (size_t i = 0; i < toEvict && i < evictionCandidates.size(); i++) {
        const uint256& hash = evictionCandidates[i].second;
        m_blockIndex.erase(hash);
    }

    // If we still need to evict (only best chain remains), evict oldest best chain headers
    // but never evict genesis or headers within 1000 blocks of tip
    if (m_blockIndex.size() > targetSize && m_bestHeader) {
        int protectedHeight = std::max(0, m_bestHeader->nHeight - 1000);

        std::vector<std::pair<int, uint256>> bestChainEvict;
        for (const auto& [hash, index] : m_blockIndex) {
            if (index->nHeight > 0 && index->nHeight < protectedHeight) {
                bestChainEvict.emplace_back(index->nHeight, hash);
            }
        }

        std::sort(bestChainEvict.begin(), bestChainEvict.end());

        toEvict = m_blockIndex.size() - targetSize;
        for (size_t i = 0; i < toEvict && i < bestChainEvict.size(); i++) {
            const uint256& hash = bestChainEvict[i].second;
            m_blockIndex.erase(hash);
        }
    }
}

void HeaderChain::UpdateBestChainCache() {
    // Caller must hold m_mutex
    // Rebuild the best chain path from genesis to tip

    m_bestChainCache.clear();

    if (!m_bestHeader) {
        m_cacheValid = true;
        return;
    }

    // Walk from tip to genesis, collecting indices
    std::vector<const CBlockIndex*> reversePath;
    const CBlockIndex* current = m_bestHeader;
    while (current) {
        reversePath.push_back(current);
        current = current->pprev;
    }

    // Reverse to get genesis-to-tip order
    m_bestChainCache.reserve(reversePath.size());
    for (auto it = reversePath.rbegin(); it != reversePath.rend(); ++it) {
        m_bestChainCache.push_back(*it);
    }

    m_cacheValid = true;
}

std::vector<const CBlockIndex*> HeaderChain::GetBestChainPath() const {
    std::lock_guard<std::mutex> lock(m_mutex);

    // Rebuild cache if invalid
    if (!m_cacheValid) {
        // Safe to cast away const since we're just updating the cache
        const_cast<HeaderChain*>(this)->UpdateBestChainCache();
    }

    return m_bestChainCache;
}

std::vector<uint256> HeaderChain::GetBlocksFromHeight(int startHeight, size_t maxBlocks) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    std::vector<uint256> blocks;

    // Rebuild cache if invalid
    if (!m_cacheValid) {
        const_cast<HeaderChain*>(this)->UpdateBestChainCache();
    }

    if (m_bestChainCache.empty()) {
        return blocks;
    }

    // Validate startHeight
    if (startHeight < 0) {
        startHeight = 0;
    }

    // Calculate starting index (startHeight is exclusive, so we start at startHeight + 1)
    size_t startIndex = static_cast<size_t>(startHeight) + 1;
    if (startIndex >= m_bestChainCache.size()) {
        return blocks;
    }

    // Collect block hashes
    size_t count = std::min(maxBlocks, m_bestChainCache.size() - startIndex);
    blocks.reserve(count);

    for (size_t i = 0; i < count; ++i) {
        blocks.push_back(m_bestChainCache[startIndex + i]->GetBlockHash());
    }

    return blocks;
}

std::vector<size_t> HeaderChain::ValidateHeaderBatch(
    const std::vector<CBlockHeader>& headers,
    size_t numThreads,
    std::map<size_t, std::string>* errors) const
{
    std::vector<size_t> validIndices;

    if (headers.empty()) {
        return validIndices;
    }

    // Determine number of threads to use
    if (numThreads == 0) {
        numThreads = std::thread::hardware_concurrency();
        if (numThreads == 0) {
            numThreads = 1;  // Fallback if hardware_concurrency returns 0
        }
    }

    // For small batches, just use single-threaded validation
    if (headers.size() < 4 || numThreads == 1) {
        std::lock_guard<std::mutex> lock(m_mutex);

        for (size_t i = 0; i < headers.size(); ++i) {
            const CBlockHeader& header = headers[i];

            // Find parent
            auto prevIt = m_blockIndex.find(header.hashPrevBlock);
            const CBlockIndex* prev = (prevIt != m_blockIndex.end()) ? prevIt->second.get() : nullptr;

            std::string error;
            if (CheckHeaderInternal(header, prev, error)) {
                validIndices.push_back(i);
            } else if (errors) {
                (*errors)[i] = error;
            }
        }

        return validIndices;
    }

    // Parallel validation
    // Note: We can validate PoW and timestamps in parallel, but difficulty
    // validation requires chain context. We split validation into two phases:
    // 1. Context-free validation (PoW, timestamp) - parallel
    // 2. Context-dependent validation (difficulty) - sequential

    // Phase 1: Parallel context-free validation
    std::vector<std::future<std::pair<bool, std::string>>> futures;
    futures.reserve(headers.size());

    // Mutex for accessing shared state during parallel phase
    std::mutex resultMutex;
    std::vector<bool> passedPhase1(headers.size(), false);
    std::vector<std::string> phase1Errors(headers.size());

    // Create validation tasks
    auto validateContextFree = [](const CBlockHeader& header) -> std::pair<bool, std::string> {
        // Check proof of work
        if (mining::GetPoW().IsInitialized()) {
            if (!mining::GetPoW().CheckProof(header)) {
                return {false, "Invalid proof of work"};
            }
        }

        // Check timestamp
        auto now = std::chrono::system_clock::now();
        auto nowSeconds = std::chrono::duration_cast<std::chrono::seconds>(
            now.time_since_epoch()).count();
        int64_t maxFutureTime = nowSeconds + 2 * 60 * 60;

        if (header.nTime > static_cast<uint32_t>(maxFutureTime)) {
            return {false, "Block timestamp too far in the future"};
        }

        return {true, ""};
    };

    // Launch parallel validation tasks
    for (size_t i = 0; i < headers.size(); ++i) {
        futures.push_back(std::async(std::launch::async, validateContextFree, std::ref(headers[i])));
    }

    // Collect phase 1 results
    for (size_t i = 0; i < headers.size(); ++i) {
        auto [valid, error] = futures[i].get();
        passedPhase1[i] = valid;
        if (!valid) {
            phase1Errors[i] = error;
        }
    }

    // Phase 2: Sequential difficulty validation for headers that passed phase 1
    {
        std::lock_guard<std::mutex> lock(m_mutex);

        for (size_t i = 0; i < headers.size(); ++i) {
            if (!passedPhase1[i]) {
                if (errors) {
                    (*errors)[i] = phase1Errors[i];
                }
                continue;
            }

            const CBlockHeader& header = headers[i];

            // Find parent
            auto prevIt = m_blockIndex.find(header.hashPrevBlock);
            const CBlockIndex* prev = (prevIt != m_blockIndex.end()) ? prevIt->second.get() : nullptr;

            // Validate difficulty
            std::string error;
            if (prev && !CheckDifficultyTransition(header, prev, error)) {
                if (errors) {
                    (*errors)[i] = error;
                }
                continue;
            }

            validIndices.push_back(i);
        }
    }

    return validIndices;
}

} // namespace blocksync
