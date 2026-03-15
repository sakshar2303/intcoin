// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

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

    // Evict oldest if at capacity
    if (m_orphans.size() >= MAX_ORPHAN_BLOCKS) {
        EvictOldest();
    }

    // Create orphan entry
    OrphanBlock orphan(block, fromPeer);
    uint256 parentHash = orphan.parentHash;

    // Add to primary storage
    m_orphans.emplace(blockHash, std::move(orphan));

    // Add to parent index
    m_orphansByParent[parentHash].insert(blockHash);

    // Add to peer index
    m_orphansByPeer[fromPeer].insert(blockHash);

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

    // Remove from primary storage
    m_orphans.erase(it);

    return true;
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

        // Remove from parent index
        auto parentIt = m_orphansByParent.find(orphan.parentHash);
        if (parentIt != m_orphansByParent.end()) {
            parentIt->second.erase(blockHash);
            if (parentIt->second.empty()) {
                m_orphansByParent.erase(parentIt);
            }
        }

        // Remove from primary storage
        m_orphans.erase(orphanIt);
        ++removed;
    }

    // Remove the peer entry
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
}

void OrphanPool::EvictOldest()
{
    // Caller must hold m_mutex

    if (m_orphans.empty()) {
        return;
    }

    // Find the oldest orphan
    auto oldest = m_orphans.begin();
    for (auto it = m_orphans.begin(); it != m_orphans.end(); ++it) {
        if (it->second.timeReceived < oldest->second.timeReceived) {
            oldest = it;
        }
    }

    uint256 blockHash = oldest->first;
    const OrphanBlock& orphan = oldest->second;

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

    // Remove from primary storage
    m_orphans.erase(oldest);
}

} // namespace blocksync
