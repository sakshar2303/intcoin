// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_SYNC_ORPHANPOOL_H
#define INTCOIN_SYNC_ORPHANPOOL_H

#include <primitives/block.h>
#include <primitives/uint256.h>

#include <chrono>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <vector>

namespace blocksync {

/**
 * Maximum number of orphan blocks to store.
 */
static constexpr size_t MAX_ORPHAN_BLOCKS = 100;

/**
 * Maximum size of a single orphan block in bytes.
 *
 * SECURITY: Prevents memory exhaustion from oversized orphan blocks.
 * With Dilithium5 signatures (4627 bytes each), blocks with many transactions
 * can be several MB. Limit to 4MB per block (matches typical block size limits).
 *
 * 100 blocks * 4MB = 400MB maximum orphan pool size.
 */
static constexpr size_t MAX_ORPHAN_BLOCK_SIZE = 4 * 1024 * 1024;

/**
 * Maximum age for orphan blocks (20 minutes).
 */
static constexpr auto MAX_ORPHAN_AGE = std::chrono::minutes(20);

/**
 * Default expiration check interval (5 minutes).
 */
static constexpr auto DEFAULT_EXPIRATION_INTERVAL = std::chrono::minutes(5);

/**
 * Eviction weights for (age, size) weighted eviction policy.
 * Higher weight = more influence on eviction score.
 */
static constexpr double EVICTION_AGE_WEIGHT = 1.0;
static constexpr double EVICTION_SIZE_WEIGHT = 0.5;

/**
 * Threshold for high-orphan peer callback (number of orphans per peer).
 */
static constexpr size_t HIGH_ORPHAN_PEER_THRESHOLD = 10;

/**
 * An orphan block waiting for its parent.
 */
struct OrphanBlock {
    CBlock block;
    uint64_t fromPeer;
    std::chrono::steady_clock::time_point timeReceived;
    uint256 parentHash;  // The missing parent block hash
    size_t blockSize;    // Cached serialized size for memory tracking

    OrphanBlock() : fromPeer(0), blockSize(0) {}
    OrphanBlock(const CBlock& blk, uint64_t peer, size_t size = 0)
        : block(blk)
        , fromPeer(peer)
        , timeReceived(std::chrono::steady_clock::now())
        , parentHash(blk.hashPrevBlock)
        , blockSize(size)
    {}
};

/**
 * Statistics about the orphan pool.
 */
struct OrphanPoolStats {
    size_t count;              // Number of orphans
    size_t totalMemoryUsage;   // Total memory used by orphan blocks
    size_t peakMemoryUsage;    // Peak memory usage observed
    size_t uniqueParents;      // Number of unique parent hashes
    size_t uniquePeers;        // Number of unique peers with orphans
    size_t longestChain;       // Longest chain of orphans waiting for same parent
    uint64_t highestOrphanPeer; // Peer with most orphans (0 if none)
    size_t highestOrphanCount; // Count for that peer
};

/**
 * Callback type for orphan expiration notifications.
 * Parameters: block hash, peer ID, age in seconds
 */
using OnExpiredOrphanCallback = std::function<void(const uint256&, uint64_t, int64_t)>;

/**
 * Callback type for high-orphan peer notifications.
 * Parameters: peer ID, orphan count
 */
using OnHighOrphanPeerCallback = std::function<void(uint64_t, size_t)>;

/**
 * Pool of orphan blocks.
 *
 * Stores blocks that arrive before their parent block. When the parent
 * is received, orphans can be retrieved and processed.
 *
 * Thread-safe with internal mutex.
 *
 * Features:
 * - Weighted eviction policy (age + size)
 * - Automatic expiration with callbacks
 * - Orphan chain tracking for parent prioritization
 * - Memory statistics and peak tracking
 * - Per-peer orphan counting for reputation integration
 */
class OrphanPool {
public:
    OrphanPool() = default;
    ~OrphanPool() = default;

    // Non-copyable
    OrphanPool(const OrphanPool&) = delete;
    OrphanPool& operator=(const OrphanPool&) = delete;

    /**
     * Add an orphan block to the pool.
     *
     * @param block     The orphan block
     * @param fromPeer  ID of the peer that sent the block
     * @return True if added, false if already exists or pool is full
     */
    bool AddOrphan(const CBlock& block, uint64_t fromPeer);

    /**
     * Get all orphans waiting for a specific parent.
     *
     * @param parentHash  Hash of the parent block
     * @return Vector of orphan blocks waiting for this parent
     */
    std::vector<OrphanBlock> GetOrphansForParent(const uint256& parentHash) const;

    /**
     * Remove a specific orphan block.
     *
     * @param blockHash  Hash of the orphan block to remove
     * @return True if removed, false if not found
     */
    bool RemoveOrphan(const uint256& blockHash);

    /**
     * Remove all orphans received from a specific peer.
     *
     * Call this when a peer disconnects to clean up its orphans.
     *
     * @param peerId  ID of the peer
     * @return Number of orphans removed
     */
    size_t RemoveOrphansForPeer(uint64_t peerId);

    /**
     * Remove orphans older than MAX_ORPHAN_AGE.
     *
     * @return Number of orphans removed
     */
    size_t ExpireOldOrphans();

    /**
     * Get the number of orphans in the pool.
     */
    size_t Size() const;

    /**
     * Check if an orphan exists.
     *
     * @param blockHash  Hash of the block to check
     * @return True if the orphan exists
     */
    bool Contains(const uint256& blockHash) const;

