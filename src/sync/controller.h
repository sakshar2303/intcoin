// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_SYNC_CONTROLLER_H
#define INTCOIN_SYNC_CONTROLLER_H

#include <sync/ibd.h>
#include <sync/staletip.h>
#include <sync/syncman.h>
#include <consensus/fork.h>
#include <primitives/block.h>
#include <primitives/uint256.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace blocksync {

/**
 * Sync event types for unified event handling.
 */
enum class SyncEventType {
    // Block events
    NEW_BLOCK,              // New block received
    BLOCK_CONNECTED,        // Block connected to chain
    BLOCK_DISCONNECTED,     // Block disconnected (reorg)

    // Header events
    HEADERS_RECEIVED,       // Headers received from peer
    HEADERS_VALIDATED,      // Headers passed validation

    // Peer events
    PEER_CONNECTED,         // New peer connected
    PEER_DISCONNECTED,      // Peer disconnected

    // State change events
    IBD_STARTED,            // Entered IBD
    IBD_COMPLETED,          // Exited IBD
    SYNC_STARTED,           // Sync started
    SYNC_COMPLETED,         // Sync completed
    SYNC_STALLED,           // Sync stalled

    // Problem events
    STALE_TIP_DETECTED,     // Chain tip is stale
    REORG_DETECTED,         // Chain reorganization detected
    REORG_COMPLETED,        // Chain reorganization completed
    ECLIPSE_SUSPECTED,      // Possible eclipse attack
    CHECKPOINT_VIOLATION,   // Block violates checkpoint
};

/**
 * Convert SyncEventType to string.
 */
const char* SyncEventTypeToString(SyncEventType type);

/**
 * Sync event data passed to event callbacks.
 */
struct SyncEvent {
    SyncEventType type;
    int64_t timestamp{0};
    std::optional<uint256> block_hash;
    std::optional<int> height;
    std::optional<uint64_t> peer_id;
    std::optional<int> reorg_depth;
    std::string details;
};

/**
 * Sync health status.
 */
enum class SyncHealthStatus {
    HEALTHY,        // Everything is working normally
    DEGRADED,       // Minor issues, sync continuing
    UNHEALTHY,      // Major issues, sync may be stalled
    CRITICAL,       // Critical issues, immediate attention needed
};

/**
 * Convert SyncHealthStatus to string.
 */
const char* SyncHealthStatusToString(SyncHealthStatus status);

/**
 * Comprehensive sync health information.
 */
struct SyncHealth {
    SyncHealthStatus status{SyncHealthStatus::HEALTHY};
    std::string status_message;

    // IBD state
    bool in_ibd{true};
    double ibd_progress{0.0};
    int64_t ibd_duration_seconds{0};

    // Chain state
    int tip_height{0};
    int64_t tip_age_seconds{0};
    int best_peer_height{0};
    bool headers_synced{false};

    // Peer state
    size_t peer_count{0};
    size_t active_sync_peers{0};

    // Stale tip state
    bool tip_is_stale{false};
    StaleTipReason stale_reason{StaleTipReason::NOT_STALE};

    // Reorg state
    int recent_reorg_count{0};
    int max_reorg_depth{0};
    bool eclipse_suspected{false};

    // Sync state
    SyncState sync_state{SyncState::IDLE};
    int blocks_remaining{0};

    // Overall metrics
    int64_t uptime_seconds{0};
};

/**
 * Aggregated metrics from all sync components.
 */
struct ControllerMetrics {
    // IBD metrics
    int64_t total_blocks_downloaded{0};
    double avg_blocks_per_second{0.0};

    // Header metrics
    int headers_validated{0};
    int headers_rejected{0};

    // Peer metrics
    int64_t total_peers_connected{0};
    int64_t total_peers_disconnected{0};
    int current_peer_count{0};

    // Block metrics
    int64_t blocks_connected{0};
    int64_t blocks_disconnected{0};

    // Reorg metrics
    int64_t total_reorgs{0};
    int64_t shallow_reorgs{0};
    int64_t deep_reorgs{0};
    int64_t rejected_reorgs{0};
    int max_reorg_depth{0};

    // Stale tip metrics
    int stale_tip_detections{0};

    // Error metrics
    int checkpoint_violations{0};
    int eclipse_detections{0};
};

/**
 * Configuration for SyncController.
 */
struct SyncControllerConfig {
    // Component enable flags
    bool enable_ibd_tracking{true};
    bool enable_stale_tip_detection{true};
    bool enable_fork_protection{true};

