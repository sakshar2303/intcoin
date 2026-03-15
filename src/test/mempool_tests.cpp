// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <mempool/mempool.h>

#include <primitives/transaction.h>

#include <boost/test/unit_test.hpp>

#include <set>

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

BOOST_AUTO_TEST_SUITE_END() // mempool_tests
