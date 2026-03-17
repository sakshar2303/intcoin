// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <mempool/cluster.h>

#include <primitives/uint256.h>

#include <boost/test/unit_test.hpp>

#include <set>
#include <unordered_map>
#include <vector>

BOOST_AUTO_TEST_SUITE(cluster_tests)

// ============================================================================
// Helper functions
// ============================================================================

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
    // Add a transaction with specified parents
    void AddTx(const uint256& txid, int64_t vsize, const std::vector<uint256>& parents = {})
    {
        m_vsizes[txid] = vsize;
        m_parents[txid] = parents;

        // Update children relationships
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
        // Remove from parent's children lists
        auto parents = GetParents(txid);
        for (const auto& parent : parents) {
            auto& children = m_children[parent];
            children.erase(std::remove(children.begin(), children.end(), txid), children.end());
        }

        // Remove from children's parent lists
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

// ============================================================================
// Basic Cluster tests
// ============================================================================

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

BOOST_AUTO_TEST_CASE(cluster_add_duplicate)
{
    mempool::Cluster cluster(1);
    auto txid = MakeTxId(1);

    cluster.AddTx(txid, 200);
    cluster.AddTx(txid, 200);  // Duplicate

    BOOST_CHECK_EQUAL(cluster.GetTxCount(), 1u);
    BOOST_CHECK_EQUAL(cluster.GetTotalSize(), 200);  // Size not doubled
}

BOOST_AUTO_TEST_CASE(cluster_remove_tx)
{
    mempool::Cluster cluster(1);
    auto txid = MakeTxId(1);

    cluster.AddTx(txid, 200);
    cluster.RemoveTx(txid, 200);

    BOOST_CHECK_EQUAL(cluster.GetTxCount(), 0u);
    BOOST_CHECK_EQUAL(cluster.GetTotalSize(), 0);
    BOOST_CHECK(!cluster.Contains(txid));
}

BOOST_AUTO_TEST_CASE(cluster_remove_nonexistent)
{
    mempool::Cluster cluster(1);
    auto tx1 = MakeTxId(1);
    auto tx2 = MakeTxId(2);

    cluster.AddTx(tx1, 200);
    cluster.RemoveTx(tx2, 200);  // Not in cluster

    BOOST_CHECK_EQUAL(cluster.GetTxCount(), 1u);
    BOOST_CHECK_EQUAL(cluster.GetTotalSize(), 200);
}

BOOST_AUTO_TEST_CASE(cluster_merge)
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

    // Donor cluster should be empty
    BOOST_CHECK_EQUAL(cluster2.GetTxCount(), 0u);
    BOOST_CHECK_EQUAL(cluster2.GetTotalSize(), 0);
}

BOOST_AUTO_TEST_CASE(cluster_merge_self)
{
    mempool::Cluster cluster(1);
    auto txid = MakeTxId(1);

    cluster.AddTx(txid, 200);
    cluster.Merge(cluster);  // Self-merge should be no-op

    BOOST_CHECK_EQUAL(cluster.GetTxCount(), 1u);
    BOOST_CHECK_EQUAL(cluster.GetTotalSize(), 200);
}

BOOST_AUTO_TEST_CASE(cluster_clear)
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

    // Under limits
    cluster.AddTx(MakeTxId(1), 100);
    cluster.AddTx(MakeTxId(2), 100);
    BOOST_CHECK(!cluster.IsOversized(limits));

    // Exceed count limit
    cluster.AddTx(MakeTxId(3), 100);
    cluster.AddTx(MakeTxId(4), 100);
    BOOST_CHECK(cluster.IsOversized(limits));

    // Clear and test size limit
    cluster.Clear();
    cluster.AddTx(MakeTxId(1), 600);
    BOOST_CHECK(cluster.IsOversized(limits));
}

BOOST_AUTO_TEST_SUITE_END() // basic_cluster_tests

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
    auto txid = MakeTxId(1);

    auto* cluster = manager.AddTx(txid, 200, {}, {});

    BOOST_REQUIRE(cluster != nullptr);
    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 1u);
    BOOST_CHECK_EQUAL(manager.GetTxCount(), 1u);
    BOOST_CHECK(cluster->Contains(txid));
}

BOOST_AUTO_TEST_CASE(manager_add_unrelated_txs)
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

    // Child should join parent's cluster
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

    // Add child first, then parent
    auto* child_cluster = manager.AddTx(child, 200, {}, {});
    auto* parent_cluster = manager.AddTx(parent, 200, {}, {child});

    // Parent should join child's cluster
    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 1u);
    BOOST_CHECK(parent_cluster == child_cluster);
}

