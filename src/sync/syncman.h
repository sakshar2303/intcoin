// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_SYNC_SYNCMAN_H
#define INTCOIN_SYNC_SYNCMAN_H

#include <sync/headerchain.h>
#include <sync/ibd.h>
#include <sync/peerscore.h>
#include <net/protocol.h>
#include <primitives/block.h>
#include <primitives/uint256.h>

#include <atomic>
#include <chrono>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <thread>
#include <vector>

namespace blocksync {

/**
 * Type alias for peer IDs used in sync.
 * Using uint64_t for consistency with existing code; net::NodeId is int64_t.
 */
using NodeId = uint64_t;

// ============================================================================
// Sync Peer Stall Detection Constants
// ============================================================================

/**
 * Default timeout for detecting a stalled block download from sync peer.
 * This is the initial timeout; exponential backoff increases it on retries.
 * Reference: Headers-first sync protection principles.
 */
static constexpr auto BLOCK_STALLING_TIMEOUT_DEFAULT = std::chrono::seconds(2);

/**
 * Maximum timeout for stall detection after exponential backoff.
 * Prevents indefinite waits while allowing slow peers reasonable time.
 */
static constexpr auto BLOCK_STALLING_TIMEOUT_MAX = std::chrono::seconds(64);

/**
 * Base timeout for headers download phase.
 * Total timeout = base + (headers_to_fetch * per_header).
 */
static constexpr auto HEADERS_DOWNLOAD_TIMEOUT_BASE = std::chrono::minutes(15);

/**
 * Additional timeout per header expected during download.
 * Accounts for network latency proportional to data volume.
 */
static constexpr auto HEADERS_DOWNLOAD_TIMEOUT_PER_HEADER = std::chrono::milliseconds(1);

/**
 * Expected response time for a headers request.
 * If no headers arrive within this time, the peer is considered unresponsive.
 */
static constexpr auto HEADERS_RESPONSE_TIME = std::chrono::minutes(2);

/**
 * Synchronization state.
 */
enum class SyncState {
    IDLE,               // Not syncing
    HEADERS_DOWNLOAD,   // Downloading headers (header-first)
    BLOCKS_DOWNLOAD,    // Downloading blocks
    COMPLETE,           // Fully synced
};

/**
 * Convert sync state to string.
 */
const char* SyncStateToString(SyncState state);

/**
 * Progress information during sync.
 */
struct SyncProgress {
    SyncState state{SyncState::IDLE};
    int headerHeight{0};        // Current header height
    int blockHeight{0};         // Current block height
    int targetHeight{0};        // Target height (peer's best)
    double progress{0.0};       // 0.0 to 1.0
    std::chrono::steady_clock::time_point startTime;
    std::chrono::steady_clock::time_point lastBlockTime;
};

/**
 * Sync performance metrics.
 */
struct SyncMetrics {
    // Throughput
    double headersPerSecond{0.0};
    double blocksPerSecond{0.0};
    uint64_t totalHeadersReceived{0};
    uint64_t totalBlocksReceived{0};

    // Peer contribution
    std::map<uint64_t, double> peerContributionPercent;

    // Timing
    std::chrono::steady_clock::time_point startTime;
    std::chrono::milliseconds elapsedTime{0};

    // Stall stats
    uint64_t totalStalls{0};
    uint64_t retriesAttempted{0};
    uint64_t retriesSucceeded{0};
};

/**
 * Stall statistics.
 */
struct StallStats {
    uint64_t totalStalls{0};
    uint64_t currentStalls{0};
    uint64_t retriesAttempted{0};
    uint64_t retriesSucceeded{0};
    std::chrono::steady_clock::time_point lastStallTime;
};

/**
 * A block download request.
 */
struct BlockDownloadRequest {
    uint256 hash;
    int height;
    uint64_t peerId;
    std::chrono::steady_clock::time_point requestTime;
    int attempts{0};
    std::chrono::milliseconds backoffDelay{0};  // Current backoff delay
    std::chrono::steady_clock::time_point nextRetryTime;  // When to retry
};

/**
 * Peer sync state.
 */
struct PeerSyncState {
    uint64_t peerId{0};
    int startHeight{0};         // Height when we connected
    int bestHeight{0};          // Peer's best height
    uint256 bestHash;           // Peer's best hash
    bool sentGetHeaders{false}; // Have we sent getheaders?
    bool headersSync{false};    // Are we syncing headers from this peer?
    std::chrono::steady_clock::time_point lastHeaderTime;
    std::vector<uint256> blocksInFlight;  // Blocks requested from this peer