    // IBD settings
    uint256 minimum_chain_work;
    int64_t max_tip_age_seconds{86400}; // 24 hours

    // Stale tip settings (uses defaults from staletip.h)

    // Fork protection settings (uses defaults from fork.h)
    consensus::ForkProtectionConfig fork_config;

    // Recovery settings
    bool auto_recovery_enabled{true};
    int stale_tip_recovery_interval_seconds{60};
    int max_recovery_attempts{3};

    // Logging
    bool verbose_logging{false};
};

/**
 * SyncController coordinates all sync components in INTcoin.
 *
 * This class provides:
 * - Single entry point for sync operations
 * - Unified event handling and logging
 * - Coordinated recovery from sync problems
 * - Comprehensive health monitoring
 * - Metrics aggregation
 *
 * Thread Safety: All public methods are thread-safe.
 *
 * LOCK ORDERING:
 * When holding m_mutex, do not call external component methods that may
 * acquire their own locks. Instead, release m_mutex first or use the
 * lock-free atomic members where possible.
 */
class SyncController {
public:
    /**
     * Event callback type.
     */
    using EventCallback = std::function<void(const SyncEvent&)>;

    /**
     * Recovery action callback type.
     * Called when recovery action is needed.
     */
    using RecoveryCallback = std::function<void(StaleTipReason reason)>;

    SyncController();
    ~SyncController();

    // Non-copyable
    SyncController(const SyncController&) = delete;
    SyncController& operator=(const SyncController&) = delete;

    /**
     * Initialize with components and configuration.
     *
     * All components must outlive the SyncController.
     *
     * @param sync_manager  SyncManager instance
     * @param ibd_state     IBDState instance
     * @param stale_detector StaleTipDetector instance
     * @param fork_protection ForkProtection instance
     * @param config        Configuration
     */
    void Initialize(SyncManager& sync_manager,
                    IBDState& ibd_state,
                    StaleTipDetector& stale_detector,
                    consensus::ForkProtection& fork_protection,
                    const SyncControllerConfig& config);

    /**
     * Update configuration at runtime.
     */
    void Configure(const SyncControllerConfig& config);

    /**
     * Shutdown the controller.
     */
    void Shutdown();

    /**
     * Check if controller is initialized.
     */
    bool IsInitialized() const { return m_initialized.load(); }

    // ============ Unified Event Handling ============

    /**
     * Handle new block received.
     *
     * Updates all components with new block information.
     *
     * @param block     The new block
     * @param height    Block height
     * @param timestamp Block timestamp
     * @param work      Cumulative chain work
     * @param peer_id   Peer that sent the block (0 if local)
     */
    void OnNewBlock(const CBlock& block, int height, int64_t timestamp,
                    const uint256& work, uint64_t peer_id = 0);

    /**
     * Handle new headers received.
     *
     * @param headers   Vector of block headers
     * @param peer_id   Peer that sent the headers
     */
    void OnNewHeaders(const std::vector<CBlockHeader>& headers, uint64_t peer_id);

    /**
     * Handle peer connected.
     *
     * @param peer_id    Peer identifier
     * @param height     Peer's best height
     * @param best_hash  Peer's best block hash
     */
    void OnPeerConnected(uint64_t peer_id, int height, const uint256& best_hash);

    /**
     * Handle peer disconnected.
     *
     * @param peer_id  Peer identifier
     */
    void OnPeerDisconnected(uint64_t peer_id);

    // ============ Coordinated Recovery ============

    /**
     * Handle stale tip detected.
     *
     * Triggers coordinated recovery actions.
     */
    void OnStaleTipDetected(StaleTipReason reason);

    /**
     * Handle reorg detected.
     *
     * Validates reorg and updates all components.
     *
     * @param old_tip       Previous chain tip
     * @param old_height    Previous height
     * @param new_tip       New chain tip
     * @param new_height    New height
     * @param fork_height   Height where chains diverge
     * @return Result of reorg validation
     */
    consensus::ForkResult OnReorgDetected(const uint256& old_tip, int old_height,
                                          const uint256& new_tip, int new_height,
                                          int fork_height);

    /**
     * Handle sync stalled.
     *
     * Coordinates timeout handling and recovery.
     */
    void OnSyncStalled();

    /**
     * Set recovery callback.
     *
     * Called when recovery action is needed (e.g., request headers from peers).
     */
    void SetRecoveryCallback(RecoveryCallback callback);

    // ============ Health Monitoring ============

    /**
     * Get comprehensive sync health status.
     */
    SyncHealth GetSyncHealth() const;

