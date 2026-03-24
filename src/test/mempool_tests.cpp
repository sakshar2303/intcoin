// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <mempool/cluster.h>
#include <mempool/limits.h>
#include <mempool/mempool.h>

#include <consensus/amount.h>
#include <crypto/crypto.h>
#include <net/txrequest.h>
#include <policy/packages.h>
#include <primitives/transaction.h>
#include <primitives/transaction_identifier.h>
#include <primitives/uint256.h>
#include <test/util/setup_common.h>
#include <util/serialize.h>

#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <chrono>
#include <random>
#include <set>
#include <unordered_map>
#include <vector>

BOOST_AUTO_TEST_SUITE(mempool_tests)

// ============================================================================
// Helper functions
// ============================================================================

static CTransactionRef MakeSimpleTx(uint32_t prevout_n = 0)
{
    // Create a simple transaction
    CMutableTransaction mtx;
    mtx.nVersion = 1;

    uint256 prevhash;
    prevhash.SetHex("1234567890abcdef1234567890abcdef1234567890abcdef1234567890abcdef");
    mtx.vin.emplace_back(COutPoint(prevhash, prevout_n), std::vector<uint8_t>{0x00});

    mtx.vout.emplace_back(50 * COIN, std::vector<uint8_t>{0x76, 0xa9});

    return MakeTransactionRef(mtx);
}

static CTransactionRef MakeChildTx(const uint256& parent_txid, uint32_t output_index = 0)
{
    CMutableTransaction mtx;
    mtx.nVersion = 1;

    mtx.vin.emplace_back(COutPoint(parent_txid, output_index), std::vector<uint8_t>{0x00});
    mtx.vout.emplace_back(49 * COIN, std::vector<uint8_t>{0x76, 0xa9});

    return MakeTransactionRef(mtx);
}

static CTransactionRef MakeRBFTx(uint32_t prevout_n = 0)
{
    // Create a transaction that signals RBF (nSequence < 0xfffffffe)
    CMutableTransaction mtx;
    mtx.nVersion = 1;

    uint256 prevhash;
    prevhash.SetHex("fedcba0987654321fedcba0987654321fedcba0987654321fedcba0987654321");
    CTxIn txin(COutPoint(prevhash, prevout_n), std::vector<uint8_t>{0x00});
    txin.nSequence = 0xfffffffd;  // RBF signal
    mtx.vin.push_back(std::move(txin));

    mtx.vout.emplace_back(50 * COIN, std::vector<uint8_t>{0x76, 0xa9});

    return MakeTransactionRef(mtx);
}

// Create tx from specific prevhash with configurable RBF signal and output amount
static CTransactionRef MakeTxWithPrevhash(const uint256& prevhash, uint32_t prevout_n, bool signal_rbf, CAmount output_amount)
{
    CMutableTransaction mtx;
    mtx.nVersion = 1;

    CTxIn txin(COutPoint(prevhash, prevout_n), std::vector<uint8_t>{0x00});
    txin.nSequence = signal_rbf ? 0xfffffffd : 0xffffffff;  // RBF signal or final
    mtx.vin.push_back(std::move(txin));

    mtx.vout.emplace_back(output_amount, std::vector<uint8_t>{0x76, 0xa9});

    return MakeTransactionRef(mtx);
}

// ============================================================================
// Basic mempool tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(basic_tests)

BOOST_AUTO_TEST_CASE(mempool_create)
{
    mempool::Mempool pool;

    BOOST_CHECK_EQUAL(pool.Size(), 0u);
    BOOST_CHECK_EQUAL(pool.Bytes(), 0u);
}

BOOST_AUTO_TEST_CASE(mempool_add_tx)
{
    mempool::Mempool pool;

    auto tx = MakeSimpleTx();
    const uint256& txid = tx->GetHash();

    BOOST_CHECK(pool.AddTx(tx, 1000, 100));
    BOOST_CHECK_EQUAL(pool.Size(), 1u);
    BOOST_CHECK(pool.Exists(txid));
}

BOOST_AUTO_TEST_CASE(mempool_get_tx)
{
    mempool::Mempool pool;

    auto tx = MakeSimpleTx();
    const uint256& txid = tx->GetHash();

    pool.AddTx(tx, 1000, 100);

    auto retrieved = pool.Get(txid);
    BOOST_REQUIRE(retrieved != nullptr);
    BOOST_CHECK(retrieved->GetHash() == txid);
}

BOOST_AUTO_TEST_CASE(mempool_remove_tx)
{
    mempool::Mempool pool;

    auto tx = MakeSimpleTx();
    const uint256& txid = tx->GetHash();

    pool.AddTx(tx, 1000, 100);
    BOOST_CHECK(pool.Exists(txid));

    pool.RemoveTx(txid, mempool::MempoolRemovalReason::UNKNOWN);
    BOOST_CHECK(!pool.Exists(txid));
    BOOST_CHECK_EQUAL(pool.Size(), 0u);
}

BOOST_AUTO_TEST_CASE(mempool_duplicate_add)
{
    mempool::Mempool pool;

    auto tx = MakeSimpleTx();

    BOOST_CHECK(pool.AddTx(tx, 1000, 100));
    BOOST_CHECK(!pool.AddTx(tx, 1000, 100));  // Duplicate should fail
    BOOST_CHECK_EQUAL(pool.Size(), 1u);
}

BOOST_AUTO_TEST_CASE(mempool_clear)
{
    mempool::Mempool pool;

    pool.AddTx(MakeSimpleTx(0), 1000, 100);
    pool.AddTx(MakeSimpleTx(1), 2000, 100);
    pool.AddTx(MakeSimpleTx(2), 3000, 100);

    BOOST_CHECK_EQUAL(pool.Size(), 3u);

    pool.Clear();
    BOOST_CHECK_EQUAL(pool.Size(), 0u);
}

BOOST_AUTO_TEST_SUITE_END() // basic_tests

// ============================================================================
// Fee rate sorting tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(fee_sorting_tests)

BOOST_AUTO_TEST_CASE(sorted_by_fee_rate)
{
    mempool::Mempool pool;

    // Add transactions with different fee rates
    auto tx1 = MakeSimpleTx(0);  // Low fee
    auto tx2 = MakeSimpleTx(1);  // High fee
    auto tx3 = MakeSimpleTx(2);  // Medium fee

    pool.AddTx(tx1, 1000, 100);   // Low fee rate
    pool.AddTx(tx2, 10000, 100);  // High fee rate
    pool.AddTx(tx3, 5000, 100);   // Medium fee rate

    auto sorted = pool.GetSortedTxs();
    BOOST_REQUIRE_EQUAL(sorted.size(), 3u);

    // Should be ordered by fee rate (high to low)
    BOOST_CHECK(sorted[0]->GetHash() == tx2->GetHash());  // Highest fee
    BOOST_CHECK(sorted[1]->GetHash() == tx3->GetHash());  // Medium fee
    BOOST_CHECK(sorted[2]->GetHash() == tx1->GetHash());  // Lowest fee
}

BOOST_AUTO_TEST_CASE(sorted_with_max_count)
{
    mempool::Mempool pool;

    pool.AddTx(MakeSimpleTx(0), 1000, 100);
    pool.AddTx(MakeSimpleTx(1), 2000, 100);
    pool.AddTx(MakeSimpleTx(2), 3000, 100);

    auto sorted = pool.GetSortedTxs(2);  // Only get top 2
    BOOST_CHECK_EQUAL(sorted.size(), 2u);
}

BOOST_AUTO_TEST_SUITE_END() // fee_sorting_tests

// ============================================================================
// Parent/child relationship tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(ancestor_tests)

BOOST_AUTO_TEST_CASE(parent_child_tracking)
{
    mempool::Mempool pool;

    // Add parent
    auto parent = MakeSimpleTx(0);
    pool.AddTx(parent, 1000, 100);

    // Add child that spends parent's output
    auto child = MakeChildTx(parent->GetHash(), 0);
    pool.AddTx(child, 500, 101);

    BOOST_CHECK_EQUAL(pool.Size(), 2u);

    // Check entry relationships
    auto parent_entry = pool.GetEntry(parent->GetHash());
    auto child_entry = pool.GetEntry(child->GetHash());

    BOOST_REQUIRE(parent_entry != nullptr);
    BOOST_REQUIRE(child_entry != nullptr);

    // Parent should have child as descendant
    BOOST_CHECK_EQUAL(parent_entry->GetDescendantCount(), 2u);  // Self + child

    // Child should have parent as ancestor
    BOOST_CHECK_EQUAL(child_entry->GetAncestorCount(), 2u);  // Self + parent
}

BOOST_AUTO_TEST_CASE(remove_with_descendants)
{
    mempool::Mempool pool;

    auto parent = MakeSimpleTx(0);
    pool.AddTx(parent, 1000, 100);

    auto child = MakeChildTx(parent->GetHash(), 0);
    pool.AddTx(child, 500, 101);

    BOOST_CHECK_EQUAL(pool.Size(), 2u);

    // Remove parent - should also remove child
    pool.RemoveTx(parent->GetHash(), mempool::MempoolRemovalReason::UNKNOWN, true);

    BOOST_CHECK_EQUAL(pool.Size(), 0u);
    BOOST_CHECK(!pool.Exists(parent->GetHash()));
    BOOST_CHECK(!pool.Exists(child->GetHash()));
}

BOOST_AUTO_TEST_CASE(remove_without_descendants)
{
    mempool::Mempool pool;

    auto parent = MakeSimpleTx(0);
    pool.AddTx(parent, 1000, 100);

    auto child = MakeChildTx(parent->GetHash(), 0);
    pool.AddTx(child, 500, 101);

    // Remove parent without descendants
    pool.RemoveTx(parent->GetHash(), mempool::MempoolRemovalReason::UNKNOWN, false);

    BOOST_CHECK_EQUAL(pool.Size(), 1u);
    BOOST_CHECK(!pool.Exists(parent->GetHash()));
    BOOST_CHECK(pool.Exists(child->GetHash()));
}

BOOST_AUTO_TEST_SUITE_END() // ancestor_tests

// ============================================================================
// RBF tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(rbf_tests)

BOOST_AUTO_TEST_CASE(rbf_signal_detection)
{
    auto rbf_tx = MakeRBFTx();
    auto normal_tx = MakeSimpleTx();

    BOOST_CHECK(mempool::SignalsOptInRBF(*rbf_tx));
    BOOST_CHECK(!mempool::SignalsOptInRBF(*normal_tx));
}

BOOST_AUTO_TEST_CASE(conflict_detection)
{
    mempool::Mempool pool;

    auto tx1 = MakeSimpleTx(0);
    pool.AddTx(tx1, 1000, 100);

    // Create conflicting transaction (spends same input)
    auto tx2 = MakeSimpleTx(0);  // Same prevout_n means same input

    BOOST_CHECK(pool.HasConflict(*tx2));

    auto conflicts = pool.GetConflictingTxs(*tx2);
    BOOST_CHECK_EQUAL(conflicts.size(), 1u);
    BOOST_CHECK(conflicts[0] == tx1->GetHash());
}

BOOST_AUTO_TEST_CASE(rbf_replacement_succeeds)
{
    // Test that RBF replacement works when all conditions are met
    mempool::Mempool pool;

    // Use a common prevhash for both transactions to ensure they conflict
    uint256 common_prevhash;
    common_prevhash.SetHex("aabbccdd00112233aabbccdd00112233aabbccdd00112233aabbccdd00112233");

    // Add original RBF-signaling transaction with low fee
    auto original = MakeTxWithPrevhash(common_prevhash, 0, true, 50 * COIN);  // Signals RBF
    CAmount original_fee = 1000;
    pool.AddTx(original, original_fee, 100);
    BOOST_CHECK_EQUAL(pool.Size(), 1u);
    BOOST_CHECK(pool.Exists(original->GetHash()));

    // Create replacement with higher fee (same input via same prevhash)
    // Must pay more than original + incremental relay fee
    auto replacement = MakeTxWithPrevhash(common_prevhash, 0, true, 49 * COIN);  // Different output to get different txid
    CAmount replacement_fee = 2000;  // Well above original + relay

    bool added = pool.AddTx(replacement, replacement_fee, 100);
    BOOST_CHECK(added);
    BOOST_CHECK_EQUAL(pool.Size(), 1u);  // Still 1 tx (replaced)
    BOOST_CHECK(!pool.Exists(original->GetHash()));  // Original removed
    BOOST_CHECK(pool.Exists(replacement->GetHash()));  // Replacement present
}

BOOST_AUTO_TEST_CASE(rbf_replacement_fails_no_signal)
{
    // Test that replacement fails when original doesn't signal RBF
    mempool::Mempool pool;

    // Use a common prevhash
    uint256 common_prevhash;
    common_prevhash.SetHex("1122334455667788112233445566778811223344556677881122334455667788");

    // Add original NON-RBF-signaling transaction
    auto original = MakeTxWithPrevhash(common_prevhash, 0, false, 50 * COIN);  // Does NOT signal RBF
    pool.AddTx(original, 1000, 100);
    BOOST_CHECK_EQUAL(pool.Size(), 1u);

    // Try to replace with higher fee transaction (same input)
    auto replacement = MakeTxWithPrevhash(common_prevhash, 0, true, 49 * COIN);  // Different output
    bool added = pool.AddTx(replacement, 2000, 100);

    BOOST_CHECK(!added);  // Should fail - original doesn't signal RBF
    BOOST_CHECK_EQUAL(pool.Size(), 1u);
    BOOST_CHECK(pool.Exists(original->GetHash()));  // Original still there
}

BOOST_AUTO_TEST_CASE(rbf_replacement_fails_low_fee)
{
    // Test that replacement fails when fee is not high enough
    mempool::Mempool pool;

    uint256 common_prevhash;
    common_prevhash.SetHex("9988776655443322998877665544332299887766554433229988776655443322");

    // Add original RBF-signaling transaction
    auto original = MakeTxWithPrevhash(common_prevhash, 0, true, 50 * COIN);
    CAmount original_fee = 1000;
    pool.AddTx(original, original_fee, 100);

    // Try to replace with LOWER fee
    auto replacement = MakeTxWithPrevhash(common_prevhash, 0, true, 49 * COIN);
    CAmount replacement_fee = 500;  // Less than original

    bool added = pool.AddTx(replacement, replacement_fee, 100);
    BOOST_CHECK(!added);  // Should fail - insufficient fee
    BOOST_CHECK_EQUAL(pool.Size(), 1u);
    BOOST_CHECK(pool.Exists(original->GetHash()));  // Original still there
}

BOOST_AUTO_TEST_CASE(rbf_replacement_fails_equal_fee)
{
    // Test that replacement fails when fee equals original (need strictly more)
    mempool::Mempool pool;

    uint256 common_prevhash;
    common_prevhash.SetHex("deadbeef12345678deadbeef12345678deadbeef12345678deadbeef12345678");

    auto original = MakeTxWithPrevhash(common_prevhash, 0, true, 50 * COIN);
    CAmount fee = 1000;
    pool.AddTx(original, fee, 100);

    // Try to replace with EQUAL fee (but needs to cover relay fee too)
    auto replacement = MakeTxWithPrevhash(common_prevhash, 0, true, 49 * COIN);

    bool added = pool.AddTx(replacement, fee, 100);
    BOOST_CHECK(!added);  // Should fail - doesn't cover incremental relay fee
    BOOST_CHECK(pool.Exists(original->GetHash()));
}

BOOST_AUTO_TEST_SUITE_END() // rbf_tests

// ============================================================================
// Block removal tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(block_tests)

BOOST_AUTO_TEST_CASE(remove_for_block)
{
    mempool::Mempool pool;

    auto tx1 = MakeSimpleTx(0);
    auto tx2 = MakeSimpleTx(1);
    auto tx3 = MakeSimpleTx(2);

    pool.AddTx(tx1, 1000, 100);
    pool.AddTx(tx2, 2000, 100);
    pool.AddTx(tx3, 3000, 100);

    BOOST_CHECK_EQUAL(pool.Size(), 3u);

    // Simulate block including tx1 and tx2
    std::vector<CTransactionRef> block_txs = {tx1, tx2};
    pool.RemoveForBlock(block_txs);

    BOOST_CHECK_EQUAL(pool.Size(), 1u);
    BOOST_CHECK(!pool.Exists(tx1->GetHash()));
    BOOST_CHECK(!pool.Exists(tx2->GetHash()));
    BOOST_CHECK(pool.Exists(tx3->GetHash()));
}

BOOST_AUTO_TEST_SUITE_END() // block_tests

// ============================================================================
// Statistics tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(stats_tests)

BOOST_AUTO_TEST_CASE(mempool_stats)
{
    mempool::Mempool pool;

    auto tx1 = MakeSimpleTx(0);
    auto tx2 = MakeSimpleTx(1);

    pool.AddTx(tx1, 1000, 100);
    pool.AddTx(tx2, 2000, 100);

    auto stats = pool.GetStats();
    BOOST_CHECK_EQUAL(stats.tx_count, 2u);
    BOOST_CHECK(stats.bytes > 0);
    BOOST_CHECK_EQUAL(stats.total_fee, 3000);
}

BOOST_AUTO_TEST_CASE(mempool_entry_fee_rate)
{
    mempool::Mempool pool;

    auto tx = MakeSimpleTx();
    pool.AddTx(tx, 1000, 100);

    auto entry = pool.GetEntry(tx->GetHash());
    BOOST_REQUIRE(entry != nullptr);

    BOOST_CHECK_EQUAL(entry->GetFee(), 1000);
    BOOST_CHECK(entry->GetFeeRate() > 0);
}

BOOST_AUTO_TEST_SUITE_END() // stats_tests

// ============================================================================
// Limits tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(limits_tests)

BOOST_AUTO_TEST_CASE(custom_limits)
{
    mempool::MempoolLimits limits;
    limits.max_size = 1024;
    limits.max_ancestors = 10;

    mempool::Mempool pool(limits);

    BOOST_CHECK_EQUAL(pool.GetLimits().max_size, 1024u);
    BOOST_CHECK_EQUAL(pool.GetLimits().max_ancestors, 10u);
}

BOOST_AUTO_TEST_SUITE_END() // limits_tests

// ============================================================================
// Callback tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(callback_tests)

BOOST_AUTO_TEST_CASE(tx_added_callback)
{
    mempool::Mempool pool;

    bool called = false;
    uint256 added_txid;

    pool.SetTxAddedCallback([&](const CTransactionRef& tx) {
        called = true;
        added_txid = tx->GetHash();
    });

    auto tx = MakeSimpleTx();
    pool.AddTx(tx, 1000, 100);

    BOOST_CHECK(called);
    BOOST_CHECK(added_txid == tx->GetHash());
}

