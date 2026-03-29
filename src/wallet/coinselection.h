// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_WALLET_COINSELECTION_H
#define INTCOIN_WALLET_COINSELECTION_H

#include <consensus/amount.h>
#include <policy/feerate.h>
#include <primitives/transaction.h>
#include <crypto/interface/random.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace wallet {

//! Lower bound for randomly-chosen target change amount
static constexpr CAmount CHANGE_LOWER{50000};  // 5 INT
//! Upper bound for randomly-chosen target change amount
static constexpr CAmount CHANGE_UPPER{1000000};  // 100 INT

//! Maximum number of tries for Branch-and-Bound selection
static constexpr size_t BNB_TOTAL_TRIES{100000};

//! Maximum entries in an output group
static constexpr size_t OUTPUT_GROUP_MAX_ENTRIES{100};

/**
 * A UTXO under consideration for use in funding a new transaction.
 */
struct COutput {
private:
    /** The output's value minus fees required to spend it. */
    std::optional<CAmount> effective_value;

    /** The fee required to spend this output at the transaction's target feerate. */
    std::optional<CAmount> fee;

public:
    /** The outpoint identifying this UTXO */
    COutPoint outpoint;

    /** The output itself */
    CTxOut txout;

    /**
     * Depth in block chain.
     * If > 0: the tx is on chain and has this many confirmations.
     * If = 0: the tx is waiting confirmation.
     * If < 0: a conflicting tx is on chain and has this many confirmations.
     */
    int depth;

    /** Pre-computed estimated size of this output as a fully-signed input in a transaction. */
    int input_bytes;

    /** Whether we know how to spend this output, ignoring the lack of keys */
    bool solvable;

    /**
     * Whether this output is considered safe to spend. Unconfirmed transactions
     * from outside keys and unconfirmed replacement transactions are considered
     * unsafe and will not be used to fund new spending transactions.
     */
    bool safe;

    /** The time of the transaction containing this output */
    int64_t time;

    /** Whether the transaction containing this output is sent from the owning wallet */
    bool from_me;

    /** The fee to spend this output at the long term feerate. */
    CAmount long_term_fee{0};

    /** The fee necessary to bump this UTXO's ancestor transactions to the target feerate */
    CAmount ancestor_bump_fees{0};

    COutput(const COutPoint& outpoint, const CTxOut& txout, int depth, int input_bytes,
            bool solvable, bool safe, int64_t time, bool from_me,
            const std::optional<CFeeRate> feerate = std::nullopt)
        : outpoint{outpoint},
          txout{txout},
          depth{depth},
          input_bytes{input_bytes},
          solvable{solvable},
          safe{safe},
          time{time},
          from_me{from_me}
    {
        if (feerate) {
            fee = input_bytes < 0 ? 0 : feerate.value().GetFee(input_bytes);
            effective_value = txout.nValue - fee.value();
        }
    }

    COutput(const COutPoint& outpoint, const CTxOut& txout, int depth, int input_bytes,
            bool solvable, bool safe, int64_t time, bool from_me, const CAmount fees)
        : COutput(outpoint, txout, depth, input_bytes, solvable, safe, time, from_me)
    {
        fee = fees;
        effective_value = txout.nValue - fee.value();
    }

    std::string ToString() const;

    bool operator<(const COutput& rhs) const {
        return outpoint < rhs.outpoint;
    }

    void ApplyBumpFee(CAmount bump_fee) {
        ancestor_bump_fees = bump_fee;
        *fee += bump_fee;
        effective_value = txout.nValue - fee.value();
    }

    CAmount GetFee() const {
        return fee.value_or(0);
    }

    CAmount GetEffectiveValue() const {
        return effective_value.value_or(txout.nValue);
    }

    bool HasEffectiveValue() const { return effective_value.has_value(); }
};

/**
 * Parameters for one iteration of Coin Selection.
 */
struct CoinSelectionParams {
    /** Size of a change output in bytes */
    int change_output_size = 0;
    /** Size of the input to spend a change output in virtual bytes */
    int change_spend_size = 0;
    /** Minimum change to target in selection algorithms */
    CAmount m_min_change_target{0};
    /** Minimum amount for creating a change output */
    CAmount min_viable_change{0};
    /** Cost of creating the change output */
    CAmount m_change_fee{0};
    /** Cost of creating the change output + cost of spending it in the future */
    CAmount m_cost_of_change{0};
    /** The targeted feerate of the transaction being built */
    CFeeRate m_effective_feerate;
    /** The feerate estimate used for long term spending */
    CFeeRate m_long_term_feerate;
    /** If the cost to spend a change output at the discard feerate exceeds its value, drop it */
    CFeeRate m_discard_feerate;
    /** Size of the transaction before coin selection (header + outputs, excluding inputs) */
    int tx_noinputs_size = 0;
    /** Indicate that we are subtracting the fee from outputs */
    bool m_subtract_fee_outputs = false;
    /** When true, always spend all or none of the outputs associated with the same address */
    bool m_avoid_partial_spends = false;
    /** When true, allow unsafe coins to be selected */
    bool m_include_unsafe_inputs = false;
    /** The maximum weight for this transaction */
    std::optional<int> m_max_tx_weight{std::nullopt};