    /**
     * Quick check if sync is healthy.
     */
    bool IsHealthy() const;

    /**
     * Get health status enum.
     */
    SyncHealthStatus GetHealthStatus() const;

    // ============ Metrics ============

    /**
     * Get aggregated metrics from all components.
     */
    ControllerMetrics GetAggregatedMetrics() const;

    /**
     * Reset metrics counters.
     */
    void ResetMetrics();

    // ============ Event Dispatch ============

    /**
     * Add event listener.
     *
     * @param callback  Callback to invoke on events
     * @return Listener ID (for removal)
     */
    size_t AddEventListener(EventCallback callback);

    /**
     * Remove event listener.
     *
     * @param listener_id  ID returned from AddEventListener
     */
    void RemoveEventListener(size_t listener_id);

    // ============ Component Access ============

    /**
     * Get SyncManager reference.
     */
    SyncManager* GetSyncManager() { return m_sync_manager; }

    /**
     * Get IBDState reference.
     */
    IBDState* GetIBDState() { return m_ibd_state; }

    /**
     * Get StaleTipDetector reference.
     */
    StaleTipDetector* GetStaleTipDetector() { return m_stale_detector; }

    /**
     * Get ForkProtection reference.
     */
    consensus::ForkProtection* GetForkProtection() { return m_fork_protection; }

    // ============ Convenience Methods ============

    /**
     * Check if in Initial Block Download.
     */
    bool IsInIBD() const;

    /**
     * Get sync progress (0.0 to 1.0).
     */
    double GetSyncProgress() const;

    /**
     * Get current sync state.
     */
    SyncState GetSyncState() const;

    /**
     * Check if tip is stale.
     */
    bool IsTipStale() const;

    /**
     * Check for periodic maintenance.
     *
     * Should be called periodically (e.g., once per minute).
     * Checks for stale tips, performs recovery if needed.
     */
    void PeriodicCheck();

private:
    /**
     * Dispatch event to all listeners.
     */
    void DispatchEvent(const SyncEvent& event);

    /**
     * Create event from common parameters.
     */
    SyncEvent CreateEvent(SyncEventType type, const std::string& details = "") const;

    /**
     * Update internal metrics.
     */
    void UpdateMetrics();

    /**
     * Determine health status from current state.
     */
    SyncHealthStatus DetermineHealthStatus() const;

    /**
     * Attempt recovery from stale state.
     */
    void AttemptRecovery(StaleTipReason reason);

    // Component references (not owned)
    SyncManager* m_sync_manager{nullptr};
    IBDState* m_ibd_state{nullptr};
    StaleTipDetector* m_stale_detector{nullptr};
    consensus::ForkProtection* m_fork_protection{nullptr};

    // Configuration
    SyncControllerConfig m_config;

    // State
    std::atomic<bool> m_initialized{false};
    std::atomic<bool> m_shutdown{false};
    std::chrono::steady_clock::time_point m_start_time;

    // Metrics (protected by m_metrics_mutex)
    mutable std::mutex m_metrics_mutex;
    ControllerMetrics m_metrics;

    // Event listeners (protected by m_listeners_mutex)
    mutable std::mutex m_listeners_mutex;
    std::vector<std::pair<size_t, EventCallback>> m_event_listeners;
    std::atomic<size_t> m_next_listener_id{0};

    // Recovery state (protected by m_recovery_mutex)
    std::mutex m_recovery_mutex;
    int m_recovery_attempts{0};
    std::chrono::steady_clock::time_point m_last_recovery_time;
    RecoveryCallback m_recovery_callback;

    // Peer tracking (protected by m_peer_mutex)
    mutable std::mutex m_peer_mutex;
    std::vector<uint64_t> m_connected_peers;
};

/**
 * Global SyncController instance.
 */
SyncController& GetSyncController();

/**
 * Initialize the global SyncController.
 *
 * Must be called before using GetSyncController().
 *
 * @param sync_manager    SyncManager instance
 * @param ibd_state       IBDState instance
 * @param stale_detector  StaleTipDetector instance
 * @param fork_protection ForkProtection instance
 * @param config          Configuration
 */
void InitializeSyncController(SyncManager& sync_manager,
                               IBDState& ibd_state,
                               StaleTipDetector& stale_detector,
                               consensus::ForkProtection& fork_protection,
                               const SyncControllerConfig& config);

/**
 * Shutdown the global SyncController.
 */
void ShutdownSyncController();

} // namespace blocksync

#endif // INTCOIN_SYNC_CONTROLLER_H
