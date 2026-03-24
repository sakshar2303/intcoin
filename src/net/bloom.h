// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_NET_BLOOM_H
#define INTCOIN_NET_BLOOM_H

#include <primitives/block.h>
#include <primitives/transaction.h>
#include <primitives/uint256.h>
#include <script/script.h>
#include <util/serialize.h>

#include <cstdint>
#include <set>
#include <vector>

namespace net {

// ============================================================================
// Bloom Filter Constants (BIP 37)
// ============================================================================

/**
 * Maximum size of a bloom filter (in bytes).
 * 36000 bytes = 36KB = ~20 elements/byte target
 */
constexpr size_t MAX_BLOOM_FILTER_SIZE = 36000;

/**
 * Maximum number of hash functions.
 */
constexpr uint32_t MAX_HASH_FUNCS = 50;

/**
 * Bloom filter update flags.
 */
enum BloomUpdateFlags : uint8_t {
    BLOOM_UPDATE_NONE = 0,              // Don't update filter on match
    BLOOM_UPDATE_ALL = 1,               // Add outpoint to filter on match
    BLOOM_UPDATE_P2PUBKEY_ONLY = 2,     // Only add if output is P2PK or P2MS
    BLOOM_UPDATE_MASK = 3
};

// ============================================================================
// Bloom Filter (BIP 37)
// ============================================================================

/**
 * Bloom filter for SPV clients.
 *
 * Allows lightweight clients to request only transactions relevant to them,
 * with tunable false positive rates for privacy/bandwidth tradeoff.
 *
 * Reference: BIP 37 (https://bips.xyz/37)
 */
class CBloomFilter {
public:
    /**
     * Default constructor - empty filter.
     */
    CBloomFilter();

    /**
     * Create a bloom filter with specified parameters.
     *
     * @param nElements  Expected number of elements
     * @param nFPRate  Desired false positive rate (e.g., 0.0001 = 0.01%)
     * @param nTweak  Random tweak for hash functions (to prevent fingerprinting)
     * @param flags  Update flags (how to update filter on match)
     */
    CBloomFilter(unsigned int nElements, double nFPRate, unsigned int nTweak,
                 BloomUpdateFlags flags = BLOOM_UPDATE_ALL);

    /**
     * Serialization.
     */
    SERIALIZE_METHODS(CBloomFilter, obj) {
        READWRITE(obj.vData);
        READWRITE(obj.nHashFuncs);
        READWRITE(obj.nTweak);
        READWRITE(obj.nFlags);
    }

    /**
     * Add data to the filter.
     */
    void insert(const std::vector<uint8_t>& data);
    void insert(const uint256& hash);
    void insert(const COutPoint& outpoint);

    /**
     * Check if data might be in the filter.
     *
     * @return true if data might be in filter, false if definitely not
     */
    bool contains(const std::vector<uint8_t>& data) const;
    bool contains(const uint256& hash) const;
    bool contains(const COutPoint& outpoint) const;

    /**
     * Check if a transaction matches the filter (const, no update).
     *
     * Use this for relay filtering where we only need to check membership
     * without updating the filter. Thread-safe when filter is not being
     * modified concurrently.
     *
     * @param tx  Transaction to check
     * @return true if transaction matches filter
     */
    bool IsRelevant(const CTransaction& tx) const;

    /**
     * Check if a transaction matches the filter and update.
     *
     * Updates the filter based on nFlags if there's a match.
     * Use this for merkle block construction where BIP37 requires updates.
     *
     * @param tx  Transaction to check
     * @return true if transaction matches filter
     */
    bool IsRelevantAndUpdate(const CTransaction& tx);

    /**
     * Clear the filter.
     */
    void clear();

    /**
     * Check if filter is valid (not empty, reasonable parameters).
     */
    bool IsValid() const;

    /**
     * Check if filter is empty (all zeros).
     */
    bool isEmpty() const;

    /**
     * Check if filter is full (all ones).
     * A full filter matches everything (no privacy benefit).
     */
    bool isFull() const;

    /**
     * Get filter size in bytes.
     */
    size_t GetSize() const { return vData.size(); }

    /**
     * Get number of hash functions.
     */
    uint32_t GetHashFuncs() const { return nHashFuncs; }

    /**
     * Get filter tweak.
     */
    uint32_t GetTweak() const { return nTweak; }

    /**
     * Get update flags.
     */
    uint8_t GetFlags() const { return nFlags; }

    /**
     * Calculate optimal filter size for given parameters.
     *
     * @param nElements  Number of elements
     * @param nFPRate  False positive rate
     * @return Filter size in bytes
     */
    static size_t ComputeFilterSize(unsigned int nElements, double nFPRate);