    // Connection type
    bool isOutbound{false};     // Outbound connections are more trustworthy
    uint64_t nServices{0};      // Service flags (NODE_NETWORK, etc.)

    // Announcement mode
    AnnouncementMode announcementMode{AnnouncementMode::HEADERS};
    bool sentSendHeaders{false};     // We sent SENDHEADERS to this peer
    bool peerWantsHeaders{false};    // Peer sent SENDHEADERS to us
    bool supportsCompactBlocks{false};
    bool isHighBandwidth{false};     // High-bandwidth compact block relay

    // Request timing for scoring
    std::chrono::steady_clock::time_point lastRequestTime;

    // Latency tracking for adaptive timeouts
    std::chrono::microseconds latencyEMA{0};  // Exponential moving average
    uint64_t latencySamples{0};

    // Multi-peer header sync
    int headerRangeStart{-1};   // Start of header range being synced (-1 = not assigned)
    int headerRangeEnd{-1};     // End of header range being synced

    // Contribution tracking
    uint64_t headersContributed{0};
    uint64_t blocksContributed{0};

    /**
     * Check if peer can serve blocks.
     * Requires NODE_NETWORK or NODE_NETWORK_LIMITED service flags.
     */
    bool CanServeBlocks() const {
        return (nServices & net::NODE_NETWORK) != 0 ||
               (nServices & net::NODE_NETWORK_LIMITED) != 0;
    }
};

/**
 * Block sync manager.
 *
 * Coordinates header-first block synchronization:
 * 1. Download all headers first (fast)
 * 2. Validate header chain
 * 3. Download blocks in parallel from multiple peers
 * 4. Validate and connect blocks
 *
 * LOCK ORDERING:
 * This class uses nested locking. The lock order must be:
 *   1. SyncManager::m_mutex (outer lock)
 *   2. HeaderChain::m_mutex (inner lock, acquired via HeaderChain methods)
 *
 * When holding m_mutex and calling HeaderChain methods, the HeaderChain
 * will acquire its own mutex. This is safe because the order is consistent.
 * Never acquire m_mutex while holding HeaderChain::m_mutex.
 *
 * Thread Safety: All public methods are thread-safe.
 */
class SyncManager {
public:
    /**
     * Callback types for async operations.
     */
    using HeadersReceivedCallback = std::function<void(uint64_t peerId,
                                                        const std::vector<CBlockHeader>& headers)>;
    using BlockReceivedCallback = std::function<void(uint64_t peerId, const CBlock& block)>;
    using RequestHeadersCallback = std::function<void(uint64_t peerId,
                                                       const std::vector<uint256>& locator,
                                                       const uint256& stop)>;
    using RequestBlocksCallback = std::function<void(uint64_t peerId,
                                                      const std::vector<uint256>& blocks)>;
    using DisconnectPeerCallback = std::function<void(uint64_t peerId, const std::string& reason)>;

    SyncManager();
    ~SyncManager();

    // Non-copyable
    SyncManager(const SyncManager&) = delete;
    SyncManager& operator=(const SyncManager&) = delete;

    /**
     * Initialize with consensus params and genesis block.
     */
    bool Initialize(const Consensus::Params& params, const CBlockHeader& genesis);

    /**
     * Shutdown sync manager.
     */
    void Shutdown();

    /**
     * Set initial block height from chainstate.
     * Call this after Initialize() and before StartSync() to set the
     * starting point based on blocks already in the chainstate.
     *
     * @param height Current blockchain height from chainstate
     */
    void SetInitialBlockHeight(int height);

    /**
     * Load existing headers from chainstate on startup.
     * This populates the header chain with headers from already-downloaded
     * blocks so that new headers can be accepted that build on them.
     *
     * @param headers Headers in order from genesis to tip
     * @return Number of headers loaded
     */
    size_t LoadExistingHeaders(const std::vector<CBlockHeader>& headers);

    /**
     * Register a new peer.
     *
     * @param peerId    Peer identifier
     * @param height    Peer's current height
     * @param bestHash  Peer's best block hash
     * @param nServices Service flags (NODE_NETWORK, etc.)
     * @param isOutbound True if this is an outbound connection
     */
    void RegisterPeer(uint64_t peerId, int height, const uint256& bestHash,
                      uint64_t nServices = 0, bool isOutbound = false);

    /**
     * Unregister a peer (disconnected).
     */
    void UnregisterPeer(uint64_t peerId);

