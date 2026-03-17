// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_SYNC_PEERSCORE_H
#define INTCOIN_SYNC_PEERSCORE_H

#include <primitives/uint256.h>

#include <chrono>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <vector>

namespace blocksync {

/**
 * Peer cost metrics (bandwidth and CPU).
 */
struct PeerCost {
    uint64_t bytesReceived{0};         // Total bytes received
    uint64_t bytesSent{0};             // Total bytes sent
    std::chrono::microseconds validationTime{0};  // Total validation CPU time
    uint64_t validationCount{0};       // Number of validations performed

    // Get average validation time
    std::chrono::microseconds GetAvgValidationTime() const {
        if (validationCount == 0) return std::chrono::microseconds{0};
        return validationTime / validationCount;
    }
};

/**
 * Peer competitiveness tracking.
 */
struct PeerCompetitiveness {
    uint64_t blocksDeliveredFirst{0};  // Number of blocks this peer delivered first
    uint64_t blocksDeliveredTotal{0};  // Total blocks delivered (for ratio)
    uint64_t racesParticipated{0};     // Number of block races participated in

    // Get competitiveness ratio (0.0 to 1.0)
    double GetCompetitivenessRatio() const {
        if (racesParticipated == 0) return 0.5;  // Default to neutral
        return static_cast<double>(blocksDeliveredFirst) / racesParticipated;
    }
};

/**
 * Peer sync performance metrics.
 */
struct PeerSyncMetrics {
    uint64_t peerId{0};

    // Header sync performance
    uint64_t headersReceived{0};       // Total headers received
    uint64_t invalidHeaders{0};        // Invalid headers received
    std::chrono::microseconds headerLatency{0};  // Average header response time

    // Block sync performance
    uint64_t blocksReceived{0};        // Total blocks received
    uint64_t invalidBlocks{0};         // Invalid blocks received
    uint64_t stalledRequests{0};       // Requests that timed out
    std::chrono::microseconds blockLatency{0};   // Average block response time
    uint64_t bytesReceived{0};         // Total bytes received

    // Compact block performance
    uint64_t compactBlocksReceived{0};
    uint64_t compactBlocksReconstructed{0};  // Successfully reconstructed
    uint64_t compactBlocksMissing{0};        // Needed additional txs

    // Connection info
    std::chrono::steady_clock::time_point connectTime;
    std::chrono::steady_clock::time_point lastActivity;
    bool supportsCompactBlocks{false};
    bool prefersHeaders{true};         // Prefers headers over inv announcements

    // ASN diversity
    uint32_t asn{0};                   // Peer's ASN (0 = unknown)

    // Cost tracking
    PeerCost cost;

    // Competitiveness tracking
    PeerCompetitiveness competitiveness;

    // Calculated score (0-1000, higher is better)
    int score{500};
};

/**
 * Block announcement mode.
 */
enum class AnnouncementMode {
    INV,        // Announce blocks via inv message
    HEADERS,    // Announce blocks via headers message (preferred)
};

/**
 * Peer announcement preference.
 */
struct PeerAnnouncementState {
    uint64_t peerId{0};
    AnnouncementMode preferredMode{AnnouncementMode::HEADERS};
    bool sentSendHeaders{false};       // We sent SENDHEADERS to this peer
    bool peerPreferHeaders{false};     // Peer prefers headers (received SENDHEADERS)
    bool isHighBandwidth{false};       // High-bandwidth compact block relay
    uint64_t announcementsSent{0};     // Total announcements sent to peer
    uint64_t headersAnnounced{0};      // Headers announcements sent
    uint64_t invAnnounced{0};          // Inv announcements sent
};

/**
 * Scoring weight configuration.
 */
struct ScoringWeights {
    int latencyPenaltyPerMs{1};
    int invalidHeaderPenalty{50};
    int invalidBlockPenalty{100};
    int stallPenalty{25};
    int compactBlockBonus{50};
    int highBandwidthBonus{25};
    int asnDiversityBonus{20};
    int competitivenessBonus{30};
};

/**
 * Peer sync scoring and selection.
 *
 * Tracks peer performance during sync and selects optimal peers
 * for downloading headers and blocks.
 *
 * Scoring factors:
 * - Response latency (lower is better)
 * - Data validity (fewer invalid = better)
 * - Reliability (fewer stalls = better)
 * - Compact block support (bonus)
 * - Bandwidth capacity
 * - ASN diversity (bonus for peers from underrepresented ASNs)
 * - Competitiveness (bonus for delivering blocks first)
 */
class PeerSyncScorer {
public:
    PeerSyncScorer();
    ~PeerSyncScorer() = default;