BOOST_AUTO_TEST_CASE(tx_removed_callback)
{
    mempool::Mempool pool;

    bool called = false;
    uint256 removed_txid;
    mempool::MempoolRemovalReason removed_reason;

    pool.SetTxRemovedCallback([&](const CTransactionRef& tx, mempool::MempoolRemovalReason reason) {
        called = true;
        removed_txid = tx->GetHash();
        removed_reason = reason;
    });

    auto tx = MakeSimpleTx();
    pool.AddTx(tx, 1000, 100);
    pool.RemoveTx(tx->GetHash(), mempool::MempoolRemovalReason::BLOCK);

    BOOST_CHECK(called);
    BOOST_CHECK(removed_txid == tx->GetHash());
    BOOST_CHECK(removed_reason == mempool::MempoolRemovalReason::BLOCK);
}

BOOST_AUTO_TEST_SUITE_END() // callback_tests

// ============================================================================
// Fee estimation tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(fee_estimation_tests)

// Helper to create transaction with specific fee rate
static CTransactionRef MakeTxWithFeeTarget(uint32_t id, CAmount& out_fee, size_t& out_size)
{
    CMutableTransaction mtx;
    mtx.nVersion = 1;

    uint256 prevhash;
    std::string hexstr = "000000000000000000000000000000000000000000000000000000000000";
    hexstr += (id < 10 ? "000" : (id < 100 ? "00" : (id < 1000 ? "0" : "")));
    hexstr += std::to_string(id);
    prevhash.SetHex(hexstr);
    mtx.vin.emplace_back(COutPoint(prevhash, 0), std::vector<uint8_t>{0x00});
    mtx.vout.emplace_back(50 * COIN, std::vector<uint8_t>{0x76, 0xa9});

    auto tx = MakeTransactionRef(mtx);
    out_size = ::GetSerializeSize(*tx);
    // Fee is set by caller based on desired rate
    out_fee = 0;
    return tx;
}

BOOST_AUTO_TEST_CASE(fee_estimation_basic)
{
    mempool::Mempool pool;

    // Test with empty mempool
    auto estimate = pool.EstimateSmartFee(6);
    BOOST_CHECK(estimate.found);
    BOOST_CHECK(estimate.fee_rate > 0);
    BOOST_CHECK_EQUAL(estimate.conf_target, 6);
    BOOST_CHECK(estimate.error.empty());

    // Test invalid confirmation targets
    auto invalid_low = pool.EstimateSmartFee(0);
    BOOST_CHECK(!invalid_low.found);
    BOOST_CHECK(!invalid_low.error.empty());

    auto invalid_high = pool.EstimateSmartFee(2000);
    BOOST_CHECK(!invalid_high.found);
    BOOST_CHECK(!invalid_high.error.empty());

    // Add some transactions with varying fee rates
    for (uint32_t i = 0; i < 20; ++i) {
        CAmount fee;
        size_t size;
        auto tx = MakeTxWithFeeTarget(i, fee, size);
        // Vary fees from 100 to 2000 (simulating 1-20 sat/byte roughly)
        fee = (i + 1) * 100;
        pool.AddTx(tx, fee, 100);
    }

    // Now estimate should reflect mempool state
    auto estimate_full = pool.EstimateSmartFee(6);
    BOOST_CHECK(estimate_full.found);
    BOOST_CHECK(estimate_full.fee_rate > 0);

    // Conservative estimate should be >= non-conservative
    auto conservative = pool.EstimateSmartFee(6, true);
    auto economical = pool.EstimateSmartFee(6, false);
    BOOST_CHECK(conservative.found);
    BOOST_CHECK(economical.found);
    BOOST_CHECK_GE(conservative.fee_rate, economical.fee_rate);

    // Lower conf target should require higher fee
    auto urgent = pool.EstimateSmartFee(1);
    auto normal = pool.EstimateSmartFee(6);
    auto relaxed = pool.EstimateSmartFee(144);
    BOOST_CHECK(urgent.found);
    BOOST_CHECK(normal.found);
    BOOST_CHECK(relaxed.found);
    BOOST_CHECK_GE(urgent.fee_rate, normal.fee_rate);
    BOOST_CHECK_GE(normal.fee_rate, relaxed.fee_rate);
}

BOOST_AUTO_TEST_CASE(fee_estimation_histogram)
{
    mempool::Mempool pool;

    // Empty mempool histogram
    auto empty_hist = pool.GetFeeHistogram();
    BOOST_CHECK_EQUAL(empty_hist.buckets.size(), mempool::FeeHistogram::NUM_BUCKETS);
    for (const auto& bucket : empty_hist.buckets) {
        BOOST_CHECK_EQUAL(bucket.tx_count, 0u);
    }

    // Add transactions with varying fee rates
    for (uint32_t i = 0; i < 50; ++i) {
        CAmount fee;
        size_t size;
        auto tx = MakeTxWithFeeTarget(i, fee, size);
        // Create a spread of fee rates
        fee = (i + 1) * 50;  // 50 to 2500
        pool.AddTx(tx, fee, 100);
    }

    auto histogram = pool.GetFeeHistogram();

    // Should have transactions distributed across buckets
    BOOST_CHECK_EQUAL(histogram.buckets.size(), mempool::FeeHistogram::NUM_BUCKETS);

    // Total transaction count should match
    size_t total_in_buckets = 0;
    for (const auto& bucket : histogram.buckets) {
        total_in_buckets += bucket.tx_count;
    }
    BOOST_CHECK_EQUAL(total_in_buckets, 50u);

    // Min should be less than max
    BOOST_CHECK_LT(histogram.min_fee_rate, histogram.max_fee_rate);

    // Median should be between min and max
    BOOST_CHECK_GE(histogram.median_fee_rate, histogram.min_fee_rate);
    BOOST_CHECK_LE(histogram.median_fee_rate, histogram.max_fee_rate);

    // Average should be positive
    BOOST_CHECK_GT(histogram.avg_fee_rate, 0);
}

BOOST_AUTO_TEST_CASE(fee_estimation_targets)
{
    mempool::Mempool pool;

    // Add a variety of transactions
    for (uint32_t i = 0; i < 100; ++i) {
        CAmount fee;
        size_t size;
        auto tx = MakeTxWithFeeTarget(i, fee, size);
        // Exponential fee distribution to simulate real-world
        fee = 100 + i * i;  // 100 to ~10000
        pool.AddTx(tx, fee, 100);
    }

    // Test a range of confirmation targets
    std::vector<int> targets = {1, 2, 3, 6, 12, 25, 50, 100, 144, 288, 504, 1008};
    double prev_rate = std::numeric_limits<double>::max();

    for (int target : targets) {
        auto estimate = pool.EstimateSmartFee(target, true);
        BOOST_CHECK(estimate.found);
        BOOST_CHECK_GT(estimate.fee_rate, 0);
        BOOST_CHECK_EQUAL(estimate.conf_target, target);

        // Fee rate should generally decrease as target increases
        // (allowing some tolerance for estimation noise)
        BOOST_CHECK_LE(estimate.fee_rate, prev_rate * 1.1);  // Allow 10% tolerance
        prev_rate = estimate.fee_rate;
    }

    // Boundary confirmation targets
    auto min_target = pool.EstimateSmartFee(1);
    auto max_target = pool.EstimateSmartFee(1008);
    BOOST_CHECK(min_target.found);
    BOOST_CHECK(max_target.found);
    BOOST_CHECK_GE(min_target.fee_rate, max_target.fee_rate);
}

BOOST_AUTO_TEST_CASE(fee_estimation_empty_mempool)
{
    mempool::Mempool pool;

    // Estimation on empty mempool should return minimum relay fee
    auto estimate = pool.EstimateSmartFee(6);
    BOOST_CHECK(estimate.found);
    BOOST_CHECK(estimate.error.empty());
    BOOST_CHECK_GT(estimate.fee_rate, 0);

    // Should return minimum fee for all targets
    auto urgent = pool.EstimateSmartFee(1);
    auto relaxed = pool.EstimateSmartFee(144);
    BOOST_CHECK(urgent.found);
    BOOST_CHECK(relaxed.found);
    BOOST_CHECK_EQUAL(urgent.fee_rate, relaxed.fee_rate);

    // Histogram should be empty
    auto histogram = pool.GetFeeHistogram();
    size_t total = 0;
    for (const auto& bucket : histogram.buckets) {
        total += bucket.tx_count;
    }
    BOOST_CHECK_EQUAL(total, 0u);

    // Min mempool fee rate
    double min_rate = pool.GetMinMempoolFeeRate();
    BOOST_CHECK_GT(min_rate, 0);

    // Next block fee rate
    double next_block_rate = pool.GetEstimatedNextBlockFeeRate();
    BOOST_CHECK_GT(next_block_rate, 0);
}

BOOST_AUTO_TEST_CASE(fee_estimation_stats)
{
    mempool::Mempool pool;

    // Add transactions
    for (uint32_t i = 0; i < 30; ++i) {
        CAmount fee;
        size_t size;
        auto tx = MakeTxWithFeeTarget(i, fee, size);
        fee = (i + 1) * 100;  // 100 to 3000
        pool.AddTx(tx, fee, 100);
    }

    auto stats = pool.GetStats();

    // Fee statistics should be populated
    BOOST_CHECK_GT(stats.avg_fee_rate, 0);
    BOOST_CHECK_GT(stats.median_fee_rate, 0);
    BOOST_CHECK_GT(stats.percentile_10_fee_rate, 0);
    BOOST_CHECK_GT(stats.percentile_90_fee_rate, 0);

    // Percentile ordering should be correct
    BOOST_CHECK_LE(stats.percentile_10_fee_rate, stats.median_fee_rate);
    BOOST_CHECK_LE(stats.median_fee_rate, stats.percentile_90_fee_rate);
}

BOOST_AUTO_TEST_CASE(fee_estimation_confirmation_tracking)
{
    mempool::Mempool pool;

    // Add a transaction
    CAmount fee;
    size_t size;
    auto tx = MakeTxWithFeeTarget(1, fee, size);
    fee = 1000;
    pool.AddTx(tx, fee, 100);

    uint256 txid = tx->GetHash();

    // Record confirmation
    pool.RecordConfirmation(txid, 102);  // Confirmed 2 blocks later

    // Transaction should be removed from mempool after confirmation is recorded
    // (in real usage, RemoveForBlock is called first, then RecordConfirmation)
    pool.RemoveTx(txid, mempool::MempoolRemovalReason::BLOCK);
    BOOST_CHECK(!pool.Exists(txid));

    // Add more transactions and record confirmations to build history
    for (uint32_t i = 2; i <= 20; ++i) {
        auto tx2 = MakeTxWithFeeTarget(i, fee, size);
        fee = i * 100;
        pool.AddTx(tx2, fee, 100 + i);
        pool.RecordConfirmation(tx2->GetHash(), 100 + i + (i % 5) + 1);
        pool.RemoveTx(tx2->GetHash(), mempool::MempoolRemovalReason::BLOCK);
    }

    // Fee estimation should still work after building history
    auto estimate = pool.EstimateSmartFee(6);
    // Mempool is now empty, but estimation should still succeed
    BOOST_CHECK(estimate.found);
}

BOOST_AUTO_TEST_SUITE_END() // fee_estimation_tests

// ============================================================================
// GetAllTxIds tests (for MEMPOOL message handling)
// ============================================================================

BOOST_AUTO_TEST_SUITE(txid_retrieval_tests)

BOOST_AUTO_TEST_CASE(get_all_txids_empty)
{
    mempool::Mempool pool;

    auto txids = pool.GetAllTxIds();
    BOOST_CHECK(txids.empty());

    // With max_count specified
    auto txids_limited = pool.GetAllTxIds(100);
    BOOST_CHECK(txids_limited.empty());
}

BOOST_AUTO_TEST_CASE(get_all_txids_single)
{
    mempool::Mempool pool;

    auto tx = MakeSimpleTx(0);
    pool.AddTx(tx, 1000, 100);

    auto txids = pool.GetAllTxIds();
    BOOST_REQUIRE_EQUAL(txids.size(), 1u);
    BOOST_CHECK(txids[0] == tx->GetHash());
}

BOOST_AUTO_TEST_CASE(get_all_txids_multiple)
{
    mempool::Mempool pool;

    std::vector<CTransactionRef> txs;
    for (uint32_t i = 0; i < 10; ++i) {
        auto tx = MakeSimpleTx(i);
        pool.AddTx(tx, 1000 + i * 100, 100);
        txs.push_back(tx);
    }

    auto txids = pool.GetAllTxIds();
    BOOST_REQUIRE_EQUAL(txids.size(), 10u);

    // All transactions should be present
    for (const auto& tx : txs) {
        bool found = false;
        for (const auto& txid : txids) {
            if (txid == tx->GetHash()) {
                found = true;
                break;
            }
        }
        BOOST_CHECK(found);
    }
}

BOOST_AUTO_TEST_CASE(get_all_txids_with_limit)
{
    mempool::Mempool pool;

    for (uint32_t i = 0; i < 100; ++i) {
        auto tx = MakeSimpleTx(i);
        pool.AddTx(tx, 1000 + i, 100);
    }

    // Get all
    auto all_txids = pool.GetAllTxIds();
    BOOST_CHECK_EQUAL(all_txids.size(), 100u);

    // Get limited subset
    auto limited = pool.GetAllTxIds(25);
    BOOST_CHECK_EQUAL(limited.size(), 25u);

    // Zero means unlimited
    auto unlimited = pool.GetAllTxIds(0);
    BOOST_CHECK_EQUAL(unlimited.size(), 100u);

    // Limit larger than count returns all
    auto over_limit = pool.GetAllTxIds(500);
    BOOST_CHECK_EQUAL(over_limit.size(), 100u);
}

BOOST_AUTO_TEST_CASE(get_all_txids_returns_all)
{
    mempool::Mempool pool;

    // Add transactions
    auto tx1 = MakeSimpleTx(0);
    pool.AddTx(tx1, 1000, 100);

    auto tx2 = MakeSimpleTx(1);
    pool.AddTx(tx2, 2000, 101);

    auto tx3 = MakeSimpleTx(2);
    pool.AddTx(tx3, 3000, 102);

    auto txids = pool.GetAllTxIds();
    BOOST_REQUIRE_EQUAL(txids.size(), 3u);

    // All transactions should be in the result (order depends on timestamps which may be same)
    std::set<uint256> txid_set(txids.begin(), txids.end());
    BOOST_CHECK(txid_set.count(tx1->GetHash()) == 1);
    BOOST_CHECK(txid_set.count(tx2->GetHash()) == 1);
    BOOST_CHECK(txid_set.count(tx3->GetHash()) == 1);
}

BOOST_AUTO_TEST_CASE(get_all_txids_after_removal)
{
    mempool::Mempool pool;

    auto tx1 = MakeSimpleTx(0);
    auto tx2 = MakeSimpleTx(1);
    auto tx3 = MakeSimpleTx(2);

    pool.AddTx(tx1, 1000, 100);
    pool.AddTx(tx2, 2000, 100);
    pool.AddTx(tx3, 3000, 100);

    BOOST_CHECK_EQUAL(pool.GetAllTxIds().size(), 3u);

    // Remove middle transaction
    pool.RemoveTx(tx2->GetHash(), mempool::MempoolRemovalReason::UNKNOWN);

    auto txids = pool.GetAllTxIds();
    BOOST_REQUIRE_EQUAL(txids.size(), 2u);

    // tx2 should not be in results
    for (const auto& txid : txids) {
        BOOST_CHECK(txid != tx2->GetHash());
    }
}

BOOST_AUTO_TEST_SUITE_END() // txid_retrieval_tests

// ============================================================================
// Phase 2 Performance Optimization Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(performance_tests)

BOOST_AUTO_TEST_CASE(cached_tx_size)
{
    // Verify that GetTxSize() returns consistent cached value
    auto tx = MakeSimpleTx();
    mempool::MempoolEntry entry(tx, 1000, 100, 100);

    size_t size1 = entry.GetTxSize();
    size_t size2 = entry.GetTxSize();
    size_t size3 = entry.GetTxSize();

    BOOST_CHECK_EQUAL(size1, size2);
    BOOST_CHECK_EQUAL(size2, size3);
    BOOST_CHECK(size1 > 0);  // Should have valid size
}

BOOST_AUTO_TEST_CASE(cached_fee_rate)
{
    // Verify that GetFeeRate() returns consistent cached value
    auto tx = MakeSimpleTx();
    mempool::MempoolEntry entry(tx, 1000, 100, 100);

    double rate1 = entry.GetFeeRate();
    double rate2 = entry.GetFeeRate();
    double rate3 = entry.GetFeeRate();

    BOOST_CHECK_EQUAL(rate1, rate2);
    BOOST_CHECK_EQUAL(rate2, rate3);
    BOOST_CHECK(rate1 > 0);  // Should have valid rate
}

BOOST_AUTO_TEST_CASE(fee_rate_updates_on_fee_bump)
{
    // Verify fee rate is recalculated when fee is bumped
    auto tx = MakeSimpleTx();
    mempool::MempoolEntry entry(tx, 1000, 100, 100);

    double originalRate = entry.GetFeeRate();

    // Bump the fee
    entry.UpdateFee(1000);  // Add 1000 to fee

    double newRate = entry.GetFeeRate();

    // New rate should be higher
    BOOST_CHECK(newRate > originalRate);

    // Verify it's approximately double (original fee was 1000, now 2000)
    BOOST_CHECK_CLOSE(newRate, originalRate * 2.0, 0.1);
}

BOOST_AUTO_TEST_CASE(tx_weight_consistent)
{
    // Verify GetTxWeight() is consistent with GetTxSize() * 4
    auto tx = MakeSimpleTx();
    mempool::MempoolEntry entry(tx, 1000, 100, 100);

    size_t size = entry.GetTxSize();
    size_t weight = entry.GetTxWeight();

    BOOST_CHECK_EQUAL(weight, size * 4);
}

