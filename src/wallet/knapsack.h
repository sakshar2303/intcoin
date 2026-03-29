// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_WALLET_KNAPSACK_H
#define INTCOIN_WALLET_KNAPSACK_H

#include <consensus/amount.h>
#include <wallet/coinselection.h>

#include <vector>

namespace wallet {

struct KnapsackResult {
    std::vector<size_t> selectedIndices;
    CAmount totalSelected{0};
    bool success{false};
};

/**
 * Knapsack coin selection: randomized subset-sum solver.
 *
 * Tries to find coins closely matching target with minimum waste.
 * This is a simplified interface for cases where the full OutputGroup/
 * SelectionResult framework is not needed.
 *
 * Algorithm:
 * 1. If any single coin exactly matches target, use it
 * 2. Try to find smallest single coin >= target
 * 3. Run 1000 random iterations: randomly include/exclude each coin,
 *    track best subset that exceeds target with minimum excess
 * 4. Return best result from steps 2 and 3
 *
 * @param coins The UTXOs available for selection
 * @param targetAmount The target amount to select for
 * @param changeMinimum The minimum change amount to consider worthwhile
 * @return KnapsackResult with selected indices and total
 */
KnapsackResult KnapsackSolver(
    const std::vector<COutput>& coins,
    CAmount targetAmount,
    CAmount changeMinimum);

} // namespace wallet

#endif // INTCOIN_WALLET_KNAPSACK_H