    // Non-copyable
    PeerSyncScorer(const PeerSyncScorer&) = delete;
    PeerSyncScorer& operator=(const PeerSyncScorer&) = delete;

    /**
     * Register a new peer.
     */
    void RegisterPeer(uint64_t peerId);

    /**
     * Unregister a peer.
     */
    void UnregisterPeer(uint64_t peerId);

    /**
     * Record header response.
     */
    void RecordHeadersReceived(uint64_t peerId, size_t count,
                                std::chrono::microseconds latency,
                                bool valid);

    /**
     * Record block response.
     */
    void RecordBlockReceived(uint64_t peerId, size_t bytes,
                              std::chrono::microseconds latency,
                              bool valid);

    /**
     * Record compact block response.
     */
    void RecordCompactBlockReceived(uint64_t peerId, bool reconstructed);

    /**
     * Record a stalled request.
     */
    void RecordStall(uint64_t peerId);

    /**
     * Record activity from peer.
     */
    void RecordActivity(uint64_t peerId);

    /**
     * Set compact block support.
     */
    void SetSupportsCompactBlocks(uint64_t peerId, bool supports);

    /**
     * Get peer metrics.
     */
    std::optional<PeerSyncMetrics> GetMetrics(uint64_t peerId) const;

    /**
     * Get peer score (0-1000).
     */
    int GetScore(uint64_t peerId) const;

    /**
     * Get best peers for header sync.
     * @param count Maximum peers to return
     * @return Peer IDs sorted by header sync score (best first)
     */
    std::vector<uint64_t> GetBestHeaderPeers(size_t count) const;

    /**
     * Get best peers for block download.
     * @param count Maximum peers to return
     * @return Peer IDs sorted by block download score (best first)
     */
    std::vector<uint64_t> GetBestBlockPeers(size_t count) const;

    /**
     * Get best peer for compact block relay.
     */
    std::optional<uint64_t> GetBestCompactBlockPeer() const;

    /**
     * Update all peer scores.
     */
    void UpdateScores();

    // Announcement mode management

    /**
     * Set peer announcement preference.
     */
    void SetAnnouncementMode(uint64_t peerId, AnnouncementMode mode);

    /**
     * Get peer announcement state.
     */
    std::optional<PeerAnnouncementState> GetAnnouncementState(uint64_t peerId) const;

    /**
     * Record that we sent SENDHEADERS to peer.
     */
    void RecordSendHeadersSent(uint64_t peerId);

    /**
     * Record that peer sent SENDHEADERS to us.
     */
    void RecordPeerPrefersHeaders(uint64_t peerId);

    /**
     * Set high-bandwidth compact block mode.
     */
    void SetHighBandwidthMode(uint64_t peerId, bool enabled);

    /**
     * Get announcement mode for peer.
     */
    AnnouncementMode GetAnnouncementMode(uint64_t peerId) const;

    /**
     * Get all peers that prefer headers announcements.
     */
    std::vector<uint64_t> GetHeaderAnnouncementPeers() const;

    /**
     * Get all high-bandwidth compact block peers.
     */
    std::vector<uint64_t> GetHighBandwidthPeers() const;

    // === ASN Diversity ===

    /**
     * Set peer's ASN.
     */
    void SetPeerASN(uint64_t peerId, uint32_t asn);

    /**
     * Set ASN diversity bonus.
     * @param bonus Score bonus for peers from underrepresented ASNs
     */
    void SetASNDiversityBonus(int bonus);

    /**
     * Get count of peers per ASN.
     */
    std::map<uint32_t, size_t> GetASNDistribution() const;

    // === Historical Scoring (Persistence) ===

    /**
     * Save peer scores to file.
     * @param path File path for score storage
     * @return true on success
     */
    bool SaveScores(const std::filesystem::path& path) const;

    /**
     * Load peer scores from file.
     * @param path File path for score storage
     * @return true on success
     */
    bool LoadScores(const std::filesystem::path& path);

    // === Adaptive Weights ===

    /**
     * Enable/disable adaptive weight adjustment.
     */
    void SetAdaptiveWeights(bool enabled);

    /**
     * Check if adaptive weights are enabled.
     */
    bool IsAdaptiveWeightsEnabled() const { return m_adaptiveWeights; }

