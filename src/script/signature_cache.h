// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_SCRIPT_SIGNATURE_CACHE_H
#define INTCOIN_SCRIPT_SIGNATURE_CACHE_H

#include <primitives/uint256.h>
#include <script/interpreter.h>

#include <array>
#include <atomic>
#include <mutex>
#include <shared_mutex>
#include <unordered_set>
#include <vector>

namespace script {

/**
 * Cache entry key for signature verification results.
 *
 * The key is a hash of:
 * - The signature hash (what was signed)
 * - The public key
 * - The signature itself
 *
 * This ensures that the cache entry is unique to this specific
 * signature verification, preventing replay attacks where a valid
 * signature for one message is used for another.
 */
struct SignatureCacheEntry {
    uint256 hash;

    bool operator==(const SignatureCacheEntry& other) const {
        return hash == other.hash;
    }
};

/**
 * Hash function for SignatureCacheEntry in unordered containers.
 */
struct SignatureCacheHasher {
    size_t operator()(const SignatureCacheEntry& entry) const {
        // Use first 8 bytes of hash as bucket index
        // This is sufficient for hash table distribution
        uint64_t key;
        std::memcpy(&key, entry.hash.begin(), sizeof(key));
        return static_cast<size_t>(key);
    }
};

/**
 * Thread-safe cache for signature verification results.
 *
 * Dilithium5 signatures are expensive to verify (~4627 bytes each).
 * This cache stores successful verification results to avoid
 * re-verification during:
 * - Block reorgs (same transactions re-validated)
 * - Mempool re-acceptance after blocks
 * - RPC calls that re-verify signatures
 *
 * Cache design:
 * - Fixed size with random eviction (simple, fast)
 * - Thread-safe for concurrent access
 * - Only stores successes (failures are not cached)
 * - Uses SHA3-256 hash of (sighash || pubkey || signature) as key
 *
 * Security considerations:
 * - Cache entries include all inputs to verification
 * - Cannot be used to forge signatures for different data
 * - Random eviction prevents targeted cache pollution
 */
class SignatureCache {
public:
    /**
     * Create a signature cache with the specified maximum size.
     *
     * @param maxSize Maximum number of entries (default: 32000)
     */
    explicit SignatureCache(size_t maxSize = 32000);

    /**
     * Check if a signature verification is in the cache.
     *
     * @param entry Cache entry key (hash of sighash+pubkey+sig)
     * @return true if the signature was previously verified as valid
     */
    bool Contains(const SignatureCacheEntry& entry) const;

    /**
     * Add a successful signature verification to the cache.
     *
     * @param entry Cache entry key (hash of sighash+pubkey+sig)
     */
    void Insert(const SignatureCacheEntry& entry);

    /**
     * Clear all cached entries.
     */
    void Clear();

    /**
     * Cache statistics snapshot (copyable).
     */
    struct Stats {
        uint64_t hits{0};
        uint64_t misses{0};
        size_t size{0};
        size_t maxSize{0};
    };

    Stats GetStats() const;

    /**
     * Compute cache entry key from verification inputs.
     *
     * @param sighash The signature hash that was signed
     * @param pubkey The public key bytes
     * @param signature The signature bytes
     * @return Cache entry key
     */
    static SignatureCacheEntry ComputeEntry(
        const uint256& sighash,
        const std::vector<uint8_t>& pubkey,
        const std::vector<uint8_t>& signature);

private:
    mutable std::shared_mutex m_mutex;
    std::unordered_set<SignatureCacheEntry, SignatureCacheHasher> m_cache;
    size_t m_maxSize;

    // Internal atomic stats
    mutable std::atomic<uint64_t> m_hits{0};
    mutable std::atomic<uint64_t> m_misses{0};
};

/**
 * Global signature cache instance.
 *
 * This is used by the caching signature checker to avoid
 * re-verification of signatures across the node.
 */
SignatureCache& GetSignatureCache();

/**
 * Initialize the global signature cache.
 *
 * @param maxSize Maximum cache size
 */
void InitSignatureCache(size_t maxSize = 32000);

/**
 * Shutdown and clear the global signature cache.
 */
void ShutdownSignatureCache();

/**
 * Signature checker that uses the signature cache.
 *
 * Wraps TransactionSignatureChecker to check the cache before
 * performing expensive Dilithium5 verification, and caches
 * successful results.
 */
class CachingSignatureChecker : public TransactionSignatureChecker {
public:
    CachingSignatureChecker(const CTransaction* tx, unsigned int nIn, int64_t amount)
        : TransactionSignatureChecker(tx, nIn, amount) {}

    /**
     * Check signature with caching.
     *
     * 1. Compute cache key from inputs
     * 2. Check cache for existing valid entry
     * 3. If miss, verify signature using base class
     * 4. If valid, add to cache
     */
    bool CheckSignature(const std::vector<uint8_t>& signature,
                        const std::vector<uint8_t>& pubkey,
                        const uint256& sighash) const override;
};

} // namespace script

#endif // INTCOIN_SCRIPT_SIGNATURE_CACHE_H