    CoinSelectionParams(int change_output_size, int change_spend_size,
                        CAmount min_change_target, CFeeRate effective_feerate,
                        CFeeRate long_term_feerate, CFeeRate discard_feerate,
                        int tx_noinputs_size, bool avoid_partial,
                        std::optional<int> max_tx_weight = std::nullopt)
        : change_output_size(change_output_size),
          change_spend_size(change_spend_size),
          m_min_change_target(min_change_target),
          m_effective_feerate(effective_feerate),
          m_long_term_feerate(long_term_feerate),
          m_discard_feerate(discard_feerate),
          tx_noinputs_size(tx_noinputs_size),
          m_avoid_partial_spends(avoid_partial),
          m_max_tx_weight(max_tx_weight)
    {
    }

    CoinSelectionParams() = default;
};

/**
 * Parameters for filtering which OutputGroups we may use in coin selection.
 *
 * We start by being very selective and requiring multiple confirmations and
 * then get more permissive if we cannot fund the transaction.
 */
struct CoinEligibilityFilter {
    /** Minimum number of confirmations for outputs that we sent to ourselves */
    const int conf_mine;
    /** Minimum number of confirmations for outputs received from a different wallet */
    const int conf_theirs;
    /** Maximum number of unconfirmed ancestors aggregated across all UTXOs in an OutputGroup */
    const uint64_t max_ancestors;
    /** Maximum number of descendants that a single UTXO in the OutputGroup may have */
    const uint64_t max_descendants;
    /** When avoid_reuse=true and there are full groups, whether to use any partial groups */
    const bool m_include_partial_groups{false};

    CoinEligibilityFilter() = delete;

    CoinEligibilityFilter(int conf_mine, int conf_theirs, uint64_t max_ancestors)
        : conf_mine(conf_mine), conf_theirs(conf_theirs),
          max_ancestors(max_ancestors), max_descendants(max_ancestors) {}

    CoinEligibilityFilter(int conf_mine, int conf_theirs, uint64_t max_ancestors,
                          uint64_t max_descendants)
        : conf_mine(conf_mine), conf_theirs(conf_theirs),
          max_ancestors(max_ancestors), max_descendants(max_descendants) {}

    CoinEligibilityFilter(int conf_mine, int conf_theirs, uint64_t max_ancestors,
                          uint64_t max_descendants, bool include_partial)
        : conf_mine(conf_mine), conf_theirs(conf_theirs),
          max_ancestors(max_ancestors), max_descendants(max_descendants),
          m_include_partial_groups(include_partial) {}

    bool operator<(const CoinEligibilityFilter& other) const {
        return std::tie(conf_mine, conf_theirs, max_ancestors, max_descendants, m_include_partial_groups)
               < std::tie(other.conf_mine, other.conf_theirs, other.max_ancestors,
                          other.max_descendants, other.m_include_partial_groups);
    }
};

/**
 * A group of UTXOs paid to the same output script.
 */
struct OutputGroup {
    /** The list of UTXOs contained in this output group */
    std::vector<std::shared_ptr<COutput>> m_outputs;
    /** Whether the UTXOs were sent by the wallet to itself */
    bool m_from_me{true};
    /** The total value of the UTXOs in sum */
    CAmount m_value{0};
    /** The minimum number of confirmations the UTXOs in the group have */
    int m_depth{999};
    /** The aggregated count of unconfirmed ancestors of all UTXOs in this group */
    size_t m_ancestors{0};
    /** The maximum count of descendants of a single UTXO in this output group */
    size_t m_descendants{0};
    /** The value of the UTXOs after deducting the cost of spending them at the effective feerate */
    CAmount effective_value{0};
    /** The fee to spend these UTXOs at the effective feerate */
    CAmount fee{0};
    /** The fee to spend these UTXOs at the long term feerate */
    CAmount long_term_fee{0};
    /** The feerate for spending a created change output eventually */
    CFeeRate m_long_term_feerate{0};
    /** Indicate that we are subtracting the fee from outputs */
    bool m_subtract_fee_outputs{false};
    /** Total weight of the UTXOs in this group */
    int m_weight{0};

    OutputGroup() = default;

