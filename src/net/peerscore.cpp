// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <net/peerscore.h>

#include <algorithm>
#include <chrono>

namespace net {

std::string ScoreCategoryToString(ScoreCategory category) {
    switch (category) {
        case ScoreCategory::BLOCK_VALID: return "block-valid";
        case ScoreCategory::TX_VALID: return "tx-valid";
        case ScoreCategory::HEADERS_VALID: return "headers-valid";
        case ScoreCategory::FAST_RESPONSE: return "fast-response";
        case ScoreCategory::INVALID_BLOCK: return "invalid-block";
        case ScoreCategory::INVALID_TX: return "invalid-tx";
        case ScoreCategory::SLOW_RESPONSE: return "slow-response";
        case ScoreCategory::PROTOCOL_VIOLATION: return "protocol-violation";
        case ScoreCategory::DOS_ATTEMPT: return "dos-attempt";
        default: return "unknown";
    }
}

CategoryScore GetCategoryScore(ScoreCategory category) {
    switch (category) {
        // Positive behaviors
        case ScoreCategory::BLOCK_VALID:
            return {+5, false};
        case ScoreCategory::TX_VALID:
            return {+1, false};
        case ScoreCategory::HEADERS_VALID:
            return {+2, false};
        case ScoreCategory::FAST_RESPONSE:
            return {+1, false};

        // Negative behaviors
        case ScoreCategory::INVALID_BLOCK:
            return {-20, false};
        case ScoreCategory::INVALID_TX:
            return {-5, false};
        case ScoreCategory::SLOW_RESPONSE:
            return {-2, false};
        case ScoreCategory::PROTOCOL_VIOLATION:
            return {-10, false};
        case ScoreCategory::DOS_ATTEMPT:
            return {-50, true};  // Auto-ban

        default:
            return {0, false};
    }
}

// ============================================================================
// PeerScoreEntry
// ============================================================================

PeerScoreEntry::PeerScoreEntry() {
    int64_t now = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()
    ).count();
    createTime = now;
    lastUpdateTime = now;
    lastDecayTime = now;
}

PeerScoreEntry::PeerScoreEntry(int64_t now)
    : lastUpdateTime{now}, lastDecayTime{now}, createTime{now}
{
}

// ============================================================================
// PeerScoring
// ============================================================================

void PeerScoring::AddPeer(PeerId peer) {
    std::lock_guard<std::mutex> lock(m_mutex);

    // Only add if not already tracked
    if (m_scores.find(peer) == m_scores.end()) {
        m_scores[peer] = PeerScoreEntry();
    }
}

void PeerScoring::RemovePeer(PeerId peer) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_scores.erase(peer);
}

bool PeerScoring::HasPeer(PeerId peer) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_scores.find(peer) != m_scores.end();
}

void PeerScoring::RecordSuccess(PeerId peer, ScoreCategory category) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_scores.find(peer);
    if (it == m_scores.end()) {
        // Auto-add peer if not tracked
        m_scores[peer] = PeerScoreEntry();
        it = m_scores.find(peer);
    }

    CategoryScore cs = GetCategoryScore(category);
    if (cs.delta > 0) {
        ApplyScoreDelta(it->second, cs.delta);
        it->second.successCount++;
    }
}

void PeerScoring::RecordFailure(PeerId peer, ScoreCategory category, int penalty) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_scores.find(peer);
    if (it == m_scores.end()) {
        // Auto-add peer if not tracked
        m_scores[peer] = PeerScoreEntry();
        it = m_scores.find(peer);
    }

    CategoryScore cs = GetCategoryScore(category);

    // Use custom penalty if provided, otherwise use category default
    int delta = (penalty != 0) ? -std::abs(penalty) : cs.delta;

    ApplyScoreDelta(it->second, delta);
    it->second.failureCount++;

    // DOS_ATTEMPT triggers immediate ban-level score
    if (cs.autoBan) {
        it->second.score = BAN_THRESHOLD;
    }
}

int PeerScoring::GetScore(PeerId peer) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_scores.find(peer);
    if (it != m_scores.end()) {
        return it->second.score;
    }
    return DEFAULT_PEER_SCORE;
}

