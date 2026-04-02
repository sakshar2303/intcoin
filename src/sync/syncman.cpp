// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <sync/syncman.h>
#include <sync/ibd.h>
#include <util/logging.h>

#include <algorithm>
#include <cmath>

namespace blocksync {

// ============================================================================
// Helper Functions
// ============================================================================

const char* SyncStateToString(SyncState state) {
    switch (state) {
        case SyncState::IDLE: return "IDLE";
        case SyncState::HEADERS_DOWNLOAD: return "HEADERS_DOWNLOAD";
        case SyncState::BLOCKS_DOWNLOAD: return "BLOCKS_DOWNLOAD";
        case SyncState::COMPLETE: return "COMPLETE";
    }
    return "UNKNOWN";
}

// ============================================================================
// SyncManager Implementation
// ============================================================================

SyncManager::SyncManager() = default;
SyncManager::~SyncManager() = default;

bool SyncManager::Initialize(const Consensus::Params& params, const CBlockHeader& genesis) {
    logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:Initialize",
        "About to acquire m_mutex");

    std::lock_guard<std::mutex> lock(m_mutex);

    logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:Initialize",
        "Acquired m_mutex");

    if (!m_headerChain.Initialize(genesis, params)) {
        return false;
    }

    m_state = SyncState::IDLE;
    m_lastBlockHeight = 0;

    return true;
}

void SyncManager::SetInitialBlockHeight(int height) {
    logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:SetInitialBlockHeight",
        "Setting initial block height to " + std::to_string(height));

    std::lock_guard<std::mutex> lock(m_mutex);

    // Validate the height
    if (height < 0 || height > MAX_REASONABLE_HEIGHT) {
        logging::GetLogger().Warning(logging::Category::NET, "syncman.cpp:SetInitialBlockHeight",
            "Invalid height " + std::to_string(height) + " - ignoring");
        return;
    }

    m_lastBlockHeight = height;

    // Also set header chain height to match - we have these headers in chainstate
    // This ensures progress calculation works correctly after restart
    m_headerChain.SetInitialHeight(height);

    // Mark all blocks up to this height as already downloaded
    // This prevents re-requesting blocks we already have
    m_downloadedBlocks.clear();

    logging::GetLogger().Info(logging::Category::NET, "syncman.cpp:SetInitialBlockHeight",
        "Initial block height set to " + std::to_string(height));
}

size_t SyncManager::LoadExistingHeaders(const std::vector<CBlockHeader>& headers) {
    return m_headerChain.LoadExistingHeaders(headers);
}

void SyncManager::Shutdown() {
    logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:Shutdown",
        "About to acquire m_mutex");

    std::lock_guard<std::mutex> lock(m_mutex);

    logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:Shutdown",
        "Acquired m_mutex");

    m_state = SyncState::IDLE;
    m_peers.clear();
    m_blocksInFlight.clear();
}

void SyncManager::RegisterPeer(uint64_t peerId, int height, const uint256& bestHash,
                               uint64_t nServices, bool isOutbound) {
    logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:RegisterPeer",
        "About to acquire m_mutex for peer " + std::to_string(peerId));

    std::lock_guard<std::mutex> lock(m_mutex);

    logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:RegisterPeer",
        "Acquired m_mutex, registering peer " + std::to_string(peerId) + " height=" + std::to_string(height));

    // SECURITY: Validate peer height to prevent integer overflow and unreasonable claims
    // Negative heights are invalid, and heights exceeding MAX_REASONABLE_HEIGHT are suspicious
    if (height < 0 || height > MAX_REASONABLE_HEIGHT) {
        // Reject peer with invalid height - don't add to peers map
        logging::GetLogger().Warning(logging::Category::NET, "syncman.cpp:RegisterPeer",
            "Rejecting peer " + std::to_string(peerId) + " - invalid height " + std::to_string(height));
        return;
    }

    PeerSyncState state;
    state.peerId = peerId;
    state.startHeight = m_headerChain.GetHeight();
    state.bestHeight = height;
    state.bestHash = bestHash;
    state.nServices = nServices;
    state.isOutbound = isOutbound;

    m_peers[peerId] = state;

    logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:RegisterPeer",
        "Peer " + std::to_string(peerId) + " registered, total peers=" + std::to_string(m_peers.size()));

    // Register with peer scorer
    m_peerScorer.RegisterPeer(peerId);

    // Check if we need to start syncing
    if (m_state == SyncState::IDLE || m_state == SyncState::COMPLETE) {
        if (height > m_headerChain.GetHeight()) {
            SyncState oldState = m_state.load();
            m_state = SyncState::HEADERS_DOWNLOAD;
            m_syncStartTime = std::chrono::steady_clock::now();
            logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:RegisterPeer",
                "State transition: " + std::string(SyncStateToString(oldState)) + " -> HEADERS_DOWNLOAD "
                "(peer " + std::to_string(peerId) + " has height=" + std::to_string(height) +
                " > ourHeight=" + std::to_string(m_headerChain.GetHeight()) + ")");
        }
    }
}

void SyncManager::UnregisterPeer(uint64_t peerId) {
    logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:UnregisterPeer",
        "About to acquire m_mutex for peer " + std::to_string(peerId));

    std::lock_guard<std::mutex> lock(m_mutex);

    logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:UnregisterPeer",
        "Acquired m_mutex, unregistering peer " + std::to_string(peerId));

    // If this was our sync peer, we need to select a replacement
    bool wasSyncPeer = m_syncPeer.has_value() && *m_syncPeer == peerId;

    if (wasSyncPeer) {
        // Log that sync peer disconnected (caller should handle actual logging)
        // Mark this peer as recently failed so we don't re-select them immediately
        m_recentlyFailedSyncPeers[peerId] = std::chrono::steady_clock::now();

        // Clear current sync peer
        m_syncPeer = std::nullopt;
        m_headersSyncStarted = false;

        // Decrement sync started count if we were syncing
        if (m_syncStartedCount > 0) {
            m_syncStartedCount--;
        }
    }

    m_peers.erase(peerId);

    // Unregister from peer scorer
    m_peerScorer.UnregisterPeer(peerId);

    // Cancel any blocks in flight from this peer
    std::vector<uint256> toCancel;
    for (const auto& [hash, request] : m_blocksInFlight) {
        if (request.peerId == peerId) {
            toCancel.push_back(hash);
        }
    }

    for (const uint256& hash : toCancel) {
        m_blocksInFlight.erase(hash);
    }

    // If this was our sync peer, immediately try to find a replacement during IBD
    if (wasSyncPeer && blocksync::IsInitialBlockDownload()) {
        // Try to select a new sync peer and resume sync
        // Note: SelectSyncPeerUnlocked doesn't re-acquire the lock
        SelectSyncPeerUnlocked();
    }
}

void SyncManager::UpdatePeerHeight(uint64_t peerId, int height, const uint256& bestHash,
                                    uint64_t nServices, bool isOutbound) {
    logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:UpdatePeerHeight",
        "About to acquire m_mutex for peer " + std::to_string(peerId) + " height=" + std::to_string(height));

    std::lock_guard<std::mutex> lock(m_mutex);

    logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:UpdatePeerHeight",
        "Acquired m_mutex for peer " + std::to_string(peerId));

    auto it = m_peers.find(peerId);
    if (it == m_peers.end()) {
        return;  // Peer not registered
    }

    PeerSyncState& peer = it->second;

    // Update peer's height and services from VERSION message
    peer.bestHeight = height;
    peer.bestHash = bestHash;
    peer.nServices = nServices;
    peer.isOutbound = isOutbound;

    // If this peer has a better chain than us, trigger sync
    if (m_state == SyncState::IDLE || m_state == SyncState::COMPLETE) {
        if (height > m_headerChain.GetHeight()) {
            SyncState oldState = m_state.load();
            m_state = SyncState::HEADERS_DOWNLOAD;
            m_syncStartTime = std::chrono::steady_clock::now();
            logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:UpdatePeerHeight",
                "State transition: " + std::string(SyncStateToString(oldState)) + " -> HEADERS_DOWNLOAD "
                "(peer " + std::to_string(peerId) + " height=" + std::to_string(height) + ")");

            // Request headers from this peer
            if (m_requestHeaders) {
                peer.headersSync = true;
                peer.sentGetHeaders = true;
                peer.lastHeaderTime = std::chrono::steady_clock::now();

                std::vector<uint256> locator = m_headerChain.GetLocator();
                logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:UpdatePeerHeight",
                    "Requesting headers from peer " + std::to_string(peerId) + " with locator size=" +
                    std::to_string(locator.size()));
                m_requestHeaders(peerId, locator, uint256());
            } else {
                logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:UpdatePeerHeight",
                    "Cannot request headers: m_requestHeaders callback not set");
            }
        }
    }
}

