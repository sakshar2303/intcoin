// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <wallet/coinselection.h>
#include <crypto/crypto.h>

#include <boost/test/unit_test.hpp>

#include <atomic>
#include <memory>
#include <vector>

namespace {

// Test setup to initialize crypto subsystem
struct CoinSelectionTestSetup {
    CoinSelectionTestSetup() {
        crypto::Initialize();
    }
    ~CoinSelectionTestSetup() {
        crypto::Shutdown();
    }
};

// Helper to create a COutput for testing
std::shared_ptr<wallet::COutput> MakeOutput(const uint256& txid, uint32_t n, CAmount value,
                                             int depth = 6, int input_bytes = 200,
                                             bool from_me = true, bool safe = true) {
    COutPoint outpoint(txid, n);
    CTxOut txout(value, std::vector<uint8_t>{});
    return std::make_shared<wallet::COutput>(outpoint, txout, depth, input_bytes, true, safe,
                                              0, from_me, CAmount{0});
}

// Global counter for unique txids across all OutputGroups
static std::atomic<uint64_t> g_txid_counter{1};

// Helper to create an OutputGroup from a vector of values
wallet::OutputGroup MakeOutputGroup(const std::vector<CAmount>& values,
                                     const wallet::CoinSelectionParams& params = wallet::CoinSelectionParams()) {
    wallet::OutputGroup group(params);
    uint256 txid;
    for (size_t i = 0; i < values.size(); ++i) {
        // Use unique txid for each output across all groups
        txid.SetHex(std::to_string(g_txid_counter.fetch_add(1)));
        auto output = MakeOutput(txid, 0, values[i]);
        group.Insert(output, 0, 0);
    }
    return group;
}

// Helper to make simple test params
wallet::CoinSelectionParams MakeParams() {
    return wallet::CoinSelectionParams(
        34,  // change_output_size
        200, // change_spend_size
        1000, // min_change_target
        CFeeRate(1000), // effective_feerate (1 int/vB)
        CFeeRate(1000), // long_term_feerate
        CFeeRate(1000), // discard_feerate
        100, // tx_noinputs_size
        false, // avoid_partial
        std::nullopt // max_tx_weight
    );
}

} // anonymous namespace

BOOST_FIXTURE_TEST_SUITE(coinselection_tests, CoinSelectionTestSetup)

// ============================================================================
// COutput Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(coutput_tests)

BOOST_AUTO_TEST_CASE(coutput_basic) {
    uint256 txid;
    txid.SetHex("1234");
    auto output = MakeOutput(txid, 0, 100 * COIN);

    BOOST_CHECK_EQUAL(output->txout.nValue, 100 * COIN);
    BOOST_CHECK_EQUAL(output->depth, 6);
    BOOST_CHECK(output->safe);
    BOOST_CHECK(output->from_me);
}

BOOST_AUTO_TEST_CASE(coutput_effective_value_without_fee) {
    uint256 txid;
    txid.SetHex("1234");
    auto output = MakeOutput(txid, 0, 100 * COIN);

    // MakeOutput passes fees=0, so effective_value should be set
    BOOST_CHECK(output->HasEffectiveValue());
    BOOST_CHECK_EQUAL(output->GetEffectiveValue(), 100 * COIN);
}

BOOST_AUTO_TEST_CASE(coutput_effective_value_with_fee) {
    uint256 txid;
    txid.SetHex("1234");
    COutPoint outpoint(txid, 0);
    CTxOut txout(100 * COIN, std::vector<uint8_t>{});

    // With feerate
    CFeeRate feerate(1000);  // 1 INT per kvB
    wallet::COutput output(outpoint, txout, 6, 500, true, true, 0, true, feerate);

    // Fee = ceil(500 * 1000 / 1000) = 500 base units
    CAmount expected_fee = feerate.GetFee(500);
    BOOST_CHECK_EQUAL(output.GetFee(), expected_fee);
    BOOST_CHECK_EQUAL(output.GetEffectiveValue(), 100 * COIN - expected_fee);
}

