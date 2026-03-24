// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <sync/orphanpool.h>
#include <util/serialize.h>

#include <algorithm>

namespace blocksync {

bool OrphanPool::AddOrphan(const CBlock& block, uint64_t fromPeer)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    uint256 blockHash = block.GetHash();

    // Don't add if already exists
    if (m_orphans.count(blockHash)) {
        return false;
    }

    // SECURITY: Check block size to prevent memory exhaustion
    // Calculate serialized size of the block
    size_t blockSize = GetSerializeSize(block);
    if (blockSize > MAX_ORPHAN_BLOCK_SIZE) {
        // Block too large - reject silently to prevent DoS
        return false;
    }

    // Evict highest score orphan if at capacity
    if (m_orphans.size() >= MAX_ORPHAN_BLOCKS) {
        EvictHighestScore();
    }

    // Create orphan entry with cached size
    OrphanBlock orphan(block, fromPeer, blockSize);
    uint256 parentHash = orphan.parentHash;

    // Add to primary storage
    m_orphans.emplace(blockHash, std::move(orphan));

    // Add to parent index
    m_orphansByParent[parentHash].insert(blockHash);

    // Add to peer index
    auto& peerOrphans = m_orphansByPeer[fromPeer];
    peerOrphans.insert(blockHash);

    // Track memory usage
    TrackMemoryAdd(blockSize);

    // Check for high-orphan peer
    if (m_onHighOrphanPeer && peerOrphans.size() >= m_highOrphanPeerThreshold) {
        m_onHighOrphanPeer(fromPeer, peerOrphans.size());
    }

    return true;
}

std::vector<OrphanBlock> OrphanPool::GetOrphansForParent(const uint256& parentHash) const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    std::vector<OrphanBlock> result;

    auto it = m_orphansByParent.find(parentHash);
    if (it == m_orphansByParent.end()) {
        return result;
    }

    for (const uint256& orphanHash : it->second) {
        auto orphanIt = m_orphans.find(orphanHash);
        if (orphanIt != m_orphans.end()) {
            result.push_back(orphanIt->second);
        }
    }

    return result;
}

bool OrphanPool::RemoveOrphan(const uint256& blockHash)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_orphans.find(blockHash);
    if (it == m_orphans.end()) {
        return false;
    }

    const OrphanBlock& orphan = it->second;
    size_t orphanSize = orphan.blockSize;

    // Remove from all indices
    RemoveFromIndices(blockHash, orphan);

    // Track memory removal
    TrackMemoryRemove(orphanSize);

    // Remove from primary storage
    m_orphans.erase(it);

    return true;
}

void OrphanPool::RemoveFromIndices(const uint256& blockHash, const OrphanBlock& orphan)
{
    // Caller must hold m_mutex

    // Remove from parent index
    auto parentIt = m_orphansByParent.find(orphan.parentHash);
    if (parentIt != m_orphansByParent.end()) {
        parentIt->second.erase(blockHash);
        if (parentIt->second.empty()) {
            m_orphansByParent.erase(parentIt);
        }
    }

    // Remove from peer index
    auto peerIt = m_orphansByPeer.find(orphan.fromPeer);
    if (peerIt != m_orphansByPeer.end()) {
        peerIt->second.erase(blockHash);
        if (peerIt->second.empty()) {
            m_orphansByPeer.erase(peerIt);
        }
    }
}

size_t OrphanPool::RemoveOrphansForPeer(uint64_t peerId)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto peerIt = m_orphansByPeer.find(peerId);
    if (peerIt == m_orphansByPeer.end()) {
        return 0;
    }

    // Copy the set since we'll be modifying indices
    std::set<uint256> orphansToRemove = peerIt->second;
    size_t removed = 0;

    for (const uint256& blockHash : orphansToRemove) {
        auto orphanIt = m_orphans.find(blockHash);
        if (orphanIt == m_orphans.end()) {
            continue;
        }

        const OrphanBlock& orphan = orphanIt->second;
        size_t orphanSize = orphan.blockSize;

        // Remove from parent index only (peer index will be cleared below)
        auto parentIt = m_orphansByParent.find(orphan.parentHash);
        if (parentIt != m_orphansByParent.end()) {
            parentIt->second.erase(blockHash);
            if (parentIt->second.empty()) {
                m_orphansByParent.erase(parentIt);
            }
        }

        // Track memory removal
        TrackMemoryRemove(orphanSize);

        // Remove from primary storage
        m_orphans.erase(orphanIt);
        ++removed;
    }

    // Remove the peer entry (clears all hashes for this peer)
    m_orphansByPeer.erase(peerIt);

    return removed;
}