void SyncManager::ProcessHeaders(uint64_t peerId, const std::vector<CBlockHeader>& headers) {
    logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:ProcessHeaders",
        "Called for peer " + std::to_string(peerId) + " with " + std::to_string(headers.size()) + " headers");

    if (headers.empty()) {
        return;
    }

    logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:ProcessHeaders",
        "About to acquire m_mutex for peer " + std::to_string(peerId));

    std::lock_guard<std::mutex> lock(m_mutex);

    logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:ProcessHeaders",
        "Acquired m_mutex for peer " + std::to_string(peerId));

    logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:ProcessHeaders",
        "Checking peers map, size=" + std::to_string(m_peers.size()));

    auto it = m_peers.find(peerId);
    if (it == m_peers.end()) {
        logging::GetLogger().Warning(logging::Category::NET, "syncman.cpp:ProcessHeaders",
            "Peer " + std::to_string(peerId) + " not found in peers map!");
        return;  // Unknown peer
    }

    PeerSyncState& peer = it->second;
    auto now = std::chrono::steady_clock::now();

    // Calculate latency
    auto latency = std::chrono::duration_cast<std::chrono::microseconds>(
        now - peer.lastHeaderTime);
    UpdatePeerLatency(peerId, latency);

    peer.lastHeaderTime = now;
    m_lastHeaderTime = now;

    // Add headers to chain
    std::string error;

    // Debug: Log first header's prev hash to diagnose sync issues
    if (!headers.empty()) {
        auto* bestHeader = m_headerChain.GetBestHeader();
        std::string tipHash = bestHeader ? bestHeader->GetBlockHash().ToString().substr(0, 16) + "..." : "none";
        logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:ProcessHeaders",
            "First header prevBlock=" + headers[0].hashPrevBlock.ToString().substr(0, 16) +
            "... headerChainTip=" + tipHash);
    }

    size_t accepted = m_headerChain.AddHeaders(headers, error);

    logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:ProcessHeaders",
        "HeaderChain.AddHeaders: received=" + std::to_string(headers.size()) +
        " accepted=" + std::to_string(accepted) +
        " headerChainHeight=" + std::to_string(m_headerChain.GetHeight()) +
        " error=" + (error.empty() ? "none" : error));

    if (accepted > 0) {
        // Update metrics
        m_totalHeadersReceived += accepted;
        peer.headersContributed += accepted;

        // Record with scorer
        m_peerScorer.RecordHeadersReceived(peerId, accepted, latency, error.empty());

        // Request more headers if we got a full batch
        if (accepted == MAX_HEADERS_RESULTS) {
            if (m_parallelHeaderSync) {
                // In parallel mode, request from multiple peers
                RequestHeadersFromMultiplePeersUnlocked(3);
            } else {
                RequestHeaders();
            }
        } else {
            // We've caught up with this peer's headers
            peer.headersSync = false;
            peer.headerRangeStart = -1;
            peer.headerRangeEnd = -1;

            // Check if we're done with headers
            UpdateState();
        }
    }
}

void SyncManager::ProcessBlock(uint64_t peerId, const CBlock& block) {
    uint256 hash = block.GetHash();

    logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:ProcessBlock",
        "About to acquire m_mutex for peer " + std::to_string(peerId) + " block=" + hash.ToString().substr(0, 16));

    std::lock_guard<std::mutex> lock(m_mutex);

    logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:ProcessBlock",
        "Acquired m_mutex for peer " + std::to_string(peerId));

    auto now = std::chrono::steady_clock::now();

    // Remove from in-flight and track metrics
    auto it = m_blocksInFlight.find(hash);
    if (it != m_blocksInFlight.end()) {
        // Calculate latency
        auto latency = std::chrono::duration_cast<std::chrono::microseconds>(
            now - it->second.requestTime);
        UpdatePeerLatency(peerId, latency);

        // Record with scorer
        // Estimate block size (header + txs, ~100 bytes per tx)
        size_t blockSize = 80 + block.vtx.size() * 100;
        m_peerScorer.RecordBlockReceived(peerId, blockSize, latency, true);

        // Check if this was a race (multiple peers had this in flight)
        // For now, simplified - just record the winner
        m_blocksInFlight.erase(it);
    }

    // Mark as downloaded and add to processing queue
    m_downloadedBlocks.insert(hash);
    m_processingBlocks.insert(hash);

    // Update peer contribution
    auto peerIt = m_peers.find(peerId);
    if (peerIt != m_peers.end()) {
        peerIt->second.blocksContributed++;
    }

    // Update metrics
    m_totalBlocksReceived++;

    // Update progress
    CBlockIndex* index = m_headerChain.GetBlockIndex(hash);
    if (index && index->nHeight > m_lastBlockHeight) {
        m_lastBlockHeight = index->nHeight;
        m_lastBlockTime = now;
    }

    // Request more blocks (if not paused due to backpressure)
    if (!ShouldPauseRequests()) {
        RequestBlocks();
    }

    // Update state
    UpdateState();
}

SyncProgress SyncManager::GetProgress() const {
    // Use try_lock to avoid blocking the GUI thread
    // If we can't get the lock, return cached progress
    std::unique_lock<std::mutex> lock(m_mutex, std::try_to_lock);

    if (!lock.owns_lock()) {
        // Mutex is held by network thread - return cached value to avoid blocking GUI
        if (m_progressCacheValid.load()) {
            return m_cachedProgress;
        }
        // No cached value yet, return minimal progress info from atomics
        SyncProgress fallback;
        fallback.state = m_state.load();
        fallback.progress = 0.0;
        return fallback;
    }

    SyncProgress progress;
    progress.state = m_state.load();
    progress.headerHeight = m_headerChain.GetHeight();
    progress.blockHeight = m_lastBlockHeight;
    progress.startTime = m_syncStartTime;
    progress.lastBlockTime = m_lastBlockTime;

    // Find target height (best peer)
    for (const auto& [id, peer] : m_peers) {
        if (peer.bestHeight > progress.targetHeight) {
            progress.targetHeight = peer.bestHeight;
        }
    }

    // Calculate progress
    if (m_state == SyncState::COMPLETE || m_state == SyncState::IDLE) {
        // Already synced
        progress.progress = 1.0;
    } else if (progress.targetHeight > 0) {
        if (m_state == SyncState::HEADERS_DOWNLOAD) {
            progress.progress = static_cast<double>(progress.headerHeight) /
                               static_cast<double>(progress.targetHeight) * 0.5;
        } else if (m_state == SyncState::BLOCKS_DOWNLOAD) {
            // Avoid division by zero and handle case where we already have all blocks
            if (progress.headerHeight > 0) {
                if (progress.blockHeight >= progress.headerHeight) {
                    // We have all blocks, sync complete
                    progress.progress = 1.0;
                } else {
                    progress.progress = 0.5 + static_cast<double>(progress.blockHeight) /
                                       static_cast<double>(progress.headerHeight) * 0.5;
                }
            } else {
                // No headers yet, just starting block download phase
                progress.progress = 0.5;
            }
        }
    }

    // Cache the progress for non-blocking access
    m_cachedProgress = progress;
    m_progressCacheValid = true;

    return progress;
}