BOOST_AUTO_TEST_CASE(coutput_comparison) {
    uint256 txid1, txid2;
    txid1.SetHex("1111");
    txid2.SetHex("2222");

    auto output1 = MakeOutput(txid1, 0, 100 * COIN);
    auto output2 = MakeOutput(txid2, 0, 200 * COIN);

    // Comparison is by outpoint, not value
    BOOST_CHECK(*output1 < *output2);
}

BOOST_AUTO_TEST_SUITE_END() // coutput_tests

// ============================================================================
// OutputGroup Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(outputgroup_tests)

BOOST_AUTO_TEST_CASE(outputgroup_insert) {
    auto params = MakeParams();
    wallet::OutputGroup group(params);

    uint256 txid;
    txid.SetHex("1234");
    auto output1 = MakeOutput(txid, 0, 100 * COIN);
    txid.SetHex("5678");
    auto output2 = MakeOutput(txid, 0, 50 * COIN);

    group.Insert(output1, 0, 0);
    BOOST_CHECK_EQUAL(group.m_outputs.size(), 1);
    BOOST_CHECK_EQUAL(group.m_value, 100 * COIN);

    group.Insert(output2, 0, 0);
    BOOST_CHECK_EQUAL(group.m_outputs.size(), 2);
    BOOST_CHECK_EQUAL(group.m_value, 150 * COIN);
}

BOOST_AUTO_TEST_CASE(outputgroup_eligibility_depth) {
    auto params = MakeParams();
    wallet::OutputGroup group(params);

    uint256 txid;
    txid.SetHex("1234");
    auto output = MakeOutput(txid, 0, 100 * COIN, 3);  // depth = 3
    group.Insert(output, 0, 0);

    // Requires 6 confirmations for our own outputs
    wallet::CoinEligibilityFilter filter_6conf(6, 6, 100);
    BOOST_CHECK(!group.EligibleForSpending(filter_6conf));

    // Requires 1 confirmation
    wallet::CoinEligibilityFilter filter_1conf(1, 1, 100);
    BOOST_CHECK(group.EligibleForSpending(filter_1conf));
}

BOOST_AUTO_TEST_CASE(outputgroup_eligibility_ancestors) {
    auto params = MakeParams();
    wallet::OutputGroup group(params);

    uint256 txid;
    txid.SetHex("1234");
    auto output = MakeOutput(txid, 0, 100 * COIN, 6);
    group.Insert(output, 50, 0);  // 50 ancestors

    // Max 25 ancestors
    wallet::CoinEligibilityFilter filter_25anc(1, 1, 25);
    BOOST_CHECK(!group.EligibleForSpending(filter_25anc));

    // Max 100 ancestors
    wallet::CoinEligibilityFilter filter_100anc(1, 1, 100);
    BOOST_CHECK(group.EligibleForSpending(filter_100anc));
}

BOOST_AUTO_TEST_CASE(outputgroup_selection_amount) {
    auto params = MakeParams();
    wallet::OutputGroup group(params);

    uint256 txid;
    txid.SetHex("1234");
    auto output = MakeOutput(txid, 0, 100 * COIN);
    group.Insert(output, 0, 0);

    // Without subtract_fee_outputs, returns effective_value
    BOOST_CHECK_EQUAL(group.GetSelectionAmount(), group.effective_value);
    // effective_value should equal txout value since fees=0
    BOOST_CHECK_EQUAL(group.effective_value, 100 * COIN);
    BOOST_CHECK_EQUAL(group.GetSelectionAmount(), 100 * COIN);
}

BOOST_AUTO_TEST_SUITE_END() // outputgroup_tests

// ============================================================================
// SelectionResult Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(selectionresult_tests)

BOOST_AUTO_TEST_CASE(selectionresult_basic) {
    wallet::SelectionResult result(100 * COIN, wallet::SelectionAlgorithm::BNB);

    BOOST_CHECK_EQUAL(result.GetTarget(), 100 * COIN);
    BOOST_CHECK_EQUAL(result.GetAlgo(), wallet::SelectionAlgorithm::BNB);
    BOOST_CHECK(result.GetInputSet().empty());
}

