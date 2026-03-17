// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_SYNC_STALETIP_H
#define INTCOIN_SYNC_STALETIP_H

#include <sync/ibd.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <optional>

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
 * Default hysteresis threshold (consecutive checks before flagging stale).
 */
constexpr int DEFAULT_HYSTERESIS_THRESHOLD = 3;

/**
 * Target block interval for adaptive thresholds (10 minutes = 600 seconds).
 */
constexpr int64_t TARGET_BLOCK_INTERVAL = 600;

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
 * Extended statistics for stale tip detector.
 */
struct StaleTipStats {
    int staleDetectionCount{0};           // Total number of stale detections
    int64_t totalRecoveryTimeMs{0};       // Total time spent in recovery (ms)
    int recoveryCount{0};                 // Number of completed recoveries
    double averageRecoveryTimeMs{0.0};    // Average recovery time (ms)
    int64_t effectiveMaxTipAge{0};        // Current adaptive threshold
    int consecutiveStaleChecks{0};        // Current consecutive stale checks
    bool inRecovery{false};               // Currently in recovery mode
    StaleTipReason lastReason{StaleTipReason::NOT_STALE};
};

/**
 * Stale Tip Detector.
 *
 * Detects when the chain appears stuck and triggers recovery actions.
 * This can happen due to:
 * - Network partition
 * - Peer misbehavior
 * - Bug in sync logic
 *
 * Features:
 * - Action callbacks for stale detection and recovery
 * - Recovery mode to prevent callback spam
 * - Adaptive thresholds based on recent block intervals
 * - Hysteresis filtering to prevent false positives
 *
 * Thread Safety: All public methods are thread-safe.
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

    // Recovery mode
    std::atomic<bool> m_in_recovery{false};
    std::chrono::steady_clock::time_point m_recovery_start_time;
    int64_t m_total_recovery_time_ms{0};
    int m_recovery_count{0};

    // Callbacks
    std::function<void(StaleTipReason)> m_on_stale_detected;
    std::function<void()> m_on_recovery_started;
    std::function<void()> m_on_recovery_complete;

    // Adaptive thresholds
    bool m_adaptive_thresholds{false};
    std::deque<int64_t> m_recent_block_intervals;  // Recent block intervals in seconds
    static constexpr size_t MAX_BLOCK_INTERVAL_SAMPLES = 20;

    // Hysteresis (mutable because they're updated in const methods but represent internal cache state)
    int m_hysteresis_threshold{DEFAULT_HYSTERESIS_THRESHOLD};
    mutable int m_consecutive_stale_checks{0};
    mutable StaleTipReason m_pending_stale_reason{StaleTipReason::NOT_STALE};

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

    // =========================================================================
    // Callback Methods
    // =========================================================================

    /**
     * Set callback for when stale tip is detected.
     *
     * The callback receives the reason for staleness.
     * Not called while in recovery mode.
     *
     * @param callback  Function to call on stale detection
     */
    void SetOnStaleDetected(std::function<void(StaleTipReason)> callback);

    /**
     * Set callback for when recovery mode starts.
     *
     * @param callback  Function to call when recovery begins
     */
    void SetOnRecoveryStarted(std::function<void()> callback);

    /**
     * Set callback for when recovery completes.
     *
     * @param callback  Function to call when recovery ends
     */
    void SetOnRecoveryComplete(std::function<void()> callback);

    // =========================================================================
    // Recovery Mode
    // =========================================================================

    /**
     * Enter recovery mode.
     *
     * While in recovery mode:
     * - Stale callbacks are not triggered
     * - Recovery time is tracked
     *
     * Call this before initiating recovery actions.
     */
    void StartRecovery();

    /**
     * Exit recovery mode.
     *
     * Updates recovery statistics and triggers OnRecoveryComplete callback.
     */
    void EndRecovery();

    /**
     * Check if currently in recovery mode.
     *
     * @return true if in recovery mode
     */
    bool IsInRecovery() const { return m_in_recovery.load(); }

    // =========================================================================
    // Adaptive Thresholds
    // =========================================================================

    /**
     * Enable or disable adaptive thresholds.
     *
     * When enabled, MAX_TIP_AGE is adjusted based on recent block intervals.
     * This helps reduce false positives when block times naturally vary.
     *
     * @param enabled  true to enable adaptive thresholds
     */
    void SetAdaptiveThresholds(bool enabled);

    /**
     * Check if adaptive thresholds are enabled.
     *
     * @return true if adaptive thresholds are enabled
     */
    bool HasAdaptiveThresholds() const;

    /**
     * Get the effective maximum tip age.
     *
     * Returns the adaptive threshold if enabled, otherwise the static threshold.
     *
     * @return Maximum tip age in seconds
     */
    int64_t GetEffectiveMaxTipAge() const;

    // =========================================================================
    // Extended Statistics
    // =========================================================================

    /**
     * Get extended stale tip statistics.
     *
     * Includes recovery timing, adaptive thresholds, and hysteresis state.
     *
     * @return Extended statistics
     */
    StaleTipStats GetStaleTipStats() const;

    // =========================================================================
    // Hysteresis Configuration
    // =========================================================================

    /**
     * Set hysteresis threshold.
     *
     * Requires N consecutive stale checks before flagging as stale.
     * Prevents false positives from transient network issues.
     *
     * @param threshold  Number of consecutive checks required (minimum 1)
     */
    void SetHysteresisThreshold(int threshold);

    /**
     * Get current hysteresis threshold.
     *
     * @return Number of consecutive checks required
     */
    int GetHysteresisThreshold() const;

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

    /**
     * Calculate adaptive threshold based on recent block intervals.
     */
    int64_t CalculateAdaptiveThreshold() const;

    /**
     * Record a block interval for adaptive threshold calculation.
     */
    void RecordBlockInterval(int64_t intervalSeconds);

    /**
     * Internal check that applies hysteresis.
     * Returns the raw stale reason without hysteresis filtering.
     */
    StaleTipReason CheckStaleTipRaw() const;

    /**
     * Trigger stale detection callback if appropriate.
     */
    void MaybeTriggerStaleCallback(StaleTipReason reason);
};

/**
 * Global stale tip detector instance.
 */
StaleTipDetector& GetStaleTipDetector();

} // namespace blocksync

#endif // INTCOIN_SYNC_STALETIP_H