size_t OrphanPool::ExpireOldOrphans()
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto now = std::chrono::steady_clock::now();
    std::vector<uint256> toRemove;

    // Find expired orphans
    for (const auto& [hash, orphan] : m_orphans) {
        if (now - orphan.timeReceived > MAX_ORPHAN_AGE) {
            toRemove.push_back(hash);
        }
    }

    // Remove expired orphans
    for (const uint256& blockHash : toRemove) {
        auto orphanIt = m_orphans.find(blockHash);
        if (orphanIt == m_orphans.end()) {
            continue;
        }

        const OrphanBlock& orphan = orphanIt->second;
        size_t orphanSize = orphan.blockSize;

        // Remove from all indices
        RemoveFromIndices(blockHash, orphan);

        // Track memory removal
        TrackMemoryRemove(orphanSize);

        // Remove from primary storage
        m_orphans.erase(orphanIt);
    }

    return toRemove.size();
}

size_t OrphanPool::Size() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_orphans.size();
}

bool OrphanPool::Contains(const uint256& blockHash) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_orphans.count(blockHash) > 0;
}

std::optional<OrphanBlock> OrphanPool::GetOrphan(const uint256& blockHash) const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_orphans.find(blockHash);
    if (it == m_orphans.end()) {
        return std::nullopt;
    }

    return it->second;
}

void OrphanPool::Clear()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_orphans.clear();
    m_orphansByParent.clear();
    m_orphansByPeer.clear();
    m_totalMemoryUsage = 0;
    // Note: Do not reset peak memory usage here
}

double OrphanPool::CalculateEvictionScore(const OrphanBlock& orphan) const
{
    // Caller must hold m_mutex

    auto now = std::chrono::steady_clock::now();
    auto ageDuration = now - orphan.timeReceived;
    double ageSeconds = std::chrono::duration<double>(ageDuration).count();

    // Size in KB for normalization
    double sizeKb = static_cast<double>(orphan.blockSize) / 1024.0;

    // Combined score: older and larger blocks get higher scores (more likely to evict)
    return (ageSeconds * EVICTION_AGE_WEIGHT) + (sizeKb * EVICTION_SIZE_WEIGHT);
}

void OrphanPool::EvictHighestScore()
{
    // Caller must hold m_mutex

    if (m_orphans.empty()) {
        return;
    }

    // Find the orphan with highest eviction score
    auto highest = m_orphans.begin();
    double highestScore = CalculateEvictionScore(highest->second);

    for (auto it = m_orphans.begin(); it != m_orphans.end(); ++it) {
        double score = CalculateEvictionScore(it->second);
        if (score > highestScore) {
            highest = it;
            highestScore = score;
        }
    }

    uint256 blockHash = highest->first;
    const OrphanBlock& orphan = highest->second;
    size_t orphanSize = orphan.blockSize;

    // Remove from all indices
    RemoveFromIndices(blockHash, orphan);

    // Track memory removal
    TrackMemoryRemove(orphanSize);

    // Remove from primary storage
    m_orphans.erase(highest);
}

void OrphanPool::TrackMemoryAdd(size_t size)
{
    // Caller must hold m_mutex
    m_totalMemoryUsage += size;
    if (m_totalMemoryUsage > m_peakMemoryUsage) {
        m_peakMemoryUsage = m_totalMemoryUsage;
    }
}

void OrphanPool::TrackMemoryRemove(size_t size)
{
    // Caller must hold m_mutex
    if (size <= m_totalMemoryUsage) {
        m_totalMemoryUsage -= size;
    } else {
        m_totalMemoryUsage = 0;
    }
}

// ============================================================================
// Expiration and callbacks
// ============================================================================

void OrphanPool::SetExpirationInterval(std::chrono::seconds interval)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_expirationInterval = interval;
}

std::chrono::seconds OrphanPool::GetExpirationInterval() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_expirationInterval;
}

void OrphanPool::SetOnExpiredOrphan(OnExpiredOrphanCallback callback)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_onExpiredOrphan = std::move(callback);
}

void OrphanPool::SetOnHighOrphanPeer(OnHighOrphanPeerCallback callback, size_t threshold)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_onHighOrphanPeer = std::move(callback);
    m_highOrphanPeerThreshold = threshold;
}

