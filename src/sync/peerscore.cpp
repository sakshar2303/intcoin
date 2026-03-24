// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <sync/peerscore.h>

#include <algorithm>
#include <fstream>
#include <sstream>

namespace blocksync {

PeerSyncScorer::PeerSyncScorer() {
    // Initialize default weights
    m_weights.latencyPenaltyPerMs = LATENCY_PENALTY_PER_MS;
    m_weights.invalidHeaderPenalty = INVALID_HEADER_PENALTY;
    m_weights.invalidBlockPenalty = INVALID_BLOCK_PENALTY;
    m_weights.stallPenalty = STALL_PENALTY;
    m_weights.compactBlockBonus = COMPACT_BLOCK_BONUS;
    m_weights.highBandwidthBonus = HIGH_BANDWIDTH_BONUS;
    m_weights.asnDiversityBonus = DEFAULT_ASN_DIVERSITY_BONUS;
    m_weights.competitivenessBonus = DEFAULT_COMPETITIVENESS_BONUS;
}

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

    // Track in ASN map if ASN is known
    if (metrics.asn != 0) {
        m_asnPeers[metrics.asn].insert(peerId);
    }
}

void PeerSyncScorer::UnregisterPeer(uint64_t peerId) {
    std::lock_guard<std::mutex> lock(m_mutex);

    // Remove from ASN tracking
    auto it = m_metrics.find(peerId);
    if (it != m_metrics.end() && it->second.asn != 0) {
        auto asnIt = m_asnPeers.find(it->second.asn);
        if (asnIt != m_asnPeers.end()) {
            asnIt->second.erase(peerId);
            if (asnIt->second.empty()) {
                m_asnPeers.erase(asnIt);
            }
        }
    }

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
    score -= std::min(latencyMs * m_weights.latencyPenaltyPerMs / 10, 200);

    // Invalid data penalties
    score -= static_cast<int>(m.invalidHeaders) * m_weights.invalidHeaderPenalty;
    score -= static_cast<int>(m.invalidBlocks) * m_weights.invalidBlockPenalty;

    // Stall penalty
    score -= static_cast<int>(m.stalledRequests) * m_weights.stallPenalty;

    // Compact block bonus
    if (m.supportsCompactBlocks) {
        score += m_weights.compactBlockBonus;
    }

    // ASN diversity bonus
    score += CalculateASNBonus(m.asn);

    // Competitiveness bonus
    double competitiveness = m.competitiveness.GetCompetitivenessRatio();
    if (m.competitiveness.racesParticipated > 0) {
        // Scale bonus by competitiveness (0.5 = neutral, 1.0 = full bonus)
        int competBonus = static_cast<int>((competitiveness - 0.5) * 2 * m_weights.competitivenessBonus);
        score += competBonus;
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

// ============================================================================
// ASN Diversity
// ============================================================================

void PeerSyncScorer::SetPeerASN(uint64_t peerId, uint32_t asn) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_metrics.find(peerId);
    if (it == m_metrics.end()) return;

    // Remove from old ASN tracking
    if (it->second.asn != 0 && it->second.asn != asn) {
        auto asnIt = m_asnPeers.find(it->second.asn);
        if (asnIt != m_asnPeers.end()) {
            asnIt->second.erase(peerId);
            if (asnIt->second.empty()) {
                m_asnPeers.erase(asnIt);
            }
        }
    }

    // Update ASN and add to new tracking
    it->second.asn = asn;
    if (asn != 0) {
        m_asnPeers[asn].insert(peerId);
    }

    // Recalculate score
    it->second.score = CalculateScore(it->second);
}

void PeerSyncScorer::SetASNDiversityBonus(int bonus) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_weights.asnDiversityBonus = bonus;

    // Recalculate all scores
    for (auto& [id, m] : m_metrics) {
        m.score = CalculateScore(m);
    }
}

std::map<uint32_t, size_t> PeerSyncScorer::GetASNDistribution() const {
    std::lock_guard<std::mutex> lock(m_mutex);

    std::map<uint32_t, size_t> distribution;
    for (const auto& [asn, peers] : m_asnPeers) {
        distribution[asn] = peers.size();
    }
    return distribution;
}

int PeerSyncScorer::CalculateASNBonus(uint32_t asn) const {
    // Must be called with lock held
    if (asn == 0) return 0;

    auto it = m_asnPeers.find(asn);
    if (it == m_asnPeers.end()) return m_weights.asnDiversityBonus;

    size_t peerCount = it->second.size();
    size_t totalPeers = m_metrics.size();

    if (totalPeers == 0) return m_weights.asnDiversityBonus;

    // More bonus for underrepresented ASNs
    double ratio = static_cast<double>(peerCount) / totalPeers;

    // If ASN has < 10% of peers, full bonus; linear decrease above that
    if (ratio < 0.1) {
        return m_weights.asnDiversityBonus;
    } else if (ratio < 0.5) {
        // Linear decrease from full bonus to 0
        double factor = 1.0 - (ratio - 0.1) / 0.4;
        return static_cast<int>(m_weights.asnDiversityBonus * factor);
    }
    return 0;
}

// ============================================================================
// Historical Scoring (Persistence)
// ============================================================================