bool SyncManager::NeedsSync() const {
    logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:NeedsSync",
        "NEEDSSYNC: About to acquire m_mutex");
    std::lock_guard<std::mutex> lock(m_mutex);
    logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:NeedsSync",
        "NEEDSSYNC: Acquired m_mutex");

    int ourHeight = m_headerChain.GetHeight();

    for (const auto& [id, peer] : m_peers) {
        if (peer.bestHeight > ourHeight) {
            return true;
        }
    }

    return false;
}

void SyncManager::StartSync() {
    logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:StartSync",
        "About to acquire m_mutex");
    std::lock_guard<std::mutex> lock(m_mutex);
    logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:StartSync",
        "Acquired m_mutex, state=" + std::string(SyncStateToString(m_state)));

    if (m_state != SyncState::IDLE && m_state != SyncState::COMPLETE) {
        logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:StartSync",
            "Already syncing, returning");
        return;  // Already syncing
    }

    if (m_peers.empty()) {
        logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:StartSync",
            "No peers available, cannot start sync");
        return;  // No peers
    }

    m_state = SyncState::HEADERS_DOWNLOAD;
    m_syncStartTime = std::chrono::steady_clock::now();

    RequestHeaders();
}

std::vector<uint256> SyncManager::GetPendingBlocks() const {
    std::lock_guard<std::mutex> lock(m_mutex);

    std::vector<uint256> pending;
    pending.reserve(m_blocksInFlight.size());

    for (const auto& [hash, request] : m_blocksInFlight) {
        pending.push_back(hash);
    }

    return pending;
}

std::vector<uint256> SyncManager::GetBlocksToRequest(uint64_t peerId, size_t maxBlocks) {
    std::lock_guard<std::mutex> lock(m_mutex);
    return GetBlocksToRequestUnlocked(peerId, maxBlocks);
}

std::vector<uint256> SyncManager::GetBlocksToRequestUnlocked(uint64_t peerId, size_t maxBlocks) {
    // NOTE: Caller must hold m_mutex

    logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:GetBlocksToRequestUnlocked",
        "Called: peerId=" + std::to_string(peerId) + " maxBlocks=" + std::to_string(maxBlocks));

    std::vector<uint256> toRequest;

    auto peerIt = m_peers.find(peerId);
    if (peerIt == m_peers.end()) {
        logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:GetBlocksToRequestUnlocked",
            "Peer " + std::to_string(peerId) + " not found in m_peers");
        return toRequest;
    }

    // Walk the header chain and find blocks we need
    CBlockIndex* tip = m_headerChain.GetBestHeader();
    if (!tip) {
        logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:GetBlocksToRequestUnlocked",
            "HeaderChain has no tip");
        return toRequest;
    }

    logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:GetBlocksToRequestUnlocked",
        "HeaderChain tip: height=" + std::to_string(tip->nHeight) +
        " hash=" + tip->GetBlockHash().ToString().substr(0, 16) + "...");

    // Collect all headers from genesis to tip
    std::vector<CBlockIndex*> chain;
    CBlockIndex* current = tip;
    while (current) {
        chain.push_back(current);
        current = current->pprev;
    }
    std::reverse(chain.begin(), chain.end());

    logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:GetBlocksToRequestUnlocked",
        "Chain collected: size=" + std::to_string(chain.size()) +
        " m_lastBlockHeight=" + std::to_string(m_lastBlockHeight) +
        " m_downloadedBlocks=" + std::to_string(m_downloadedBlocks.size()) +
        " m_blocksInFlight=" + std::to_string(m_blocksInFlight.size()));

    // SECURITY: Bounds check to prevent integer overflow
    // m_lastBlockHeight is validated to be reasonable when set
    if (m_lastBlockHeight < 0) {
        logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:GetBlocksToRequestUnlocked",
            "Invalid m_lastBlockHeight: " + std::to_string(m_lastBlockHeight));
        return toRequest;  // Invalid state
    }

    // Calculate safe starting index, avoiding overflow
    size_t startIndex = static_cast<size_t>(m_lastBlockHeight) + 1;
    if (startIndex > chain.size()) {
        logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:GetBlocksToRequestUnlocked",
            "Already at chain tip: startIndex=" + std::to_string(startIndex) +
            " > chain.size()=" + std::to_string(chain.size()));
        // Already at or past chain tip
        return toRequest;
    }

    logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:GetBlocksToRequestUnlocked",
        "Will scan from startIndex=" + std::to_string(startIndex) +
        " to chain.size()=" + std::to_string(chain.size()));

    // Find blocks we need (after last downloaded, not in flight)
    for (size_t i = startIndex; i < chain.size() && toRequest.size() < maxBlocks; i++) {
        uint256 hash = chain[i]->GetBlockHash();

        // Skip if already downloaded or in flight
        if (m_downloadedBlocks.count(hash) > 0) continue;
        if (m_blocksInFlight.count(hash) > 0) continue;

        toRequest.push_back(hash);

        // Mark as in flight
        BlockDownloadRequest request;
        request.hash = hash;
        request.height = static_cast<int>(i);
        request.peerId = peerId;
        request.requestTime = std::chrono::steady_clock::now();
        m_blocksInFlight[hash] = request;

        peerIt->second.blocksInFlight.push_back(hash);
    }

    return toRequest;
}

void SyncManager::CheckStalls() {
    logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:CheckStalls",
        "CHECKSTALLS: About to acquire m_mutex");
    std::lock_guard<std::mutex> lock(m_mutex);
    logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:CheckStalls",
        "CHECKSTALLS: Acquired m_mutex, state=" + std::string(SyncStateToString(m_state)));

    auto now = std::chrono::steady_clock::now();

    // Check header sync stalls
    if (m_state == SyncState::HEADERS_DOWNLOAD) {
        for (auto& [id, peer] : m_peers) {
            if (peer.headersSync) {
                auto effectiveTimeout = GetEffectiveTimeout(id);
                auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                    now - peer.lastHeaderTime);
                if (elapsed > std::max(effectiveTimeout, std::chrono::milliseconds(m_headersTimeout))) {
                    // Header sync stalled, try another peer
                    logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:CheckStalls",
                        "Header sync stalled on peer " + std::to_string(id) +
                        ": elapsed=" + std::to_string(elapsed.count()) + "ms" +
                        " timeout=" + std::to_string(std::max(effectiveTimeout, std::chrono::milliseconds(m_headersTimeout)).count()) + "ms");
                    peer.headersSync = false;
                    m_stallStats.totalStalls++;
                    m_stallStats.currentStalls++;
                    m_stallStats.lastStallTime = now;
                    m_peerScorer.RecordStall(id);
                    logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:CheckStalls",
                        "Requesting headers from different peer after stall");
                    RequestHeaders();
                    break;
                }
            }
        }
    }

    // Check block download stalls
    std::vector<uint256> stalled;
    for (auto& [hash, request] : m_blocksInFlight) {
        // Use effective timeout based on peer latency
        auto effectiveTimeout = GetEffectiveTimeout(request.peerId);
        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            now - request.requestTime);

        if (elapsed > std::max(effectiveTimeout, std::chrono::milliseconds(m_stallTimeout))) {
            // Check if we're in backoff period
            if (request.nextRetryTime > now) {
                continue;  // Still waiting for backoff
            }
            stalled.push_back(hash);
        }
    }

    // Retry stalled blocks with exponential backoff
    for (const uint256& hash : stalled) {
        auto& request = m_blocksInFlight[hash];
        request.attempts++;
        m_stallStats.totalStalls++;
        m_stallStats.retriesAttempted++;
        m_peerScorer.RecordStall(request.peerId);

        logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:CheckStalls",
            "Block download stalled: hash=" + hash.ToString().substr(0, 16) + "..." +
            " peer=" + std::to_string(request.peerId) +
            " attempt=" + std::to_string(request.attempts) +
            " maxRetries=" + std::to_string(m_maxRetries));

        if (request.attempts > m_maxRetries) {
            // Give up on this block for now
            logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:CheckStalls",
                "Giving up on block " + hash.ToString().substr(0, 16) + "... after " +
                std::to_string(request.attempts) + " attempts");
            m_blocksInFlight.erase(hash);
        } else {
            // Calculate exponential backoff
            request.backoffDelay = CalculateBackoff(request.attempts);
            request.nextRetryTime = now + request.backoffDelay;
            logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:CheckStalls",
                "Applying backoff of " + std::to_string(request.backoffDelay.count()) + "ms for block " +
                hash.ToString().substr(0, 16) + "...");

            // Find another peer to request from
            auto bestPeers = m_peerScorer.GetBestBlockPeers(m_peers.size());
            bool foundAlternate = false;
            for (uint64_t id : bestPeers) {
                if (id != request.peerId && m_peers.count(id) > 0) {
                    uint64_t oldPeer = request.peerId;
                    request.peerId = id;
                    request.requestTime = now;

                    logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:CheckStalls",
                        "Re-requesting block " + hash.ToString().substr(0, 16) + "... from peer " +
                        std::to_string(id) + " (was peer " + std::to_string(oldPeer) + ")");

                    if (m_requestBlocks) {
                        m_requestBlocks(id, {hash});
                    }
                    foundAlternate = true;
                    break;
                }
            }
            if (!foundAlternate) {
                logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:CheckStalls",
                    "No alternate peer available for stalled block " + hash.ToString().substr(0, 16) + "...");
            }
        }
    }

    // Reset current stalls counter periodically
    if (m_stallStats.currentStalls > 0 &&
        now - m_stallStats.lastStallTime > std::chrono::minutes(5)) {
        m_stallStats.currentStalls = 0;
    }

    logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:CheckStalls",
        "CHECKSTALLS: Returning, releasing mutex");
}