bool PeerScoring::GetScoreEntry(PeerId peer, PeerScoreEntry& entry) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_scores.find(peer);
    if (it != m_scores.end()) {
        entry = it->second;
        return true;
    }
    return false;
}

bool PeerScoring::ShouldDisconnect(PeerId peer) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_scores.find(peer);
    if (it != m_scores.end()) {
        return it->second.score < DISCONNECT_THRESHOLD;
    }
    return false;
}

bool PeerScoring::ShouldBan(PeerId peer) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_scores.find(peer);
    if (it != m_scores.end()) {
        return it->second.score <= BAN_THRESHOLD;
    }
    return false;
}

std::vector<PeerId> PeerScoring::GetBestPeers(size_t count) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    // Collect all peers with scores
    std::vector<std::pair<PeerId, int>> peers;
    peers.reserve(m_scores.size());

    for (const auto& [id, entry] : m_scores) {
        peers.emplace_back(id, entry.score);
    }

    // Sort by score descending
    std::sort(peers.begin(), peers.end(),
              [](const auto& a, const auto& b) { return a.second > b.second; });

    // Take top N
    std::vector<PeerId> result;
    size_t n = std::min(count, peers.size());
    result.reserve(n);

    for (size_t i = 0; i < n; ++i) {
        result.push_back(peers[i].first);
    }

    return result;
}

std::vector<PeerId> PeerScoring::GetWorstPeers(size_t count) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    // Collect all peers with scores
    std::vector<std::pair<PeerId, int>> peers;
    peers.reserve(m_scores.size());

    for (const auto& [id, entry] : m_scores) {
        peers.emplace_back(id, entry.score);
    }

    // Sort by score ascending
    std::sort(peers.begin(), peers.end(),
              [](const auto& a, const auto& b) { return a.second < b.second; });

    // Take bottom N
    std::vector<PeerId> result;
    size_t n = std::min(count, peers.size());
    result.reserve(n);

    for (size_t i = 0; i < n; ++i) {
        result.push_back(peers[i].first);
    }

    return result;
}

void PeerScoring::DecayScores() {
    std::lock_guard<std::mutex> lock(m_mutex);

    int64_t now = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()
    ).count();

    for (auto& [id, entry] : m_scores) {
        ApplyDecay(entry, now);
    }
}

std::vector<PeerId> PeerScoring::GetTrackedPeers() const {
    std::lock_guard<std::mutex> lock(m_mutex);

    std::vector<PeerId> result;
    result.reserve(m_scores.size());

    for (const auto& [id, entry] : m_scores) {
        result.push_back(id);
    }

    return result;
}

size_t PeerScoring::Size() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_scores.size();
}

void PeerScoring::Clear() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_scores.clear();
}

void PeerScoring::ApplyScoreDelta(PeerScoreEntry& entry, int delta) {
    int64_t now = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()
    ).count();

    entry.score += delta;
    entry.lastUpdateTime = now;

    // Clamp to valid range
    if (entry.score > MAX_PEER_SCORE) {
        entry.score = MAX_PEER_SCORE;
    }
    if (entry.score < MIN_PEER_SCORE) {
        entry.score = MIN_PEER_SCORE;
    }
}

void PeerScoring::ApplyDecay(PeerScoreEntry& entry, int64_t now) {
    // Calculate number of decay intervals since last decay
    int64_t elapsed = now - entry.lastDecayTime;
    if (elapsed < SCORE_DECAY_INTERVAL_SECS) {
        return;
    }

    int intervals = static_cast<int>(elapsed / SCORE_DECAY_INTERVAL_SECS);
    entry.lastDecayTime = now;

    // Decay toward DEFAULT_PEER_SCORE
    for (int i = 0; i < intervals; ++i) {
        if (entry.score > DEFAULT_PEER_SCORE) {
            entry.score -= SCORE_DECAY_AMOUNT;
            if (entry.score < DEFAULT_PEER_SCORE) {
                entry.score = DEFAULT_PEER_SCORE;
            }
        } else if (entry.score < DEFAULT_PEER_SCORE) {
            entry.score += SCORE_DECAY_AMOUNT;
            if (entry.score > DEFAULT_PEER_SCORE) {
                entry.score = DEFAULT_PEER_SCORE;
            }
        }
    }
}

} // namespace net