    /**
     * Get a specific orphan block.
     *
     * @param blockHash  Hash of the block to get
     * @return The orphan block, or nullopt if not found
     */
    std::optional<OrphanBlock> GetOrphan(const uint256& blockHash) const;

    /**
     * Clear all orphans.
     */
    void Clear();

    // ========================================================================
    // Expiration and callbacks
    // ========================================================================

    /**
     * Set the expiration interval for automatic expiration.
     * Call CheckExpiration() periodically at this interval.
     *
     * @param interval  Expiration check interval
     */
    void SetExpirationInterval(std::chrono::seconds interval);

    /**
     * Get the expiration interval.
     */
    std::chrono::seconds GetExpirationInterval() const;

    /**
     * Set callback for orphan expiration notifications.
     *
     * @param callback  Function called when an orphan expires
     */
    void SetOnExpiredOrphan(OnExpiredOrphanCallback callback);

    /**
     * Set callback for high-orphan peer notifications.
     *
     * @param callback  Function called when a peer exceeds orphan threshold
     * @param threshold Number of orphans that triggers the callback
     */
    void SetOnHighOrphanPeer(OnHighOrphanPeerCallback callback, size_t threshold = HIGH_ORPHAN_PEER_THRESHOLD);

    /**
     * Check for expired orphans and call callback for each.
     * This should be called periodically (at expiration interval).
     *
     * @return Number of orphans expired
     */
    size_t CheckExpiration();

    // ========================================================================
    // Orphan chain tracking
    // ========================================================================

    /**
     * Get the length of the orphan chain waiting for a specific parent.
     * This counts how many orphans would be unlocked by providing this parent.
     *
     * @param parentHash  Hash of the missing parent block
     * @return Number of orphans waiting for this parent
     */
    size_t GetOrphanChainLength(const uint256& parentHash) const;

    /**
     * Get parent hashes sorted by chain length (longest first).
     * Useful for prioritizing which parents to request.
     *
     * @param maxParents  Maximum number of parents to return (0 = all)
     * @return Vector of (parent hash, chain length) pairs
     */
    std::vector<std::pair<uint256, size_t>> GetParentsByChainLength(size_t maxParents = 0) const;

    // ========================================================================
    // Memory statistics
    // ========================================================================

    /**
     * Get total memory usage of all orphan blocks.
     *
     * @return Memory usage in bytes
     */
    size_t GetMemoryUsage() const;

    /**
     * Get detailed statistics about the orphan pool.
     *
     * @return OrphanPoolStats structure
     */
    OrphanPoolStats GetOrphanStats() const;

    /**
     * Reset peak memory usage tracking.
     */
    void ResetPeakMemoryUsage();

    // ========================================================================
    // Peer reputation integration
    // ========================================================================

    /**
     * Get the number of orphans from a specific peer.
     *
     * @param peerId  Peer ID
     * @return Number of orphans from this peer
     */
    size_t GetOrphanCountByPeer(uint64_t peerId) const;

    /**
     * Get all peers with their orphan counts.
     *
     * @return Map of peer ID -> orphan count
     */
    std::map<uint64_t, size_t> GetOrphanCountsByPeer() const;

private:
    /**
     * Calculate eviction score for an orphan.
     * Higher score = more likely to be evicted.
     *
     * Score combines age and size:
     *   score = (age_seconds * AGE_WEIGHT) + (size_kb * SIZE_WEIGHT)
     *
     * @param orphan  The orphan block
     * @return Eviction score
     */
    double CalculateEvictionScore(const OrphanBlock& orphan) const;

    /**
     * Evict the orphan with highest eviction score.
     * Called internally when pool is full.
     */
    void EvictHighestScore();

    /**
     * Internal helper to remove an orphan from all indices.
     * Caller must hold m_mutex. Does NOT erase from m_orphans.
     *
     * @param blockHash  Hash of the orphan block
     * @param orphan     Reference to the orphan being removed
     */
    void RemoveFromIndices(const uint256& blockHash, const OrphanBlock& orphan);

    /**
     * Update memory tracking when adding an orphan.
     *
     * @param size  Size of the added orphan
     */
    void TrackMemoryAdd(size_t size);

    /**
     * Update memory tracking when removing an orphan.
     *
     * @param size  Size of the removed orphan
     */
    void TrackMemoryRemove(size_t size);

    mutable std::mutex m_mutex;

    // Primary storage: block hash -> orphan
    std::map<uint256, OrphanBlock> m_orphans;

    // Index: parent hash -> set of orphan block hashes
    std::map<uint256, std::set<uint256>> m_orphansByParent;

    // Index: peer ID -> set of orphan block hashes
    std::map<uint64_t, std::set<uint256>> m_orphansByPeer;

    // Memory tracking
    size_t m_totalMemoryUsage{0};
    size_t m_peakMemoryUsage{0};

    // Expiration settings
    std::chrono::seconds m_expirationInterval{std::chrono::duration_cast<std::chrono::seconds>(DEFAULT_EXPIRATION_INTERVAL)};

    // Callbacks
    OnExpiredOrphanCallback m_onExpiredOrphan;
    OnHighOrphanPeerCallback m_onHighOrphanPeer;
    size_t m_highOrphanPeerThreshold{HIGH_ORPHAN_PEER_THRESHOLD};
};

} // namespace blocksync

#endif // INTCOIN_SYNC_ORPHANPOOL_H
