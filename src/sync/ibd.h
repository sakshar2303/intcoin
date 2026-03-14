// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_SYNC_IBD_H
#define INTCOIN_SYNC_IBD_H

#include <primitives/uint256.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>

namespace blocksync {

/**
 * Default maximum tip age for IBD detection (24 hours).
 *
 * If the chain tip is older than this, we're in IBD.
 */
constexpr int64_t DEFAULT_MAX_TIP_AGE = 24 * 60 * 60;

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

    // Statistics
    std::chrono::steady_clock::time_point m_ibd_start_time;
    std::chrono::steady_clock::time_point m_ibd_end_time;
    bool m_ever_completed{false};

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