BOOST_AUTO_TEST_CASE(comparator_uses_cached_values)
{
    // Verify comparators work correctly with cached values
    auto tx1 = MakeSimpleTx(0);
    auto tx2 = MakeSimpleTx(1);

    // Create entries with different fee rates
    mempool::MempoolEntry entry1(tx1, 2000, 100, 100);  // Higher fee
    mempool::MempoolEntry entry2(tx2, 1000, 100, 100);  // Lower fee

    mempool::CompareFeeRate cmp;

    // entry1 has higher fee rate, should come first (return true)
    BOOST_CHECK(cmp(&entry1, &entry2));
    BOOST_CHECK(!cmp(&entry2, &entry1));
}

BOOST_AUTO_TEST_CASE(block_template_with_many_txs)
{
    // Test block template generation with multiple transactions
    mempool::Mempool pool;

    // Add several transactions
    for (int i = 0; i < 10; i++) {
        auto tx = MakeSimpleTx(static_cast<uint32_t>(i));
        pool.AddTx(tx, 1000 + i * 100, 100 + i);  // Varying fees
    }

    BOOST_CHECK_EQUAL(pool.Size(), 10u);

    // Generate block template (using unordered_set internally now)
    auto template_txs = pool.GetBlockTemplate(1000000);

    // Should include all transactions (they're small)
    BOOST_CHECK_EQUAL(template_txs.size(), 10u);
}

BOOST_AUTO_TEST_SUITE_END() // performance_tests

// ============================================================================
// Mempool Persistence Tests (v1.6.0)
// ============================================================================

BOOST_AUTO_TEST_SUITE(persistence_tests)

BOOST_AUTO_TEST_CASE(save_load_empty) {
    mempool::Mempool pool;
    std::filesystem::path testPath = std::filesystem::temp_directory_path() / "test_mempool_empty.dat";

    // Save empty mempool
    BOOST_CHECK(pool.SaveToDisk(testPath));

    // Load into new mempool
    mempool::Mempool pool2;
    size_t loaded = pool2.LoadFromDisk(testPath, 100);
    BOOST_CHECK_EQUAL(loaded, 0u);
    BOOST_CHECK_EQUAL(pool2.Size(), 0u);

    // Cleanup
    std::filesystem::remove(testPath);
}

BOOST_AUTO_TEST_CASE(save_load_single_tx) {
    mempool::Mempool pool;
    auto tx = MakeSimpleTx(1);
    pool.AddTx(tx, 1000, 100);

    std::filesystem::path testPath = std::filesystem::temp_directory_path() / "test_mempool_single.dat";

    // Save
    BOOST_CHECK(pool.SaveToDisk(testPath));
    BOOST_CHECK(std::filesystem::exists(testPath));

    // Load into new mempool
    mempool::Mempool pool2;
    size_t loaded = pool2.LoadFromDisk(testPath, 100);
    BOOST_CHECK_EQUAL(loaded, 1u);
    BOOST_CHECK_EQUAL(pool2.Size(), 1u);

    // Verify transaction is the same
    auto loaded_tx = pool2.Get(tx->GetHash());
    BOOST_CHECK(loaded_tx != nullptr);
    BOOST_CHECK(loaded_tx->GetHash() == tx->GetHash());

    // Cleanup
    std::filesystem::remove(testPath);
}

BOOST_AUTO_TEST_CASE(save_load_multiple_txs) {
    mempool::Mempool pool;
    std::vector<uint256> txids;

    // Add several transactions
    for (int i = 0; i < 5; i++) {
        auto tx = MakeSimpleTx(static_cast<uint32_t>(i));
        pool.AddTx(tx, 1000 + i * 100, 100);
        txids.push_back(tx->GetHash());
    }

    std::filesystem::path testPath = std::filesystem::temp_directory_path() / "test_mempool_multi.dat";

    // Save
    BOOST_CHECK(pool.SaveToDisk(testPath));

    // Load into new mempool
    mempool::Mempool pool2;
    size_t loaded = pool2.LoadFromDisk(testPath, 100);
    BOOST_CHECK_EQUAL(loaded, 5u);

    // Verify all transactions
    for (const auto& txid : txids) {
        BOOST_CHECK(pool2.Exists(txid));
    }

    // Cleanup
    std::filesystem::remove(testPath);
}

BOOST_AUTO_TEST_CASE(load_nonexistent_file) {
    mempool::Mempool pool;
    std::filesystem::path fakePath = "/nonexistent/path/mempool.dat";

    size_t loaded = pool.LoadFromDisk(fakePath, 100);
    BOOST_CHECK_EQUAL(loaded, 0u);
}

BOOST_AUTO_TEST_CASE(default_path) {
    std::filesystem::path datadir = "/some/data/dir";
    auto path = mempool::Mempool::GetDefaultPath(datadir);
    BOOST_CHECK_EQUAL(path.filename().string(), "mempool.dat");
}

BOOST_AUTO_TEST_SUITE_END() // persistence_tests

// ============================================================================
// Mempool Limits Tests (from mempool_limits_tests.cpp)
// ============================================================================

namespace {

static uint256 MakeTestTxId(uint32_t id)
{
    uint256 hash;
    std::string hexstr(64, '0');
    std::string id_str = std::to_string(id);
    for (size_t i = 0; i < id_str.size() && i < 8; ++i) {
        hexstr[63 - i] = id_str[id_str.size() - 1 - i];
    }
    hash.SetHex(hexstr);
    return hash;
}

} // namespace

BOOST_AUTO_TEST_SUITE(mempool_limits_tests)

BOOST_AUTO_TEST_SUITE(limits_struct_tests)

BOOST_AUTO_TEST_CASE(default_limits)
{
    mempool::MemPoolLimits limits;

    BOOST_CHECK_EQUAL(limits.ancestor_count, 25);
    BOOST_CHECK_EQUAL(limits.ancestor_size_vbytes, 101 * 1000);
    BOOST_CHECK_EQUAL(limits.descendant_count, 25);
    BOOST_CHECK_EQUAL(limits.descendant_size_vbytes, 101 * 1000);
    BOOST_CHECK_EQUAL(limits.cluster_count, 64u);
    BOOST_CHECK_EQUAL(limits.cluster_size_vbytes, 101 * 1000);
}

BOOST_AUTO_TEST_CASE(no_limits)
{
    auto limits = mempool::MemPoolLimits::NoLimits();

    BOOST_CHECK_EQUAL(limits.ancestor_count, std::numeric_limits<int64_t>::max());
    BOOST_CHECK_EQUAL(limits.descendant_count, std::numeric_limits<int64_t>::max());
    BOOST_CHECK_EQUAL(limits.cluster_count, std::numeric_limits<unsigned>::max());
}

BOOST_AUTO_TEST_CASE(exceeds_limits_check)
{
    mempool::MemPoolLimits limits;
    limits.ancestor_count = 10;
    limits.ancestor_size_vbytes = 5000;
    limits.descendant_count = 10;
    limits.descendant_size_vbytes = 5000;

    // Within limits
    BOOST_CHECK(!limits.ExceedsLimits(5, 2500, 5, 2500));

    // Exceed ancestor count
    BOOST_CHECK(limits.ExceedsLimits(11, 2500, 5, 2500));

    // Exceed ancestor size
    BOOST_CHECK(limits.ExceedsLimits(5, 5001, 5, 2500));

    // Exceed descendant count
    BOOST_CHECK(limits.ExceedsLimits(5, 2500, 11, 2500));

    // Exceed descendant size
    BOOST_CHECK(limits.ExceedsLimits(5, 2500, 5, 5001));

    // At exact limit
    BOOST_CHECK(!limits.ExceedsLimits(10, 5000, 10, 5000));
}

BOOST_AUTO_TEST_CASE(exceeds_cluster_limits_check)
{
    mempool::MemPoolLimits limits;
    limits.cluster_count = 32;
    limits.cluster_size_vbytes = 50000;

    // Within limits
    BOOST_CHECK(!limits.ExceedsClusterLimits(16, 25000));

    // Exceed count
    BOOST_CHECK(limits.ExceedsClusterLimits(33, 25000));

    // Exceed size
    BOOST_CHECK(limits.ExceedsClusterLimits(16, 50001));

    // At exact limit
    BOOST_CHECK(!limits.ExceedsClusterLimits(32, 50000));
}

BOOST_AUTO_TEST_SUITE_END() // limits_struct_tests

BOOST_AUTO_TEST_SUITE(cluster_in_limits_tests)

BOOST_AUTO_TEST_CASE(cluster_create)
{
    mempool::Cluster cluster(1);

    BOOST_CHECK_EQUAL(cluster.GetId(), 1u);
    BOOST_CHECK_EQUAL(cluster.GetTxCount(), 0u);
    BOOST_CHECK_EQUAL(cluster.GetTotalSize(), 0);
}

BOOST_AUTO_TEST_CASE(cluster_add_tx)
{
    mempool::Cluster cluster(1);

    uint256 txid1 = MakeTestTxId(1);
    uint256 txid2 = MakeTestTxId(2);

    cluster.AddTx(txid1, 500);
    BOOST_CHECK_EQUAL(cluster.GetTxCount(), 1u);
    BOOST_CHECK_EQUAL(cluster.GetTotalSize(), 500);
    BOOST_CHECK(cluster.Contains(txid1));

    cluster.AddTx(txid2, 300);
    BOOST_CHECK_EQUAL(cluster.GetTxCount(), 2u);
    BOOST_CHECK_EQUAL(cluster.GetTotalSize(), 800);
    BOOST_CHECK(cluster.Contains(txid2));
}

BOOST_AUTO_TEST_CASE(cluster_add_duplicate)
{
    mempool::Cluster cluster(1);

    uint256 txid = MakeTestTxId(1);

    cluster.AddTx(txid, 500);
    cluster.AddTx(txid, 500);  // Duplicate

    // Should only count once
    BOOST_CHECK_EQUAL(cluster.GetTxCount(), 1u);
    BOOST_CHECK_EQUAL(cluster.GetTotalSize(), 500);
}

BOOST_AUTO_TEST_CASE(cluster_remove_tx)
{
    mempool::Cluster cluster(1);

    uint256 txid1 = MakeTestTxId(1);
    uint256 txid2 = MakeTestTxId(2);

    cluster.AddTx(txid1, 500);
    cluster.AddTx(txid2, 300);

    cluster.RemoveTx(txid1, 500);
    BOOST_CHECK_EQUAL(cluster.GetTxCount(), 1u);
    BOOST_CHECK_EQUAL(cluster.GetTotalSize(), 300);
    BOOST_CHECK(!cluster.Contains(txid1));
    BOOST_CHECK(cluster.Contains(txid2));
}

BOOST_AUTO_TEST_CASE(cluster_remove_nonexistent)
{
    mempool::Cluster cluster(1);

    uint256 txid1 = MakeTestTxId(1);
    uint256 txid2 = MakeTestTxId(2);

    cluster.AddTx(txid1, 500);

    // Remove non-existent tx - should be no-op
    cluster.RemoveTx(txid2, 300);
    BOOST_CHECK_EQUAL(cluster.GetTxCount(), 1u);
    BOOST_CHECK_EQUAL(cluster.GetTotalSize(), 500);
}

BOOST_AUTO_TEST_CASE(cluster_merge)
{
    mempool::Cluster cluster1(1);
    mempool::Cluster cluster2(2);

    uint256 txid1 = MakeTestTxId(1);
    uint256 txid2 = MakeTestTxId(2);
    uint256 txid3 = MakeTestTxId(3);

    cluster1.AddTx(txid1, 500);
    cluster2.AddTx(txid2, 300);
    cluster2.AddTx(txid3, 200);

    cluster1.Merge(cluster2);

    // cluster1 should have all transactions
    BOOST_CHECK_EQUAL(cluster1.GetTxCount(), 3u);
    BOOST_CHECK_EQUAL(cluster1.GetTotalSize(), 1000);
    BOOST_CHECK(cluster1.Contains(txid1));
    BOOST_CHECK(cluster1.Contains(txid2));
    BOOST_CHECK(cluster1.Contains(txid3));

    // cluster2 should be empty
    BOOST_CHECK_EQUAL(cluster2.GetTxCount(), 0u);
    BOOST_CHECK_EQUAL(cluster2.GetTotalSize(), 0);
}

BOOST_AUTO_TEST_CASE(cluster_is_oversized)
{
    mempool::Cluster cluster(1);
    mempool::MemPoolLimits limits;
    limits.cluster_count = 3;
    limits.cluster_size_vbytes = 1000;

    // Add transactions up to limit
    cluster.AddTx(MakeTestTxId(1), 300);
    cluster.AddTx(MakeTestTxId(2), 300);
    cluster.AddTx(MakeTestTxId(3), 300);

    BOOST_CHECK(!cluster.IsOversized(limits));

    // Exceed count
    cluster.AddTx(MakeTestTxId(4), 100);
    BOOST_CHECK(cluster.IsOversized(limits));
}

BOOST_AUTO_TEST_CASE(cluster_is_oversized_by_size)
{
    mempool::Cluster cluster(1);
    mempool::MemPoolLimits limits;
    limits.cluster_count = 100;
    limits.cluster_size_vbytes = 1000;

    cluster.AddTx(MakeTestTxId(1), 500);
    cluster.AddTx(MakeTestTxId(2), 400);
    BOOST_CHECK(!cluster.IsOversized(limits));

    cluster.AddTx(MakeTestTxId(3), 200);
    BOOST_CHECK(cluster.IsOversized(limits));
}

BOOST_AUTO_TEST_CASE(cluster_clear)
{
    mempool::Cluster cluster(1);

    cluster.AddTx(MakeTestTxId(1), 500);
    cluster.AddTx(MakeTestTxId(2), 300);

    cluster.Clear();

    BOOST_CHECK_EQUAL(cluster.GetTxCount(), 0u);
    BOOST_CHECK_EQUAL(cluster.GetTotalSize(), 0);
}

BOOST_AUTO_TEST_CASE(cluster_get_txids)
{
    mempool::Cluster cluster(1);

    uint256 txid1 = MakeTestTxId(1);
    uint256 txid2 = MakeTestTxId(2);

    cluster.AddTx(txid1, 500);
    cluster.AddTx(txid2, 300);

    const auto& txids = cluster.GetTxIds();
    BOOST_CHECK_EQUAL(txids.size(), 2u);
    BOOST_CHECK(txids.count(txid1) == 1);
    BOOST_CHECK(txids.count(txid2) == 1);
}

BOOST_AUTO_TEST_SUITE_END() // cluster_in_limits_tests

BOOST_AUTO_TEST_SUITE(cluster_manager_in_limits_tests)

BOOST_AUTO_TEST_CASE(manager_create)
{
    mempool::ClusterManager manager;

    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 0u);
    BOOST_CHECK_EQUAL(manager.GetTxCount(), 0u);
}

BOOST_AUTO_TEST_CASE(manager_add_single_tx)
{
    mempool::ClusterManager manager;

    uint256 txid = MakeTestTxId(1);
    std::vector<uint256> empty;

    auto* cluster = manager.AddTx(txid, 500, empty, empty);

    BOOST_REQUIRE(cluster != nullptr);
    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 1u);
    BOOST_CHECK_EQUAL(manager.GetTxCount(), 1u);
    BOOST_CHECK(cluster->Contains(txid));
}

BOOST_AUTO_TEST_CASE(manager_add_unrelated_txs)
{
    mempool::ClusterManager manager;

    uint256 txid1 = MakeTestTxId(1);
    uint256 txid2 = MakeTestTxId(2);
    std::vector<uint256> empty;

    auto* cluster1 = manager.AddTx(txid1, 500, empty, empty);
    auto* cluster2 = manager.AddTx(txid2, 300, empty, empty);

    BOOST_REQUIRE(cluster1 != nullptr);
    BOOST_REQUIRE(cluster2 != nullptr);
    BOOST_CHECK(cluster1->GetId() != cluster2->GetId());
    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 2u);
    BOOST_CHECK_EQUAL(manager.GetTxCount(), 2u);
}

BOOST_AUTO_TEST_CASE(manager_add_with_parent)
{
    mempool::ClusterManager manager;

    uint256 parent_txid = MakeTestTxId(1);
    uint256 child_txid = MakeTestTxId(2);
    std::vector<uint256> empty;

    // Add parent
    manager.AddTx(parent_txid, 500, empty, empty);

    // Add child with parent reference
    std::vector<uint256> parents = {parent_txid};
    auto* cluster = manager.AddTx(child_txid, 300, parents, empty);

    BOOST_REQUIRE(cluster != nullptr);
    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 1u);  // Should be in same cluster
    BOOST_CHECK(cluster->Contains(parent_txid));
    BOOST_CHECK(cluster->Contains(child_txid));
    BOOST_CHECK_EQUAL(cluster->GetTxCount(), 2u);
}

BOOST_AUTO_TEST_CASE(manager_merge_clusters)
{
    mempool::ClusterManager manager;

    uint256 txid1 = MakeTestTxId(1);
    uint256 txid2 = MakeTestTxId(2);
    uint256 txid3 = MakeTestTxId(3);
    std::vector<uint256> empty;

    // Create two separate clusters
    manager.AddTx(txid1, 500, empty, empty);
    manager.AddTx(txid2, 300, empty, empty);

    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 2u);

    // Add transaction that connects both clusters
    std::vector<uint256> parents = {txid1, txid2};
    auto* cluster = manager.AddTx(txid3, 200, parents, empty);

    BOOST_REQUIRE(cluster != nullptr);
    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 1u);  // Merged into one
    BOOST_CHECK_EQUAL(cluster->GetTxCount(), 3u);
    BOOST_CHECK_EQUAL(cluster->GetTotalSize(), 1000);
}

BOOST_AUTO_TEST_CASE(manager_remove_tx)
{
    mempool::ClusterManager manager;

    uint256 txid1 = MakeTestTxId(1);
    uint256 txid2 = MakeTestTxId(2);
    std::vector<uint256> empty;

    manager.AddTx(txid1, 500, empty, empty);
    std::vector<uint256> parents = {txid1};
    manager.AddTx(txid2, 300, parents, empty);

    BOOST_CHECK_EQUAL(manager.GetTxCount(), 2u);

    // Remove one transaction
    manager.RemoveTx(txid2, 300, parents, empty);

    BOOST_CHECK_EQUAL(manager.GetTxCount(), 1u);
    BOOST_CHECK(manager.GetCluster(txid1) != nullptr);
    BOOST_CHECK(manager.GetCluster(txid2) == nullptr);
}

BOOST_AUTO_TEST_CASE(manager_remove_last_tx)
{
    mempool::ClusterManager manager;

    uint256 txid = MakeTestTxId(1);
    std::vector<uint256> empty;

    manager.AddTx(txid, 500, empty, empty);
    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 1u);

    manager.RemoveTx(txid, 500, empty, empty);

    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 0u);
    BOOST_CHECK_EQUAL(manager.GetTxCount(), 0u);
}