StallStats SyncManager::GetStallStats() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_stallStats;
}

// ============================================================================
// Adaptive Timeouts
// ============================================================================

void SyncManager::SetStallTimeout(std::chrono::seconds timeout) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_stallTimeout = timeout;
}

void SyncManager::SetHeadersTimeout(std::chrono::seconds timeout) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_headersTimeout = timeout;
}

std::chrono::milliseconds SyncManager::GetEffectiveTimeout(uint64_t peerId) const {
    // NOTE: Caller must hold m_mutex - this function does not acquire the lock
    // Currently only called from CheckStalls() which already holds the lock

    auto it = m_peers.find(peerId);
    if (it == m_peers.end() || it->second.latencySamples == 0) {
        // No latency data, use default
        return std::chrono::milliseconds(m_stallTimeout);
    }

    // Base timeout on peer's latency EMA
    // Effective timeout = max(baseTimeout, latencyEMA * 3 + 5 seconds)
    auto latencyMs = std::chrono::duration_cast<std::chrono::milliseconds>(
        it->second.latencyEMA);
    auto adaptiveTimeout = latencyMs * 3 + std::chrono::seconds(5);
    auto baseTimeout = std::chrono::milliseconds(m_stallTimeout);

    return std::max(adaptiveTimeout, baseTimeout);
}

void SyncManager::UpdatePeerLatency(uint64_t peerId, std::chrono::microseconds latency) {
    // Must be called with lock held
    auto it = m_peers.find(peerId);
    if (it == m_peers.end()) return;

    auto& peer = it->second;
    if (peer.latencySamples == 0) {
        peer.latencyEMA = latency;
    } else {
        // Exponential moving average with alpha = 0.125 (7/8 old, 1/8 new)
        peer.latencyEMA = std::chrono::microseconds(
            (peer.latencyEMA.count() * 7 + latency.count()) / 8
        );
    }
    peer.latencySamples++;
}

// ============================================================================
// Multi-Peer Header Sync
// ============================================================================

void SyncManager::SetParallelHeaderSync(bool enabled) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_parallelHeaderSync = enabled;
}

void SyncManager::RequestHeadersFromMultiplePeers(int count) {
    std::lock_guard<std::mutex> lock(m_mutex);
    RequestHeadersFromMultiplePeersUnlocked(count);
}

void SyncManager::RequestHeadersFromMultiplePeersUnlocked(int count) {
    // NOTE: Caller must hold m_mutex

    if (count <= 0) return;

    // Get best peers for headers
    auto bestPeers = m_peerScorer.GetBestHeaderPeers(static_cast<size_t>(count));

    // Calculate header ranges for each peer
    int currentHeight = m_headerChain.GetHeight();
    int targetHeight = 0;
    for (const auto& [id, peer] : m_peers) {
        if (peer.bestHeight > targetHeight) {
            targetHeight = peer.bestHeight;
        }
    }

    if (targetHeight <= currentHeight) return;

    int totalRange = targetHeight - currentHeight;
    int rangePerPeer = (totalRange + count - 1) / count;

    int rangeStart = currentHeight;
    for (uint64_t peerId : bestPeers) {
        auto it = m_peers.find(peerId);
        if (it == m_peers.end()) continue;
        if (it->second.headersSync) continue;  // Already syncing

        auto& peer = it->second;
        peer.headerRangeStart = rangeStart;
        peer.headerRangeEnd = std::min(rangeStart + rangePerPeer, targetHeight);
        peer.headersSync = true;
        peer.lastHeaderTime = std::chrono::steady_clock::now();

        // Get locator for this peer's range
        std::vector<uint256> locator = m_headerChain.GetLocator();

        if (m_requestHeaders) {
            m_requestHeaders(peerId, locator, uint256());
        }

        rangeStart = peer.headerRangeEnd;
        if (rangeStart >= targetHeight) break;
    }
}

// ============================================================================
// Stall Handling Configuration
// ============================================================================

void SyncManager::SetMaxRetries(int maxRetries) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_maxRetries = std::max(1, maxRetries);  // At least 1 retry
}

std::chrono::milliseconds SyncManager::CalculateBackoff(int attempt) const {
    // Exponential backoff: BASE_BACKOFF * 2^attempt, capped at MAX_BACKOFF
    double delay = static_cast<double>(BASE_BACKOFF.count()) *
                   std::pow(BACKOFF_MULTIPLIER, attempt);
    auto delayMs = std::chrono::milliseconds(static_cast<int64_t>(delay));
    return std::min(delayMs, MAX_BACKOFF);
}

// ============================================================================
// Backpressure Handling
// ============================================================================

void SyncManager::SetMaxPendingBlocks(size_t maxPending) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_maxPendingBlocks = maxPending;
}

size_t SyncManager::GetPendingBlockCount() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_processingBlocks.size() + m_blocksInFlight.size();
}

void SyncManager::NotifyBlockProcessed(const uint256& blockHash) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_processingBlocks.erase(blockHash);
    m_stallStats.retriesSucceeded++;  // Count as success if we were retrying

    // Resume requests if we were paused
    if (!ShouldPauseRequests() && m_state == SyncState::BLOCKS_DOWNLOAD) {
        RequestBlocks();
    }
}

bool SyncManager::ShouldPauseRequests() const {
    // Must be called with lock held
    return (m_processingBlocks.size() + m_blocksInFlight.size()) >= m_maxPendingBlocks;
}

// ============================================================================
// Metrics
// ============================================================================

SyncMetrics SyncManager::GetSyncMetrics() const {
    std::lock_guard<std::mutex> lock(m_mutex);

    SyncMetrics metrics;
    metrics.startTime = m_syncStartTime;
    metrics.totalHeadersReceived = m_totalHeadersReceived;
    metrics.totalBlocksReceived = m_totalBlocksReceived;
    metrics.totalStalls = m_stallStats.totalStalls;
    metrics.retriesAttempted = m_stallStats.retriesAttempted;
    metrics.retriesSucceeded = m_stallStats.retriesSucceeded;

    auto now = std::chrono::steady_clock::now();
    metrics.elapsedTime = std::chrono::duration_cast<std::chrono::milliseconds>(
        now - m_syncStartTime);

    // Calculate throughput
    if (metrics.elapsedTime.count() > 0) {
        double seconds = metrics.elapsedTime.count() / 1000.0;
        metrics.headersPerSecond = static_cast<double>(m_totalHeadersReceived) / seconds;
        metrics.blocksPerSecond = static_cast<double>(m_totalBlocksReceived) / seconds;
    }

    // Calculate peer contributions
    uint64_t totalContributions = 0;
    for (const auto& [id, peer] : m_peers) {
        totalContributions += peer.headersContributed + peer.blocksContributed;
    }

    // Calculate contribution percentages (guard against division by zero)
    for (const auto& [id, peer] : m_peers) {
        double contribution = static_cast<double>(peer.headersContributed + peer.blocksContributed);
        metrics.peerContributionPercent[id] = (totalContributions > 0)
            ? (contribution / totalContributions) * 100.0
            : 0.0;
    }

    return metrics;
}

