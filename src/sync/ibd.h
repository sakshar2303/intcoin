// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_SYNC_IBD_H
#define INTCOIN_SYNC_IBD_H

#include <primitives/uint256.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <mutex>
#include <vector>

namespace blocksync {

/**
 * Default maximum tip age for IBD detection (24 hours).
 *
 * If the chain tip is older than this, we're in IBD.
 */
constexpr int64_t DEFAULT_MAX_TIP_AGE = 24 * 60 * 60;

/**
 * Default progress milestones for callbacks.
 */
const std::vector<double> DEFAULT_PROGRESS_MILESTONES = {0.10, 0.25, 0.50, 0.75, 0.90, 1.0};

/**
 * Initial Block Download state tracker.
 *
 * Determines whether the node is still catching up with the network.
 * During IBD:
 * - Don't relay transactions (we might relay stale txs)
 * - Don't relay addresses (we don't have accurate info)
 * - Don't request mempool from peers
 * - Fee estimation is unreliable
 *
 * IBD ends when:
 * 1. Chain tip is recent (within max_tip_age)
 * 2. Chain work exceeds minimum (nMinimumChainWork)
 * 3. Headers are synced with peers
 *
 * Features:
 * - Progress callbacks at configurable milestones
 * - Chain work-based progress calculation
 * - Exponential moving average for ETA calculation
 * - Sync speed tracking (blocks/second)
 * - Reset capability for testing
 *
 * Thread Safety: All public methods are thread-safe.
 */
class IBDState {
    mutable std::mutex m_mutex;

    // Current state
    std::atomic<bool> m_in_ibd{true};

    // Chain state (updated by caller)
    int64_t m_tip_time{0};
    int m_tip_height{0};
    uint256 m_chain_work;

    // Consensus minimums
    uint256 m_min_chain_work;
    int64_t m_max_tip_age{DEFAULT_MAX_TIP_AGE};

    // Peer state
    int m_best_peer_height{0};
    bool m_headers_synced{false};
    bool m_have_peer_heights{false};  // True once we've received any peer height info

    // Statistics
    std::chrono::steady_clock::time_point m_ibd_start_time;
    std::chrono::steady_clock::time_point m_ibd_end_time;
    bool m_ever_completed{false};

    // Progress callbacks
    std::function<void(double)> m_progress_callback;
    std::vector<double> m_milestones{DEFAULT_PROGRESS_MILESTONES};
    size_t m_next_milestone_index{0};

    // Sync speed tracking (exponential moving average)
    static constexpr double EMA_ALPHA = 0.1;  // Smoothing factor
    double m_ema_blocks_per_second{0.0};
    int m_last_height_for_speed{0};
    std::chrono::steady_clock::time_point m_last_speed_update;
    bool m_speed_initialized{false};

    // Work-based progress
    uint256 m_target_chain_work;  // Expected final chain work (estimated)
    bool m_use_work_progress{false};

public:
    IBDState();

    /**
     * Set minimum chain work required to exit IBD.
     *
     * This should be set from consensus params at startup.
     */
    void SetMinimumChainWork(const uint256& work);

    /**
     * Set maximum tip age for IBD detection.
     *
     * @param seconds  Maximum age in seconds (default: 24 hours)
     */
    void SetMaxTipAge(int64_t seconds);

    /**
     * Update chain tip state.
     *
     * Call this whenever the chain tip changes.
     *
     * @param height  Current tip height
     * @param time    Tip block timestamp (Unix time)
     * @param work    Total chain work
     */
    void UpdateTip(int height, int64_t time, const uint256& work);

    /**
     * Update best peer height.
     *
     * Call when peer heights change during VERSION handshake.
     */
    void UpdateBestPeerHeight(int height);

    /**
     * Set whether headers are synced with network.
     */
    void SetHeadersSynced(bool synced);

    /**
     * Check if we're in Initial Block Download.
     *
     * This is the main query method used throughout the codebase.
     *
     * @return true if still downloading/validating initial chain
     */
    bool IsInitialBlockDownload() const { return m_in_ibd.load(); }

    /**
     * Force exit from IBD (for testing or manual override).
     */
    void ForceExitIBD();

    /**
     * Get IBD progress as percentage (0.0 to 1.0).
     *
     * Based on height relative to best peer.
     */
    double GetProgress() const;

