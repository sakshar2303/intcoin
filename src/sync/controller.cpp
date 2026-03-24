// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <sync/controller.h>
#include <util/logging.h>

#include <algorithm>
#include <chrono>

// Sync controller logging - use __VA_OPT__ for C++20 compliant variadic handling
#define LogSyncInfo(fmt, ...) \
    logging::GetLogger().Info(logging::Category::NET, __FILE__, \
        logging::FormatLogMessage(fmt __VA_OPT__(,) __VA_ARGS__))
#define LogSyncWarn(fmt, ...) \
    logging::GetLogger().Warning(logging::Category::NET, __FILE__, \
        logging::FormatLogMessage(fmt __VA_OPT__(,) __VA_ARGS__))
#define LogSyncDebug(fmt, ...) \
    logging::GetLogger().Debug(logging::Category::NET, __FILE__, \
        logging::FormatLogMessage(fmt __VA_OPT__(,) __VA_ARGS__))

namespace blocksync {

const char* SyncEventTypeToString(SyncEventType type) {
    switch (type) {
        case SyncEventType::NEW_BLOCK: return "NEW_BLOCK";
        case SyncEventType::BLOCK_CONNECTED: return "BLOCK_CONNECTED";
        case SyncEventType::BLOCK_DISCONNECTED: return "BLOCK_DISCONNECTED";
        case SyncEventType::HEADERS_RECEIVED: return "HEADERS_RECEIVED";
        case SyncEventType::HEADERS_VALIDATED: return "HEADERS_VALIDATED";
        case SyncEventType::PEER_CONNECTED: return "PEER_CONNECTED";
        case SyncEventType::PEER_DISCONNECTED: return "PEER_DISCONNECTED";
        case SyncEventType::IBD_STARTED: return "IBD_STARTED";
        case SyncEventType::IBD_COMPLETED: return "IBD_COMPLETED";
        case SyncEventType::SYNC_STARTED: return "SYNC_STARTED";
        case SyncEventType::SYNC_COMPLETED: return "SYNC_COMPLETED";
        case SyncEventType::SYNC_STALLED: return "SYNC_STALLED";
        case SyncEventType::STALE_TIP_DETECTED: return "STALE_TIP_DETECTED";
        case SyncEventType::REORG_DETECTED: return "REORG_DETECTED";
        case SyncEventType::REORG_COMPLETED: return "REORG_COMPLETED";
        case SyncEventType::ECLIPSE_SUSPECTED: return "ECLIPSE_SUSPECTED";
        case SyncEventType::CHECKPOINT_VIOLATION: return "CHECKPOINT_VIOLATION";
        default: return "UNKNOWN";
    }
}

const char* SyncHealthStatusToString(SyncHealthStatus status) {
    switch (status) {
        case SyncHealthStatus::HEALTHY: return "HEALTHY";
        case SyncHealthStatus::DEGRADED: return "DEGRADED";
        case SyncHealthStatus::UNHEALTHY: return "UNHEALTHY";
        case SyncHealthStatus::CRITICAL: return "CRITICAL";
        default: return "UNKNOWN";
    }
}

SyncController::SyncController()
    : m_start_time(std::chrono::steady_clock::now())
{
}

SyncController::~SyncController() {
    Shutdown();
}

void SyncController::Initialize(SyncManager& sync_manager,
                                 IBDState& ibd_state,
                                 StaleTipDetector& stale_detector,
                                 consensus::ForkProtection& fork_protection,
                                 const SyncControllerConfig& config) {
    if (m_initialized.load()) {
        return;
    }

    m_sync_manager = &sync_manager;
    m_ibd_state = &ibd_state;
    m_stale_detector = &stale_detector;
    m_fork_protection = &fork_protection;
    m_config = config;

    // Configure IBD state
    if (m_config.enable_ibd_tracking) {
        m_ibd_state->SetMinimumChainWork(m_config.minimum_chain_work);
        m_ibd_state->SetMaxTipAge(m_config.max_tip_age_seconds);
    }

    // Configure fork protection
    if (m_config.enable_fork_protection) {
        m_fork_protection->Initialize(m_config.fork_config);
    }

    m_start_time = std::chrono::steady_clock::now();
    m_last_recovery_time = m_start_time;
    m_initialized = true;
    m_shutdown = false;

    LogSyncInfo("SyncController: Initialized\n");

    // Dispatch initialization event
    auto event = CreateEvent(SyncEventType::IBD_STARTED, "SyncController initialized");
    DispatchEvent(event);
}

void SyncController::Configure(const SyncControllerConfig& config) {
    m_config = config;

    if (m_ibd_state && m_config.enable_ibd_tracking) {
        m_ibd_state->SetMinimumChainWork(m_config.minimum_chain_work);
        m_ibd_state->SetMaxTipAge(m_config.max_tip_age_seconds);
    }

    if (m_fork_protection && m_config.enable_fork_protection) {
        m_fork_protection->Initialize(m_config.fork_config);
    }
}

void SyncController::Shutdown() {
    if (!m_initialized.load() || m_shutdown.load()) {
        return;
    }

    m_shutdown = true;
    m_initialized = false;

    // Clear listeners
    {
        std::lock_guard<std::mutex> lock(m_listeners_mutex);
        m_event_listeners.clear();
    }

    LogSyncInfo("SyncController: Shutdown\n");
}

// ============ Unified Event Handling ============

void SyncController::OnNewBlock(const CBlock& block, int height, int64_t timestamp,
                                  const uint256& work, uint64_t peer_id) {
    if (!m_initialized.load()) {
        return;
    }

    const uint256 block_hash = block.GetHash();

    if (m_config.verbose_logging) {
        LogSyncDebug("SyncController: New block %s at height %d from peer %llu\n",
                    block_hash.GetHex().c_str(), height, (unsigned long long)peer_id);
    }

    // Track previous IBD state to detect transitions
    bool was_in_ibd = m_ibd_state ? m_ibd_state->IsInitialBlockDownload() : true;

    // Update IBD state
    if (m_ibd_state && m_config.enable_ibd_tracking) {
        m_ibd_state->UpdateTip(height, timestamp, work);
    }

    // Update stale tip detector
    if (m_stale_detector && m_config.enable_stale_tip_detection) {
        m_stale_detector->UpdateTip(height, timestamp);
        m_stale_detector->SetIBDActive(m_ibd_state ? m_ibd_state->IsInitialBlockDownload() : false);
    }

    // Update fork protection
    if (m_fork_protection && m_config.enable_fork_protection) {
        m_fork_protection->UpdateTip(block_hash, height, timestamp);
        if (peer_id != 0) {
            m_fork_protection->RecordBlockSource(static_cast<int64_t>(peer_id));
        }
    }

    // Process block in sync manager
    if (m_sync_manager) {
        m_sync_manager->ProcessBlock(peer_id, block);
    }

    // Update metrics
    {
        std::lock_guard<std::mutex> lock(m_metrics_mutex);
        m_metrics.total_blocks_downloaded++;
        m_metrics.blocks_connected++;
    }

    // Check for IBD completion
    bool now_in_ibd = m_ibd_state ? m_ibd_state->IsInitialBlockDownload() : false;
    if (was_in_ibd && !now_in_ibd) {
        auto event = CreateEvent(SyncEventType::IBD_COMPLETED,
                                  "Initial Block Download completed at height " + std::to_string(height));
        event.height = height;
        event.block_hash = block_hash;
        DispatchEvent(event);
        LogSyncInfo("SyncController: IBD completed at height %d\n", height);
    }

    // Dispatch block event
    auto event = CreateEvent(SyncEventType::NEW_BLOCK);
    event.block_hash = block_hash;
    event.height = height;
    event.peer_id = peer_id;
    DispatchEvent(event);

    // Reset recovery attempts on successful block
    {
        std::lock_guard<std::mutex> lock(m_recovery_mutex);
        m_recovery_attempts = 0;
    }
}

void SyncController::OnNewHeaders(const std::vector<CBlockHeader>& headers, uint64_t peer_id) {
    if (!m_initialized.load() || headers.empty()) {
        return;
    }

    if (m_config.verbose_logging) {
        LogSyncDebug("SyncController: Received %zu headers from peer %llu\n",
                    headers.size(), (unsigned long long)peer_id);
    }

    // Process headers in sync manager
    if (m_sync_manager) {
        m_sync_manager->ProcessHeaders(peer_id, headers);
    }

    // Update metrics
    {
        std::lock_guard<std::mutex> lock(m_metrics_mutex);
        m_metrics.headers_validated += static_cast<int>(headers.size());
    }

    // Dispatch event
    auto event = CreateEvent(SyncEventType::HEADERS_RECEIVED);
    event.peer_id = peer_id;
    event.details = std::to_string(headers.size()) + " headers";
    DispatchEvent(event);
}

void SyncController::OnPeerConnected(uint64_t peer_id, int height, const uint256& best_hash) {
    if (!m_initialized.load()) {
        return;
    }

    LogSyncInfo("SyncController: Peer %llu connected at height %d\n",
               (unsigned long long)peer_id, height);

    // Register with sync manager
    if (m_sync_manager) {
        m_sync_manager->RegisterPeer(peer_id, height, best_hash);
        m_sync_manager->GetPeerScorer().RegisterPeer(peer_id);
    }

    // Update IBD state with new peer height
    if (m_ibd_state && m_config.enable_ibd_tracking) {
        m_ibd_state->UpdateBestPeerHeight(height);
    }

    // Update stale tip detector
    if (m_stale_detector && m_config.enable_stale_tip_detection) {
        m_stale_detector->UpdateBestPeerHeight(height);
    }

    // Track peer
    {
        std::lock_guard<std::mutex> lock(m_peer_mutex);
        m_connected_peers.push_back(peer_id);
    }

    // Update metrics
    {
        std::lock_guard<std::mutex> lock(m_metrics_mutex);
        m_metrics.total_peers_connected++;
        m_metrics.current_peer_count++;
    }

    // Dispatch event
    auto event = CreateEvent(SyncEventType::PEER_CONNECTED);
    event.peer_id = peer_id;
    event.height = height;
    DispatchEvent(event);
}

void SyncController::OnPeerDisconnected(uint64_t peer_id) {
    if (!m_initialized.load()) {
        return;
    }

    LogSyncInfo("SyncController: Peer %llu disconnected\n", (unsigned long long)peer_id);

    // Unregister from sync manager
    if (m_sync_manager) {
        m_sync_manager->UnregisterPeer(peer_id);
    }

    // Remove from peer tracking
    {
        std::lock_guard<std::mutex> lock(m_peer_mutex);
        auto it = std::find(m_connected_peers.begin(), m_connected_peers.end(), peer_id);
        if (it != m_connected_peers.end()) {
            m_connected_peers.erase(it);
        }
    }

    // Update metrics
    {
        std::lock_guard<std::mutex> lock(m_metrics_mutex);
        m_metrics.total_peers_disconnected++;
        if (m_metrics.current_peer_count > 0) {
            m_metrics.current_peer_count--;
        }
    }

    // Dispatch event
    auto event = CreateEvent(SyncEventType::PEER_DISCONNECTED);
    event.peer_id = peer_id;
    DispatchEvent(event);
}

// ============ Coordinated Recovery ============

void SyncController::OnStaleTipDetected(StaleTipReason reason) {
    if (!m_initialized.load()) {
        return;
    }

    LogSyncWarn("SyncController: Stale tip detected - %s\n", StaleTipReasonToString(reason));

    // Update metrics
    {
        std::lock_guard<std::mutex> lock(m_metrics_mutex);
        m_metrics.stale_tip_detections++;
    }

    // Dispatch event
    auto event = CreateEvent(SyncEventType::STALE_TIP_DETECTED);
    event.details = StaleTipReasonToString(reason);
    DispatchEvent(event);

    // Attempt recovery if enabled
    if (m_config.auto_recovery_enabled) {
        AttemptRecovery(reason);
    }
}

consensus::ForkResult SyncController::OnReorgDetected(const uint256& old_tip, int old_height,
                                                        const uint256& new_tip, int new_height,
                                                        int fork_height) {
    if (!m_initialized.load()) {
        return consensus::ForkResult::OK;
    }

    int reorg_depth = old_height - fork_height;

    LogSyncInfo("SyncController: Reorg detected - depth %d, old tip %s, new tip %s\n",
               reorg_depth, old_tip.GetHex().c_str(), new_tip.GetHex().c_str());

    // Dispatch reorg detection event
    auto event = CreateEvent(SyncEventType::REORG_DETECTED);
    event.block_hash = new_tip;
    event.height = new_height;
    event.reorg_depth = reorg_depth;
    event.details = "Reorg from " + old_tip.GetHex().substr(0, 16) + "... to " +
                    new_tip.GetHex().substr(0, 16) + "...";
    DispatchEvent(event);

    // Validate with fork protection
    consensus::ForkResult result = consensus::ForkResult::OK;
    if (m_fork_protection && m_config.enable_fork_protection) {
        result = m_fork_protection->ValidateReorg(old_tip, old_height,
                                                   new_tip, new_height,
                                                   fork_height);
    }

    // Update metrics
    {
        std::lock_guard<std::mutex> lock(m_metrics_mutex);
        m_metrics.total_reorgs++;
        if (reorg_depth > m_metrics.max_reorg_depth) {
            m_metrics.max_reorg_depth = reorg_depth;
        }
        if (result == consensus::ForkResult::OK || result == consensus::ForkResult::SHALLOW_REORG) {
            m_metrics.shallow_reorgs++;
        } else if (result == consensus::ForkResult::DEEP_REORG_DETECTED) {
            m_metrics.deep_reorgs++;
        } else if (result == consensus::ForkResult::DEEP_REORG_REJECTED) {
            m_metrics.rejected_reorgs++;
        } else if (result == consensus::ForkResult::CHECKPOINT_VIOLATION) {
            m_metrics.checkpoint_violations++;
        }
    }

    // Handle checkpoint violation
    if (result == consensus::ForkResult::CHECKPOINT_VIOLATION) {
        auto cp_event = CreateEvent(SyncEventType::CHECKPOINT_VIOLATION);
        cp_event.block_hash = new_tip;
        cp_event.height = new_height;
        DispatchEvent(cp_event);
    }

    return result;
}

void SyncController::OnSyncStalled() {
    if (!m_initialized.load()) {
        return;
    }

    LogSyncWarn("SyncController: Sync stalled\n");

    // Check stalls in sync manager
    if (m_sync_manager) {
        m_sync_manager->CheckStalls();
    }

    // Dispatch event
    auto event = CreateEvent(SyncEventType::SYNC_STALLED);
    DispatchEvent(event);

    // Check for stale tip
    if (m_stale_detector && m_config.enable_stale_tip_detection) {
        StaleTipReason reason = m_stale_detector->CheckStaleTip();
        if (reason != StaleTipReason::NOT_STALE) {
            OnStaleTipDetected(reason);
        }
    }
}

void SyncController::SetRecoveryCallback(RecoveryCallback callback) {
    std::lock_guard<std::mutex> lock(m_recovery_mutex);
    m_recovery_callback = std::move(callback);
}

// ============ Health Monitoring ============

SyncHealth SyncController::GetSyncHealth() const {
    SyncHealth health;

    if (!m_initialized.load()) {
        health.status = SyncHealthStatus::CRITICAL;
        health.status_message = "SyncController not initialized";
        return health;
    }

    // IBD state
    if (m_ibd_state) {
        auto stats = m_ibd_state->GetStats();
        health.in_ibd = stats.inIBD;
        health.ibd_progress = stats.progress;
        health.ibd_duration_seconds = stats.ibdDuration;
        health.tip_height = stats.tipHeight;
        health.tip_age_seconds = stats.tipAge;
        health.best_peer_height = stats.bestPeerHeight;
        health.headers_synced = stats.headersSynced;
    }

    // Peer state
    {
        std::lock_guard<std::mutex> lock(m_peer_mutex);
        health.peer_count = m_connected_peers.size();
    }

    // Sync state
    if (m_sync_manager) {
        health.sync_state = m_sync_manager->GetState();
        auto progress = m_sync_manager->GetProgress();
        health.blocks_remaining = progress.targetHeight - progress.blockHeight;
        if (health.blocks_remaining < 0) health.blocks_remaining = 0;
    }

    // Stale tip state
    if (m_stale_detector && m_config.enable_stale_tip_detection) {
        health.stale_reason = m_stale_detector->CheckStaleTip();
        health.tip_is_stale = (health.stale_reason != StaleTipReason::NOT_STALE);
    }

    // Reorg state
    if (m_fork_protection && m_config.enable_fork_protection) {
        auto fork_stats = m_fork_protection->GetStats();
        health.recent_reorg_count = static_cast<int>(fork_stats.total_reorgs);
        health.max_reorg_depth = fork_stats.max_reorg_seen;
        health.eclipse_suspected = (m_fork_protection->CheckEclipseAttack() ==
                                     consensus::ForkResult::ECLIPSE_SUSPECTED);
    }

    // Uptime
    auto now = std::chrono::steady_clock::now();
    health.uptime_seconds = std::chrono::duration_cast<std::chrono::seconds>(
        now - m_start_time).count();

    // Determine overall status
    health.status = DetermineHealthStatus();

    // Build status message
    if (health.status == SyncHealthStatus::HEALTHY) {
        if (health.in_ibd) {
            health.status_message = "IBD in progress: " +
                                     std::to_string(static_cast<int>(health.ibd_progress * 100)) + "%";
        } else {
            health.status_message = "Fully synced";
        }
    } else if (health.status == SyncHealthStatus::DEGRADED) {
        if (health.tip_is_stale) {
            health.status_message = "Tip is stale";
        } else if (health.peer_count < 3) {
            health.status_message = "Low peer count";
        } else {
            health.status_message = "Minor sync issues";
        }
    } else if (health.status == SyncHealthStatus::UNHEALTHY) {
        if (health.eclipse_suspected) {
            health.status_message = "Eclipse attack suspected";
        } else if (health.tip_is_stale) {
            health.status_message = "Chain sync stalled";
        } else {
            health.status_message = "Sync problems detected";
        }
    } else {
        health.status_message = "Critical sync failure";
    }

    return health;
}

bool SyncController::IsHealthy() const {
    return GetHealthStatus() == SyncHealthStatus::HEALTHY;
}

SyncHealthStatus SyncController::GetHealthStatus() const {
    return DetermineHealthStatus();
}

// ============ Metrics ============

ControllerMetrics SyncController::GetAggregatedMetrics() const {
    std::lock_guard<std::mutex> lock(m_metrics_mutex);

    ControllerMetrics metrics = m_metrics;

    // Calculate derived metrics
    auto now = std::chrono::steady_clock::now();
    auto duration = std::chrono::duration_cast<std::chrono::seconds>(
        now - m_start_time).count();

    if (duration > 0 && metrics.total_blocks_downloaded > 0) {
        metrics.avg_blocks_per_second = static_cast<double>(metrics.total_blocks_downloaded) /
                                         static_cast<double>(duration);
    }

    return metrics;
}

void SyncController::ResetMetrics() {
    std::lock_guard<std::mutex> lock(m_metrics_mutex);
    m_metrics = ControllerMetrics{};
}

// ============ Event Dispatch ============

size_t SyncController::AddEventListener(EventCallback callback) {
    std::lock_guard<std::mutex> lock(m_listeners_mutex);
    size_t id = m_next_listener_id++;
    m_event_listeners.emplace_back(id, std::move(callback));
    return id;
}

void SyncController::RemoveEventListener(size_t listener_id) {
    std::lock_guard<std::mutex> lock(m_listeners_mutex);
    auto it = std::find_if(m_event_listeners.begin(), m_event_listeners.end(),
                           [listener_id](const auto& pair) { return pair.first == listener_id; });
    if (it != m_event_listeners.end()) {
        m_event_listeners.erase(it);
    }
}

// ============ Convenience Methods ============

bool SyncController::IsInIBD() const {
    return m_ibd_state ? m_ibd_state->IsInitialBlockDownload() : true;
}

double SyncController::GetSyncProgress() const {
    if (m_ibd_state) {
        return m_ibd_state->GetProgress();
    }
    return 0.0;
}

SyncState SyncController::GetSyncState() const {
    if (m_sync_manager) {
        return m_sync_manager->GetState();
    }
    return SyncState::IDLE;
}

bool SyncController::IsTipStale() const {
    if (m_stale_detector && m_config.enable_stale_tip_detection) {
        return m_stale_detector->IsStale();
    }
    return false;
}

void SyncController::PeriodicCheck() {
    if (!m_initialized.load()) {
        return;
    }

    // Check for stale tips
    if (m_stale_detector && m_config.enable_stale_tip_detection) {
        StaleTipReason reason = m_stale_detector->CheckStaleTip();
        if (reason != StaleTipReason::NOT_STALE) {
            OnStaleTipDetected(reason);
        }
    }

    // Check for eclipse attacks
    if (m_fork_protection && m_config.enable_fork_protection) {
        auto result = m_fork_protection->CheckEclipseAttack();
        if (result == consensus::ForkResult::ECLIPSE_SUSPECTED) {
            std::lock_guard<std::mutex> lock(m_metrics_mutex);
            m_metrics.eclipse_detections++;

            auto event = CreateEvent(SyncEventType::ECLIPSE_SUSPECTED);
            DispatchEvent(event);
        }
    }

    // Check stalls in sync manager
    if (m_sync_manager) {
        m_sync_manager->CheckStalls();
    }
}

// ============ Private Methods ============

void SyncController::DispatchEvent(const SyncEvent& event) {
    // Copy listeners while holding lock, then invoke without lock
    std::vector<EventCallback> callbacks;
    {
        std::lock_guard<std::mutex> lock(m_listeners_mutex);
        callbacks.reserve(m_event_listeners.size());
        for (const auto& pair : m_event_listeners) {
            callbacks.push_back(pair.second);
        }
    }

    for (const auto& callback : callbacks) {
        try {
            callback(event);
        } catch (...) {
            // Don't let listener exceptions propagate
        }
    }

    if (m_config.verbose_logging) {
        LogSyncDebug("SyncController: Dispatched event %s\n",
                    SyncEventTypeToString(event.type));
    }
}

SyncEvent SyncController::CreateEvent(SyncEventType type, const std::string& details) const {
    SyncEvent event;
    event.type = type;
    event.timestamp = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    event.details = details;
    return event;
}

SyncHealthStatus SyncController::DetermineHealthStatus() const {
    if (!m_initialized.load()) {
        return SyncHealthStatus::CRITICAL;
    }

    // Check for critical conditions
    size_t peer_count = 0;
    {
        std::lock_guard<std::mutex> lock(m_peer_mutex);
        peer_count = m_connected_peers.size();
    }

    if (peer_count == 0) {
        return SyncHealthStatus::CRITICAL;
    }

    // Check for eclipse attack
    if (m_fork_protection && m_config.enable_fork_protection) {
        if (m_fork_protection->CheckEclipseAttack() == consensus::ForkResult::ECLIPSE_SUSPECTED) {
            return SyncHealthStatus::UNHEALTHY;
        }
    }

    // Check for stale tip
    if (m_stale_detector && m_config.enable_stale_tip_detection) {
        StaleTipReason reason = m_stale_detector->CheckStaleTip();
        if (reason == StaleTipReason::NO_PROGRESS) {
            return SyncHealthStatus::UNHEALTHY;
        }
        if (reason != StaleTipReason::NOT_STALE) {
            return SyncHealthStatus::DEGRADED;
        }
    }

    // Check peer count
    if (peer_count < 3) {
        return SyncHealthStatus::DEGRADED;
    }

    return SyncHealthStatus::HEALTHY;
}

void SyncController::AttemptRecovery(StaleTipReason reason) {
    std::lock_guard<std::mutex> lock(m_recovery_mutex);

    // Check recovery interval
    auto now = std::chrono::steady_clock::now();
    auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(
        now - m_last_recovery_time).count();

    if (elapsed < m_config.stale_tip_recovery_interval_seconds) {
        return; // Too soon to try again
    }

    // Check max attempts
    if (m_recovery_attempts >= m_config.max_recovery_attempts) {
        LogSyncWarn("SyncController: Max recovery attempts (%d) reached\n",
                   m_config.max_recovery_attempts);
        return;
    }

    m_recovery_attempts++;
    m_last_recovery_time = now;

    LogSyncInfo("SyncController: Attempting recovery (attempt %d/%d) for %s\n",
               m_recovery_attempts, m_config.max_recovery_attempts,
               StaleTipReasonToString(reason));

    // Call recovery callback if set
    if (m_recovery_callback) {
        m_recovery_callback(reason);
    }

    // Reset stale tip detector
    if (m_stale_detector) {
        m_stale_detector->Reset();
    }
}

// ============ Global Instance ============

namespace {
    std::unique_ptr<SyncController> g_sync_controller;
    std::mutex g_sync_controller_mutex;
}

SyncController& GetSyncController() {
    std::lock_guard<std::mutex> lock(g_sync_controller_mutex);
    if (!g_sync_controller) {
        g_sync_controller = std::make_unique<SyncController>();
    }
    return *g_sync_controller;
}

void InitializeSyncController(SyncManager& sync_manager,
                               IBDState& ibd_state,
                               StaleTipDetector& stale_detector,
                               consensus::ForkProtection& fork_protection,
                               const SyncControllerConfig& config) {
    GetSyncController().Initialize(sync_manager, ibd_state, stale_detector,
                                    fork_protection, config);
}

void ShutdownSyncController() {
    std::lock_guard<std::mutex> lock(g_sync_controller_mutex);
    if (g_sync_controller) {
        g_sync_controller->Shutdown();
        g_sync_controller.reset();
    }
}

} // namespace blocksync