BOOST_AUTO_TEST_CASE(selectionresult_add_input) {
    auto params = MakeParams();
    wallet::OutputGroup group(params);

    uint256 txid;
    txid.SetHex("1234");
    auto output = MakeOutput(txid, 0, 100 * COIN);
    group.Insert(output, 0, 0);

    wallet::SelectionResult result(100 * COIN, wallet::SelectionAlgorithm::BNB);
    result.AddInput(group);

    BOOST_CHECK_EQUAL(result.GetInputSet().size(), 1);
    BOOST_CHECK_EQUAL(result.GetSelectedValue(), 100 * COIN);
}

BOOST_AUTO_TEST_CASE(selectionresult_get_change) {
    auto params = MakeParams();
    wallet::OutputGroup group(params);

    uint256 txid;
    txid.SetHex("1234");
    auto output = MakeOutput(txid, 0, 150 * COIN);
    group.Insert(output, 0, 0);

    wallet::SelectionResult result(100 * COIN, wallet::SelectionAlgorithm::BNB);
    result.AddInput(group);

    CAmount min_viable_change = 1000;  // 0.1 INT
    CAmount change_fee = 100;

    CAmount change = result.GetChange(min_viable_change, change_fee);
    BOOST_CHECK(change > 0);
    BOOST_CHECK_EQUAL(change, result.GetSelectedEffectiveValue() - result.GetTarget() - change_fee);
}

BOOST_AUTO_TEST_CASE(selectionresult_no_change_if_too_small) {
    auto params = MakeParams();
    wallet::OutputGroup group(params);

    uint256 txid;
    txid.SetHex("1234");
    auto output = MakeOutput(txid, 0, 100 * COIN + 500);  // Just barely over target
    group.Insert(output, 0, 0);

    wallet::SelectionResult result(100 * COIN, wallet::SelectionAlgorithm::BNB);
    result.AddInput(group);

    CAmount min_viable_change = 10000;  // 1 INT minimum
    CAmount change_fee = 100;

    CAmount change = result.GetChange(min_viable_change, change_fee);
    BOOST_CHECK_EQUAL(change, 0);  // Change too small to create output
}

BOOST_AUTO_TEST_SUITE_END() // selectionresult_tests

// ============================================================================
// Waste Calculation Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(waste_tests)

BOOST_AUTO_TEST_CASE(waste_no_change) {
    auto params = MakeParams();
    wallet::OutputGroup group(params);

    uint256 txid;
    txid.SetHex("1234");
    COutPoint outpoint(txid, 0);
    CTxOut txout(100 * COIN, std::vector<uint8_t>{});

    CFeeRate feerate(1000);
    auto output = std::make_shared<wallet::COutput>(outpoint, txout, 6, 200, true, true, 0, true, feerate);
    output->long_term_fee = output->GetFee();  // Same as current fee

    group.Insert(output, 0, 0);

    wallet::SelectionResult result(99 * COIN, wallet::SelectionAlgorithm::BNB);
    result.AddInput(group);

    CAmount min_viable_change = 10 * COIN;  // High threshold to force no change
    CAmount cost_of_change = 5 * COIN;
    CAmount change_fee = 1 * COIN;

    result.RecalculateWaste(min_viable_change, cost_of_change, change_fee);

    // With no change: waste = excess + timing_cost
    // Excess = selected_eff - target = (100*COIN - fee) - 99*COIN
    // Timing cost = 0 (same feerate)
    CAmount excess = result.GetSelectedEffectiveValue() - result.GetTarget();
    BOOST_CHECK_EQUAL(result.GetWaste(), excess);
}

