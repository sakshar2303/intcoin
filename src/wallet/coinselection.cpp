// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <wallet/coinselection.h>

#include <crypto/interface/random.h>

#include <algorithm>
#include <cassert>
#include <numeric>
#include <queue>

namespace wallet {

// Sort by descending effective value, prefer lower waste on tie
struct DescendingEffectiveValue {
    bool operator()(const OutputGroup& a, const OutputGroup& b) const {
        if (a.GetSelectionAmount() == b.GetSelectionAmount()) {
            // Lower waste is better when effective_values are tied
            return (a.fee - a.long_term_fee) < (b.fee - b.long_term_fee);
        }
        return a.GetSelectionAmount() > b.GetSelectionAmount();
    }
};

// Sort by descending effective value, prefer lower weight on tie
struct DescendingEffectiveValueWeight {
    bool operator()(const OutputGroup& a, const OutputGroup& b) const {
        if (a.GetSelectionAmount() == b.GetSelectionAmount()) {
            // Sort lower weight to front on tied effective_value
            return a.m_weight < b.m_weight;
        }
        return a.GetSelectionAmount() > b.GetSelectionAmount();
    }
};

// Min heap comparator for SRD
struct MinOutputGroupComparator {
    bool operator()(const OutputGroup& a, const OutputGroup& b) const {
        return a.GetSelectionAmount() > b.GetSelectionAmount();
    }
};

std::string COutput::ToString() const {
    return outpoint.ToString() + " " + std::to_string(txout.nValue) +
           " depth=" + std::to_string(depth) +
           " safe=" + (safe ? "true" : "false");
}

void OutputGroup::Insert(const std::shared_ptr<COutput>& output, size_t ancestors, size_t descendants) {
    m_outputs.push_back(output);
    m_from_me &= output->from_me;
    m_value += output->txout.nValue;
    m_depth = std::min(m_depth, output->depth);
    m_ancestors += ancestors;
    m_descendants = std::max(m_descendants, descendants);

    if (output->HasEffectiveValue()) {
        effective_value += output->GetEffectiveValue();
        fee += output->GetFee();
        long_term_fee += output->long_term_fee;
    }

    // Weight is 4 * size for INTcoin (no witness discount)
    m_weight += output->input_bytes * 4;
}

bool OutputGroup::EligibleForSpending(const CoinEligibilityFilter& eligibility_filter) const {
    if (m_outputs.empty()) return false;

    // Check depth requirements
    int min_depth = m_from_me ? eligibility_filter.conf_mine : eligibility_filter.conf_theirs;
    if (m_depth < min_depth) return false;

    // Check ancestor/descendant limits
    if (m_ancestors > eligibility_filter.max_ancestors) return false;
    if (m_descendants > eligibility_filter.max_descendants) return false;

    return true;
}

CAmount OutputGroup::GetSelectionAmount() const {
    return m_subtract_fee_outputs ? m_value : effective_value;
}

std::string GetAlgorithmName(SelectionAlgorithm algo) {
    switch (algo) {
        case SelectionAlgorithm::BNB: return "bnb";
        case SelectionAlgorithm::SRD: return "srd";
        case SelectionAlgorithm::CG: return "cg";
        case SelectionAlgorithm::KNAPSACK: return "knapsack";
        case SelectionAlgorithm::MANUAL: return "manual";
    }
    return "unknown";
}

CAmount SelectionResult::GetSelectedValue() const {
    CAmount total{0};
    for (const auto& output : m_selected_inputs) {
        total += output->txout.nValue;
    }
    return total;
}

CAmount SelectionResult::GetSelectedEffectiveValue() const {
    CAmount total{0};
    for (const auto& output : m_selected_inputs) {
        total += output->GetEffectiveValue();
    }
    return total;
}

CAmount SelectionResult::GetTotalBumpFees() const {
    CAmount total{0};
    for (const auto& output : m_selected_inputs) {
        total += output->ancestor_bump_fees;
    }
    return total - bump_fee_group_discount;
}

void SelectionResult::Clear() {
    m_selected_inputs.clear();
    m_waste.reset();
    m_weight = 0;
}

void SelectionResult::AddInput(const OutputGroup& group) {
    for (const auto& output : group.m_outputs) {
        m_selected_inputs.insert(output);
        m_weight += output->input_bytes * 4;
    }
    m_use_effective = true;
}

void SelectionResult::AddInputs(const OutputSet& inputs, bool subtract_fee_outputs) {
    for (const auto& input : inputs) {
        m_selected_inputs.insert(input);
        m_weight += input->input_bytes * 4;
    }
    m_use_effective = !subtract_fee_outputs;
}

void SelectionResult::SetBumpFeeDiscount(CAmount discount) {
    bump_fee_group_discount = discount;
}

void SelectionResult::RecalculateWaste(CAmount min_viable_change, CAmount change_cost, CAmount change_fee) {
    // Compute the waste: difference between selected and target, plus timing cost

    CAmount selected_eff_value = GetSelectedEffectiveValue();
    CAmount change = GetChange(min_viable_change, change_fee);

    // Calculate timing cost: difference between current feerate and long term feerate
    CAmount timing_cost{0};
    for (const auto& output : m_selected_inputs) {
        // fee - long_term_fee = input_bytes * (effective_feerate - long_term_feerate)
        timing_cost += output->GetFee() - output->long_term_fee;
    }
    timing_cost -= bump_fee_group_discount;

    if (change > 0) {
        // Change output exists: waste = change_cost + timing_cost
        m_waste = change_cost + timing_cost;
    } else {
        // No change: waste = excess + timing_cost
        CAmount excess = selected_eff_value - m_target;
        m_waste = excess + timing_cost;
    }
}

CAmount SelectionResult::GetWaste() const {
    if (!m_waste.has_value()) {
        throw std::runtime_error("Waste not calculated. Call RecalculateWaste first.");
    }
    return m_waste.value();
}

void SelectionResult::SetAlgoCompleted(bool algo_completed) {
    m_algo_completed = algo_completed;
}

bool SelectionResult::GetAlgoCompleted() const {
    return m_algo_completed;
}

void SelectionResult::SetSelectionsEvaluated(size_t attempts) {
    m_selections_evaluated = attempts;
}

size_t SelectionResult::GetSelectionsEvaluated() const {
    return m_selections_evaluated;
}

void SelectionResult::Merge(const SelectionResult& other) {
    InsertInputs(other.m_selected_inputs);
    m_weight += other.m_weight;
}

const OutputSet& SelectionResult::GetInputSet() const {
    return m_selected_inputs;
}

std::vector<std::shared_ptr<COutput>> SelectionResult::GetShuffledInputVector() const {
    std::vector<std::shared_ptr<COutput>> result(m_selected_inputs.begin(), m_selected_inputs.end());
    // Shuffle for privacy
    for (size_t i = result.size() - 1; i > 0; --i) {
        size_t j = crypto::GetRandomRange(i + 1);
        std::swap(result[i], result[j]);
    }
    return result;
}

bool SelectionResult::operator<(SelectionResult other) const {
    // Compare by waste (lower is better)
    if (!m_waste.has_value() || !other.m_waste.has_value()) {
        // If waste not calculated, can't compare
        return false;
    }
    return m_waste.value() < other.m_waste.value();
}

CAmount SelectionResult::GetChange(CAmount min_viable_change, CAmount change_fee) const {
    CAmount change = GetSelectedEffectiveValue() - m_target - change_fee;

    if (change < min_viable_change) {
        return 0;  // No change output
    }
    return change;
}

CAmount GenerateChangeTarget(CAmount payment_value, CAmount change_fee) {
    if (payment_value <= 0) {
        return CHANGE_LOWER + change_fee;
    }

    // Random change between CHANGE_LOWER and min(2 * payment_value, CHANGE_UPPER)
    CAmount upper_bound = std::min(2 * payment_value, CHANGE_UPPER);
    if (upper_bound <= CHANGE_LOWER) {
        return CHANGE_LOWER + change_fee;
    }

    CAmount random_range = upper_bound - CHANGE_LOWER;
    CAmount random_offset = static_cast<CAmount>(crypto::GetRandomRange(static_cast<uint64_t>(random_range)));

    return CHANGE_LOWER + random_offset + change_fee;
}

/*
 * Branch and Bound Coin Selection Algorithm
 *
 * Searches for an input set that can pay for the spending target and does not exceed
 * the spending target by more than the cost of creating and spending a change output.
 * Uses a depth-first search on a binary tree where each node corresponds to the
 * inclusion or omission of a UTXO.
 *
 * The waste metric is minimized: waste = excess + inputs * (effective_feerate - long_term_feerate)
 */
std::optional<SelectionResult> SelectCoinsBnB(std::vector<OutputGroup>& utxo_pool,
                                               const CAmount& selection_target,
                                               const CAmount& cost_of_change,
                                               int max_selection_weight) {
    SelectionResult result(selection_target, SelectionAlgorithm::BNB);

    CAmount curr_value = 0;
    std::vector<size_t> curr_selection;
    int curr_selection_weight = 0;

    // Calculate total available value
    CAmount curr_available_value = 0;
    for (const OutputGroup& utxo : utxo_pool) {
        assert(utxo.GetSelectionAmount() > 0);
        curr_available_value += utxo.GetSelectionAmount();
    }

    if (curr_available_value < selection_target) {
        return std::nullopt;
    }

    // Sort the utxo_pool by descending effective value
    std::sort(utxo_pool.begin(), utxo_pool.end(), DescendingEffectiveValue());

    CAmount curr_waste = 0;
    std::vector<size_t> best_selection;
    CAmount best_waste = MAX_MONEY;

    bool is_feerate_high = utxo_pool.at(0).fee > utxo_pool.at(0).long_term_fee;
    [[maybe_unused]] bool max_tx_weight_exceeded = false;

    // Depth-first search for choosing UTXOs
    for (size_t curr_try = 0, utxo_pool_index = 0; curr_try < BNB_TOTAL_TRIES; ++curr_try, ++utxo_pool_index) {
        bool backtrack = false;

        // Check if we should backtrack
        if (curr_value + curr_available_value < selection_target ||
            curr_value > selection_target + cost_of_change ||
            (curr_waste > best_waste && is_feerate_high)) {
            backtrack = true;
        } else if (curr_selection_weight > max_selection_weight) {
            max_tx_weight_exceeded = true;
            backtrack = true;
        } else if (curr_value >= selection_target) {
            // Found a valid selection
            curr_waste += (curr_value - selection_target);
            if (curr_waste <= best_waste) {
                best_selection = curr_selection;
                best_waste = curr_waste;
            }
            curr_waste -= (curr_value - selection_target);
            backtrack = true;
        }

        if (backtrack) {
            if (curr_selection.empty()) {
                // Exhausted all possibilities
                break;
            }

            // Add omitted UTXOs back to lookahead
            for (--utxo_pool_index; utxo_pool_index > curr_selection.back(); --utxo_pool_index) {
                curr_available_value += utxo_pool.at(utxo_pool_index).GetSelectionAmount();
            }

            // Try excluding the last selected UTXO
            assert(utxo_pool_index == curr_selection.back());
            OutputGroup& utxo = utxo_pool.at(utxo_pool_index);
            curr_value -= utxo.GetSelectionAmount();
            curr_waste -= utxo.fee - utxo.long_term_fee;
            curr_selection_weight -= utxo.m_weight;
            curr_selection.pop_back();
        } else {
            // Try including the next UTXO
            if (utxo_pool_index >= utxo_pool.size()) {
                // No more UTXOs to try
                if (curr_selection.empty()) {
                    break;
                }
                // Backtrack
                for (--utxo_pool_index; utxo_pool_index > curr_selection.back(); --utxo_pool_index) {
                    curr_available_value += utxo_pool.at(utxo_pool_index).GetSelectionAmount();
                }
                OutputGroup& utxo = utxo_pool.at(utxo_pool_index);
                curr_value -= utxo.GetSelectionAmount();
                curr_waste -= utxo.fee - utxo.long_term_fee;
                curr_selection_weight -= utxo.m_weight;
                curr_selection.pop_back();
                continue;
            }

            OutputGroup& utxo = utxo_pool.at(utxo_pool_index);
            curr_available_value -= utxo.GetSelectionAmount();

            // Skip equivalent UTXOs to avoid duplicate searches
            if (curr_selection.empty() ||
                (utxo_pool_index - 1) == curr_selection.back() ||
                utxo.GetSelectionAmount() != utxo_pool.at(utxo_pool_index - 1).GetSelectionAmount() ||
                utxo.fee != utxo_pool.at(utxo_pool_index - 1).fee) {
                // Include this UTXO
                curr_selection.push_back(utxo_pool_index);
                curr_value += utxo.GetSelectionAmount();
                curr_waste += utxo.fee - utxo.long_term_fee;
                curr_selection_weight += utxo.m_weight;
            }
        }
    }

    // Check for solution
    if (best_selection.empty()) {
        return std::nullopt;
    }

    // Set output set
    for (const size_t& i : best_selection) {
        result.AddInput(utxo_pool.at(i));
    }
    result.RecalculateWaste(cost_of_change, cost_of_change, CAmount{0});

    return result;
}

/*
 * CoinGrinder: Weight-optimized Coin Selection
 *
 * A DFS-based algorithm that searches for the minimum-weight input set to fund
 * the transaction. Unlike BnB, this produces a transaction with a change output.
 */
std::optional<SelectionResult> CoinGrinder(std::vector<OutputGroup>& utxo_pool,
                                            const CAmount& selection_target,
                                            CAmount change_target,
                                            int max_selection_weight) {
    // Sort by descending effective value, prefer lower weight on tie
    std::sort(utxo_pool.begin(), utxo_pool.end(), DescendingEffectiveValueWeight());

    // Build lookahead table (sum of amounts after each index)
    std::vector<CAmount> lookahead(utxo_pool.size());
    std::vector<int> min_tail_weight(utxo_pool.size());

    CAmount total_available = 0;
    int min_group_weight = std::numeric_limits<int>::max();

    for (size_t i = 0; i < utxo_pool.size(); ++i) {
        size_t index = utxo_pool.size() - 1 - i;
        lookahead[index] = total_available;
        min_tail_weight[index] = min_group_weight;
        assert(utxo_pool[index].GetSelectionAmount() > 0);
        total_available += utxo_pool[index].GetSelectionAmount();
        min_group_weight = std::min(min_group_weight, utxo_pool[index].m_weight);
    }

    const CAmount total_target = selection_target + change_target;
    if (total_available < total_target) {
        return std::nullopt;
    }

    std::vector<size_t> curr_selection;
    std::vector<size_t> best_selection;

    CAmount curr_amount = 0;
    CAmount best_selection_amount = MAX_MONEY;

    int curr_weight = 0;
    int best_selection_weight = max_selection_weight;

    [[maybe_unused]] bool max_tx_weight_exceeded = false;
    size_t next_utxo = 0;

    auto deselect_last = [&]() {
        OutputGroup& utxo = utxo_pool[curr_selection.back()];
        curr_amount -= utxo.GetSelectionAmount();
        curr_weight -= utxo.m_weight;
        curr_selection.pop_back();
    };

    SelectionResult result(selection_target, SelectionAlgorithm::CG);
    bool is_done = false;
    size_t curr_try = 0;

    while (!is_done) {
        bool should_shift = false, should_cut = false;

        // Select next_utxo
        OutputGroup& utxo = utxo_pool[next_utxo];
        curr_amount += utxo.GetSelectionAmount();
        curr_weight += utxo.m_weight;
        curr_selection.push_back(next_utxo);
        ++next_utxo;
        ++curr_try;

        // Evaluate current selection
        auto curr_tail = curr_selection.back();
        if (curr_amount + lookahead[curr_tail] < total_target) {
            // Insufficient funds with lookahead: CUT
            should_cut = true;
        } else if (curr_weight > best_selection_weight) {
            if (curr_weight > max_selection_weight) max_tx_weight_exceeded = true;
            // Worse weight: CUT or SHIFT
            if (utxo_pool[curr_tail].m_weight <= min_tail_weight[curr_tail]) {
                should_cut = true;
            } else {
                should_shift = true;
            }
        } else if (curr_amount >= total_target) {
            // Found a solution: SHIFT
            should_shift = true;
            if (curr_weight < best_selection_weight ||
                (curr_weight == best_selection_weight && curr_amount < best_selection_amount)) {
                best_selection = curr_selection;
                best_selection_weight = curr_weight;
                best_selection_amount = curr_amount;
            }
        } else if (!best_selection.empty() &&
                   curr_weight + static_cast<int64_t>(min_tail_weight[curr_tail]) *
                   ((total_target - curr_amount + utxo_pool[curr_tail].GetSelectionAmount() - 1) /
                    utxo_pool[curr_tail].GetSelectionAmount()) > best_selection_weight) {
            // Can't beat best solution
            if (utxo_pool[curr_tail].m_weight <= min_tail_weight[curr_tail]) {
                should_cut = true;
            } else {
                should_shift = true;
            }
        }

        if (curr_try >= BNB_TOTAL_TRIES) {
            result.SetAlgoCompleted(false);
            break;
        }

        if (next_utxo == utxo_pool.size()) {
            // End of pool: CUT
            should_cut = true;
        }

        if (should_cut) {
            deselect_last();
            should_shift = true;
        }

        while (should_shift) {
            if (curr_selection.empty()) {
                is_done = true;
                result.SetAlgoCompleted(true);
                break;
            }
            next_utxo = curr_selection.back() + 1;
            deselect_last();
            should_shift = false;

            // Skip equivalent UTXOs
            while (next_utxo < utxo_pool.size() &&
                   utxo_pool[next_utxo - 1].GetSelectionAmount() == utxo_pool[next_utxo].GetSelectionAmount()) {
                if (next_utxo >= utxo_pool.size() - 1) {
                    should_shift = true;
                    break;
                }
                ++next_utxo;
            }
        }
    }

    result.SetSelectionsEvaluated(curr_try);

    if (best_selection.empty()) {
        return std::nullopt;
    }

    for (const size_t& i : best_selection) {
        result.AddInput(utxo_pool[i]);
    }

    return result;
}

/*
 * Single Random Draw (SRD) Coin Selection
 *
 * Selects UTXOs randomly until the target is met. Provides good privacy
 * by randomizing input selection.
 */
std::optional<SelectionResult> SelectCoinsSRD(const std::vector<OutputGroup>& utxo_pool,
                                               CAmount target_value,
                                               CAmount change_fee,
                                               int max_selection_weight) {
    SelectionResult result(target_value, SelectionAlgorithm::SRD);
    std::priority_queue<OutputGroup, std::vector<OutputGroup>, MinOutputGroupComparator> heap;

    // Include change for SRD to avoid making really small change
    target_value += CHANGE_LOWER + change_fee;

    // Handle empty pool
    if (utxo_pool.empty()) {
        return std::nullopt;
    }

    // Create shuffled index array
    std::vector<size_t> indexes(utxo_pool.size());
    std::iota(indexes.begin(), indexes.end(), 0);

    // Fisher-Yates shuffle (only if more than one element)
    if (indexes.size() > 1) {
        for (size_t i = indexes.size() - 1; i > 0; --i) {
            size_t j = crypto::GetRandomRange(i + 1);
            std::swap(indexes[i], indexes[j]);
        }
    }

    CAmount selected_eff_value = 0;
    int weight = 0;
    [[maybe_unused]] bool max_tx_weight_exceeded = false;

    for (const size_t i : indexes) {
        const OutputGroup& group = utxo_pool.at(i);
        assert(group.GetSelectionAmount() > 0);

        // Add group to selection
        heap.push(group);
        selected_eff_value += group.GetSelectionAmount();
        weight += group.m_weight;

        // If weight exceeds maximum, remove least valuable inputs
        if (weight > max_selection_weight) {
            max_tx_weight_exceeded = true;
            while (!heap.empty() && weight > max_selection_weight) {
                const OutputGroup& to_remove_group = heap.top();
                selected_eff_value -= to_remove_group.GetSelectionAmount();
                weight -= to_remove_group.m_weight;
                heap.pop();
            }
        }

        // Check if we have enough
        if (selected_eff_value >= target_value) {
            while (!heap.empty()) {
                result.AddInput(heap.top());
                heap.pop();
            }
            return result;
        }
    }

    return std::nullopt;
}

/*
 * Knapsack Coin Selection
 *
 * A randomized approach to find a subset of coins that closely matches
 * the target amount. Falls back from other algorithms when they cannot
 * find a suitable selection.
 *
 * Strategy:
 * 1. Look for an exact match (target + change_target)
 * 2. Find the smallest single coin >= target + change_target
 * 3. Random subset selection over KNAPSACK_MAX_TRIES iterations
 * 4. Pick the best between the single-coin and random solutions
 */
std::optional<SelectionResult> KnapsackSolver(std::vector<OutputGroup>& utxo_pool,
                                               const CAmount& selection_target,
                                               CAmount change_target,
                                               int max_selection_weight) {
    if (utxo_pool.empty()) {
        return std::nullopt;
    }

    const CAmount total_target = selection_target + change_target;

    // Calculate total available value
    CAmount total_available = 0;
    for (const auto& utxo : utxo_pool) {
        assert(utxo.GetSelectionAmount() > 0);
        total_available += utxo.GetSelectionAmount();
    }

    if (total_available < total_target) {
        return std::nullopt;
    }

    // Sort by descending effective value for the exact-match and single-coin passes
    std::sort(utxo_pool.begin(), utxo_pool.end(), DescendingEffectiveValue());

    // Step 1: Try to find an exact match (no change needed)
    // This is a quick pass - check if any single coin or pair equals the target exactly
    for (size_t i = 0; i < utxo_pool.size(); ++i) {
        if (utxo_pool[i].GetSelectionAmount() == selection_target &&
            utxo_pool[i].m_weight <= max_selection_weight) {
            SelectionResult result(selection_target, SelectionAlgorithm::KNAPSACK);
            result.AddInput(utxo_pool[i]);
            return result;
        }
    }

    // Step 2: Find the smallest single coin >= total_target
    std::optional<size_t> best_single_idx;
    CAmount best_single_amount = MAX_MONEY;
    int best_single_weight = max_selection_weight + 1;

    for (size_t i = 0; i < utxo_pool.size(); ++i) {
        CAmount amount = utxo_pool[i].GetSelectionAmount();
        if (amount >= total_target && utxo_pool[i].m_weight <= max_selection_weight) {
            if (amount < best_single_amount ||
                (amount == best_single_amount && utxo_pool[i].m_weight < best_single_weight)) {
                best_single_idx = i;
                best_single_amount = amount;
                best_single_weight = utxo_pool[i].m_weight;
            }
        }
    }

    // Step 3: Random subset selection
    std::optional<std::vector<size_t>> best_random_selection;
    CAmount best_random_amount = MAX_MONEY;
    int best_random_weight = max_selection_weight + 1;

    for (size_t attempt = 0; attempt < KNAPSACK_MAX_TRIES; ++attempt) {
        CAmount curr_amount = 0;
        int curr_weight = 0;
        std::vector<size_t> curr_selection;

        // Randomly include/exclude each coin
        for (size_t i = 0; i < utxo_pool.size(); ++i) {
            // 50% chance to include each coin
            if (crypto::GetRandomRange(2) == 0) {
                continue;
            }

            curr_amount += utxo_pool[i].GetSelectionAmount();
            curr_weight += utxo_pool[i].m_weight;
            curr_selection.push_back(i);

            // Early exit if we've exceeded the target sufficiently
            if (curr_amount >= total_target) {
                break;
            }
        }

        // Check if this selection is valid and better than current best
        if (curr_amount >= total_target &&
            curr_weight <= max_selection_weight &&
            curr_amount < best_random_amount) {
            best_random_selection = curr_selection;
            best_random_amount = curr_amount;
            best_random_weight = curr_weight;

            // If we found an exact match for total_target, stop early
            if (curr_amount == total_target) {
                break;
            }
        }
    }

    // Step 4: Choose the best result between single-coin and random selection
    bool use_single = false;

    if (best_single_idx.has_value() && best_random_selection.has_value()) {
        // Both found - pick the one with less excess (waste)
        CAmount single_excess = best_single_amount - total_target;
        CAmount random_excess = best_random_amount - total_target;
        use_single = (single_excess <= random_excess);
    } else if (best_single_idx.has_value()) {
        use_single = true;
    } else if (!best_random_selection.has_value()) {
        // Neither found a solution
        return std::nullopt;
    }

    SelectionResult result(selection_target, SelectionAlgorithm::KNAPSACK);

    if (use_single) {
        result.AddInput(utxo_pool[*best_single_idx]);
    } else {
        for (size_t idx : *best_random_selection) {
            result.AddInput(utxo_pool[idx]);
        }
    }

    return result;
}

} // namespace wallet