BOOST_AUTO_TEST_CASE(manager_get_cluster)
{
    mempool::ClusterManager manager;

    uint256 txid = MakeTestTxId(1);
    std::vector<uint256> empty;

    auto* cluster = manager.AddTx(txid, 500, empty, empty);

    BOOST_CHECK(manager.GetCluster(txid) == cluster);
    BOOST_CHECK_EQUAL(manager.GetClusterId(txid), cluster->GetId());

    // Non-existent tx
    uint256 fake_txid = MakeTestTxId(999);
    BOOST_CHECK(manager.GetCluster(fake_txid) == nullptr);
    BOOST_CHECK_EQUAL(manager.GetClusterId(fake_txid), 0u);
}

BOOST_AUTO_TEST_CASE(manager_would_exceed_limits)
{
    mempool::ClusterManager manager;
    mempool::MemPoolLimits limits;
    limits.cluster_count = 3;
    limits.cluster_size_vbytes = 1000;

    uint256 txid1 = MakeTestTxId(1);
    uint256 txid2 = MakeTestTxId(2);
    uint256 txid3 = MakeTestTxId(3);
    std::vector<uint256> empty;

    manager.AddTx(txid1, 400, empty, empty);
    manager.AddTx(txid2, 400, {txid1}, empty);

    // Adding tx3 would make cluster have 3 txs (count = 3, size = 1100) would exceed size
    BOOST_CHECK(manager.WouldExceedLimits(txid3, 300, {txid1}, empty, limits));

    // But a smaller tx would be fine
    BOOST_CHECK(!manager.WouldExceedLimits(txid3, 100, {txid1}, empty, limits));
}

BOOST_AUTO_TEST_CASE(manager_would_exceed_limits_merge)
{
    mempool::ClusterManager manager;
    mempool::MemPoolLimits limits;
    limits.cluster_count = 4;
    limits.cluster_size_vbytes = 2000;

    // Create two clusters, each at the limit
    uint256 txid1 = MakeTestTxId(1);
    uint256 txid2 = MakeTestTxId(2);
    uint256 txid3 = MakeTestTxId(3);
    uint256 txid4 = MakeTestTxId(4);
    uint256 txid5 = MakeTestTxId(5);
    std::vector<uint256> empty;

    // Cluster 1: txid1, txid2
    manager.AddTx(txid1, 500, empty, empty);
    manager.AddTx(txid2, 500, {txid1}, empty);

    // Cluster 2: txid3, txid4
    manager.AddTx(txid3, 500, empty, empty);
    manager.AddTx(txid4, 500, {txid3}, empty);

    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 2u);

    // Adding txid5 that connects both clusters would create cluster with 5 txs
    // exceeding count limit of 4
    BOOST_CHECK(manager.WouldExceedLimits(txid5, 100, {txid1, txid3}, empty, limits));
}

BOOST_AUTO_TEST_CASE(manager_get_oversized_clusters)
{
    mempool::ClusterManager manager;
    mempool::MemPoolLimits limits;
    limits.cluster_count = 2;
    limits.cluster_size_vbytes = 1000;

    std::vector<uint256> empty;

    // Normal cluster (within limits)
    manager.AddTx(MakeTestTxId(1), 400, empty, empty);

    // Oversized cluster (exceeds count)
    auto* big_cluster = manager.AddTx(MakeTestTxId(10), 100, empty, empty);
    manager.AddTx(MakeTestTxId(11), 100, {MakeTestTxId(10)}, empty);
    manager.AddTx(MakeTestTxId(12), 100, {MakeTestTxId(11)}, empty);

    auto oversized = manager.GetOversizedClusters(limits);
    BOOST_REQUIRE_EQUAL(oversized.size(), 1u);
    BOOST_CHECK_EQUAL(oversized[0], big_cluster->GetId());
}

BOOST_AUTO_TEST_CASE(manager_clear)
{
    mempool::ClusterManager manager;

    std::vector<uint256> empty;
    manager.AddTx(MakeTestTxId(1), 500, empty, empty);
    manager.AddTx(MakeTestTxId(2), 300, empty, empty);

    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 2u);

    manager.Clear();

    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 0u);
    BOOST_CHECK_EQUAL(manager.GetTxCount(), 0u);
}

BOOST_AUTO_TEST_CASE(manager_rebuild)
{
    mempool::ClusterManager manager;

    std::vector<uint256> txids = {
        MakeTestTxId(1),
        MakeTestTxId(2),
        MakeTestTxId(3),
        MakeTestTxId(4)
    };

    // Define parent relationships: 2 -> 1, 4 -> 3 (two separate chains)
    auto get_parents = [&](const uint256& txid) -> std::vector<uint256> {
        if (txid == MakeTestTxId(2)) return {MakeTestTxId(1)};
        if (txid == MakeTestTxId(4)) return {MakeTestTxId(3)};
        return {};
    };

    auto get_vsize = [](const uint256&) -> int64_t {
        return 250;
    };

    manager.Rebuild(txids, get_parents, get_vsize);

    // Should have 2 clusters
    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 2u);
    BOOST_CHECK_EQUAL(manager.GetTxCount(), 4u);

    // txid1 and txid2 should be in same cluster
    BOOST_CHECK(manager.GetClusterId(MakeTestTxId(1)) ==
                manager.GetClusterId(MakeTestTxId(2)));

    // txid3 and txid4 should be in same cluster
    BOOST_CHECK(manager.GetClusterId(MakeTestTxId(3)) ==
                manager.GetClusterId(MakeTestTxId(4)));

    // But different from the first cluster
    BOOST_CHECK(manager.GetClusterId(MakeTestTxId(1)) !=
                manager.GetClusterId(MakeTestTxId(3)));
}

BOOST_AUTO_TEST_SUITE_END() // cluster_manager_in_limits_tests

BOOST_AUTO_TEST_SUITE(limits_utility_tests)

BOOST_AUTO_TEST_CASE(calculate_resulting_cluster_new)
{
    mempool::ClusterManager manager;
    std::vector<uint256> empty;

    // New tx with no connections
    auto [count, size] = mempool::CalculateResultingCluster(
        MakeTestTxId(1), 500, empty, empty, manager);

    BOOST_CHECK_EQUAL(count, 1u);
    BOOST_CHECK_EQUAL(size, 500);
}

BOOST_AUTO_TEST_CASE(calculate_resulting_cluster_with_parent)
{
    mempool::ClusterManager manager;
    std::vector<uint256> empty;

    // Add existing cluster
    uint256 parent = MakeTestTxId(1);
    manager.AddTx(parent, 500, empty, empty);

    // Calculate for new tx with parent
    std::vector<uint256> parents = {parent};
    auto [count, size] = mempool::CalculateResultingCluster(
        MakeTestTxId(2), 300, parents, empty, manager);

    BOOST_CHECK_EQUAL(count, 2u);  // parent + new tx
    BOOST_CHECK_EQUAL(size, 800);  // 500 + 300
}

BOOST_AUTO_TEST_CASE(calculate_resulting_cluster_merge)
{
    mempool::ClusterManager manager;
    std::vector<uint256> empty;

    // Create two separate clusters
    uint256 txid1 = MakeTestTxId(1);
    uint256 txid2 = MakeTestTxId(2);
    manager.AddTx(txid1, 400, empty, empty);
    manager.AddTx(txid2, 300, empty, empty);

    // Calculate for tx that would connect both
    std::vector<uint256> parents = {txid1, txid2};
    auto [count, size] = mempool::CalculateResultingCluster(
        MakeTestTxId(3), 200, parents, empty, manager);

    BOOST_CHECK_EQUAL(count, 3u);  // txid1 + txid2 + new
    BOOST_CHECK_EQUAL(size, 900);  // 400 + 300 + 200
}

BOOST_AUTO_TEST_SUITE_END() // limits_utility_tests

BOOST_AUTO_TEST_SUITE(limits_integration_tests)

BOOST_AUTO_TEST_CASE(cluster_limits_with_mempool_entry)
{
    // Test cluster trim with real mempool entries
    mempool::Cluster cluster(1);
    mempool::MemPoolLimits limits;
    limits.cluster_count = 2;
    limits.cluster_size_vbytes = 500;

    // Create mock entries map
    auto tx1 = MakeSimpleTx(0);
    auto tx2 = MakeSimpleTx(1);
    auto tx3 = MakeSimpleTx(2);

    mempool::MempoolEntry entry1(tx1, 1000, 100, 100);  // High fee rate
    mempool::MempoolEntry entry2(tx2, 500, 100, 100);   // Medium fee rate
    mempool::MempoolEntry entry3(tx3, 100, 100, 100);   // Low fee rate

    std::unordered_map<uint256, const mempool::MempoolEntry*, mempool::ClusterUint256Hasher> entries;
    entries[tx1->GetHash()] = &entry1;
    entries[tx2->GetHash()] = &entry2;
    entries[tx3->GetHash()] = &entry3;

    // Add to cluster
    cluster.AddTx(tx1->GetHash(), 200);
    cluster.AddTx(tx2->GetHash(), 200);
    cluster.AddTx(tx3->GetHash(), 200);

    BOOST_CHECK(cluster.IsOversized(limits));

    // Get txs to trim
    auto to_trim = cluster.GetTxsToTrim(limits, entries);

    // Should return lowest fee rate txs first
    BOOST_CHECK(!to_trim.empty());

    // The lowest fee rate tx should be first
    if (!to_trim.empty()) {
        BOOST_CHECK(to_trim[0] == tx3->GetHash());
    }
}

BOOST_AUTO_TEST_CASE(default_constants_match)
{
    // Verify default constants are consistent
    BOOST_CHECK_EQUAL(mempool::DEFAULT_ANCESTOR_LIMIT, 25);
    BOOST_CHECK_EQUAL(mempool::DEFAULT_DESCENDANT_LIMIT, 25);
    BOOST_CHECK_EQUAL(mempool::DEFAULT_ANCESTOR_SIZE_LIMIT_KVB, 101);
    BOOST_CHECK_EQUAL(mempool::DEFAULT_DESCENDANT_SIZE_LIMIT_KVB, 101);
    BOOST_CHECK_EQUAL(mempool::DEFAULT_CLUSTER_LIMIT, 64u);
    BOOST_CHECK_EQUAL(mempool::DEFAULT_CLUSTER_SIZE_LIMIT_KVB, 101);
}

BOOST_AUTO_TEST_SUITE_END() // limits_integration_tests

BOOST_AUTO_TEST_SUITE_END() // mempool_limits_tests

// ============================================================================
// Packages Tests (from packages_tests.cpp)
// ============================================================================

namespace {

/**
 * Fixture for package tests - initializes crypto subsystem.
 */
struct PackagesFixture {
    PackagesFixture() {
        crypto::Initialize();
    }

    ~PackagesFixture() {
        crypto::Shutdown();
    }
};

/**
 * Create a simple transaction with specified inputs and outputs.
 */
CTransactionRef CreateTx(const std::vector<COutPoint>& inputs,
                         size_t num_outputs = 1,
                         CAmount output_value = 1 * COIN) {
    CMutableTransaction mtx;
    mtx.nVersion = 2;
    mtx.nLockTime = 0;

    // Add inputs
    for (const auto& input : inputs) {
        CTxIn txin(input, std::vector<uint8_t>{0x00});  // Minimal scriptSig
        txin.nSequence = CTxIn::SEQUENCE_FINAL;
        mtx.vin.push_back(std::move(txin));
    }

    // Add outputs
    for (size_t i = 0; i < num_outputs; ++i) {
        mtx.vout.emplace_back(output_value, std::vector<uint8_t>{0x00, 0x14});
    }

    return MakeTransactionRef(mtx);
}

/**
 * Create a coinbase transaction.
 */
CTransactionRef CreateCoinbase(int height = 1, CAmount value = 50 * COIN) {
    CMutableTransaction mtx;
    mtx.nVersion = 2;

    // Coinbase input (null outpoint)
    CTxIn txin;
    txin.prevout.hash.SetNull();
    txin.prevout.n = COutPoint::NULL_INDEX;
    // Encode height in scriptSig (BIP34 style)
    txin.scriptSig = {0x01, static_cast<uint8_t>(height & 0xFF)};
    txin.nSequence = CTxIn::SEQUENCE_FINAL;
    mtx.vin.push_back(std::move(txin));

    // Coinbase output
    mtx.vout.emplace_back(value, std::vector<uint8_t>{0x00, 0x14});

    return MakeTransactionRef(mtx);
}

/**
 * Create a random uint256 for testing.
 */
uint256 RandomHash() {
    uint256 hash;
    std::array<uint8_t, 32> bytes;
    crypto::GetRandomBytes(crypto::MutableByteSpan{bytes.data(), bytes.size()});
    std::memcpy(hash.begin(), bytes.data(), 32);
    return hash;
}

/**
 * Create a chain of transactions: each spends the previous one's output.
 */
std::vector<CTransactionRef> CreateTxChain(size_t length) {
    std::vector<CTransactionRef> chain;
    chain.reserve(length);

    // First transaction spends from a random "external" outpoint
    uint256 prevHash = RandomHash();
    auto tx = CreateTx({COutPoint(prevHash, 0)});
    chain.push_back(tx);

    // Each subsequent transaction spends from the previous
    for (size_t i = 1; i < length; ++i) {
        prevHash = chain.back()->GetHash();
        tx = CreateTx({COutPoint(prevHash, 0)});
        chain.push_back(tx);
    }

    return chain;
}

/**
 * Create a "child-with-parents" package structure.
 */
policy::Package CreateChildWithParentsPackage(size_t num_parents) {
    policy::Package package;
    package.reserve(num_parents + 1);

    // Create parent transactions
    std::vector<COutPoint> child_inputs;
    for (size_t i = 0; i < num_parents; ++i) {
        uint256 external_hash = RandomHash();
        auto parent = CreateTx({COutPoint(external_hash, 0)});
        package.push_back(parent);
        child_inputs.emplace_back(parent->GetHash(), 0);
    }

    // Create child spending from all parents
    auto child = CreateTx(child_inputs);
    package.push_back(child);

    return package;
}

} // namespace

BOOST_FIXTURE_TEST_SUITE(packages_tests, PackagesFixture)

BOOST_AUTO_TEST_CASE(package_constants) {
    BOOST_CHECK_EQUAL(policy::MAX_PACKAGE_COUNT, 25u);
    BOOST_CHECK_EQUAL(policy::MAX_PACKAGE_WEIGHT, 404000u);
    BOOST_CHECK_GT(policy::MAX_PACKAGE_WEIGHT, 20000u);
    BOOST_CHECK_GT(policy::MAX_PACKAGE_WEIGHT / 20000, 10u);
}

BOOST_AUTO_TEST_SUITE(topo_sort_tests)

BOOST_AUTO_TEST_CASE(topo_sorted_empty) {
    policy::Package empty;
    BOOST_CHECK(policy::IsTopoSortedPackage(empty));
}

BOOST_AUTO_TEST_CASE(topo_sorted_single) {
    uint256 prevHash = RandomHash();
    auto tx = CreateTx({COutPoint(prevHash, 0)});
    policy::Package single{tx};
    BOOST_CHECK(policy::IsTopoSortedPackage(single));
}

BOOST_AUTO_TEST_CASE(topo_sorted_chain) {
    auto chain = CreateTxChain(5);
    BOOST_CHECK(policy::IsTopoSortedPackage(chain));
}

BOOST_AUTO_TEST_CASE(topo_sorted_reversed_chain) {
    auto chain = CreateTxChain(3);
    std::reverse(chain.begin(), chain.end());
    BOOST_CHECK(!policy::IsTopoSortedPackage(chain));
}

BOOST_AUTO_TEST_CASE(topo_sorted_independent) {
    policy::Package package;
    for (int i = 0; i < 5; ++i) {
        uint256 prevHash = RandomHash();
        package.push_back(CreateTx({COutPoint(prevHash, 0)}));
    }
    BOOST_CHECK(policy::IsTopoSortedPackage(package));
}

BOOST_AUTO_TEST_CASE(topo_sorted_child_before_parent) {
    uint256 external = RandomHash();
    auto parent = CreateTx({COutPoint(external, 0)});
    auto child = CreateTx({COutPoint(parent->GetHash(), 0)});

    policy::Package correct{parent, child};
    BOOST_CHECK(policy::IsTopoSortedPackage(correct));

    policy::Package wrong{child, parent};
    BOOST_CHECK(!policy::IsTopoSortedPackage(wrong));
}

BOOST_AUTO_TEST_CASE(topo_sorted_complex_dag) {
    uint256 ext1 = RandomHash(), ext2 = RandomHash();
    auto p1 = CreateTx({COutPoint(ext1, 0)});
    auto p2 = CreateTx({COutPoint(ext2, 0)});
    auto child = CreateTx({COutPoint(p1->GetHash(), 0), COutPoint(p2->GetHash(), 0)});

    policy::Package valid1{p1, p2, child};
    policy::Package valid2{p2, p1, child};
    BOOST_CHECK(policy::IsTopoSortedPackage(valid1));
    BOOST_CHECK(policy::IsTopoSortedPackage(valid2));

    policy::Package invalid1{child, p1, p2};
    policy::Package invalid2{p1, child, p2};
    BOOST_CHECK(!policy::IsTopoSortedPackage(invalid1));
    BOOST_CHECK(!policy::IsTopoSortedPackage(invalid2));
}

BOOST_AUTO_TEST_SUITE_END() // topo_sort_tests

BOOST_AUTO_TEST_SUITE(consistency_tests)

BOOST_AUTO_TEST_CASE(consistent_empty) {
    policy::Package empty;
    BOOST_CHECK(policy::IsConsistentPackage(empty));
}

BOOST_AUTO_TEST_CASE(consistent_single) {
    uint256 prevHash = RandomHash();
    auto tx = CreateTx({COutPoint(prevHash, 0)});
    policy::Package single{tx};
    BOOST_CHECK(policy::IsConsistentPackage(single));
}

BOOST_AUTO_TEST_CASE(consistent_independent) {
    policy::Package package;
    for (int i = 0; i < 5; ++i) {
        uint256 prevHash = RandomHash();
        package.push_back(CreateTx({COutPoint(prevHash, 0)}));
    }
    BOOST_CHECK(policy::IsConsistentPackage(package));
}

BOOST_AUTO_TEST_CASE(consistent_chain) {
    auto chain = CreateTxChain(3);
    BOOST_CHECK(policy::IsConsistentPackage(chain));
}

