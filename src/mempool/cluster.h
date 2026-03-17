// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_MEMPOOL_CLUSTER_H
#define INTCOIN_MEMPOOL_CLUSTER_H

#include <mempool/limits.h>
#include <primitives/uint256.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace mempool {

// Forward declaration
class MempoolEntry;

/**
 * Hash function for uint256 to use with unordered containers.
 */
struct ClusterUint256Hasher {
    size_t operator()(const uint256& hash) const {
        return *reinterpret_cast<const size_t*>(hash.begin());
    }
};

/**
 * Represents a cluster (connected component) of transactions in the mempool.
 *
 * A cluster is the transitive closure of all parent-child relationships starting
 * from any transaction in the cluster. All transactions in a cluster are connected
 * through spending relationships (either as ancestors or descendants of each other).
 *
 * Clusters are used to:
 * 1. Enforce cluster size limits (count and vbytes)
 * 2. Optimize fee calculations by processing related transactions together
 * 3. Support efficient RBF by knowing all affected transactions
 */
class Cluster {
public:
    using TxIdSet = std::unordered_set<uint256, ClusterUint256Hasher>;

    /**
     * Construct an empty cluster with a unique ID.
     */
    explicit Cluster(uint64_t id);

    /**
     * Get the unique cluster ID.
     */
    uint64_t GetId() const { return m_id; }

    /**
     * Get the number of transactions in this cluster.
     */
    size_t GetTxCount() const { return m_txids.size(); }

    /**
     * Get the total virtual size of all transactions in this cluster.
     */
    int64_t GetTotalSize() const { return m_total_size; }

    /**
     * Get all transaction IDs in this cluster.
     */
    const TxIdSet& GetTxIds() const { return m_txids; }

    /**
     * Check if a transaction is in this cluster.
     */
    bool Contains(const uint256& txid) const { return m_txids.count(txid) > 0; }

    /**
     * Add a transaction to this cluster.
     *
     * @param txid Transaction ID
     * @param vsize Virtual size of the transaction
     */
    void AddTx(const uint256& txid, int64_t vsize);

    /**
     * Remove a transaction from this cluster.
     *
     * @param txid Transaction ID to remove
     * @param vsize Virtual size of the transaction
     */
    void RemoveTx(const uint256& txid, int64_t vsize);

    /**
     * Merge another cluster into this one.
     *
     * All transactions from the other cluster are moved to this cluster.
     * The other cluster becomes empty.
     *
     * @param other Cluster to merge into this one
     */
    void Merge(Cluster& other);

    /**
     * Check if this cluster exceeds the given limits.
     *
     * @param limits Limits to check against
     * @return true if either count or size limit is exceeded
     */
    bool IsOversized(const MemPoolLimits& limits) const;

    /**
     * Get transactions to remove to bring cluster within limits.
     *
     * Returns transaction IDs in order of lowest fee rate first,
     * suitable for eviction to enforce limits.
     *
     * @param limits Limits to enforce
     * @param entries Map of txid to entry for fee rate lookup
     * @return Vector of txids to remove (lowest fee rate first)
     */
    std::vector<uint256> GetTxsToTrim(
        const MemPoolLimits& limits,
        const std::unordered_map<uint256, const MempoolEntry*, ClusterUint256Hasher>& entries) const;

    /**
     * Clear all transactions from this cluster.
     */
    void Clear();

private:
    uint64_t m_id;          //!< Unique cluster identifier
    TxIdSet m_txids;        //!< Transaction IDs in this cluster
    int64_t m_total_size{0}; //!< Total virtual size
};

/**
 * Manages clusters of related transactions in the mempool.
 *
 * Tracks which transactions belong to which cluster and handles:
 * - Creating new clusters for unrelated transactions
 * - Merging clusters when transactions connect them
 * - Splitting clusters when transactions are removed
 * - Enforcing cluster size limits
 */
class ClusterManager {
public:
    ClusterManager();
    ~ClusterManager();

    // Non-copyable
    ClusterManager(const ClusterManager&) = delete;
    ClusterManager& operator=(const ClusterManager&) = delete;

    /**
     * Add a transaction to cluster tracking.
     *
     * If the transaction connects to existing clustered transactions,
     * it will be added to their cluster (merging clusters if necessary).
     * Otherwise, a new cluster is created.
     *
     * @param txid Transaction ID
     * @param vsize Virtual size of transaction
     * @param parents Parent transaction IDs (transactions this tx spends from)
     * @param children Child transaction IDs (transactions spending this tx's outputs)
     * @return Pointer to the cluster this transaction was added to
     */
    Cluster* AddTx(const uint256& txid, int64_t vsize,
                   const std::vector<uint256>& parents,
                   const std::vector<uint256>& children);

    /**
     * Remove a transaction from cluster tracking.
     *
     * This may cause the cluster to split into multiple clusters
     * if this transaction was the only link between parts of the cluster.
     *
     * @param txid Transaction ID to remove
     * @param vsize Virtual size of the transaction
     * @param parents Parent transaction IDs
     * @param children Child transaction IDs
     */
    void RemoveTx(const uint256& txid, int64_t vsize,
                  const std::vector<uint256>& parents,
                  const std::vector<uint256>& children);