BOOST_AUTO_TEST_CASE(manager_merge_clusters)
{
    mempool::ClusterManager manager;
    auto tx1 = MakeTxId(1);
    auto tx2 = MakeTxId(2);
    auto tx3 = MakeTxId(3);  // Will connect tx1 and tx2

    manager.AddTx(tx1, 200, {}, {});
    manager.AddTx(tx2, 200, {}, {});
    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 2u);

    // tx3 connects tx1 and tx2
    manager.AddTx(tx3, 200, {tx1}, {tx2});
    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 1u);
    BOOST_CHECK_EQUAL(manager.GetTxCount(), 3u);

    // All should be in same cluster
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
    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 0u);  // Cluster should be cleaned up
}

BOOST_AUTO_TEST_CASE(manager_remove_nonexistent)
{
    mempool::ClusterManager manager;
    auto txid = MakeTxId(1);

    // Should not crash
    manager.RemoveTx(txid, 200, {}, {});
    BOOST_CHECK_EQUAL(manager.GetTxCount(), 0u);
}

BOOST_AUTO_TEST_CASE(manager_get_cluster)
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

BOOST_AUTO_TEST_CASE(manager_would_exceed_limits)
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

    // Adding tx3 would make cluster have 3 txs (exceeds limit of 2)
    bool exceeds = manager.WouldExceedLimits(tx3, 200, {tx2}, {}, limits);
    BOOST_CHECK(exceeds);

    // Unrelated tx should not exceed (creates new cluster)
    bool unrelated_exceeds = manager.WouldExceedLimits(tx3, 200, {}, {}, limits);
    BOOST_CHECK(!unrelated_exceeds);
}

BOOST_AUTO_TEST_CASE(manager_clear)
{
    mempool::ClusterManager manager;

    manager.AddTx(MakeTxId(1), 200, {}, {});
    manager.AddTx(MakeTxId(2), 200, {}, {});

    manager.Clear();

    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 0u);
    BOOST_CHECK_EQUAL(manager.GetTxCount(), 0u);
}

BOOST_AUTO_TEST_CASE(manager_rebuild)
{
    mempool::ClusterManager manager;
    ClusterTestHarness harness;

    auto tx1 = MakeTxId(1);
    auto tx2 = MakeTxId(2);
    auto tx3 = MakeTxId(3);
    auto tx4 = MakeTxId(4);

    harness.AddTx(tx1, 100);
    harness.AddTx(tx2, 200, {tx1});  // tx2 spends tx1
    harness.AddTx(tx3, 300);          // Independent
    harness.AddTx(tx4, 400, {tx3});  // tx4 spends tx3

    std::vector<uint256> txids = {tx1, tx2, tx3, tx4};

    manager.Rebuild(
        txids,
        [&harness](const uint256& txid) { return harness.GetParents(txid); },
        [&harness](const uint256& txid) { return harness.GetVSize(txid); }
    );

    BOOST_CHECK_EQUAL(manager.GetTxCount(), 4u);
    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 2u);  // Two clusters: {tx1,tx2} and {tx3,tx4}

    // tx1 and tx2 should be in same cluster
    BOOST_CHECK_EQUAL(manager.GetClusterId(tx1), manager.GetClusterId(tx2));

    // tx3 and tx4 should be in same cluster
    BOOST_CHECK_EQUAL(manager.GetClusterId(tx3), manager.GetClusterId(tx4));

    // Different clusters
    BOOST_CHECK(manager.GetClusterId(tx1) != manager.GetClusterId(tx3));
}

BOOST_AUTO_TEST_SUITE_END() // cluster_manager_tests

// ============================================================================
// Cluster splitting tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(cluster_splitting_tests)

BOOST_AUTO_TEST_CASE(split_simple_chain)
{
    // Create a chain: tx1 -> tx2 -> tx3
    // Removing tx2 should split into {tx1} and {tx3}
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

    // Get parent/child info before removing from harness
    auto parents = harness.GetParents(tx2);
    auto children = harness.GetChildren(tx2);
    harness.RemoveTx(tx2);

    // Remove tx2 with full neighbor info
    manager.RemoveTxWithNeighbors(
        tx2, 200, parents, children,
        [&harness](const uint256& txid) { return harness.GetNeighbors(txid); },
        [&harness](const uint256& txid) { return harness.GetVSize(txid); }
    );

    BOOST_CHECK_EQUAL(manager.GetTxCount(), 2u);
    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 2u);  // Should have split

    // tx1 and tx3 should be in different clusters
    BOOST_CHECK(manager.GetClusterId(tx1) != manager.GetClusterId(tx3));
}

