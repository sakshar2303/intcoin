// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <sync/syncman.h>

#include <algorithm>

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
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_headerChain.Initialize(genesis, params)) {
        return false;
    }

    m_state = SyncState::IDLE;
    m_lastBlockHeight = 0;

    return true;
}

void SyncManager::Shutdown() {
    std::lock_guard<std::mutex> lock(m_mutex);

    m_state = SyncState::IDLE;
    m_peers.clear();
    m_blocksInFlight.clear();
}

void SyncManager::RegisterPeer(uint64_t peerId, int height, const uint256& bestHash) {
    std::lock_guard<std::mutex> lock(m_mutex);

    // SECURITY: Validate peer height to prevent integer overflow and unreasonable claims
    // Negative heights are invalid, and heights exceeding MAX_REASONABLE_HEIGHT are suspicious
    if (height < 0 || height > MAX_REASONABLE_HEIGHT) {
        // Reject peer with invalid height - don't add to peers map
        return;
    }

    PeerSyncState state;
    state.peerId = peerId;
    state.startHeight = m_headerChain.GetHeight();
    state.bestHeight = height;
    state.bestHash = bestHash;

    m_peers[peerId] = state;

    // Register with peer scorer
    m_peerScorer.RegisterPeer(peerId);

    // Check if we need to start syncing
    if (m_state == SyncState::IDLE || m_state == SyncState::COMPLETE) {
        if (height > m_headerChain.GetHeight()) {
            m_state = SyncState::HEADERS_DOWNLOAD;
            m_syncStartTime = std::chrono::steady_clock::now();
        }
    }
}

void SyncManager::UnregisterPeer(uint64_t peerId) {
    std::lock_guard<std::mutex> lock(m_mutex);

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
}

void SyncManager::ProcessHeaders(uint64_t peerId, const std::vector<CBlockHeader>& headers) {
    if (headers.empty()) {
        return;
    }

    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_peers.find(peerId);
    if (it == m_peers.end()) {
        return;  // Unknown peer
    }

    PeerSyncState& peer = it->second;
    peer.lastHeaderTime = std::chrono::steady_clock::now();

    // Add headers to chain
    std::string error;
    size_t accepted = m_headerChain.AddHeaders(headers, error);

    if (accepted > 0) {
        // Request more headers if we got a full batch
        if (accepted == MAX_HEADERS_RESULTS) {
            RequestHeaders();
        } else {
            // We've caught up with this peer's headers
            peer.headersSync = false;

            // Check if we're done with headers
            UpdateState();
        }
    }
}

void SyncManager::ProcessBlock(uint64_t peerId, const CBlock& block) {
    uint256 hash = block.GetHash();

    std::lock_guard<std::mutex> lock(m_mutex);

    // Remove from in-flight
    auto it = m_blocksInFlight.find(hash);
    if (it != m_blocksInFlight.end()) {
        m_blocksInFlight.erase(it);
    }

    // Mark as downloaded
    m_downloadedBlocks.insert(hash);

    // Update progress
    CBlockIndex* index = m_headerChain.GetBlockIndex(hash);
    if (index && index->nHeight > m_lastBlockHeight) {
        m_lastBlockHeight = index->nHeight;
        m_lastBlockTime = std::chrono::steady_clock::now();
    }

    // Request more blocks
    RequestBlocks();

    // Update state
    UpdateState();
}

SyncProgress SyncManager::GetProgress() const {
    std::lock_guard<std::mutex> lock(m_mutex);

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
    if (progress.targetHeight > 0) {
        if (m_state == SyncState::HEADERS_DOWNLOAD) {
            progress.progress = static_cast<double>(progress.headerHeight) /
                               static_cast<double>(progress.targetHeight) * 0.5;
        } else if (m_state == SyncState::BLOCKS_DOWNLOAD) {
            progress.progress = 0.5 + static_cast<double>(progress.blockHeight) /
                               static_cast<double>(progress.headerHeight) * 0.5;
        } else if (m_state == SyncState::COMPLETE) {
            progress.progress = 1.0;
        }
    }

    return progress;
}

bool SyncManager::NeedsSync() const {
    std::lock_guard<std::mutex> lock(m_mutex);

    int ourHeight = m_headerChain.GetHeight();

    for (const auto& [id, peer] : m_peers) {
        if (peer.bestHeight > ourHeight) {
            return true;
        }
    }

    return false;
}

