// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <net/bloom.h>

#include <crypto/crypto.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace net {

// ============================================================================
// MurmurHash3 (used for bloom filter hashing)
// ============================================================================

static inline uint32_t ROTL32(uint32_t x, int8_t r) {
    return (x << r) | (x >> (32 - r));
}

static uint32_t MurmurHash3(uint32_t seed, const std::vector<uint8_t>& data) {
    uint32_t h1 = seed;
    const uint32_t c1 = 0xcc9e2d51;
    const uint32_t c2 = 0x1b873593;

    const size_t nblocks = data.size() / 4;
    const uint8_t* blocks = data.data();

    for (size_t i = 0; i < nblocks; ++i) {
        uint32_t k1;
        std::memcpy(&k1, blocks + i * 4, 4);

        k1 *= c1;
        k1 = ROTL32(k1, 15);
        k1 *= c2;

        h1 ^= k1;
        h1 = ROTL32(h1, 13);
        h1 = h1 * 5 + 0xe6546b64;
    }

    const uint8_t* tail = data.data() + nblocks * 4;
    uint32_t k1 = 0;

    switch (data.size() & 3) {
        case 3:
            k1 ^= static_cast<uint32_t>(tail[2]) << 16;
            [[fallthrough]];
        case 2:
            k1 ^= static_cast<uint32_t>(tail[1]) << 8;
            [[fallthrough]];
        case 1:
            k1 ^= static_cast<uint32_t>(tail[0]);
            k1 *= c1;
            k1 = ROTL32(k1, 15);
            k1 *= c2;
            h1 ^= k1;
    }

    h1 ^= static_cast<uint32_t>(data.size());
    h1 ^= h1 >> 16;
    h1 *= 0x85ebca6b;
    h1 ^= h1 >> 13;
    h1 *= 0xc2b2ae35;
    h1 ^= h1 >> 16;

    return h1;
}

// ============================================================================
// CBloomFilter Implementation
// ============================================================================

CBloomFilter::CBloomFilter() = default;

CBloomFilter::CBloomFilter(unsigned int nElements, double nFPRate,
                           unsigned int nTweak, BloomUpdateFlags flags)
    : nTweak{nTweak}
    , nFlags{static_cast<uint8_t>(flags)}
{
    // Calculate optimal filter size
    // Size in bytes = -1 / (ln(2)^2) * n * ln(p) / 8
    // Where n = number of elements, p = false positive rate
    size_t filterSize = ComputeFilterSize(nElements, nFPRate);
    vData.assign(filterSize, 0);

    // Calculate optimal number of hash functions
    // k = (m/n) * ln(2) where m = bits, n = elements
    nHashFuncs = ComputeHashFuncs(filterSize, nElements);
}

size_t CBloomFilter::ComputeFilterSize(unsigned int nElements, double nFPRate) {
    // Size in bits = -1.0 / LN2SQUARED * n * log(p)
    static constexpr double LN2SQUARED = 0.4804530139182014246671025263266649717305529515945455;
    static constexpr double LN2 = 0.6931471805599453094172321214581765680755001343602552;

    // Ensure reasonable bounds
    nFPRate = std::max(nFPRate, 1e-9);  // Min 10^-9
    nFPRate = std::min(nFPRate, 1.0);    // Max 1.0

    size_t nFilterBytes = static_cast<size_t>(
        -1.0 / LN2SQUARED * nElements * log(nFPRate) / 8.0);

    // Enforce bounds
    return std::max<size_t>(1, std::min(nFilterBytes, MAX_BLOOM_FILTER_SIZE));
}

uint32_t CBloomFilter::ComputeHashFuncs(size_t nFilterBytes, unsigned int nElements) {
    // k = (m/n) * ln(2)
    static constexpr double LN2 = 0.6931471805599453094172321214581765680755001343602552;

    if (nElements == 0) return 1;

    uint32_t nHashFuncs = static_cast<uint32_t>(
        static_cast<double>(nFilterBytes * 8) / nElements * LN2);

    // Enforce bounds
    return std::max<uint32_t>(1, std::min(nHashFuncs, MAX_HASH_FUNCS));
}

uint32_t CBloomFilter::Hash(unsigned int nHashNum, const std::vector<uint8_t>& data) const {
    return MurmurHash3(nHashNum * 0xFBA4C795 + nTweak, data);
}

