// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <wallet/knapsack.h>

#include <crypto/interface/random.h>

#include <algorithm>
#include <limits>

namespace wallet {

//! Maximum number of random selection tries
static constexpr size_t MAX_TRIES{1000};

KnapsackResult KnapsackSolver(
    const std::vector<COutput>& coins,
    CAmount targetAmount,
    CAmount changeMinimum)
{
    KnapsackResult result;

    if (coins.empty() || targetAmount <= 0) {
        return result;
    }

    // Step 1: Check if any single coin exactly matches target
    for (size_t i = 0; i < coins.size(); ++i) {
        CAmount value = coins[i].GetEffectiveValue();
        if (value == targetAmount) {
            result.selectedIndices.push_back(i);
            result.totalSelected = value;
            result.success = true;
            return result;
        }
    }

    // Step 2: Find the smallest single coin >= target + changeMinimum
    std::optional<size_t> bestSingleIdx;
    CAmount bestSingleValue = std::numeric_limits<CAmount>::max();

    for (size_t i = 0; i < coins.size(); ++i) {
        CAmount value = coins[i].GetEffectiveValue();
        if (value >= targetAmount && value < bestSingleValue) {
            bestSingleIdx = i;
            bestSingleValue = value;
        }
    }

    // Step 3: Random subset selection (1000 iterations)
    std::vector<size_t> bestRandomIndices;
    CAmount bestRandomTotal = std::numeric_limits<CAmount>::max();

    for (size_t attempt = 0; attempt < MAX_TRIES; ++attempt) {
        std::vector<size_t> currentIndices;
        CAmount currentTotal = 0;

        // Randomly include/exclude each coin (50% probability)
        for (size_t i = 0; i < coins.size(); ++i) {
            if (crypto::GetRandomRange(2) == 0) {
                continue;
            }

            currentIndices.push_back(i);
            currentTotal += coins[i].GetEffectiveValue();

            // Early exit once we exceed target
            if (currentTotal >= targetAmount) {
                break;
            }
        }

        // Check if this selection meets target with less excess than current best
        if (currentTotal >= targetAmount && currentTotal < bestRandomTotal) {
            bestRandomIndices = currentIndices;
            bestRandomTotal = currentTotal;

            // Perfect match - stop searching
            if (currentTotal == targetAmount) {
                break;
            }
        }
    }

    // Step 4: Choose the best result between single-coin and random selection
    bool useSingle = false;

    if (bestSingleIdx.has_value() && !bestRandomIndices.empty()) {
        // Both found solutions - pick the one with less excess
        CAmount singleExcess = bestSingleValue - targetAmount;
        CAmount randomExcess = bestRandomTotal - targetAmount;
        useSingle = (singleExcess <= randomExcess);
    } else if (bestSingleIdx.has_value()) {
        useSingle = true;
    } else if (bestRandomIndices.empty()) {
        // Neither found a solution
        return result;
    }

    if (useSingle) {
        result.selectedIndices.push_back(*bestSingleIdx);
        result.totalSelected = bestSingleValue;
    } else {
        result.selectedIndices = bestRandomIndices;
        result.totalSelected = bestRandomTotal;
    }

    result.success = true;
    return result;
}

} // namespace wallet