    /**
     * Update peer's height after VERSION message received.
     *
     * @param peerId    Peer identifier
     * @param height    Peer's reported starting height
     * @param bestHash  Peer's best block hash
     * @param nServices Service flags (NODE_NETWORK, etc.)
     * @param isOutbound True if this is an outbound connection
     */
    void UpdatePeerHeight(uint64_t peerId, int height, const uint256& bestHash,
                          uint64_t nServices = 0, bool isOutbound = false);

    /**
     * Process received headers.
     */
    void ProcessHeaders(uint64_t peerId, const std::vector<CBlockHeader>& headers);

    /**
     * Process received block.
     */
    void ProcessBlock(uint64_t peerId, const CBlock& block);

    /**
     * Get current sync state.
     */
    SyncState GetState() const { return m_state.load(); }

    /**
     * Get sync progress.
     */
    SyncProgress GetProgress() const;

    /**
     * Get header chain.
     */
    HeaderChain& GetHeaderChain() { return m_headerChain; }
    const HeaderChain& GetHeaderChain() const { return m_headerChain; }

    /**
     * Check if we need to sync.
     */
    bool NeedsSync() const;

    /**
     * Start synchronization.
     */
    void StartSync();

    /**
     * Set callbacks for network requests.
     */
    void SetRequestHeadersCallback(RequestHeadersCallback cb) {
        m_requestHeaders = std::move(cb);
    }

    void SetRequestBlocksCallback(RequestBlocksCallback cb) {
        m_requestBlocks = std::move(cb);
    }

    void SetDisconnectPeerCallback(DisconnectPeerCallback cb) {
        m_disconnectPeer = std::move(cb);
    }

    /**
     * Get pending block requests.
     */
    std::vector<uint256> GetPendingBlocks() const;

    /**
     * Get blocks to request from peers.
     *
     * @param peerId    Peer to request from
     * @param maxBlocks Maximum blocks to request
     * @return Vector of block hashes to request
     */
    std::vector<uint256> GetBlocksToRequest(uint64_t peerId, size_t maxBlocks);

    /**
     * Check for stalled downloads and retry.
     */
    void CheckStalls();

    /**
     * Get stall statistics.
     */
    StallStats GetStallStats() const;

    // === Adaptive Timeouts ===

    /**
     * Set stall timeout.
     * @param timeout Timeout duration for block downloads
     */
    void SetStallTimeout(std::chrono::seconds timeout);

    /**
     * Set headers timeout.
     * @param timeout Timeout duration for header requests
     */
    void SetHeadersTimeout(std::chrono::seconds timeout);

    /**
     * Get effective timeout for a peer (based on latency EMA).
     * @param peerId Peer ID
     * @return Effective timeout, adjusted for peer's latency
     */
    std::chrono::milliseconds GetEffectiveTimeout(uint64_t peerId) const;

    // === Multi-Peer Header Sync ===

    /**
     * Enable/disable parallel header sync from multiple peers.
     */
    void SetParallelHeaderSync(bool enabled);

    /**
     * Check if parallel header sync is enabled.
     */
    bool IsParallelHeaderSyncEnabled() const { return m_parallelHeaderSync; }

    /**
     * Request headers from multiple peers.
     * @param count Number of peers to request from
     */
    void RequestHeadersFromMultiplePeers(int count);

    // === Stall Handling Configuration ===

    /**
     * Set maximum retries for stalled requests.
     * @param maxRetries Maximum number of retry attempts
     */
    void SetMaxRetries(int maxRetries);

    /**
     * Get maximum retries setting.
     */
    int GetMaxRetries() const { return m_maxRetries; }

    // === Backpressure Handling ===

    /**
     * Set maximum pending blocks (queue depth).
     * @param maxPending Maximum blocks in processing queue
     */
    void SetMaxPendingBlocks(size_t maxPending);

    /**
     * Get count of pending blocks.
     */
    size_t GetPendingBlockCount() const;

    /**
     * Notify that a block has been processed (reduces queue depth).
     */
    void NotifyBlockProcessed(const uint256& blockHash);

    // === Metrics ===

    /**
     * Get sync performance metrics.
     */
    SyncMetrics GetSyncMetrics() const;

    /**
     * Get peer sync scorer.
     */
    PeerSyncScorer& GetPeerScorer() { return m_peerScorer; }
    const PeerSyncScorer& GetPeerScorer() const { return m_peerScorer; }

    /**
     * Get checkpoint validator.
     */
    SyncCheckpointValidator& GetCheckpointValidator() { return m_checkpointValidator; }