    /**
     * Set whether we're in IBD mode (affects weight priorities).
     */
    void SetIBDMode(bool inIBD);

    /**
     * Get current scoring weights.
     */
    const ScoringWeights& GetWeights() const { return m_weights; }

    // === Connection Cost Tracking ===

    /**
     * Record validation time for a peer.
     */
    void RecordValidationTime(uint64_t peerId, std::chrono::microseconds time);

    /**
     * Record bytes sent to peer.
     */
    void RecordBytesSent(uint64_t peerId, uint64_t bytes);

    /**
     * Get peer cost metrics.
     */
    std::optional<PeerCost> GetPeerCost(uint64_t peerId) const;

    // === Competitiveness Tracking ===

    /**
     * Record that a block race occurred (multiple peers requested same block).
     * @param blockHash Block that was requested from multiple peers
     * @param participantPeers Peers that were racing for this block
     * @param winnerPeerId Peer that delivered the block first
     */
    void RecordBlockRace(const uint256& blockHash,
                         const std::vector<uint64_t>& participantPeers,
                         uint64_t winnerPeerId);

    /**
     * Get competitiveness score for a peer (0.0 to 1.0).
     */
    double GetCompetitivenessScore(uint64_t peerId) const;

    /**
     * Get competitiveness metrics for a peer.
     */
    std::optional<PeerCompetitiveness> GetCompetitiveness(uint64_t peerId) const;

private:
    /**
     * Calculate score for a peer.
     */
    int CalculateScore(const PeerSyncMetrics& metrics) const;

    /**
     * Calculate ASN diversity bonus for a peer.
     */
    int CalculateASNBonus(uint32_t asn) const;

    /**
     * Update adaptive weights based on network conditions.
     */
    void UpdateAdaptiveWeights();

    mutable std::mutex m_mutex;
    std::map<uint64_t, PeerSyncMetrics> m_metrics;
    std::map<uint64_t, PeerAnnouncementState> m_announcements;

    // Historical scores (persisted across reconnects, keyed by IP string)
    std::map<std::string, int> m_historicalScores;

    // ASN tracking
    std::map<uint32_t, std::set<uint64_t>> m_asnPeers;  // ASN -> peer IDs

    // Adaptive weights
    bool m_adaptiveWeights{false};
    bool m_inIBD{true};
    ScoringWeights m_weights;

    // Scoring constants
    static constexpr int BASE_SCORE = 500;
    static constexpr int LATENCY_PENALTY_PER_MS = 1;
    static constexpr int INVALID_HEADER_PENALTY = 50;
    static constexpr int INVALID_BLOCK_PENALTY = 100;
    static constexpr int STALL_PENALTY = 25;
    static constexpr int COMPACT_BLOCK_BONUS = 50;
    static constexpr int HIGH_BANDWIDTH_BONUS = 25;
    static constexpr int DEFAULT_ASN_DIVERSITY_BONUS = 20;
    static constexpr int DEFAULT_COMPETITIVENESS_BONUS = 30;
};

/**
 * Checkpoint validation integration for sync.
 */
class SyncCheckpointValidator {
public:
    /**
     * Set checkpoint callback.
     * @param callback Returns true if block passes checkpoint validation
     */
    using CheckpointCallback = std::function<bool(const uint256& hash, int height)>;

    void SetCheckpointCallback(CheckpointCallback callback) {
        m_checkCallback = std::move(callback);
    }

    /**
     * Validate header against checkpoints.
     */
    bool ValidateHeader(const uint256& hash, int height) const {
        if (!m_checkCallback) return true;
        return m_checkCallback(hash, height);
    }

    /**
     * Check if height is at or before highest checkpoint.
     * Used to potentially skip some validation for deeply buried blocks.
     */
    using GetHighestCheckpointCallback = std::function<int()>;

    void SetHighestCheckpointCallback(GetHighestCheckpointCallback callback) {
        m_highestCheckpoint = std::move(callback);
    }

    int GetHighestCheckpointHeight() const {
        if (!m_highestCheckpoint) return 0;
        return m_highestCheckpoint();
    }

    bool IsBeforeHighestCheckpoint(int height) const {
        return height <= GetHighestCheckpointHeight();
    }

private:
    CheckpointCallback m_checkCallback;
    GetHighestCheckpointCallback m_highestCheckpoint;
};

} // namespace blocksync

#endif // INTCOIN_SYNC_PEERSCORE_H