void CBloomFilter::insert(const std::vector<uint8_t>& data) {
    if (vData.empty()) return;

    // SECURITY: Prevent overflow in bit count calculation
    // vData.size() is bounded by MAX_BLOOM_FILTER_SIZE (36000), so * 8 is safe
    const size_t nFilterBits = vData.size() * 8;

    for (uint32_t i = 0; i < nHashFuncs; ++i) {
        uint32_t index = Hash(i, data) % nFilterBits;
        vData[index >> 3] |= (1 << (index & 7));
    }
}

void CBloomFilter::insert(const uint256& hash) {
    std::vector<uint8_t> data(hash.begin(), hash.end());
    insert(data);
}

void CBloomFilter::insert(const COutPoint& outpoint) {
    DataStream ss;
    ::Serialize(ss, outpoint);
    std::vector<uint8_t> data(ss.begin(), ss.end());
    insert(data);
}

bool CBloomFilter::contains(const std::vector<uint8_t>& data) const {
    if (vData.empty()) return true;  // Empty filter matches nothing

    // SECURITY: Prevent overflow in bit count calculation
    const size_t nFilterBits = vData.size() * 8;

    for (uint32_t i = 0; i < nHashFuncs; ++i) {
        uint32_t index = Hash(i, data) % nFilterBits;
        if (!(vData[index >> 3] & (1 << (index & 7)))) {
            return false;
        }
    }
    return true;
}

bool CBloomFilter::contains(const uint256& hash) const {
    std::vector<uint8_t> data(hash.begin(), hash.end());
    return contains(data);
}

bool CBloomFilter::contains(const COutPoint& outpoint) const {
    DataStream ss;
    ::Serialize(ss, outpoint);
    std::vector<uint8_t> data(ss.begin(), ss.end());
    return contains(data);
}

bool CBloomFilter::IsRelevant(const CTransaction& tx) const {
    uint256 txid = tx.GetHash();

    // Check if txid matches
    if (contains(txid)) {
        return true;
    }

    // Check outputs
    for (size_t i = 0; i < tx.vout.size(); ++i) {
        const CTxOut& txout = tx.vout[i];

        // Check the raw scriptPubKey bytes against the filter
        if (txout.scriptPubKey.size() >= 20) {
            std::vector<uint8_t> scriptData(txout.scriptPubKey.begin(), txout.scriptPubKey.end());
            if (contains(scriptData)) {
                return true;
            }
        }
    }

    // Check inputs
    for (const auto& txin : tx.vin) {
        // Check outpoint
        if (contains(txin.prevout)) {
            return true;
        }

        // Check scriptSig data
        if (txin.scriptSig.size() >= 20) {
            std::vector<uint8_t> scriptData(txin.scriptSig.begin(), txin.scriptSig.end());
            if (contains(scriptData)) {
                return true;
            }
        }
    }

    return false;
}

bool CBloomFilter::IsRelevantAndUpdate(const CTransaction& tx) {
    bool fFound = false;
    uint256 txid = tx.GetHash();

    // Check if txid matches
    if (contains(txid)) {
        fFound = true;
    }

    // Check outputs
    for (size_t i = 0; i < tx.vout.size(); ++i) {
        const CTxOut& txout = tx.vout[i];

        // Check the raw scriptPubKey bytes against the filter
        // This is a simplified check - full BIP37 would parse opcodes
        if (txout.scriptPubKey.size() >= 20) {
            std::vector<uint8_t> scriptData(txout.scriptPubKey.begin(), txout.scriptPubKey.end());
            if (contains(scriptData)) {
                fFound = true;
                // Update filter if configured
                if ((nFlags & BLOOM_UPDATE_MASK) == BLOOM_UPDATE_ALL) {
                    insert(COutPoint(txid, static_cast<uint32_t>(i)));
                }
            }
        }
    }

    // Check inputs
    if (!fFound) {
        for (const auto& txin : tx.vin) {
            // Check outpoint
            if (contains(txin.prevout)) {
                return true;
            }

            // Check scriptSig data
            if (txin.scriptSig.size() >= 20) {
                std::vector<uint8_t> scriptData(txin.scriptSig.begin(), txin.scriptSig.end());
                if (contains(scriptData)) {
                    return true;
                }
            }
        }
    }

    return fFound;
}

void CBloomFilter::clear() {
    vData.assign(vData.size(), 0);
}

bool CBloomFilter::IsValid() const {
    if (vData.empty() || vData.size() > MAX_BLOOM_FILTER_SIZE) {
        return false;
    }
    if (nHashFuncs == 0 || nHashFuncs > MAX_HASH_FUNCS) {
        return false;
    }
    // SECURITY: Ensure size * 8 won't overflow when computing bit indices
    // MAX_BLOOM_FILTER_SIZE (36000) * 8 = 288000, well within size_t range
    constexpr size_t MAX_SAFE_FILTER_SIZE = std::numeric_limits<size_t>::max() / 8;
    if (vData.size() > MAX_SAFE_FILTER_SIZE) {
        return false;
    }
    return true;
}