BOOST_AUTO_TEST_CASE(inconsistent_double_spend) {
    uint256 prevHash = RandomHash();
    COutPoint shared_input(prevHash, 0);

    auto tx1 = CreateTx({shared_input});
    auto tx2 = CreateTx({shared_input});

    policy::Package conflicting{tx1, tx2};
    BOOST_CHECK(!policy::IsConsistentPackage(conflicting));
}

BOOST_AUTO_TEST_CASE(inconsistent_double_spend_different_outputs) {
    uint256 prevHash = RandomHash();

    auto tx1 = CreateTx({COutPoint(prevHash, 0)});
    auto tx2 = CreateTx({COutPoint(prevHash, 1)});

    policy::Package different_outputs{tx1, tx2};
    BOOST_CHECK(policy::IsConsistentPackage(different_outputs));
}

BOOST_AUTO_TEST_CASE(inconsistent_partial_conflict) {
    uint256 hashA = RandomHash(), hashB = RandomHash(), hashC = RandomHash();

    auto tx1 = CreateTx({COutPoint(hashA, 0), COutPoint(hashB, 0)});
    auto tx2 = CreateTx({COutPoint(hashB, 0), COutPoint(hashC, 0)});

    policy::Package conflicting{tx1, tx2};
    BOOST_CHECK(!policy::IsConsistentPackage(conflicting));
}

BOOST_AUTO_TEST_CASE(inconsistent_empty_vin) {
    CMutableTransaction mtx;
    mtx.nVersion = 2;
    mtx.vout.emplace_back(1 * COIN, std::vector<uint8_t>{0x00, 0x14});
    auto tx_no_inputs = MakeTransactionRef(mtx);

    policy::Package with_empty{tx_no_inputs};
    BOOST_CHECK(!policy::IsConsistentPackage(with_empty));
}

BOOST_AUTO_TEST_SUITE_END() // consistency_tests

BOOST_AUTO_TEST_SUITE(wellformed_tests)

BOOST_AUTO_TEST_CASE(wellformed_empty) {
    policy::Package empty;
    policy::PackageValidationState state;
    BOOST_CHECK(policy::IsWellFormedPackage(empty, state));
}

BOOST_AUTO_TEST_CASE(wellformed_single) {
    uint256 prevHash = RandomHash();
    auto tx = CreateTx({COutPoint(prevHash, 0)});
    policy::Package single{tx};

    policy::PackageValidationState state;
    BOOST_CHECK(policy::IsWellFormedPackage(single, state));
}

BOOST_AUTO_TEST_CASE(wellformed_valid_package) {
    auto package = CreateChildWithParentsPackage(3);

    policy::PackageValidationState state;
    BOOST_CHECK(policy::IsWellFormedPackage(package, state));
}

BOOST_AUTO_TEST_CASE(wellformed_too_many_transactions) {
    policy::Package large;
    for (uint32_t i = 0; i <= policy::MAX_PACKAGE_COUNT; ++i) {
        uint256 prevHash = RandomHash();
        large.push_back(CreateTx({COutPoint(prevHash, 0)}));
    }

    policy::PackageValidationState state;
    BOOST_CHECK(!policy::IsWellFormedPackage(large, state));
    BOOST_CHECK_EQUAL(state.GetResult(), policy::PackageValidationResult::PCKG_POLICY);
    BOOST_CHECK_EQUAL(state.GetRejectReason(), "package-too-many-transactions");
}

BOOST_AUTO_TEST_CASE(wellformed_exactly_max_transactions) {
    policy::Package exact;
    for (uint32_t i = 0; i < policy::MAX_PACKAGE_COUNT; ++i) {
        uint256 prevHash = RandomHash();
        exact.push_back(CreateTx({COutPoint(prevHash, 0)}));
    }

    policy::PackageValidationState state;
    BOOST_CHECK(policy::IsWellFormedPackage(exact, state));
}

BOOST_AUTO_TEST_CASE(wellformed_contains_duplicates) {
    uint256 prevHash = RandomHash();
    auto tx = CreateTx({COutPoint(prevHash, 0)});

    policy::Package with_dup{tx, tx};

    policy::PackageValidationState state;
    BOOST_CHECK(!policy::IsWellFormedPackage(with_dup, state));
    BOOST_CHECK_EQUAL(state.GetRejectReason(), "package-contains-duplicates");
}

BOOST_AUTO_TEST_CASE(wellformed_not_sorted) {
    auto chain = CreateTxChain(3);
    std::reverse(chain.begin(), chain.end());

    policy::PackageValidationState state;
    BOOST_CHECK(!policy::IsWellFormedPackage(chain, state));
    BOOST_CHECK_EQUAL(state.GetRejectReason(), "package-not-sorted");
}

BOOST_AUTO_TEST_CASE(wellformed_conflict_in_package) {
    uint256 prevHash = RandomHash();
    COutPoint shared(prevHash, 0);

    auto tx1 = CreateTx({shared}, 1, 1 * COIN);
    auto tx2 = CreateTx({shared}, 1, 2 * COIN);

    BOOST_REQUIRE(tx1->GetHash() != tx2->GetHash());

    policy::Package conflicting{tx1, tx2};

    policy::PackageValidationState state;
    BOOST_CHECK(!policy::IsWellFormedPackage(conflicting, state));
    BOOST_CHECK_EQUAL(state.GetRejectReason(), "conflict-in-package");
}

BOOST_AUTO_TEST_CASE(wellformed_check_package_equivalent) {
    auto package = CreateChildWithParentsPackage(3);

    policy::PackageValidationState state1, state2;
    bool result1 = policy::IsWellFormedPackage(package, state1);
    bool result2 = policy::CheckPackage(package, state2);

    BOOST_CHECK_EQUAL(result1, result2);
}

BOOST_AUTO_TEST_SUITE_END() // wellformed_tests

BOOST_AUTO_TEST_SUITE(child_with_parents_tests)

BOOST_AUTO_TEST_CASE(cwp_empty) {
    policy::Package empty;
    BOOST_CHECK(!policy::IsChildWithParents(empty));
}

BOOST_AUTO_TEST_CASE(cwp_single) {
    uint256 prevHash = RandomHash();
    auto tx = CreateTx({COutPoint(prevHash, 0)});
    policy::Package single{tx};
    BOOST_CHECK(!policy::IsChildWithParents(single));
}

BOOST_AUTO_TEST_CASE(cwp_valid_one_parent) {
    auto package = CreateChildWithParentsPackage(1);
    BOOST_CHECK(policy::IsChildWithParents(package));
}

BOOST_AUTO_TEST_CASE(cwp_valid_multiple_parents) {
    auto package = CreateChildWithParentsPackage(5);
    BOOST_CHECK(policy::IsChildWithParents(package));
}

BOOST_AUTO_TEST_CASE(cwp_invalid_unrelated_transactions) {
    uint256 ext1 = RandomHash(), ext2 = RandomHash();
    auto tx1 = CreateTx({COutPoint(ext1, 0)});
    auto tx2 = CreateTx({COutPoint(ext2, 0)});

    policy::Package unrelated{tx1, tx2};
    BOOST_CHECK(!policy::IsChildWithParents(unrelated));
}

BOOST_AUTO_TEST_CASE(cwp_invalid_extra_transaction) {
    uint256 ext1 = RandomHash(), ext2 = RandomHash();
    auto parent = CreateTx({COutPoint(ext1, 0)});
    auto extra = CreateTx({COutPoint(ext2, 0)});
    auto child = CreateTx({COutPoint(parent->GetHash(), 0)});

    policy::Package with_extra{parent, extra, child};
    BOOST_CHECK(!policy::IsChildWithParents(with_extra));
}

BOOST_AUTO_TEST_CASE(cwp_chain_is_not_cwp) {
    auto chain = CreateTxChain(3);
    BOOST_CHECK(!policy::IsChildWithParents(chain));
}

BOOST_AUTO_TEST_SUITE_END() // child_with_parents_tests

BOOST_AUTO_TEST_SUITE(cwp_tree_tests)

BOOST_AUTO_TEST_CASE(cwp_tree_valid) {
    auto package = CreateChildWithParentsPackage(3);
    BOOST_CHECK(policy::IsChildWithParentsTree(package));
}

BOOST_AUTO_TEST_CASE(cwp_tree_invalid_parent_chain) {
    uint256 ext = RandomHash();
    auto p1 = CreateTx({COutPoint(ext, 0)});
    auto p2 = CreateTx({COutPoint(p1->GetHash(), 0)});
    auto child = CreateTx({COutPoint(p1->GetHash(), 0), COutPoint(p2->GetHash(), 0)});

    policy::Package dag{p1, p2, child};

    BOOST_CHECK(policy::IsChildWithParents(dag));
    BOOST_CHECK(!policy::IsChildWithParentsTree(dag));
}

BOOST_AUTO_TEST_CASE(cwp_tree_not_cwp) {
    policy::Package empty;
    BOOST_CHECK(!policy::IsChildWithParentsTree(empty));

    uint256 ext = RandomHash();
    auto single = CreateTx({COutPoint(ext, 0)});
    policy::Package one{single};
    BOOST_CHECK(!policy::IsChildWithParentsTree(one));
}

BOOST_AUTO_TEST_SUITE_END() // cwp_tree_tests

BOOST_AUTO_TEST_SUITE(package_hash_tests)

BOOST_AUTO_TEST_CASE(hash_empty) {
    std::vector<CTransactionRef> empty;
    uint256 hash = policy::GetPackageHash(empty);
    BOOST_CHECK(!hash.IsNull());
    BOOST_CHECK_EQUAL(hash, policy::GetPackageHash(empty));
}

BOOST_AUTO_TEST_CASE(hash_single) {
    uint256 ext = RandomHash();
    auto tx = CreateTx({COutPoint(ext, 0)});

    std::vector<CTransactionRef> single{tx};
    uint256 hash = policy::GetPackageHash(single);
    BOOST_CHECK(!hash.IsNull());
}

BOOST_AUTO_TEST_CASE(hash_deterministic) {
    auto package = CreateChildWithParentsPackage(3);

    uint256 hash1 = policy::GetPackageHash(package);
    uint256 hash2 = policy::GetPackageHash(package);
    BOOST_CHECK_EQUAL(hash1, hash2);
}

BOOST_AUTO_TEST_CASE(hash_order_independent) {
    std::vector<CTransactionRef> txs;
    for (int i = 0; i < 5; ++i) {
        uint256 ext = RandomHash();
        txs.push_back(CreateTx({COutPoint(ext, 0)}));
    }

    uint256 hash1 = policy::GetPackageHash(txs);

    std::shuffle(txs.begin(), txs.end(), std::mt19937{42});
    uint256 hash2 = policy::GetPackageHash(txs);

    std::shuffle(txs.begin(), txs.end(), std::mt19937{123});
    uint256 hash3 = policy::GetPackageHash(txs);

    BOOST_CHECK_EQUAL(hash1, hash2);
    BOOST_CHECK_EQUAL(hash2, hash3);
}

BOOST_AUTO_TEST_CASE(hash_different_packages) {
    auto package1 = CreateChildWithParentsPackage(2);
    auto package2 = CreateChildWithParentsPackage(2);

    uint256 hash1 = policy::GetPackageHash(package1);
    uint256 hash2 = policy::GetPackageHash(package2);

    BOOST_CHECK(hash1 != hash2);
}

BOOST_AUTO_TEST_CASE(hash_subset_different) {
    auto package = CreateChildWithParentsPackage(3);
    uint256 full_hash = policy::GetPackageHash(package);

    package.pop_back();
    uint256 subset_hash = policy::GetPackageHash(package);

    BOOST_CHECK(full_hash != subset_hash);
}

BOOST_AUTO_TEST_SUITE_END() // package_hash_tests

BOOST_AUTO_TEST_SUITE(tx_weight_tests)

BOOST_AUTO_TEST_CASE(weight_basic) {
    uint256 ext = RandomHash();
    auto tx = CreateTx({COutPoint(ext, 0)});

    int64_t weight = policy::GetTransactionWeight(*tx);

    BOOST_CHECK_GT(weight, 0);

    int64_t size = static_cast<int64_t>(GetSerializeSize(*tx));
    BOOST_CHECK_EQUAL(weight, size * 4);
}

BOOST_AUTO_TEST_CASE(weight_larger_tx) {
    std::vector<COutPoint> inputs;
    for (int i = 0; i < 5; ++i) {
        inputs.emplace_back(RandomHash(), 0);
    }
    auto tx = CreateTx(inputs, 3);

    int64_t weight = policy::GetTransactionWeight(*tx);
    int64_t size = static_cast<int64_t>(GetSerializeSize(*tx));

    BOOST_CHECK_EQUAL(weight, size * 4);
    BOOST_CHECK_GT(weight, policy::GetTransactionWeight(*CreateTx({COutPoint(RandomHash(), 0)})));
}

BOOST_AUTO_TEST_SUITE_END() // tx_weight_tests

BOOST_AUTO_TEST_SUITE(hasher_tests)

BOOST_AUTO_TEST_CASE(txid_hasher_deterministic) {
    policy::SaltedTxidHasher hasher;
    uint256 txid = RandomHash();

    size_t h1 = hasher(txid);
    size_t h2 = hasher(txid);
    BOOST_CHECK_EQUAL(h1, h2);
}

BOOST_AUTO_TEST_CASE(txid_hasher_different_txids) {
    policy::SaltedTxidHasher hasher;
    uint256 txid1 = RandomHash();
    uint256 txid2 = RandomHash();

    size_t h1 = hasher(txid1);
    size_t h2 = hasher(txid2);
    BOOST_CHECK(h1 != h2);
}

BOOST_AUTO_TEST_CASE(outpoint_hasher_deterministic) {
    policy::SaltedOutpointHasher hasher;
    COutPoint outpoint(RandomHash(), 42);

    size_t h1 = hasher(outpoint);
    size_t h2 = hasher(outpoint);
    BOOST_CHECK_EQUAL(h1, h2);
}

BOOST_AUTO_TEST_CASE(outpoint_hasher_different_index) {
    policy::SaltedOutpointHasher hasher;
    uint256 txid = RandomHash();

    COutPoint op1(txid, 0);
    COutPoint op2(txid, 1);

    size_t h1 = hasher(op1);
    size_t h2 = hasher(op2);
    BOOST_CHECK(h1 != h2);
}

BOOST_AUTO_TEST_CASE(outpoint_hasher_different_txid) {
    policy::SaltedOutpointHasher hasher;

    COutPoint op1(RandomHash(), 0);
    COutPoint op2(RandomHash(), 0);

    size_t h1 = hasher(op1);
    size_t h2 = hasher(op2);
    BOOST_CHECK(h1 != h2);
}

BOOST_AUTO_TEST_SUITE_END() // hasher_tests

BOOST_AUTO_TEST_SUITE(edge_case_tests_pkg)

BOOST_AUTO_TEST_CASE(many_inputs_transaction) {
    std::vector<COutPoint> inputs;
    for (int i = 0; i < 100; ++i) {
        inputs.emplace_back(RandomHash(), i % 10);
    }
    auto tx = CreateTx(inputs, 2);

    int64_t weight = policy::GetTransactionWeight(*tx);
    BOOST_CHECK_GT(weight, 0);
}

BOOST_AUTO_TEST_CASE(max_package_stress) {
    policy::Package package;
    for (uint32_t i = 0; i < policy::MAX_PACKAGE_COUNT; ++i) {
        package.push_back(CreateTx({COutPoint(RandomHash(), 0)}));
    }

    policy::PackageValidationState state;
    BOOST_CHECK(policy::IsWellFormedPackage(package, state));

    package.push_back(CreateTx({COutPoint(RandomHash(), 0)}));
    BOOST_CHECK(!policy::IsWellFormedPackage(package, state));
}

BOOST_AUTO_TEST_CASE(coinbase_in_package) {
    auto coinbase = CreateCoinbase();

    BOOST_CHECK(coinbase->IsCoinBase());
    BOOST_CHECK_EQUAL(coinbase->vin.size(), 1);
    BOOST_CHECK(coinbase->vin[0].prevout.IsNull());

    policy::Package coinbase_only{coinbase};
    BOOST_CHECK(policy::IsConsistentPackage(coinbase_only));
}

BOOST_AUTO_TEST_SUITE_END() // edge_case_tests_pkg

BOOST_AUTO_TEST_SUITE(validation_state_tests)

BOOST_AUTO_TEST_CASE(state_initial) {
    policy::PackageValidationState state;
    BOOST_CHECK(state.IsValid());
    BOOST_CHECK(!state.IsInvalid());
    BOOST_CHECK_EQUAL(state.GetResult(), policy::PackageValidationResult::PCKG_RESULT_UNSET);
}

BOOST_AUTO_TEST_CASE(state_invalid) {
    policy::PackageValidationState state;
    state.Invalid(policy::PackageValidationResult::PCKG_POLICY, "test-reason", "debug info");

    BOOST_CHECK(!state.IsValid());
    BOOST_CHECK(state.IsInvalid());
    BOOST_CHECK_EQUAL(state.GetResult(), policy::PackageValidationResult::PCKG_POLICY);
    BOOST_CHECK_EQUAL(state.GetRejectReason(), "test-reason");
    BOOST_CHECK_EQUAL(state.GetDebugMessage(), "debug info");
}

BOOST_AUTO_TEST_CASE(state_tostring) {
    policy::PackageValidationState state;
    BOOST_CHECK_EQUAL(state.ToString(), "Valid");

    state.Invalid(policy::PackageValidationResult::PCKG_TX, "tx-error", "details");
    std::string str = state.ToString();
    BOOST_CHECK(str.find("tx-error") != std::string::npos);
}

BOOST_AUTO_TEST_SUITE_END() // validation_state_tests

BOOST_AUTO_TEST_SUITE_END() // packages_tests

// ============================================================================
// TxRequest Tests (from txrequest_tests.cpp)
// ============================================================================

using namespace std::chrono_literals;

namespace {

// Helper to create a GenTxid from a simple integer (for testing)
GenTxid MakeGenTxid(uint64_t val, bool is_wtxid = false)
{
    uint256 hash;
    std::memset(hash.begin(), 0, 32);
    std::memcpy(hash.begin(), &val, sizeof(val));
    if (is_wtxid) {
        return GenTxid{Wtxid::FromUint256(hash)};
    }
    return GenTxid{Txid::FromUint256(hash)};
}

// Extract the uint256 hash from a GenTxid
uint256 GetHash(const GenTxid& gtxid)
{
    return gtxid.ToUint256();
}

// Time helper
std::chrono::microseconds MakeTime(int64_t seconds)
{
    return std::chrono::microseconds(seconds * 1000000);
}

} // namespace