    /**
     * Calculate optimal number of hash functions.
     *
     * @param nFilterBytes  Filter size in bytes
     * @param nElements  Number of elements
     * @return Number of hash functions
     */
    static uint32_t ComputeHashFuncs(size_t nFilterBytes, unsigned int nElements);

private:
    /**
     * Compute hash at given index.
     */
    uint32_t Hash(unsigned int nHashNum, const std::vector<uint8_t>& data) const;

    std::vector<uint8_t> vData;
    uint32_t nHashFuncs{0};
    uint32_t nTweak{0};
    uint8_t nFlags{BLOOM_UPDATE_NONE};
};

// ============================================================================
// Rolling Bloom Filter
// ============================================================================

/**
 * Rolling bloom filter for recently seen items.
 *
 * A probabilistic data structure that supports both inserts and deletions
 * (approximately) by using multiple generations. Used for tracking recently
 * announced transactions.
 */
class CRollingBloomFilter {
public:
    /**
     * Create a rolling bloom filter.
     *
     * @param nElements  Max elements in each generation
     * @param nFPRate  False positive rate
     */
    CRollingBloomFilter(unsigned int nElements, double nFPRate);

    /**
     * Insert an item.
     */
    void insert(const uint256& hash);

    /**
     * Check if item was recently inserted.
     */
    bool contains(const uint256& hash) const;

    /**
     * Reset the filter.
     */
    void reset();

private:
    int nGeneration{1};
    int nEntriesPerGeneration{0};
    int nEntriesThisGeneration{0};

    // Use 2 generations for approximate deletion
    CBloomFilter filterGeneration1;
    CBloomFilter filterGeneration2;

    void Roll();
};

// ============================================================================
// Merkle Block (BIP 37)
// ============================================================================

/**
 * Merkle block - block header + partial merkle tree for matched transactions.
 *
 * Allows SPV clients to verify that transactions are in a block without
 * downloading the full block.
 */
class CMerkleBlock {
public:
    CBlockHeader header;
    std::vector<std::pair<uint32_t, uint256>> vMatchedTxn;  // (index, txid)

    // Partial merkle tree
    std::vector<uint256> vTxHashes;
    std::vector<bool> vBits;

    CMerkleBlock() = default;

    /**
     * Create merkle block from block and bloom filter.
     *
     * @param block  Full block
     * @param filter  Bloom filter to match transactions
     */
    CMerkleBlock(const CBlock& block, CBloomFilter& filter);

    /**
     * Create merkle block for specific transactions.
     *
     * @param block  Full block
     * @param txids  Set of txids to include
     */
    CMerkleBlock(const CBlock& block, const std::set<uint256>& txids);

    /**
     * Serialization - using separate Serialize/Unserialize for bit packing.
     */
    template<typename Stream>
    void Serialize(Stream& s) const {
        ::Serialize(s, header);
        ::Serialize(s, vTxHashes);
        uint32_t nBits = static_cast<uint32_t>(vBits.size());
        ::Serialize(s, nBits);
        // Pack bits into bytes
        std::vector<uint8_t> bytes((nBits + 7) / 8, 0);
        for (size_t i = 0; i < nBits; ++i) {
            if (vBits[i]) {
                bytes[i / 8] |= (1 << (i % 8));
            }
        }
        ::Serialize(s, bytes);
    }

    template<typename Stream>
    void Unserialize(Stream& s) {
        ::Unserialize(s, header);
        ::Unserialize(s, vTxHashes);
        uint32_t nBits;
        ::Unserialize(s, nBits);
        std::vector<uint8_t> bytes;
        ::Unserialize(s, bytes);
        vBits.resize(nBits);
        for (size_t i = 0; i < nBits; ++i) {
            vBits[i] = (bytes[i / 8] >> (i % 8)) & 1;
        }
    }

    /**
     * Extract matched transactions and verify merkle proof.
     *
     * @param vMatch  Output: matched transaction hashes
     * @return Computed merkle root (should match header.hashMerkleRoot)
     */
    uint256 ExtractMatches(std::vector<uint256>& vMatch) const;

private:
    void TraverseAndBuild(int height, uint32_t pos,
                          const std::vector<uint256>& vTxid,
                          const std::vector<bool>& vMatch);

    uint256 TraverseAndExtract(int height, uint32_t& pos, uint32_t& nBitsUsed,
                               uint32_t& nHashUsed,
                               std::vector<uint256>& vMatch) const;

    uint32_t CalcTreeWidth(int height) const;
};

} // namespace net

#endif // INTCOIN_NET_BLOOM_H