    /**
     * Set checkpoint validation callback.
     * Should return true if block passes checkpoints.
     */
    void SetCheckpointCallback(SyncCheckpointValidator::CheckpointCallback callback) {
        m_checkpointValidator.SetCheckpointCallback(std::move(callback));
    }

    /**
     * Set highest checkpoint callback.
     */
    void SetHighestCheckpointCallback(SyncCheckpointValidator::GetHighestCheckpointCallback callback) {
        m_checkpointValidator.SetHighestCheckpointCallback(std::move(callback));
    }

    // Announcement mode management

    /**
     * Record that peer prefers headers announcements (received SENDHEADERS).
     */
    void RecordPeerPrefersHeaders(uint64_t peerId);

    /**
     * Record that we sent SENDHEADERS to peer.
     */
    void RecordSentSendHeaders(uint64_t peerId);

    /**
     * Set peer's compact block support.
     */
    void SetPeerSupportsCompactBlocks(uint64_t peerId, bool supports);

    /**
     * Set peer as high-bandwidth compact block relay.
     */
    void SetPeerHighBandwidth(uint64_t peerId, bool enabled);

    /**
     * Get announcement mode for a peer.
     */
    AnnouncementMode GetPeerAnnouncementMode(uint64_t peerId) const;

    /**
     * Get peers that should receive headers announcements.
     */
    std::vector<uint64_t> GetHeaderAnnouncementPeers() const;

    /**
     * Get high-bandwidth compact block relay peers.
     */
    std::vector<uint64_t> GetHighBandwidthPeers() const;

    /**
     * Should we announce block to peer via headers?
     */
    bool ShouldAnnounceViaHeaders(uint64_t peerId) const;

    // Fee estimation integration

    /**
     * Callback for IBD state changes.
     * Used to notify fee estimator when IBD ends.
     */
    using IBDStateCallback = std::function<void(bool inIBD)>;
    void SetIBDStateCallback(IBDStateCallback callback) {
        m_ibdCallback = std::move(callback);
    }

    /**
     * Check if we're in initial block download.
     */
    bool IsInIBD() const { return m_inIBD.load(); }

    // === IBD Sync Peer Management ===

    /**
     * Get the designated sync peer for IBD.
     *
     * During IBD, block downloads are restricted to a single "sync peer" to
     * prevent wasted work on forks. This follows BIP-130 principles for
     * efficient synchronization.
     *
     * @return Sync peer ID, or 0 if none selected
     */
    std::optional<uint64_t> GetSyncPeer() const;

    /**
     * Select the best peer as sync peer for IBD.
     *
     * Selection criteria:
     * 1. Highest reported chain height
     * 2. Best peer score (if heights equal)
     * 3. Already syncing headers from this peer (prefer continuity)
     *
     * @return Selected sync peer ID, or 0 if no eligible peer
     */
    uint64_t SelectSyncPeer();

    /**
     * Check if we should use multi-peer sync instead of single sync peer.
     *
     * Transitions from single-peer to multi-peer mode when:
     * 1. IBD has completed, OR
     * 2. Best header is recent (< 24 hours old)
     *
     * @return true if multi-peer sync should be used
     */
    bool ShouldUseMultiPeerSync() const;

    /**
     * Clear the sync peer (e.g., when peer disconnects).
     */
    void ClearSyncPeer();

    /**
     * Check if a specific peer is the designated sync peer.
     *
     * @param peerId Peer ID to check
     * @return true if this peer is the current sync peer
     */
    bool IsSyncPeer(uint64_t peerId) const;

    /**
     * Handle headers sync timeout from a peer.
     *
     * If we have alternative outbound peers, disconnect the timed-out peer
     * and select a new sync peer. This prevents IBD from stalling on a
     * slow or unresponsive peer.
     *
     * @param peerId The peer that timed out
     */
    void HandleHeadersTimeout(NodeId peerId);

    /**
     * Count the number of outbound peers.
     *
     * Used to determine if we have alternative peers for failover.
     *
     * @return Number of outbound peer connections
     */
    size_t CountOutboundPeers() const;

    // === Sync Peer Stall Detection ===

    /**
     * Check for stalled sync peer and handle with exponential backoff.
     *
     * During IBD, the sync peer is monitored for responsiveness. If the sync
     * peer appears stalled (no progress within the timeout), this method:
     * 1. Records the stall start time for the peer
     * 2. Checks if the stall duration exceeds the current timeout
     * 3. If so, invokes HandleSyncPeerStall() to disconnect and find replacement
     *
     * The timeout increases with exponential backoff on repeated failures to
     * accommodate legitimately slow connections.
     *
     * Call this periodically (e.g., every 500ms) during IBD.
     */
    void CheckSyncPeerStall();