size_t OrphanPool::CheckExpiration()
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto now = std::chrono::steady_clock::now();
    std::vector<std::tuple<uint256, uint64_t, int64_t>> expiredInfo;

    // Find expired orphans and collect info for callbacks
    for (const auto& [hash, orphan] : m_orphans) {
        auto age = now - orphan.timeReceived;
        if (age > MAX_ORPHAN_AGE) {
            int64_t ageSeconds = std::chrono::duration_cast<std::chrono::seconds>(age).count();
            expiredInfo.emplace_back(hash, orphan.fromPeer, ageSeconds);
        }
    }

    // Remove expired orphans and call callbacks
    for (const auto& [blockHash, peerId, ageSeconds] : expiredInfo) {
        auto orphanIt = m_orphans.find(blockHash);
        if (orphanIt == m_orphans.end()) {
            continue;
        }

        const OrphanBlock& orphan = orphanIt->second;
        size_t orphanSize = orphan.blockSize;

        // Remove from all indices
        RemoveFromIndices(blockHash, orphan);

        // Track memory removal
        TrackMemoryRemove(orphanSize);

        // Remove from primary storage
        m_orphans.erase(orphanIt);

        // Call expiration callback (outside of critical section ideally, but
        // for simplicity we call it here - callbacks should be fast)
        if (m_onExpiredOrphan) {
            m_onExpiredOrphan(blockHash, peerId, ageSeconds);
        }
    }

    return expiredInfo.size();
}

// ============================================================================
// Orphan chain tracking
// ============================================================================

size_t OrphanPool::GetOrphanChainLength(const uint256& parentHash) const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_orphansByParent.find(parentHash);
    if (it == m_orphansByParent.end()) {
        return 0;
    }

    return it->second.size();
}

std::vector<std::pair<uint256, size_t>> OrphanPool::GetParentsByChainLength(size_t maxParents) const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    std::vector<std::pair<uint256, size_t>> result;
    result.reserve(m_orphansByParent.size());

    for (const auto& [parentHash, orphanSet] : m_orphansByParent) {
        result.emplace_back(parentHash, orphanSet.size());
    }

    // Sort by chain length (descending)
    std::sort(result.begin(), result.end(),
        [](const auto& a, const auto& b) { return a.second > b.second; });

    // Limit results if requested
    if (maxParents > 0 && result.size() > maxParents) {
        result.resize(maxParents);
    }

    return result;
}

// ============================================================================
// Memory statistics
// ============================================================================

size_t OrphanPool::GetMemoryUsage() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_totalMemoryUsage;
}

OrphanPoolStats OrphanPool::GetOrphanStats() const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    OrphanPoolStats stats;
    stats.count = m_orphans.size();
    stats.totalMemoryUsage = m_totalMemoryUsage;
    stats.peakMemoryUsage = m_peakMemoryUsage;
    stats.uniqueParents = m_orphansByParent.size();
    stats.uniquePeers = m_orphansByPeer.size();

    // Find longest chain
    stats.longestChain = 0;
    for (const auto& [parentHash, orphanSet] : m_orphansByParent) {
        if (orphanSet.size() > stats.longestChain) {
            stats.longestChain = orphanSet.size();
        }
    }

    // Find peer with most orphans
    stats.highestOrphanPeer = 0;
    stats.highestOrphanCount = 0;
    for (const auto& [peerId, orphanSet] : m_orphansByPeer) {
        if (orphanSet.size() > stats.highestOrphanCount) {
            stats.highestOrphanPeer = peerId;
            stats.highestOrphanCount = orphanSet.size();
        }
    }

    return stats;
}

void OrphanPool::ResetPeakMemoryUsage()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_peakMemoryUsage = m_totalMemoryUsage;
}

// ============================================================================
// Peer reputation integration
// ============================================================================

size_t OrphanPool::GetOrphanCountByPeer(uint64_t peerId) const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_orphansByPeer.find(peerId);
    if (it == m_orphansByPeer.end()) {
        return 0;
    }

    return it->second.size();
}

std::map<uint64_t, size_t> OrphanPool::GetOrphanCountsByPeer() const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    std::map<uint64_t, size_t> result;
    for (const auto& [peerId, orphanSet] : m_orphansByPeer) {
        result[peerId] = orphanSet.size();
    }

    return result;
}

} // namespace blocksync
