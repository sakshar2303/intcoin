// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <mempool/mempool.h>

#include <primitives/transaction.h>

#include <boost/test/unit_test.hpp>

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

BOOST_AUTO_TEST_SUITE_END() // mempool_tests