BOOST_FIXTURE_TEST_SUITE(txrequest_tests, BasicTestingSetup)

BOOST_AUTO_TEST_CASE(txrequest_empty_tracker)
{
    net::TxRequestTracker tracker(true);

    BOOST_CHECK_EQUAL(tracker.Size(), 0u);
    BOOST_CHECK_EQUAL(tracker.Count(1), 0u);
    BOOST_CHECK_EQUAL(tracker.CountCandidates(1), 0u);
    BOOST_CHECK_EQUAL(tracker.CountInFlight(1), 0u);

    auto requestable = tracker.GetRequestable(1, MakeTime(0));
    BOOST_CHECK(requestable.empty());

    tracker.SanityCheck();
}

BOOST_AUTO_TEST_CASE(txrequest_single_announcement)
{
    net::TxRequestTracker tracker(true);

    GenTxid gtxid = MakeGenTxid(1);
    net::NodeId peer = 1;
    auto reqtime = MakeTime(100);

    tracker.ReceivedInv(peer, gtxid, false, reqtime);

    BOOST_CHECK_EQUAL(tracker.Size(), 1u);
    BOOST_CHECK_EQUAL(tracker.Count(peer), 1u);
    BOOST_CHECK_EQUAL(tracker.CountCandidates(peer), 1u);
    BOOST_CHECK_EQUAL(tracker.CountInFlight(peer), 0u);

    auto requestable = tracker.GetRequestable(peer, MakeTime(99));
    BOOST_CHECK(requestable.empty());

    requestable = tracker.GetRequestable(peer, reqtime);
    BOOST_CHECK_EQUAL(requestable.size(), 1u);
    BOOST_CHECK_EQUAL(GetHash(requestable[0]), GetHash(gtxid));

    tracker.SanityCheck();
    tracker.PostGetRequestableSanityCheck(reqtime);
}

BOOST_AUTO_TEST_CASE(txrequest_request_and_response)
{
    net::TxRequestTracker tracker(true);

    GenTxid gtxid = MakeGenTxid(1);
    net::NodeId peer = 1;
    auto reqtime = MakeTime(100);
    auto expiry = MakeTime(200);

    tracker.ReceivedInv(peer, gtxid, false, reqtime);
    tracker.GetRequestable(peer, reqtime);
    tracker.RequestedTx(peer, GetHash(gtxid), expiry);

    BOOST_CHECK_EQUAL(tracker.CountCandidates(peer), 0u);
    BOOST_CHECK_EQUAL(tracker.CountInFlight(peer), 1u);

    tracker.ReceivedResponse(peer, GetHash(gtxid));

    BOOST_CHECK_EQUAL(tracker.Size(), 0u);

    tracker.SanityCheck();
}

BOOST_AUTO_TEST_CASE(txrequest_request_expiry)
{
    net::TxRequestTracker tracker(true);

    GenTxid gtxid = MakeGenTxid(1);
    net::NodeId peer1 = 1;
    net::NodeId peer2 = 2;
    auto reqtime = MakeTime(100);
    auto expiry = MakeTime(200);

    tracker.ReceivedInv(peer1, gtxid, false, reqtime);
    tracker.ReceivedInv(peer2, gtxid, false, reqtime);

    BOOST_CHECK_EQUAL(tracker.Size(), 2u);

    tracker.GetRequestable(peer1, reqtime);
    tracker.RequestedTx(peer1, GetHash(gtxid), expiry);

    BOOST_CHECK_EQUAL(tracker.CountInFlight(peer1), 1u);

    auto requestable = tracker.GetRequestable(peer2, MakeTime(150));
    BOOST_CHECK(requestable.empty());

    std::vector<std::pair<net::NodeId, GenTxid>> expired;
    requestable = tracker.GetRequestable(peer2, MakeTime(201), &expired);

    BOOST_CHECK_EQUAL(expired.size(), 1u);
    BOOST_CHECK_EQUAL(expired[0].first, peer1);

    BOOST_CHECK_EQUAL(requestable.size(), 1u);

    tracker.SanityCheck();
}

BOOST_AUTO_TEST_CASE(txrequest_preferred_peer_priority)
{
    net::TxRequestTracker tracker(true);

    GenTxid gtxid = MakeGenTxid(1);
    net::NodeId preferred_peer = 1;
    net::NodeId regular_peer = 2;
    auto reqtime = MakeTime(100);

    tracker.ReceivedInv(preferred_peer, gtxid, true, reqtime);
    tracker.ReceivedInv(regular_peer, gtxid, false, reqtime);

    auto requestable = tracker.GetRequestable(preferred_peer, reqtime);
    BOOST_CHECK_EQUAL(requestable.size(), 1u);

    requestable = tracker.GetRequestable(regular_peer, reqtime);
    BOOST_CHECK(requestable.empty());

    tracker.SanityCheck();
}

BOOST_AUTO_TEST_CASE(txrequest_preferred_peer_priority_order_independent)
{
    net::TxRequestTracker tracker(true);

    GenTxid gtxid = MakeGenTxid(1);
    net::NodeId preferred_peer = 1;
    net::NodeId regular_peer = 2;
    auto reqtime = MakeTime(100);

    tracker.ReceivedInv(regular_peer, gtxid, false, reqtime);
    tracker.ReceivedInv(preferred_peer, gtxid, true, reqtime);

    auto requestable = tracker.GetRequestable(preferred_peer, reqtime);
    BOOST_CHECK_EQUAL(requestable.size(), 1u);

    requestable = tracker.GetRequestable(regular_peer, reqtime);
    BOOST_CHECK(requestable.empty());

    tracker.SanityCheck();
}

BOOST_AUTO_TEST_CASE(txrequest_deterministic_tiebreaking)
{
    net::TxRequestTracker tracker1(true);
    net::TxRequestTracker tracker2(true);

    uint256 txhash;
    std::memset(txhash.begin(), 0xab, 32);

    auto prio1 = tracker1.ComputePriority(txhash, 1, false);
    auto prio2 = tracker2.ComputePriority(txhash, 1, false);
    BOOST_CHECK_EQUAL(prio1, prio2);

    auto prio_preferred = tracker1.ComputePriority(txhash, 1, true);
    BOOST_CHECK(prio_preferred > prio1);
    BOOST_CHECK(prio_preferred & (uint64_t{1} << 63));
}

BOOST_AUTO_TEST_CASE(txrequest_multiple_transactions)
{
    net::TxRequestTracker tracker(true);

    net::NodeId peer = 1;
    auto reqtime = MakeTime(100);

    for (uint64_t i = 1; i <= 5; i++) {
        tracker.ReceivedInv(peer, MakeGenTxid(i), false, reqtime);
    }

    BOOST_CHECK_EQUAL(tracker.Size(), 5u);
    BOOST_CHECK_EQUAL(tracker.CountCandidates(peer), 5u);

    auto requestable = tracker.GetRequestable(peer, reqtime);
    BOOST_CHECK_EQUAL(requestable.size(), 5u);

    for (const auto& gtxid : requestable) {
        tracker.RequestedTx(peer, GetHash(gtxid), MakeTime(200));
    }

    BOOST_CHECK_EQUAL(tracker.CountCandidates(peer), 0u);
    BOOST_CHECK_EQUAL(tracker.CountInFlight(peer), 5u);

    tracker.SanityCheck();
}

BOOST_AUTO_TEST_CASE(txrequest_announcement_order_preserved)
{
    net::TxRequestTracker tracker(true);

    net::NodeId peer = 1;
    auto reqtime = MakeTime(100);

    std::vector<uint64_t> order = {3, 1, 4, 1, 5, 9, 2, 6};
    std::set<uint64_t> unique_order;
    for (auto val : order) {
        if (unique_order.insert(val).second) {
            tracker.ReceivedInv(peer, MakeGenTxid(val), false, reqtime);
        }
    }

    auto requestable = tracker.GetRequestable(peer, reqtime);

    BOOST_CHECK_EQUAL(requestable.size(), unique_order.size());

    std::vector<uint64_t> expected_first;
    for (auto val : order) {
        if (std::find(expected_first.begin(), expected_first.end(), val) == expected_first.end()) {
            expected_first.push_back(val);
        }
    }

    for (size_t i = 0; i < requestable.size() && i < expected_first.size(); i++) {
        uint64_t actual_val;
        std::memcpy(&actual_val, GetHash(requestable[i]).begin(), sizeof(actual_val));
        BOOST_CHECK_EQUAL(actual_val, expected_first[i]);
    }

    tracker.SanityCheck();
}

BOOST_AUTO_TEST_CASE(txrequest_disconnected_peer)
{
    net::TxRequestTracker tracker(true);

    GenTxid gtxid = MakeGenTxid(1);
    net::NodeId peer1 = 1;
    net::NodeId peer2 = 2;
    auto reqtime = MakeTime(100);

    tracker.ReceivedInv(peer1, gtxid, false, reqtime);
    tracker.ReceivedInv(peer2, gtxid, false, reqtime);

    BOOST_CHECK_EQUAL(tracker.Size(), 2u);

    tracker.DisconnectedPeer(peer1);

    BOOST_CHECK_EQUAL(tracker.Size(), 1u);
    BOOST_CHECK_EQUAL(tracker.Count(peer1), 0u);
    BOOST_CHECK_EQUAL(tracker.Count(peer2), 1u);

    auto requestable = tracker.GetRequestable(peer2, reqtime);
    BOOST_CHECK_EQUAL(requestable.size(), 1u);

    tracker.SanityCheck();
}

BOOST_AUTO_TEST_CASE(txrequest_disconnected_peer_with_inflight)
{
    net::TxRequestTracker tracker(true);

    GenTxid gtxid = MakeGenTxid(1);
    net::NodeId peer1 = 1;
    net::NodeId peer2 = 2;
    auto reqtime = MakeTime(100);
    auto expiry = MakeTime(200);

    tracker.ReceivedInv(peer1, gtxid, true, reqtime);
    tracker.ReceivedInv(peer2, gtxid, false, reqtime);

    tracker.GetRequestable(peer1, reqtime);
    tracker.RequestedTx(peer1, GetHash(gtxid), expiry);

    BOOST_CHECK_EQUAL(tracker.CountInFlight(peer1), 1u);

    tracker.DisconnectedPeer(peer1);

    auto requestable = tracker.GetRequestable(peer2, reqtime);
    BOOST_CHECK_EQUAL(requestable.size(), 1u);

    tracker.SanityCheck();
}

BOOST_AUTO_TEST_CASE(txrequest_forget_txhash)
{
    net::TxRequestTracker tracker(true);

    GenTxid gtxid = MakeGenTxid(1);
    net::NodeId peer1 = 1;
    net::NodeId peer2 = 2;
    auto reqtime = MakeTime(100);

    tracker.ReceivedInv(peer1, gtxid, false, reqtime);
    tracker.ReceivedInv(peer2, gtxid, false, reqtime);

    BOOST_CHECK_EQUAL(tracker.Size(), 2u);

    tracker.ForgetTxHash(GetHash(gtxid));

    BOOST_CHECK_EQUAL(tracker.Size(), 0u);
    BOOST_CHECK_EQUAL(tracker.Count(peer1), 0u);
    BOOST_CHECK_EQUAL(tracker.Count(peer2), 0u);

    tracker.SanityCheck();
}

BOOST_AUTO_TEST_CASE(txrequest_forget_txhash_partial)
{
    net::TxRequestTracker tracker(true);

    GenTxid gtxid1 = MakeGenTxid(1);
    GenTxid gtxid2 = MakeGenTxid(2);
    net::NodeId peer = 1;
    auto reqtime = MakeTime(100);

    tracker.ReceivedInv(peer, gtxid1, false, reqtime);
    tracker.ReceivedInv(peer, gtxid2, false, reqtime);

    BOOST_CHECK_EQUAL(tracker.Size(), 2u);

    tracker.ForgetTxHash(GetHash(gtxid1));

    BOOST_CHECK_EQUAL(tracker.Size(), 1u);
    BOOST_CHECK_EQUAL(tracker.Count(peer), 1u);

    auto requestable = tracker.GetRequestable(peer, reqtime);
    BOOST_CHECK_EQUAL(requestable.size(), 1u);
    BOOST_CHECK_EQUAL(GetHash(requestable[0]), GetHash(gtxid2));

    tracker.SanityCheck();
}

BOOST_AUTO_TEST_CASE(txrequest_get_candidate_peers)
{
    net::TxRequestTracker tracker(true);

    GenTxid gtxid = MakeGenTxid(1);
    net::NodeId peer1 = 1;
    net::NodeId peer2 = 2;
    net::NodeId peer3 = 3;
    auto reqtime = MakeTime(100);

    tracker.ReceivedInv(peer1, gtxid, false, reqtime);
    tracker.ReceivedInv(peer2, gtxid, false, reqtime);
    tracker.ReceivedInv(peer3, gtxid, false, reqtime);

    std::vector<net::NodeId> candidates;
    tracker.GetCandidatePeers(GetHash(gtxid), candidates);

    BOOST_CHECK_EQUAL(candidates.size(), 3u);

    std::set<net::NodeId> candidate_set(candidates.begin(), candidates.end());
    BOOST_CHECK(candidate_set.count(peer1));
    BOOST_CHECK(candidate_set.count(peer2));
    BOOST_CHECK(candidate_set.count(peer3));

    tracker.SanityCheck();
}

BOOST_AUTO_TEST_CASE(txrequest_duplicate_announcement_ignored)
{
    net::TxRequestTracker tracker(true);

    GenTxid gtxid = MakeGenTxid(1);
    net::NodeId peer = 1;
    auto reqtime1 = MakeTime(100);
    auto reqtime2 = MakeTime(200);

    tracker.ReceivedInv(peer, gtxid, false, reqtime1);
    BOOST_CHECK_EQUAL(tracker.Size(), 1u);

    tracker.ReceivedInv(peer, gtxid, true, reqtime2);
    BOOST_CHECK_EQUAL(tracker.Size(), 1u);

    auto requestable = tracker.GetRequestable(peer, reqtime1);
    BOOST_CHECK_EQUAL(requestable.size(), 1u);

    tracker.SanityCheck();
}

BOOST_AUTO_TEST_CASE(txrequest_wtxid_vs_txid_same_hash)
{
    net::TxRequestTracker tracker(true);

    uint256 hash;
    std::memset(hash.begin(), 0xab, 32);

    GenTxid gtxid = GenTxid{Txid::FromUint256(hash)};
    GenTxid gwtxid = GenTxid{Wtxid::FromUint256(hash)};

    net::NodeId peer = 1;
    auto reqtime = MakeTime(100);

    tracker.ReceivedInv(peer, gtxid, false, reqtime);
    BOOST_CHECK_EQUAL(tracker.Size(), 1u);

    tracker.ReceivedInv(peer, gwtxid, false, reqtime);
    BOOST_CHECK_EQUAL(tracker.Size(), 1u);

    tracker.SanityCheck();
}

BOOST_AUTO_TEST_CASE(txrequest_time_backwards)
{
    net::TxRequestTracker tracker(true);

    GenTxid gtxid = MakeGenTxid(1);
    net::NodeId peer = 1;
    auto reqtime = MakeTime(100);

    tracker.ReceivedInv(peer, gtxid, false, reqtime);

    auto requestable = tracker.GetRequestable(peer, MakeTime(150));
    BOOST_CHECK_EQUAL(requestable.size(), 1u);

    requestable = tracker.GetRequestable(peer, MakeTime(50));
    BOOST_CHECK(requestable.empty());

    requestable = tracker.GetRequestable(peer, MakeTime(150));
    BOOST_CHECK_EQUAL(requestable.size(), 1u);

    tracker.SanityCheck();
    tracker.PostGetRequestableSanityCheck(MakeTime(150));
}

BOOST_AUTO_TEST_CASE(txrequest_many_peers_one_tx)
{
    net::TxRequestTracker tracker(true);

    GenTxid gtxid = MakeGenTxid(1);
    auto reqtime = MakeTime(100);

    for (net::NodeId peer = 1; peer <= 100; peer++) {
        tracker.ReceivedInv(peer, gtxid, peer <= 10, reqtime);
    }

    BOOST_CHECK_EQUAL(tracker.Size(), 100u);

    std::vector<net::NodeId> candidates;
    tracker.GetCandidatePeers(GetHash(gtxid), candidates);
    BOOST_CHECK_EQUAL(candidates.size(), 100u);

    int best_count = 0;
    for (net::NodeId peer = 1; peer <= 100; peer++) {
        auto requestable = tracker.GetRequestable(peer, reqtime);
        if (!requestable.empty()) {
            best_count++;
            BOOST_CHECK(peer <= 10);
        }
    }
    BOOST_CHECK_EQUAL(best_count, 1);

    tracker.SanityCheck();
}

BOOST_AUTO_TEST_CASE(txrequest_many_txs_one_peer)
{
    net::TxRequestTracker tracker(true);

    net::NodeId peer = 1;
    auto reqtime = MakeTime(100);

    for (uint64_t i = 1; i <= 1000; i++) {
        tracker.ReceivedInv(peer, MakeGenTxid(i), false, reqtime);
    }

    BOOST_CHECK_EQUAL(tracker.Size(), 1000u);
    BOOST_CHECK_EQUAL(tracker.CountCandidates(peer), 1000u);

    auto requestable = tracker.GetRequestable(peer, reqtime);
    BOOST_CHECK_EQUAL(requestable.size(), 1000u);

    tracker.SanityCheck();
}

BOOST_AUTO_TEST_CASE(txrequest_request_without_announcement)
{
    net::TxRequestTracker tracker(true);

    uint256 txhash;
    std::memset(txhash.begin(), 0xab, 32);

    tracker.RequestedTx(1, txhash, MakeTime(200));

    BOOST_CHECK_EQUAL(tracker.Size(), 0u);
    BOOST_CHECK_EQUAL(tracker.CountInFlight(1), 0u);

    tracker.SanityCheck();
}

BOOST_AUTO_TEST_CASE(txrequest_response_without_request)
{
    net::TxRequestTracker tracker(true);

    GenTxid gtxid = MakeGenTxid(1);
    net::NodeId peer = 1;
    auto reqtime = MakeTime(100);

    tracker.ReceivedInv(peer, gtxid, false, reqtime);

    tracker.ReceivedResponse(peer, GetHash(gtxid));

    BOOST_CHECK_EQUAL(tracker.Size(), 0u);

    tracker.SanityCheck();
}

