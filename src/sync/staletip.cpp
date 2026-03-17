// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <sync/staletip.h>

#include <algorithm>
#include <cmath>
#include <numeric>

namespace blocksync {

const char* StaleTipReasonToString(StaleTipReason reason) {
    switch (reason) {
        case StaleTipReason::NOT_STALE:
            return "NOT_STALE";
        case StaleTipReason::TIP_TOO_OLD:
            return "TIP_TOO_OLD";
        case StaleTipReason::PEER_TIPS_AHEAD:
            return "PEER_TIPS_AHEAD";
        case StaleTipReason::NO_PROGRESS:
            return "NO_PROGRESS";
        default:
            return "UNKNOWN";
    }
}

StaleTipDetector::StaleTipDetector()
    : m_last_update(std::chrono::steady_clock::now()),
      m_last_progress_time(std::chrono::steady_clock::now()) {
}

void StaleTipDetector::UpdateTip(int height, int64_t timestamp) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto now = std::chrono::steady_clock::now();

    // Record block interval for adaptive thresholds
    if (m_tip_height > 0 && height > m_tip_height) {
        auto interval = std::chrono::duration_cast<std::chrono::seconds>(
            now - m_last_update).count();
        RecordBlockInterval(interval);
    }

    // Track progress for NO_PROGRESS detection
    if (height > m_tip_height) {
        m_last_progress_height = height;
        m_last_progress_time = now;

        // Reset hysteresis on progress
        m_consecutive_stale_checks = 0;
        m_pending_stale_reason = StaleTipReason::NOT_STALE;
    }

    m_tip_height = height;
    m_tip_time = timestamp;
    m_last_update = now;
}

void StaleTipDetector::UpdateBestPeerHeight(int height) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_best_peer_height = std::max(m_best_peer_height, height);
}

void StaleTipDetector::SetIBDActive(bool active) {
    m_ibd_active.store(active);
}

StaleTipReason StaleTipDetector::CheckStaleTipRaw() const {
    // Caller should already hold m_mutex

    // Check NO_PROGRESS first (only during IBD)
    if (m_ibd_active.load() && IsIBDStuck()) {
        return StaleTipReason::NO_PROGRESS;
    }

    // Check TIP_TOO_OLD
    if (IsTipTooOld()) {
        return StaleTipReason::TIP_TOO_OLD;
    }

    // Check PEER_TIPS_AHEAD
    if (ArePeersAhead()) {
        return StaleTipReason::PEER_TIPS_AHEAD;
    }

    return StaleTipReason::NOT_STALE;
}

StaleTipReason StaleTipDetector::CheckStaleTip() const {
    std::lock_guard<std::mutex> lock(m_mutex);

    StaleTipReason rawReason = CheckStaleTipRaw();

    // Apply hysteresis: require N consecutive stale checks
    if (rawReason != StaleTipReason::NOT_STALE) {
        // Same reason as pending, or first stale check
        if (rawReason == m_pending_stale_reason || m_pending_stale_reason == StaleTipReason::NOT_STALE) {
            m_pending_stale_reason = rawReason;
            m_consecutive_stale_checks++;
            if (m_consecutive_stale_checks >= m_hysteresis_threshold) {
                return rawReason;
            }
        } else {
            // Different reason resets the counter
            m_pending_stale_reason = rawReason;
            m_consecutive_stale_checks = 1;
        }
        return StaleTipReason::NOT_STALE;
    }

    // Not stale - reset hysteresis
    m_pending_stale_reason = StaleTipReason::NOT_STALE;
    m_consecutive_stale_checks = 0;
    return StaleTipReason::NOT_STALE;
}

int64_t StaleTipDetector::GetTimeSinceLastBlock() const {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto now = std::chrono::steady_clock::now();
    auto duration = std::chrono::duration_cast<std::chrono::seconds>(now - m_last_update);
    return duration.count();
}

bool StaleTipDetector::IsStale() const {
    std::lock_guard<std::mutex> lock(m_mutex);

    StaleTipReason rawReason = CheckStaleTipRaw();

    // Apply hysteresis
    if (rawReason != StaleTipReason::NOT_STALE) {
        // Same reason as pending, or first stale check
        if (rawReason == m_pending_stale_reason || m_pending_stale_reason == StaleTipReason::NOT_STALE) {
            m_pending_stale_reason = rawReason;
            m_consecutive_stale_checks++;
            if (m_consecutive_stale_checks >= m_hysteresis_threshold) {
                // Trigger callback if not in recovery
                const_cast<StaleTipDetector*>(this)->MaybeTriggerStaleCallback(rawReason);
                return true;
            }
        } else {
            // Different reason resets the counter
            m_pending_stale_reason = rawReason;
            m_consecutive_stale_checks = 1;
        }
        return false;
    }

    // Not stale - reset hysteresis
    m_pending_stale_reason = StaleTipReason::NOT_STALE;
    m_consecutive_stale_checks = 0;
    return false;
}