    /**
     * Handle a stalled sync peer by disconnecting and selecting a replacement.
     *
     * When the sync peer is confirmed stalled:
     * 1. Logs a warning with peer ID and current timeout
     * 2. Increases timeout using exponential backoff (up to BLOCK_STALLING_TIMEOUT_MAX)
     * 3. Requests disconnect via callback
     * 4. Clears sync peer state
     * 5. Selects a new sync peer
     *
     * @param stalledPeer The peer ID that has stalled
     */
    void HandleSyncPeerStall(NodeId stalledPeer);

    /**
     * Update stalling state based on download window capacity.
     *
     * Tracks when we cannot make progress due to a full download window.
     * Starts stalling timer when:
     * - Blocks in flight >= max blocks in flight
     * - No new blocks can be requested
     *
     * Clears stalling timer when progress can resume.
     *
     * @param peerId The peer to update stalling state for
     */
    void UpdateStallingState(NodeId peerId);

    /**
     * Get the current block stalling timeout.
     *
     * Returns the current timeout value, which increases with exponential
     * backoff after each stall. Resets when sync completes successfully.
     *
     * @return Current timeout in milliseconds
     */
    std::chrono::milliseconds GetBlockStallingTimeout() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return std::chrono::duration_cast<std::chrono::milliseconds>(m_stallTimeout);
    }

private:
    /**
     * Request headers from best peer.
     */
    void RequestHeaders();

    /**
     * Request blocks from peers.
     */
    void RequestBlocks();

    /**
     * Internal sync peer selection (must be called with m_mutex held).
     */
    uint64_t SelectSyncPeerUnlocked();

    /**
     * Internal handler for sync peer stalls (must be called with m_mutex held).
     */
    void HandleSyncPeerStallUnlocked(NodeId stalledPeer);

    /**
     * Find best peer for header sync.
     */
    uint64_t FindBestPeerForHeaders() const;

    /**
     * Update sync state.
     */
    void UpdateState();

    /**
     * Calculate exponential backoff delay.
     * @param attempt Retry attempt number (0-based)
     * @return Backoff delay
     */
    std::chrono::milliseconds CalculateBackoff(int attempt) const;

    /**
     * Update peer latency EMA.
     */
    void UpdatePeerLatency(uint64_t peerId, std::chrono::microseconds latency);

    /**
     * Check if backpressure should pause requests.
     */
    bool ShouldPauseRequests() const;

    /**
     * Internal block request helper (must be called with m_mutex held).
     */
    std::vector<uint256> GetBlocksToRequestUnlocked(uint64_t peerId, size_t maxBlocks);

    /**
     * Internal multi-peer header request (must be called with m_mutex held).
     */
    void RequestHeadersFromMultiplePeersUnlocked(int count);

    /**
     * Update sync metrics.
     */
    void UpdateMetrics();

    /**
     * Internal outbound peer count (must be called with m_mutex held).
     */
    size_t CountOutboundPeersUnlocked() const;

    // State
    std::atomic<SyncState> m_state{SyncState::IDLE};
    mutable std::mutex m_mutex;

    // Cached progress for non-blocking access from GUI thread
    mutable SyncProgress m_cachedProgress;
    mutable std::atomic<bool> m_progressCacheValid{false};

    // Header chain
    HeaderChain m_headerChain;

    // Connected peers
    std::map<uint64_t, PeerSyncState> m_peers;

    // Block download state
    std::map<uint256, BlockDownloadRequest> m_blocksInFlight;
    std::set<uint256> m_downloadedBlocks;
    std::set<uint256> m_processingBlocks;  // Blocks in processing queue
    int m_lastBlockHeight{0};

    // Configuration (defaults, can be changed via setters)
    static constexpr size_t DEFAULT_MAX_BLOCKS_IN_FLIGHT = 16;
    static constexpr auto DEFAULT_STALL_TIMEOUT = std::chrono::seconds(30);
    static constexpr auto DEFAULT_HEADERS_TIMEOUT = std::chrono::seconds(60);
    static constexpr int DEFAULT_MAX_RETRIES = 3;
    static constexpr size_t DEFAULT_MAX_PENDING_BLOCKS = 32;