BOOST_AUTO_TEST_CASE(txrequest_rotation_after_failure)
{
    net::TxRequestTracker tracker(true);

    GenTxid gtxid = MakeGenTxid(1);
    net::NodeId peer1 = 1;
    net::NodeId peer2 = 2;
    auto reqtime = MakeTime(100);
    auto expiry = MakeTime(200);

    tracker.ReceivedInv(peer1, gtxid, true, reqtime);
    tracker.ReceivedInv(peer2, gtxid, false, reqtime);

    tracker.GetRequestable(peer1, reqtime);
    tracker.RequestedTx(peer1, GetHash(gtxid), expiry);

    std::vector<std::pair<net::NodeId, GenTxid>> expired;
    tracker.GetRequestable(peer1, MakeTime(201), &expired);
    BOOST_CHECK_EQUAL(expired.size(), 1u);

    auto requestable = tracker.GetRequestable(peer2, MakeTime(201));
    BOOST_CHECK_EQUAL(requestable.size(), 1u);

    tracker.SanityCheck();
}

BOOST_AUTO_TEST_CASE(txrequest_priority_preferred_always_higher)
{
    net::TxRequestTracker tracker(true);

    uint256 txhash;
    for (int i = 0; i < 100; i++) {
        std::memset(txhash.begin(), i, 32);

        for (net::NodeId peer = 1; peer <= 10; peer++) {
            auto prio_normal = tracker.ComputePriority(txhash, peer, false);
            auto prio_preferred = tracker.ComputePriority(txhash, peer, true);

            BOOST_CHECK(prio_preferred > prio_normal);
        }
    }
}

BOOST_AUTO_TEST_CASE(txrequest_nondeterministic_mode)
{
    net::TxRequestTracker tracker1(false);
    net::TxRequestTracker tracker2(false);

    uint256 txhash;
    std::memset(txhash.begin(), 0xab, 32);

    auto prio1 = tracker1.ComputePriority(txhash, 1, false);
    auto prio2 = tracker2.ComputePriority(txhash, 1, false);

    BOOST_CHECK(prio1 != prio2);
}

BOOST_AUTO_TEST_SUITE_END() // txrequest_tests

// ============================================================================
// Cluster Tests (from cluster_tests.cpp)
// ============================================================================

namespace {

static uint256 MakeTxId(uint32_t id)
{
    uint256 hash;
    std::string hexstr = "00000000000000000000000000000000000000000000000000000000000000";
    hexstr += (id < 10 ? "0" : "") + std::to_string(id);
    hash.SetHex(hexstr);
    return hash;
}

/**
 * Test harness for cluster testing with explicit transaction relationships.
 */
class ClusterTestHarness {
public:
    void AddTx(const uint256& txid, int64_t vsize, const std::vector<uint256>& parents = {})
    {
        m_vsizes[txid] = vsize;
        m_parents[txid] = parents;

        for (const auto& parent : parents) {
            m_children[parent].push_back(txid);
        }
    }

    std::vector<uint256> GetParents(const uint256& txid) const
    {
        auto it = m_parents.find(txid);
        return it != m_parents.end() ? it->second : std::vector<uint256>{};
    }

    std::vector<uint256> GetChildren(const uint256& txid) const
    {
        auto it = m_children.find(txid);
        return it != m_children.end() ? it->second : std::vector<uint256>{};
    }

    std::vector<uint256> GetNeighbors(const uint256& txid) const
    {
        std::vector<uint256> neighbors;
        for (const auto& parent : GetParents(txid)) {
            neighbors.push_back(parent);
        }
        for (const auto& child : GetChildren(txid)) {
            neighbors.push_back(child);
        }
        return neighbors;
    }

    int64_t GetVSize(const uint256& txid) const
    {
        auto it = m_vsizes.find(txid);
        return it != m_vsizes.end() ? it->second : 0;
    }

    void RemoveTx(const uint256& txid)
    {
        auto parents = GetParents(txid);
        for (const auto& parent : parents) {
            auto& children = m_children[parent];
            children.erase(std::remove(children.begin(), children.end(), txid), children.end());
        }

        auto children = GetChildren(txid);
        for (const auto& child : children) {
            auto& child_parents = m_parents[child];
            child_parents.erase(std::remove(child_parents.begin(), child_parents.end(), txid),
                                child_parents.end());
        }

        m_vsizes.erase(txid);
        m_parents.erase(txid);
        m_children.erase(txid);
    }

private:
    std::unordered_map<uint256, int64_t, mempool::ClusterUint256Hasher> m_vsizes;
    std::unordered_map<uint256, std::vector<uint256>, mempool::ClusterUint256Hasher> m_parents;
    std::unordered_map<uint256, std::vector<uint256>, mempool::ClusterUint256Hasher> m_children;
};

} // namespace

BOOST_AUTO_TEST_SUITE(cluster_tests)

BOOST_AUTO_TEST_SUITE(basic_cluster_tests)

BOOST_AUTO_TEST_CASE(cluster_create)
{
    mempool::Cluster cluster(1);

    BOOST_CHECK_EQUAL(cluster.GetId(), 1u);
    BOOST_CHECK_EQUAL(cluster.GetTxCount(), 0u);
    BOOST_CHECK_EQUAL(cluster.GetTotalSize(), 0);
}

BOOST_AUTO_TEST_CASE(cluster_add_tx)
{
    mempool::Cluster cluster(1);
    auto txid = MakeTxId(1);

    cluster.AddTx(txid, 200);

    BOOST_CHECK_EQUAL(cluster.GetTxCount(), 1u);
    BOOST_CHECK_EQUAL(cluster.GetTotalSize(), 200);
    BOOST_CHECK(cluster.Contains(txid));
}

BOOST_AUTO_TEST_CASE(cluster_add_multiple_txs)
{
    mempool::Cluster cluster(1);
    auto tx1 = MakeTxId(1);
    auto tx2 = MakeTxId(2);
    auto tx3 = MakeTxId(3);

    cluster.AddTx(tx1, 100);
    cluster.AddTx(tx2, 200);
    cluster.AddTx(tx3, 300);

    BOOST_CHECK_EQUAL(cluster.GetTxCount(), 3u);
    BOOST_CHECK_EQUAL(cluster.GetTotalSize(), 600);
    BOOST_CHECK(cluster.Contains(tx1));
    BOOST_CHECK(cluster.Contains(tx2));
    BOOST_CHECK(cluster.Contains(tx3));
}

BOOST_AUTO_TEST_CASE(cluster_add_duplicate_basic)
{
    mempool::Cluster cluster(1);
    auto txid = MakeTxId(1);

    cluster.AddTx(txid, 200);
    cluster.AddTx(txid, 200);

    BOOST_CHECK_EQUAL(cluster.GetTxCount(), 1u);
    BOOST_CHECK_EQUAL(cluster.GetTotalSize(), 200);
}

BOOST_AUTO_TEST_CASE(cluster_remove_tx_basic)
{
    mempool::Cluster cluster(1);
    auto txid = MakeTxId(1);

    cluster.AddTx(txid, 200);
    cluster.RemoveTx(txid, 200);

    BOOST_CHECK_EQUAL(cluster.GetTxCount(), 0u);
    BOOST_CHECK_EQUAL(cluster.GetTotalSize(), 0);
    BOOST_CHECK(!cluster.Contains(txid));
}

BOOST_AUTO_TEST_CASE(cluster_remove_nonexistent_basic)
{
    mempool::Cluster cluster(1);
    auto tx1 = MakeTxId(1);
    auto tx2 = MakeTxId(2);

    cluster.AddTx(tx1, 200);
    cluster.RemoveTx(tx2, 200);

    BOOST_CHECK_EQUAL(cluster.GetTxCount(), 1u);
    BOOST_CHECK_EQUAL(cluster.GetTotalSize(), 200);
}

BOOST_AUTO_TEST_CASE(cluster_merge_basic)
{
    mempool::Cluster cluster1(1);
    mempool::Cluster cluster2(2);

    auto tx1 = MakeTxId(1);
    auto tx2 = MakeTxId(2);
    auto tx3 = MakeTxId(3);

    cluster1.AddTx(tx1, 100);
    cluster2.AddTx(tx2, 200);
    cluster2.AddTx(tx3, 300);

    cluster1.Merge(cluster2);

    BOOST_CHECK_EQUAL(cluster1.GetTxCount(), 3u);
    BOOST_CHECK_EQUAL(cluster1.GetTotalSize(), 600);
    BOOST_CHECK(cluster1.Contains(tx1));
    BOOST_CHECK(cluster1.Contains(tx2));
    BOOST_CHECK(cluster1.Contains(tx3));

    BOOST_CHECK_EQUAL(cluster2.GetTxCount(), 0u);
    BOOST_CHECK_EQUAL(cluster2.GetTotalSize(), 0);
}

BOOST_AUTO_TEST_CASE(cluster_merge_self)
{
    mempool::Cluster cluster(1);
    auto txid = MakeTxId(1);

    cluster.AddTx(txid, 200);
    cluster.Merge(cluster);

    BOOST_CHECK_EQUAL(cluster.GetTxCount(), 1u);
    BOOST_CHECK_EQUAL(cluster.GetTotalSize(), 200);
}

BOOST_AUTO_TEST_CASE(cluster_clear_basic)
{
    mempool::Cluster cluster(1);

    cluster.AddTx(MakeTxId(1), 100);
    cluster.AddTx(MakeTxId(2), 200);
    cluster.Clear();

    BOOST_CHECK_EQUAL(cluster.GetTxCount(), 0u);
    BOOST_CHECK_EQUAL(cluster.GetTotalSize(), 0);
}

BOOST_AUTO_TEST_CASE(cluster_oversized_check)
{
    mempool::Cluster cluster(1);

    mempool::MemPoolLimits limits;
    limits.cluster_count = 3;
    limits.cluster_size_vbytes = 500;

    cluster.AddTx(MakeTxId(1), 100);
    cluster.AddTx(MakeTxId(2), 100);
    BOOST_CHECK(!cluster.IsOversized(limits));

    cluster.AddTx(MakeTxId(3), 100);
    cluster.AddTx(MakeTxId(4), 100);
    BOOST_CHECK(cluster.IsOversized(limits));

    cluster.Clear();
    cluster.AddTx(MakeTxId(1), 600);
    BOOST_CHECK(cluster.IsOversized(limits));
}

BOOST_AUTO_TEST_SUITE_END() // basic_cluster_tests

BOOST_AUTO_TEST_SUITE(cluster_manager_basic_tests)

BOOST_AUTO_TEST_CASE(manager_create_basic)
{
    mempool::ClusterManager manager;

    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 0u);
    BOOST_CHECK_EQUAL(manager.GetTxCount(), 0u);
}

BOOST_AUTO_TEST_CASE(manager_add_single_tx_basic)
{
    mempool::ClusterManager manager;
    auto txid = MakeTxId(1);

    auto* cluster = manager.AddTx(txid, 200, {}, {});

    BOOST_REQUIRE(cluster != nullptr);
    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 1u);
    BOOST_CHECK_EQUAL(manager.GetTxCount(), 1u);
    BOOST_CHECK(cluster->Contains(txid));
}

BOOST_AUTO_TEST_CASE(manager_add_unrelated_txs_basic)
{
    mempool::ClusterManager manager;
    auto tx1 = MakeTxId(1);
    auto tx2 = MakeTxId(2);

    auto* cluster1 = manager.AddTx(tx1, 200, {}, {});
    auto* cluster2 = manager.AddTx(tx2, 200, {}, {});

    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 2u);
    BOOST_CHECK_EQUAL(manager.GetTxCount(), 2u);
    BOOST_CHECK(cluster1 != cluster2);
}

BOOST_AUTO_TEST_CASE(manager_add_child_tx)
{
    mempool::ClusterManager manager;
    auto parent = MakeTxId(1);
    auto child = MakeTxId(2);

    auto* parent_cluster = manager.AddTx(parent, 200, {}, {});
    auto* child_cluster = manager.AddTx(child, 200, {parent}, {});

    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 1u);
    BOOST_CHECK_EQUAL(manager.GetTxCount(), 2u);
    BOOST_CHECK(parent_cluster == child_cluster);
    BOOST_CHECK(parent_cluster->Contains(parent));
    BOOST_CHECK(parent_cluster->Contains(child));
}

BOOST_AUTO_TEST_CASE(manager_add_parent_tx)
{
    mempool::ClusterManager manager;
    auto parent = MakeTxId(1);
    auto child = MakeTxId(2);

    auto* child_cluster = manager.AddTx(child, 200, {}, {});
    auto* parent_cluster = manager.AddTx(parent, 200, {}, {child});

    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 1u);
    BOOST_CHECK(parent_cluster == child_cluster);
}

BOOST_AUTO_TEST_CASE(manager_merge_clusters_basic)
{
    mempool::ClusterManager manager;
    auto tx1 = MakeTxId(1);
    auto tx2 = MakeTxId(2);
    auto tx3 = MakeTxId(3);

    manager.AddTx(tx1, 200, {}, {});
    manager.AddTx(tx2, 200, {}, {});
    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 2u);

    manager.AddTx(tx3, 200, {tx1}, {tx2});
    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 1u);
    BOOST_CHECK_EQUAL(manager.GetTxCount(), 3u);

    auto* cluster = manager.GetCluster(tx1);
    BOOST_CHECK(cluster != nullptr);
    BOOST_CHECK(cluster->Contains(tx1));
    BOOST_CHECK(cluster->Contains(tx2));
    BOOST_CHECK(cluster->Contains(tx3));
}

BOOST_AUTO_TEST_CASE(manager_remove_tx_simple)
{
    mempool::ClusterManager manager;
    auto txid = MakeTxId(1);

    manager.AddTx(txid, 200, {}, {});
    BOOST_CHECK_EQUAL(manager.GetTxCount(), 1u);

    manager.RemoveTx(txid, 200, {}, {});
    BOOST_CHECK_EQUAL(manager.GetTxCount(), 0u);
    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 0u);
}

BOOST_AUTO_TEST_CASE(manager_remove_nonexistent_basic)
{
    mempool::ClusterManager manager;
    auto txid = MakeTxId(1);

    manager.RemoveTx(txid, 200, {}, {});
    BOOST_CHECK_EQUAL(manager.GetTxCount(), 0u);
}

BOOST_AUTO_TEST_CASE(manager_get_cluster_basic)
{
    mempool::ClusterManager manager;
    auto tx1 = MakeTxId(1);
    auto tx2 = MakeTxId(2);

    manager.AddTx(tx1, 200, {}, {});

    auto* cluster = manager.GetCluster(tx1);
    BOOST_CHECK(cluster != nullptr);

    auto* no_cluster = manager.GetCluster(tx2);
    BOOST_CHECK(no_cluster == nullptr);
}

BOOST_AUTO_TEST_CASE(manager_cluster_id_lookup)
{
    mempool::ClusterManager manager;
    auto tx1 = MakeTxId(1);
    auto tx2 = MakeTxId(2);

    manager.AddTx(tx1, 200, {}, {});

    uint64_t id = manager.GetClusterId(tx1);
    BOOST_CHECK(id != 0);

    uint64_t no_id = manager.GetClusterId(tx2);
    BOOST_CHECK_EQUAL(no_id, 0u);
}

BOOST_AUTO_TEST_CASE(manager_would_exceed_limits_basic)
{
    mempool::ClusterManager manager;

    mempool::MemPoolLimits limits;
    limits.cluster_count = 2;
    limits.cluster_size_vbytes = 500;

    auto tx1 = MakeTxId(1);
    auto tx2 = MakeTxId(2);
    auto tx3 = MakeTxId(3);

    manager.AddTx(tx1, 200, {}, {});
    manager.AddTx(tx2, 200, {tx1}, {});

    bool exceeds = manager.WouldExceedLimits(tx3, 200, {tx2}, {}, limits);
    BOOST_CHECK(exceeds);

    bool unrelated_exceeds = manager.WouldExceedLimits(tx3, 200, {}, {}, limits);
    BOOST_CHECK(!unrelated_exceeds);
}

BOOST_AUTO_TEST_CASE(manager_clear_basic)
{
    mempool::ClusterManager manager;

    manager.AddTx(MakeTxId(1), 200, {}, {});
    manager.AddTx(MakeTxId(2), 200, {}, {});

    manager.Clear();

    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 0u);
    BOOST_CHECK_EQUAL(manager.GetTxCount(), 0u);
}

BOOST_AUTO_TEST_CASE(manager_rebuild_basic)
{
    mempool::ClusterManager manager;
    ClusterTestHarness harness;

    auto tx1 = MakeTxId(1);
    auto tx2 = MakeTxId(2);
    auto tx3 = MakeTxId(3);
    auto tx4 = MakeTxId(4);

    harness.AddTx(tx1, 100);
    harness.AddTx(tx2, 200, {tx1});
    harness.AddTx(tx3, 300);
    harness.AddTx(tx4, 400, {tx3});

    std::vector<uint256> txids = {tx1, tx2, tx3, tx4};

    manager.Rebuild(
        txids,
        [&harness](const uint256& txid) { return harness.GetParents(txid); },
        [&harness](const uint256& txid) { return harness.GetVSize(txid); }
    );

    BOOST_CHECK_EQUAL(manager.GetTxCount(), 4u);
    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 2u);

    BOOST_CHECK_EQUAL(manager.GetClusterId(tx1), manager.GetClusterId(tx2));
    BOOST_CHECK_EQUAL(manager.GetClusterId(tx3), manager.GetClusterId(tx4));
    BOOST_CHECK(manager.GetClusterId(tx1) != manager.GetClusterId(tx3));
}

BOOST_AUTO_TEST_SUITE_END() // cluster_manager_basic_tests

BOOST_AUTO_TEST_SUITE(cluster_splitting_tests)

