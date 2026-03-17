// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_STORAGE_IBD_OPTIMIZATIONS_H
#define INTCOIN_STORAGE_IBD_OPTIMIZATIONS_H

#include <sync/ibd.h>

#include <cstddef>
#include <cstdint>

namespace storage {

/**
 * IBD-aware storage optimization constants.
 *
 * These constants control cache allocation and pruning behavior during
 * Initial Block Download (IBD) to optimize sync performance.
 *
 * Rationale: During IBD, the node processes blocks sequentially and writes
 * extensively to the UTXO set. Allocating more cache to the active chainstate
 * reduces disk I/O and significantly speeds up synchronization.
 *
 * After IBD completes, the node switches to steady-state operation where
 * reads become more common (mempool validation, block validation), so cache
 * allocation is rebalanced.
 */

/**
 * Cache allocation percentage for IBD chainstate during IBD.
 *
 * During IBD, 95% of available cache is allocated to the active (IBD)
 * chainstate, leaving 5% for the snapshot chainstate (if AssumeUTXO is used).
 *
 * This aggressive allocation maximizes write throughput during sync.
 */
constexpr double IBD_CHAINSTATE_CACHE_PERCENT = 0.95;

/**
 * Cache allocation percentage for snapshot chainstate during IBD.
 *
 * When using AssumeUTXO, the snapshot chainstate gets minimal cache (5%)
 * during IBD since it's mostly idle until IBD catches up.
 */
constexpr double IBD_SNAPSHOT_CACHE_PERCENT = 0.05;

/**
 * Cache allocation percentage for active chainstate post-IBD.
 *
 * After IBD completes with AssumeUTXO, the roles reverse: the snapshot
 * chainstate becomes the active one serving queries, while the IBD
 * chainstate continues background validation.
 */
constexpr double POST_IBD_ACTIVE_CACHE_PERCENT = 0.95;

/**
 * Cache allocation percentage for background chainstate post-IBD.
 *
 * The background validation chainstate (former IBD chainstate) gets
 * minimal cache post-IBD.
 */
constexpr double POST_IBD_BACKGROUND_CACHE_PERCENT = 0.05;

/**
 * Pruning buffer increase during IBD (as a multiplier).
 *
 * During IBD, the prune target is increased by 10% to reduce the frequency
 * of pruning events. This is beneficial because:
 *
 * 1. Pruning triggers database compaction and disk I/O
 * 2. More frequent pruning can negate dbcache benefits
 * 3. The extra 10% is reclaimed after IBD completes
 *
 * Value: 1.10 means prune target is multiplied by 1.10 (10% increase)
 */
constexpr double IBD_PRUNE_BUFFER_MULTIPLIER = 1.10;

/**
 * Calculate cache size for a chainstate based on IBD state.
 *
 * @param totalCacheSize  Total available cache size in bytes
 * @param isIBDChainstate true if this is the chainstate performing IBD
 * @param isInIBD         true if currently in Initial Block Download
 * @return Cache size to allocate for this chainstate
 */
inline size_t CalculateChainstateCache(size_t totalCacheSize,
                                       bool isIBDChainstate,
                                       bool isInIBD)
{
    double percent;

    if (isInIBD) {
        // During IBD: favor IBD chainstate
        percent = isIBDChainstate ? IBD_CHAINSTATE_CACHE_PERCENT
                                  : IBD_SNAPSHOT_CACHE_PERCENT;
    } else {
        // Post-IBD: favor snapshot/active chainstate
        // Note: After IBD, the snapshot chainstate becomes active
        percent = isIBDChainstate ? POST_IBD_BACKGROUND_CACHE_PERCENT
                                  : POST_IBD_ACTIVE_CACHE_PERCENT;
    }

    return static_cast<size_t>(totalCacheSize * percent);
}

/**
 * Calculate adjusted prune target based on IBD state.
 *
 * During IBD, increases the prune target by 10% to reduce prune frequency.
 * This reduces disk I/O overhead and allows dbcache to be more effective.
 *
 * @param basePruneTarget  Base prune target in bytes
 * @return Adjusted prune target (larger during IBD)
 */
inline uint64_t CalculateIBDAwarePruneTarget(uint64_t basePruneTarget)
{
    if (basePruneTarget == 0) {
        // Pruning disabled
        return 0;
    }

    if (blocksync::IsInitialBlockDownload()) {
        // During IBD: increase prune target by 10%
        // This reduces prune events that would trigger I/O and negate dbcache benefits
        return static_cast<uint64_t>(basePruneTarget * IBD_PRUNE_BUFFER_MULTIPLIER);
    }

    return basePruneTarget;
}

/**
 * Check if cache rebalancing is needed based on IBD state transition.
 *
 * Call this periodically to detect when IBD completes and cache
 * allocation should be rebalanced.
 *
 * @param wasInIBD Previous IBD state
 * @param isInIBD  Current IBD state
 * @return true if cache should be rebalanced
 */
inline bool ShouldRebalanceCache(bool wasInIBD, bool isInIBD)
{
    // Rebalance when transitioning out of IBD
    return wasInIBD && !isInIBD;
}

/**
 * Cache allocation state for chainstate management.
 *
 * Tracks which chainstate should receive priority cache allocation
 * and handles transitions between IBD and post-IBD states.
 */
class ChainstateCache {
public:
    /**
     * Initialize cache allocation.
     *
     * @param totalCacheBytes Total cache available for all chainstates
     */
    explicit ChainstateCache(size_t totalCacheBytes)
        : m_totalCache(totalCacheBytes)
        , m_wasInIBD(blocksync::IsInitialBlockDownload())
    {
    }

    /**
     * Get cache size for IBD chainstate.
     *
     * This is the chainstate that syncs from genesis (or from a checkpoint).
     * During IBD it receives priority allocation.
     */
    size_t GetIBDChainstateCache() const
    {
        bool inIBD = blocksync::IsInitialBlockDownload();
        return CalculateChainstateCache(m_totalCache, true, inIBD);
    }

    /**
     * Get cache size for snapshot chainstate.
     *
     * This is the chainstate loaded from an AssumeUTXO snapshot.
     * Post-IBD it receives priority allocation.
     */
    size_t GetSnapshotChainstateCache() const
    {
        bool inIBD = blocksync::IsInitialBlockDownload();
        return CalculateChainstateCache(m_totalCache, false, inIBD);
    }

    /**
     * Check if cache needs rebalancing.
     *
     * Should be called periodically to detect IBD completion.
     * After calling, use UpdateState() to acknowledge the transition.
     *
     * @return true if cache allocation changed and should be reapplied
     */
    bool NeedsRebalancing() const
    {
        bool inIBD = blocksync::IsInitialBlockDownload();
        return ShouldRebalanceCache(m_wasInIBD, inIBD);
    }

    /**
     * Update internal IBD state tracking.
     *
     * Call this after rebalancing cache to acknowledge the state change.
     */
    void UpdateState()
    {
        m_wasInIBD = blocksync::IsInitialBlockDownload();
    }

    /**
     * Set total cache size.
     *
     * @param totalCacheBytes New total cache size
     */
    void SetTotalCache(size_t totalCacheBytes)
    {
        m_totalCache = totalCacheBytes;
    }

    /**
     * Get total cache size.
     */
    size_t GetTotalCache() const { return m_totalCache; }

private:
    size_t m_totalCache;
    bool m_wasInIBD;
};

} // namespace storage

#endif // INTCOIN_STORAGE_IBD_OPTIMIZATIONS_H