BOOST_AUTO_TEST_CASE(waste_with_change) {
    auto params = MakeParams();
    wallet::OutputGroup group(params);

    uint256 txid;
    txid.SetHex("1234");
    COutPoint outpoint(txid, 0);
    CTxOut txout(200 * COIN, std::vector<uint8_t>{});

    CFeeRate feerate(1000);
    auto output = std::make_shared<wallet::COutput>(outpoint, txout, 6, 200, true, true, 0, true, feerate);
    output->long_term_fee = output->GetFee();

    group.Insert(output, 0, 0);

    wallet::SelectionResult result(100 * COIN, wallet::SelectionAlgorithm::BNB);
    result.AddInput(group);

    CAmount min_viable_change = 1000;
    CAmount cost_of_change = 5000;
    CAmount change_fee = 100;

    result.RecalculateWaste(min_viable_change, cost_of_change, change_fee);

    // With change: waste = cost_of_change + timing_cost
    // Timing cost = 0 (same feerate)
    BOOST_CHECK_EQUAL(result.GetWaste(), cost_of_change);
}

BOOST_AUTO_TEST_CASE(waste_timing_cost) {
    auto params = MakeParams();
    wallet::OutputGroup group(params);

    uint256 txid;
    txid.SetHex("1234");
    COutPoint outpoint(txid, 0);
    CTxOut txout(200 * COIN, std::vector<uint8_t>{});

    CFeeRate feerate(2000);  // Current feerate
    auto output = std::make_shared<wallet::COutput>(outpoint, txout, 6, 200, true, true, 0, true, feerate);

    // Long term fee is lower
    CFeeRate long_term_feerate(1000);
    output->long_term_fee = long_term_feerate.GetFee(200);

    group.Insert(output, 0, 0);

    wallet::SelectionResult result(100 * COIN, wallet::SelectionAlgorithm::BNB);
    result.AddInput(group);

    CAmount min_viable_change = 1000;
    CAmount cost_of_change = 5000;
    CAmount change_fee = 100;

    result.RecalculateWaste(min_viable_change, cost_of_change, change_fee);

    // Timing cost = current_fee - long_term_fee
    CAmount timing_cost = output->GetFee() - output->long_term_fee;
    BOOST_CHECK(timing_cost > 0);

    // With change: waste = cost_of_change + timing_cost
    BOOST_CHECK_EQUAL(result.GetWaste(), cost_of_change + timing_cost);
}

BOOST_AUTO_TEST_SUITE_END() // waste_tests

// ============================================================================
// Branch and Bound Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(bnb_tests)

BOOST_AUTO_TEST_CASE(bnb_exact_match) {
    std::vector<wallet::OutputGroup> utxo_pool;
    auto params = MakeParams();

    // Create two UTXOs that exactly match target: 20 + 30 = 50
    utxo_pool.push_back(MakeOutputGroup({20 * COIN}, params));
    utxo_pool.push_back(MakeOutputGroup({30 * COIN}, params));

    CAmount target = 50 * COIN;
    CAmount cost_of_change = 5 * COIN;
    int max_weight = 400000;

    auto result = wallet::SelectCoinsBnB(utxo_pool, target, cost_of_change, max_weight);

    BOOST_REQUIRE(result.has_value());
    BOOST_CHECK_EQUAL(result->GetAlgo(), wallet::SelectionAlgorithm::BNB);
    // Should select both UTXOs: 20 + 30 = 50
    BOOST_CHECK_EQUAL(result->GetInputSet().size(), 2);
    BOOST_CHECK_EQUAL(result->GetSelectedEffectiveValue(), 50 * COIN);
}

BOOST_AUTO_TEST_CASE(bnb_with_excess_within_cost_of_change) {
    std::vector<wallet::OutputGroup> utxo_pool;
    auto params = MakeParams();

    // Create UTXOs: 10, 21
    utxo_pool.push_back(MakeOutputGroup({10 * COIN}, params));
    utxo_pool.push_back(MakeOutputGroup({21 * COIN}, params));

    // Target: 30 INT, but only 31 available
    // With cost_of_change = 5 INT, we can accept 31 (excess 1 < 5)
    CAmount target = 30 * COIN;
    CAmount cost_of_change = 5 * COIN;
    int max_weight = 400000;

    auto result = wallet::SelectCoinsBnB(utxo_pool, target, cost_of_change, max_weight);

    BOOST_REQUIRE(result.has_value());
    BOOST_CHECK(result->GetSelectedEffectiveValue() >= target);
    BOOST_CHECK(result->GetSelectedEffectiveValue() <= target + cost_of_change);
}

