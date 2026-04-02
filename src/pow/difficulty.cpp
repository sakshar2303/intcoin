// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <pow/difficulty.h>
#include <util/logging.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <span>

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

    // Safety: Validate height is within valid range
    if (!Consensus::IsValidBlockHeight(nHeight)) {
        return pindexLast->nBits;
    }

    // Safety: Validate critical params to prevent overflow/UB
    // These checks defend against misconfigured chain params
    if (params.nPowTargetSpacing <= 0 || params.nDigishieldAveragingWindow <= 0) {
        // Invalid params - return unchanged difficulty
        return pindexLast->nBits;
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
    // Note: adjustedTimespan is guaranteed > 0 by earlier clamp (line 104-106)
    if (nMantissa > 0 && nMantissa > INT64_MAX / adjustedTimespan) {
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
    // Precision limitations:
    // - double has ~15-17 significant decimal digits
    // - For difficulty > 10^15, expect some precision loss
    // - For typical blockchain difficulties, precision is adequate
    //
    // DO NOT use this value for consensus decisions.

    // Handle invalid input early
    if (nBits == 0) {
        return 0.0;
    }

    // Extract the mantissa and exponent from nBits
    int nShift = (nBits >> 24) & 0xff;
    uint32_t nMantissa = nBits & 0x007fffff;  // 23 bits, not including sign bit

    // Safety: prevent division by zero
    // A mantissa of 0 is invalid (would represent target = 0, infinite difficulty)
    if (nMantissa == 0) {
        return 0.0;  // Return 0 for invalid difficulty bits
    }

    // Check for sign bit (bit 23) - if set, target is negative which is invalid
    if (nBits & 0x00800000) {
        return 0.0;  // Invalid negative target
    }

    // Use higher precision for intermediate calculation
    // This reduces precision loss for extreme difficulty values
    long double dDiff = static_cast<long double>(0x0000ffff) /
                        static_cast<long double>(nMantissa);

    // Normalize exponent relative to difficulty 1 (nShift = 29 for 0x1d00ffff)
    while (nShift < 29) {
        dDiff *= 256.0L;
        nShift++;
    }
    while (nShift > 29) {
        dDiff /= 256.0L;
        nShift--;
    }

    // Clamp to reasonable bounds to handle edge cases
    // Negative difficulty is impossible, near-zero is suspicious
    if (dDiff < 0.0L) {
        return 0.0;
    }

    return static_cast<double>(dDiff);
}

uint32_t GetMinDifficultyBits(const Consensus::Params& params) {
    return GetBitsFromTarget(params.powLimit);
}

int64_t GetBlockProof(uint32_t nBits) {
    // Calculate approximate work from compact bits representation
    //
    // True work = 2^256 / (target + 1)
    //
    // Since we store nChainWork as int64_t (CAmount), we compute a scaled
    // approximation that preserves relative ordering for fork selection.
    //
    // Method: Extract the top 64 bits of target and compute inverse
    //   work ≈ UINT64_MAX / (target_top64 + 1)
    //
    // This gives correct fork selection because:
    // - Smaller target (harder) = larger work
    // - Relative work ratios are preserved

    // Extract exponent and mantissa
    int nShift = (nBits >> 24) & 0xFF;
    uint64_t nMantissa = nBits & 0x007FFFFF;

    // Handle sign bit or zero mantissa
    if ((nMantissa & 0x00800000) || nMantissa == 0) {
        return 1;  // Minimum work for invalid/extreme difficulty
    }

    // Calculate effective target in terms of leading 64 bits
    // Target = mantissa * 2^(8 * (nShift - 3))
    //
    // For work calculation, we want the inverse scaled to fit in int64_t
    // Higher nShift = larger target = easier = less work
    // Lower nShift = smaller target = harder = more work

    // Compute work approximation
    // For nShift = 3, target = mantissa (24 bits), work is very high
    // For nShift = 32, target is huge, work is minimal

    // Scale factor: how many 64-bit units the target spans
    // nShift = 3 means 3 bytes for target, so work = 2^256 / (small)
    // nShift = 32 means 256 bits filled, work = 2^256 / (2^256) ≈ 1

    if (nShift >= 32) {
        // Target >= 2^248, work is minimal
        return 1;
    }

    // For reasonable difficulty ranges (nShift 3-30), calculate inverse
    // Target top bits position: starts at bit (nShift * 8)
    // We approximate: work = 2^64 / (mantissa << shift_adjustment)

    // Work is inversely proportional to target
    // Approximate: work = 2^(256 - (nShift*8 - 24)) / mantissa
    //            = 2^(280 - nShift*8) / mantissa

    // To fit in int64_t, we scale down
    // workBits = 280 - nShift*8
    // Since nShift < 32 (checked above), workBits >= 280 - 31*8 = 32
    int workBits = 280 - nShift * 8;

    if (workBits > 63) {
        // Very high difficulty - cap to prevent overflow
        // Return max work scaled by remaining bits
        uint64_t scaledWork = (UINT64_MAX / nMantissa);
        // Further scale down if needed (excess is always > 0 here)
        int excess = workBits - 63;
        if (excess < 64) {
            scaledWork >>= excess;
        }
        return static_cast<int64_t>(scaledWork > INT64_MAX ? INT64_MAX : scaledWork);
    }

    // Normal case: compute 2^workBits / mantissa
    // workBits is in range [32, 63] here

    uint64_t numerator = 1ULL << workBits;
    uint64_t work = numerator / nMantissa;

    // Ensure minimum work of 1
    if (work == 0) {
        return 1;
    }

    // Cap at INT64_MAX for CAmount storage
    return static_cast<int64_t>(work > INT64_MAX ? INT64_MAX : work);
}

// ============================================================================
// Digishield V5 Implementation
// ============================================================================

uint32_t GetNextWorkRequiredV5(
    const CBlockHeader* pindexLast,
    int nHeight,
    const Consensus::Params& params,
    std::function<CBlockHeader(int)> getBlockHeader)
{
    // Genesis block or first few blocks
    if (nHeight <= 1 || pindexLast == nullptr) {
        return GetMinDifficultyBits(params);
    }

    // Safety: Validate height is within valid range
    if (!Consensus::IsValidBlockHeight(nHeight)) {
        return pindexLast->nBits;
    }

    // Validate params
    if (params.nPowTargetSpacing <= 0 || params.nDigishieldAveragingWindow <= 0) {
        return pindexLast->nBits;
    }

    // V5 uses a larger window for more stability
    int windowSize = static_cast<int>(params.nDigishieldAveragingWindow);
    int startHeight = std::max(1, nHeight - windowSize);

    std::vector<int64_t> blockTimes;
    blockTimes.reserve(windowSize + 1);

    // Get timestamps from newest to oldest
    bool anyZeroTime = false;
    for (int h = nHeight - 1; h >= startHeight - 1 && h >= 0; --h) {
        CBlockHeader header = getBlockHeader(h);
        blockTimes.push_back(header.nTime);
        if (header.nTime == 0) {
            anyZeroTime = true;
            logging::GetLogger().Warning(logging::Category::NET, "difficulty.cpp:GetNextWorkRequiredV5",
                "WARNING: getBlockHeader(" + std::to_string(h) + ") returned nTime=0!");
        }
    }

    // Log block times for debugging
    if (nHeight == 86) {
        std::string timesStr;
        for (size_t i = 0; i < blockTimes.size() && i < 5; ++i) {
            timesStr += std::to_string(blockTimes[i]) + " ";
        }
        logging::GetLogger().Debug(logging::Category::NET, "difficulty.cpp:GetNextWorkRequiredV5",
            "Block 86: window=" + std::to_string(windowSize) +
            " startHeight=" + std::to_string(startHeight) +
            " blockTimes.size=" + std::to_string(blockTimes.size()) +
            " first5times: " + timesStr +
            " anyZeroTime=" + std::to_string(anyZeroTime) +
            " prevBits=0x" + std::to_string(pindexLast->nBits));
    }

    if (blockTimes.size() < 2) {
        return pindexLast->nBits;
    }

    // Get previous target
    uint256 prevTarget = GetTargetFromBits(pindexLast->nBits);

    // Calculate new target using V5 algorithm
    uint256 newTarget = CalculateDigishieldTargetV5(blockTimes, prevTarget, params);

    // Ensure we don't exceed powLimit
    if (newTarget > params.powLimit) {
        newTarget = params.powLimit;
    }

    uint32_t result = GetBitsFromTarget(newTarget);

    // Log result for block 86
    if (nHeight == 86) {
        logging::GetLogger().Debug(logging::Category::NET, "difficulty.cpp:GetNextWorkRequiredV5",
            "Block 86 result: computed nBits=0x" + std::to_string(result));
    }

    return result;
}

uint256 CalculateDigishieldTargetV5(
    const std::vector<int64_t>& blockTimes,
    const uint256& prevTarget,
    const Consensus::Params& params)
{
    if (blockTimes.size() < 2) {
        return prevTarget;
    }

    // V5 uses weighted average timespan
    // This gives recent blocks more influence, improving responsiveness
    // SECURITY: Use scaled integer (8500 = 0.85) for deterministic cross-platform results
    int64_t actualTimespan = CalculateWeightedTimespan(blockTimes, 8500);

    // Safety clamps
    constexpr int64_t MAX_REASONABLE_TIMESPAN = 365 * 24 * 60 * 60;
    if (actualTimespan < 0) {
        actualTimespan = 0;
    }
    if (actualTimespan > MAX_REASONABLE_TIMESPAN) {
        actualTimespan = MAX_REASONABLE_TIMESPAN;
    }

    // Calculate expected timespan
    int64_t targetTimespan = params.nPowTargetSpacing * (static_cast<int64_t>(blockTimes.size()) - 1);

    if (targetTimespan <= 0) {
        return prevTarget;
    }

    // Apply asymmetric damping (V5 specific)
    // Difficulty increases faster than it decreases - protects against hashrate dumps
    int64_t adjustedTimespan = ApplyAsymmetricDamping(
        actualTimespan,
        targetTimespan,
        params.nDigishieldMaxAdjustUp,    // Max increase (typically 16%)
        params.nDigishieldMaxAdjustDown / 4  // Max decrease (1/4 of maxAdjustDown, ~8%)
    );

    if (adjustedTimespan <= 0) {
        adjustedTimespan = 1;
    }

    // Scale target using compact bits
    uint32_t prevBits = GetBitsFromTarget(prevTarget);

    int nShift = (prevBits >> 24) & 0xFF;
    int64_t nMantissa = prevBits & 0x007FFFFF;

    if (nMantissa & 0x00800000) {
        nMantissa = 0;
    }

    // Overflow check (adjustedTimespan guaranteed > 0 by earlier clamp)
    if (nMantissa > 0 && nMantissa > INT64_MAX / adjustedTimespan) {
        nMantissa = INT64_MAX / adjustedTimespan;
    }

    // Scale mantissa
    nMantissa = nMantissa * adjustedTimespan / targetTimespan;

    // Normalize
    while (nMantissa > 0x007FFFFF && nShift < 32) {
        nMantissa >>= 8;
        nShift++;
    }

    while (nMantissa > 0 && (nMantissa & 0x00FF0000) == 0 && nShift > 3) {
        nMantissa <<= 8;
        nShift--;
    }

    if (nMantissa & 0x00800000) {
        nMantissa >>= 8;
        nShift++;
    }

    if (nShift > 32) nShift = 32;
    if (nShift < 3) nShift = 3;

    uint32_t newBits = (static_cast<uint32_t>(nShift) << 24) | static_cast<uint32_t>(nMantissa & 0x007FFFFF);

    return GetTargetFromBits(newBits);
}

int64_t CalculateWeightedTimespan(
    const std::vector<int64_t>& blockTimes,
    int64_t decayFactorScaled)
{
    // SECURITY: This function uses fixed-point integer arithmetic to ensure
    // deterministic results across all platforms. Floating-point operations
    // can produce different results on different CPU architectures (x86 vs ARM,
    // different FPU rounding modes), potentially causing consensus splits.
    //
    // Fixed-point scale: 10000 represents 1.0
    // decayFactorScaled = 8500 represents 0.85

    if (blockTimes.size() < 2) {
        return 0;
    }

    // Clamp decay factor to valid range
    if (decayFactorScaled <= 0) {
        decayFactorScaled = 1;  // Minimum decay
    }
    if (decayFactorScaled > 10000) {
        decayFactorScaled = 10000;  // Maximum (no decay)
    }

    constexpr int64_t SCALE = 10000;

    // Compute weighted sum of individual block times
    // Weight decreases exponentially for older blocks
    // All arithmetic is done with scaled integers
    int64_t weightedSum = 0;
    int64_t totalWeight = 0;
    int64_t weightScaled = SCALE;  // Starts at 1.0 (scaled)

    // blockTimes[0] is newest, blockTimes[n-1] is oldest
    // Calculate individual block intervals
    for (size_t i = 0; i < blockTimes.size() - 1; ++i) {
        int64_t interval = blockTimes[i] - blockTimes[i + 1];

        // Clamp negative intervals (timestamp manipulation)
        if (interval < 0) {
            interval = 0;
        }

        // Overflow check: interval * weightScaled / SCALE
        // To prevent overflow, check before multiplication
        // Note: weightScaled is always > 0 (initialized to SCALE, decays but breaks at 0)
        if (interval > 0) {
            if (interval > INT64_MAX / weightScaled) {
                // Would overflow - cap the contribution
                weightedSum += INT64_MAX / SCALE;
            } else {
                weightedSum += (interval * weightScaled) / SCALE;
            }
        }

        totalWeight += weightScaled;

        // Apply decay: weightScaled = weightScaled * decayFactorScaled / SCALE
        // Check for underflow (weight becoming too small to matter)
        int64_t newWeight = (weightScaled * decayFactorScaled) / SCALE;
        if (newWeight <= 0) {
            // Weight has decayed to zero - stop processing older blocks
            break;
        }
        weightScaled = newWeight;
    }

    if (totalWeight <= 0) {
        // Fallback to simple span
        int64_t span = blockTimes.front() - blockTimes.back();
        return span >= 0 ? span : 0;
    }

    // Return weighted sum (not average - caller expects sum of weighted intervals)
    return weightedSum;
}

int64_t ApplyAsymmetricDamping(
    int64_t actualTimespan,
    int64_t targetTimespan,
    int64_t maxIncreasePercent,
    int64_t maxDecreasePercent)
{
    // Apply V5 damping: weight actual 75%, target 25%
    // Same as V3 but with asymmetric bounds
    constexpr int64_t MAX_SAFE_ACTUAL = INT64_MAX / 3;
    int64_t safeActual = actualTimespan;
    if (safeActual > MAX_SAFE_ACTUAL) {
        safeActual = MAX_SAFE_ACTUAL;
    }

    int64_t triple = safeActual * 3;
    int64_t adjustedTimespan;
    if (targetTimespan > 0 && triple > INT64_MAX - targetTimespan) {
        adjustedTimespan = INT64_MAX / 4;
    } else {
        adjustedTimespan = (triple + targetTimespan) / 4;
    }

    // Asymmetric bounds
    // If blocks are fast (actualTimespan < targetTimespan), difficulty increases
    // Bound: adjustedTimespan >= targetTimespan * (100 - maxIncreasePercent) / 100
    int64_t minTimespan;
    int64_t minFactor = 100 - maxIncreasePercent;
    if (minFactor <= 0) {
        minTimespan = 1;
    } else if (targetTimespan > INT64_MAX / minFactor) {
        minTimespan = (targetTimespan / 100) * minFactor;
    } else {
        minTimespan = targetTimespan * minFactor / 100;
    }
    if (minTimespan < 1) minTimespan = 1;

    // If blocks are slow (actualTimespan > targetTimespan), difficulty decreases
    // Bound: adjustedTimespan <= targetTimespan * (100 + maxDecreasePercent) / 100
    int64_t maxTimespan;
    int64_t maxFactor = 100 + maxDecreasePercent;
    if (maxFactor <= 0 || targetTimespan > INT64_MAX / maxFactor) {
        maxTimespan = INT64_MAX;
    } else {
        maxTimespan = targetTimespan * maxFactor / 100;
    }

    // Apply bounds
    if (adjustedTimespan > maxTimespan) {
        adjustedTimespan = maxTimespan;
    }
    if (adjustedTimespan < minTimespan) {
        adjustedTimespan = minTimespan;
    }

    return adjustedTimespan;
}

int64_t MedianTimestamp(
    const std::vector<int64_t>& timestamps,
    size_t count)
{
    if (timestamps.empty()) {
        return 0;
    }

    size_t n = std::min(count, timestamps.size());
    if (n == 1) {
        return timestamps[0];
    }

    // Copy first n elements and sort
    std::vector<int64_t> sorted(timestamps.begin(), timestamps.begin() + n);
    std::sort(sorted.begin(), sorted.end());

    // Return median
    if (n % 2 == 0) {
        return (sorted[n / 2 - 1] + sorted[n / 2]) / 2;
    } else {
        return sorted[n / 2];
    }
}

// ============================================================================
// Target/Bits Conversion Functions
// ============================================================================

uint256 GetTargetFromBits(uint32_t nBits) {
    // Compact bits format (standard "nBits" encoding):
    //   Bits 24-31: exponent (nSize) - number of bytes in the full target
    //   Bits 0-22:  mantissa (nWord) - the significant 3 bytes
    //   Bit 23:     sign bit (must be 0 for valid targets)
    //
    // Target = mantissa * 256^(exponent-3)

    int nSize = (nBits >> 24) & 0xFF;
    uint32_t nWord = nBits & 0x007FFFFF;

    // Handle negative encoding (sign bit set) - return zero target
    if (nBits & 0x00800000) {
        return uint256();
    }

    // Handle overflow - nSize > 34 is clearly invalid
    if (nSize > 34) {
        return uint256();
    }

    // Zero mantissa means zero target
    if (nWord == 0) {
        return uint256();
    }

    // Build target directly
    std::array<uint8_t, 32> data{};

    if (nSize <= 3) {
        nWord >>= 8 * (3 - nSize);
        for (int i = 0; i < nSize; i++) {
            data[i] = static_cast<uint8_t>(nWord & 0xFF);
            nWord >>= 8;
        }
    } else {
        int pos = nSize - 3;
        if (pos + 2 < 32) {
            data[pos] = static_cast<uint8_t>(nWord & 0xFF);
            data[pos + 1] = static_cast<uint8_t>((nWord >> 8) & 0xFF);
            data[pos + 2] = static_cast<uint8_t>((nWord >> 16) & 0xFF);
        } else if (pos + 1 < 32) {
            data[pos] = static_cast<uint8_t>(nWord & 0xFF);
            data[pos + 1] = static_cast<uint8_t>((nWord >> 8) & 0xFF);
        } else if (pos < 32) {  // NOLINT(readability-simplify-boolean-expr) lgtm[cpp/constant-comparison]: defensive bounds check
            data[pos] = static_cast<uint8_t>(nWord & 0xFF);
        }
    }

    return uint256(std::span<const uint8_t>(data));
}

uint32_t GetBitsFromTarget(const uint256& target) {
    // Find the most significant byte
    int nSize = 32;
    while (nSize > 0 && target[nSize - 1] == 0) {
        nSize--;
    }

    if (nSize == 0) {
        return 0;
    }

    uint32_t nWord = 0;
    if (nSize <= 3) {
        nWord = target[0] | (static_cast<uint32_t>(target[1]) << 8) |
                (static_cast<uint32_t>(target[2]) << 16);
        nWord >>= 8 * (3 - nSize);
    } else {
        nWord = static_cast<uint32_t>(target[nSize - 3]) |
                (static_cast<uint32_t>(target[nSize - 2]) << 8) |
                (static_cast<uint32_t>(target[nSize - 1]) << 16);
    }

    // Handle sign bit
    if (nWord & 0x00800000) {
        nWord >>= 8;
        nSize++;
    }

    return (static_cast<uint32_t>(nSize) << 24) | nWord;
}

bool CheckProofOfWorkHash(const uint256& hash, uint32_t nBits) {
    uint256 target = GetTargetFromBits(nBits);

    // Check that target is not zero
    if (target.IsNull()) {
        return false;
    }

    // Check hash <= target
    return hash <= target;
}

} // namespace mining