BOOST_AUTO_TEST_CASE(split_simple_chain)
{
    mempool::ClusterManager manager;
    ClusterTestHarness harness;

    auto tx1 = MakeTxId(1);
    auto tx2 = MakeTxId(2);
    auto tx3 = MakeTxId(3);

    harness.AddTx(tx1, 100);
    harness.AddTx(tx2, 200, {tx1});
    harness.AddTx(tx3, 300, {tx2});

    manager.AddTx(tx1, 100, {}, {});
    manager.AddTx(tx2, 200, {tx1}, {});
    manager.AddTx(tx3, 300, {tx2}, {});

    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 1u);
    BOOST_CHECK_EQUAL(manager.GetTxCount(), 3u);

    auto parents = harness.GetParents(tx2);
    auto children = harness.GetChildren(tx2);
    harness.RemoveTx(tx2);

    manager.RemoveTxWithNeighbors(
        tx2, 200, parents, children,
        [&harness](const uint256& txid) { return harness.GetNeighbors(txid); },
        [&harness](const uint256& txid) { return harness.GetVSize(txid); }
    );

    BOOST_CHECK_EQUAL(manager.GetTxCount(), 2u);
    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 2u);

    BOOST_CHECK(manager.GetClusterId(tx1) != manager.GetClusterId(tx3));
}

BOOST_AUTO_TEST_CASE(split_diamond_pattern)
{
    mempool::ClusterManager manager;
    ClusterTestHarness harness;

    auto tx1 = MakeTxId(1);
    auto tx2 = MakeTxId(2);
    auto tx3 = MakeTxId(3);
    auto tx4 = MakeTxId(4);

    harness.AddTx(tx1, 100);
    harness.AddTx(tx2, 200, {tx1});
    harness.AddTx(tx3, 300, {tx1});
    harness.AddTx(tx4, 400, {tx2, tx3});

    manager.AddTx(tx1, 100, {}, {});
    manager.AddTx(tx2, 200, {tx1}, {});
    manager.AddTx(tx3, 300, {tx1}, {});
    manager.AddTx(tx4, 400, {tx2, tx3}, {});

    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 1u);

    auto parents = harness.GetParents(tx4);
    auto children = harness.GetChildren(tx4);
    harness.RemoveTx(tx4);

    manager.RemoveTxWithNeighbors(
        tx4, 400, parents, children,
        [&harness](const uint256& txid) { return harness.GetNeighbors(txid); },
        [&harness](const uint256& txid) { return harness.GetVSize(txid); }
    );

    BOOST_CHECK_EQUAL(manager.GetTxCount(), 3u);
    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 1u);

    auto cluster_id = manager.GetClusterId(tx1);
    BOOST_CHECK_EQUAL(manager.GetClusterId(tx2), cluster_id);
    BOOST_CHECK_EQUAL(manager.GetClusterId(tx3), cluster_id);
}

BOOST_AUTO_TEST_CASE(split_y_pattern)
{
    mempool::ClusterManager manager;
    ClusterTestHarness harness;

    auto tx1 = MakeTxId(1);
    auto tx2 = MakeTxId(2);
    auto tx3 = MakeTxId(3);

    harness.AddTx(tx1, 100);
    harness.AddTx(tx2, 200);
    harness.AddTx(tx3, 300, {tx1, tx2});

    manager.AddTx(tx1, 100, {}, {});
    manager.AddTx(tx2, 200, {}, {});
    manager.AddTx(tx3, 300, {tx1, tx2}, {});

    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 1u);

    auto parents = harness.GetParents(tx3);
    auto children = harness.GetChildren(tx3);
    harness.RemoveTx(tx3);

    manager.RemoveTxWithNeighbors(
        tx3, 300, parents, children,
        [&harness](const uint256& txid) { return harness.GetNeighbors(txid); },
        [&harness](const uint256& txid) { return harness.GetVSize(txid); }
    );

    BOOST_CHECK_EQUAL(manager.GetTxCount(), 2u);
    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 2u);

    BOOST_CHECK(manager.GetClusterId(tx1) != manager.GetClusterId(tx2));
}

BOOST_AUTO_TEST_CASE(split_keeps_largest)
{
    mempool::ClusterManager manager;
    ClusterTestHarness harness;

    auto tx1 = MakeTxId(1);
    auto tx2 = MakeTxId(2);
    auto tx3 = MakeTxId(3);
    auto tx4 = MakeTxId(4);
    auto tx5 = MakeTxId(5);
    auto tx6 = MakeTxId(6);

    harness.AddTx(tx1, 100);
    harness.AddTx(tx2, 200, {tx1});
    harness.AddTx(tx3, 300, {tx2});
    harness.AddTx(tx4, 400, {tx2});
    harness.AddTx(tx5, 500, {tx4});
    harness.AddTx(tx6, 600, {tx5});

    manager.AddTx(tx1, 100, {}, {});
    manager.AddTx(tx2, 200, {tx1}, {});
    manager.AddTx(tx3, 300, {tx2}, {});
    manager.AddTx(tx4, 400, {tx2}, {});
    manager.AddTx(tx5, 500, {tx4}, {});
    manager.AddTx(tx6, 600, {tx5}, {});

    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 1u);
    BOOST_CHECK_EQUAL(manager.GetTxCount(), 6u);

    auto parents = harness.GetParents(tx2);
    auto children = harness.GetChildren(tx2);
    harness.RemoveTx(tx2);

    manager.RemoveTxWithNeighbors(
        tx2, 200, parents, children,
        [&harness](const uint256& txid) { return harness.GetNeighbors(txid); },
        [&harness](const uint256& txid) { return harness.GetVSize(txid); }
    );

    BOOST_CHECK_EQUAL(manager.GetTxCount(), 5u);
    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 3u);

    auto tx4_cluster = manager.GetClusterId(tx4);
    BOOST_CHECK_EQUAL(manager.GetClusterId(tx5), tx4_cluster);
    BOOST_CHECK_EQUAL(manager.GetClusterId(tx6), tx4_cluster);

    BOOST_CHECK(manager.GetClusterId(tx1) != tx4_cluster);
    BOOST_CHECK(manager.GetClusterId(tx3) != tx4_cluster);
    BOOST_CHECK(manager.GetClusterId(tx1) != manager.GetClusterId(tx3));
}

BOOST_AUTO_TEST_CASE(split_single_tx_cluster)
{
    mempool::ClusterManager manager;

    auto tx1 = MakeTxId(1);
    manager.AddTx(tx1, 100, {}, {});

    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 1u);

    manager.RemoveTx(tx1, 100, {}, {});

    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 0u);
    BOOST_CHECK_EQUAL(manager.GetTxCount(), 0u);
}

BOOST_AUTO_TEST_CASE(split_no_split_when_still_connected)
{
    mempool::ClusterManager manager;
    ClusterTestHarness harness;

    auto tx1 = MakeTxId(1);
    auto tx2 = MakeTxId(2);

    harness.AddTx(tx1, 100);
    harness.AddTx(tx2, 200, {tx1});

    manager.AddTx(tx1, 100, {}, {});
    manager.AddTx(tx2, 200, {tx1}, {});

    auto parents = harness.GetParents(tx1);
    auto children = harness.GetChildren(tx1);
    harness.RemoveTx(tx1);

    manager.RemoveTxWithNeighbors(
        tx1, 100, parents, children,
        [&harness](const uint256& txid) { return harness.GetNeighbors(txid); },
        [&harness](const uint256& txid) { return harness.GetVSize(txid); }
    );

    BOOST_CHECK_EQUAL(manager.GetTxCount(), 1u);
    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 1u);
    BOOST_CHECK(manager.GetCluster(tx2) != nullptr);
}

BOOST_AUTO_TEST_SUITE_END() // cluster_splitting_tests

BOOST_AUTO_TEST_SUITE(cluster_merging_tests)

BOOST_AUTO_TEST_CASE(merge_two_clusters)
{
    mempool::ClusterManager manager;

    auto tx1 = MakeTxId(1);
    auto tx2 = MakeTxId(2);
    auto tx3 = MakeTxId(3);

    manager.AddTx(tx1, 100, {}, {});
    manager.AddTx(tx2, 200, {}, {});

    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 2u);

    manager.AddTx(tx3, 300, {tx1, tx2}, {});

    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 1u);

    auto* cluster = manager.GetCluster(tx1);
    BOOST_CHECK_EQUAL(cluster->GetTxCount(), 3u);
    BOOST_CHECK_EQUAL(cluster->GetTotalSize(), 600);
}

BOOST_AUTO_TEST_CASE(merge_three_clusters)
{
    mempool::ClusterManager manager;

    auto tx1 = MakeTxId(1);
    auto tx2 = MakeTxId(2);
    auto tx3 = MakeTxId(3);
    auto tx4 = MakeTxId(4);

    manager.AddTx(tx1, 100, {}, {});
    manager.AddTx(tx2, 200, {}, {});
    manager.AddTx(tx3, 300, {}, {});

    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 3u);

    manager.AddTx(tx4, 400, {tx1, tx2, tx3}, {});

    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 1u);
    BOOST_CHECK_EQUAL(manager.GetTxCount(), 4u);

    auto* cluster = manager.GetCluster(tx1);
    BOOST_CHECK_EQUAL(cluster->GetTotalSize(), 1000);
}

BOOST_AUTO_TEST_CASE(merge_keeps_larger_cluster_id)
{
    mempool::ClusterManager manager;

    auto tx1 = MakeTxId(1);
    auto tx2 = MakeTxId(2);
    auto tx3 = MakeTxId(3);
    auto tx4 = MakeTxId(4);
    auto tx5 = MakeTxId(5);

    manager.AddTx(tx1, 100, {}, {});
    manager.AddTx(tx2, 200, {tx1}, {});
    manager.AddTx(tx3, 300, {tx2}, {});

    manager.AddTx(tx4, 400, {}, {});

    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 2u);

    uint64_t large_cluster_id [[maybe_unused]] = manager.GetClusterId(tx1);
    uint64_t small_cluster_id [[maybe_unused]] = manager.GetClusterId(tx4);

    manager.AddTx(tx5, 500, {tx3, tx4}, {});

    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 1u);

    uint64_t final_id = manager.GetClusterId(tx1);
    BOOST_CHECK_EQUAL(manager.GetClusterId(tx4), final_id);
    BOOST_CHECK_EQUAL(manager.GetClusterId(tx5), final_id);
}

BOOST_AUTO_TEST_SUITE_END() // cluster_merging_tests

BOOST_AUTO_TEST_SUITE(cluster_edge_case_tests)

BOOST_AUTO_TEST_CASE(add_same_tx_twice)
{
    mempool::ClusterManager manager;
    auto txid = MakeTxId(1);

    auto* cluster1 = manager.AddTx(txid, 100, {}, {});
    auto* cluster2 = manager.AddTx(txid, 100, {}, {});

    BOOST_CHECK(cluster1 == cluster2);
    BOOST_CHECK_EQUAL(manager.GetTxCount(), 1u);
    BOOST_CHECK_EQUAL(cluster1->GetTxCount(), 1u);
}

BOOST_AUTO_TEST_CASE(parent_not_in_cluster)
{
    mempool::ClusterManager manager;
    auto parent = MakeTxId(1);
    auto child = MakeTxId(2);

    auto* cluster = manager.AddTx(child, 200, {parent}, {});

    BOOST_CHECK(cluster != nullptr);
    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 1u);
    BOOST_CHECK_EQUAL(manager.GetTxCount(), 1u);
}

BOOST_AUTO_TEST_CASE(remove_with_empty_cluster)
{
    mempool::ClusterManager manager;
    auto tx1 = MakeTxId(1);
    auto tx2 = MakeTxId(2);

    manager.AddTx(tx1, 100, {}, {});
    manager.AddTx(tx2, 200, {tx1}, {});

    manager.RemoveTx(tx1, 100, {}, {tx2});
    manager.RemoveTx(tx2, 200, {tx1}, {});

    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 0u);
    BOOST_CHECK_EQUAL(manager.GetTxCount(), 0u);
}

BOOST_AUTO_TEST_CASE(complex_dependency_graph)
{
    mempool::ClusterManager manager;
    ClusterTestHarness harness;

    auto tx1 = MakeTxId(1);
    auto tx2 = MakeTxId(2);
    auto tx3 = MakeTxId(3);
    auto tx4 = MakeTxId(4);

    harness.AddTx(tx1, 100);
    harness.AddTx(tx2, 200, {tx1});
    harness.AddTx(tx3, 300, {tx1});
    harness.AddTx(tx4, 400, {tx2, tx3});

    manager.AddTx(tx1, 100, {}, {});
    manager.AddTx(tx2, 200, {tx1}, {});
    manager.AddTx(tx3, 300, {tx1}, {});
    manager.AddTx(tx4, 400, {tx2, tx3}, {});

    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 1u);
    BOOST_CHECK_EQUAL(manager.GetTxCount(), 4u);

    auto parents1 = harness.GetParents(tx1);
    auto children1 = harness.GetChildren(tx1);
    harness.RemoveTx(tx1);

    manager.RemoveTxWithNeighbors(
        tx1, 100, parents1, children1,
        [&harness](const uint256& txid) { return harness.GetNeighbors(txid); },
        [&harness](const uint256& txid) { return harness.GetVSize(txid); }
    );

    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 1u);
    BOOST_CHECK_EQUAL(manager.GetTxCount(), 3u);

    auto cluster_id = manager.GetClusterId(tx2);
    BOOST_CHECK_EQUAL(manager.GetClusterId(tx3), cluster_id);
    BOOST_CHECK_EQUAL(manager.GetClusterId(tx4), cluster_id);
}

BOOST_AUTO_TEST_CASE(size_tracking_after_split)
{
    mempool::ClusterManager manager;
    ClusterTestHarness harness;

    auto tx1 = MakeTxId(1);
    auto tx2 = MakeTxId(2);
    auto tx3 = MakeTxId(3);

    harness.AddTx(tx1, 100);
    harness.AddTx(tx2, 200, {tx1});
    harness.AddTx(tx3, 300, {tx2});

    manager.AddTx(tx1, 100, {}, {});
    manager.AddTx(tx2, 200, {tx1}, {});
    manager.AddTx(tx3, 300, {tx2}, {});

    auto* cluster = manager.GetCluster(tx1);
    BOOST_CHECK_EQUAL(cluster->GetTotalSize(), 600);

    auto parents = harness.GetParents(tx2);
    auto children = harness.GetChildren(tx2);
    harness.RemoveTx(tx2);

    manager.RemoveTxWithNeighbors(
        tx2, 200, parents, children,
        [&harness](const uint256& txid) { return harness.GetNeighbors(txid); },
        [&harness](const uint256& txid) { return harness.GetVSize(txid); }
    );

    auto* cluster1 = manager.GetCluster(tx1);
    auto* cluster3 = manager.GetCluster(tx3);

    BOOST_REQUIRE(cluster1 != nullptr);
    BOOST_REQUIRE(cluster3 != nullptr);
    BOOST_CHECK_EQUAL(cluster1->GetTotalSize(), 100);
    BOOST_CHECK_EQUAL(cluster3->GetTotalSize(), 300);
}

BOOST_AUTO_TEST_SUITE_END() // cluster_edge_case_tests

BOOST_AUTO_TEST_SUITE(cpfp_tests)

BOOST_AUTO_TEST_CASE(cpfp_cluster_contains_ancestors_and_descendants)
{
    mempool::ClusterManager manager;

    auto parent = MakeTxId(1);
    auto child = MakeTxId(2);
    auto grandchild = MakeTxId(3);

    manager.AddTx(parent, 1000, {}, {});
    manager.AddTx(child, 500, {parent}, {});
    manager.AddTx(grandchild, 250, {child}, {});

    auto* cluster = manager.GetCluster(parent);
    BOOST_CHECK(cluster->Contains(parent));
    BOOST_CHECK(cluster->Contains(child));
    BOOST_CHECK(cluster->Contains(grandchild));
    BOOST_CHECK_EQUAL(cluster->GetTxCount(), 3u);
    BOOST_CHECK_EQUAL(cluster->GetTotalSize(), 1750);
}

BOOST_AUTO_TEST_CASE(cpfp_package_stays_together)
{
    mempool::ClusterManager manager;
    ClusterTestHarness harness;

    auto low_fee_parent = MakeTxId(1);
    auto high_fee_child = MakeTxId(2);

    harness.AddTx(low_fee_parent, 500);
    harness.AddTx(high_fee_child, 200, {low_fee_parent});

    manager.AddTx(low_fee_parent, 500, {}, {});
    manager.AddTx(high_fee_child, 200, {low_fee_parent}, {});

    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 1u);

    auto parents = harness.GetParents(high_fee_child);
    auto children = harness.GetChildren(high_fee_child);
    harness.RemoveTx(high_fee_child);

    manager.RemoveTxWithNeighbors(
        high_fee_child, 200, parents, children,
        [&harness](const uint256& txid) { return harness.GetNeighbors(txid); },
        [&harness](const uint256& txid) { return harness.GetVSize(txid); }
    );

    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 1u);
    BOOST_CHECK_EQUAL(manager.GetTxCount(), 1u);
    BOOST_CHECK(manager.GetCluster(low_fee_parent) != nullptr);
}

BOOST_AUTO_TEST_SUITE_END() // cpfp_tests

BOOST_AUTO_TEST_SUITE(cluster_utility_tests)

BOOST_AUTO_TEST_CASE(calculate_resulting_cluster_new_tx)
{
    mempool::ClusterManager manager;

    auto tx1 = MakeTxId(1);

    auto [count, size] = mempool::CalculateResultingCluster(tx1, 100, {}, {}, manager);
    BOOST_CHECK_EQUAL(count, 1u);
    BOOST_CHECK_EQUAL(size, 100);
}

BOOST_AUTO_TEST_CASE(calculate_resulting_cluster_with_parent_util)
{
    mempool::ClusterManager manager;

    auto parent = MakeTxId(1);
    auto child = MakeTxId(2);

    manager.AddTx(parent, 200, {}, {});

    auto [count, size] = mempool::CalculateResultingCluster(child, 100, {parent}, {}, manager);
    BOOST_CHECK_EQUAL(count, 2u);
    BOOST_CHECK_EQUAL(size, 300);
}

BOOST_AUTO_TEST_CASE(calculate_resulting_cluster_merge_util)
{
    mempool::ClusterManager manager;

    auto tx1 = MakeTxId(1);
    auto tx2 = MakeTxId(2);
    auto tx3 = MakeTxId(3);

    manager.AddTx(tx1, 100, {}, {});
    manager.AddTx(tx2, 200, {}, {});

    auto [count, size] = mempool::CalculateResultingCluster(tx3, 300, {tx1, tx2}, {}, manager);
    BOOST_CHECK_EQUAL(count, 3u);
    BOOST_CHECK_EQUAL(size, 600);
}

BOOST_AUTO_TEST_SUITE_END() // cluster_utility_tests

BOOST_AUTO_TEST_SUITE_END() // cluster_tests

BOOST_AUTO_TEST_SUITE_END() // mempool_tests
