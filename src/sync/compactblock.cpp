// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <sync/compactblock.h>

#include <crypto/interface/hash.h>
#include <mempool/mempool.h>

#include <cstring>

namespace blocksync {

// ============================================================================
// SipHash-2-4 Implementation
// ============================================================================

#define ROTL64(x, n) (((x) << (n)) | ((x) >> (64 - (n))))

#define SIPROUND                                   \
    do {                                           \
        v0 += v1; v1 = ROTL64(v1, 13); v1 ^= v0;  \
        v0 = ROTL64(v0, 32);                       \
        v2 += v3; v3 = ROTL64(v3, 16); v3 ^= v2;  \
        v0 += v3; v3 = ROTL64(v3, 21); v3 ^= v0;  \
        v2 += v1; v1 = ROTL64(v1, 17); v1 ^= v2;  \
        v2 = ROTL64(v2, 32);                       \
    } while (0)

uint64_t SipHash24(uint64_t k0, uint64_t k1, const uint8_t* data, size_t len)
{
    uint64_t v0 = 0x736f6d6570736575ULL ^ k0;
    uint64_t v1 = 0x646f72616e646f6dULL ^ k1;
    uint64_t v2 = 0x6c7967656e657261ULL ^ k0;
    uint64_t v3 = 0x7465646279746573ULL ^ k1;

    const uint8_t* end = data + len - (len % 8);
    const uint8_t* p = data;

    // Process 8-byte blocks
    while (p < end) {
        uint64_t m;
        std::memcpy(&m, p, 8);
        v3 ^= m;
        SIPROUND;
        SIPROUND;
        v0 ^= m;
        p += 8;
    }

    // Process remaining bytes
    uint64_t b = static_cast<uint64_t>(len) << 56;
    switch (len & 7) {
        case 7: b |= static_cast<uint64_t>(p[6]) << 48; [[fallthrough]];
        case 6: b |= static_cast<uint64_t>(p[5]) << 40; [[fallthrough]];
        case 5: b |= static_cast<uint64_t>(p[4]) << 32; [[fallthrough]];
        case 4: b |= static_cast<uint64_t>(p[3]) << 24; [[fallthrough]];
        case 3: b |= static_cast<uint64_t>(p[2]) << 16; [[fallthrough]];
        case 2: b |= static_cast<uint64_t>(p[1]) << 8;  [[fallthrough]];
        case 1: b |= static_cast<uint64_t>(p[0]);       [[fallthrough]];
        case 0: break;
    }

    v3 ^= b;
    SIPROUND;
    SIPROUND;
    v0 ^= b;

    // Finalization
    v2 ^= 0xff;
    SIPROUND;
    SIPROUND;
    SIPROUND;
    SIPROUND;

    return v0 ^ v1 ^ v2 ^ v3;
}

#undef ROTL64
#undef SIPROUND

// ============================================================================
// Helper Functions
// ============================================================================

void DeriveSipHashKeys(const CBlockHeader& header, uint64_t nonce, uint64_t& k0, uint64_t& k1)
{
    // Derive keys: SHA3-256(header_hash || nonce)
    uint256 headerHash = header.GetHash();

    auto hasher = crypto::CreateSHA3_256();
    hasher->Init();
    hasher->Update(crypto::ByteSpan{headerHash.begin(), 32});

    uint8_t nonceBytes[8];
    for (int i = 0; i < 8; i++) {
        nonceBytes[i] = static_cast<uint8_t>((nonce >> (i * 8)) & 0xff);
    }
    hasher->Update(crypto::ByteSpan{nonceBytes, 8});

    uint8_t result[32];
    hasher->Finalize(crypto::MutableByteSpan{result, 32});

    // First 8 bytes -> k0, next 8 bytes -> k1
    k0 = 0;
    k1 = 0;
    for (int i = 0; i < 8; i++) {
        k0 |= static_cast<uint64_t>(result[i]) << (i * 8);
        k1 |= static_cast<uint64_t>(result[8 + i]) << (i * 8);
    }
}

uint64_t ComputeShortTxId(const uint256& txid, uint64_t k0, uint64_t k1)
{
    // SipHash-2-4 of txid, truncated to 6 bytes (48 bits)
    uint64_t hash = SipHash24(k0, k1, txid.begin(), 32);
    return hash & 0x0000FFFFFFFFFFFFULL;  // Mask to 48 bits
}

uint64_t CalculateShortTxId(const uint256& txid, const CBlockHeader& header, uint64_t nonce)
{
    uint64_t k0, k1;
    DeriveSipHashKeys(header, nonce, k0, k1);
    return ComputeShortTxId(txid, k0, k1);
}

// ============================================================================
// CompactBlock Implementation
// ============================================================================

bool CompactBlock::IsValid() const
{
    // Check header is valid (non-null hash)
    if (header.GetHash().IsNull()) {
        return false;
    }

    // Check prefilled transactions have valid indices
    size_t totalTxs = shortTxIds.size() + prefilledTxs.size();
    if (totalTxs == 0) {
        return false;  // At least coinbase required
    }

    // Verify prefilled indices are in bounds and not duplicated
    std::set<uint16_t> seenIndices;
    uint16_t lastIndex = 0;

    for (const auto& pf : prefilledTxs) {
        // Decode differential index
        uint16_t absIndex = lastIndex + pf.index;
        if (absIndex >= totalTxs) {
            return false;
        }
        if (seenIndices.count(absIndex) > 0) {
            return false;  // Duplicate index
        }
        seenIndices.insert(absIndex);
        lastIndex = absIndex + 1;
    }

    // First transaction (coinbase) should be prefilled
    if (seenIndices.count(0) == 0) {
        return false;
    }

    return true;
}

size_t CompactBlock::GetTxCount() const
{
    return shortTxIds.size() + prefilledTxs.size();
}

CompactBlock CreateCompactBlock(const CBlock& block, uint64_t nonce)
{
    CompactBlock cmpct;
    cmpct.header = block.GetBlockHeader();
    cmpct.nonce = nonce;

    if (block.vtx.empty()) {
        return cmpct;
    }

    // Derive SipHash keys
    uint64_t k0, k1;
    DeriveSipHashKeys(cmpct.header, nonce, k0, k1);

    // Always prefill coinbase (index 0)
    cmpct.prefilledTxs.emplace_back(0, block.vtx[0]);

    // Add short IDs for remaining transactions
    for (size_t i = 1; i < block.vtx.size(); i++) {
        uint64_t shortId = ComputeShortTxId(block.vtx[i]->GetHash(), k0, k1);
        cmpct.shortTxIds.push_back(shortId);
    }

    return cmpct;
}

// ============================================================================
// CompactBlockReconstructor Implementation
// ============================================================================

bool CompactBlockReconstructor::InitFromCompactBlock(const CompactBlock& cmpct,
                                                      const mempool::Mempool* mempool)
{
    m_blockHash = cmpct.GetHash();
    m_header = cmpct.header;
    m_nonce = cmpct.nonce;
    m_state = ReconstructionState::WAITING_FOR_TRANSACTIONS;
    m_error.clear();
    m_mempoolHits = 0;
    m_prefilledCount = 0;
    m_missingShortIds.clear();

    // Validate compact block
    if (!cmpct.IsValid()) {
        m_state = ReconstructionState::FAILED;
        m_error = "Invalid compact block structure";
        return false;
    }

    // Derive SipHash keys
    DeriveSipHashKeys(m_header, m_nonce, m_sipKey0, m_sipKey1);

    // Calculate total transaction count
    size_t txCount = cmpct.GetTxCount();
    m_txs.resize(txCount);

    // Fill in prefilled transactions
    uint16_t lastIndex = 0;
    for (const auto& pf : cmpct.prefilledTxs) {
        uint16_t absIndex = lastIndex + pf.index;
        if (absIndex >= txCount) {
            m_state = ReconstructionState::FAILED;
            m_error = "Prefilled transaction index out of bounds";
            return false;
        }
        m_txs[absIndex] = pf.tx;
        m_prefilledCount++;
        lastIndex = absIndex + 1;
    }

    // Build map of short ID -> transaction slot
    // Also attempt to find transactions in mempool
    size_t shortIdIdx = 0;
    for (size_t i = 0; i < txCount; i++) {
        if (m_txs[i]) {
            // Already filled (prefilled transaction)
            continue;
        }

        if (shortIdIdx >= cmpct.shortTxIds.size()) {
            m_state = ReconstructionState::FAILED;
            m_error = "Short ID count mismatch";
            return false;
        }

        uint64_t shortId = cmpct.shortTxIds[shortIdIdx++];

        // Try to find in mempool
        CTransactionRef tx = FindInMempool(shortId, mempool);
        if (tx) {
            m_txs[i] = tx;
            m_mempoolHits++;
        } else {
            // Record as missing
            m_missingShortIds[i] = shortId;
        }
    }

    // Check if complete
    if (m_missingShortIds.empty()) {
        return FinalizeBlock();
    }

    return true;
}

CTransactionRef CompactBlockReconstructor::FindInMempool(uint64_t shortId,
                                                          const mempool::Mempool* mempool)
{
    if (!mempool) {
        return nullptr;
    }

    // Search mempool for transaction with matching short ID
    std::vector<CTransactionRef> candidates;

    // Get all transactions from mempool and compute their short IDs
    auto txs = mempool->GetSortedTxs();
    for (const auto& tx : txs) {
        uint256 txid = tx->GetHash();
        uint64_t candidateShortId = ComputeShortTxId(txid, m_sipKey0, m_sipKey1);
        if (candidateShortId == shortId) {
            candidates.push_back(tx);
        }
    }

    // If exactly one match, use it
    if (candidates.size() == 1) {
        return candidates[0];
    }

    // Multiple matches = collision, cannot determine which is correct
    // Zero matches = not in mempool
    return nullptr;
}

bool CompactBlockReconstructor::AddTransactions(const BlockTransactions& txs)
{
    if (txs.blockHash != m_blockHash) {
        m_error = "Block hash mismatch";
        return false;
    }

    // Fill in missing transactions in order
    auto it = m_missingShortIds.begin();
    for (const auto& tx : txs.txs) {
        if (it == m_missingShortIds.end()) {
            // More transactions provided than missing
            break;
        }

        size_t idx = it->first;
        uint64_t expectedShortId = it->second;

        // Verify transaction matches expected short ID
        uint64_t actualShortId = ComputeShortTxId(tx->GetHash(), m_sipKey0, m_sipKey1);
        if (actualShortId != expectedShortId) {
            m_state = ReconstructionState::FAILED;
            m_error = "Transaction short ID mismatch";
            return false;
        }

        m_txs[idx] = tx;
        ++it;
    }

    // Remove filled entries from missing set
    for (auto mit = m_missingShortIds.begin(); mit != m_missingShortIds.end(); ) {
        if (m_txs[mit->first]) {
            mit = m_missingShortIds.erase(mit);
        } else {
            ++mit;
        }
    }

    // Check if complete
    if (m_missingShortIds.empty()) {
        return FinalizeBlock();
    }

    return true;
}

std::vector<uint16_t> CompactBlockReconstructor::GetMissingIndexes() const
{
    std::vector<uint16_t> indexes;
    indexes.reserve(m_missingShortIds.size());

    for (const auto& [idx, shortId] : m_missingShortIds) {
        indexes.push_back(static_cast<uint16_t>(idx));
    }

    return indexes;
}

std::shared_ptr<CBlock> CompactBlockReconstructor::GetBlock() const
{
    if (m_state != ReconstructionState::COMPLETE) {
        return nullptr;
    }

    auto block = std::make_shared<CBlock>();
    block->nVersion = m_header.nVersion;
    block->hashPrevBlock = m_header.hashPrevBlock;
    block->hashMerkleRoot = m_header.hashMerkleRoot;
    block->nTime = m_header.nTime;
    block->nBits = m_header.nBits;
    block->nNonce = m_header.nNonce;
    block->vtx = m_txs;

    return block;
}

bool CompactBlockReconstructor::FinalizeBlock()
{
    // Verify all transactions are present
    for (size_t i = 0; i < m_txs.size(); i++) {
        if (!m_txs[i]) {
            m_state = ReconstructionState::FAILED;
            m_error = "Missing transaction at index " + std::to_string(i);
            return false;
        }
    }

    // Verify merkle root
    std::vector<uint256> txHashes;
    txHashes.reserve(m_txs.size());
    for (const auto& tx : m_txs) {
        txHashes.push_back(tx->GetHash());
    }

    uint256 computedRoot = ComputeMerkleRoot(txHashes);
    if (computedRoot != m_header.hashMerkleRoot) {
        m_state = ReconstructionState::FAILED;
        m_error = "Merkle root mismatch";
        return false;
    }

    m_state = ReconstructionState::COMPLETE;
    return true;
}

} // namespace blocksync