    OutputGroup(const CoinSelectionParams& params)
        : m_long_term_feerate(params.m_long_term_feerate),
          m_subtract_fee_outputs(params.m_subtract_fee_outputs)
    {}

    void Insert(const std::shared_ptr<COutput>& output, size_t ancestors, size_t descendants);
    bool EligibleForSpending(const CoinEligibilityFilter& eligibility_filter) const;
    CAmount GetSelectionAmount() const;
};

/**
 * Coin selection algorithm enumeration.
 */
enum class SelectionAlgorithm : uint8_t {
    BNB = 0,       // Branch and Bound (changeless)
    SRD = 1,       // Single Random Draw (privacy-focused)
    CG = 2,        // CoinGrinder (weight-optimized)
    KNAPSACK = 3,  // Knapsack (randomized subset matching)
    MANUAL = 4,    // Manually selected inputs
};

std::string GetAlgorithmName(SelectionAlgorithm algo);

// Output operator for SelectionAlgorithm (needed for Boost.Test comparisons)
inline std::ostream& operator<<(std::ostream& os, SelectionAlgorithm algo) {
    return os << GetAlgorithmName(algo);
}

/**
 * Comparator for COutput shared pointers.
 */
struct OutputPtrComparator {
    bool operator()(const std::shared_ptr<COutput>& a, const std::shared_ptr<COutput>& b) const {
        return *a < *b;
    }
};

using OutputSet = std::set<std::shared_ptr<COutput>, OutputPtrComparator>;

/**
 * Result of a coin selection attempt.
 */
struct SelectionResult {
private:
    /** Set of inputs selected by the algorithm */
    OutputSet m_selected_inputs;
    /** The target the algorithm selected for */
    CAmount m_target;
    /** The algorithm used to produce this result */
    SelectionAlgorithm m_algo;
    /** Whether the input values for calculations should be the effective value */
    bool m_use_effective{false};
    /** The computed waste */
    std::optional<CAmount> m_waste;
    /** False if algorithm was cut short by hitting limit of attempts */
    bool m_algo_completed{true};
    /** The count of selections that were evaluated */
    size_t m_selections_evaluated{0};
    /** Total weight of the selected inputs */
    int m_weight{0};
    /** How much individual inputs overestimated the bump fees for shared ancestry */
    CAmount bump_fee_group_discount{0};

    template<typename T>
    void InsertInputs(const T& inputs) {
        const size_t expected_count = m_selected_inputs.size() + inputs.size();
        for (const auto& input : inputs) {
            m_selected_inputs.insert(input);
        }
        if (m_selected_inputs.size() != expected_count) {
            throw std::runtime_error("Shared UTXOs among selection results");
        }
    }

public:
    explicit SelectionResult(const CAmount target, SelectionAlgorithm algo)
        : m_target(target), m_algo(algo) {}

    SelectionResult() = delete;

    /** Get the sum of the input values */
    [[nodiscard]] CAmount GetSelectedValue() const;

    [[nodiscard]] CAmount GetSelectedEffectiveValue() const;

    [[nodiscard]] CAmount GetTotalBumpFees() const;

    void Clear();

    void AddInput(const OutputGroup& group);
    void AddInputs(const OutputSet& inputs, bool subtract_fee_outputs);

    /** How much individual inputs overestimated the bump fees for shared ancestries */
    void SetBumpFeeDiscount(CAmount discount);

    /**
     * Calculates and stores the waste for this result.
     *
     * Waste = excess + inputs * (effective_feerate - long_term_feerate)
     *
     * If change exists, waste = change_cost + timing_component
     * If no change, waste = excess + timing_component
     *
     * @param min_viable_change The minimum amount necessary to make a change output economic
     * @param change_cost The cost of creating a change output and spending it in the future
     * @param change_fee The fee for creating a change output
     */
    void RecalculateWaste(CAmount min_viable_change, CAmount change_cost, CAmount change_fee);
    [[nodiscard]] CAmount GetWaste() const;

    /** Tracks that algorithm was able to exhaustively search the entire combination space */
    void SetAlgoCompleted(bool algo_completed);

    /** Get m_algo_completed */
    bool GetAlgoCompleted() const;

    /** Record the number of selections that were evaluated */
    void SetSelectionsEvaluated(size_t attempts);

    /** Get selections_evaluated */
    size_t GetSelectionsEvaluated() const;

    /**
     * Combines the other selection result into this selection result.
     *
     * There must be no shared COutput among the two selection results.
     */
    void Merge(const SelectionResult& other);

    /** Get m_selected_inputs */
    const OutputSet& GetInputSet() const;

    /** Get the vector of COutputs that will be used to fill in a CTransaction's vin */
    std::vector<std::shared_ptr<COutput>> GetShuffledInputVector() const;