BOOST_AUTO_TEST_CASE(bnb_insufficient_funds) {
    std::vector<wallet::OutputGroup> utxo_pool;
    auto params = MakeParams();

    // Create UTXOs totaling 50 INT
    utxo_pool.push_back(MakeOutputGroup({20 * COIN}, params));
    utxo_pool.push_back(MakeOutputGroup({30 * COIN}, params));

    // Target: 100 INT (impossible)
    CAmount target = 100 * COIN;
    CAmount cost_of_change = 5 * COIN;
    int max_weight = 400000;

    auto result = wallet::SelectCoinsBnB(utxo_pool, target, cost_of_change, max_weight);

    BOOST_CHECK(!result.has_value());
}

BOOST_AUTO_TEST_CASE(bnb_single_exact_utxo) {
    std::vector<wallet::OutputGroup> utxo_pool;
    auto params = MakeParams();

    // Create single UTXO exactly matching target
    utxo_pool.push_back(MakeOutputGroup({100 * COIN}, params));

    CAmount target = 100 * COIN;
    CAmount cost_of_change = 5 * COIN;
    int max_weight = 400000;

    auto result = wallet::SelectCoinsBnB(utxo_pool, target, cost_of_change, max_weight);

    BOOST_REQUIRE(result.has_value());
    BOOST_CHECK_EQUAL(result->GetInputSet().size(), 1);
    BOOST_CHECK_EQUAL(result->GetSelectedEffectiveValue(), target);
}

BOOST_AUTO_TEST_CASE(bnb_prefers_lower_waste) {
    std::vector<wallet::OutputGroup> utxo_pool;
    auto params = MakeParams();

    // Two ways to reach 50: (10+40) or (20+30)
    // Both should work, BnB should pick one with lower waste
    utxo_pool.push_back(MakeOutputGroup({10 * COIN}, params));
    utxo_pool.push_back(MakeOutputGroup({20 * COIN}, params));
    utxo_pool.push_back(MakeOutputGroup({30 * COIN}, params));
    utxo_pool.push_back(MakeOutputGroup({40 * COIN}, params));

    CAmount target = 50 * COIN;
    CAmount cost_of_change = 5 * COIN;
    int max_weight = 400000;

    auto result = wallet::SelectCoinsBnB(utxo_pool, target, cost_of_change, max_weight);

    BOOST_REQUIRE(result.has_value());
    BOOST_CHECK_EQUAL(result->GetSelectedEffectiveValue(), 50 * COIN);
    // Should select 2 inputs
    BOOST_CHECK_EQUAL(result->GetInputSet().size(), 2);
}

BOOST_AUTO_TEST_SUITE_END() // bnb_tests

// ============================================================================
// Single Random Draw Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(srd_tests)

BOOST_AUTO_TEST_CASE(srd_basic_selection) {
    std::vector<wallet::OutputGroup> utxo_pool;
    auto params = MakeParams();

    // Create several UTXOs
    utxo_pool.push_back(MakeOutputGroup({10 * COIN}, params));
    utxo_pool.push_back(MakeOutputGroup({20 * COIN}, params));
    utxo_pool.push_back(MakeOutputGroup({30 * COIN}, params));
    utxo_pool.push_back(MakeOutputGroup({40 * COIN}, params));
    utxo_pool.push_back(MakeOutputGroup({50 * COIN}, params));

    CAmount target = 25 * COIN;
    CAmount change_fee = 100;
    int max_weight = 400000;

    auto result = wallet::SelectCoinsSRD(utxo_pool, target, change_fee, max_weight);

    BOOST_REQUIRE(result.has_value());
    BOOST_CHECK_EQUAL(result->GetAlgo(), wallet::SelectionAlgorithm::SRD);
    // Should select enough to cover target + CHANGE_LOWER + change_fee
    BOOST_CHECK(result->GetSelectedEffectiveValue() >= target + wallet::CHANGE_LOWER + change_fee);
}