void SyncManager::UpdateMetrics() {
    // Must be called with lock held
    auto now = std::chrono::steady_clock::now();
    m_metrics.elapsedTime = std::chrono::duration_cast<std::chrono::milliseconds>(
        now - m_syncStartTime);

    if (m_metrics.elapsedTime.count() > 0) {
        double seconds = m_metrics.elapsedTime.count() / 1000.0;
        m_metrics.headersPerSecond = static_cast<double>(m_totalHeadersReceived) / seconds;
        m_metrics.blocksPerSecond = static_cast<double>(m_totalBlocksReceived) / seconds;
    }
}

// ============================================================================
// IBD Sync Peer Management
// ============================================================================

std::optional<uint64_t> SyncManager::GetSyncPeer() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_syncPeer.has_value() && m_peers.count(*m_syncPeer) > 0) {
        return m_syncPeer;
    }
    return std::nullopt;
}

uint64_t SyncManager::SelectSyncPeer() {
    std::lock_guard<std::mutex> lock(m_mutex);
    return SelectSyncPeerUnlocked();
}

uint64_t SyncManager::SelectSyncPeerUnlocked() {
    // Must be called with lock already held
    // This is a non-const method that modifies m_syncPeer

    logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:SelectSyncPeerUnlocked",
        "Called: m_syncPeer=" + (m_syncPeer.has_value() ? std::to_string(*m_syncPeer) : "none") +
        " numPeers=" + std::to_string(m_peers.size()));

    // If we already have a valid sync peer, keep using it for continuity
    if (m_syncPeer.has_value() && m_peers.count(*m_syncPeer) > 0) {
        logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:SelectSyncPeerUnlocked",
            "Keeping existing sync peer: " + std::to_string(*m_syncPeer));
        return *m_syncPeer;
    }

    // Clean up expired entries from recently failed peers
    auto now = std::chrono::steady_clock::now();
    for (auto it = m_recentlyFailedSyncPeers.begin(); it != m_recentlyFailedSyncPeers.end();) {
        if (now - it->second > SYNC_PEER_RETRY_DELAY) {
            it = m_recentlyFailedSyncPeers.erase(it);
        } else {
            ++it;
        }
    }

    // Selection criteria:
    // 1. Must have height greater than our current header chain
    // 2. Skip recently failed peers
    // 3. Prefer peers we're already syncing headers from (continuity)
    // 4. Prefer peers with highest reported height
    // 5. Use peer score as tiebreaker

    int ourHeight = m_headerChain.GetHeight();
    uint64_t bestPeer = 0;
    int bestHeight = ourHeight;
    int bestScore = -1;
    bool bestAlreadySyncing = false;

    logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:SelectSyncPeerUnlocked",
        "ourHeight=" + std::to_string(ourHeight) + " scanning " + std::to_string(m_peers.size()) + " peers");

    for (const auto& [id, peer] : m_peers) {
        // Skip recently failed sync peers
        if (m_recentlyFailedSyncPeers.count(id) > 0) {
            logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:SelectSyncPeerUnlocked",
                "Skipping peer " + std::to_string(id) + " - recently failed");
            continue;
        }

        // Must have more blocks than us
        if (peer.bestHeight <= ourHeight) {
            logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:SelectSyncPeerUnlocked",
                "Skipping peer " + std::to_string(id) + " - bestHeight=" + std::to_string(peer.bestHeight) +
                " <= ourHeight=" + std::to_string(ourHeight));
            continue;
        }

        bool alreadySyncing = peer.headersSync;
        int score = m_peerScorer.GetScore(id);

        // Prefer peers we're already syncing from for continuity
        if (alreadySyncing && !bestAlreadySyncing) {
            bestPeer = id;
            bestHeight = peer.bestHeight;
            bestScore = score;
            bestAlreadySyncing = true;
            continue;
        }

        // If both are syncing or both are not, use height then score
        if (alreadySyncing == bestAlreadySyncing) {
            if (peer.bestHeight > bestHeight ||
                (peer.bestHeight == bestHeight && score > bestScore)) {
                bestPeer = id;
                bestHeight = peer.bestHeight;
                bestScore = score;
                bestAlreadySyncing = alreadySyncing;
            }
        }
    }

    if (bestPeer != 0) {
        m_syncPeer = bestPeer;
        m_syncPeerSelectedTime = now;
        logging::GetLogger().Info(logging::Category::NET, "syncman.cpp:SelectSyncPeerUnlocked",
            "Selected sync peer: " + std::to_string(bestPeer) +
            " height=" + std::to_string(bestHeight) + " score=" + std::to_string(bestScore));
    } else {
        logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:SelectSyncPeerUnlocked",
            "No eligible sync peer found (all peers have height <= ourHeight or are recently failed)");
    }
    return bestPeer;
}

bool SyncManager::ShouldUseMultiPeerSync() const {
    std::lock_guard<std::mutex> lock(m_mutex);

    // After IBD completion, always use multi-peer sync
    if (!blocksync::IsInitialBlockDownload()) {
        return true;
    }

    // During IBD, check if best header is recent (< 24 hours)
    // If so, we're close to catching up and can use multi-peer for faster sync
    auto bestHeader = m_headerChain.GetBestHeader();
    if (!bestHeader) {
        return false;  // No headers yet, stick with single peer
    }

    auto now = std::chrono::system_clock::now();
    auto nowSeconds = std::chrono::duration_cast<std::chrono::seconds>(
        now.time_since_epoch()).count();
    int64_t headerAge = nowSeconds - static_cast<int64_t>(bestHeader->nTime);

    // 24 hours in seconds
    constexpr int64_t RECENT_HEADER_THRESHOLD = 24 * 60 * 60;

    return headerAge < RECENT_HEADER_THRESHOLD;
}

void SyncManager::ClearSyncPeer() {
    std::lock_guard<std::mutex> lock(m_mutex);

    // Track the failed peer to avoid re-selecting them immediately
    if (m_syncPeer.has_value()) {
        m_recentlyFailedSyncPeers[*m_syncPeer] = std::chrono::steady_clock::now();
    }

    m_syncPeer = std::nullopt;
    m_headersSyncStarted = false;
}

void SyncManager::HandleHeadersTimeout(NodeId peerId) {
    std::lock_guard<std::mutex> lock(m_mutex);

    // Only act if we have alternative outbound peers
    size_t outboundCount = CountOutboundPeersUnlocked();

    if (m_syncStartedCount == 1 && outboundCount > 1) {
        // Track this peer as recently failed
        m_recentlyFailedSyncPeers[peerId] = std::chrono::steady_clock::now();

        // Request disconnect via callback
        if (m_disconnectPeer) {
            m_disconnectPeer(peerId, "headers sync timeout");
        }

        // Reset sync state
        if (m_syncStartedCount > 0) {
            m_syncStartedCount--;
        }

        // Clear sync peer and select a new one
        m_syncPeer = std::nullopt;
        m_headersSyncStarted = false;

        // Try to select a replacement sync peer
        SelectSyncPeerUnlocked();
    }
}

size_t SyncManager::CountOutboundPeers() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return CountOutboundPeersUnlocked();
}