StaleTipDetector::Stats StaleTipDetector::GetStats() const {
    std::lock_guard<std::mutex> lock(m_mutex);

    Stats stats;
    stats.tipHeight = m_tip_height;
    stats.bestPeerHeight = m_best_peer_height;

    auto now = std::chrono::steady_clock::now();
    auto duration = std::chrono::duration_cast<std::chrono::seconds>(now - m_last_update);
    stats.timeSinceLastBlock = duration.count();

    stats.peerLag = m_best_peer_height - m_tip_height;
    stats.ibdActive = m_ibd_active.load();
    stats.staleDetections = m_stale_detections.load();
    stats.lastReason = m_last_reason;

    return stats;
}

void StaleTipDetector::Reset() {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto now = std::chrono::steady_clock::now();
    m_last_update = now;
    m_last_progress_time = now;
    m_last_progress_height = m_tip_height;
    m_last_reason = StaleTipReason::NOT_STALE;
    m_consecutive_stale_checks = 0;
    m_pending_stale_reason = StaleTipReason::NOT_STALE;
}

// =========================================================================
// Callback Methods
// =========================================================================

void StaleTipDetector::SetOnStaleDetected(std::function<void(StaleTipReason)> callback) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_on_stale_detected = std::move(callback);
}

void StaleTipDetector::SetOnRecoveryStarted(std::function<void()> callback) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_on_recovery_started = std::move(callback);
}

void StaleTipDetector::SetOnRecoveryComplete(std::function<void()> callback) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_on_recovery_complete = std::move(callback);
}

void StaleTipDetector::MaybeTriggerStaleCallback(StaleTipReason reason) {
    // Caller should already hold m_mutex

    // Don't trigger while in recovery
    if (m_in_recovery.load()) {
        return;
    }

    // Only trigger if reason changed or first detection
    if (reason != m_last_reason && reason != StaleTipReason::NOT_STALE) {
        m_last_reason = reason;
        m_stale_detections.fetch_add(1);

        if (m_on_stale_detected) {
            // Release lock before callback to prevent deadlock
            auto callback = m_on_stale_detected;
            // Note: We can't release the lock in this implementation
            // The callback should be quick and not call back into this object
            callback(reason);
        }
    }
}

// =========================================================================
// Recovery Mode
// =========================================================================

void StaleTipDetector::StartRecovery() {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_in_recovery.load()) {
        m_in_recovery = true;
        m_recovery_start_time = std::chrono::steady_clock::now();

        if (m_on_recovery_started) {
            auto callback = m_on_recovery_started;
            callback();
        }
    }
}

void StaleTipDetector::EndRecovery() {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (m_in_recovery.load()) {
        m_in_recovery = false;

        // Calculate recovery duration
        auto now = std::chrono::steady_clock::now();
        auto duration = std::chrono::duration_cast<std::chrono::milliseconds>(
            now - m_recovery_start_time).count();
        m_total_recovery_time_ms += duration;
        m_recovery_count++;

        // Reset stale state
        m_last_reason = StaleTipReason::NOT_STALE;
        m_consecutive_stale_checks = 0;
        m_pending_stale_reason = StaleTipReason::NOT_STALE;

        if (m_on_recovery_complete) {
            auto callback = m_on_recovery_complete;
            callback();
        }
    }
}

// =========================================================================
// Adaptive Thresholds
// =========================================================================

void StaleTipDetector::SetAdaptiveThresholds(bool enabled) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_adaptive_thresholds = enabled;
}

bool StaleTipDetector::HasAdaptiveThresholds() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_adaptive_thresholds;
}

int64_t StaleTipDetector::GetEffectiveMaxTipAge() const {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (m_adaptive_thresholds) {
        return CalculateAdaptiveThreshold();
    }
    return GetMaxTipAge();
}

void StaleTipDetector::RecordBlockInterval(int64_t intervalSeconds) {
    // Caller should already hold m_mutex

    // Only record reasonable intervals (1 second to 2 hours)
    if (intervalSeconds >= 1 && intervalSeconds <= 7200) {
        m_recent_block_intervals.push_back(intervalSeconds);

        // Keep only recent samples
        while (m_recent_block_intervals.size() > MAX_BLOCK_INTERVAL_SAMPLES) {
            m_recent_block_intervals.pop_front();
        }
    }
}

