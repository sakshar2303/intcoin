// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <sync/ibd.h>
#include <util/logging.h>

#include <algorithm>
#include <chrono>

namespace blocksync {

IBDState::IBDState()
    : m_ibd_start_time(std::chrono::steady_clock::now()),
      m_last_speed_update(std::chrono::steady_clock::now())
{
}

void IBDState::SetMinimumChainWork(const uint256& work)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    logging::GetLogger().Debug(logging::Category::NET, "ibd.cpp:SetMinimumChainWork",
        "Setting minimum chain work to " + work.ToString().substr(0, 16) + "...");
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

    int oldHeight = m_tip_height;

    if (height != oldHeight) {
        logging::GetLogger().Debug(logging::Category::NET, "ibd.cpp:UpdateTip",
            "Tip updated: height=" + std::to_string(oldHeight) + " -> " + std::to_string(height) +
            " time=" + std::to_string(time) +
            " inIBD=" + std::to_string(m_in_ibd.load()));
    }

    m_tip_height = height;
    m_tip_time = time;
    m_chain_work = work;

    // Update sync speed if height increased
    if (height > oldHeight) {
        UpdateSyncSpeed(height);
    }

    // Check for milestone callbacks before recalculating
    // Calculate progress internally without calling the locked version
    double progress = 0.0;
    if (m_use_work_progress && !m_target_chain_work.IsNull()) {
        progress = GetWorkProgress();  // GetWorkProgress doesn't lock
    } else if (m_best_peer_height > 0) {
        progress = static_cast<double>(m_tip_height) /
                   static_cast<double>(m_best_peer_height);
        progress = std::min(progress, 1.0);
    }
    CheckMilestones(progress);

    Recalculate();
}

void IBDState::UpdateBestPeerHeight(int height)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_have_peer_heights = true;  // We've received peer height info
    if (height > m_best_peer_height) {
        logging::GetLogger().Debug(logging::Category::NET, "ibd.cpp:UpdateBestPeerHeight",
            "Best peer height updated: " + std::to_string(m_best_peer_height) + " -> " + std::to_string(height) +
            " (ourHeight=" + std::to_string(m_tip_height) + " delta=" + std::to_string(height - m_tip_height) + ")");
        m_best_peer_height = height;
    }
    Recalculate();
}

void IBDState::SetHeadersSynced(bool synced)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_headers_synced != synced) {
        logging::GetLogger().Debug(logging::Category::NET, "ibd.cpp:SetHeadersSynced",
            "Headers synced changed: " + std::to_string(m_headers_synced) + " -> " + std::to_string(synced));
    }
    m_headers_synced = synced;
    Recalculate();
}

void IBDState::ForceExitIBD()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_in_ibd.load()) {
        logging::GetLogger().Debug(logging::Category::NET, "ibd.cpp:ForceExitIBD",
            "Forcing IBD exit: tipHeight=" + std::to_string(m_tip_height) +
            " bestPeerHeight=" + std::to_string(m_best_peer_height));
        m_in_ibd = false;
        m_ibd_end_time = std::chrono::steady_clock::now();
        m_ever_completed = true;

        // Trigger 100% milestone
        if (m_progress_callback) {
            m_progress_callback(1.0);
        }
    }
}

double IBDState::GetProgress() const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_in_ibd.load()) {
        return 1.0;
    }

    // Use work-based progress if enabled
    if (m_use_work_progress && !m_target_chain_work.IsNull()) {
        return GetWorkProgress();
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

    // Use EMA-based speed if available
    if (m_speed_initialized && m_ema_blocks_per_second > 0) {
        return static_cast<int64_t>(blocksRemaining / m_ema_blocks_per_second);
    }

    // Fall back to overall average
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

    // Calculate tip age using system_clock (appropriate for absolute timestamps)
    auto now = std::chrono::system_clock::now();
    auto nowSeconds = std::chrono::duration_cast<std::chrono::seconds>(
        now.time_since_epoch()).count();
    stats.tipAge = (m_tip_time > 0) ? (nowSeconds - m_tip_time) : 0;

    // Progress
    if (m_use_work_progress && !m_target_chain_work.IsNull()) {
        // Work-based progress (can't call GetWorkProgress() - already holds lock)
        if (!m_chain_work.IsNull()) {
            // Convert to double for division (approximate)
            // Use GetUint64(0) to get the low 64 bits
            double currentWork = static_cast<double>(m_chain_work.GetUint64(0));
            double targetWork = static_cast<double>(m_target_chain_work.GetUint64(0));
            if (targetWork > 0) {
                stats.progress = std::min(currentWork / targetWork, 1.0);
            }
        }
    } else if (m_best_peer_height > 0) {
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

// =========================================================================
// Progress Callbacks
// =========================================================================

void IBDState::SetProgressCallback(std::function<void(double)> callback)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_progress_callback = std::move(callback);
}

void IBDState::SetMilestones(std::vector<double> milestones)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    // Sort milestones and filter to valid range
    std::sort(milestones.begin(), milestones.end());
    m_milestones.clear();
    for (double m : milestones) {
        if (m >= 0.0 && m <= 1.0) {
            m_milestones.push_back(m);
        }
    }

    // Reset milestone index
    m_next_milestone_index = 0;
}