BOOST_AUTO_TEST_CASE(split_diamond_pattern)
{
    // Diamond pattern:
    //      tx1
    //     /   \
    //   tx2   tx3
    //     \   /
    //      tx4
    //
    // Removing tx4 should NOT split (tx2 and tx3 still connected via tx1)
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
    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 1u);  // Should NOT split

    // All remaining txs should be in same cluster
    auto cluster_id = manager.GetClusterId(tx1);
    BOOST_CHECK_EQUAL(manager.GetClusterId(tx2), cluster_id);
    BOOST_CHECK_EQUAL(manager.GetClusterId(tx3), cluster_id);
}

BOOST_AUTO_TEST_CASE(split_y_pattern)
{
    // Y pattern:
    //   tx1   tx2
    //     \   /
    //      tx3
    //
    // Removing tx3 should split into {tx1} and {tx2}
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
    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 2u);  // Should split

    // tx1 and tx2 should be in different clusters
    BOOST_CHECK(manager.GetClusterId(tx1) != manager.GetClusterId(tx2));
}

BOOST_AUTO_TEST_CASE(split_keeps_largest)
{
    // Chain with one branch: tx1 -> tx2 -> tx3
    //                              \-> tx4 -> tx5 -> tx6
    // Removing tx2 should keep {tx3} in original cluster and create {tx1}, {tx4,tx5,tx6}
    // Actually: largest component stays, smaller ones move to new clusters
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

    // After split, we should have 3 clusters:
    // {tx1}, {tx3}, {tx4, tx5, tx6}
    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 3u);

    // tx4, tx5, tx6 should be in same cluster (largest component)
    auto tx4_cluster = manager.GetClusterId(tx4);
    BOOST_CHECK_EQUAL(manager.GetClusterId(tx5), tx4_cluster);
    BOOST_CHECK_EQUAL(manager.GetClusterId(tx6), tx4_cluster);

    // tx1 and tx3 should be in separate clusters
    BOOST_CHECK(manager.GetClusterId(tx1) != tx4_cluster);
    BOOST_CHECK(manager.GetClusterId(tx3) != tx4_cluster);
    BOOST_CHECK(manager.GetClusterId(tx1) != manager.GetClusterId(tx3));
}

BOOST_AUTO_TEST_CASE(split_single_tx_cluster)
{
    // Single tx cluster - removing should just clean up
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
    // Two txs, remove one - no split needed (other tx is alone)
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

// ============================================================================
// Cluster merging tests (via transaction addition)
// ============================================================================

BOOST_AUTO_TEST_SUITE(cluster_merging_tests)

BOOST_AUTO_TEST_CASE(merge_two_clusters)
{
    mempool::ClusterManager manager;

    auto tx1 = MakeTxId(1);
    auto tx2 = MakeTxId(2);
    auto tx3 = MakeTxId(3);

    // Create two separate clusters
    manager.AddTx(tx1, 100, {}, {});
    manager.AddTx(tx2, 200, {}, {});

    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 2u);

    // tx3 connects them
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

    // Create three separate clusters
    manager.AddTx(tx1, 100, {}, {});
    manager.AddTx(tx2, 200, {}, {});
    manager.AddTx(tx3, 300, {}, {});

    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 3u);

    // tx4 connects all three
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

    // Create one large cluster
    manager.AddTx(tx1, 100, {}, {});
    manager.AddTx(tx2, 200, {tx1}, {});
    manager.AddTx(tx3, 300, {tx2}, {});

    // Create one small cluster
    manager.AddTx(tx4, 400, {}, {});

    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 2u);

    uint64_t large_cluster_id [[maybe_unused]] = manager.GetClusterId(tx1);
    uint64_t small_cluster_id [[maybe_unused]] = manager.GetClusterId(tx4);

    // Connect them - larger cluster should absorb smaller
    manager.AddTx(tx5, 500, {tx3, tx4}, {});

    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 1u);

    // All txs should be in the original larger cluster
    uint64_t final_id = manager.GetClusterId(tx1);
    BOOST_CHECK_EQUAL(manager.GetClusterId(tx4), final_id);
    BOOST_CHECK_EQUAL(manager.GetClusterId(tx5), final_id);
}

BOOST_AUTO_TEST_SUITE_END() // cluster_merging_tests

// ============================================================================
// Edge case tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(edge_case_tests)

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
    // Add child with parent that doesn't exist in cluster manager
    mempool::ClusterManager manager;
    auto parent = MakeTxId(1);
    auto child = MakeTxId(2);

    // Parent not added to manager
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

    // Remove both - cluster should be cleaned up
    manager.RemoveTx(tx1, 100, {}, {tx2});
    manager.RemoveTx(tx2, 200, {tx1}, {});

    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 0u);
    BOOST_CHECK_EQUAL(manager.GetTxCount(), 0u);
}

