// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_CONSENSUS_VERSIONBITS_H
#define INTCOIN_CONSENSUS_VERSIONBITS_H

#include <consensus/deployment.h>
#include <consensus/params.h>
#include <primitives/uint256.h>

#include <map>
#include <memory>

// Forward declarations
namespace storage {
    class CBlockIndex;
}

namespace Consensus {

/**
 * Abstract interface for accessing block chain state.
 *
 * This allows version bits logic to work without direct dependency
 * on the full CBlockIndex implementation.
 */
class IChainState {
public:
    virtual ~IChainState() = default;

    /** Get block at given height, or nullptr if not available */
    virtual const storage::CBlockIndex* GetAncestor(const storage::CBlockIndex* pindex, int height) const = 0;

    /** Get median time past for block */
    virtual int64_t GetMedianTimePast(const storage::CBlockIndex* pindex) const = 0;
};

/**
 * Version bits state tracker.
 *
 * Computes and caches deployment states for efficient lookups.
 * Uses BIP 9 state machine logic with BIP 8 height-based activation option.
 */
class VersionBitsState {
public:
    /**
     * Compute the state of a deployment at a given block.
     *
     * @param pindexPrev The block before the one being validated
     * @param params Consensus parameters including deployments
     * @param pos Which deployment to check
     * @param chainState Interface for chain traversal
     * @return Current deployment state
     */
    static DeploymentState GetState(
        const storage::CBlockIndex* pindexPrev,
        const Params& params,
        DeploymentPos pos,
        const IChainState& chainState);

    /**
     * Get the start height of the current signaling period.
     *
     * @param pindexPrev The block before the one being validated
     * @param params Consensus parameters
     * @return Height of first block in current period
     */
    static int GetPeriodStart(
        const storage::CBlockIndex* pindexPrev,
        const Params& params);

    /**
     * Count signaling blocks in current period.
     *
     * @param pindexPrev The block before the one being validated
     * @param params Consensus parameters
     * @param pos Which deployment to count
     * @param chainState Interface for chain traversal
     * @return Number of blocks signaling support
     */
    static int CountSignals(
        const storage::CBlockIndex* pindexPrev,
        const Params& params,
        DeploymentPos pos,
        const IChainState& chainState);

    /**
     * Get statistics for a deployment.
     */
    struct Statistics {
        int period;             // Blocks per signaling period
        int threshold;          // Required signals for lock-in
        int elapsed;            // Blocks elapsed in current period
        int count;              // Signaling blocks in current period
        bool possible;          // Can still achieve threshold this period
    };

    static Statistics GetStatistics(
        const storage::CBlockIndex* pindexPrev,
        const Params& params,
        DeploymentPos pos,
        const IChainState& chainState);

    /**
     * Clear cached state (call when chain is reorganized).
     */
    static void ClearCache();

    /**
     * Clear cache entries for heights above the given height.
     * Call during reorganization to invalidate affected cache entries.
     */
    static void InvalidateCacheAboveHeight(int32_t height);

    /**
     * Get cache statistics for monitoring.
     */
    struct CacheStats {
        size_t period_cache_size;      // Entries in period boundary cache
        size_t tip_cache_size;         // Entries in tip cache
        uint64_t cache_hits;           // Successful cache lookups
        uint64_t cache_misses;         // Cache misses requiring computation
    };

    static CacheStats GetCacheStats();

private:
    /** Cache key: (period_start_height, deployment_pos) -> state at period start */
    static std::map<std::pair<int32_t, DeploymentPos>, DeploymentState> s_period_cache;

    /** Tip cache: (block_hash, deployment_pos) -> state for recent blocks */
    static std::map<std::pair<uint256, DeploymentPos>, DeploymentState> s_cache;

    /** Cache statistics */
    static uint64_t s_cache_hits;
    static uint64_t s_cache_misses;

    /** Compute state at a period boundary (for caching) */
    static DeploymentState ComputeStateAtPeriodBoundary(
        int32_t periodStartHeight,
        const Params& params,
        DeploymentPos pos,
        const IChainState& chainState,
        const storage::CBlockIndex* pindexPrev);
};

/**
 * Compute script verification flags based on deployment states.
 *
 * This function returns the appropriate SCRIPT_VERIFY_* flags for a given
 * block height and deployment states. It enables gradual activation of
 * new script rules via softforks.
 *
 * @param pindexPrev Previous block index
 * @param params Consensus parameters
 * @param chainState Interface for chain traversal
 * @return Combined script verification flags
 */
uint32_t GetScriptFlags(
    const storage::CBlockIndex* pindexPrev,
    const Params& params,
    const IChainState* chainState = nullptr);

/**
 * Compute block version with appropriate version bits signaling.
 *
 * Called by miners to create blocks that signal support for deployments.
 *
 * @param pindexPrev Previous block index
 * @param params Consensus parameters
 * @param chainState Interface for chain traversal
 * @return Block version with signaling bits
 */
int32_t ComputeBlockVersion(
    const storage::CBlockIndex* pindexPrev,
    const Params& params,
    const IChainState& chainState);

/**
 * Check for unknown version bits in a block and log warnings.
 *
 * This should be called when connecting new blocks to detect potential
 * soft forks that our software doesn't know about. During IBD, warnings
 * are suppressed to avoid log spam - we'll check properly once synced.
 *
 * @param nVersion Block version to check
 * @param height Block height (for logging)
 * @param hash Block hash (for logging)
 * @param params Consensus parameters with deployment definitions
 * @return Number of unknown bits detected
 */
int WarnUnknownVersionBits(int32_t nVersion, int height, const uint256& hash, const Params& params);

/**
 * Warn about unknown version bits in a block header.
 * Overload without params - checks against no known bits.
 *
 * @param nVersion Block version to check
 * @param height Block height (for logging)
 * @param hash Block hash (for logging)
 * @return Number of unknown bits detected
 */
int WarnUnknownVersionBits(int32_t nVersion, int height, const uint256& hash);

/**
 * Check if a block version signals unknown rules (BIP9 style).
 *
 * @param nVersion Block version to check
 * @param params Consensus parameters with deployment definitions
 * @return true if version has bits we don't recognize
 */
bool HasUnknownVersionBits(int32_t nVersion, const Params& params);

/**
 * Check if a block version signals unknown rules (BIP9 style).
 * Overload without params - treats all bits as unknown.
 *
 * @param nVersion Block version to check
 * @return true if version has any signaling bits set
 */
bool HasUnknownVersionBits(int32_t nVersion);

} // namespace Consensus

#endif // INTCOIN_CONSENSUS_VERSIONBITS_H