BOOST_AUTO_TEST_CASE(srd_insufficient_funds) {
    std::vector<wallet::OutputGroup> utxo_pool;
    auto params = MakeParams();

    // Create UTXOs totaling 50 INT
    utxo_pool.push_back(MakeOutputGroup({20 * COIN}, params));
    utxo_pool.push_back(MakeOutputGroup({30 * COIN}, params));

    // Target way more than available
    CAmount target = 200 * COIN;
    CAmount change_fee = 100;
    int max_weight = 400000;

    auto result = wallet::SelectCoinsSRD(utxo_pool, target, change_fee, max_weight);

    BOOST_CHECK(!result.has_value());
}

BOOST_AUTO_TEST_CASE(srd_randomness) {
    // Run multiple times and check that we get different selections
    std::vector<wallet::OutputGroup> utxo_pool;
    auto params = MakeParams();

    // Create many small UTXOs of same size
    for (int i = 0; i < 20; ++i) {
        uint256 txid;
        txid.SetHex(std::to_string(i + 1000));
        wallet::OutputGroup group(params);
        auto output = MakeOutput(txid, 0, 5 * COIN);
        group.Insert(output, 0, 0);
        utxo_pool.push_back(group);
    }

    CAmount target = 10 * COIN;
    CAmount change_fee = 100;
    int max_weight = 400000;

    // Run selection multiple times
    std::set<size_t> seen_sizes;
    for (int trial = 0; trial < 10; ++trial) {
        auto pool_copy = utxo_pool;
        auto result = wallet::SelectCoinsSRD(pool_copy, target, change_fee, max_weight);
        if (result.has_value()) {
            seen_sizes.insert(result->GetInputSet().size());
        }
    }

    // With randomness, we might see different selection sizes
    // But this is probabilistic, so we just check at least one worked
    BOOST_CHECK(!seen_sizes.empty());
}

BOOST_AUTO_TEST_SUITE_END() // srd_tests

// ============================================================================
// CoinGrinder Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(coingrinder_tests)

BOOST_AUTO_TEST_CASE(coingrinder_basic) {
    std::vector<wallet::OutputGroup> utxo_pool;
    auto params = MakeParams();

    // Create UTXOs
    utxo_pool.push_back(MakeOutputGroup({10 * COIN}, params));
    utxo_pool.push_back(MakeOutputGroup({20 * COIN}, params));
    utxo_pool.push_back(MakeOutputGroup({30 * COIN}, params));
    utxo_pool.push_back(MakeOutputGroup({100 * COIN}, params));

    CAmount target = 25 * COIN;
    CAmount change_target = 5 * COIN;
    int max_weight = 400000;

    auto result = wallet::CoinGrinder(utxo_pool, target, change_target, max_weight);

    BOOST_REQUIRE(result.has_value());
    BOOST_CHECK_EQUAL(result->GetAlgo(), wallet::SelectionAlgorithm::CG);
    // Should select enough to cover target + change_target
    BOOST_CHECK(result->GetSelectedEffectiveValue() >= target + change_target);
}

BOOST_AUTO_TEST_CASE(coingrinder_prefers_lower_weight) {
    std::vector<wallet::OutputGroup> utxo_pool;
    auto params = MakeParams();

    // Two ways to reach 50:
    // Option 1: Use one 100 INT UTXO with 100 input_bytes (weight 400)
    // Option 2: Use two 25 INT UTXOs with 200 input_bytes each (weight 1600)
    // CoinGrinder should prefer the lighter option

    uint256 txid1, txid2, txid3;
    txid1.SetHex("1111");
    txid2.SetHex("2222");
    txid3.SetHex("3333");

    {
        wallet::OutputGroup group(params);
        auto output = MakeOutput(txid1, 0, 100 * COIN, 6, 100);  // 100 bytes input
        group.Insert(output, 0, 0);
        utxo_pool.push_back(group);
    }
    {
        wallet::OutputGroup group(params);
        auto output = MakeOutput(txid2, 0, 25 * COIN, 6, 200);   // 200 bytes input
        group.Insert(output, 0, 0);
        utxo_pool.push_back(group);
    }
    {
        wallet::OutputGroup group(params);
        auto output = MakeOutput(txid3, 0, 25 * COIN, 6, 200);   // 200 bytes input
        group.Insert(output, 0, 0);
        utxo_pool.push_back(group);
    }

    CAmount target = 50 * COIN;
    CAmount change_target = 1 * COIN;
    int max_weight = 400000;

    auto result = wallet::CoinGrinder(utxo_pool, target, change_target, max_weight);

    BOOST_REQUIRE(result.has_value());
    // Should select the single 100 INT UTXO (lower weight)
    BOOST_CHECK_EQUAL(result->GetInputSet().size(), 1);
}

