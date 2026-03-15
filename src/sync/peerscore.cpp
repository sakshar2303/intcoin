// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <sync/peerscore.h>

#include <algorithm>

namespace blocksync {

PeerSyncScorer::PeerSyncScorer() = default;

void PeerSyncScorer::RegisterPeer(uint64_t peerId) {
    std::lock_guard<std::mutex> lock(m_mutex);

    PeerSyncMetrics metrics;
    metrics.peerId = peerId;
    metrics.connectTime = std::chrono::steady_clock::now();
    metrics.lastActivity = metrics.connectTime;
    metrics.score = BASE_SCORE;
    m_metrics[peerId] = metrics;

    PeerAnnouncementState ann;
    ann.peerId = peerId;
    ann.preferredMode = AnnouncementMode::HEADERS;
    m_announcements[peerId] = ann;
}

void PeerSyncScorer::UnregisterPeer(uint64_t peerId) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_metrics.erase(peerId);
    m_announcements.erase(peerId);
}

void PeerSyncScorer::RecordHeadersReceived(uint64_t peerId, size_t count,
                                            std::chrono::microseconds latency,
                                            bool valid) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_metrics.find(peerId);
    if (it == m_metrics.end()) return;

    auto& m = it->second;
    m.headersReceived += count;
    m.lastActivity = std::chrono::steady_clock::now();

    if (!valid) {
        m.invalidHeaders++;
    }

    // Update average latency (exponential moving average)
    if (m.headerLatency.count() == 0) {
        m.headerLatency = latency;
    } else {
        m.headerLatency = std::chrono::microseconds(
            (m.headerLatency.count() * 7 + latency.count()) / 8
        );
    }

    m.score = CalculateScore(m);
}

void PeerSyncScorer::RecordBlockReceived(uint64_t peerId, size_t bytes,
                                          std::chrono::microseconds latency,
                                          bool valid) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_metrics.find(peerId);
    if (it == m_metrics.end()) return;

    auto& m = it->second;
    m.blocksReceived++;
    m.bytesReceived += bytes;
    m.lastActivity = std::chrono::steady_clock::now();

    if (!valid) {
        m.invalidBlocks++;
    }

    // Update average latency
    if (m.blockLatency.count() == 0) {
        m.blockLatency = latency;
    } else {
        m.blockLatency = std::chrono::microseconds(
            (m.blockLatency.count() * 7 + latency.count()) / 8
        );
    }

    m.score = CalculateScore(m);
}

void PeerSyncScorer::RecordCompactBlockReceived(uint64_t peerId, bool reconstructed) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_metrics.find(peerId);
    if (it == m_metrics.end()) return;

    auto& m = it->second;
    m.compactBlocksReceived++;
    m.lastActivity = std::chrono::steady_clock::now();

    if (reconstructed) {
        m.compactBlocksReconstructed++;
    } else {
        m.compactBlocksMissing++;
    }

    m.score = CalculateScore(m);
}

void PeerSyncScorer::RecordStall(uint64_t peerId) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_metrics.find(peerId);
    if (it == m_metrics.end()) return;

    it->second.stalledRequests++;
    it->second.score = CalculateScore(it->second);
}

void PeerSyncScorer::RecordActivity(uint64_t peerId) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_metrics.find(peerId);
    if (it != m_metrics.end()) {
        it->second.lastActivity = std::chrono::steady_clock::now();
    }
}

void PeerSyncScorer::SetSupportsCompactBlocks(uint64_t peerId, bool supports) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_metrics.find(peerId);
    if (it != m_metrics.end()) {
        it->second.supportsCompactBlocks = supports;
        it->second.score = CalculateScore(it->second);
    }
}

std::optional<PeerSyncMetrics> PeerSyncScorer::GetMetrics(uint64_t peerId) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_metrics.find(peerId);
    if (it != m_metrics.end()) {
        return it->second;
    }
    return std::nullopt;
}

int PeerSyncScorer::GetScore(uint64_t peerId) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_metrics.find(peerId);
    if (it != m_metrics.end()) {
        return it->second.score;
    }
    return 0;
}

std::vector<uint64_t> PeerSyncScorer::GetBestHeaderPeers(size_t count) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    std::vector<std::pair<int, uint64_t>> scored;
    scored.reserve(m_metrics.size());

    for (const auto& [id, m] : m_metrics) {
        // Header-specific scoring emphasizes low latency and few invalid headers
        int headerScore = m.score;
        if (m.headersReceived > 0) {
            double validRatio = 1.0 - (static_cast<double>(m.invalidHeaders) / m.headersReceived);
            headerScore = static_cast<int>(headerScore * validRatio);
        }
        scored.emplace_back(headerScore, id);
    }

    std::sort(scored.begin(), scored.end(), std::greater<>());

    std::vector<uint64_t> result;
    result.reserve(std::min(count, scored.size()));
    for (size_t i = 0; i < count && i < scored.size(); ++i) {
        result.push_back(scored[i].second);
    }

    return result;
}