    bool operator<(SelectionResult other) const;

    /**
     * Get the amount for the change output after paying needed fees.
     *
     * @param min_viable_change Minimum amount for change output
     * @param change_fee Fees to include change output in the tx
     * @returns Amount for change output, 0 when there is no change.
     */
    CAmount GetChange(CAmount min_viable_change, CAmount change_fee) const;

    CAmount GetTarget() const { return m_target; }

    SelectionAlgorithm GetAlgo() const { return m_algo; }

    int GetWeight() const { return m_weight; }
};

/**
 * Choose a random change target for each transaction to make it harder to fingerprint
 * the wallet based on the change output values.
 *
 * Change target covers at least change fees and adds a random value on top of it.
 * The random value is between CHANGE_LOWER and min(2 * payment_value, CHANGE_UPPER).
 *
 * @param payment_value Average payment value of the transaction output(s)
 * @param change_fee Fee for creating a change output
 * @return Random change target amount
 */
[[nodiscard]] CAmount GenerateChangeTarget(CAmount payment_value, CAmount change_fee);

/**
 * Branch and Bound coin selection.
 *
 * Searches for an input set that can pay for the spending target and does not exceed
 * the spending target by more than the cost of creating and spending a change output.
 * This produces a changeless transaction when possible.
 *
 * @param utxo_pool The positive effective value OutputGroups eligible for selection
 * @param selection_target The target value to select for
 * @param cost_of_change The cost of creating and spending a change output
 * @param max_selection_weight The maximum allowed weight for a selection result
 * @return If successful, a valid SelectionResult, otherwise std::nullopt
 */
std::optional<SelectionResult> SelectCoinsBnB(std::vector<OutputGroup>& utxo_pool,
                                               const CAmount& selection_target,
                                               const CAmount& cost_of_change,
                                               int max_selection_weight);

/**
 * CoinGrinder: Weight-optimized coin selection.
 *
 * A DFS-based algorithm that deterministically searches for the minimum-weight input set
 * to fund the transaction. Unlike BnB, this produces a transaction WITH a change output.
 *
 * @param utxo_pool The positive effective value OutputGroups eligible for selection
 * @param selection_target The target value to select for
 * @param change_target The minimum budget for creating a change output
 * @param max_selection_weight The maximum allowed weight for a selection result
 * @return If successful, a valid SelectionResult, otherwise std::nullopt
 */
std::optional<SelectionResult> CoinGrinder(std::vector<OutputGroup>& utxo_pool,
                                            const CAmount& selection_target,
                                            CAmount change_target,
                                            int max_selection_weight);

/**
 * Single Random Draw coin selection.
 *
 * Selects eligible OutputGroups from a shuffled ordering until the effective value
 * of the input set suffices to create the recipient outputs and a change output.
 * This provides better privacy than deterministic selection algorithms.
 *
 * @param utxo_pool The positive effective value OutputGroups eligible for selection
 * @param target_value The target value to select for
 * @param change_fee The cost of adding the change output to the transaction
 * @param max_selection_weight The maximum allowed weight for a selection result
 * @return If successful, a valid SelectionResult, otherwise std::nullopt
 */
std::optional<SelectionResult> SelectCoinsSRD(const std::vector<OutputGroup>& utxo_pool,
                                               CAmount target_value,
                                               CAmount change_fee,
                                               int max_selection_weight);

//! Maximum number of random selection tries for Knapsack
static constexpr size_t KNAPSACK_MAX_TRIES{1000};

/**
 * Knapsack coin selection.
 *
 * Tries to find a subset of coins that closely matches the target amount
 * using a randomized approach. The algorithm:
 * 1. Try to find an exact match (no change needed)
 * 2. If no exact match, find the smallest single coin larger than target
 * 3. Use random subset selection (1000 iterations) to find a combination
 *    that exceeds target with minimum excess
 * 4. Choose the best result between steps 2 and 3
 *
 * This provides a good fallback when BnB, SRD, and CoinGrinder fail to
 * find a suitable selection.
 *
 * @param utxo_pool The positive effective value OutputGroups eligible for selection
 * @param selection_target The target value to select for
 * @param change_target The minimum budget for creating a change output
 * @param max_selection_weight The maximum allowed weight for a selection result
 * @return If successful, a valid SelectionResult, otherwise std::nullopt
 */
std::optional<SelectionResult> KnapsackSolver(std::vector<OutputGroup>& utxo_pool,
                                               const CAmount& selection_target,
                                               CAmount change_target,
                                               int max_selection_weight);

} // namespace wallet

#endif // INTCOIN_WALLET_COINSELECTION_H