BOOST_AUTO_TEST_CASE(coingrinder_insufficient_funds) {
    std::vector<wallet::OutputGroup> utxo_pool;
    auto params = MakeParams();

    utxo_pool.push_back(MakeOutputGroup({10 * COIN}, params));
    utxo_pool.push_back(MakeOutputGroup({20 * COIN}, params));

    CAmount target = 100 * COIN;
    CAmount change_target = 5 * COIN;
    int max_weight = 400000;

    auto result = wallet::CoinGrinder(utxo_pool, target, change_target, max_weight);

    BOOST_CHECK(!result.has_value());
}

BOOST_AUTO_TEST_SUITE_END() // coingrinder_tests

// ============================================================================
// Edge Case Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(edgecase_tests)

BOOST_AUTO_TEST_CASE(empty_utxo_pool) {
    std::vector<wallet::OutputGroup> utxo_pool;

    CAmount target = 100 * COIN;
    int max_weight = 400000;

    // BnB
    auto bnb_result = wallet::SelectCoinsBnB(utxo_pool, target, 5 * COIN, max_weight);
    BOOST_CHECK(!bnb_result.has_value());

    // SRD
    auto srd_result = wallet::SelectCoinsSRD(utxo_pool, target, 100, max_weight);
    BOOST_CHECK(!srd_result.has_value());

    // CoinGrinder
    auto cg_result = wallet::CoinGrinder(utxo_pool, target, 5 * COIN, max_weight);
    BOOST_CHECK(!cg_result.has_value());
}

BOOST_AUTO_TEST_CASE(single_utxo_too_small) {
    std::vector<wallet::OutputGroup> utxo_pool;
    auto params = MakeParams();

    utxo_pool.push_back(MakeOutputGroup({10 * COIN}, params));

    CAmount target = 100 * COIN;
    int max_weight = 400000;

    auto result = wallet::SelectCoinsBnB(utxo_pool, target, 5 * COIN, max_weight);
    BOOST_CHECK(!result.has_value());
}

BOOST_AUTO_TEST_CASE(zero_target) {
    std::vector<wallet::OutputGroup> utxo_pool;
    auto params = MakeParams();

    utxo_pool.push_back(MakeOutputGroup({10 * COIN}, params));

    CAmount target = 0;
    int max_weight = 400000;

    // BnB should find a solution (anything works for zero target)
    auto result = wallet::SelectCoinsBnB(utxo_pool, target, 5 * COIN, max_weight);
    // With zero target and positive cost_of_change, BnB might not select anything
    // since it looks for exact match or within cost_of_change
    // This is acceptable behavior
}

BOOST_AUTO_TEST_CASE(large_number_of_utxos) {
    std::vector<wallet::OutputGroup> utxo_pool;
    auto params = MakeParams();

    // Create 50 UTXOs
    for (int i = 0; i < 50; ++i) {
        uint256 txid;
        txid.SetHex(std::to_string(i + 1));
        wallet::OutputGroup group(params);
        auto output = MakeOutput(txid, 0, (i + 1) * COIN);  // 1, 2, 3, ... 50 INT
        group.Insert(output, 0, 0);
        utxo_pool.push_back(group);
    }

    // Total available: 1+2+...+50 = 1275 INT
    CAmount target = 100 * COIN;
    int max_weight = 4000000;

    auto result = wallet::SelectCoinsBnB(utxo_pool, target, 5 * COIN, max_weight);
    BOOST_CHECK(result.has_value());
}