int64_t StaleTipDetector::CalculateAdaptiveThreshold() const {
    // Caller should already hold m_mutex

    // Need at least 5 samples for reliable average
    if (m_recent_block_intervals.size() < 5) {
        return GetMaxTipAge();
    }

    // Calculate average block interval
    int64_t sum = std::accumulate(m_recent_block_intervals.begin(),
                                   m_recent_block_intervals.end(), 0LL);
    double avgInterval = static_cast<double>(sum) / m_recent_block_intervals.size();

    // Calculate standard deviation
    double variance = 0.0;
    for (int64_t interval : m_recent_block_intervals) {
        double diff = interval - avgInterval;
        variance += diff * diff;
    }
    variance /= m_recent_block_intervals.size();
    double stddev = std::sqrt(variance);

    // Adaptive threshold: 3x average + 2x stddev
    // This accounts for natural variance in block times
    int64_t adaptiveThreshold = static_cast<int64_t>(avgInterval * 3.0 + stddev * 2.0);

    // Clamp to reasonable bounds
    int64_t baseThreshold = GetMaxTipAge();
    int64_t minThreshold = baseThreshold / 2;  // At least half the base
    int64_t maxThreshold = baseThreshold * 2;  // At most double the base

    return std::clamp(adaptiveThreshold, minThreshold, maxThreshold);
}

// =========================================================================
// Extended Statistics
// =========================================================================

StaleTipStats StaleTipDetector::GetStaleTipStats() const {
    std::lock_guard<std::mutex> lock(m_mutex);

    StaleTipStats stats;
    stats.staleDetectionCount = m_stale_detections.load();
    stats.totalRecoveryTimeMs = m_total_recovery_time_ms;
    stats.recoveryCount = m_recovery_count;

    if (m_recovery_count > 0) {
        stats.averageRecoveryTimeMs = static_cast<double>(m_total_recovery_time_ms) /
                                       m_recovery_count;
    }

    if (m_adaptive_thresholds) {
        stats.effectiveMaxTipAge = CalculateAdaptiveThreshold();
    } else {
        stats.effectiveMaxTipAge = GetMaxTipAge();
    }

    stats.consecutiveStaleChecks = m_consecutive_stale_checks;
    stats.inRecovery = m_in_recovery.load();
    stats.lastReason = m_last_reason;

    return stats;
}

// =========================================================================
// Hysteresis Configuration
// =========================================================================

void StaleTipDetector::SetHysteresisThreshold(int threshold) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_hysteresis_threshold = std::max(1, threshold);
}

int StaleTipDetector::GetHysteresisThreshold() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_hysteresis_threshold;
}

// =========================================================================
// Private Methods
// =========================================================================

int64_t StaleTipDetector::GetMaxTipAge() const {
    // Caller should already hold m_mutex
    return m_ibd_active.load() ? MAX_TIP_AGE_IBD : MAX_TIP_AGE_NORMAL;
}

bool StaleTipDetector::IsTipTooOld() const {
    // Caller should already hold m_mutex
    auto now = std::chrono::steady_clock::now();
    auto duration = std::chrono::duration_cast<std::chrono::seconds>(now - m_last_update);

    int64_t maxAge = m_adaptive_thresholds ? CalculateAdaptiveThreshold() : GetMaxTipAge();
    return duration.count() > maxAge;
}

bool StaleTipDetector::ArePeersAhead() const {
    // Caller should already hold m_mutex

    // Only check if we have peer data
    if (m_best_peer_height <= 0) {
        return false;
    }

    int lag = m_best_peer_height - m_tip_height;
    return lag >= PEER_LAG_THRESHOLD;
}

bool StaleTipDetector::IsIBDStuck() const {
    // Caller should already hold m_mutex

    // Only relevant during IBD
    if (!m_ibd_active.load()) {
        return false;
    }

    // Check if we've made any progress recently
    auto now = std::chrono::steady_clock::now();
    auto duration = std::chrono::duration_cast<std::chrono::seconds>(now - m_last_progress_time);

    // Stuck if no progress in IBD window
    return duration.count() > MAX_TIP_AGE_IBD;
}

// Global instance
StaleTipDetector& GetStaleTipDetector() {
    static StaleTipDetector instance;
    return instance;
}

} // namespace blocksync