size_t SyncManager::CountOutboundPeersUnlocked() const {
    // Must be called with lock held
    size_t count = 0;
    for (const auto& [id, info] : m_peers) {
        if (info.isOutbound) {
            count++;
        }
    }
    return count;
}

void SyncManager::RequestHeaders() {
    // If we've transitioned to multi-peer mode, request from all peers
    if (m_multiPeerSyncEnabled || !blocksync::IsInitialBlockDownload()) {
        // Request from all peers that can serve blocks
        std::vector<uint256> locator = m_headerChain.GetLocator();

        for (auto& [peerId, info] : m_peers) {
            if (info.CanServeBlocks() && !info.headersSync) {
                info.headersSync = true;
                info.sentGetHeaders = true;
                info.lastHeaderTime = std::chrono::steady_clock::now();

                if (m_requestHeaders) {
                    m_requestHeaders(peerId, locator, uint256());
                }
            }
        }
        return;
    }

    // During IBD with no sync peer selected, only request from one peer
    // This prevents wasted bandwidth on header chains that may fork
    // NOTE: Must call Unlocked variant since RequestHeaders() is always called
    // with m_mutex already held (from ProcessHeaders, StartSync, or CheckStalls)
    if (m_syncStartedCount == 0) {
        uint64_t syncPeer = SelectSyncPeerUnlocked();
        if (syncPeer != 0) {
            m_syncStartedCount++;

            auto it = m_peers.find(syncPeer);
            if (it != m_peers.end()) {
                PeerSyncState& peer = it->second;
                peer.headersSync = true;
                peer.sentGetHeaders = true;
                peer.lastHeaderTime = std::chrono::steady_clock::now();

                // Get locator from our chain
                std::vector<uint256> locator = m_headerChain.GetLocator();

                // Send getheaders to sync peer only
                if (m_requestHeaders) {
                    m_requestHeaders(syncPeer, locator, uint256());
                }
            }
        }
        return;
    }

    // Already syncing headers from a single peer during IBD
    // Only request more if the current sync peer is done
    uint64_t peerId = FindBestPeerForHeaders();
    if (peerId == 0) return;

    auto it = m_peers.find(peerId);
    if (it == m_peers.end()) return;

    PeerSyncState& peer = it->second;
    peer.headersSync = true;
    peer.sentGetHeaders = true;
    peer.lastHeaderTime = std::chrono::steady_clock::now();

    // Get locator from our chain
    std::vector<uint256> locator = m_headerChain.GetLocator();

    // Send getheaders
    if (m_requestHeaders) {
        m_requestHeaders(peerId, locator, uint256());
    }
}

void SyncManager::RequestBlocks() {
    logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:RequestBlocks",
        "Called: blocksInFlight=" + std::to_string(m_blocksInFlight.size()) +
        " maxBlocksInFlight=" + std::to_string(m_maxBlocksInFlight) +
        " multiPeerSyncEnabled=" + std::to_string(m_multiPeerSyncEnabled) +
        " isIBD=" + std::to_string(blocksync::IsInitialBlockDownload()));

    // Check backpressure
    if (ShouldPauseRequests()) {
        logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:RequestBlocks",
            "Paused due to backpressure");
        return;
    }

    // Don't request more if we have enough in flight
    if (m_blocksInFlight.size() >= m_maxBlocksInFlight) {
        logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:RequestBlocks",
            "Skipping: enough blocks in flight");
        return;
    }

    // Use multi-peer mode if we've transitioned, or if IBD is complete
    // This follows BIP-130 principles for efficient synchronization
    if (m_multiPeerSyncEnabled || !blocksync::IsInitialBlockDownload()) {
        logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:RequestBlocks",
            "Using multi-peer mode");
        RequestBlocksMultiPeer();
        return;
    }

    // Still in single-peer IBD mode
    logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:RequestBlocks",
        "Using single-peer mode");
    RequestBlocksSinglePeer();
}

uint64_t SyncManager::FindBestPeerForHeaders() const {
    // Use peer scoring to find best peer
    auto bestPeers = m_peerScorer.GetBestHeaderPeers(5);

    int bestHeight = m_headerChain.GetHeight();
    uint64_t bestPeer = 0;
    int bestScore = -1;

    for (uint64_t id : bestPeers) {
        auto it = m_peers.find(id);
        if (it == m_peers.end()) continue;

        const auto& peer = it->second;
        if (peer.headersSync) continue;  // Already syncing from this peer
        if (peer.bestHeight <= bestHeight) continue;  // Doesn't have more headers

        int score = m_peerScorer.GetScore(id);
        if (score > bestScore) {
            bestScore = score;
            bestPeer = id;
        }
    }

    // Fallback to original logic if no scored peer found
    if (bestPeer == 0) {
        for (const auto& [id, peer] : m_peers) {
            if (!peer.headersSync && peer.bestHeight > bestHeight) {
                bestPeer = id;
                bestHeight = peer.bestHeight;
            }
        }
    }

    return bestPeer;
}

void SyncManager::UpdateState() {
    // Check for transition to multi-peer mode
    // This enables parallel downloads when we're close to catching up
    if (!m_multiPeerSyncEnabled && ShouldTransitionToMultiPeer()) {
        TransitionToMultiPeerSync();
    }

    int headerHeight = m_headerChain.GetHeight();

    // Find target height
    int targetHeight = 0;
    for (const auto& [id, peer] : m_peers) {
        if (peer.bestHeight > targetHeight) {
            targetHeight = peer.bestHeight;
        }
    }

    logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:UpdateState",
        "state=" + std::string(SyncStateToString(m_state.load())) +
        " headerHeight=" + std::to_string(headerHeight) +
        " targetHeight=" + std::to_string(targetHeight) +
        " lastBlockHeight=" + std::to_string(m_lastBlockHeight) +
        " peers=" + std::to_string(m_peers.size()));

    if (m_state == SyncState::HEADERS_DOWNLOAD) {
        // Check if headers are caught up
        if (headerHeight >= targetHeight) {
            logging::GetLogger().Info(logging::Category::NET, "syncman.cpp:UpdateState",
                "State transition: HEADERS_DOWNLOAD -> BLOCKS_DOWNLOAD "
                "(headerHeight=" + std::to_string(headerHeight) +
                " >= targetHeight=" + std::to_string(targetHeight) + ")");
            m_state = SyncState::BLOCKS_DOWNLOAD;
            RequestBlocks();
        } else {
            logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:UpdateState",
                "Still downloading headers: headerHeight=" + std::to_string(headerHeight) +
                " < targetHeight=" + std::to_string(targetHeight) +
                " (need " + std::to_string(targetHeight - headerHeight) + " more)");
        }
    } else if (m_state == SyncState::BLOCKS_DOWNLOAD) {
        // Check if blocks are caught up
        if (m_lastBlockHeight >= headerHeight) {
            logging::GetLogger().Info(logging::Category::NET, "syncman.cpp:UpdateState",
                "State transition: BLOCKS_DOWNLOAD -> COMPLETE "
                "(lastBlockHeight=" + std::to_string(m_lastBlockHeight) +
                " >= headerHeight=" + std::to_string(headerHeight) + ")");
            m_state = SyncState::COMPLETE;

            // Notify IBD end
            bool wasIBD = m_inIBD.exchange(false);
            if (wasIBD && m_ibdCallback) {
                logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:UpdateState",
                    "Notifying IBD completion callback");
                m_ibdCallback(false);
            }
        } else {
            logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:UpdateState",
                "Still downloading blocks: lastBlockHeight=" + std::to_string(m_lastBlockHeight) +
                " < headerHeight=" + std::to_string(headerHeight) +
                " (need " + std::to_string(headerHeight - m_lastBlockHeight) + " more)");
        }
    }
}

// ============================================================================
// Announcement Mode Management
// ============================================================================

void SyncManager::RecordPeerPrefersHeaders(uint64_t peerId) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_peers.find(peerId);
    if (it != m_peers.end()) {
        it->second.peerWantsHeaders = true;
        it->second.announcementMode = AnnouncementMode::HEADERS;
    }

    m_peerScorer.RecordPeerPrefersHeaders(peerId);
}