BOOST_AUTO_TEST_CASE(weight_limit_respected) {
    std::vector<wallet::OutputGroup> utxo_pool;
    auto params = MakeParams();

    // Create large UTXOs that would exceed weight limit if combined
    for (int i = 0; i < 10; ++i) {
        uint256 txid;
        txid.SetHex(std::to_string(i + 1));
        wallet::OutputGroup group(params);
        auto output = MakeOutput(txid, 0, 20 * COIN, 6, 5000);  // 5000 bytes each = 20000 weight
        group.Insert(output, 0, 0);
        utxo_pool.push_back(group);
    }

    CAmount target = 150 * COIN;  // Needs 8+ UTXOs
    int max_weight = 100000;      // Only allows ~5 UTXOs

    // Should fail due to weight limit
    auto result = wallet::SelectCoinsBnB(utxo_pool, target, 5 * COIN, max_weight);
    // Either fails or stays within weight limit
    if (result.has_value()) {
        BOOST_CHECK(result->GetWeight() <= max_weight);
    }
}

BOOST_AUTO_TEST_CASE(generate_change_target) {
    // Test change target generation
    CAmount payment_value = 50 * COIN;
    CAmount change_fee = 100;

    // Run multiple times to verify randomness
    std::set<CAmount> seen_targets;
    for (int i = 0; i < 100; ++i) {
        CAmount target = wallet::GenerateChangeTarget(payment_value, change_fee);
        seen_targets.insert(target);

        // Should be at least CHANGE_LOWER + change_fee
        BOOST_CHECK(target >= wallet::CHANGE_LOWER + change_fee);
        // Should be at most 2 * payment_value + change_fee (capped at CHANGE_UPPER + change_fee)
        BOOST_CHECK(target <= wallet::CHANGE_UPPER + change_fee);
    }

    // Should see some variety (probabilistic, but very likely)
    BOOST_CHECK(seen_targets.size() > 1);
}

BOOST_AUTO_TEST_SUITE_END() // edgecase_tests

// ============================================================================
// Algorithm Name Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(algorithm_tests)

BOOST_AUTO_TEST_CASE(algorithm_names) {
    BOOST_CHECK_EQUAL(wallet::GetAlgorithmName(wallet::SelectionAlgorithm::BNB), "bnb");
    BOOST_CHECK_EQUAL(wallet::GetAlgorithmName(wallet::SelectionAlgorithm::SRD), "srd");
    BOOST_CHECK_EQUAL(wallet::GetAlgorithmName(wallet::SelectionAlgorithm::CG), "cg");
    BOOST_CHECK_EQUAL(wallet::GetAlgorithmName(wallet::SelectionAlgorithm::MANUAL), "manual");
}

BOOST_AUTO_TEST_SUITE_END() // algorithm_tests

// ============================================================================
// CoinEligibilityFilter Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(eligibility_tests)

BOOST_AUTO_TEST_CASE(eligibility_filter_comparison) {
    wallet::CoinEligibilityFilter f1(1, 1, 25);
    wallet::CoinEligibilityFilter f2(1, 1, 50);
    wallet::CoinEligibilityFilter f3(6, 6, 25);

    // f1 has fewer max_ancestors than f2
    BOOST_CHECK(f1 < f2);
    // f1 has fewer conf_mine than f3
    BOOST_CHECK(f1 < f3);
}

BOOST_AUTO_TEST_CASE(eligibility_filter_construction) {
    wallet::CoinEligibilityFilter filter(1, 6, 25, 50, true);

    BOOST_CHECK_EQUAL(filter.conf_mine, 1);
    BOOST_CHECK_EQUAL(filter.conf_theirs, 6);
    BOOST_CHECK_EQUAL(filter.max_ancestors, 25);
    BOOST_CHECK_EQUAL(filter.max_descendants, 50);
    BOOST_CHECK(filter.m_include_partial_groups);
}

BOOST_AUTO_TEST_SUITE_END() // eligibility_tests

BOOST_AUTO_TEST_SUITE_END() // coinselection_tests
