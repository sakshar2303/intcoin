// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_POW_DIFFICULTY_H
#define INTCOIN_POW_DIFFICULTY_H

#include <primitives/block.h>
#include <consensus/params.h>
#include <primitives/uint256.h>

#include <functional>
#include <vector>

namespace mining {

/**
 * Digishield v3 difficulty adjustment algorithm.
 *
 * Digishield is designed to be resistant to time-warp attacks and provides
 * faster difficulty adjustment than traditional 2016-block retarget algorithms.
 *
 * Key parameters:
 * - Averaging window: 17 blocks
 * - Target spacing: 120 seconds (2 minutes)
 * - Max adjust down: 32%
 * - Max adjust up: 16%
 */

/**
 * Calculate the next difficulty target using Digishield v3.
 *
 * @param pindexLast The last block in the chain
 * @param params Consensus parameters
 * @param getBlockHeader Function to retrieve block headers by height
 * @return The new target as compact bits (nBits)
 */
uint32_t GetNextWorkRequired(
    const CBlockHeader* pindexLast,
    int nHeight,
    const Consensus::Params& params,
    std::function<CBlockHeader(int)> getBlockHeader);

/**
 * Calculate target from a window of block times.
 *
 * @param blockTimes Vector of timestamps from averaging window
 * @param prevTarget Previous target (from last block's nBits)
 * @param params Consensus parameters
 * @return New target as uint256
 */
uint256 CalculateDigishieldTarget(
    const std::vector<int64_t>& blockTimes,
    const uint256& prevTarget,
    const Consensus::Params& params);

/**
 * Calculate the average timespan from block timestamps.
 *
 * @param blockTimes Vector of timestamps (newest to oldest)
 * @return Average time between blocks in seconds
 */
int64_t CalculateAverageTimespan(const std::vector<int64_t>& blockTimes);

/**
 * Apply Digishield damping to prevent wild swings.
 *
 * @param actualTimespan Measured timespan
 * @param targetTimespan Expected timespan
 * @param params Consensus parameters
 * @return Damped timespan
 */
int64_t ApplyDigishieldDamping(
    int64_t actualTimespan,
    int64_t targetTimespan,
    const Consensus::Params& params);

// ============================================================================
// Digishield V5 - Enhanced Difficulty Adjustment
// ============================================================================

/**
 * Digishield V5 difficulty adjustment algorithm.
 *
 * Improvements over V3:
 * - Weighted averaging: Recent blocks weighted more heavily
 * - Asymmetric limits: Difficulty increases faster than decreases
 * - Median timestamp: Uses median of 3 for time manipulation resistance
 * - Better stability: Reduced oscillation through improved damping
 *
 * Key parameters (V5-specific):
 * - Uses exponentially weighted moving average
 * - Asymmetric bounds: 16% max increase per block, 8% max decrease
 * - 5-block median window for timestamp calculation
 */

/**
 * Calculate next difficulty using Digishield V5.
 *
 * @param pindexLast Last block header
 * @param nHeight Target block height
 * @param params Consensus parameters
 * @param getBlockHeader Function to retrieve headers
 * @return New difficulty bits
 */
uint32_t GetNextWorkRequiredV5(
    const CBlockHeader* pindexLast,
    int nHeight,
    const Consensus::Params& params,
    std::function<CBlockHeader(int)> getBlockHeader);

/**
 * Calculate V5 target with weighted averaging.
 *
 * @param blockTimes Timestamps (newest to oldest)
 * @param prevTarget Previous target
 * @param params Consensus parameters
 * @return New target
 */
uint256 CalculateDigishieldTargetV5(
    const std::vector<int64_t>& blockTimes,
    const uint256& prevTarget,
    const Consensus::Params& params);

/**
 * Compute weighted average timespan for V5 (fixed-point arithmetic).
 *
 * SECURITY: Uses fixed-point integer arithmetic to ensure deterministic
 * results across all platforms. Floating-point operations can produce
 * different results on different architectures, causing consensus splits.
 *
 * Uses exponential weighting where recent blocks have more influence.
 * Weight(i) = decay^i where i=0 is most recent.
 *
 * @param blockTimes Timestamps (newest to oldest)
 * @param decayFactorScaled Weight decay per block, scaled by 10000
 *                          (8500 = 0.85, range: 0-10000)
 * @return Weighted timespan (sum of weighted intervals)
 */
int64_t CalculateWeightedTimespan(
    const std::vector<int64_t>& blockTimes,
    int64_t decayFactorScaled = 8500);

/**
 * Apply V5 asymmetric damping.
 *
 * Allows faster difficulty increases than decreases to resist
 * spam attacks while maintaining smooth hashrate decreases.
 *
 * @param actualTimespan Measured timespan
 * @param targetTimespan Expected timespan
 * @param maxIncreasePercent Max difficulty increase per adjustment (default 16%)
 * @param maxDecreasePercent Max difficulty decrease per adjustment (default 8%)
 * @return Damped timespan
 */
int64_t ApplyAsymmetricDamping(
    int64_t actualTimespan,
    int64_t targetTimespan,
    int64_t maxIncreasePercent = 16,
    int64_t maxDecreasePercent = 8);

/**
 * Calculate median timestamp from a set of blocks.
 *
 * @param timestamps Vector of timestamps
 * @param count Number of elements to use for median
 * @return Median timestamp
 */
int64_t MedianTimestamp(
    const std::vector<int64_t>& timestamps,
    size_t count = 3);

/**
 * Convert difficulty bits to human-readable difficulty.
 *
 * DISPLAY-ONLY: Uses floating-point arithmetic for human-readable output.
 * NOT used in consensus - all consensus calculations use integer arithmetic.
 *
 * @param nBits Compact target representation
 * @return Difficulty as double (approximate, for display purposes)
 */
double GetDifficulty(uint32_t nBits);

/**
 * Check if difficulty adjustment is needed at this height.
 * For Digishield, this is every block (returns true always).
 *
 * @param nHeight Block height
 * @param params Consensus parameters
 * @return true (Digishield adjusts every block)
 */
inline bool IsDifficultyAdjustmentHeight(int nHeight, const Consensus::Params& /* params */) {
    return nHeight > 0; // Adjust every block except genesis
}

/**
 * Get minimum difficulty for the network.
 *
 * @param params Consensus parameters
 * @return Minimum difficulty target as compact bits
 */
uint32_t GetMinDifficultyBits(const Consensus::Params& params);

/**
 * Calculate the chain work (proof) for a block given its difficulty.
 *
 * Work = 2^256 / (target + 1) represents the expected number of hashes
 * needed to find a valid block at this difficulty.
 *
 * For efficiency, we return a scaled 64-bit approximation that preserves
 * the relative ordering of chain work while fitting in CAmount storage.
 *
 * The approximation scales the inverse target to fit in 64 bits:
 *   work = (2^64 - 1) / (target_top64 + 1)
 *
 * This is accurate for fork selection since:
 * - Higher difficulty = smaller target = larger work
 * - Relative ordering is preserved for all valid difficulty ranges
 *
 * @param nBits Compact target representation
 * @return Scaled work value (always > 0 for valid nBits)
 */
int64_t GetBlockProof(uint32_t nBits);

/**
 * Convert compact nBits encoding to full uint256 target.
 *
 * @param nBits Compact target representation
 * @return Target as uint256
 */
uint256 GetTargetFromBits(uint32_t nBits);

/**
 * Convert uint256 target to compact nBits encoding.
 *
 * @param target Full target
 * @return Compact bits representation
 */
uint32_t GetBitsFromTarget(const uint256& target);

/**
 * Check if a hash meets the required proof-of-work target.
 *
 * @param hash The PoW hash to check
 * @param nBits Compact target representation
 * @return true if hash <= target
 */
bool CheckProofOfWorkHash(const uint256& hash, uint32_t nBits);

} // namespace mining

#endif // INTCOIN_POW_DIFFICULTY_H