bool PeerSyncScorer::SaveScores(const std::filesystem::path& path) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    try {
        std::ofstream file(path);
        if (!file.is_open()) return false;

        // Simple format: one peer per line, IP:score
        for (const auto& [ip, score] : m_historicalScores) {
            file << ip << ":" << score << "\n";
        }

        return true;
    } catch (...) {
        return false;
    }
}

bool PeerSyncScorer::LoadScores(const std::filesystem::path& path) {
    std::lock_guard<std::mutex> lock(m_mutex);

    try {
        std::ifstream file(path);
        if (!file.is_open()) return false;

        m_historicalScores.clear();

        std::string line;
        while (std::getline(file, line)) {
            size_t colonPos = line.rfind(':');
            if (colonPos == std::string::npos) continue;

            std::string ip = line.substr(0, colonPos);
            int score = std::stoi(line.substr(colonPos + 1));

            m_historicalScores[ip] = std::clamp(score, 0, 1000);
        }

        return true;
    } catch (...) {
        return false;
    }
}

// ============================================================================
// Adaptive Weights
// ============================================================================

void PeerSyncScorer::SetAdaptiveWeights(bool enabled) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_adaptiveWeights = enabled;

    if (enabled) {
        UpdateAdaptiveWeights();
    } else {
        // Reset to defaults
        m_weights.latencyPenaltyPerMs = LATENCY_PENALTY_PER_MS;
        m_weights.invalidHeaderPenalty = INVALID_HEADER_PENALTY;
        m_weights.invalidBlockPenalty = INVALID_BLOCK_PENALTY;
        m_weights.stallPenalty = STALL_PENALTY;
        m_weights.compactBlockBonus = COMPACT_BLOCK_BONUS;
        m_weights.highBandwidthBonus = HIGH_BANDWIDTH_BONUS;
    }

    // Recalculate all scores
    for (auto& [id, m] : m_metrics) {
        m.score = CalculateScore(m);
    }
}

void PeerSyncScorer::SetIBDMode(bool inIBD) {
    std::lock_guard<std::mutex> lock(m_mutex);

    bool wasIBD = m_inIBD;
    m_inIBD = inIBD;

    if (m_adaptiveWeights && wasIBD != inIBD) {
        UpdateAdaptiveWeights();

        // Recalculate all scores
        for (auto& [id, m] : m_metrics) {
            m.score = CalculateScore(m);
        }
    }
}

void PeerSyncScorer::UpdateAdaptiveWeights() {
    // Must be called with lock held
    if (!m_adaptiveWeights) return;

    if (m_inIBD) {
        // During IBD, prioritize latency and bandwidth
        m_weights.latencyPenaltyPerMs = 2;  // Higher latency penalty
        m_weights.highBandwidthBonus = 50;  // Higher bandwidth bonus
        m_weights.compactBlockBonus = 25;   // Lower compact block bonus (less relevant during IBD)
        m_weights.stallPenalty = 50;        // Higher stall penalty (need fast sync)
    } else {
        // During normal operation, prioritize validity
        m_weights.latencyPenaltyPerMs = 1;
        m_weights.invalidBlockPenalty = 150;  // Higher penalty for invalid blocks
        m_weights.invalidHeaderPenalty = 75;
        m_weights.compactBlockBonus = 75;     // Higher compact block bonus
        m_weights.highBandwidthBonus = 25;
        m_weights.stallPenalty = 25;
    }
}

// ============================================================================
// Connection Cost Tracking
// ============================================================================

void PeerSyncScorer::RecordValidationTime(uint64_t peerId, std::chrono::microseconds time) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_metrics.find(peerId);
    if (it == m_metrics.end()) return;

    it->second.cost.validationTime += time;
    it->second.cost.validationCount++;
}

void PeerSyncScorer::RecordBytesSent(uint64_t peerId, uint64_t bytes) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_metrics.find(peerId);
    if (it == m_metrics.end()) return;

    it->second.cost.bytesSent += bytes;
}

std::optional<PeerCost> PeerSyncScorer::GetPeerCost(uint64_t peerId) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_metrics.find(peerId);
    if (it != m_metrics.end()) {
        return it->second.cost;
    }
    return std::nullopt;
}

// ============================================================================
// Competitiveness Tracking
// ============================================================================

void PeerSyncScorer::RecordBlockRace(const uint256& blockHash,
                                      const std::vector<uint64_t>& participantPeers,
                                      uint64_t winnerPeerId) {
    std::lock_guard<std::mutex> lock(m_mutex);

    // Update all participants
    for (uint64_t peerId : participantPeers) {
        auto it = m_metrics.find(peerId);
        if (it == m_metrics.end()) continue;

        it->second.competitiveness.racesParticipated++;

        if (peerId == winnerPeerId) {
            it->second.competitiveness.blocksDeliveredFirst++;
        }

        // Recalculate score
        it->second.score = CalculateScore(it->second);
    }
}

double PeerSyncScorer::GetCompetitivenessScore(uint64_t peerId) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_metrics.find(peerId);
    if (it != m_metrics.end()) {
        return it->second.competitiveness.GetCompetitivenessRatio();
    }
    return 0.5;  // Default to neutral
}

std::optional<PeerCompetitiveness> PeerSyncScorer::GetCompetitiveness(uint64_t peerId) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_metrics.find(peerId);
    if (it != m_metrics.end()) {
        return it->second.competitiveness;
    }
    return std::nullopt;
}

} // namespace blocksync
