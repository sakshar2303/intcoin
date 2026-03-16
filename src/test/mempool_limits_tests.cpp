// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <mempool/cluster.h>
#include <mempool/limits.h>
#include <mempool/mempool.h>

#include <primitives/transaction.h>
#include <primitives/uint256.h>

#include <boost/test/unit_test.hpp>

#include <set>
#include <vector>

BOOST_AUTO_TEST_SUITE(mempool_limits_tests)

// ============================================================================
// Helper functions
// ============================================================================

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

static CTransactionRef MakeSimpleTx(uint32_t prevout_n)
{
    CMutableTransaction mtx;
    mtx.nVersion = 1;

    uint256 prevhash;
    prevhash.SetHex("1234567890abcdef1234567890abcdef1234567890abcdef1234567890abcdef");
    mtx.vin.emplace_back(COutPoint(prevhash, prevout_n), std::vector<uint8_t>{0x00});
    mtx.vout.emplace_back(50 * COIN, std::vector<uint8_t>{0x76, 0xa9});

    return MakeTransactionRef(mtx);
}

// ============================================================================
// MemPoolLimits tests
// ============================================================================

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

// ============================================================================
// Cluster tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(cluster_tests)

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

BOOST_AUTO_TEST_SUITE_END() // cluster_tests

// ============================================================================
// ClusterManager tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(cluster_manager_tests)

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

    // Adding another tx to the cluster (count = 3, size = 1100) would exceed size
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

BOOST_AUTO_TEST_SUITE_END() // cluster_manager_tests

// ============================================================================
// Utility function tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(utility_tests)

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

BOOST_AUTO_TEST_SUITE_END() // utility_tests

// ============================================================================
// Integration tests with Mempool
// ============================================================================

BOOST_AUTO_TEST_SUITE(integration_tests)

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

BOOST_AUTO_TEST_SUITE_END() // integration_tests

BOOST_AUTO_TEST_SUITE_END() // mempool_limits_tests