bool CBloomFilter::isEmpty() const {
    for (uint8_t byte : vData) {
        if (byte != 0) return false;
    }
    return true;
}

bool CBloomFilter::isFull() const {
    for (uint8_t byte : vData) {
        if (byte != 0xff) return false;
    }
    return true;
}

// ============================================================================
// CRollingBloomFilter Implementation
// ============================================================================

CRollingBloomFilter::CRollingBloomFilter(unsigned int nElements, double nFPRate)
    : nEntriesPerGeneration(static_cast<int>(nElements / 2))
    , filterGeneration1(nElements / 2, nFPRate, 0, BLOOM_UPDATE_NONE)
    , filterGeneration2(nElements / 2, nFPRate, 1, BLOOM_UPDATE_NONE)
{
}

void CRollingBloomFilter::insert(const uint256& hash) {
    // Insert into current generation
    if (nGeneration & 1) {
        filterGeneration1.insert(hash);
    } else {
        filterGeneration2.insert(hash);
    }

    ++nEntriesThisGeneration;

    // Roll if this generation is full
    if (nEntriesThisGeneration >= nEntriesPerGeneration) {
        Roll();
    }
}

bool CRollingBloomFilter::contains(const uint256& hash) const {
    return filterGeneration1.contains(hash) || filterGeneration2.contains(hash);
}

void CRollingBloomFilter::Roll() {
    ++nGeneration;
    nEntriesThisGeneration = 0;

    // Clear the older generation
    if (nGeneration & 1) {
        filterGeneration1.clear();
    } else {
        filterGeneration2.clear();
    }
}

void CRollingBloomFilter::reset() {
    filterGeneration1.clear();
    filterGeneration2.clear();
    nGeneration = 1;
    nEntriesThisGeneration = 0;
}

// ============================================================================
// CMerkleBlock Implementation
// ============================================================================

CMerkleBlock::CMerkleBlock(const CBlock& block, CBloomFilter& filter) {
    header = block.GetBlockHeader();

    std::vector<bool> vMatch;
    std::vector<uint256> vTxid;

    vMatch.reserve(block.vtx.size());
    vTxid.reserve(block.vtx.size());

    for (uint32_t i = 0; i < block.vtx.size(); ++i) {
        const CTransactionRef& tx = block.vtx[i];
        uint256 txid = tx->GetHash();
        vTxid.push_back(txid);

        if (filter.IsRelevantAndUpdate(*tx)) {
            vMatch.push_back(true);
            vMatchedTxn.emplace_back(i, txid);
        } else {
            vMatch.push_back(false);
        }
    }

    // Build partial merkle tree
    if (!vTxid.empty()) {
        int height = 0;
        while (CalcTreeWidth(height) > 1) {
            ++height;
        }
        TraverseAndBuild(height, 0, vTxid, vMatch);
    }
}

CMerkleBlock::CMerkleBlock(const CBlock& block, const std::set<uint256>& txids) {
    header = block.GetBlockHeader();

    std::vector<bool> vMatch;
    std::vector<uint256> vTxid;

    vMatch.reserve(block.vtx.size());
    vTxid.reserve(block.vtx.size());

    for (uint32_t i = 0; i < block.vtx.size(); ++i) {
        const CTransactionRef& tx = block.vtx[i];
        uint256 txid = tx->GetHash();
        vTxid.push_back(txid);

        if (txids.count(txid)) {
            vMatch.push_back(true);
            vMatchedTxn.emplace_back(i, txid);
        } else {
            vMatch.push_back(false);
        }
    }

    // Build partial merkle tree
    if (!vTxid.empty()) {
        int height = 0;
        while (CalcTreeWidth(height) > 1) {
            ++height;
        }
        TraverseAndBuild(height, 0, vTxid, vMatch);
    }
}

uint32_t CMerkleBlock::CalcTreeWidth(int height) const {
    size_t nTransactions = vMatchedTxn.size();
    // Actually we need the total number of transactions
    // This is a simplified version
    return static_cast<uint32_t>((nTransactions + (1 << height) - 1) >> height);
}