std::vector<double> IBDState::GetMilestones() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_milestones;
}

void IBDState::CheckMilestones(double progress)
{
    // Caller should already hold m_mutex

    if (!m_progress_callback || m_milestones.empty()) {
        return;
    }

    // Check if we've crossed any milestones
    while (m_next_milestone_index < m_milestones.size() &&
           progress >= m_milestones[m_next_milestone_index]) {

        double milestone = m_milestones[m_next_milestone_index];
        m_next_milestone_index++;

        // Call the callback (note: holding lock, callback should be quick)
        m_progress_callback(milestone);
    }
}

// =========================================================================
// Work-Based Progress
// =========================================================================

void IBDState::SetTargetChainWork(const uint256& work)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_target_chain_work = work;
}

double IBDState::GetWorkProgress() const
{
    // Note: This is called both with and without lock held
    // When called internally, lock is already held

    if (m_target_chain_work.IsNull() || m_chain_work.IsNull()) {
        return 0.0;
    }

    // Compare chain works
    // For simplicity, use the low 64 bits for ratio calculation
    // This is approximate but sufficient for progress display
    uint64_t current = m_chain_work.GetUint64(0);
    uint64_t target = m_target_chain_work.GetUint64(0);

    if (target == 0) {
        return 0.0;
    }

    double progress = static_cast<double>(current) / static_cast<double>(target);
    return std::min(progress, 1.0);
}

void IBDState::SetUseWorkProgress(bool enabled)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_use_work_progress = enabled;
}

// =========================================================================
// Sync Speed Tracking
// =========================================================================

void IBDState::UpdateSyncSpeed(int newHeight)
{
    // Caller should already hold m_mutex

    auto now = std::chrono::steady_clock::now();

    if (!m_speed_initialized) {
        // First update - just record the baseline
        m_last_height_for_speed = newHeight;
        m_last_speed_update = now;
        m_speed_initialized = true;
        return;
    }

    // Calculate blocks synced and time elapsed
    int blocksSynced = newHeight - m_last_height_for_speed;
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        now - m_last_speed_update).count();

    // Only update if meaningful time has passed (at least 100ms)
    if (elapsed >= 100 && blocksSynced > 0) {
        double currentSpeed = static_cast<double>(blocksSynced) /
                              (static_cast<double>(elapsed) / 1000.0);

        // Apply exponential moving average
        if (m_ema_blocks_per_second == 0.0) {
            // First measurement
            m_ema_blocks_per_second = currentSpeed;
        } else {
            m_ema_blocks_per_second = EMA_ALPHA * currentSpeed +
                                       (1.0 - EMA_ALPHA) * m_ema_blocks_per_second;
        }

        m_last_height_for_speed = newHeight;
        m_last_speed_update = now;
    }
}

double IBDState::GetSyncSpeed() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_ema_blocks_per_second;
}

IBDState::SpeedStats IBDState::GetSpeedStats() const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    SpeedStats stats;
    stats.blocksPerSecond = m_ema_blocks_per_second;
    stats.blocksRemaining = std::max(0, m_best_peer_height - m_tip_height);

    if (m_ema_blocks_per_second > 0 && stats.blocksRemaining > 0) {
        // Round up to ensure at least 1 second when there are blocks remaining
        double eta = static_cast<double>(stats.blocksRemaining) / m_ema_blocks_per_second;
        stats.estimatedSecondsRemaining = std::max(int64_t{1}, static_cast<int64_t>(eta + 0.5));
    }

    return stats;
}

// =========================================================================
// Reset Capability
// =========================================================================

void IBDState::Reset()
{
    std::lock_guard<std::mutex> lock(m_mutex);

    logging::GetLogger().Debug(logging::Category::NET, "ibd.cpp:Reset",
        "Resetting IBD state (was inIBD=" + std::to_string(m_in_ibd.load()) +
        " everCompleted=" + std::to_string(m_ever_completed) + ")");

    // Reset state
    m_in_ibd = true;
    m_tip_time = 0;
    m_tip_height = 0;
    m_chain_work = uint256();
    m_best_peer_height = 0;
    m_headers_synced = false;
    m_have_peer_heights = false;

    // Reset timing
    m_ibd_start_time = std::chrono::steady_clock::now();
    m_ibd_end_time = std::chrono::steady_clock::time_point();
    m_ever_completed = false;

    // Reset milestones
    m_next_milestone_index = 0;

    // Reset speed tracking
    m_ema_blocks_per_second = 0.0;
    m_last_height_for_speed = 0;
    m_last_speed_update = std::chrono::steady_clock::now();
    m_speed_initialized = false;
}