    // Configurable settings
    size_t m_maxBlocksInFlight{DEFAULT_MAX_BLOCKS_IN_FLIGHT};
    std::chrono::seconds m_stallTimeout{DEFAULT_STALL_TIMEOUT};
    std::chrono::seconds m_headersTimeout{DEFAULT_HEADERS_TIMEOUT};
    int m_maxRetries{DEFAULT_MAX_RETRIES};
    size_t m_maxPendingBlocks{DEFAULT_MAX_PENDING_BLOCKS};
    bool m_parallelHeaderSync{false};

    // Backoff configuration
    static constexpr auto BASE_BACKOFF = std::chrono::milliseconds(1000);
    static constexpr auto MAX_BACKOFF = std::chrono::milliseconds(60000);
    static constexpr double BACKOFF_MULTIPLIER = 2.0;

    // Progress tracking
    std::chrono::steady_clock::time_point m_syncStartTime;
    std::chrono::steady_clock::time_point m_lastBlockTime;
    std::chrono::steady_clock::time_point m_lastHeaderTime;

    // Metrics
    SyncMetrics m_metrics;
    StallStats m_stallStats;
    uint64_t m_totalHeadersReceived{0};
    uint64_t m_totalBlocksReceived{0};

    // Callbacks
    RequestHeadersCallback m_requestHeaders;
    RequestBlocksCallback m_requestBlocks;
    DisconnectPeerCallback m_disconnectPeer;
    IBDStateCallback m_ibdCallback;

    // Peer scoring
    PeerSyncScorer m_peerScorer;

    // Checkpoint validation
    SyncCheckpointValidator m_checkpointValidator;

    // IBD state
    std::atomic<bool> m_inIBD{true};

    // Sync peer for IBD (single peer restriction)
    // During IBD, we designate a single peer for header/block downloads to avoid
    // wasted work on forks and simplify synchronization. This follows BIP-130
    // principles for efficient initial sync.
    std::optional<uint64_t> m_syncPeer;                              // Designated sync peer
    std::chrono::steady_clock::time_point m_syncPeerSelectedTime;    // When sync peer was selected
    bool m_headersSyncStarted{false};                                // Whether we've started header sync
    std::atomic<int> m_syncStartedCount{0};                          // Count of peers we're syncing headers from

    // Track recently failed sync peers to avoid re-selecting them immediately
    // Maps peer ID to time when they failed
    std::map<NodeId, std::chrono::steady_clock::time_point> m_recentlyFailedSyncPeers;

    // How long to wait before retrying a failed sync peer
    static constexpr auto SYNC_PEER_RETRY_DELAY = std::chrono::minutes(10);

    // Sync peer stall detection state
    // Tracks when peers start stalling and implements exponential backoff
    std::chrono::milliseconds m_blockStallingTimeout{BLOCK_STALLING_TIMEOUT_DEFAULT};
    std::chrono::steady_clock::time_point m_headersSyncTimeout;  // When headers sync times out
    std::map<NodeId, std::chrono::steady_clock::time_point> m_peerStallingStart;  // When each peer started stalling

    // Multi-peer sync transition (BIP-130 principles)
    // During IBD, we use a single sync peer to avoid wasted bandwidth on forks.
    // Once headers are recent (< 24 hours), we transition to multi-peer mode
    // for faster parallel block downloads and better network resilience.
    bool m_multiPeerSyncEnabled{false};
    static constexpr auto HEADERS_RECENT_THRESHOLD = std::chrono::hours(24);

    /**
     * Check if we should transition from single-peer to multi-peer sync.
     *
     * Returns true if:
     * 1. Not already in multi-peer mode
     * 2. Either IBD has completed, OR best header is recent (< 24 hours old)
     */
    bool ShouldTransitionToMultiPeer() const;

    /**
     * Transition from single-peer to multi-peer synchronization.
     *
     * Called when ShouldTransitionToMultiPeer() returns true.
     * Starts requesting headers from all eligible peers.
     */
    void TransitionToMultiPeerSync();

    /**
     * Request blocks from the designated sync peer only (IBD mode).
     */
    void RequestBlocksSinglePeer();

    /**
     * Request blocks from multiple peers in parallel (post-IBD mode).
     */
    void RequestBlocksMultiPeer();

    /**
     * Reset sync state (for testing/regtest).
     *
     * Resets multi-peer transition state so synchronization can restart
     * from single-peer mode. Used primarily for testing scenarios.
     */
    void ResetSyncState();
};

} // namespace blocksync

#endif // INTCOIN_SYNC_SYNCMAN_H
