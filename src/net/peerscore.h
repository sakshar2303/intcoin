// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_NET_PEERSCORE_H
#define INTCOIN_NET_PEERSCORE_H

#include <net/peer.h>

#include <chrono>
#include <map>
#include <mutex>
#include <vector>

namespace net {

/**
 * Categories for peer scoring events.
 */
enum class ScoreCategory {
    // Positive behaviors
    BLOCK_VALID,       // Provided valid block (+5)
    TX_VALID,          // Provided valid transaction (+1)
    HEADERS_VALID,     // Provided valid headers (+2)
    FAST_RESPONSE,     // Quick response time (+1)

    // Negative behaviors
    INVALID_BLOCK,     // Sent invalid block (-20)
    INVALID_TX,        // Sent invalid transaction (-5)
    SLOW_RESPONSE,     // Timeout/slow (-2)
    PROTOCOL_VIOLATION, // Protocol error (-10)
    DOS_ATTEMPT,       // DoS behavior (-50, auto-ban)
};

/**
 * Get string representation of score category.
 */
std::string ScoreCategoryToString(ScoreCategory category);

/**
 * Score change data for a category.
 */
struct CategoryScore {
    int delta;         // Score change
    bool autoBan;      // Whether this triggers auto-ban
};

/**
 * Get the score delta and auto-ban flag for a category.
 */
CategoryScore GetCategoryScore(ScoreCategory category);

/**
 * Default starting score for new peers.
 */
constexpr int DEFAULT_PEER_SCORE = 50;

/**
 * Minimum score (floor).
 */
constexpr int MIN_PEER_SCORE = 0;

/**
 * Maximum score (ceiling).
 */
constexpr int MAX_PEER_SCORE = 100;

/**
 * Score threshold for disconnect.
 */
constexpr int DISCONNECT_THRESHOLD = 10;

/**
 * Score threshold for ban.
 */
constexpr int BAN_THRESHOLD = 0;

/**
 * Score decay interval (1 hour).
 */
constexpr int64_t SCORE_DECAY_INTERVAL_SECS = 3600;

/**
 * Score decay amount per interval.
 */
constexpr int SCORE_DECAY_AMOUNT = 1;

/**
 * Per-peer score tracking data.
 */
struct PeerScoreEntry {
    int score{DEFAULT_PEER_SCORE};
    int64_t lastUpdateTime{0};      // Unix timestamp of last score change
    int64_t lastDecayTime{0};       // Unix timestamp of last decay
    int64_t createTime{0};          // Unix timestamp when tracking started

    // Counters for statistics
    uint32_t successCount{0};
    uint32_t failureCount{0};

    PeerScoreEntry();
    explicit PeerScoreEntry(int64_t now);
};

/**
 * Peer Scoring Manager - tracks peer behavior and assigns reputation scores.
 *
 * Peers start at score 50 and can range from 0-100.
 * Good behavior increases score, bad behavior decreases it.
 * Scores decay toward 50 over time (1 point per hour).
 *
 * Disconnect threshold: score < 10
 * Ban threshold: score < 0 or DOS_ATTEMPT
 *
 * Thread Safety: All methods are thread-safe.
 */
class PeerScoring {
    mutable std::mutex m_mutex;
    std::map<PeerId, PeerScoreEntry> m_scores;

public:
    PeerScoring() = default;
    ~PeerScoring() = default;

    // Non-copyable
    PeerScoring(const PeerScoring&) = delete;
    PeerScoring& operator=(const PeerScoring&) = delete;

    /**
     * Start tracking a peer (initializes score to DEFAULT_PEER_SCORE).
     *
     * @param peer Peer ID to track
     */
    void AddPeer(PeerId peer);

    /**
     * Stop tracking a peer.
     *
     * @param peer Peer ID to remove
     */
    void RemovePeer(PeerId peer);

    /**
     * Check if a peer is being tracked.
     *
     * @param peer Peer ID to check
     * @return true if peer is tracked
     */
    bool HasPeer(PeerId peer) const;

    /**
     * Record positive behavior.
     *
     * @param peer Peer ID
     * @param category Type of success
     */
    void RecordSuccess(PeerId peer, ScoreCategory category);

    /**
     * Record negative behavior with optional custom penalty.
     *
     * @param peer Peer ID
     * @param category Type of failure
     * @param penalty Optional custom penalty (0 = use category default)
     */
    void RecordFailure(PeerId peer, ScoreCategory category, int penalty = 0);

    /**
     * Get current score for a peer.
     *
     * @param peer Peer ID
     * @return Score (0-100), or DEFAULT_PEER_SCORE if peer not tracked
     */
    int GetScore(PeerId peer) const;

    /**
     * Get full score entry for a peer.
     *
     * @param peer Peer ID
     * @param entry Output: score entry
     * @return true if peer is tracked
     */
    bool GetScoreEntry(PeerId peer, PeerScoreEntry& entry) const;

    /**
     * Check if peer should be disconnected (score < DISCONNECT_THRESHOLD).
     *
     * @param peer Peer ID
     * @return true if peer should be disconnected
     */
    bool ShouldDisconnect(PeerId peer) const;

    /**
     * Check if peer should be banned (score <= BAN_THRESHOLD).
     *
     * @param peer Peer ID
     * @return true if peer should be banned
     */
    bool ShouldBan(PeerId peer) const;

    /**
     * Get the highest-scoring peers.
     *
     * @param count Maximum number of peers to return
     * @return Vector of peer IDs sorted by score (highest first)
     */
    std::vector<PeerId> GetBestPeers(size_t count) const;

    /**
     * Get the lowest-scoring peers.
     *
     * @param count Maximum number of peers to return
     * @return Vector of peer IDs sorted by score (lowest first)
     */
    std::vector<PeerId> GetWorstPeers(size_t count) const;

    /**
     * Apply score decay toward DEFAULT_PEER_SCORE for all peers.
     * Should be called periodically (e.g., once per minute).
     */
    void DecayScores();

    /**
     * Get all tracked peer IDs.
     */
    std::vector<PeerId> GetTrackedPeers() const;

    /**
     * Get number of tracked peers.
     */
    size_t Size() const;

    /**
     * Clear all peer scores.
     */
    void Clear();

private:
    /**
     * Apply score change with clamping.
     *
     * @param entry Score entry to modify
     * @param delta Score change (positive or negative)
     */
    void ApplyScoreDelta(PeerScoreEntry& entry, int delta);

    /**
     * Apply decay to a single entry.
     *
     * @param entry Score entry to decay
     * @param now Current timestamp
     */
    void ApplyDecay(PeerScoreEntry& entry, int64_t now);
};

} // namespace net

#endif // INTCOIN_NET_PEERSCORE_H
