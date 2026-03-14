// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <sync/staletip.h>

#include <algorithm>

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

    // Track progress for NO_PROGRESS detection
    if (height > m_tip_height) {
        m_last_progress_height = height;
        m_last_progress_time = now;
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

StaleTipReason StaleTipDetector::CheckStaleTip() const {
    std::lock_guard<std::mutex> lock(m_mutex);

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

int64_t StaleTipDetector::GetTimeSinceLastBlock() const {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto now = std::chrono::steady_clock::now();
    auto duration = std::chrono::duration_cast<std::chrono::seconds>(now - m_last_update);
    return duration.count();
}

bool StaleTipDetector::IsStale() const {
    return CheckStaleTip() != StaleTipReason::NOT_STALE;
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
}

int64_t StaleTipDetector::GetMaxTipAge() const {
    // Caller should already hold m_mutex
    return m_ibd_active.load() ? MAX_TIP_AGE_IBD : MAX_TIP_AGE_NORMAL;
}

bool StaleTipDetector::IsTipTooOld() const {
    // Caller should already hold m_mutex
    auto now = std::chrono::steady_clock::now();
    auto duration = std::chrono::duration_cast<std::chrono::seconds>(now - m_last_update);

    return duration.count() > GetMaxTipAge();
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