void SyncManager::RecordSentSendHeaders(uint64_t peerId) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_peers.find(peerId);
    if (it != m_peers.end()) {
        it->second.sentSendHeaders = true;
    }

    m_peerScorer.RecordSendHeadersSent(peerId);
}

void SyncManager::SetPeerSupportsCompactBlocks(uint64_t peerId, bool supports) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_peers.find(peerId);
    if (it != m_peers.end()) {
        it->second.supportsCompactBlocks = supports;
    }

    m_peerScorer.SetSupportsCompactBlocks(peerId, supports);
}

void SyncManager::SetPeerHighBandwidth(uint64_t peerId, bool enabled) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_peers.find(peerId);
    if (it != m_peers.end()) {
        it->second.isHighBandwidth = enabled;
    }

    m_peerScorer.SetHighBandwidthMode(peerId, enabled);
}

AnnouncementMode SyncManager::GetPeerAnnouncementMode(uint64_t peerId) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_peers.find(peerId);
    if (it != m_peers.end()) {
        return it->second.announcementMode;
    }
    return AnnouncementMode::HEADERS;  // Default
}

std::vector<uint64_t> SyncManager::GetHeaderAnnouncementPeers() const {
    std::lock_guard<std::mutex> lock(m_mutex);

    std::vector<uint64_t> result;
    for (const auto& [id, peer] : m_peers) {
        if (peer.peerWantsHeaders || peer.announcementMode == AnnouncementMode::HEADERS) {
            result.push_back(id);
        }
    }
    return result;
}

std::vector<uint64_t> SyncManager::GetHighBandwidthPeers() const {
    std::lock_guard<std::mutex> lock(m_mutex);

    std::vector<uint64_t> result;
    for (const auto& [id, peer] : m_peers) {
        if (peer.isHighBandwidth) {
            result.push_back(id);
        }
    }
    return result;
}

bool SyncManager::ShouldAnnounceViaHeaders(uint64_t peerId) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_peers.find(peerId);
    if (it == m_peers.end()) return false;

    // Announce via headers if:
    // 1. Peer explicitly prefers headers (sent SENDHEADERS)
    // 2. Or we're in headers announcement mode
    return it->second.peerWantsHeaders ||
           it->second.announcementMode == AnnouncementMode::HEADERS;
}

// ============================================================================
// Multi-Peer Sync Transition
// ============================================================================

bool SyncManager::ShouldTransitionToMultiPeer() const {
    // Must be called with lock held or be thread-safe

    // Already transitioned
    if (m_multiPeerSyncEnabled) {
        return false;
    }

    // Not in IBD anymore - definitely transition
    if (!blocksync::IsInitialBlockDownload()) {
        return true;
    }

    // Check if best header is recent (< 24 hours old)
    // This indicates we're close to catching up and can benefit from parallel downloads
    auto bestHeader = m_headerChain.GetBestHeader();
    if (!bestHeader) {
        return false;  // No headers yet, stick with single peer
    }

    auto now = std::chrono::system_clock::now();
    auto tipTime = std::chrono::system_clock::from_time_t(
        static_cast<time_t>(bestHeader->nTime));
    auto tipAge = std::chrono::duration_cast<std::chrono::hours>(now - tipTime);

    return tipAge < HEADERS_RECENT_THRESHOLD;
}

void SyncManager::TransitionToMultiPeerSync() {
    // Must be called with lock held

    if (m_multiPeerSyncEnabled) {
        return;  // Already transitioned
    }

    m_multiPeerSyncEnabled = true;

    // Log the transition (would use logging system in production)
    // logging::GetLogger().Info("sync",
    //     "Transitioning to multi-peer sync (best header is recent)");

    // Start requesting headers from all peers that can serve blocks
    std::vector<uint256> locator = m_headerChain.GetLocator();

    for (auto& [peerId, info] : m_peers) {
        if (info.CanServeBlocks() && !info.headersSync) {
            info.headersSync = true;
            info.sentGetHeaders = true;
            info.lastHeaderTime = std::chrono::steady_clock::now();

            if (m_requestHeaders) {
                m_requestHeaders(peerId, locator, uint256());
            }
            m_syncStartedCount++;
        }
    }
}

void SyncManager::RequestBlocksSinglePeer() {
    // Must be called with lock held
    // Download blocks from designated sync peer only (IBD mode)

    logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:RequestBlocksSinglePeer",
        "Called: syncPeer=" + (m_syncPeer.has_value() ? std::to_string(*m_syncPeer) : "none"));

    // Get or select sync peer
    if (!m_syncPeer.has_value() || m_peers.count(*m_syncPeer) == 0) {
        uint64_t selected = SelectSyncPeer();
        if (selected == 0) {
            logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:RequestBlocksSinglePeer",
                "No eligible sync peer found");
            return;  // No eligible sync peer
        }
    }

    uint64_t syncPeer = *m_syncPeer;

    // Verify peer still exists
    if (m_peers.find(syncPeer) == m_peers.end()) {
        logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:RequestBlocksSinglePeer",
            "Sync peer " + std::to_string(syncPeer) + " disconnected");
        m_syncPeer.reset();
        return;
    }

    // Request blocks from sync peer only
    std::vector<uint256> toRequest = GetBlocksToRequestUnlocked(syncPeer, m_maxBlocksInFlight);
    logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:RequestBlocksSinglePeer",
        "GetBlocksToRequest returned " + std::to_string(toRequest.size()) + " blocks from peer " + std::to_string(syncPeer));
    if (!toRequest.empty() && m_requestBlocks) {
        logging::GetLogger().Info(logging::Category::NET, "syncman.cpp:RequestBlocksSinglePeer",
            "Requesting " + std::to_string(toRequest.size()) + " blocks from peer " + std::to_string(syncPeer));
        m_requestBlocks(syncPeer, toRequest);
    } else if (toRequest.empty()) {
        logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:RequestBlocksSinglePeer",
            "No blocks to request (m_requestBlocks callback set: " + std::to_string(m_requestBlocks != nullptr) + ")");
    }
}

void SyncManager::RequestBlocksMultiPeer() {
    // Must be called with lock held
    // Download blocks from multiple peers in parallel (post-IBD mode)

    logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:RequestBlocksMultiPeer",
        "Called: m_blocksInFlight=" + std::to_string(m_blocksInFlight.size()) +
        " m_maxBlocksInFlight=" + std::to_string(m_maxBlocksInFlight) +
        " numPeers=" + std::to_string(m_peers.size()));

    // Use peer scoring to prioritize requests
    auto bestPeers = m_peerScorer.GetBestBlockPeers(m_peers.size());

    logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:RequestBlocksMultiPeer",
        "Got " + std::to_string(bestPeers.size()) + " best peers from scorer");

    size_t blocksNeeded = m_maxBlocksInFlight - m_blocksInFlight.size();
    size_t perPeer = (blocksNeeded + bestPeers.size() - 1) / std::max(bestPeers.size(), size_t(1));

    logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:RequestBlocksMultiPeer",
        "blocksNeeded=" + std::to_string(blocksNeeded) + " perPeer=" + std::to_string(perPeer));

    size_t totalRequested = 0;
    for (uint64_t id : bestPeers) {
        if (perPeer == 0) break;
        if (m_peers.find(id) == m_peers.end()) {
            logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:RequestBlocksMultiPeer",
                "Peer " + std::to_string(id) + " not found in m_peers, skipping");
            continue;
        }

        std::vector<uint256> toRequest = GetBlocksToRequestUnlocked(id, perPeer);

        if (!toRequest.empty() && m_requestBlocks) {
            logging::GetLogger().Info(logging::Category::NET, "syncman.cpp:RequestBlocksMultiPeer",
                "Requesting " + std::to_string(toRequest.size()) + " blocks from peer " + std::to_string(id));
            m_requestBlocks(id, toRequest);
            totalRequested += toRequest.size();
        } else if (toRequest.empty()) {
            logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:RequestBlocksMultiPeer",
                "GetBlocksToRequestUnlocked returned empty for peer " + std::to_string(id));
        }
    }

    logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:RequestBlocksMultiPeer",
        "Total blocks requested: " + std::to_string(totalRequested));
}