    /**
     * Get estimated time remaining in IBD.
     *
     * @return Estimated seconds remaining, or -1 if unknown
     */
    int64_t GetEstimatedTimeRemaining() const;

    /**
     * Get IBD statistics.
     */
    struct Stats {
        bool inIBD{true};
        int tipHeight{0};
        int64_t tipAge{0};          // Seconds since tip timestamp
        int bestPeerHeight{0};
        double progress{0.0};
        bool headersSynced{false};
        bool meetsMinWork{false};
        int64_t ibdDuration{0};     // Seconds in IBD (or total if complete)
    };

    Stats GetStats() const;

    // =========================================================================
    // Progress Callbacks
    // =========================================================================

    /**
     * Set callback for progress milestones.
     *
     * The callback receives the current progress (0.0 to 1.0).
     * Called when progress crosses configured milestones.
     *
     * @param callback  Function to call at milestones
     */
    void SetProgressCallback(std::function<void(double)> callback);

    /**
     * Set custom milestones for progress callbacks.
     *
     * Milestones should be sorted ascending and in range [0.0, 1.0].
     *
     * @param milestones  Vector of progress values to trigger callbacks
     */
    void SetMilestones(std::vector<double> milestones);

    /**
     * Get configured milestones.
     *
     * @return Vector of milestone progress values
     */
    std::vector<double> GetMilestones() const;

    // =========================================================================
    // Work-Based Progress
    // =========================================================================

    /**
     * Set target chain work for work-based progress calculation.
     *
     * This enables more accurate progress estimation that accounts
     * for difficulty changes throughout the chain.
     *
     * @param work  Expected total chain work at sync completion
     */
    void SetTargetChainWork(const uint256& work);

    /**
     * Get progress based on chain work instead of height.
     *
     * More accurate than height-based progress as it accounts for
     * varying block difficulty throughout the chain.
     *
     * @return Progress as fraction of target work (0.0 to 1.0)
     */
    double GetWorkProgress() const;

    /**
     * Enable or disable work-based progress calculation.
     *
     * When enabled, GetProgress() uses chain work instead of height.
     *
     * @param enabled  true to use work-based progress
     */
    void SetUseWorkProgress(bool enabled);

    // =========================================================================
    // Sync Speed Tracking
    // =========================================================================

    /**
     * Get current sync speed.
     *
     * Uses exponential moving average for smooth estimates.
     *
     * @return Blocks per second (smoothed), or 0.0 if not enough data
     */
    double GetSyncSpeed() const;

    /**
     * Get sync speed statistics.
     */
    struct SpeedStats {
        double blocksPerSecond{0.0};      // Current EMA speed
        int64_t blocksRemaining{0};       // Blocks until caught up
        int64_t estimatedSecondsRemaining{0};  // ETA in seconds
    };

    SpeedStats GetSpeedStats() const;

    // =========================================================================
    // Reset Capability
    // =========================================================================

    /**
     * Reset IBD state for testing.
     *
     * Allows re-entering IBD after exit. This should NOT be called
     * in production - it's primarily for unit tests.
     *
     * WARNING: Calling this on a live node can cause incorrect behavior
     * (e.g., not relaying transactions, fee estimation issues).
     */
    void Reset();

    /**
     * Check if IBD has ever completed.
     *
     * @return true if IBD completed at least once
     */
    bool HasEverCompleted() const;

private:
    /**
     * Recalculate IBD state based on current data.
     *
     * Called internally when state changes.
     */
    void Recalculate();

    /**
     * Check if chain work meets minimum.
     */
    bool MeetsMinimumWork() const;

    /**
     * Check if tip is recent enough.
     */
    bool TipIsRecent() const;

    /**
     * Update sync speed tracking.
     */
    void UpdateSyncSpeed(int newHeight);

    /**
     * Check and trigger milestone callbacks.
     */
    void CheckMilestones(double progress);
};

/**
 * Global IBD state instance.
 */
IBDState& GetIBDState();

/**
 * Convenience function to check IBD state.
 *
 * Equivalent to GetIBDState().IsInitialBlockDownload()
 */
inline bool IsInitialBlockDownload() {
    return GetIBDState().IsInitialBlockDownload();
}

} // namespace blocksync

#endif // INTCOIN_SYNC_IBD_H