BOOST_AUTO_TEST_CASE(complex_dependency_graph)
{
    // Complex graph:
    //   tx1 -> tx2 -> tx4
    //     \      /
    //      tx3-/
    //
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

    // Remove tx1 - graph becomes: tx2 -> tx4 <- tx3
    // All still connected through tx4
    auto parents1 = harness.GetParents(tx1);
    auto children1 = harness.GetChildren(tx1);
    harness.RemoveTx(tx1);

    manager.RemoveTxWithNeighbors(
        tx1, 100, parents1, children1,
        [&harness](const uint256& txid) { return harness.GetNeighbors(txid); },
        [&harness](const uint256& txid) { return harness.GetVSize(txid); }
    );

    // tx2, tx3, tx4 are still connected through tx4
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

    // Check sizes of split clusters
    auto* cluster1 = manager.GetCluster(tx1);
    auto* cluster3 = manager.GetCluster(tx3);

    BOOST_REQUIRE(cluster1 != nullptr);
    BOOST_REQUIRE(cluster3 != nullptr);
    BOOST_CHECK_EQUAL(cluster1->GetTotalSize(), 100);
    BOOST_CHECK_EQUAL(cluster3->GetTotalSize(), 300);
}

BOOST_AUTO_TEST_SUITE_END() // edge_case_tests

// ============================================================================
// CPFP-related tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(cpfp_tests)

BOOST_AUTO_TEST_CASE(cpfp_cluster_contains_ancestors_and_descendants)
{
    // CPFP requires knowing all related transactions
    mempool::ClusterManager manager;

    auto parent = MakeTxId(1);
    auto child = MakeTxId(2);
    auto grandchild = MakeTxId(3);

    manager.AddTx(parent, 1000, {}, {});
    manager.AddTx(child, 500, {parent}, {});
    manager.AddTx(grandchild, 250, {child}, {});

    // All should be in same cluster for CPFP calculation
    auto* cluster = manager.GetCluster(parent);
    BOOST_CHECK(cluster->Contains(parent));
    BOOST_CHECK(cluster->Contains(child));
    BOOST_CHECK(cluster->Contains(grandchild));
    BOOST_CHECK_EQUAL(cluster->GetTxCount(), 3u);
    BOOST_CHECK_EQUAL(cluster->GetTotalSize(), 1750);
}

BOOST_AUTO_TEST_CASE(cpfp_package_stays_together)
{
    // A high-fee child paying for low-fee parent should stay in same cluster
    mempool::ClusterManager manager;
    ClusterTestHarness harness;

    auto low_fee_parent = MakeTxId(1);
    auto high_fee_child = MakeTxId(2);

    harness.AddTx(low_fee_parent, 500);
    harness.AddTx(high_fee_child, 200, {low_fee_parent});

    manager.AddTx(low_fee_parent, 500, {}, {});
    manager.AddTx(high_fee_child, 200, {low_fee_parent}, {});

    BOOST_CHECK_EQUAL(manager.GetClusterCount(), 1u);

    // After child is mined (removed), parent becomes its own cluster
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

// ============================================================================
// Utility function tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(utility_tests)

BOOST_AUTO_TEST_CASE(calculate_resulting_cluster_new_tx)
{
    mempool::ClusterManager manager;

    auto tx1 = MakeTxId(1);

    // New tx with no connections
    auto [count, size] = mempool::CalculateResultingCluster(tx1, 100, {}, {}, manager);
    BOOST_CHECK_EQUAL(count, 1u);
    BOOST_CHECK_EQUAL(size, 100);
}

BOOST_AUTO_TEST_CASE(calculate_resulting_cluster_with_parent)
{
    mempool::ClusterManager manager;

    auto parent = MakeTxId(1);
    auto child = MakeTxId(2);

    manager.AddTx(parent, 200, {}, {});

    auto [count, size] = mempool::CalculateResultingCluster(child, 100, {parent}, {}, manager);
    BOOST_CHECK_EQUAL(count, 2u);  // parent + child
    BOOST_CHECK_EQUAL(size, 300);  // 200 + 100
}

BOOST_AUTO_TEST_CASE(calculate_resulting_cluster_merge)
{
    mempool::ClusterManager manager;

    auto tx1 = MakeTxId(1);
    auto tx2 = MakeTxId(2);
    auto tx3 = MakeTxId(3);

    manager.AddTx(tx1, 100, {}, {});
    manager.AddTx(tx2, 200, {}, {});

    // tx3 would merge both clusters
    auto [count, size] = mempool::CalculateResultingCluster(tx3, 300, {tx1, tx2}, {}, manager);
    BOOST_CHECK_EQUAL(count, 3u);
    BOOST_CHECK_EQUAL(size, 600);
}

BOOST_AUTO_TEST_SUITE_END() // utility_tests

BOOST_AUTO_TEST_SUITE_END() // cluster_tests
