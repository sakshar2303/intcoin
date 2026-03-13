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

    // Calculate expected timespan
    int64_t targetTimespan = params.nPowTargetSpacing * (static_cast<int64_t>(blockTimes.size()) - 1);

    // Apply Digishield damping
    int64_t adjustedTimespan = ApplyDigishieldDamping(actualTimespan, targetTimespan, params);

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
    // adjustedTimespan = (actualTimespan * 3 + targetTimespan) / 4
    // This dampens the adjustment to 75% of what it would otherwise be

    int64_t adjustedTimespan = (actualTimespan + targetTimespan * 3) / 4;

    // Apply min/max bounds
    // Max adjust down: difficulty can decrease by at most nDigishieldMaxAdjustDown%
    // Max adjust up: difficulty can increase by at most nDigishieldMaxAdjustUp%

    // If adjustedTimespan > targetTimespan, difficulty decreases (easier)
    // Bound: adjustedTimespan <= targetTimespan * (100 + maxAdjustDown) / 100
    int64_t maxTimespan = targetTimespan * (100 + params.nDigishieldMaxAdjustDown) / 100;

    // If adjustedTimespan < targetTimespan, difficulty increases (harder)
    // Bound: adjustedTimespan >= targetTimespan * (100 - maxAdjustUp) / 100
    int64_t minTimespan = targetTimespan * (100 - params.nDigishieldMaxAdjustUp) / 100;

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
    double dDiff = static_cast<double>(0x0000ffff) / static_cast<double>(nBits & 0x00ffffff);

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