void SyncManager::StartSync() {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (m_state != SyncState::IDLE && m_state != SyncState::COMPLETE) {
        return;  // Already syncing
    }

    if (m_peers.empty()) {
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

    std::vector<uint256> toRequest;

    auto peerIt = m_peers.find(peerId);
    if (peerIt == m_peers.end()) {
        return toRequest;
    }

    // Walk the header chain and find blocks we need
    CBlockIndex* tip = m_headerChain.GetBestHeader();
    if (!tip) return toRequest;

    // Collect all headers from genesis to tip
    std::vector<CBlockIndex*> chain;
    CBlockIndex* current = tip;
    while (current) {
        chain.push_back(current);
        current = current->pprev;
    }
    std::reverse(chain.begin(), chain.end());

    // SECURITY: Bounds check to prevent integer overflow
    // m_lastBlockHeight is validated to be reasonable when set
    if (m_lastBlockHeight < 0) {
        return toRequest;  // Invalid state
    }

    // Calculate safe starting index, avoiding overflow
    size_t startIndex = static_cast<size_t>(m_lastBlockHeight) + 1;
    if (startIndex > chain.size()) {
        // Already at or past chain tip
        return toRequest;
    }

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
    std::lock_guard<std::mutex> lock(m_mutex);

    auto now = std::chrono::steady_clock::now();

    // Check header sync stalls
    if (m_state == SyncState::HEADERS_DOWNLOAD) {
        for (auto& [id, peer] : m_peers) {
            if (peer.headersSync) {
                auto elapsed = now - peer.lastHeaderTime;
                if (elapsed > HEADERS_TIMEOUT) {
                    // Header sync stalled, try another peer
                    peer.headersSync = false;
                    RequestHeaders();
                    break;
                }
            }
        }
    }

    // Check block download stalls
    std::vector<uint256> stalled;
    for (auto& [hash, request] : m_blocksInFlight) {
        auto elapsed = now - request.requestTime;
        if (elapsed > STALL_TIMEOUT) {
            stalled.push_back(hash);
        }
    }

    // Retry stalled blocks
    for (const uint256& hash : stalled) {
        auto& request = m_blocksInFlight[hash];
        request.attempts++;

        if (request.attempts > 3) {
            // Give up on this block for now
            m_blocksInFlight.erase(hash);
        } else {
            // Find another peer to request from
            for (auto& [id, peer] : m_peers) {
                if (id != request.peerId) {
                    request.peerId = id;
                    request.requestTime = now;

                    if (m_requestBlocks) {
                        m_requestBlocks(id, {hash});
                    }
                    break;
                }
            }
        }
    }
}

void SyncManager::RequestHeaders() {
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
    // Don't request more if we have enough in flight
    if (m_blocksInFlight.size() >= MAX_BLOCKS_IN_FLIGHT) {
        return;
    }

    // Request from each peer
    size_t blocksNeeded = MAX_BLOCKS_IN_FLIGHT - m_blocksInFlight.size();
    size_t perPeer = (blocksNeeded + m_peers.size() - 1) / std::max(m_peers.size(), size_t(1));

    for (auto& [id, peer] : m_peers) {
        if (perPeer == 0) break;

        std::vector<uint256> toRequest = GetBlocksToRequest(id, perPeer);

        if (!toRequest.empty() && m_requestBlocks) {
            m_requestBlocks(id, toRequest);
        }
    }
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
    int headerHeight = m_headerChain.GetHeight();

    // Find target height
    int targetHeight = 0;
    for (const auto& [id, peer] : m_peers) {
        if (peer.bestHeight > targetHeight) {
            targetHeight = peer.bestHeight;
        }
    }

    if (m_state == SyncState::HEADERS_DOWNLOAD) {
        // Check if headers are caught up
        if (headerHeight >= targetHeight) {
            m_state = SyncState::BLOCKS_DOWNLOAD;
            RequestBlocks();
        }
    } else if (m_state == SyncState::BLOCKS_DOWNLOAD) {
        // Check if blocks are caught up
        if (m_lastBlockHeight >= headerHeight) {
            m_state = SyncState::COMPLETE;

            // Notify IBD end
            bool wasIBD = m_inIBD.exchange(false);
            if (wasIBD && m_ibdCallback) {
                m_ibdCallback(false);
            }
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

} // namespace blocksync
