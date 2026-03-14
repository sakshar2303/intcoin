// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <sync/headerchain.h>
#include <pow/pow.h>

#include <algorithm>
#include <cstring>
#include <ctime>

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

    // Validate header
    if (!CheckHeader(header, error)) {
        return nullptr;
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
    // Check proof of work using the global PoW instance
    if (mining::GetPoW().IsInitialized()) {
        if (!mining::GetPoW().CheckProof(header)) {
            error = "Invalid proof of work";
            return false;
        }
    }

    // Check timestamp
    // (simplified - in production, check against median time past)
    if (header.nTime > static_cast<uint32_t>(time(nullptr) + 2 * 60 * 60)) {
        error = "Block timestamp too far in the future";
        return false;
    }

    return true;
}

uint256 HeaderChain::GetBlockProof(const CBlockHeader& header) const {
    // Calculate work from target
    // Work = 2^256 / (target + 1)

    uint256 target;
    if (!DecodeCompact(header.nBits, target)) {
        return uint256();
    }

    // Simplified calculation
    // In practice, use arbitrary precision arithmetic
    // For now, just use inverse of target
    if (target.IsNull()) {
        return uint256();
    }

    // Return ~target (bitwise inverse) as approximation of work
    // Real implementation would compute 2^256 / (target + 1)
    uint256 work;
    std::array<uint8_t, 32> inverted;
    for (size_t i = 0; i < 32; i++) {
        inverted[i] = ~target.begin()[i];
    }
    std::memcpy(work.begin(), inverted.data(), 32);

    return work;
}

} // namespace blocksync
