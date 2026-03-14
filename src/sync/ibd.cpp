// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <sync/ibd.h>

#include <ctime>

namespace blocksync {

IBDState::IBDState()
    : m_ibd_start_time(std::chrono::steady_clock::now())
{
}

void IBDState::SetMinimumChainWork(const uint256& work)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_min_chain_work = work;
    Recalculate();
}

void IBDState::SetMaxTipAge(int64_t seconds)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_max_tip_age = seconds;
    Recalculate();
}

void IBDState::UpdateTip(int height, int64_t time, const uint256& work)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_tip_height = height;
    m_tip_time = time;
    m_chain_work = work;
    Recalculate();
}

void IBDState::UpdateBestPeerHeight(int height)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (height > m_best_peer_height) {
        m_best_peer_height = height;
        Recalculate();
    }
}

void IBDState::SetHeadersSynced(bool synced)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_headers_synced = synced;
    Recalculate();
}

void IBDState::ForceExitIBD()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_in_ibd.load()) {
        m_in_ibd = false;
        m_ibd_end_time = std::chrono::steady_clock::now();
        m_ever_completed = true;
    }
}

double IBDState::GetProgress() const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_in_ibd.load()) {
        return 1.0;
    }

    if (m_best_peer_height <= 0) {
        return 0.0;
    }

    double progress = static_cast<double>(m_tip_height) /
                      static_cast<double>(m_best_peer_height);

    return std::min(progress, 1.0);
}

int64_t IBDState::GetEstimatedTimeRemaining() const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_in_ibd.load()) {
        return 0;
    }

    int blocksRemaining = m_best_peer_height - m_tip_height;
    if (blocksRemaining <= 0) {
        return 0;
    }

    // Calculate blocks per second based on IBD duration so far
    auto now = std::chrono::steady_clock::now();
    auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(
        now - m_ibd_start_time).count();

    if (elapsed <= 0 || m_tip_height <= 0) {
        return -1;  // Unknown
    }

    double blocksPerSecond = static_cast<double>(m_tip_height) /
                             static_cast<double>(elapsed);

    if (blocksPerSecond <= 0) {
        return -1;
    }

    return static_cast<int64_t>(blocksRemaining / blocksPerSecond);
}

IBDState::Stats IBDState::GetStats() const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    Stats stats;
    stats.inIBD = m_in_ibd.load();
    stats.tipHeight = m_tip_height;
    stats.bestPeerHeight = m_best_peer_height;
    stats.headersSynced = m_headers_synced;
    stats.meetsMinWork = MeetsMinimumWork();

    // Calculate tip age
    int64_t now = std::time(nullptr);
    stats.tipAge = (m_tip_time > 0) ? (now - m_tip_time) : 0;

    // Progress
    if (m_best_peer_height > 0) {
        stats.progress = static_cast<double>(m_tip_height) /
                        static_cast<double>(m_best_peer_height);
        stats.progress = std::min(stats.progress, 1.0);
    }

    // IBD duration
    auto endTime = stats.inIBD ? std::chrono::steady_clock::now() : m_ibd_end_time;
    stats.ibdDuration = std::chrono::duration_cast<std::chrono::seconds>(
        endTime - m_ibd_start_time).count();

    return stats;
}

void IBDState::Recalculate()
{
    // Already holding lock from caller

    bool wasInIBD = m_in_ibd.load();

    // Conditions to exit IBD:
    // 1. Tip is recent (within max_tip_age)
    // 2. Chain work meets minimum
    // 3. Headers are synced (we know we're not missing blocks)

    bool tipRecent = TipIsRecent();
    bool meetsWork = MeetsMinimumWork();
    bool caughtUp = m_headers_synced &&
                    (m_best_peer_height <= 0 || m_tip_height >= m_best_peer_height);

    // Exit IBD when all conditions are met
    bool shouldBeInIBD = !(tipRecent && meetsWork && caughtUp);

    // Only allow exiting IBD, never re-entering once completed
    // (prevents flip-flopping during reorgs)
    if (wasInIBD && !shouldBeInIBD) {
        m_in_ibd = false;
        m_ibd_end_time = std::chrono::steady_clock::now();
        m_ever_completed = true;
    }
}

bool IBDState::MeetsMinimumWork() const
{
    // If no minimum set, always meets
    if (m_min_chain_work.IsNull()) {
        return true;
    }

    return m_chain_work >= m_min_chain_work;
}

bool IBDState::TipIsRecent() const
{
    if (m_tip_time <= 0) {
        return false;
    }

    int64_t now = std::time(nullptr);
    int64_t tipAge = now - m_tip_time;

    return tipAge < m_max_tip_age;
}

// Global instance
static IBDState g_ibd_state;

IBDState& GetIBDState()
{
    return g_ibd_state;
}

} // namespace blocksync