std::vector<uint64_t> PeerSyncScorer::GetBestBlockPeers(size_t count) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    std::vector<std::pair<int, uint64_t>> scored;
    scored.reserve(m_metrics.size());

    for (const auto& [id, m] : m_metrics) {
        // Block-specific scoring emphasizes bandwidth and reliability
        int blockScore = m.score;

        // Bonus for high bandwidth (bytes per block)
        if (m.blocksReceived > 0) {
            uint64_t avgBytes = m.bytesReceived / m.blocksReceived;
            if (avgBytes > 500000) {  // > 500KB average
                blockScore += 25;  // Large blocks = high bandwidth
            }
        }

        scored.emplace_back(blockScore, id);
    }

    std::sort(scored.begin(), scored.end(), std::greater<>());

    std::vector<uint64_t> result;
    result.reserve(std::min(count, scored.size()));
    for (size_t i = 0; i < count && i < scored.size(); ++i) {
        result.push_back(scored[i].second);
    }

    return result;
}

std::optional<uint64_t> PeerSyncScorer::GetBestCompactBlockPeer() const {
    std::lock_guard<std::mutex> lock(m_mutex);

    uint64_t bestId = 0;
    int bestScore = -1;

    for (const auto& [id, m] : m_metrics) {
        if (!m.supportsCompactBlocks) continue;

        int score = m.score;

        // Bonus for successful reconstructions
        if (m.compactBlocksReceived > 0) {
            double successRatio = static_cast<double>(m.compactBlocksReconstructed) /
                                  m.compactBlocksReceived;
            score += static_cast<int>(successRatio * 100);
        }

        if (score > bestScore) {
            bestScore = score;
            bestId = id;
        }
    }

    if (bestId != 0) {
        return bestId;
    }
    return std::nullopt;
}

void PeerSyncScorer::UpdateScores() {
    std::lock_guard<std::mutex> lock(m_mutex);

    for (auto& [id, m] : m_metrics) {
        m.score = CalculateScore(m);
    }
}

int PeerSyncScorer::CalculateScore(const PeerSyncMetrics& m) const {
    int score = BASE_SCORE;

    // Latency penalty (average of header and block latency)
    auto avgLatency = (m.headerLatency + m.blockLatency) / 2;
    int latencyMs = static_cast<int>(avgLatency.count() / 1000);
    score -= std::min(latencyMs * LATENCY_PENALTY_PER_MS / 10, 200);

    // Invalid data penalties
    score -= static_cast<int>(m.invalidHeaders) * INVALID_HEADER_PENALTY;
    score -= static_cast<int>(m.invalidBlocks) * INVALID_BLOCK_PENALTY;

    // Stall penalty
    score -= static_cast<int>(m.stalledRequests) * STALL_PENALTY;

    // Compact block bonus
    if (m.supportsCompactBlocks) {
        score += COMPACT_BLOCK_BONUS;
    }

    // Clamp to valid range
    return std::clamp(score, 0, 1000);
}

// Announcement mode management

void PeerSyncScorer::SetAnnouncementMode(uint64_t peerId, AnnouncementMode mode) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_announcements.find(peerId);
    if (it != m_announcements.end()) {
        it->second.preferredMode = mode;
    }
}

std::optional<PeerAnnouncementState> PeerSyncScorer::GetAnnouncementState(uint64_t peerId) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_announcements.find(peerId);
    if (it != m_announcements.end()) {
        return it->second;
    }
    return std::nullopt;
}

void PeerSyncScorer::RecordSendHeadersSent(uint64_t peerId) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_announcements.find(peerId);
    if (it != m_announcements.end()) {
        it->second.sentSendHeaders = true;
    }
}

void PeerSyncScorer::RecordPeerPrefersHeaders(uint64_t peerId) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_announcements.find(peerId);
    if (it != m_announcements.end()) {
        it->second.peerPreferHeaders = true;
        it->second.preferredMode = AnnouncementMode::HEADERS;
    }

    auto mit = m_metrics.find(peerId);
    if (mit != m_metrics.end()) {
        mit->second.prefersHeaders = true;
    }
}

void PeerSyncScorer::SetHighBandwidthMode(uint64_t peerId, bool enabled) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_announcements.find(peerId);
    if (it != m_announcements.end()) {
        it->second.isHighBandwidth = enabled;
    }
}

AnnouncementMode PeerSyncScorer::GetAnnouncementMode(uint64_t peerId) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_announcements.find(peerId);
    if (it != m_announcements.end()) {
        return it->second.preferredMode;
    }
    return AnnouncementMode::HEADERS;  // Default to headers
}

std::vector<uint64_t> PeerSyncScorer::GetHeaderAnnouncementPeers() const {
    std::lock_guard<std::mutex> lock(m_mutex);

    std::vector<uint64_t> result;
    for (const auto& [id, ann] : m_announcements) {
        if (ann.peerPreferHeaders || ann.preferredMode == AnnouncementMode::HEADERS) {
            result.push_back(id);
        }
    }
    return result;
}

std::vector<uint64_t> PeerSyncScorer::GetHighBandwidthPeers() const {
    std::lock_guard<std::mutex> lock(m_mutex);

    std::vector<uint64_t> result;
    for (const auto& [id, ann] : m_announcements) {
        if (ann.isHighBandwidth) {
            result.push_back(id);
        }
    }
    return result;
}

} // namespace blocksync
