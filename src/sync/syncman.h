// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_SYNC_SYNCMAN_H
#define INTCOIN_SYNC_SYNCMAN_H

#include <sync/headerchain.h>
#include <sync/peerscore.h>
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
 * A block download request.
 */
struct BlockDownloadRequest {
    uint256 hash;
    int height;
    uint64_t peerId;
    std::chrono::steady_clock::time_point requestTime;
    int attempts{0};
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

    // Announcement mode
    AnnouncementMode announcementMode{AnnouncementMode::HEADERS};
    bool sentSendHeaders{false};     // We sent SENDHEADERS to this peer
    bool peerWantsHeaders{false};    // Peer sent SENDHEADERS to us
    bool supportsCompactBlocks{false};
    bool isHighBandwidth{false};     // High-bandwidth compact block relay

    // Request timing for scoring
    std::chrono::steady_clock::time_point lastRequestTime;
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
     * Register a new peer.
     *
     * @param peerId    Peer identifier
     * @param height    Peer's current height
     * @param bestHash  Peer's best block hash
     */
    void RegisterPeer(uint64_t peerId, int height, const uint256& bestHash);

    /**
     * Unregister a peer (disconnected).
     */
    void UnregisterPeer(uint64_t peerId);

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
     * Find best peer for header sync.
     */
    uint64_t FindBestPeerForHeaders() const;

    /**
     * Update sync state.
     */
    void UpdateState();

    // State
    std::atomic<SyncState> m_state{SyncState::IDLE};
    mutable std::mutex m_mutex;

    // Header chain
    HeaderChain m_headerChain;

    // Connected peers
    std::map<uint64_t, PeerSyncState> m_peers;

    // Block download state
    std::map<uint256, BlockDownloadRequest> m_blocksInFlight;
    std::set<uint256> m_downloadedBlocks;
    int m_lastBlockHeight{0};

    // Configuration
    static constexpr size_t MAX_BLOCKS_IN_FLIGHT = 16;
    static constexpr auto STALL_TIMEOUT = std::chrono::seconds(30);
    static constexpr auto HEADERS_TIMEOUT = std::chrono::seconds(60);

    // Progress tracking
    std::chrono::steady_clock::time_point m_syncStartTime;
    std::chrono::steady_clock::time_point m_lastBlockTime;

    // Callbacks
    RequestHeadersCallback m_requestHeaders;
    RequestBlocksCallback m_requestBlocks;
    IBDStateCallback m_ibdCallback;

    // Peer scoring
    PeerSyncScorer m_peerScorer;

    // Checkpoint validation
    SyncCheckpointValidator m_checkpointValidator;

    // IBD state
    std::atomic<bool> m_inIBD{true};
};

} // namespace blocksync

#endif // INTCOIN_SYNC_SYNCMAN_H
