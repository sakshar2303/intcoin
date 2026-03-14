// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_SYNC_STALETIP_H
#define INTCOIN_SYNC_STALETIP_H

#include <sync/ibd.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>

namespace blocksync {

/**
 * Maximum tip age after IBD (30 minutes).
 *
 * If no new blocks have been received in this time, the tip is stale.
 */
constexpr int64_t MAX_TIP_AGE_NORMAL = 30 * 60;

/**
 * Maximum tip age during IBD (5 minutes).
 *
 * Tighter threshold during initial sync to detect stuck downloads.
 */
constexpr int64_t MAX_TIP_AGE_IBD = 5 * 60;

/**
 * Peer lag threshold (6 blocks).
 *
 * If best peer height exceeds our tip by this much, we're falling behind.
 */
constexpr int PEER_LAG_THRESHOLD = 6;

/**
 * Reason for stale tip detection.
 */
enum class StaleTipReason {
    NOT_STALE,          // Tip is fresh
    TIP_TOO_OLD,        // No new blocks in X minutes
    PEER_TIPS_AHEAD,    // Peers report higher heights
    NO_PROGRESS,        // IBD stuck (no progress)
};

/**
 * Convert stale tip reason to string.
 */
const char* StaleTipReasonToString(StaleTipReason reason);

/**
 * Stale Tip Detector.
 *
 * Detects when the chain appears stuck and triggers recovery actions.
 * This can happen due to:
 * - Network partition
 * - Peer misbehavior
 * - Bug in sync logic
 *
 * Recovery actions (to be implemented by caller):
 * - Request headers from all peers
 * - Try connecting to more peers
 * - Log warnings
 *
 * Thread Safety: All public methods are thread-safe.
 *
 * Integration points (not implemented here, for caller to handle):
 * - When stale: request headers from all peers
 * - When stale: try connecting to more peers
 * - Log warnings when stale detected
 */
class StaleTipDetector {
    mutable std::mutex m_mutex;

    // Tip state
    int m_tip_height{0};
    int64_t m_tip_time{0};  // Block timestamp
    std::chrono::steady_clock::time_point m_last_update;

    // Peer state
    int m_best_peer_height{0};

    // IBD state reference
    std::atomic<bool> m_ibd_active{true};

    // Progress tracking for NO_PROGRESS detection
    int m_last_progress_height{0};
    std::chrono::steady_clock::time_point m_last_progress_time;

    // Statistics
    std::atomic<int> m_stale_detections{0};
    StaleTipReason m_last_reason{StaleTipReason::NOT_STALE};

public:
    StaleTipDetector();

    /**
     * Update the current tip.
     *
     * Call this whenever the chain tip changes.
     *
     * @param height    Current tip height
     * @param timestamp Tip block timestamp (Unix time)
     */
    void UpdateTip(int height, int64_t timestamp);

    /**
     * Update the best known peer height.
     *
     * Call this when peer heights are updated (VERSION, HEADERS).
     *
     * @param height  Best height among all connected peers
     */
    void UpdateBestPeerHeight(int height);

    /**
     * Set whether IBD is active.
     *
     * Different thresholds apply during IBD.
     *
     * @param active  true if in Initial Block Download
     */
    void SetIBDActive(bool active);

    /**
     * Check for stale tip.
     *
     * @return Reason for staleness, or NOT_STALE if tip is fresh
     */
    StaleTipReason CheckStaleTip() const;

    /**
     * Get seconds since last block.
     *
     * @return Seconds since UpdateTip was last called
     */
    int64_t GetTimeSinceLastBlock() const;

    /**
     * Quick check if tip is stale.
     *
     * @return true if tip appears stale for any reason
     */
    bool IsStale() const;

    /**
     * Get stale tip statistics.
     */
    struct Stats {
        int tipHeight{0};
        int bestPeerHeight{0};
        int64_t timeSinceLastBlock{0};
        int peerLag{0};  // bestPeerHeight - tipHeight
        bool ibdActive{false};
        int staleDetections{0};
        StaleTipReason lastReason{StaleTipReason::NOT_STALE};
    };

    Stats GetStats() const;

    /**
     * Reset stale detection state.
     *
     * Call after recovery action is taken.
     */
    void Reset();

private:
    /**
     * Get max tip age based on IBD state.
     */
    int64_t GetMaxTipAge() const;

    /**
     * Check if tip is too old.
     */
    bool IsTipTooOld() const;

    /**
     * Check if peers are ahead.
     */
    bool ArePeersAhead() const;

    /**
     * Check if IBD is stuck.
     */
    bool IsIBDStuck() const;
};

/**
 * Global stale tip detector instance.
 */
StaleTipDetector& GetStaleTipDetector();

} // namespace blocksync

#endif // INTCOIN_SYNC_STALETIP_H