bool IBDState::HasEverCompleted() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_ever_completed;
}

// =========================================================================
// Private Methods
// =========================================================================

void IBDState::Recalculate()
{
    // Already holding lock from caller

    // SECURITY: Once IBD has completed, never re-enter
    // This prevents flip-flopping during reorgs or when peers disconnect
    if (m_ever_completed) {
        return;  // Already exited IBD permanently
    }

    bool wasInIBD = m_in_ibd.load();

    // Conditions to exit IBD:
    // 1. Tip is recent (within max_tip_age)
    // 2. Chain work meets minimum
    // 3. Headers are synced (we know we're not missing blocks)

    bool tipRecent = TipIsRecent();
    bool meetsWork = MeetsMinimumWork();

    // SECURITY: For caughtUp, require actual peer data (m_best_peer_height >= 0)
    // to prevent premature IBD exit when we haven't heard from any peers yet.
    // We use m_have_peer_heights to track if we've received ANY peer height info,
    // which handles the case where all peers are at genesis (height 0).
    bool caughtUp = m_headers_synced &&
                    m_have_peer_heights &&
                    m_tip_height >= m_best_peer_height;

    // Special case for fresh chains: if we're at genesis (height 0) or very
    // early in the chain AND we're caught up with peers, we should exit IBD.
    // This handles the case where the genesis block timestamp is old (as it
    // should be, since genesis is created before launch), but we're actually
    // at the tip of a newly launched chain.
    //
    // IMPORTANT: freshChain now requires:
    // 1. Low tip height (genesis or near-genesis)
    // 2. We've heard from at least one peer (m_best_peer_height > 0)
    // 3. We're caught up (tip >= peer height AND headers synced)
    // This prevents premature IBD exit when we have no peer connectivity.
    bool freshChain = (m_tip_height <= 10) && caughtUp;

    // Exit IBD when conditions are met, OR when it's a fresh chain launch
    bool shouldBeInIBD = !((tipRecent && meetsWork && caughtUp) ||
                           (freshChain && meetsWork));

    logging::GetLogger().Debug(logging::Category::NET, "ibd.cpp:Recalculate",
        "IBD check: wasInIBD=" + std::to_string(wasInIBD) +
        " shouldBeInIBD=" + std::to_string(shouldBeInIBD) +
        " tipRecent=" + std::to_string(tipRecent) +
        " meetsWork=" + std::to_string(meetsWork) +
        " caughtUp=" + std::to_string(caughtUp) +
        " freshChain=" + std::to_string(freshChain) +
        " tipHeight=" + std::to_string(m_tip_height) +
        " bestPeerHeight=" + std::to_string(m_best_peer_height) +
        " headersSynced=" + std::to_string(m_headers_synced) +
        " havePeerHeights=" + std::to_string(m_have_peer_heights));

    // Only allow exiting IBD, never re-entering once completed
    if (wasInIBD && !shouldBeInIBD) {
        logging::GetLogger().Info(logging::Category::NET, "ibd.cpp:Recalculate",
            "Exiting IBD: tipHeight=" + std::to_string(m_tip_height) +
            " bestPeerHeight=" + std::to_string(m_best_peer_height) +
            " reason=" + (freshChain ? "freshChain" : "tipRecentAndCaughtUp"));
        m_in_ibd = false;
        m_ibd_end_time = std::chrono::steady_clock::now();
        m_ever_completed = true;

        // Trigger 100% milestone
        if (m_progress_callback) {
            // Ensure all remaining milestones are triggered
            while (m_next_milestone_index < m_milestones.size()) {
                m_progress_callback(m_milestones[m_next_milestone_index]);
                m_next_milestone_index++;
            }
            m_progress_callback(1.0);
        }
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

    // Use system_clock for absolute timestamp comparison
    auto now = std::chrono::system_clock::now();
    auto nowSeconds = std::chrono::duration_cast<std::chrono::seconds>(
        now.time_since_epoch()).count();
    int64_t tipAge = nowSeconds - m_tip_time;

    return tipAge < m_max_tip_age;
}

// SECURITY: Use Meyers' singleton pattern to avoid static initialization order fiasco
// The static local variable is initialized on first use and is thread-safe in C++11+
IBDState& GetIBDState()
{
    static IBDState instance;
    return instance;
}

} // namespace blocksync
