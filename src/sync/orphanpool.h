// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_SYNC_ORPHANPOOL_H
#define INTCOIN_SYNC_ORPHANPOOL_H

#include <primitives/block.h>
#include <primitives/uint256.h>

#include <chrono>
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
 * An orphan block waiting for its parent.
 */
struct OrphanBlock {
    CBlock block;
    uint64_t fromPeer;
    std::chrono::steady_clock::time_point timeReceived;
    uint256 parentHash;  // The missing parent block hash

    OrphanBlock() = default;
    OrphanBlock(const CBlock& blk, uint64_t peer)
        : block(blk)
        , fromPeer(peer)
        , timeReceived(std::chrono::steady_clock::now())
        , parentHash(blk.hashPrevBlock)
    {}
};

/**
 * Pool of orphan blocks.
 *
 * Stores blocks that arrive before their parent block. When the parent
 * is received, orphans can be retrieved and processed.
 *
 * Thread-safe with internal mutex.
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

private:
    /**
     * Remove oldest orphan to make room for new one.
     * Called internally when pool is full.
     */
    void EvictOldest();

    mutable std::mutex m_mutex;

    // Primary storage: block hash -> orphan
    std::map<uint256, OrphanBlock> m_orphans;

    // Index: parent hash -> set of orphan block hashes
    std::map<uint256, std::set<uint256>> m_orphansByParent;

    // Index: peer ID -> set of orphan block hashes
    std::map<uint64_t, std::set<uint256>> m_orphansByPeer;
};

} // namespace blocksync

#endif // INTCOIN_SYNC_ORPHANPOOL_H