void SyncManager::ResetSyncState() {
    std::lock_guard<std::mutex> lock(m_mutex);

    // Reset multi-peer transition state
    m_multiPeerSyncEnabled = false;
    m_syncPeer.reset();
    m_syncStartedCount = 0;
    m_headersSyncStarted = false;

    // Clear recently failed peers
    m_recentlyFailedSyncPeers.clear();

    // Reset stalling state
    m_peerStallingStart.clear();
    m_blockStallingTimeout = std::chrono::duration_cast<std::chrono::milliseconds>(BLOCK_STALLING_TIMEOUT_DEFAULT);

    // Reset peer sync states
    for (auto& [id, peer] : m_peers) {
        peer.headersSync = false;
        peer.headerRangeStart = -1;
        peer.headerRangeEnd = -1;
    }
}

// ============================================================================
// IBD Sync Peer Management (Stall Detection)
// ============================================================================

bool SyncManager::IsSyncPeer(uint64_t peerId) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_syncPeer.has_value() && *m_syncPeer == peerId;
}

void SyncManager::CheckSyncPeerStall() {
    std::lock_guard<std::mutex> lock(m_mutex);

    // Only check during IBD with an active sync peer
    if (!blocksync::IsInitialBlockDownload() || !m_syncPeer.has_value()) {
        logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:CheckSyncPeerStall",
            "Skipping: isIBD=" + std::to_string(blocksync::IsInitialBlockDownload()) +
            " hasSyncPeer=" + std::to_string(m_syncPeer.has_value()));
        return;
    }

    NodeId syncPeer = *m_syncPeer;
    auto it = m_peers.find(syncPeer);
    if (it == m_peers.end()) {
        // Sync peer no longer exists - clear and try to select a new one
        logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:CheckSyncPeerStall",
            "Sync peer " + std::to_string(syncPeer) + " no longer exists, selecting new peer");
        m_syncPeer = std::nullopt;
        SelectSyncPeerUnlocked();
        return;
    }

    auto now = std::chrono::steady_clock::now();

    // Check if we're stalling on blocks
    if (m_state == SyncState::BLOCKS_DOWNLOAD && !m_blocksInFlight.empty()) {
        // Find oldest in-flight request from sync peer
        std::chrono::steady_clock::time_point oldestRequest = now;
        bool hasInflightFromSyncPeer = false;

        for (const auto& [hash, request] : m_blocksInFlight) {
            if (request.peerId == syncPeer) {
                hasInflightFromSyncPeer = true;
                if (request.requestTime < oldestRequest) {
                    oldestRequest = request.requestTime;
                }
            }
        }

        if (hasInflightFromSyncPeer) {
            auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - oldestRequest);
            logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:CheckSyncPeerStall",
                "Block stall check: peer=" + std::to_string(syncPeer) +
                " elapsed=" + std::to_string(elapsed.count()) + "ms" +
                " timeout=" + std::to_string(m_blockStallingTimeout.count()) + "ms");
            if (elapsed > m_blockStallingTimeout) {
                logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:CheckSyncPeerStall",
                    "Block download stall detected on sync peer " + std::to_string(syncPeer));
                HandleSyncPeerStallUnlocked(syncPeer);
                return;
            }
        }
    }

    // Check if we're stalling on headers
    if (m_state == SyncState::HEADERS_DOWNLOAD && it->second.headersSync) {
        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            now - it->second.lastHeaderTime);

        auto headersTimeout = std::chrono::duration_cast<std::chrono::milliseconds>(HEADERS_RESPONSE_TIME);
        logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:CheckSyncPeerStall",
            "Headers stall check: peer=" + std::to_string(syncPeer) +
            " elapsed=" + std::to_string(elapsed.count()) + "ms" +
            " timeout=" + std::to_string(headersTimeout.count()) + "ms");
        if (elapsed > headersTimeout) {
            logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:CheckSyncPeerStall",
                "Headers download stall detected on sync peer " + std::to_string(syncPeer));
            HandleSyncPeerStallUnlocked(syncPeer);
        }
    }
}

void SyncManager::HandleSyncPeerStall(NodeId stalledPeer) {
    std::lock_guard<std::mutex> lock(m_mutex);
    HandleSyncPeerStallUnlocked(stalledPeer);
}

void SyncManager::HandleSyncPeerStallUnlocked(NodeId stalledPeer) {
    // Must be called with lock held
    logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:HandleSyncPeerStallUnlocked",
        "Handling stall for peer " + std::to_string(stalledPeer) +
        " currentTimeout=" + std::to_string(m_blockStallingTimeout.count()) + "ms");

    // Increase timeout with exponential backoff (double it, up to max)
    auto newTimeout = m_blockStallingTimeout * 2;
    auto maxTimeout = std::chrono::duration_cast<std::chrono::milliseconds>(BLOCK_STALLING_TIMEOUT_MAX);
    if (newTimeout > maxTimeout) {
        newTimeout = maxTimeout;
        logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:HandleSyncPeerStallUnlocked",
            "Timeout capped at max: " + std::to_string(maxTimeout.count()) + "ms");
    }
    m_blockStallingTimeout = newTimeout;
    logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:HandleSyncPeerStallUnlocked",
        "New stalling timeout: " + std::to_string(m_blockStallingTimeout.count()) + "ms");

    // Count alternative outbound peers
    size_t outboundCount = 0;
    for (const auto& [id, peer] : m_peers) {
        if (peer.isOutbound && id != stalledPeer) {
            outboundCount++;
        }
    }
    logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:HandleSyncPeerStallUnlocked",
        "Alternative outbound peers available: " + std::to_string(outboundCount));

    // Disconnect the stalled peer if we have alternatives and callback is set
    // NOLINTNEXTLINE(readability-simplify-boolean-expr) lgtm[cpp/constant-comparison]: outboundCount can be 0 if no peers
    if (outboundCount > 0) {
        if (m_disconnectPeer) {
            logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:HandleSyncPeerStallUnlocked",
                "Disconnecting stalled peer " + std::to_string(stalledPeer));
            m_disconnectPeer(stalledPeer, "sync peer stalled");
        }
    } else {
        logging::GetLogger().Debug(logging::Category::NET, "syncman.cpp:HandleSyncPeerStallUnlocked",
            "Not disconnecting peer " + std::to_string(stalledPeer) + " - no alternatives available");
    }

    // Mark peer as recently failed
    m_recentlyFailedSyncPeers[stalledPeer] = std::chrono::steady_clock::now();

    // Clear sync peer state
    m_syncPeer = std::nullopt;
    m_headersSyncStarted = false;
    if (m_syncStartedCount > 0) {
        m_syncStartedCount--;
    }

    // Clear stalling state for this peer
    m_peerStallingStart.erase(stalledPeer);

    // Record in stall stats
    m_stallStats.totalStalls++;
    m_stallStats.currentStalls++;
    m_stallStats.lastStallTime = std::chrono::steady_clock::now();
    m_peerScorer.RecordStall(stalledPeer);

    // Try to select a new sync peer
    SelectSyncPeerUnlocked();
}

void SyncManager::UpdateStallingState(NodeId peerId) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto now = std::chrono::steady_clock::now();

    // Count blocks in flight from this peer
    size_t inFlightFromPeer = 0;
    for (const auto& [hash, request] : m_blocksInFlight) {
        if (request.peerId == peerId) {
            inFlightFromPeer++;
        }
    }

    // If window is full (can't request more), start or continue stalling timer
    if (inFlightFromPeer >= m_maxBlocksInFlight) {
        if (m_peerStallingStart.find(peerId) == m_peerStallingStart.end()) {
            m_peerStallingStart[peerId] = now;
        }
    } else {
        // Window has capacity, clear stalling timer
        m_peerStallingStart.erase(peerId);
    }
}

} // namespace blocksync