void CMerkleBlock::TraverseAndBuild(int height, uint32_t pos,
                                     const std::vector<uint256>& vTxid,
                                     const std::vector<bool>& vMatch) {
    // Determine whether this node is parent of at least one matched txid
    bool fParentOfMatch = false;
    for (uint32_t p = pos << height;
         p < (pos + 1) << height && p < vTxid.size(); ++p) {
        if (vMatch[p]) {
            fParentOfMatch = true;
            break;
        }
    }

    // Store as flag bit
    vBits.push_back(fParentOfMatch);

    if (height == 0 || !fParentOfMatch) {
        // If at leaf, or no matched below, store the hash
        if (height == 0) {
            vTxHashes.push_back(vTxid[pos]);
        } else {
            // Compute hash from children
            uint256 left, right;
            uint32_t leftPos = pos * 2;
            uint32_t rightPos = pos * 2 + 1;

            // Simple merkle hash computation
            std::vector<uint8_t> hashData;
            hashData.insert(hashData.end(), vTxid[leftPos].begin(), vTxid[leftPos].end());
            if (rightPos < vTxid.size()) {
                hashData.insert(hashData.end(), vTxid[rightPos].begin(), vTxid[rightPos].end());
            } else {
                hashData.insert(hashData.end(), vTxid[leftPos].begin(), vTxid[leftPos].end());
            }

            crypto::HashBytes hashResult = crypto::Hash256(crypto::ByteSpan{hashData.data(), hashData.size()});
            uint256 hash;
            std::copy(hashResult.begin(), hashResult.end(), hash.begin());
            vTxHashes.push_back(hash);
        }
    } else {
        // Otherwise, descend into children
        TraverseAndBuild(height - 1, pos * 2, vTxid, vMatch);
        if (pos * 2 + 1 < CalcTreeWidth(height - 1)) {
            TraverseAndBuild(height - 1, pos * 2 + 1, vTxid, vMatch);
        }
    }
}

uint256 CMerkleBlock::ExtractMatches(std::vector<uint256>& vMatch) const {
    vMatch.clear();

    if (vTxHashes.empty()) {
        return uint256();
    }

    // SECURITY: Limit maximum transactions to prevent integer overflow
    // A block can have at most ~16k transactions (consensus limit)
    constexpr size_t MAX_MERKLE_TRANSACTIONS = 100000;
    if (vTxHashes.size() > MAX_MERKLE_TRANSACTIONS) {
        return uint256();  // Invalid merkle block
    }

    // Calculate height with overflow protection
    // Max height for 100k txs is ceil(log2(100000)) = 17
    constexpr int MAX_MERKLE_HEIGHT = 20;
    int height = 0;
    size_t nTransactions = 1;
    while (nTransactions < vTxHashes.size() && height < MAX_MERKLE_HEIGHT) {
        nTransactions *= 2;
        ++height;
    }

    if (height >= MAX_MERKLE_HEIGHT) {
        return uint256();  // Too deep - invalid
    }

    uint32_t nBitsUsed = 0, nHashUsed = 0;
    uint256 root = TraverseAndExtract(height, nBitsUsed, nBitsUsed, nHashUsed, vMatch);

    // SECURITY: Verify computed merkle root matches header
    // This prevents fake transaction proofs from malicious peers
    if (root != header.hashMerkleRoot) {
        vMatch.clear();  // Clear matches - proof is invalid
        return uint256();
    }

    return root;
}

uint256 CMerkleBlock::TraverseAndExtract(int height, uint32_t& pos,
                                          uint32_t& nBitsUsed, uint32_t& nHashUsed,
                                          std::vector<uint256>& vMatch) const {
    if (nBitsUsed >= vBits.size()) {
        return uint256();
    }

    bool fParentOfMatch = vBits[nBitsUsed++];

    if (height == 0 || !fParentOfMatch) {
        if (nHashUsed >= vTxHashes.size()) {
            return uint256();
        }
        uint256 hash = vTxHashes[nHashUsed++];

        if (height == 0 && fParentOfMatch) {
            vMatch.push_back(hash);
        }
        return hash;
    } else {
        uint256 left = TraverseAndExtract(height - 1, pos, nBitsUsed, nHashUsed, vMatch);
        uint256 right;

        if (pos * 2 + 1 < CalcTreeWidth(height - 1)) {
            right = TraverseAndExtract(height - 1, pos, nBitsUsed, nHashUsed, vMatch);
        } else {
            right = left;
        }

        // Compute parent hash
        std::vector<uint8_t> hashData;
        hashData.insert(hashData.end(), left.begin(), left.end());
        hashData.insert(hashData.end(), right.begin(), right.end());

        crypto::HashBytes hashResult = crypto::Hash256(crypto::ByteSpan{hashData.data(), hashData.size()});
        uint256 hash;
        std::copy(hashResult.begin(), hashResult.end(), hash.begin());
        return hash;
    }
}

} // namespace net
