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
    // Use simple removal without accurate splitting
    // For accurate cluster splitting, use RemoveTxWithNeighbors
    auto get_neighbors = [](const uint256&) -> std::vector<uint256> {
        return {};
    };
    auto get_vsize = [](const uint256&) -> int64_t {
        return 0;
    };
    RemoveTxWithNeighbors(txid, vsize, parents, children, get_neighbors, get_vsize);
}

void ClusterManager::RemoveTxWithNeighbors(const uint256& txid, int64_t vsize,
                                            const std::vector<uint256>& parents,
                                            const std::vector<uint256>& children,
                                            std::function<std::vector<uint256>(const uint256&)> get_neighbors,
                                            std::function<int64_t(const uint256&)> get_vsize)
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
        SplitClusterIfNeeded(cluster, txid, parents, children, get_neighbors);

        // Recalculate sizes for split clusters using get_vsize callback
        // Only do this if we actually have vsize info
        if (get_vsize) {
            RecalculateClusterSizes(cluster, get_vsize);
        }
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
    // If the cluster has 0 or 1 transactions, no split is possible
    if (!cluster || cluster->GetTxCount() <= 1) {
        return;
    }

    // Collect potential split points: the removed transaction's neighbors
    // that are still in the cluster
    std::vector<uint256> split_candidates;
    for (const auto& parent : parents) {
        if (cluster->Contains(parent)) {
            split_candidates.push_back(parent);
        }
    }
    for (const auto& child : children) {
        if (cluster->Contains(child)) {
            split_candidates.push_back(child);
        }
    }

    // If no split candidates (removed tx had no connections in cluster), nothing to do
    if (split_candidates.empty()) {
        return;
    }

    // Use BFS to find connected components starting from each split candidate
    // that hasn't been visited yet
    std::unordered_set<uint256, ClusterUint256Hasher> visited;
    std::vector<std::vector<uint256>> components;

    for (const auto& start_txid : split_candidates) {
        if (visited.count(start_txid)) {
            continue;
        }

        // BFS to find all reachable transactions from start_txid
        std::vector<uint256> component;
        std::queue<uint256> bfs_queue;
        bfs_queue.push(start_txid);
        visited.insert(start_txid);

        while (!bfs_queue.empty()) {
            uint256 current = bfs_queue.front();
            bfs_queue.pop();
            component.push_back(current);

            // Get neighbors and explore unvisited ones in the same cluster
            for (const auto& neighbor : get_neighbors(current)) {
                if (!visited.count(neighbor) && cluster->Contains(neighbor)) {
                    visited.insert(neighbor);
                    bfs_queue.push(neighbor);
                }
            }
        }

        if (!component.empty()) {
            components.push_back(std::move(component));
        }
    }

    // Also need to find any cluster members not reachable from split candidates
    // (this handles the case where there are isolated subgraphs)
    for (const auto& txid : cluster->GetTxIds()) {
        if (!visited.count(txid)) {
            std::vector<uint256> component;
            std::queue<uint256> bfs_queue;
            bfs_queue.push(txid);
            visited.insert(txid);

            while (!bfs_queue.empty()) {
                uint256 current = bfs_queue.front();
                bfs_queue.pop();
                component.push_back(current);

                for (const auto& neighbor : get_neighbors(current)) {
                    if (!visited.count(neighbor) && cluster->Contains(neighbor)) {
                        visited.insert(neighbor);
                        bfs_queue.push(neighbor);
                    }
                }
            }

            if (!component.empty()) {
                components.push_back(std::move(component));
            }
        }
    }

    // If only one component, no split occurred
    if (components.size() <= 1) {
        return;
    }

    // Find the largest component (keep it in the original cluster)
    size_t largest_idx = 0;
    size_t largest_size = 0;
    for (size_t i = 0; i < components.size(); ++i) {
        if (components[i].size() > largest_size) {
            largest_size = components[i].size();
            largest_idx = i;
        }
    }

    // Move smaller components to new clusters
    [[maybe_unused]] uint64_t original_cluster_id = cluster->GetId();
    for (size_t i = 0; i < components.size(); ++i) {
        if (i == largest_idx) {
            continue;  // Keep largest in original cluster
        }

        // Create new cluster for this component
        Cluster* new_cluster = CreateCluster();

        // Move transactions to new cluster
        for (const auto& txid : components[i]) {
            // We don't have vsize here, so we need to handle this carefully
            // The cluster's total size tracking won't be perfectly accurate
            // without vsize info, but the tx count will be correct.
            // In practice, this method should be called with vsize available
            // through a callback or by recomputing from entries.
            cluster->RemoveTx(txid, 0);  // Size will be recalculated after split
            new_cluster->AddTx(txid, 0);
            m_tx_to_cluster[txid] = new_cluster->GetId();
        }
    }
}

void ClusterManager::RecalculateClusterSizes(Cluster* cluster,
                                              std::function<int64_t(const uint256&)> get_vsize)
{
    if (!cluster || !get_vsize) {
        return;
    }

    // Recalculate for all clusters that may have been affected
    // (the original cluster and any newly created ones)
    for (auto& [id, clust] : m_clusters) {
        if (clust) {
            // Reset total size and recalculate
            int64_t new_total_size = 0;
            for (const auto& txid : clust->GetTxIds()) {
                int64_t vsize = get_vsize(txid);
                new_total_size += vsize;
            }
            // Update the cluster's internal size tracking
            // We need to adjust by removing all with zero and re-adding with correct sizes
            auto txids_copy = clust->GetTxIds();  // Copy since we modify
            clust->Clear();
            for (const auto& txid : txids_copy) {
                clust->AddTx(txid, get_vsize(txid));
            }
        }
    }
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
