// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <mempool/cluster.h>
#include <mempool/mempool.h>

#include <algorithm>
#include <queue>

namespace mempool {

// ============================================================================
// Cluster implementation
// ============================================================================

Cluster::Cluster(uint64_t id)
    : m_id(id)
{
}

void Cluster::AddTx(const uint256& txid, int64_t vsize)
{
    if (m_txids.insert(txid).second) {
        m_total_size += vsize;
    }
}

void Cluster::RemoveTx(const uint256& txid, int64_t vsize)
{
    if (m_txids.erase(txid) > 0) {
        m_total_size -= vsize;
        if (m_total_size < 0) {
            m_total_size = 0;  // Safety check
        }
    }
}

void Cluster::Merge(Cluster& other)
{
    if (this == &other) {
        return;
    }

    for (const auto& txid : other.m_txids) {
        m_txids.insert(txid);
    }
    m_total_size += other.m_total_size;

    other.m_txids.clear();
    other.m_total_size = 0;
}

bool Cluster::IsOversized(const MemPoolLimits& limits) const
{
    return limits.ExceedsClusterLimits(
        static_cast<unsigned>(m_txids.size()),
        m_total_size);
}

std::vector<uint256> Cluster::GetTxsToTrim(
    const MemPoolLimits& limits,
    const std::unordered_map<uint256, const MempoolEntry*, ClusterUint256Hasher>& entries) const
{
    std::vector<uint256> result;

    // If not oversized, nothing to trim
    if (!IsOversized(limits)) {
        return result;
    }

    // Collect entries with their fee rates for sorting
    std::vector<std::pair<double, uint256>> fee_rate_txids;
    fee_rate_txids.reserve(m_txids.size());

    for (const auto& txid : m_txids) {
        auto it = entries.find(txid);
        if (it != entries.end() && it->second != nullptr) {
            fee_rate_txids.emplace_back(it->second->GetFeeRate(), txid);
        } else {
            // If entry not found, use zero fee rate (will be evicted first)
            fee_rate_txids.emplace_back(0.0, txid);
        }
    }

    // Sort by fee rate ascending (lowest first for eviction)
    std::sort(fee_rate_txids.begin(), fee_rate_txids.end(),
              [](const auto& a, const auto& b) {
                  if (a.first != b.first) {
                      return a.first < b.first;
                  }
                  return a.second < b.second;  // Tie-break by txid
              });

    // Calculate how many to remove to get within limits
    size_t current_count = m_txids.size();
    int64_t current_size = m_total_size;

    for (const auto& [fee_rate, txid] : fee_rate_txids) {
        // Check if we're within limits now
        if (!limits.ExceedsClusterLimits(static_cast<unsigned>(current_count), current_size)) {
            break;
        }

        result.push_back(txid);

        // Estimate size reduction (we don't have exact size here, use average)
        int64_t avg_size = current_count > 0 ? current_size / static_cast<int64_t>(current_count) : 0;
        current_count--;
        current_size -= avg_size;
    }

    return result;
}

void Cluster::Clear()
{
    m_txids.clear();
    m_total_size = 0;
}

// ============================================================================
// ClusterManager implementation
// ============================================================================

ClusterManager::ClusterManager() = default;
ClusterManager::~ClusterManager() = default;

Cluster* ClusterManager::CreateCluster()
{
    uint64_t id = m_next_cluster_id++;
    auto cluster = std::make_unique<Cluster>(id);
    Cluster* ptr = cluster.get();
    m_clusters[id] = std::move(cluster);
    return ptr;
}

Cluster* ClusterManager::AddTx(const uint256& txid, int64_t vsize,
                               const std::vector<uint256>& parents,
                               const std::vector<uint256>& children)
{
    // If already tracked, return existing cluster
    auto existing = m_tx_to_cluster.find(txid);
    if (existing != m_tx_to_cluster.end()) {
        auto cluster = GetClusterById(existing->second);
        if (cluster) {
            return cluster;
        }
    }

    // Find all clusters that need to be merged
    std::set<uint64_t> connected_clusters;

    for (const auto& parent : parents) {
        auto it = m_tx_to_cluster.find(parent);
        if (it != m_tx_to_cluster.end()) {
            connected_clusters.insert(it->second);
        }
    }

    for (const auto& child : children) {
        auto it = m_tx_to_cluster.find(child);
        if (it != m_tx_to_cluster.end()) {
            connected_clusters.insert(it->second);
        }
    }

    Cluster* target_cluster = nullptr;

    if (connected_clusters.empty()) {
        // No connections - create new cluster
        target_cluster = CreateCluster();
    } else if (connected_clusters.size() == 1) {
        // Single connected cluster - add to it
        target_cluster = GetClusterById(*connected_clusters.begin());
    } else {
        // Multiple clusters need to be merged
        auto it = connected_clusters.begin();
        target_cluster = GetClusterById(*it);
        ++it;

        while (it != connected_clusters.end()) {
            target_cluster = MergeClusters(target_cluster->GetId(), *it);
            ++it;
        }
    }

    if (target_cluster) {
        target_cluster->AddTx(txid, vsize);
        m_tx_to_cluster[txid] = target_cluster->GetId();
    }

    return target_cluster;
}

void ClusterManager::RemoveTx(const uint256& txid, int64_t vsize,
                              const std::vector<uint256>& parents,
                              const std::vector<uint256>& children)
{
    auto it = m_tx_to_cluster.find(txid);
    if (it == m_tx_to_cluster.end()) {
        return;
    }

    uint64_t cluster_id = it->second;
    Cluster* cluster = GetClusterById(cluster_id);
    if (!cluster) {
        m_tx_to_cluster.erase(it);
        return;
    }

    // Remove from cluster
    cluster->RemoveTx(txid, vsize);
    m_tx_to_cluster.erase(it);

    // If cluster is empty, remove it
    if (cluster->GetTxCount() == 0) {
        m_clusters.erase(cluster_id);
        return;
    }

    // Check if cluster needs to split
    // This happens if the removed tx was the only connection between parts
    if (!parents.empty() || !children.empty()) {
        // Build neighbor function from remaining cluster members
        auto get_neighbors = [this, &parents, &children](const uint256& tx) -> std::vector<uint256> {
            std::vector<uint256> neighbors;
            // We don't have direct access to the full graph here, so we use
            // the parent/child info passed in. In practice, the caller would
            // need to provide a full neighbor function for accurate splitting.
            return neighbors;
        };

        SplitClusterIfNeeded(cluster, txid, parents, children, get_neighbors);
    }
}

Cluster* ClusterManager::GetCluster(const uint256& txid)
{
    auto it = m_tx_to_cluster.find(txid);
    if (it == m_tx_to_cluster.end()) {
        return nullptr;
    }
    return GetClusterById(it->second);
}

const Cluster* ClusterManager::GetCluster(const uint256& txid) const
{
    auto it = m_tx_to_cluster.find(txid);
    if (it == m_tx_to_cluster.end()) {
        return nullptr;
    }
    return GetClusterById(it->second);
}

uint64_t ClusterManager::GetClusterId(const uint256& txid) const
{
    auto it = m_tx_to_cluster.find(txid);
    if (it == m_tx_to_cluster.end()) {
        return 0;
    }
    return it->second;
}

bool ClusterManager::WouldExceedLimits(const uint256& txid, int64_t vsize,
                                       const std::vector<uint256>& parents,
                                       const std::vector<uint256>& children,
                                       const MemPoolLimits& limits) const
{
    auto [count, size] = CalculateResultingCluster(txid, vsize, parents, children, *this);
    return limits.ExceedsClusterLimits(static_cast<unsigned>(count), size);
}

std::vector<uint64_t> ClusterManager::GetOversizedClusters(const MemPoolLimits& limits) const
{
    std::vector<uint64_t> result;
    for (const auto& [id, cluster] : m_clusters) {
        if (cluster && cluster->IsOversized(limits)) {
            result.push_back(id);
        }
    }
    return result;
}

Cluster* ClusterManager::GetClusterById(uint64_t cluster_id)
{
    auto it = m_clusters.find(cluster_id);
    if (it == m_clusters.end()) {
        return nullptr;
    }
    return it->second.get();
}

const Cluster* ClusterManager::GetClusterById(uint64_t cluster_id) const
{
    auto it = m_clusters.find(cluster_id);
    if (it == m_clusters.end()) {
        return nullptr;
    }
    return it->second.get();
}

void ClusterManager::Clear()
{
    m_clusters.clear();
    m_tx_to_cluster.clear();
    m_next_cluster_id = 1;
}

Cluster* ClusterManager::MergeClusters(uint64_t cluster1_id, uint64_t cluster2_id)
{
    if (cluster1_id == cluster2_id) {
        return GetClusterById(cluster1_id);
    }

    Cluster* cluster1 = GetClusterById(cluster1_id);
    Cluster* cluster2 = GetClusterById(cluster2_id);

    if (!cluster1 || !cluster2) {
        return cluster1 ? cluster1 : cluster2;
    }

    // Merge smaller into larger
    Cluster* keeper;
    Cluster* donor;
    if (cluster1->GetTxCount() >= cluster2->GetTxCount()) {
        keeper = cluster1;
        donor = cluster2;
    } else {
        keeper = cluster2;
        donor = cluster1;
    }

    // Update tx-to-cluster mapping for donor's transactions
    uint64_t keeper_id = keeper->GetId();
    for (const auto& txid : donor->GetTxIds()) {
        m_tx_to_cluster[txid] = keeper_id;
    }

    // Merge the clusters
    keeper->Merge(*donor);

    // Remove empty donor cluster
    m_clusters.erase(donor->GetId());

    return keeper;
}

void ClusterManager::SplitClusterIfNeeded(Cluster* cluster,
                                          const uint256& removed_txid,
                                          const std::vector<uint256>& parents,
                                          const std::vector<uint256>& children,
                                          std::function<std::vector<uint256>(const uint256&)> get_neighbors)
{
    // Simple implementation: For now, we don't split clusters after removal.
    // This is conservative - clusters may be larger than necessary until
    // all transactions are removed. A full implementation would use BFS
    // from each remaining connected component to determine if split occurred.
    //
    // The cost of this simplification is that clusters may remain larger than
    // necessary, but this is safe (overly restrictive, not permissive).
    //
    // TODO: Implement proper cluster splitting for optimal memory usage
}

void ClusterManager::Rebuild(const std::vector<uint256>& txids,
                             std::function<std::vector<uint256>(const uint256&)> get_parents,
                             std::function<int64_t(const uint256&)> get_vsize)
{
    Clear();

    // Use union-find to efficiently group connected transactions
    std::unordered_map<uint256, uint256, ClusterUint256Hasher> parent;
    std::unordered_map<uint256, int64_t, ClusterUint256Hasher> size_map;

    // Initialize each tx as its own parent
    for (const auto& txid : txids) {
        parent[txid] = txid;
        size_map[txid] = get_vsize(txid);
    }

    // Find with path compression
    std::function<uint256(const uint256&)> find = [&](const uint256& x) -> uint256 {
        if (parent[x] != x) {
            parent[x] = find(parent[x]);
        }
        return parent[x];
    };

    // Union
    auto unite = [&](const uint256& a, const uint256& b) {
        uint256 pa = find(a);
        uint256 pb = find(b);
        if (pa != pb) {
            parent[pa] = pb;
        }
    };

    // Connect related transactions
    for (const auto& txid : txids) {
        for (const auto& parent_txid : get_parents(txid)) {
            if (parent.count(parent_txid)) {
                unite(txid, parent_txid);
            }
        }
    }

    // Group by root
    std::unordered_map<uint256, std::vector<uint256>, ClusterUint256Hasher> groups;
    for (const auto& txid : txids) {
        groups[find(txid)].push_back(txid);
    }

    // Create clusters
    for (const auto& [root, members] : groups) {
        Cluster* cluster = CreateCluster();
        for (const auto& txid : members) {
            cluster->AddTx(txid, size_map[txid]);
            m_tx_to_cluster[txid] = cluster->GetId();
        }
    }
}

// ============================================================================
// Utility functions
// ============================================================================

std::pair<size_t, int64_t> CalculateResultingCluster(
    const uint256& txid, int64_t vsize,
    const std::vector<uint256>& parents,
    const std::vector<uint256>& children,
    const ClusterManager& manager)
{
    // Start with the new transaction
    size_t total_count = 1;
    int64_t total_size = vsize;

    // Find all unique clusters that would be merged
    std::set<uint64_t> connected_clusters;

    for (const auto& parent : parents) {
        uint64_t cluster_id = manager.GetClusterId(parent);
        if (cluster_id != 0) {
            connected_clusters.insert(cluster_id);
        }
    }

    for (const auto& child : children) {
        uint64_t cluster_id = manager.GetClusterId(child);
        if (cluster_id != 0) {
            connected_clusters.insert(cluster_id);
        }
    }

    // Sum up all connected clusters
    for (uint64_t cluster_id : connected_clusters) {
        const Cluster* cluster = manager.GetClusterById(cluster_id);
        if (cluster) {
            total_count += cluster->GetTxCount();
            total_size += cluster->GetTotalSize();
        }
    }

    return {total_count, total_size};
}

} // namespace mempool
