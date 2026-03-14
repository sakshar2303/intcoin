// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <pow/difficulty.h>
#include <consensus/validation.h>

#include <algorithm>
#include <cassert>
#include <cmath>

namespace mining {

uint32_t GetNextWorkRequired(
    const CBlockHeader* pindexLast,
    int nHeight,
    const Consensus::Params& params,
    std::function<CBlockHeader(int)> getBlockHeader)
{
    // Genesis block or first block
    if (nHeight <= 1 || pindexLast == nullptr) {
        return GetMinDifficultyBits(params);
    }

    // Collect timestamps from the averaging window
    int windowSize = static_cast<int>(params.nDigishieldAveragingWindow);
    int startHeight = std::max(1, nHeight - windowSize);

    std::vector<int64_t> blockTimes;
    blockTimes.reserve(windowSize + 1);

    // Get timestamps from newest to oldest
    for (int h = nHeight - 1; h >= startHeight - 1 && h >= 0; --h) {
        CBlockHeader header = getBlockHeader(h);
        blockTimes.push_back(header.nTime);
    }

    // Need at least 2 timestamps to calculate timespan
    if (blockTimes.size() < 2) {
        return pindexLast->nBits;
    }

    // Get previous target
    uint256 prevTarget = GetTargetFromBits(pindexLast->nBits);

    // Calculate new target
    uint256 newTarget = CalculateDigishieldTarget(blockTimes, prevTarget, params);

    // Ensure we don't exceed powLimit
    if (newTarget > params.powLimit) {
        newTarget = params.powLimit;
    }

    return GetBitsFromTarget(newTarget);
}

uint256 CalculateDigishieldTarget(
    const std::vector<int64_t>& blockTimes,
    const uint256& prevTarget,
    const Consensus::Params& params)
{
    if (blockTimes.size() < 2) {
        return prevTarget;
    }

    // Calculate actual timespan
    int64_t actualTimespan = CalculateAverageTimespan(blockTimes);

    // Safety: clamp actualTimespan to reasonable bounds to prevent overflow
    // Extreme negative values indicate timestamp manipulation
    // Extreme positive values indicate very long block times (unlikely)
    constexpr int64_t MAX_REASONABLE_TIMESPAN = 365 * 24 * 60 * 60;  // 1 year in seconds
    if (actualTimespan < 0) {
        actualTimespan = 0;  // Treat backwards timestamps as instant (max difficulty increase)
    }
    if (actualTimespan > MAX_REASONABLE_TIMESPAN) {
        actualTimespan = MAX_REASONABLE_TIMESPAN;
    }

    // Calculate expected timespan
    int64_t targetTimespan = params.nPowTargetSpacing * (static_cast<int64_t>(blockTimes.size()) - 1);

    // Safety: prevent division by zero from misconfigured params
    if (targetTimespan <= 0) {
        return prevTarget;  // Return unchanged if params are invalid
    }

    // Apply Digishield damping
    int64_t adjustedTimespan = ApplyDigishieldDamping(actualTimespan, targetTimespan, params);

    // Safety: adjustedTimespan must be positive for valid division
    if (adjustedTimespan <= 0) {
        adjustedTimespan = 1;
    }

    // Calculate new target by scaling: newTarget = prevTarget * adjustedTimespan / targetTimespan
    // Work with compact bits representation to avoid needing full 256-bit arithmetic

    // Convert to bits, scale, convert back
    uint32_t prevBits = GetBitsFromTarget(prevTarget);

    // Extract exponent and mantissa from compact bits
    int nShift = (prevBits >> 24) & 0xFF;
    int64_t nMantissa = prevBits & 0x007FFFFF;

    // Handle sign bit (shouldn't be set for valid targets)
    if (nMantissa & 0x00800000) {
        nMantissa = 0;
    }

    // Safety: prevent overflow in mantissa scaling
    // nMantissa max is 0x007FFFFF = 8,388,607
    // adjustedTimespan max is ~targetTimespan * 1.32 (bounded by maxTimespan)
    // To prevent overflow: check if nMantissa * adjustedTimespan would exceed INT64_MAX
    //
    // Use division to check: if nMantissa > INT64_MAX / adjustedTimespan, overflow would occur
    if (nMantissa > 0 && adjustedTimespan > 0 && nMantissa > INT64_MAX / adjustedTimespan) {
        // Would overflow - cap the multiplication
        // This is a defensive measure; in practice adjustedTimespan is bounded much lower
        nMantissa = INT64_MAX / adjustedTimespan;
    }

    // Scale the mantissa
    // newMantissa = oldMantissa * adjustedTimespan / targetTimespan
    nMantissa = nMantissa * adjustedTimespan / targetTimespan;

    // Normalize: mantissa should be 3 bytes without leading zeros
    while (nMantissa > 0x007FFFFF && nShift < 32) {
        nMantissa >>= 8;
        nShift++;
    }

    while (nMantissa > 0 && (nMantissa & 0x00FF0000) == 0 && nShift > 3) {
        nMantissa <<= 8;
        nShift--;
    }

    // Handle sign bit (clear if set)
    if (nMantissa & 0x00800000) {
        nMantissa >>= 8;
        nShift++;
    }

    // Clamp shift to valid range
    if (nShift > 32) nShift = 32;
    if (nShift < 3) nShift = 3;

    uint32_t newBits = (static_cast<uint32_t>(nShift) << 24) | static_cast<uint32_t>(nMantissa & 0x007FFFFF);

    return GetTargetFromBits(newBits);
}

int64_t CalculateAverageTimespan(const std::vector<int64_t>& blockTimes) {
    if (blockTimes.size() < 2) {
        return 0;
    }

    // blockTimes are newest to oldest
    // Total timespan = newest - oldest
    int64_t newest = blockTimes.front();
    int64_t oldest = blockTimes.back();

    return newest - oldest;
}

int64_t ApplyDigishieldDamping(
    int64_t actualTimespan,
    int64_t targetTimespan,
    const Consensus::Params& params)
{
    // Digishield v3 damping formula:
    //   adjustedTimespan = (actualTimespan * 3 + targetTimespan) / 4
    //
    // This weights actual timespan at 75% and target at 25%, providing:
    //   - Responsive adjustment to hashrate changes (75% actual)
    //   - Smoothing to prevent oscillation (25% target anchor)
    //
    // Example: If blocks are coming 2x too fast (actualTimespan = targetTimespan/2):
    //   adjustedTimespan = (target/2 * 3 + target) / 4 = (2.5 * target) / 4 = 0.625 * target
    //   This increases difficulty by ~60% (target/0.625 = 1.6x harder)
    //
    // CRITICAL: Do NOT swap operands. The formula must weight actualTimespan
    // more heavily (multiply by 3) for proper Digishield behavior.

    // Safety: prevent overflow in damping formula
    // actualTimespan * 3 can overflow if actualTimespan > INT64_MAX / 3
    // We must check before multiplication to prevent undefined behavior
    constexpr int64_t MAX_SAFE_ACTUAL = INT64_MAX / 3;
    int64_t safeActual = actualTimespan;
    if (safeActual > MAX_SAFE_ACTUAL) {
        safeActual = MAX_SAFE_ACTUAL;
    }
    // Note: negative actualTimespan is already clamped to 0 in CalculateDigishieldTarget

    // Compute damped timespan with overflow-safe values
    // (safeActual * 3 + targetTimespan) / 4
    // Even with clamped safeActual, addition could overflow if targetTimespan is extreme
    int64_t triple = safeActual * 3;
    int64_t adjustedTimespan;
    if (targetTimespan > 0 && triple > INT64_MAX - targetTimespan) {
        // Addition would overflow - cap at INT64_MAX before division
        adjustedTimespan = INT64_MAX / 4;
    } else {
        adjustedTimespan = (triple + targetTimespan) / 4;
    }

    // Apply min/max bounds
    // Max adjust down: difficulty can decrease by at most nDigishieldMaxAdjustDown%
    // Max adjust up: difficulty can increase by at most nDigishieldMaxAdjustUp%

    // Safety: prevent overflow in bound calculations
    // targetTimespan * (100 + X) can overflow if targetTimespan > INT64_MAX / (100 + X)
    // For typical values (maxAdjustDown=32), divisor is 132, so limit is ~7e16
    int64_t maxAdjustFactor = 100 + params.nDigishieldMaxAdjustDown;
    int64_t minAdjustFactor = 100 - params.nDigishieldMaxAdjustUp;

    // Calculate maxTimespan with overflow protection
    // If adjustedTimespan > targetTimespan, difficulty decreases (easier)
    // Bound: adjustedTimespan <= targetTimespan * (100 + maxAdjustDown) / 100
    int64_t maxTimespan;
    if (maxAdjustFactor <= 0 || targetTimespan > INT64_MAX / maxAdjustFactor) {
        maxTimespan = INT64_MAX;  // Overflow - effectively no upper bound
    } else {
        maxTimespan = targetTimespan * maxAdjustFactor / 100;
    }

    // Calculate minTimespan with overflow protection
    // If adjustedTimespan < targetTimespan, difficulty increases (harder)
    // Bound: adjustedTimespan >= targetTimespan * (100 - maxAdjustUp) / 100
    int64_t minTimespan;
    if (minAdjustFactor <= 0) {
        minTimespan = 1;  // Invalid config - use minimum safe value
    } else if (targetTimespan > INT64_MAX / minAdjustFactor) {
        // Overflow in multiplication - use a proportional safe value
        minTimespan = (targetTimespan / 100) * minAdjustFactor;
    } else {
        minTimespan = targetTimespan * minAdjustFactor / 100;
    }

    // Ensure minTimespan is at least 1 to avoid division by zero
    if (minTimespan < 1) {
        minTimespan = 1;
    }

    if (adjustedTimespan > maxTimespan) {
        adjustedTimespan = maxTimespan;
    }
    if (adjustedTimespan < minTimespan) {
        adjustedTimespan = minTimespan;
    }

    return adjustedTimespan;
}

double GetDifficulty(uint32_t nBits) {
    // DISPLAY-ONLY FUNCTION: This uses floating-point arithmetic intentionally.
    //
    // This function is NOT used in consensus-critical calculations. All consensus
    // operations (difficulty adjustment, target comparison, PoW verification) use
    // integer arithmetic via compact bits (uint32_t) and uint256 targets.
    //
    // Floating-point is appropriate here because:
    // 1. This is purely for human-readable display (RPC getdifficulty, logging)
    // 2. Exact precision is not required - approximation is acceptable
    // 3. The calculation is never compared across nodes for consensus
    //
    // DO NOT use this value for consensus decisions.

    // Extract target from compact bits
    uint256 target = GetTargetFromBits(nBits);

    if (target.IsNull()) {
        return 0.0;
    }

    // Difficulty = maxTarget / currentTarget
    // maxTarget for INTcoin is 0x00ffffffffffffff... (powLimit)
    // For display purposes, we use a simplified calculation

    // Extract the mantissa and exponent from nBits
    int nShift = (nBits >> 24) & 0xff;
    uint32_t nMantissa = nBits & 0x00ffffff;

    // Safety: prevent division by zero
    // A mantissa of 0 is invalid (would represent target = 0, infinite difficulty)
    if (nMantissa == 0) {
        return 0.0;  // Return 0 for invalid difficulty bits
    }

    double dDiff = static_cast<double>(0x0000ffff) / static_cast<double>(nMantissa);

    while (nShift < 29) {
        dDiff *= 256.0;
        nShift++;
    }
    while (nShift > 29) {
        dDiff /= 256.0;
        nShift--;
    }

    return dDiff;
}

uint32_t GetMinDifficultyBits(const Consensus::Params& params) {
    return GetBitsFromTarget(params.powLimit);
}

} // namespace mining