    /**
     * Remove a transaction from cluster tracking with full neighbor info.
     *
     * This overload accepts a neighbor function to accurately determine
     * cluster splits. Use this when you have access to full transaction
     * relationship information for proper cluster maintenance.
     *
     * @param txid Transaction ID to remove
     * @param vsize Virtual size of the transaction
     * @param parents Parent transaction IDs
     * @param children Child transaction IDs
     * @param get_neighbors Function returning all connected txids for a given txid
     * @param get_vsize Function returning vsize for a given txid
     */
    void RemoveTxWithNeighbors(const uint256& txid, int64_t vsize,
                               const std::vector<uint256>& parents,
                               const std::vector<uint256>& children,
                               std::function<std::vector<uint256>(const uint256&)> get_neighbors,
                               std::function<int64_t(const uint256&)> get_vsize);

    /**
     * Get the cluster containing a transaction.
     *
     * @param txid Transaction ID
     * @return Pointer to cluster, or nullptr if not tracked
     */
    Cluster* GetCluster(const uint256& txid);
    const Cluster* GetCluster(const uint256& txid) const;

    /**
     * Get the cluster ID for a transaction.
     *
     * @param txid Transaction ID
     * @return Cluster ID, or 0 if not tracked
     */
    uint64_t GetClusterId(const uint256& txid) const;

    /**
     * Check if adding a transaction would cause cluster to exceed limits.
     *
     * @param txid Transaction ID
     * @param vsize Virtual size of the new transaction
     * @param parents Parent transaction IDs
     * @param children Child transaction IDs
     * @param limits Limits to check
     * @return true if cluster would exceed limits
     */
    bool WouldExceedLimits(const uint256& txid, int64_t vsize,
                           const std::vector<uint256>& parents,
                           const std::vector<uint256>& children,
                           const MemPoolLimits& limits) const;

    /**
     * Get all transactions in oversized clusters.
     *
     * @param limits Limits to check against
     * @return Set of cluster IDs that exceed limits
     */
    std::vector<uint64_t> GetOversizedClusters(const MemPoolLimits& limits) const;

    /**
     * Get cluster by ID.
     *
     * @param cluster_id Cluster ID
     * @return Pointer to cluster, or nullptr if not found
     */
    Cluster* GetClusterById(uint64_t cluster_id);
    const Cluster* GetClusterById(uint64_t cluster_id) const;

    /**
     * Get the number of clusters.
     */
    size_t GetClusterCount() const { return m_clusters.size(); }

    /**
     * Get the total number of tracked transactions.
     */
    size_t GetTxCount() const { return m_tx_to_cluster.size(); }

    /**
     * Clear all tracking data.
     */
    void Clear();

    /**
     * Recalculate clusters from scratch given transaction relationships.
     *
     * This is expensive but can fix any inconsistencies. Should only be
     * called when necessary (e.g., after loading from disk).
     *
     * @param txids All transaction IDs
     * @param get_parents Function to get parents of a txid
     * @param get_vsize Function to get vsize of a txid
     */
    void Rebuild(const std::vector<uint256>& txids,
                 std::function<std::vector<uint256>(const uint256&)> get_parents,
                 std::function<int64_t(const uint256&)> get_vsize);

private:
    /**
     * Create a new cluster and return it.
     */
    Cluster* CreateCluster();

    /**
     * Merge two clusters, keeping the one with more transactions.
     *
     * @param cluster1_id First cluster ID
     * @param cluster2_id Second cluster ID
     * @return Pointer to the merged cluster
     */
    Cluster* MergeClusters(uint64_t cluster1_id, uint64_t cluster2_id);

    /**
     * Find connected components after a transaction is removed.
     *
     * Uses BFS from remaining transactions to find if cluster split.
     *
     * @param cluster Original cluster
     * @param removed_txid Transaction that was removed
     * @param parents Parents of removed transaction
     * @param children Children of removed transaction
     * @param get_neighbors Function to get connected txids
     */
    void SplitClusterIfNeeded(Cluster* cluster,
                              const uint256& removed_txid,
                              const std::vector<uint256>& parents,
                              const std::vector<uint256>& children,
                              std::function<std::vector<uint256>(const uint256&)> get_neighbors);

    /**
     * Recalculate cluster sizes after a split.
     *
     * Since splits may result in inaccurate size tracking, this method
     * recalculates sizes using the provided vsize callback.
     *
     * @param cluster Cluster to recalculate (and any newly created clusters)
     * @param get_vsize Function to get vsize of a txid
     */
    void RecalculateClusterSizes(Cluster* cluster,
                                  std::function<int64_t(const uint256&)> get_vsize);

    uint64_t m_next_cluster_id{1};  //!< Next cluster ID to assign
    std::unordered_map<uint64_t, std::unique_ptr<Cluster>> m_clusters;  //!< All clusters by ID
    std::unordered_map<uint256, uint64_t, ClusterUint256Hasher> m_tx_to_cluster;  //!< Txid to cluster ID mapping
};

/**
 * Calculate the combined cluster that would result from adding a transaction.
 *
 * Utility function to determine what cluster would be created/modified
 * without actually modifying state.
 *
 * @param txid New transaction ID
 * @param vsize New transaction size
 * @param parents Parent txids
 * @param children Child txids
 * @param manager Cluster manager to query
 * @return Pair of (total tx count, total size) of resulting cluster
 */
std::pair<size_t, int64_t> CalculateResultingCluster(
    const uint256& txid, int64_t vsize,
    const std::vector<uint256>& parents,
    const std::vector<uint256>& children,
    const ClusterManager& manager);

} // namespace mempool

#endif // INTCOIN_MEMPOOL_CLUSTER_H
