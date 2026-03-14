// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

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
 * faster difficulty adjustment than Bitcoin's 2016-block retarget.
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

} // namespace mining

#endif // INTCOIN_POW_DIFFICULTY_H
