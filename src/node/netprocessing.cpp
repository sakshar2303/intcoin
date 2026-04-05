// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <node/netprocessing.h>
#include <blockfilter/blockfilterindex.h>
#include <consensus/amount.h>
#include <consensus/dos_protection.h>
#include <consensus/validation.h>
#include <crypto/interface/random.h>
#include <net/netmessage.h>
#include <net/params.h>
#include <net/selfconn.h>
#include <net/txreconciliation.h>
#include <script/script.h>
#include <sync/ibd.h>
#include <util/logging.h>
#include <util/serialize.h>

#include <cstring>
#include <set>

namespace {
// Get current time
inline int64_t GetTime() {
    return std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

// SECURITY: Generate cryptographically secure random nonce.
// Uses the crypto module's CSRNG which is seeded from OS entropy.
// This prevents nonce prediction attacks on ping/pong validation.
inline uint64_t GetRandNonce() {
    return crypto::GetRandomUInt64();
}

// Convert DisconnectReason to user-friendly string for logging
[[maybe_unused]] const char* DisconnectReasonString(net::DisconnectReason reason) {
    switch (reason) {
        case net::DisconnectReason::NONE: return "none";
        case net::DisconnectReason::REQUESTED: return "requested by us";
        case net::DisconnectReason::PEER_REQUESTED: return "requested by peer";
        case net::DisconnectReason::TIMEOUT_EXPIRED: return "connection timed out";
        case net::DisconnectReason::PROTOCOL_ERROR: return "protocol error";
        case net::DisconnectReason::HANDSHAKE_FAILED: return "handshake failed";
        case net::DisconnectReason::MISBEHAVING: return "peer misbehaving";
        case net::DisconnectReason::DUPLICATE_CONN: return "duplicate/self connection";
        case net::DisconnectReason::TOO_MANY_CONNECTIONS: return "too many connections";
        case net::DisconnectReason::BANNED: return "peer is banned";
        case net::DisconnectReason::SOCK_ERROR: return "socket error";
        case net::DisconnectReason::NETWORK_ERROR: return "network error";
        case net::DisconnectReason::CONNECTION_FAILED: return "connection failed";
        case net::DisconnectReason::PEER_DISCONNECTED: return "peer disconnected";
        default: return "unknown";
    }
}

// Format services flags for logging
std::string FormatServices(uint64_t services) {
    std::string result;
    if (services & net::NODE_NETWORK) result += "NETWORK ";
    if (services & net::NODE_NETWORK_LIMITED) result += "NETWORK_LIMITED ";
    if (services & net::NODE_COMPACT_FILTERS) result += "COMPACT_FILTERS ";
    if (services & net::NODE_PQ) result += "POST_QUANTUM ";
    if (result.empty()) result = "NONE";
    return result;
}
}

namespace node {

// ============================================================================
// NetProcessing Implementation
// ============================================================================

NetProcessing::NetProcessing(const Dependencies& deps)
    : m_chainState{deps.chainState}
    , m_mempool{deps.mempool}
    , m_connman{deps.connman}
    , m_syncManager{deps.syncManager}
    , m_params{deps.params}
{
}

NetProcessing::~NetProcessing() = default;

bool NetProcessing::Initialize() {
    if (!m_chainState || !m_mempool || !m_connman || !m_params) {
        return false;
    }

    // Initialize headers presync with minimum work threshold
    // For mature chains, use nMinimumChainWork as the presync threshold
    // For new chains (nMinimumChainWork == 0), skip presync entirely since
    // there's no established chain work to validate against
    const auto& chainParams = net::GetActiveChainParams();
    uint256 minPresyncWork = chainParams.nMinimumChainWork;

    if (minPresyncWork.IsNull()) {
        // New chain - skip presync (no minimum work requirement)
        m_presyncComplete = true;
    } else {
        uint256 genesisHash = m_params->hashGenesisBlock;
        m_headersPresync.Initialize(minPresyncWork, genesisHash);

        // If chain already has significant work, skip presync
        if (m_chainState->ActiveHeight() > 1000) {
            m_presyncComplete = true;
        }
    }

    // Set up REQSKETCHEXT callback for Erlay transaction reconciliation
    // When ProcessSketch identifies transactions we need to request, this callback
    // sends the REQSKETCHEXT message to the peer
    if (net::IsErlayEnabled()) {
        net::GetTxReconciliation().SetReqSketchExtCallback(
            [this](uint64_t peerId, const std::vector<net::ShortTxId>& shortIds) {
                if (m_connman && !shortIds.empty()) {
                    auto payload = net::TxReconciliationTracker::SerializeShortIds(shortIds);
                    m_connman->SendMessage(peerId, std::string(net::msg::REQSKETCHEXT), payload);
                    logging::GetLogger().Debug(logging::Category::NET,
                        "NetProcessing::Initialize",
                        "Sent REQSKETCHEXT to peer " + std::to_string(peerId) +
                        " requesting " + std::to_string(shortIds.size()) + " short IDs");
                }
            });
    }

    m_initialized = true;
    return true;
}

void NetProcessing::Shutdown() {
    {
        std::lock_guard<std::mutex> lock(m_peersMutex);
        m_peers.clear();
    }

    // Clear sync state
    m_blockOrphans.Clear();
    m_headersPresync.Clear();

    {
        std::lock_guard<std::mutex> lock(m_cmpctMutex);
        m_cmpctReconstruction.clear();
    }

    m_presyncComplete = false;
    m_initialized = false;
}

bool NetProcessing::ProcessMessages(uint64_t peerId) {
    return true;
}

bool NetProcessing::ProcessMessage(uint64_t peerId, const std::string& command,
                                    const std::vector<uint8_t>& payload) {
    if (!m_initialized || !m_connman) {
        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessMessage",
            "Early return: m_initialized=" + std::to_string(m_initialized) +
            " m_connman=" + std::to_string(m_connman != nullptr));
        return false;
    }

    auto* peer = m_connman->GetPeer(peerId);
    if (!peer) {
        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessMessage",
            "Peer " + std::to_string(peerId) + " not found in connman");
        return false;
    }

    // Log message reception
    logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessMessage",
        "Received '" + command + "' from peer " + std::to_string(peerId) +
        " (" + peer->GetAddress().ToString() + ") size=" + std::to_string(payload.size()) + " bytes");

    // Route to appropriate handler
    // VERSION and VERACK are always allowed (part of handshake)
    if (command == net::msg::VERSION) {
        return ProcessVersionMessage(peerId, payload);
    } else if (command == net::msg::VERACK) {
        return ProcessVerackMessage(peerId);
    }

    // Must have received VERSION before any other messages (like Bitcoin Core)
    // This is the only hard requirement - once VERSION is received, other messages are allowed
    if (!peer->GetHandshakeState().versionReceived.load()) {
        logging::GetLogger().Warning(logging::Category::NET, "netprocessing.cpp:ProcessMessage",
            "Peer " + std::to_string(peerId) + " sent '" + command + "' before VERSION - misbehaving");
        Misbehaving(peerId, 10);
        return false;
    }

    // Note: We allow messages after VERSION is received, even before VERACK exchange completes.
    // This matches Bitcoin Core's behavior and handles the race condition where both sides
    // may complete their handshake at slightly different times and start sending data messages.

    // Process data messages (handshake complete)
    if (command == net::msg::INV) {
        return ProcessInvMessage(peerId, payload);
    } else if (command == net::msg::GETDATA) {
        return ProcessGetDataMessage(peerId, payload);
    } else if (command == net::msg::GETBLOCKS) {
        return ProcessGetBlocksMessage(peerId, payload);
    } else if (command == net::msg::GETHEADERS) {
        return ProcessGetHeadersMessage(peerId, payload);
    } else if (command == net::msg::TX) {
        return ProcessTxMessage(peerId, payload);
    } else if (command == net::msg::BLOCK) {
        return ProcessBlockMessage(peerId, payload);
    } else if (command == net::msg::HEADERS) {
        return ProcessHeadersMessage(peerId, payload);
    } else if (command == net::msg::PING) {
        return ProcessPingMessage(peerId, payload);
    } else if (command == net::msg::PONG) {
        return ProcessPongMessage(peerId, payload);
    } else if (command == net::msg::GETADDR) {
        return ProcessGetAddrMessage(peerId);
    } else if (command == net::msg::ADDR) {
        return ProcessAddrMessage(peerId, payload, false);
    } else if (command == net::msg::ADDRV2) {
        return ProcessAddrMessage(peerId, payload, true);
    } else if (command == net::msg::MEMPOOL) {
        return ProcessMemPoolMessage(peerId);
    } else if (command == net::msg::SENDHEADERS) {
        return ProcessSendHeadersMessage(peerId);
    } else if (command == net::msg::SENDADDRV2) {
        return ProcessSendAddrV2Message(peerId);
    } else if (command == net::msg::WTXIDRELAY) {
        return ProcessWtxidRelayMessage(peerId);
    } else if (command == net::msg::SENDCMPCT) {
        return ProcessSendCmpctMessage(peerId, payload);
    } else if (command == net::msg::CMPCTBLOCK) {
        return ProcessCmpctBlockMessage(peerId, payload);
    } else if (command == net::msg::GETBLOCKTXN) {
        return ProcessGetBlockTxnMessage(peerId, payload);
    } else if (command == net::msg::BLOCKTXN) {
        return ProcessBlockTxnMessage(peerId, payload);
    }
    // Bloom filter messages (BIP37)
    else if (command == net::msg::FILTERLOAD) {
        return ProcessFilterLoadMessage(peerId, payload);
    } else if (command == net::msg::FILTERADD) {
        return ProcessFilterAddMessage(peerId, payload);
    } else if (command == net::msg::FILTERCLEAR) {
        return ProcessFilterClearMessage(peerId);
    } else if (command == net::msg::MERKLEBLOCK) {
        return ProcessMerkleBlockMessage(peerId, payload);
    }
    // Fee filter (BIP133)
    else if (command == net::msg::FEEFILTER) {
        return ProcessFeeFilterMessage(peerId, payload);
    }
    // Compact filters (BIP157/158)
    else if (command == net::msg::GETCFILTERS) {
        return ProcessGetCFiltersMessage(peerId, payload);
    } else if (command == net::msg::CFILTER) {
        return ProcessCFilterMessage(peerId, payload);
    } else if (command == net::msg::GETCFHEADERS) {
        return ProcessGetCFHeadersMessage(peerId, payload);
    } else if (command == net::msg::CFHEADERS) {
        return ProcessCFHeadersMessage(peerId, payload);
    } else if (command == net::msg::GETCFCHECKPT) {
        return ProcessGetCFCheckptMessage(peerId, payload);
    } else if (command == net::msg::CFCHECKPT) {
        return ProcessCFCheckptMessage(peerId, payload);
    }
    // Transaction reconciliation (BIP330 Erlay)
    else if (command == net::msg::SENDTXRCNCL) {
        return ProcessSendTxRcnclMessage(peerId, payload);
    } else if (command == net::msg::REQTXRCNCL) {
        return ProcessReqTxRcnclMessage(peerId, payload);
    } else if (command == net::msg::TXRCNCL) {
        return ProcessTxRcnclMessage(peerId, payload);
    } else if (command == net::msg::SKETCH) {
        return ProcessSketchMessage(peerId, payload);
    } else if (command == net::msg::REQSKETCHEXT) {
        return ProcessReqSketchExtMessage(peerId, payload);
    }
    // Other messages
    else if (command == net::msg::NOTFOUND) {
        return ProcessNotFoundMessage(peerId, payload);
    } else if (command == net::msg::REJECT) {
        return ProcessRejectMessage(peerId, payload);
    }

    return true;
}

void NetProcessing::SendMessages() {
    std::set<uint256> txsToRelay;

    {
        std::lock_guard<std::mutex> lock(m_relayMutex);
        txsToRelay = std::move(m_txsToRelay);
        m_txsToRelay.clear();
    }

    std::vector<net::CInv> txInv;
    for (const uint256& txid : txsToRelay) {
        txInv.emplace_back(net::InvType::MSG_TX, txid);
    }

    if (!txInv.empty()) {
        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:SendMessages",
            "Processing relay queue: " + std::to_string(txInv.size()) + " transactions to relay");
    }

    std::lock_guard<std::mutex> lock(m_peersMutex);
    size_t handshakeIncomplete = 0, txRelayed = 0, txRateLimited = 0, txAlreadyKnown = 0;

    for (auto& [peerId, state] : m_peers) {
        // CRITICAL: Skip peers that haven't completed full protocol handshake
        // (VERSION/VERACK exchange both directions). This matches Bitcoin Core's
        // SendMessages() early return gate (fSuccessfullyConnected check).
        // Sending messages before handshake completes violates the P2P protocol.
        auto* peer = m_connman ? m_connman->GetPeer(peerId) : nullptr;
        if (!peer || !peer->IsHandshakeComplete()) {
            handshakeIncomplete++;
            continue;  // Handshake not complete - don't send any messages yet
        }

        // Process transaction relay
        if (!txInv.empty()) {
            std::vector<net::CInv> toSend;
            for (const auto& inv : txInv) {
                // Skip if peer already knows this tx
                if (state.knownTxs.count(inv.hash) != 0) {
                    txAlreadyKnown++;
                    continue;
                }

                // Apply rate limiting (max 7 tx/sec per peer)
                if (!state.txRateLimiter.TryConsume()) {
                    // Rate limited - defer this tx, collect for batch re-add
                    // SECURITY: Don't acquire m_relayMutex while holding m_peersMutex
                    // to avoid deadlock (consistent lock ordering)
                    txsToRelay.insert(inv.hash);  // Re-use local set
                    txRateLimited++;
                    continue;
                }

                toSend.push_back(inv);
                state.knownTxs.insert(inv.hash);
                txRelayed++;
            }
            if (!toSend.empty()) {
                logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:SendMessages",
                    "Relaying " + std::to_string(toSend.size()) + " txs to peer " + std::to_string(peerId));
                SendInv(peerId, toSend);

                // Track relay status for graceful shutdown
                {
                    std::lock_guard<std::mutex> relayTrackLock(m_txRelayMutex);
                    for (const auto& inv : toSend) {
                        m_txRelayedTo[inv.hash].insert(peerId);
                    }
                }
            }
        }

        // BIP-130: Process block announcements from per-peer queue
        SendBlockAnnouncements(peerId, state);

        // BIP-130: Try to send SENDHEADERS if we haven't yet and peer has sufficient chain work
        if (!state.fSentSendHeaders && state.pindexBestKnownBlock != nullptr && m_connman) {
            const auto& chainParams = net::GetActiveChainParams();
            if (state.pindexBestKnownBlock->nChainWork >= static_cast<CAmount>(chainParams.nMinimumChainWork.GetUint64(0))) {
                m_connman->SendMessage(peerId, net::msg::SENDHEADERS, std::vector<uint8_t>{});
                state.fSentSendHeaders = true;
                logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:SendMessages",
                    "Sent SENDHEADERS to peer " + std::to_string(peerId) + " (BIP-130 deferred)");
            }
        }
    }

    if (!txInv.empty() || handshakeIncomplete > 0) {
        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:SendMessages",
            "SendMessages complete: handshakeIncomplete=" + std::to_string(handshakeIncomplete) +
            " txRelayed=" + std::to_string(txRelayed) + " txRateLimited=" + std::to_string(txRateLimited) +
            " txAlreadyKnown=" + std::to_string(txAlreadyKnown));
    }

    // SECURITY: Re-add rate-limited transactions outside of m_peersMutex
    // to maintain consistent lock ordering and prevent deadlock
    if (!txsToRelay.empty()) {
        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:SendMessages",
            "Re-queuing " + std::to_string(txsToRelay.size()) + " rate-limited txs for next round");
        std::lock_guard<std::mutex> relayLock(m_relayMutex);
        m_txsToRelay.insert(txsToRelay.begin(), txsToRelay.end());
    }
}

void NetProcessing::InitializePeer(uint64_t peerId, int height, const uint256& bestBlock) {
    logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:InitializePeer",
        "Initializing peer " + std::to_string(peerId) + " height=" + std::to_string(height) +
        " bestBlock=" + (bestBlock.IsNull() ? "null" : bestBlock.ToString().substr(0, 16) + "..."));

    std::lock_guard<std::mutex> lock(m_peersMutex);

    PeerState state;
    state.peerId = peerId;
    state.startingHeight = height;
    state.bestKnownBlock = bestBlock;
    // Set pindexBestKnownBlock if we have the block index
    if (m_chainState && !bestBlock.IsNull()) {
        state.pindexBestKnownBlock = m_chainState->GetBlockIndex(bestBlock);
    }
    state.lastRecv = std::chrono::steady_clock::now();
    state.lastSend = state.lastRecv;

    m_peers[peerId] = std::move(state);

    if (m_syncManager) {
        m_syncManager->RegisterPeer(peerId, height, bestBlock);
    }
}

void NetProcessing::FinalizeNode(uint64_t peerId) {
    logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:FinalizeNode",
        "Finalizing peer " + std::to_string(peerId) + " - cleaning up state");

    std::lock_guard<std::mutex> lock(m_peersMutex);
    m_peers.erase(peerId);

    if (m_syncManager) {
        m_syncManager->UnregisterPeer(peerId);
    }

    // Clean up block orphans from this peer
    m_blockOrphans.RemoveOrphansForPeer(peerId);
}

void NetProcessing::StartOutboundHandshake(uint64_t peerId) {
    // Send VERSION message to initiate handshake
    SendVersion(peerId);
}

void NetProcessing::RelayTransaction(const uint256& txid, uint64_t excludePeer) {
    logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:RelayTransaction",
        "Queuing TX " + txid.ToString().substr(0, 16) + "... for relay (excludePeer=" + std::to_string(excludePeer) + ")");

    // Add to relay set for batch processing in SendMessages()
    {
        std::lock_guard<std::mutex> lock(m_relayMutex);
        m_txsToRelay.insert(txid);
    }

    // Also immediately mark the sender as knowing the tx
    if (excludePeer != 0) {
        MarkTxKnown(excludePeer, txid);
    }
}

void NetProcessing::RelayBlock(const uint256& blockHash) {
    logging::GetLogger().Info(logging::Category::NET, "netprocessing.cpp:RelayBlock",
        "RelayBlock called for hash=" + blockHash.ToString());

    // Don't relay block inv during IBD per BIP-130 relay guidelines
    // We're still catching up and shouldn't announce blocks we just learned about
    if (blocksync::IsInitialBlockDownload()) {
        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:RelayBlock",
            "Skipping relay during IBD for hash=" + blockHash.ToString());
        return;
    }

    // BIP-130: Queue block for announcement to all peers
    QueueBlockAnnouncement(blockHash);
}

void NetProcessing::QueueBlockAnnouncement(const uint256& hash) {
    std::lock_guard<std::mutex> lock(m_peersMutex);
    int peersQueued = 0;
    for (auto& [peerId, state] : m_peers) {
        // Skip if peer already knows this block
        if (state.knownBlocks.count(hash) != 0) {
            continue;
        }
        state.vBlocksToAnnounce.push_back(hash);
        peersQueued++;
    }
    logging::GetLogger().Info(logging::Category::NET, "netprocessing.cpp:QueueBlockAnnouncement",
        "Queued block announcement for " + std::to_string(peersQueued) + " peers: hash=" + hash.ToString());
}

void NetProcessing::SendBlockInv(uint64_t peerId, const std::vector<uint256>& hashes) {
    std::vector<net::CInv> inv;
    inv.reserve(hashes.size());
    for (const auto& hash : hashes) {
        inv.emplace_back(net::InvType::MSG_BLOCK, hash);
    }
    if (!inv.empty()) {
        SendInv(peerId, inv);
    }
}

void NetProcessing::SendBlockAnnouncements(uint64_t peerId, PeerState& state) {
    if (state.vBlocksToAnnounce.empty()) {
        return;
    }

    // BIP-130 checks for headers announcement
    bool useHeaders = state.fPreferHeaders;

    // Check 1: Not too many blocks
    if (useHeaders && state.vBlocksToAnnounce.size() > MAX_BLOCKS_TO_ANNOUNCE) {
        useHeaders = false;
        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:SendBlockAnnouncements",
            "Falling back to INV for peer " + std::to_string(peerId) + ": " +
            std::to_string(state.vBlocksToAnnounce.size()) + " blocks exceeds limit of " +
            std::to_string(MAX_BLOCKS_TO_ANNOUNCE));
    }

    // Check 2: Headers must connect
    if (useHeaders && !HeadersFormConnectedChain(state.vBlocksToAnnounce, state.pindexBestHeaderSent)) {
        useHeaders = false;
        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:SendBlockAnnouncements",
            "Falling back to INV for peer " + std::to_string(peerId) + ": headers don't connect");
    }

    // Check 3: Avoid headers for reorgs (peer needs to fetch intermediate blocks)
    if (useHeaders && WouldRequireReorg(peerId, state.vBlocksToAnnounce)) {
        useHeaders = false;
        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:SendBlockAnnouncements",
            "Falling back to INV for peer " + std::to_string(peerId) + ": would require reorg");
    }

    if (useHeaders) {
        // Build headers chain for announcement
        std::vector<CBlockHeader> headers;
        storage::CBlockIndex* pBestIndex = nullptr;

        for (const auto& hash : state.vBlocksToAnnounce) {
            auto* pindex = m_chainState->GetBlockIndex(hash);
            if (!pindex) continue;

            headers.push_back(pindex->GetBlockHeader());
            pBestIndex = pindex;
        }

        if (!headers.empty()) {
            // Send HEADERS message
            SendHeaders(peerId, headers);
            state.pindexBestHeaderSent = pBestIndex;
            for (const auto& hash : state.vBlocksToAnnounce) {
                state.knownBlocks.insert(hash);
            }
        }
    } else {
        // Fall back to INV (peer doesn't prefer headers, too many blocks, or connectivity issues)
        SendBlockInv(peerId, state.vBlocksToAnnounce);
        for (const auto& hash : state.vBlocksToAnnounce) {
            state.knownBlocks.insert(hash);
        }
    }

    state.vBlocksToAnnounce.clear();
}

bool NetProcessing::HeadersFormConnectedChain(
    const std::vector<uint256>& blockHashes,
    const storage::CBlockIndex* pindexStart) const
{
    const storage::CBlockIndex* pPrev = pindexStart;

    for (const auto& hash : blockHashes) {
        auto* pindex = m_chainState->GetBlockIndex(hash);
        if (!pindex) {
            return false;  // Block not found
        }

        // First block must connect to start point (or be genesis if start is null)
        if (pPrev && pindex->pprev != pPrev) {
            return false;  // Chain disconnected
        }

        pPrev = pindex;
    }

    return true;
}

bool NetProcessing::WouldRequireReorg(
    uint64_t peerId,
    const std::vector<uint256>& blockHashes) const
{
    // NOTE: Caller must hold m_peersMutex
    auto it = m_peers.find(peerId);
    if (it == m_peers.end() || blockHashes.empty()) {
        return false;
    }
    const PeerState& peer = it->second;

    auto* firstBlock = m_chainState->GetBlockIndex(blockHashes.front());
    if (!firstBlock) {
        return true;  // Unknown block, assume reorg
    }

    // Check if first block's parent is ancestor of peer's best header
    if (peer.pindexBestHeaderSent) {
        if (firstBlock->pprev != peer.pindexBestHeaderSent) {
            // Not a direct continuation, check if it's a reorg
            // Walk up to find common ancestor
            const storage::CBlockIndex* ancestor = firstBlock->pprev;
            while (ancestor && ancestor->nHeight > peer.pindexBestHeaderSent->nHeight) {
                ancestor = ancestor->pprev;
            }
            if (ancestor != peer.pindexBestHeaderSent) {
                return true;  // Reorg detected
            }
        }
    }

    return false;
}

void NetProcessing::MaybeSendSendHeaders(uint64_t peerId) {
    // BIP-130: Defer sending SENDHEADERS until initial headers sync is complete.
    // This avoids receiving block announcements while trying to sync headers,
    // which would cause unnecessary header fetching overhead.

    std::lock_guard<std::mutex> lock(m_peersMutex);
    auto it = m_peers.find(peerId);
    if (it == m_peers.end()) {
        return;
    }

    PeerState& peer = it->second;

    // Already sent SENDHEADERS to this peer
    if (peer.fSentSendHeaders) {
        return;
    }

    // Only send SENDHEADERS after we've synced headers with this peer.
    // Check if peer's best known block has sufficient chain work.
    if (peer.pindexBestKnownBlock != nullptr && m_connman) {
        const auto& chainParams = net::GetActiveChainParams();
        if (peer.pindexBestKnownBlock->nChainWork >= static_cast<CAmount>(chainParams.nMinimumChainWork.GetUint64(0))) {
            m_connman->SendMessage(peerId, net::msg::SENDHEADERS, std::vector<uint8_t>{});
            peer.fSentSendHeaders = true;
            logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:MaybeSendSendHeaders",
                "Sent SENDHEADERS to peer " + std::to_string(peerId) + " (BIP-130 deferred)");
        }
    }
}

bool NetProcessing::PeerHasHeader(const PeerState& peer, const storage::CBlockIndex* pindex) const {
    // Check if peer likely already has this header.
    // This is used to avoid sending headers the peer already has.

    if (!pindex) {
        return false;
    }

    // Peer has it if it's an ancestor of their best known block
    if (peer.pindexBestKnownBlock != nullptr) {
        const storage::CBlockIndex* ancestor = peer.pindexBestKnownBlock->GetAncestor(pindex->nHeight);
        if (ancestor == pindex) {
            return true;
        }
    }

    // Or if we sent it to them
    if (peer.pindexBestHeaderSent != nullptr) {
        const storage::CBlockIndex* ancestor = peer.pindexBestHeaderSent->GetAncestor(pindex->nHeight);
        if (ancestor == pindex) {
            return true;
        }
    }

    return false;
}

bool NetProcessing::ShouldRequestHeaders(uint64_t peerId) const {
    std::lock_guard<std::mutex> lock(m_peersMutex);
    auto it = m_peers.find(peerId);
    if (it == m_peers.end()) return false;
    return !it->second.fSyncHeaders;
}

bool NetProcessing::Misbehaving(uint64_t peerId, int howmuch) {
    bool shouldDisconnect = false;
    int newScore = 0;
    std::string peerAddr = "unknown";

    {
        std::lock_guard<std::mutex> lock(m_peersMutex);

        auto it = m_peers.find(peerId);
        if (it == m_peers.end()) {
            logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:Misbehaving",
                "Peer " + std::to_string(peerId) + " not found in peers map - cannot track misbehavior");
            return false;
        }

        it->second.nMisbehavior += howmuch;
        newScore = it->second.nMisbehavior;

        if (it->second.nMisbehavior >= MISBEHAVIOR_THRESHOLD) {
            shouldDisconnect = true;
        }
    }

    // Get peer address for logging
    if (m_connman) {
        auto* peer = m_connman->GetPeer(peerId);
        if (peer) {
            peerAddr = peer->GetAddress().ToString();
        }
    }

    logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:Misbehaving",
        "MISBEHAVIOR: peer=" + std::to_string(peerId) + " (" + peerAddr + ") penalty=+" + std::to_string(howmuch) +
        " total=" + std::to_string(newScore) + " threshold=" + std::to_string(MISBEHAVIOR_THRESHOLD) +
        " action=" + (shouldDisconnect ? "DISCONNECT" : "continue"));

    // SECURITY: Auto-disconnect when misbehavior threshold is reached
    // This is done outside the lock to avoid potential deadlocks
    if (shouldDisconnect && m_connman) {
        auto* peer = m_connman->GetPeer(peerId);
        if (peer) {
            logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:Misbehaving",
                "Disconnecting peer " + std::to_string(peerId) + " (" + peerAddr + ") - misbehavior threshold reached");
            peer->RequestDisconnect(net::DisconnectReason::MISBEHAVING);
        }
        return true;
    }

    return false;
}

void NetProcessing::RequestBlocks(uint64_t peerId, const std::vector<uint256>& blockHashes) {
    logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:RequestBlocks",
        "Called: peerId=" + std::to_string(peerId) + " numBlocks=" + std::to_string(blockHashes.size()));

    if (blockHashes.empty()) return;

    // Convert hashes to inventory items
    std::vector<net::CInv> inv;
    inv.reserve(blockHashes.size());
    for (const auto& hash : blockHashes) {
        inv.emplace_back(net::InvType::MSG_BLOCK, hash);
    }

    logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:RequestBlocks",
        "Calling SendGetData for peer " + std::to_string(peerId) + " with " + std::to_string(inv.size()) + " items");

    // Request via getdata
    SendGetData(peerId, inv);

    logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:RequestBlocks",
        "SendGetData returned for peer " + std::to_string(peerId));
}

void NetProcessing::RequestHeaders(uint64_t peerId, const std::vector<uint256>& locator,
                                    const uint256& stop) {
    SendGetHeaders(peerId, locator, stop);
}

// ============================================================================
// Message Handlers
// ============================================================================

bool NetProcessing::ProcessVersionMessage(uint64_t peerId, const std::vector<uint8_t>& payload) {
    if (!m_connman) return false;

    auto* peer = m_connman->GetPeer(peerId);
    if (!peer) return false;

    std::string peerAddr = peer->GetAddress().ToString();

    // Reject duplicate VERSION messages
    if (peer->GetHandshakeState().versionReceived) {
        logging::GetLogger().Warning(logging::Category::NET, "netprocessing.cpp:ProcessVersionMessage",
            "Peer " + std::to_string(peerId) + " (" + peerAddr + ") sent duplicate VERSION - misbehaving");
        Misbehaving(peerId, 10);
        return false;
    }

    // Deserialize VERSION message
    try {
        DataStream ss(payload);
        net::CVersionMessage versionMsg;
        ::Unserialize(ss, versionMsg);

        logging::GetLogger().Info(logging::Category::NET, "netprocessing.cpp:ProcessVersionMessage",
            "Received VERSION from peer " + std::to_string(peerId) + " (" + peerAddr + "): " +
            "version=" + std::to_string(versionMsg.nVersion) + ", " +
            "services=[" + FormatServices(versionMsg.nServices) + "], " +
            "user_agent=\"" + versionMsg.strSubVer + "\", " +
            "start_height=" + std::to_string(versionMsg.nStartingHeight) + ", " +
            "relay=" + (versionMsg.fRelay ? "true" : "false"));

        // Check protocol version compatibility
        if (versionMsg.nVersion < net::MIN_PEER_PROTO_VERSION) {
            logging::GetLogger().Warning(logging::Category::NET, "netprocessing.cpp:ProcessVersionMessage",
                "Peer " + std::to_string(peerId) + " (" + peerAddr + ") protocol version " +
                std::to_string(versionMsg.nVersion) + " too old (min=" + std::to_string(net::MIN_PEER_PROTO_VERSION) +
                ") - disconnecting");
            peer->RequestDisconnect(net::DisconnectReason::PROTOCOL_ERROR);
            return false;
        }

        // Check PQ handshake version for post-quantum compatibility
        if (versionMsg.nVersion < net::PQ_HANDSHAKE_VERSION) {
            logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessVersionMessage",
                "Peer " + std::to_string(peerId) + " (" + peerAddr + ") does not support post-quantum handshake");
        }

        // Check for self-connection using nonce
        if (versionMsg.nNonce == m_connman->GetLocalNonce()) {
            logging::GetLogger().Info(logging::Category::NET, "netprocessing.cpp:ProcessVersionMessage",
                "Detected self-connection to peer " + std::to_string(peerId) + " (" + peerAddr + ") via nonce match - disconnecting");

            // Cache this IP as our external address to prevent future self-connection attempts
            net::CNetAddr peerIP = peer->GetAddress();
            if (peerIP.IsRoutable()) {
                net::GetSelfConnectionDetector().AddExternalAddress(peerIP, net::ExternalIPSource::SELF_CONNECT);
                logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessVersionMessage",
                    "Added " + peerIP.ToString() + " to external addresses (detected via self-connection)");
            }

            peer->RequestDisconnect(net::DisconnectReason::DUPLICATE_CONN);
            return false;
        }

        // Validate minimum service requirements
        // At minimum, peers should advertise NODE_NETWORK
        if (!(versionMsg.nServices & net::NODE_NETWORK)) {
            logging::GetLogger().Warning(logging::Category::NET, "netprocessing.cpp:ProcessVersionMessage",
                "Peer " + std::to_string(peerId) + " (" + peerAddr + ") does not provide NODE_NETWORK service - disconnecting");
            peer->RequestDisconnect(net::DisconnectReason::PROTOCOL_ERROR);
            return false;
        }

        // Update peer info from VERSION message
        peer->SetVersionInfo(versionMsg.nVersion, versionMsg.nServices,
                            versionMsg.strSubVer, versionMsg.nStartingHeight,
                            versionMsg.fRelay);

        // Track post-quantum capability in our peer state
        {
            std::lock_guard<std::mutex> lock(m_peersMutex);
            auto it = m_peers.find(peerId);
            if (it != m_peers.end()) {
                it->second.fSupportsPostQuantum = (versionMsg.nServices & net::NODE_PQ) != 0;
                it->second.startingHeight = versionMsg.nStartingHeight;
            }
        }

        // Update SyncManager with peer's actual height from VERSION message
        // This is critical for sync to work - the initial registration used our height,
        // but now we have the peer's actual chain height
        if (m_syncManager) {
            bool isOutbound = !peer->IsInbound();
            // Note: VERSION doesn't include best block hash, so we pass empty hash.
            // The actual best hash will be learned when we receive headers.
            m_syncManager->UpdatePeerHeight(peerId, versionMsg.nStartingHeight,
                                            uint256(),
                                            versionMsg.nServices, isOutbound);
        }

        // Update IBD state with peer's reported height
        // This is critical for IBD state to know what target height to aim for
        if (versionMsg.nStartingHeight > 0) {
            blocksync::GetIBDState().UpdateBestPeerHeight(versionMsg.nStartingHeight);
        }

        // Mark VERSION as received in handshake state
        peer->MarkVersionReceived();

        // If we haven't sent our VERSION yet, send it now (BEFORE VERACK)
        // This ensures the remote peer receives our VERSION before our VERACK,
        // which is the expected P2P protocol order.
        if (!peer->GetHandshakeState().versionSent) {
            logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessVersionMessage",
                "Sending VERSION to peer " + std::to_string(peerId) + " (" + peerAddr + ")");
            SendVersion(peerId);
        }

        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessVersionMessage",
            "Sending VERACK to peer " + std::to_string(peerId) + " (" + peerAddr + ")");

        // Send VERACK to acknowledge their VERSION (after our VERSION is sent)
        SendVerack(peerId);

        // Log handshake state after processing VERSION
        const auto& hs = peer->GetHandshakeState();
        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessVersionMessage",
            "Handshake state after VERSION for peer " + std::to_string(peerId) + " (" + peerAddr + "): " +
            "vSent=" + std::to_string(hs.versionSent.load()) +
            " vRecv=" + std::to_string(hs.versionReceived.load()) +
            " vaSent=" + std::to_string(hs.verackSent.load()) +
            " vaRecv=" + std::to_string(hs.verackReceived.load()) +
            " complete=" + std::to_string(peer->IsHandshakeComplete()));

    } catch (const std::exception& e) {
        logging::GetLogger().Warning(logging::Category::NET, "netprocessing.cpp:ProcessVersionMessage",
            "Failed to parse VERSION from peer " + std::to_string(peerId) + " (" + peerAddr + "): " + e.what());
        Misbehaving(peerId, 10);
        return false;
    }

    return true;
}

bool NetProcessing::ProcessVerackMessage(uint64_t peerId) {
    if (!m_connman) return false;

    auto* peer = m_connman->GetPeer(peerId);
    if (!peer) return false;

    std::string peerAddr = peer->GetAddress().ToString();

    logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessVerackMessage",
        "Received VERACK from peer " + std::to_string(peerId) + " (" + peerAddr + ")");

    // Reject duplicate VERACK messages
    if (peer->GetHandshakeState().verackReceived) {
        logging::GetLogger().Warning(logging::Category::NET, "netprocessing.cpp:ProcessVerackMessage",
            "Peer " + std::to_string(peerId) + " (" + peerAddr + ") sent duplicate VERACK - misbehaving");
        Misbehaving(peerId, 10);
        return false;
    }

    // VERACK should only come after we sent VERSION
    if (!peer->GetHandshakeState().versionSent) {
        logging::GetLogger().Warning(logging::Category::NET, "netprocessing.cpp:ProcessVerackMessage",
            "Peer " + std::to_string(peerId) + " (" + peerAddr + ") sent VERACK before we sent VERSION - protocol error");
        Misbehaving(peerId, 20);
        return false;
    }

    // Mark VERACK as received - this may complete the handshake
    peer->MarkVerackReceived();

    // Log handshake state after marking VERACK received
    {
        const auto& hs = peer->GetHandshakeState();
        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessVerackMessage",
            "Handshake state after VERACK for peer " + std::to_string(peerId) + " (" + peerAddr + "): " +
            "vSent=" + std::to_string(hs.versionSent.load()) +
            " vRecv=" + std::to_string(hs.versionReceived.load()) +
            " vaSent=" + std::to_string(hs.verackSent.load()) +
            " vaRecv=" + std::to_string(hs.verackReceived.load()) +
            " complete=" + std::to_string(peer->IsHandshakeComplete()));
    }

    // If handshake is now complete, begin normal operation
    if (peer->IsHandshakeComplete()) {
        logging::GetLogger().Info(logging::Category::NET, "netprocessing.cpp:ProcessVerackMessage",
            "Handshake complete with peer " + std::to_string(peerId) + " (" + peerAddr + ") - connection ready");

        // BIP-130: SENDHEADERS is deferred until initial headers sync is complete.
        // This avoids receiving block announcements while still syncing headers.
        // See MaybeSendSendHeaders() which is called after processing HEADERS messages.

        // BIP155: Send SENDADDRV2 to indicate we support addrv2 format
        m_connman->SendMessage(peerId, net::msg::SENDADDRV2, std::vector<uint8_t>{});

        // BIP339: Send WTXIDRELAY to indicate we support wtxid-based tx relay
        m_connman->SendMessage(peerId, net::msg::WTXIDRELAY, std::vector<uint8_t>{});

        // BIP133: Send FEEFILTER to indicate minimum fee rate we accept
        // During IBD, set to MAX_MONEY to tell peers not to send tx invs
        if (blocksync::IsInitialBlockDownload()) {
            SendFeeFilter(peerId, MAX_MONEY);
            logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessVerackMessage",
                "Sent MAX_MONEY feefilter during IBD to peer " + std::to_string(peerId));
        }

        // Transition peer to READY state (done in MarkVerackReceived)
        // Now we can request headers to start syncing
        if (ShouldRequestHeaders(peerId)) {
            logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessVerackMessage",
                "Requesting headers from peer " + std::to_string(peerId) + " (" + peerAddr + ")");
            auto locator = m_chainState->ActiveChain().GetLocator();
            SendGetHeaders(peerId, locator, uint256());
        }
    } else {
        // Handshake NOT complete after receiving VERACK - this is unusual
        const auto& hs = peer->GetHandshakeState();
        logging::GetLogger().Warning(logging::Category::NET, "netprocessing.cpp:ProcessVerackMessage",
            "Handshake NOT complete after VERACK for peer " + std::to_string(peerId) + " (" + peerAddr + "): " +
            "vSent=" + std::to_string(hs.versionSent.load()) +
            " vRecv=" + std::to_string(hs.versionReceived.load()) +
            " vaSent=" + std::to_string(hs.verackSent.load()) +
            " vaRecv=" + std::to_string(hs.verackReceived.load()));
    }

    return true;
}

bool NetProcessing::ProcessInvMessage(uint64_t peerId, const std::vector<uint8_t>& payload) {
    try {
        DataStream ss(payload);

        CompactSize cs;
        ::Unserialize(ss, cs);
        uint64_t count = cs.n;

        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessInvMessage",
            "Peer " + std::to_string(peerId) + " sent INV with " + std::to_string(count) + " items");

        // SECURITY: Validate count BEFORE any allocation to prevent OOM
        if (count > MAX_INV_ITEMS) {
            logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessInvMessage",
                "REJECTED: Peer " + std::to_string(peerId) + " INV count " + std::to_string(count) +
                " exceeds MAX_INV_ITEMS=" + std::to_string(MAX_INV_ITEMS));
            Misbehaving(peerId, 20);
            return false;
        }

        // SECURITY: Validate payload has enough bytes for claimed items
        // Each CInv is 4 bytes (type) + 32 bytes (hash) = 36 bytes minimum
        constexpr size_t MIN_INV_SIZE = 36;
        if (count > 0 && ss.size() < count * MIN_INV_SIZE) {
            logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessInvMessage",
                "REJECTED: Peer " + std::to_string(peerId) + " payload too small: " +
                std::to_string(ss.size()) + " < " + std::to_string(count * MIN_INV_SIZE));
            Misbehaving(peerId, 20);
            return false;
        }

        std::vector<net::CInv> inv;
        inv.reserve(count);
        for (uint64_t i = 0; i < count; i++) {
            net::CInv item;
            ::Unserialize(ss, item);
            inv.push_back(std::move(item));
        }

        std::vector<net::CInv> getData;
        size_t unknownTypeCount = 0;
        size_t txCount = 0, blockCount = 0, skippedTxIBD = 0, alreadyHaveTx = 0, alreadyHaveBlock = 0;
        bool isIBD = blocksync::IsInitialBlockDownload();

        for (const auto& item : inv) {
            if (item.type == net::InvType::MSG_TX) {
                txCount++;
                // Skip transaction INVs during Initial Block Download
                // We can't validate transactions without the full UTXO set
                if (isIBD) {
                    skippedTxIBD++;
                    continue;
                }
                if (!AlreadyHaveTx(item.hash)) {
                    getData.push_back(item);
                } else {
                    alreadyHaveTx++;
                }
            } else if (item.type == net::InvType::MSG_BLOCK ||
                       item.type == net::InvType::MSG_FILTERED_BLOCK) {
                blockCount++;
                if (!AlreadyHaveBlock(item.hash)) {
                    getData.push_back(item);
                } else {
                    alreadyHaveBlock++;
                }
            } else {
                // SECURITY: Unknown INV type. Could be newer protocol we don't
                // support, or malformed data. Track and penalize if excessive.
                ++unknownTypeCount;
            }
        }

        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessInvMessage",
            "Peer " + std::to_string(peerId) + " INV breakdown: txs=" + std::to_string(txCount) +
            " blocks=" + std::to_string(blockCount) + " unknown=" + std::to_string(unknownTypeCount) +
            " skippedTxIBD=" + std::to_string(skippedTxIBD) + " alreadyHaveTx=" + std::to_string(alreadyHaveTx) +
            " alreadyHaveBlock=" + std::to_string(alreadyHaveBlock) + " toRequest=" + std::to_string(getData.size()));

        // SECURITY: Penalize peers sending too many unknown INV types
        // Small penalty per unknown item, capped at reasonable maximum
        if (unknownTypeCount > 10) {
            logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessInvMessage",
                "Peer " + std::to_string(peerId) + " sent " + std::to_string(unknownTypeCount) +
                " unknown INV types - penalizing");
            Misbehaving(peerId, std::min<int>(static_cast<int>(unknownTypeCount / 10), 10));
        }

        if (!getData.empty()) {
            SendGetData(peerId, getData);
        }

        return true;
    } catch (const std::exception& e) {
        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessInvMessage",
            "REJECTED: Peer " + std::to_string(peerId) + " malformed INV: " + std::string(e.what()));
        Misbehaving(peerId, 20);
        return false;
    }
}

bool NetProcessing::ProcessGetDataMessage(uint64_t peerId, const std::vector<uint8_t>& payload) {
    try {
        DataStream ss(payload);

        CompactSize cs;
        ::Unserialize(ss, cs);
        uint64_t count = cs.n;

        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessGetDataMessage",
            "Peer " + std::to_string(peerId) + " requested " + std::to_string(count) + " items via GETDATA");

        // SECURITY: Validate count BEFORE any allocation to prevent OOM
        if (count > MAX_INV_ITEMS) {
            logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessGetDataMessage",
                "REJECTED: Peer " + std::to_string(peerId) + " GETDATA count " + std::to_string(count) +
                " exceeds MAX_INV_ITEMS=" + std::to_string(MAX_INV_ITEMS));
            Misbehaving(peerId, 20);
            return false;
        }

        // SECURITY: Validate payload has enough bytes for claimed items
        constexpr size_t MIN_INV_SIZE = 36;
        if (count > 0 && ss.size() < count * MIN_INV_SIZE) {
            logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessGetDataMessage",
                "REJECTED: Peer " + std::to_string(peerId) + " GETDATA payload too small");
            Misbehaving(peerId, 20);
            return false;
        }

        std::vector<net::CInv> inv;
        inv.reserve(count);
        for (uint64_t i = 0; i < count; i++) {
            net::CInv item;
            ::Unserialize(ss, item);
            inv.push_back(std::move(item));
        }

        size_t unknownTypeCount = 0;
        size_t txSent = 0, txNotFound = 0, blockSent = 0, blockNotFound = 0, blockReadFailed = 0;

        for (const auto& item : inv) {
            if (item.type == net::InvType::MSG_TX) {
                auto tx = m_mempool->Get(item.hash);
                if (tx) {
                    SendTx(peerId, *tx);
                    txSent++;
                } else {
                    txNotFound++;
                    logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessGetDataMessage",
                        "TX not found in mempool: hash=" + item.hash.ToString().substr(0, 16) + "...");
                }
            } else if (item.type == net::InvType::MSG_BLOCK ||
                       item.type == net::InvType::MSG_FILTERED_BLOCK) {
                auto* pindex = m_chainState->GetBlockIndex(item.hash);
                if (pindex && pindex->HasData()) {
                    CBlock block;
                    if (m_chainState->GetBlockStore().ReadBlock(pindex->location, block)) {
                        SendBlock(peerId, block);
                        blockSent++;
                    } else {
                        blockReadFailed++;
                        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessGetDataMessage",
                            "Block read failed: hash=" + item.hash.ToString().substr(0, 16) + "...");
                    }
                } else {
                    blockNotFound++;
                    logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessGetDataMessage",
                        "Block not found or no data: hash=" + item.hash.ToString().substr(0, 16) +
                        "... pindex=" + std::to_string(pindex != nullptr) +
                        " hasData=" + std::to_string(pindex ? pindex->HasData() : false));
                }
            } else {
                // SECURITY: Unknown INV type in GETDATA
                ++unknownTypeCount;
            }
        }

        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessGetDataMessage",
            "Peer " + std::to_string(peerId) + " GETDATA response: txSent=" + std::to_string(txSent) +
            " txNotFound=" + std::to_string(txNotFound) + " blockSent=" + std::to_string(blockSent) +
            " blockNotFound=" + std::to_string(blockNotFound) + " blockReadFailed=" + std::to_string(blockReadFailed) +
            " unknown=" + std::to_string(unknownTypeCount));

        // SECURITY: Penalize peers requesting too many unknown types
        if (unknownTypeCount > 10) {
            logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessGetDataMessage",
                "Peer " + std::to_string(peerId) + " requested " + std::to_string(unknownTypeCount) +
                " unknown types - penalizing");
            Misbehaving(peerId, std::min<int>(static_cast<int>(unknownTypeCount / 10), 10));
        }

        return true;
    } catch (const std::exception& e) {
        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessGetDataMessage",
            "REJECTED: Peer " + std::to_string(peerId) + " malformed GETDATA: " + std::string(e.what()));
        Misbehaving(peerId, 20);
        return false;
    }
}

bool NetProcessing::ProcessGetBlocksMessage(uint64_t peerId, const std::vector<uint8_t>& payload) {
    try {
        DataStream ss(payload);

        int32_t version;
        ::Unserialize(ss, version);

        std::vector<uint256> locator;
        CompactSize cs;
        ::Unserialize(ss, cs);
        uint64_t count = cs.n;

        // Limit locator size to prevent DoS
        if (count > 100) {
            Misbehaving(peerId, 20);
            return false;
        }

        locator.resize(count);
        for (uint64_t i = 0; i < count; i++) {
            ::Unserialize(ss, locator[i]);
        }

        // SECURITY: Validate locator entries
        // Skip null hashes and duplicates but don't penalize (Bitcoin Core compatible)
        std::set<uint256> seen;
        std::vector<uint256> uniqueLocator;
        for (const auto& hash : locator) {
            if (!hash.IsNull() && seen.insert(hash).second) {
                uniqueLocator.push_back(hash);
            }
        }
        locator = std::move(uniqueLocator);

        uint256 hashStop;
        ::Unserialize(ss, hashStop);

        storage::CBlockIndex* pindex = nullptr;
        for (const uint256& hash : locator) {
            if (hash.IsNull()) continue;  // Skip null hashes
            pindex = m_chainState->GetBlockIndex(hash);
            if (pindex && m_chainState->ActiveChain().Contains(pindex)) {
                break;
            }
        }

        if (!pindex) {
            pindex = m_chainState->ActiveChain().Genesis();
        }

        std::vector<net::CInv> inv;
        pindex = m_chainState->ActiveChain()[pindex->nHeight + 1];

        while (pindex && inv.size() < 500) {
            inv.emplace_back(net::InvType::MSG_BLOCK, pindex->GetBlockHash());
            if (pindex->GetBlockHash() == hashStop) break;
            pindex = m_chainState->ActiveChain()[pindex->nHeight + 1];
        }

        if (!inv.empty()) {
            SendInv(peerId, inv);
        }

        return true;
    } catch (const std::exception&) {
        Misbehaving(peerId, 20);
        return false;
    }
}

bool NetProcessing::ProcessGetHeadersMessage(uint64_t peerId, const std::vector<uint8_t>& payload) {
    try {
        DataStream ss(payload);

        int32_t version;
        ::Unserialize(ss, version);

        std::vector<uint256> locator;
        CompactSize cs;
        ::Unserialize(ss, cs);
        uint64_t count = cs.n;

        // Limit locator size to prevent DoS
        if (count > 100) {
            logging::GetLogger().Warning(logging::Category::NET, "netprocessing.cpp:ProcessGetHeadersMessage",
                "Peer " + std::to_string(peerId) + " getheaders locator too large: " + std::to_string(count));
            Misbehaving(peerId, 20);
            return false;
        }

        locator.resize(count);
        for (uint64_t i = 0; i < count; i++) {
            ::Unserialize(ss, locator[i]);
        }

        // SECURITY: Validate locator entries
        // Skip null hashes and duplicates but don't penalize (Bitcoin Core compatible)
        std::set<uint256> seen;
        std::vector<uint256> uniqueLocator;
        for (const auto& hash : locator) {
            if (!hash.IsNull() && seen.insert(hash).second) {
                uniqueLocator.push_back(hash);
            }
        }
        locator = std::move(uniqueLocator);

        uint256 hashStop;
        ::Unserialize(ss, hashStop);

        storage::CBlockIndex* pindex = nullptr;
        for (const uint256& hash : locator) {
            if (hash.IsNull()) continue;  // Skip null hashes
            pindex = m_chainState->GetBlockIndex(hash);
            if (pindex && m_chainState->ActiveChain().Contains(pindex)) {
                break;
            }
        }

        if (!pindex) {
            pindex = m_chainState->ActiveChain().Genesis();
            logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessGetHeadersMessage",
                "Peer " + std::to_string(peerId) + " locator not found in chain, starting from genesis");
        } else {
            logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessGetHeadersMessage",
                "Peer " + std::to_string(peerId) + " found locator at height " + std::to_string(pindex->nHeight) +
                " hash=" + pindex->GetBlockHash().ToString().substr(0, 16) + "...");
        }

        std::vector<CBlockHeader> headers;
        pindex = m_chainState->ActiveChain()[pindex->nHeight + 1];

        storage::CBlockIndex* pLastSent = nullptr;
        while (pindex && headers.size() < MAX_HEADERS_RESULTS) {
            headers.push_back(pindex->GetBlockHeader());
            pLastSent = pindex;
            if (pindex->GetBlockHash() == hashStop) break;
            pindex = m_chainState->ActiveChain()[pindex->nHeight + 1];
        }

        if (!headers.empty()) {
            logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessGetHeadersMessage",
                "Sending " + std::to_string(headers.size()) + " headers to peer " + std::to_string(peerId) +
                " starting at height " + std::to_string(pindex ? pindex->nHeight - headers.size() + 1 : 1) +
                " first.prevBlock=" + headers[0].hashPrevBlock.ToString().substr(0, 16) + "...");
        }

        SendHeaders(peerId, headers);

        // BIP-130: Track the last header we sent to this peer
        if (pLastSent) {
            std::lock_guard<std::mutex> lock(m_peersMutex);
            auto it = m_peers.find(peerId);
            if (it != m_peers.end()) {
                it->second.pindexBestHeaderSent = pLastSent;
            }
        }

        return true;
    } catch (const std::exception&) {
        Misbehaving(peerId, 20);
        return false;
    }
}

bool NetProcessing::ProcessTxMessage(uint64_t peerId, const std::vector<uint8_t>& payload) {
    logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessTxMessage",
        "Processing TX message from peer " + std::to_string(peerId) + " size=" + std::to_string(payload.size()));

    // Don't process transactions during Initial Block Download
    // We can't reliably validate transactions without the full UTXO set
    if (blocksync::IsInitialBlockDownload()) {
        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessTxMessage",
            "SKIPPED: Ignoring tx from peer " + std::to_string(peerId) + " during IBD");
        return true;
    }

    try {
        DataStream ss(payload);
        CMutableTransaction mtx;
        ::Unserialize(ss, mtx);

        CTransactionRef tx = MakeTransactionRef(mtx);
        uint256 txid = tx->GetHash();

        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessTxMessage",
            "TX from peer " + std::to_string(peerId) + ": txid=" + txid.ToString().substr(0, 16) +
            "... inputs=" + std::to_string(tx->vin.size()) + " outputs=" + std::to_string(tx->vout.size()));

        MarkTxAsReceived(peerId, txid);

        // Already have this transaction
        if (AlreadyHaveTx(txid)) {
            logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessTxMessage",
                "TX " + txid.ToString().substr(0, 16) + "... already known - skipping");
            return true;
        }

        // Already in orphan pool
        if (IsOrphan(txid)) {
            logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessTxMessage",
                "TX " + txid.ToString().substr(0, 16) + "... already in orphan pool - skipping");
            return true;
        }

        // Check basic consensus rules
        TxValidationState state;
        if (!CheckTransaction(*tx, state)) {
            logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessTxMessage",
                "REJECTED: TX " + txid.ToString().substr(0, 16) + "... from peer " + std::to_string(peerId) +
                " failed CheckTransaction: " + state.GetRejectReason());
            Misbehaving(peerId, 10);
            return false;
        }

        // Check standardness rules (policy)
        TxStandardnessResult stdReason;
        if (!IsStandardTx(*tx, stdReason)) {
            // Non-standard transactions are rejected but don't penalize peer heavily
            // (they might have different policy)
            logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessTxMessage",
                "REJECTED: TX " + txid.ToString().substr(0, 16) + "... from peer " + std::to_string(peerId) +
                " non-standard: reason=" + std::to_string(static_cast<int>(stdReason)));
            Misbehaving(peerId, 1);
            return false;
        }

        // SECURITY: Check for missing inputs BEFORE calling AddTx to avoid TOCTOU race.
        // We need to collect missing inputs atomically with the mempool state used for AddTx.
        // First check which inputs are missing from both UTXO set and mempool.
        std::set<uint256> missingInputs;
        bool hasMissingInputs = false;

        if (m_chainState && !tx->IsCoinBase()) {
            const auto& utxoSet = m_chainState->GetUTXOSet();
            for (const auto& txin : tx->vin) {
                // Check UTXO set first
                if (utxoSet.GetCoin(txin.prevout)) {
                    continue;  // Input exists in UTXO set
                }
                // Check mempool
                if (m_mempool->Exists(txin.prevout.hash)) {
                    continue;  // Parent tx in mempool
                }
                // Input not found - track as missing
                missingInputs.insert(txin.prevout.hash);
                hasMissingInputs = true;
            }
        }

        // If missing inputs, treat as orphan immediately (don't waste time on AddTx)
        if (hasMissingInputs) {
            logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessTxMessage",
                "TX " + txid.ToString().substr(0, 16) + "... has " + std::to_string(missingInputs.size()) +
                " missing inputs - adding to orphan pool");
            AddOrphanTx(tx, peerId, missingInputs);
            return true;
        }

        // Try to add to mempool
        uint32_t height = m_chainState ? m_chainState->ActiveHeight() : 0;
        if (m_mempool->AddTx(tx, 0, height)) {
            // Successfully added - relay to other peers
            logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessTxMessage",
                "TX " + txid.ToString().substr(0, 16) + "... ACCEPTED into mempool - relaying");
            RelayTransaction(txid, peerId);

            // Check if any orphans can now be processed
            ProcessOrphanTx(txid);
        } else {
            logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessTxMessage",
                "TX " + txid.ToString().substr(0, 16) + "... mempool AddTx returned false (policy/duplicate)");
        }
        // If AddTx failed for other reasons (duplicate, policy, etc.), just ignore

        return true;
    } catch (const std::exception& e) {
        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessTxMessage",
            "REJECTED: Peer " + std::to_string(peerId) + " malformed TX message: " + std::string(e.what()));
        Misbehaving(peerId, 20);
        return false;
    }
}

bool NetProcessing::ProcessBlockMessage(uint64_t peerId, const std::vector<uint8_t>& payload) {
    logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessBlockMessage",
        "Processing BLOCK from peer " + std::to_string(peerId) + " size=" + std::to_string(payload.size()) + " bytes");

    // SECURITY: Reject oversized payloads before deserialization
    // Maximum block size is ~4MB for Dilithium signatures
    // Add headroom for encoding overhead
    constexpr size_t MAX_BLOCK_PAYLOAD = 8 * 1024 * 1024;  // 8MB max
    if (payload.size() > MAX_BLOCK_PAYLOAD) {
        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessBlockMessage",
            "REJECTED: Peer " + std::to_string(peerId) + " block payload " + std::to_string(payload.size()) +
            " exceeds MAX=" + std::to_string(MAX_BLOCK_PAYLOAD));
        Misbehaving(peerId, 100);
        return false;
    }

    try {
        DataStream ss(payload);

        // SECURITY: Read transaction count before full deserialization
        // to prevent OOM from blocks claiming millions of transactions
        if (payload.size() > 80) {  // Block header size
            // Peek at transaction count after header (CompactSize encoded)
            size_t headerEnd = 80;
            if (headerEnd < payload.size()) {
                uint64_t txCount = 0;
                if (payload[headerEnd] < 253) {
                    txCount = payload[headerEnd];
                } else if (payload[headerEnd] == 253 && headerEnd + 3 <= payload.size()) {
                    txCount = payload[headerEnd + 1] | (uint64_t(payload[headerEnd + 2]) << 8);
                } else if (payload[headerEnd] == 254 && headerEnd + 5 <= payload.size()) {
                    txCount = payload[headerEnd + 1] | (uint64_t(payload[headerEnd + 2]) << 8) |
                              (uint64_t(payload[headerEnd + 3]) << 16) | (uint64_t(payload[headerEnd + 4]) << 24);
                }
                // Maximum reasonable transaction count (consensus limit ~16k for weight)
                constexpr uint64_t MAX_BLOCK_TRANSACTIONS = 100000;
                if (txCount > MAX_BLOCK_TRANSACTIONS) {
                    logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessBlockMessage",
                        "REJECTED: Peer " + std::to_string(peerId) + " block claims " + std::to_string(txCount) +
                        " transactions, exceeds MAX=" + std::to_string(MAX_BLOCK_TRANSACTIONS));
                    Misbehaving(peerId, 100);
                    return false;
                }
            }
        }

        auto block = std::make_shared<CBlock>();
        ::Unserialize(ss, *block);

        uint256 hash = block->GetHash();

        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessBlockMessage",
            "Block from peer " + std::to_string(peerId) + ": hash=" + hash.ToString().substr(0, 16) +
            "... prevBlock=" + block->hashPrevBlock.ToString().substr(0, 16) +
            "... txs=" + std::to_string(block->vtx.size()));

        MarkBlockAsReceived(peerId, hash);

        // Already have this block
        if (AlreadyHaveBlock(hash)) {
            logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessBlockMessage",
                "Block " + hash.ToString().substr(0, 16) + "... already known - skipping");
            return true;
        }

        // Basic validation
        BlockValidationState state;
        if (!CheckBlock(*block, state, *m_params)) {
            logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessBlockMessage",
                "REJECTED: Block " + hash.ToString().substr(0, 16) + "... from peer " + std::to_string(peerId) +
                " failed CheckBlock: " + state.GetRejectReason());
            Misbehaving(peerId, 100);
            return false;
        }

        // Verify RandomX proof of work
        if (!CheckProofOfWork(*block, *m_params)) {
            logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessBlockMessage",
                "REJECTED: Block " + hash.ToString().substr(0, 16) + "... from peer " + std::to_string(peerId) +
                " failed RandomX PoW check");
            Misbehaving(peerId, 100);
            return false;
        }

        // Check if parent exists
        if (!m_chainState->HaveBlock(block->hashPrevBlock)) {
            logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessBlockMessage",
                "Block " + hash.ToString().substr(0, 16) + "... missing parent " +
                block->hashPrevBlock.ToString().substr(0, 16) + "... - adding to orphan pool");
            // Parent not found - add to orphan pool
            if (m_blockOrphans.AddOrphan(*block, peerId)) {
                // Request the missing parent
                std::vector<net::CInv> inv;
                inv.emplace_back(net::InvType::MSG_BLOCK, block->hashPrevBlock);
                SendGetData(peerId, inv);
            }
            return true;
        }

        storage::CBlockIndex* pindex = nullptr;
        if (m_chainState->AcceptBlock(block, &pindex)) {
            logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessBlockMessage",
                "Block " + hash.ToString().substr(0, 16) + "... ACCEPTED at height " +
                std::to_string(pindex ? pindex->nHeight : -1) + " - activating best chain");

            m_chainState->ActivateBestChain();

            // Update IBD state - critical for block relay!
            // Without this, IsInitialBlockDownload() stays true and blocks aren't relayed.
            if (pindex) {
                blocksync::GetIBDState().UpdateTip(pindex->nHeight, pindex->GetBlockTime(), uint256());
                blocksync::GetIBDState().SetHeadersSynced(true);
            }

            // Update stale tip detector
            if (pindex) {
                UpdateStaleTipDetector(pindex->nHeight, pindex->GetBlockTime());
            }

            if (m_syncManager) {
                m_syncManager->ProcessBlock(peerId, *block);
                // Notify that block is fully processed (connected to chain)
                // This clears it from m_processingBlocks to allow more downloads
                m_syncManager->NotifyBlockProcessed(hash);
            }

            RelayBlock(hash);

            // Process any orphan blocks waiting for this block
            ProcessOrphanBlocks(hash);
        } else {
            logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessBlockMessage",
                "Block " + hash.ToString().substr(0, 16) + "... AcceptBlock returned false (may be duplicate/stale)");
        }

        return true;
    } catch (const std::exception& e) {
        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessBlockMessage",
            "REJECTED: Peer " + std::to_string(peerId) + " malformed BLOCK: " + std::string(e.what()));
        Misbehaving(peerId, 100);  // Malformed BLOCK message - severe penalty
        return false;
    }
}

bool NetProcessing::ProcessHeadersMessage(uint64_t peerId, const std::vector<uint8_t>& payload) {
    logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessHeadersMessage",
        "Processing HEADERS from peer " + std::to_string(peerId) + " size=" + std::to_string(payload.size()));

    try {
        DataStream ss(payload);

        CompactSize cs;
        ::Unserialize(ss, cs);
        uint64_t count = cs.n;

        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessHeadersMessage",
            "Peer " + std::to_string(peerId) + " sent " + std::to_string(count) + " headers");

        if (count > MAX_HEADERS_RESULTS) {
            logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessHeadersMessage",
                "REJECTED: Peer " + std::to_string(peerId) + " header count " + std::to_string(count) +
                " exceeds MAX_HEADERS_RESULTS=" + std::to_string(MAX_HEADERS_RESULTS));
            Misbehaving(peerId, 20);
            return false;
        }

        // SECURITY: Per-peer header rate limiting to prevent CPU exhaustion.
        // Even valid headers can cause DoS via eviction processing overhead.
        {
            std::lock_guard<std::mutex> lock(m_peersMutex);
            auto it = m_peers.find(peerId);
            if (it != m_peers.end()) {
                if (!it->second.headerRateLimiter.TryConsume(static_cast<size_t>(count))) {
                    // Rate limit exceeded - misbehave but don't disconnect immediately
                    // to allow recovery for legitimate peers during network issues
                    logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessHeadersMessage",
                        "REJECTED: Peer " + std::to_string(peerId) + " header rate limit exceeded");
                    Misbehaving(peerId, PENALTY_RATE_LIMIT);
                    return false;
                }
            }
        }

        std::vector<CBlockHeader> headers;
        headers.reserve(count);

        for (uint64_t i = 0; i < count; i++) {
            CBlockHeader header;
            ::Unserialize(ss, header);

            CompactSize txCountCs;
            ::Unserialize(ss, txCountCs);

            headers.push_back(std::move(header));
        }

        // During initial sync, use headers presync for DoS protection
        if (!m_presyncComplete && m_headersPresync.IsInitialized()) {
            size_t accepted = 0;
            blocksync::PresyncResult result = m_headersPresync.ProcessHeaders(headers, accepted);

            if (result == blocksync::PresyncResult::INVALID_HEADER) {
                Misbehaving(peerId, 100);
                return false;
            }

            if (result == blocksync::PresyncResult::MEMORY_LIMIT) {
                // Peer sending too many headers without sufficient work
                Misbehaving(peerId, 20);
                return false;
            }

            if (result == blocksync::PresyncResult::PRESYNC_COMPLETE) {
                m_presyncComplete = true;
                // Clear presync state and re-request headers for full validation
                m_headersPresync.Clear();
                auto locator = m_chainState->ActiveChain().GetLocator();
                SendGetHeaders(peerId, locator, uint256());
                return true;
            }

            // Still in presync - request more headers
            if (headers.size() == MAX_HEADERS_RESULTS) {
                uint256 tipHash = m_headersPresync.GetTipHash();
                std::vector<uint256> locator{tipHash};
                SendGetHeaders(peerId, locator, uint256());
            }
            return true;
        }

        // Full header validation
        for (const auto& header : headers) {
            m_chainState->AcceptBlockHeader(header);
        }

        // Log header receipt - demoted to Debug during IBD to reduce log spam
        if (!headers.empty()) {
            const auto& lastHeader = headers.back();
            int estimatedHeight = m_chainState->ActiveHeight();

            if (blocksync::IsInitialBlockDownload()) {
                // Debug level during IBD to avoid log spam
                logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessHeadersMessage",
                    "Received " + std::to_string(headers.size()) + " headers from peer " +
                    std::to_string(peerId) + " (tip: " + lastHeader.GetHash().ToString().substr(0, 16) +
                    "..., estimated height: ~" + std::to_string(estimatedHeight + static_cast<int>(headers.size())) + ")");
            } else {
                // Info level after IBD completes
                logging::GetLogger().Info(logging::Category::NET, "netprocessing.cpp:ProcessHeadersMessage",
                    "Received " + std::to_string(headers.size()) + " headers from peer " +
                    std::to_string(peerId) + " (tip: " + lastHeader.GetHash().ToString().substr(0, 16) +
                    "..., height: " + std::to_string(estimatedHeight + static_cast<int>(headers.size())) + ")");
            }
        }

        // Update best peer height for stale tip detection
        if (!headers.empty()) {
            // Estimate peer height from header count
            int peerHeight = m_chainState->ActiveHeight() + static_cast<int>(headers.size());
            blocksync::GetStaleTipDetector().UpdateBestPeerHeight(peerHeight);
        }

        // Outbound peers should serve useful chain during IBD
        // Disconnect outbound peers that don't meet minimum chain work
        if (blocksync::IsInitialBlockDownload() && m_connman && headers.size() < MAX_HEADERS_RESULTS) {
            // This peer has finished sending headers (less than max means end of chain)
            // Check if their chain meets minimum work requirement
            auto* peer = m_connman->GetPeer(peerId);
            if (peer && !peer->IsInbound()) {
                // Get minimum chain work from network parameters
                const auto& chainParams = net::GetActiveChainParams();
                auto* tip = m_chainState->ActiveChain().Tip();
                CAmount chainWork = tip ? tip->nChainWork : 0;

                // Compare chain work against minimum (convert uint256 to CAmount for comparison)
                // Note: This simplified comparison assumes nMinimumChainWork fits in int64_t.
                // For INTcoin's first ~300 years at current difficulty, chain work fits in int64_t.
                // Future enhancement: upgrade nChainWork in CBlockIndex to uint256 when needed.
                CAmount minWork = chainParams.nMinimumChainWork.IsNull() ? 0 :
                                  static_cast<CAmount>(chainParams.nMinimumChainWork.GetUint64(0));
                if (chainWork < minWork) {
                    logging::GetLogger().Warning(logging::Category::NET, "netprocessing.cpp:ProcessHeadersMessage",
                        "Disconnecting outbound peer " + std::to_string(peerId) +
                        " - chain work below minimum during IBD");
                    peer->RequestDisconnect(net::DisconnectReason::MISBEHAVING);
                    return false;
                }
            }
        }

        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessHeadersMessage",
            "Calling SyncManager::ProcessHeaders: syncManager=" +
            std::string(m_syncManager ? "set" : "NULL") + " peerId=" + std::to_string(peerId));
        if (m_syncManager) {
            m_syncManager->ProcessHeaders(peerId, headers);
            logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessHeadersMessage",
                "SyncManager::ProcessHeaders returned for peer " + std::to_string(peerId));
        } else {
            logging::GetLogger().Warning(logging::Category::NET, "netprocessing.cpp:ProcessHeadersMessage",
                "SyncManager is NULL - cannot process headers!");
        }

        // BIP-130: Update pindexBestKnownBlock for this peer and check if we should
        // send SENDHEADERS now that headers sync may be complete
        if (!headers.empty()) {
            const uint256& lastHash = headers.back().GetHash();
            storage::CBlockIndex* pindex = m_chainState->GetBlockIndex(lastHash);
            if (pindex) {
                std::lock_guard<std::mutex> lock(m_peersMutex);
                auto it = m_peers.find(peerId);
                if (it != m_peers.end()) {
                    // Update best known block if this is better
                    if (!it->second.pindexBestKnownBlock ||
                        pindex->nChainWork > it->second.pindexBestKnownBlock->nChainWork) {
                        it->second.pindexBestKnownBlock = pindex;
                        it->second.bestKnownBlock = lastHash;
                    }
                }
            }
        }

        // BIP-130: Try to send SENDHEADERS if we've now synced enough headers
        MaybeSendSendHeaders(peerId);

        if (headers.size() == MAX_HEADERS_RESULTS) {
            auto locator = m_chainState->ActiveChain().GetLocator();
            SendGetHeaders(peerId, locator, uint256());
        }

        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessHeadersMessage",
            "Peer " + std::to_string(peerId) + " headers processed successfully - requesting more if needed");

        return true;
    } catch (const std::exception& e) {
        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessHeadersMessage",
            "REJECTED: Peer " + std::to_string(peerId) + " malformed HEADERS: " + std::string(e.what()));
        Misbehaving(peerId, 20);  // Malformed HEADERS message
        return false;
    }
}

bool NetProcessing::ProcessPingMessage(uint64_t peerId, const std::vector<uint8_t>& payload) {
    logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessPingMessage",
        "PING from peer " + std::to_string(peerId) + " payload_size=" + std::to_string(payload.size()));
    if (payload.size() >= 8) {
        uint64_t nonce;
        std::memcpy(&nonce, payload.data(), 8);
        SendPong(peerId, nonce);
    }
    return true;
}

bool NetProcessing::ProcessPongMessage(uint64_t peerId, const std::vector<uint8_t>& payload) {
    logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessPongMessage",
        "PONG from peer " + std::to_string(peerId) + " payload_size=" + std::to_string(payload.size()));

    // SECURITY: Validate pong nonce matches ping we sent
    if (payload.size() < 8) {
        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessPongMessage",
            "REJECTED: Peer " + std::to_string(peerId) + " PONG payload too small");
        Misbehaving(peerId, 10);
        return false;
    }

    uint64_t nonce;
    std::memcpy(&nonce, payload.data(), 8);

    auto now = std::chrono::steady_clock::now();

    std::lock_guard<std::mutex> lock(m_peersMutex);
    auto it = m_peers.find(peerId);
    if (it != m_peers.end()) {
        // SECURITY: Check if we're expecting a pong and nonce matches
        if (!it->second.fPingQueued) {
            // Unsolicited pong - peer sent pong without us pinging
            logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessPongMessage",
                "Peer " + std::to_string(peerId) + " sent unsolicited PONG - no ping queued");
            Misbehaving(peerId, 5);
            return true;  // Don't update timing with bogus data
        }

        if (nonce != it->second.nPingNonceSent) {
            // Wrong nonce - could be stale pong or attack
            logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessPongMessage",
                "Peer " + std::to_string(peerId) + " PONG nonce mismatch: expected=" +
                std::to_string(it->second.nPingNonceSent) + " got=" + std::to_string(nonce));
            Misbehaving(peerId, 2);
            return true;  // Don't update timing with mismatched data
        }

        // Valid pong - update timing
        auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(
            now - it->second.lastPing);
        it->second.nPingUsecTime = elapsed.count();
        it->second.fPingQueued = false;
        it->second.nPingNonceSent = 0;

        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessPongMessage",
            "Peer " + std::to_string(peerId) + " PONG valid - latency=" + std::to_string(elapsed.count()) + " usec");
    }

    return true;
}

bool NetProcessing::ProcessGetAddrMessage(uint64_t peerId) {
    if (!m_connman) return false;

    // Don't advertise address until synced
    // Our address database may be stale during IBD
    if (blocksync::IsInitialBlockDownload()) {
        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessGetAddrMessage",
            "Ignoring GETADDR during initial block download");
        return true;
    }

    // SECURITY: Rate limit GETADDR requests using token bucket algorithm
    // Token bucket prevents timing attacks and provides smooth rate limiting.
    // Each peer gets 1 token per 20 minutes, max 2 tokens (allows bursts of 2).
    {
        std::lock_guard<std::mutex> lock(m_peersMutex);
        auto it = m_peers.find(peerId);
        if (it != m_peers.end()) {
            if (!it->second.addrRateLimiter.TryConsume()) {
                // No tokens available - rate limit exceeded
                Misbehaving(peerId, 10);
                return true;  // Don't respond but don't disconnect
            }
        }
    }

    // Get addresses we know about (max 1000 to prevent DoS)
    constexpr size_t MAX_ADDR_TO_SEND = 1000;
    std::vector<net::CAddress> addrs = m_connman->GetAddresses(MAX_ADDR_TO_SEND);

    if (addrs.empty()) {
        return true;  // Nothing to send
    }

    // Check if peer supports BIP155 addrv2
    bool useAddrV2 = false;
    {
        std::lock_guard<std::mutex> lock(m_peersMutex);
        auto it = m_peers.find(peerId);
        if (it != m_peers.end()) {
            useAddrV2 = it->second.fSupportsAddrV2;
        }
    }

    DataStream ss;
    ::Serialize(ss, static_cast<uint32_t>(addrs.size()));
    for (const auto& addr : addrs) {
        if (useAddrV2) {
            // BIP155: Use addrv2 format with network ID
            addr.SerializeV2(ss);
        } else {
            // Legacy format
            addr.Serialize(ss);
        }
    }

    std::vector<uint8_t> payload(ss.begin(), ss.end());
    m_connman->SendMessage(peerId, useAddrV2 ? net::msg::ADDRV2 : net::msg::ADDR, payload);

    return true;
}

bool NetProcessing::ProcessAddrMessage(uint64_t peerId, const std::vector<uint8_t>& payload, bool isAddrV2) {
    if (!m_connman) return false;

    if (payload.empty()) {
        return true;
    }

    // SECURITY: Rate limit inbound addresses to prevent memory exhaustion
    {
        std::lock_guard<std::mutex> lock(m_peersMutex);
        auto it = m_peers.find(peerId);
        if (it != m_peers.end()) {
            auto now = std::chrono::steady_clock::now();
            auto& state = it->second;

            // Reset counter every minute
            if (now - state.lastAddrReset > std::chrono::minutes{1}) {
                state.nAddrsReceivedThisMinute = 0;
                state.lastAddrReset = now;
            }

            // Check if rate limit exceeded
            if (state.nAddrsReceivedThisMinute >= PeerState::MAX_ADDRS_PER_MINUTE) {
                logging::GetLogger().Warning(logging::Category::NET, "netprocessing.cpp:ProcessAddrMessage",
                    "Peer " + std::to_string(peerId) + " addr rate limit exceeded: " +
                    std::to_string(state.nAddrsReceivedThisMinute) + " >= " +
                    std::to_string(PeerState::MAX_ADDRS_PER_MINUTE));
                Misbehaving(peerId, 10);
                return true;  // Silently drop, don't disconnect
            }
        }
    }

    try {
        DataStream ss(payload);

        // Read count
        uint32_t count = 0;
        ::Unserialize(ss, count);

        // Limit to prevent memory exhaustion
        constexpr size_t MAX_ADDR_COUNT = 1000;
        if (count > MAX_ADDR_COUNT) {
            Misbehaving(peerId, 20);  // Too many addresses
            return false;
        }

        // Update rate limiter counter
        {
            std::lock_guard<std::mutex> lock(m_peersMutex);
            auto it = m_peers.find(peerId);
            if (it != m_peers.end()) {
                it->second.nAddrsReceivedThisMinute += count;
            }
        }

        // SECURITY: Validate payload size before deserializing
        // Size bounds differ between ADDR (v1) and ADDRV2 (BIP155)
        // ADDR v1: 4 time + 8 services + 16 IP + 2 port = 30 bytes
        // ADDRV2: 4 time + varint services + 1 netid + varint len + addr (4-32) + 2 port
        //         Tor v3 and I2P addresses are 32 bytes, so max is ~45 bytes
        size_t minAddrSize = isAddrV2 ? 10 : 26;  // ADDRV2 can be smaller (IPv4 = 4 bytes)
        size_t maxAddrSize = isAddrV2 ? 60 : 50;  // ADDRV2 can be larger (Tor v3 = 32 bytes)
        size_t remaining = ss.size();

        // Check minimum expected payload size
        if (count > 0 && remaining < count * minAddrSize) {
            Misbehaving(peerId, 20);  // Payload too small for claimed count
            return false;
        }

        // Check maximum reasonable payload size
        if (remaining > count * maxAddrSize + 100) {
            logging::GetLogger().Warning(logging::Category::NET, "netprocessing.cpp:ProcessAddrMessage",
                "Peer " + std::to_string(peerId) + " payload too large: " + std::to_string(remaining) +
                " bytes for " + std::to_string(count) + " addrs, max=" + std::to_string(count * maxAddrSize + 100) +
                " (isAddrV2=" + (isAddrV2 ? "true" : "false") + ")");
            Misbehaving(peerId, 10);  // Payload suspiciously large
            return false;
        }

        // Get peer info for source address
        net::CNetAddr sourceAddr;
        auto* peer = m_connman->GetPeer(peerId);
        if (peer) {
            sourceAddr = peer->GetAddress();
        }

        // Deserialize and add addresses
        int64_t now = GetTime();

        for (uint32_t i = 0; i < count; ++i) {
            // Check remaining data before each address
            size_t sizeBefore = ss.size();
            if (sizeBefore < minAddrSize) {
                logging::GetLogger().Warning(logging::Category::NET, "netprocessing.cpp:ProcessAddrMessage",
                    "Peer " + std::to_string(peerId) + " truncated at addr[" + std::to_string(i) + "/" +
                    std::to_string(count) + "], remaining=" + std::to_string(sizeBefore) +
                    " min=" + std::to_string(minAddrSize));
                Misbehaving(peerId, 10);  // Truncated payload
                break;
            }

            net::CAddress addr;
            if (isAddrV2) {
                addr.UnserializeV2(ss);
            } else {
                addr.Unserialize(ss);
            }

            // SECURITY: Validate deserialization consumed reasonable bytes
            size_t sizeAfter = ss.size();
            size_t bytesConsumed = sizeBefore - sizeAfter;
            if (bytesConsumed < minAddrSize || bytesConsumed > maxAddrSize) {
                // Malformed address encoding
                logging::GetLogger().Warning(logging::Category::NET, "netprocessing.cpp:ProcessAddrMessage",
                    "Peer " + std::to_string(peerId) + " addr[" + std::to_string(i) + "] consumed " +
                    std::to_string(bytesConsumed) + " bytes, expected " + std::to_string(minAddrSize) +
                    "-" + std::to_string(maxAddrSize) + " (isAddrV2=" + (isAddrV2 ? "true" : "false") + ")");
                Misbehaving(peerId, 10);
                break;
            }

            // SECURITY: Validate address has valid port
            if (addr.GetPort() == 0) {
                continue;  // Skip invalid port but don't penalize
            }

            // Validate timestamp (not too far in future, not too old)
            // Reject if more than 10 minutes in the future
            if (addr.nTime > now + 600) {
                continue;
            }
            // Reject if older than 30 days
            if (addr.nTime < now - 30 * 24 * 3600) {
                continue;
            }

            // Skip invalid/local addresses
            if (!addr.IsRoutable() || addr.IsLocal()) {
                continue;
            }

            // Add to address book for future connection attempts
            m_connman->AddAddressToTry(addr);
        }

    } catch (const std::exception& e) {
        logging::GetLogger().Warning(logging::Category::NET, "netprocessing.cpp:ProcessAddrMessage",
            "Malformed " + std::string(isAddrV2 ? "ADDRV2" : "ADDR") + " message from peer " +
            std::to_string(peerId) + ": " + e.what());
        Misbehaving(peerId, 10);  // Malformed ADDR message
        return false;
    }

    return true;
}

bool NetProcessing::ProcessMemPoolMessage(uint64_t peerId) {
    if (!m_mempool) return false;

    // Don't respond to mempool requests during IBD
    // Our mempool is not representative of network state yet
    if (blocksync::IsInitialBlockDownload()) {
        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessMemPoolMessage",
            "Ignoring mempool request during initial block download");
        return true;
    }

    // Get all transaction IDs from mempool (limited to prevent DoS)
    constexpr size_t MAX_MEMPOOL_INV = 50000;
    std::vector<uint256> txids = m_mempool->GetAllTxIds(MAX_MEMPOOL_INV);

    if (txids.empty()) {
        return true;
    }

    // Build INV message
    std::vector<net::CInv> inv;
    inv.reserve(txids.size());

    for (const uint256& txid : txids) {
        inv.emplace_back(net::InvType::MSG_TX, txid);
    }

    // Send INV to peer (SendInv handles batching)
    SendInv(peerId, inv);

    return true;
}

bool NetProcessing::ProcessSendHeadersMessage(uint64_t peerId) {
    std::lock_guard<std::mutex> lock(m_peersMutex);
    auto it = m_peers.find(peerId);
    if (it != m_peers.end()) {
        it->second.fPreferHeaders = true;
    }
    return true;
}

bool NetProcessing::ProcessSendAddrV2Message(uint64_t peerId) {
    // BIP155: Peer signals support for addrv2 address format
    std::lock_guard<std::mutex> lock(m_peersMutex);
    auto it = m_peers.find(peerId);
    if (it != m_peers.end()) {
        it->second.fSupportsAddrV2 = true;
        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessSendAddrV2Message",
            "Peer " + std::to_string(peerId) + " supports BIP155 addrv2");
    }
    return true;
}

bool NetProcessing::ProcessWtxidRelayMessage(uint64_t peerId) {
    // BIP339: Peer signals support for wtxid-based transaction relay
    std::lock_guard<std::mutex> lock(m_peersMutex);
    auto it = m_peers.find(peerId);
    if (it != m_peers.end()) {
        it->second.fSupportsWtxidRelay = true;
        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessWtxidRelayMessage",
            "Peer " + std::to_string(peerId) + " supports BIP339 wtxid relay");
    }
    return true;
}

// ============================================================================
// BIP 330: Transaction Reconciliation (Erlay)
// ============================================================================

bool NetProcessing::ProcessSendTxRcnclMessage(uint64_t peerId, const std::vector<uint8_t>& payload) {
    // BIP330: Peer signals support for transaction reconciliation
    // Payload: version (4 bytes) + salt (8 bytes)
    if (payload.size() < 12) {
        Misbehaving(peerId, PENALTY_MALFORMED_MESSAGE);
        return false;
    }

    uint32_t version = payload[0] | (payload[1] << 8) | (payload[2] << 16) | (payload[3] << 24);
    uint64_t salt = 0;
    for (int i = 0; i < 8; ++i) {
        salt |= static_cast<uint64_t>(payload[4 + i]) << (i * 8);
    }

    std::lock_guard<std::mutex> lock(m_peersMutex);
    auto it = m_peers.find(peerId);
    if (it != m_peers.end()) {
        it->second.fSupportsTxReconciliation = true;

        // Register with reconciliation tracker
        auto* peer = m_connman ? m_connman->GetPeer(peerId) : nullptr;
        if (peer && net::IsErlayEnabled()) {
            bool isOutbound = peer->IsOutbound();
            net::GetTxReconciliation().RegisterPeer(peerId, isOutbound, version, salt);

            logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessSendTxRcnclMessage",
                "Peer " + std::to_string(peerId) + " supports BIP330 Erlay (version=" +
                std::to_string(version) + ")");
        }
    }
    return true;
}

bool NetProcessing::ProcessReqTxRcnclMessage(uint64_t peerId, const std::vector<uint8_t>& payload) {
    // BIP330: Peer requests to start a reconciliation round
    // We respond by sending our sketch
    if (!net::IsErlayEnabled()) {
        return true;  // Ignore if Erlay disabled
    }

    std::vector<uint8_t> sketch;
    if (net::GetTxReconciliation().InitiateReconciliation(peerId, sketch)) {
        // Send SKETCH message
        if (m_connman) {
            m_connman->SendMessage(peerId, std::string(net::msg::SKETCH), sketch);
        }
    }
    return true;
}

bool NetProcessing::ProcessTxRcnclMessage(uint64_t peerId, const std::vector<uint8_t>& payload) {
    // BIP330: Reconciliation response with transactions to request
    // This message contains wtxids that we need to request via GETDATA
    if (!net::IsErlayEnabled()) {
        return true;
    }

    // Parse wtxids from payload
    if (payload.size() % 32 != 0) {
        Misbehaving(peerId, PENALTY_MALFORMED_MESSAGE);
        return false;
    }

    std::vector<net::CInv> inv;
    for (size_t i = 0; i < payload.size(); i += 32) {
        uint256 wtxid;
        std::memcpy(wtxid.data(), &payload[i], 32);
        inv.emplace_back(net::InvType::MSG_TX, wtxid);
    }

    if (!inv.empty()) {
        SendGetData(peerId, inv);
    }

    net::GetTxReconciliation().CompleteReconciliation(peerId);
    return true;
}

bool NetProcessing::ProcessSketchMessage(uint64_t peerId, const std::vector<uint8_t>& payload) {
    // BIP330: Received sketch from peer for set reconciliation
    if (!net::IsErlayEnabled()) {
        return true;
    }

    std::vector<uint256> missing;
    std::vector<uint256> toAnnounce;

    if (net::GetTxReconciliation().ProcessSketch(peerId, payload, missing, toAnnounce)) {
        // Request missing transactions
        if (!missing.empty()) {
            std::vector<net::CInv> inv;
            for (const auto& wtxid : missing) {
                inv.emplace_back(net::InvType::MSG_TX, wtxid);
            }
            SendGetData(peerId, inv);
        }

        // Send wtxids that peer is missing via TXRCNCL
        if (!toAnnounce.empty() && m_connman) {
            std::vector<uint8_t> response;
            response.reserve(toAnnounce.size() * 32);
            for (const auto& wtxid : toAnnounce) {
                response.insert(response.end(), wtxid.begin(), wtxid.end());
            }
            m_connman->SendMessage(peerId, std::string(net::msg::TXRCNCL), response);
        }
    }

    net::GetTxReconciliation().CompleteReconciliation(peerId);
    return true;
}

bool NetProcessing::ProcessReqSketchExtMessage(uint64_t peerId, const std::vector<uint8_t>& payload) {
    // BIP330: Peer requests extended sketch data (when initial reconciliation failed)
    // This contains short IDs of transactions the peer doesn't have but we do.
    // We respond with the full wtxids for those short IDs.
    if (!net::IsErlayEnabled()) {
        return true;
    }

    // Deserialize the requested short IDs
    auto requestedShortIds = net::TxReconciliationTracker::DeserializeShortIds(payload);
    if (requestedShortIds.empty()) {
        logging::GetLogger().Debug(logging::Category::NET,
            "netprocessing.cpp:ProcessReqSketchExtMessage",
            "Empty or malformed REQSKETCHEXT from peer " + std::to_string(peerId));
        return true;
    }

    logging::GetLogger().Debug(logging::Category::NET,
        "netprocessing.cpp:ProcessReqSketchExtMessage",
        "Peer " + std::to_string(peerId) + " requested " +
        std::to_string(requestedShortIds.size()) + " short IDs");

    // Build a set of requested short IDs for quick lookup
    std::set<net::ShortTxId> requestedSet(requestedShortIds.begin(), requestedShortIds.end());

    // Get our wtxids and compute their short IDs to find matches
    // For now, use mempool transactions as the source
    std::vector<uint256> responseWtxids;
    if (m_mempool) {
        auto mempoolTxs = m_mempool->GetAllTxIds();
        auto& recon = net::GetTxReconciliation();

        // Check if peer is registered (to get SipHash keys)
        if (recon.IsPeerRegistered(peerId)) {
            // We need the peer's SipHash keys to compute matching short IDs
            // This requires access to peer state - for now, we respond with
            // INV messages for all matching transactions as a fallback
            std::vector<net::CInv> invs;
            for (const auto& txid : mempoolTxs) {
                invs.emplace_back(net::InvType::MSG_TX, txid);
            }

            if (!invs.empty() && m_connman) {
                // Serialize and send INV as fallback response
                std::vector<uint8_t> invPayload;
                DataStream ss{};
                ss << static_cast<uint32_t>(invs.size());
                for (const auto& inv : invs) {
                    ss << inv;
                }
                invPayload.assign(ss.begin(), ss.end());

                m_connman->SendMessage(peerId, std::string(net::msg::INV), invPayload);
                logging::GetLogger().Debug(logging::Category::NET,
                    "netprocessing.cpp:ProcessReqSketchExtMessage",
                    "Sent " + std::to_string(invs.size()) +
                    " INV entries as fallback response to peer " + std::to_string(peerId));
            }
        }
    }

    return true;
}

// ============================================================================
// Message Sending Implementation
// ============================================================================

void NetProcessing::SendVersion(uint64_t peerId) {
    if (!m_connman) return;

    auto* peer = m_connman->GetPeer(peerId);
    if (!peer) return;

    // Don't send VERSION twice
    if (peer->GetHandshakeState().versionSent) return;

    net::CVersionMessage version;
    version.nVersion = net::PROTOCOL_VERSION;
    version.nServices = net::NODE_NETWORK | net::NODE_PQ;
    // Advertise BIP 157/158 compact block filter support if enabled
    if (blockfilter::IsBlockFilterIndexEnabled()) {
        version.nServices |= net::NODE_COMPACT_FILTERS;
    }
    version.nTime = GetTime();
    version.addrTo = peer->GetAddress();

    // Our address - try to get from self-connection detector or discovered external address
    auto localAddresses = net::GetSelfConnectionDetector().GetLocalAddresses();
    auto externalAddresses = net::GetSelfConnectionDetector().GetExternalAddresses();
    uint16_t listenPort = m_connman->GetListenPort();
    int64_t addrTime = GetTime();

    if (!externalAddresses.empty()) {
        // Prefer discovered external/public IP
        net::CService externalService(externalAddresses[0], listenPort);
        version.addrFrom = net::CAddress(externalService, version.nServices, addrTime);
    } else if (!localAddresses.empty()) {
        // Use first known local address (CService already has port)
        version.addrFrom = net::CAddress(localAddresses[0], version.nServices, addrTime);
    } else {
        // Fallback to unspecified - don't lie about 127.0.0.1
        net::CService emptyService;
        emptyService.SetPort(listenPort);
        version.addrFrom = net::CAddress(emptyService, version.nServices, addrTime);
    }

    version.nNonce = m_connman->GetLocalNonce();
    version.strSubVer = "/INTcoin:1.0.0/";
    version.nStartingHeight = m_chainState ? m_chainState->ActiveHeight() : 0;
    version.fRelay = true;

    m_connman->SendTypedMessage(peerId, "version", version);

    // Mark VERSION as sent in handshake state
    peer->MarkVersionSent();

    logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:SendVersion",
        "Sent VERSION to peer " + std::to_string(peerId) + " (" + peer->GetAddress().ToString() + ")" +
        " height=" + std::to_string(version.nStartingHeight));
}

void NetProcessing::SendVerack(uint64_t peerId) {
    if (!m_connman) return;

    auto* peer = m_connman->GetPeer(peerId);
    if (!peer) return;

    // Don't send VERACK twice
    if (peer->GetHandshakeState().verackSent) return;

    // Verack has no payload, send empty message
    std::vector<uint8_t> emptyPayload;
    m_connman->SendMessage(peerId, "verack", emptyPayload);

    // Mark VERACK as sent in handshake state
    peer->MarkVerackSent();

    const auto& hs = peer->GetHandshakeState();
    logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:SendVerack",
        "Sent VERACK to peer " + std::to_string(peerId) + " (" + peer->GetAddress().ToString() + "): " +
        "vSent=" + std::to_string(hs.versionSent.load()) +
        " vRecv=" + std::to_string(hs.versionReceived.load()) +
        " vaSent=" + std::to_string(hs.verackSent.load()) +
        " vaRecv=" + std::to_string(hs.verackReceived.load()));
}

void NetProcessing::SendInv(uint64_t peerId, const std::vector<net::CInv>& inv) {
    if (!m_connman || inv.empty()) return;

    logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:SendInv",
        "Sending INV to peer " + std::to_string(peerId) + " with " + std::to_string(inv.size()) + " items");

    // Split into batches of MAX_INV_SZ (50000)
    constexpr size_t MAX_INV_SZ = 50000;

    for (size_t i = 0; i < inv.size(); i += MAX_INV_SZ) {
        std::vector<net::CInv> batch(
            inv.begin() + i,
            inv.begin() + std::min(i + MAX_INV_SZ, inv.size()));

        DataStream ss;
        ::Serialize(ss, batch);
        std::vector<uint8_t> payload(ss.begin(), ss.end());
        m_connman->SendMessage(peerId, "inv", payload);
    }
}

void NetProcessing::SendGetData(uint64_t peerId, const std::vector<net::CInv>& inv) {
    logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:SendGetData",
        "Called: peerId=" + std::to_string(peerId) + " numItems=" + std::to_string(inv.size()) +
        " m_connman=" + std::to_string(m_connman != nullptr));

    if (!m_connman || inv.empty()) {
        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:SendGetData",
            "Early return: m_connman=" + std::to_string(m_connman != nullptr) + " inv.empty()=" + std::to_string(inv.empty()));
        return;
    }

    // SECURITY: Don't send data messages before handshake is complete
    auto* peer = m_connman->GetPeer(peerId);
    if (!peer || !peer->IsHandshakeComplete()) {
        std::string stateInfo = "N/A";
        if (peer) {
            const auto& hs = peer->GetHandshakeState();
            stateInfo = "vSent=" + std::to_string(hs.versionSent.load()) +
                       " vRecv=" + std::to_string(hs.versionReceived.load()) +
                       " vaSent=" + std::to_string(hs.verackSent.load()) +
                       " vaRecv=" + std::to_string(hs.verackReceived.load());
        }
        logging::GetLogger().Warning(logging::Category::NET, "netprocessing.cpp:SendGetData",
            "BLOCKED: peer " + std::to_string(peerId) + " - peer=" + std::to_string(peer != nullptr) +
            " handshakeState=[" + stateInfo + "]");
        return;
    }

    logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:SendGetData",
        "Sending getdata to peer " + std::to_string(peerId) + " with " + std::to_string(inv.size()) + " items");

    DataStream ss;
    ::Serialize(ss, inv);
    std::vector<uint8_t> payload(ss.begin(), ss.end());
    m_connman->SendMessage(peerId, "getdata", payload);

    logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:SendGetData",
        "Sent getdata message to peer " + std::to_string(peerId));

    // Track requested items
    std::lock_guard<std::mutex> lock(m_peersMutex);
    auto it = m_peers.find(peerId);
    if (it != m_peers.end()) {
        for (const auto& item : inv) {
            if (item.type == net::InvType::MSG_BLOCK || item.type == net::InvType::MSG_CMPCT_BLOCK) {
                it->second.requestedBlocks.insert(item.hash);
            } else {
                it->second.requestedTxs.insert(item.hash);
            }
        }
    }
}

void NetProcessing::SendGetHeaders(uint64_t peerId, const std::vector<uint256>& locator,
                                    const uint256& stop) {
    if (!m_connman) return;

    // SECURITY: Don't send data messages before handshake is complete
    // This prevents protocol violations that cause the peer to disconnect us
    auto* peer = m_connman->GetPeer(peerId);
    if (!peer || !peer->IsHandshakeComplete()) {
        std::string stateInfo = "N/A";
        if (peer) {
            const auto& hs = peer->GetHandshakeState();
            stateInfo = "vSent=" + std::to_string(hs.versionSent.load()) +
                       " vRecv=" + std::to_string(hs.versionReceived.load()) +
                       " vaSent=" + std::to_string(hs.verackSent.load()) +
                       " vaRecv=" + std::to_string(hs.verackReceived.load());
        }
        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:SendGetHeaders",
            "Skipping getheaders to peer " + std::to_string(peerId) + " - handshake not complete [" + stateInfo + "]");
        return;
    }

    DataStream ss;
    ::Serialize(ss, static_cast<int32_t>(net::PROTOCOL_VERSION));
    net::CBlockLocator loc;
    loc.vHave = locator;
    ::Serialize(ss, loc);
    ::Serialize(ss, stop);
    std::vector<uint8_t> payload(ss.begin(), ss.end());
    m_connman->SendMessage(peerId, "getheaders", payload);
}

void NetProcessing::SendHeaders(uint64_t peerId, const std::vector<CBlockHeader>& headers) {
    if (!m_connman || headers.empty()) return;

    // Split into batches of MAX_HEADERS_RESULTS (2000)
    for (size_t i = 0; i < headers.size(); i += MAX_HEADERS_RESULTS) {
        size_t batchEnd = std::min(i + MAX_HEADERS_RESULTS, headers.size());
        size_t batchSize = batchEnd - i;

        DataStream ss;
        // Serialize count
        ::Serialize(ss, CompactSize(batchSize));
        // Serialize each header followed by txCount (0 for headers-only message)
        for (size_t j = i; j < batchEnd; ++j) {
            ::Serialize(ss, headers[j]);
            ::Serialize(ss, CompactSize(0));  // txCount = 0
        }
        std::vector<uint8_t> payload(ss.begin(), ss.end());
        m_connman->SendMessage(peerId, "headers", payload);
    }
}

void NetProcessing::SendBlock(uint64_t peerId, const CBlock& block) {
    if (!m_connman) return;

    m_connman->SendTypedMessage(peerId, "block", block);

    // Mark as known
    std::lock_guard<std::mutex> lock(m_peersMutex);
    auto it = m_peers.find(peerId);
    if (it != m_peers.end()) {
        it->second.knownBlocks.insert(block.GetHash());
    }
}

void NetProcessing::SendTx(uint64_t peerId, const CTransaction& tx) {
    if (!m_connman) return;

    m_connman->SendTypedMessage(peerId, "tx", tx);

    // Mark as known
    std::lock_guard<std::mutex> lock(m_peersMutex);
    auto it = m_peers.find(peerId);
    if (it != m_peers.end()) {
        it->second.knownTxs.insert(tx.GetHash());
    }
}

void NetProcessing::SendPing(uint64_t peerId) {
    if (!m_connman) return;

    uint64_t nonce = GetRandNonce();
    // Ensure nonce is never 0 (reserved for "no pending ping")
    if (nonce == 0) nonce = 1;

    {
        std::lock_guard<std::mutex> lock(m_peersMutex);
        auto it = m_peers.find(peerId);
        if (it != m_peers.end()) {
            it->second.lastPing = std::chrono::steady_clock::now();
            // SECURITY: Track nonce for pong validation
            it->second.nPingNonceSent = nonce;
            it->second.fPingQueued = true;
        }
    }

    std::vector<uint8_t> payload(8);
    std::memcpy(payload.data(), &nonce, 8);
    m_connman->SendMessage(peerId, "ping", payload);
}

void NetProcessing::SendPong(uint64_t peerId, uint64_t nonce) {
    if (!m_connman) return;

    std::vector<uint8_t> payload(8);
    std::memcpy(payload.data(), &nonce, 8);
    m_connman->SendMessage(peerId, "pong", payload);
}

void NetProcessing::SendGetAddr(uint64_t peerId) {
    if (!m_connman) return;

    // Mark that we've requested addresses from this peer
    {
        std::lock_guard<std::mutex> lock(m_peersMutex);
        auto it = m_peers.find(peerId);
        if (it != m_peers.end()) {
            if (it->second.fGetAddrSent) {
                return;  // Already requested from this peer
            }
            it->second.fGetAddrSent = true;
        }
    }

    // GETADDR has no payload
    std::vector<uint8_t> emptyPayload;
    m_connman->SendMessage(peerId, "getaddr", emptyPayload);
}

void NetProcessing::SendAddr(uint64_t peerId, const std::vector<net::CAddress>& addrs) {
    if (!m_connman || addrs.empty()) return;

    // Limit addresses per message
    constexpr size_t MAX_ADDR_PER_MSG = 1000;
    size_t count = std::min(addrs.size(), MAX_ADDR_PER_MSG);

    DataStream ss;
    ::Serialize(ss, static_cast<uint32_t>(count));
    for (size_t i = 0; i < count; ++i) {
        addrs[i].Serialize(ss);
    }

    std::vector<uint8_t> payload(ss.begin(), ss.end());
    m_connman->SendMessage(peerId, "addr", payload);
}

void NetProcessing::SendSendCmpct(uint64_t peerId, bool highBandwidth, uint64_t version) {
    if (!m_connman) return;

    std::vector<uint8_t> payload(9);
    payload[0] = highBandwidth ? 1 : 0;
    std::memcpy(payload.data() + 1, &version, 8);
    m_connman->SendMessage(peerId, "sendcmpct", payload);
}

void NetProcessing::SendCmpctBlock(uint64_t peerId, const CBlock& block) {
    if (!m_connman) return;

    // Generate random nonce for short ID calculation
    uint64_t nonce = GetRandNonce();

    // Create compact block from full block
    blocksync::CompactBlock cmpct = blocksync::CreateCompactBlock(block, nonce);

    // Send compact block message
    m_connman->SendTypedMessage(peerId, "cmpctblock", cmpct);

    // Mark block as known
    std::lock_guard<std::mutex> lock(m_peersMutex);
    auto it = m_peers.find(peerId);
    if (it != m_peers.end()) {
        it->second.knownBlocks.insert(block.GetHash());
    }
}

void NetProcessing::SendGetBlockTxn(uint64_t peerId, const blocksync::BlockTransactionsRequest& req) {
    if (!m_connman) return;

    // Serialize BlockTransactionsRequest
    m_connman->SendTypedMessage(peerId, "getblocktxn", req);
}

void NetProcessing::SendBlockTxn(uint64_t peerId, const blocksync::BlockTransactions& txs) {
    if (!m_connman) return;

    // Serialize BlockTransactions
    m_connman->SendTypedMessage(peerId, "blocktxn", txs);
}

// ============================================================================
// Helper Functions
// ============================================================================

PeerState* NetProcessing::GetPeerState(uint64_t peerId) {
    auto it = m_peers.find(peerId);
    return it != m_peers.end() ? &it->second : nullptr;
}

const PeerState* NetProcessing::GetPeerState(uint64_t peerId) const {
    auto it = m_peers.find(peerId);
    return it != m_peers.end() ? &it->second : nullptr;
}

void NetProcessing::MarkBlockAsReceived(uint64_t peerId, const uint256& hash) {
    std::lock_guard<std::mutex> lock(m_peersMutex);
    auto it = m_peers.find(peerId);
    if (it != m_peers.end()) {
        it->second.requestedBlocks.erase(hash);
        it->second.knownBlocks.insert(hash);  // BoundedSet auto-evicts if full
    }
}

void NetProcessing::MarkTxAsReceived(uint64_t peerId, const uint256& hash) {
    std::lock_guard<std::mutex> lock(m_peersMutex);
    auto it = m_peers.find(peerId);
    if (it != m_peers.end()) {
        it->second.requestedTxs.erase(hash);
        it->second.knownTxs.insert(hash);  // BoundedSet auto-evicts if full
    }
}

bool NetProcessing::AlreadyHaveBlock(const uint256& hash) const {
    return m_chainState && m_chainState->HaveBlock(hash);
}

bool NetProcessing::AlreadyHaveTx(const uint256& hash) const {
    if (m_mempool && m_mempool->Exists(hash)) {
        return true;
    }
    // Also check orphan pool
    if (IsOrphan(hash)) {
        return true;
    }
    return false;
}

// ============================================================================
// Transaction Standardness
// ============================================================================

bool NetProcessing::IsStandardTx(const CTransaction& tx, TxStandardnessResult& reason,
                                  size_t maxOpReturnSize) {
    reason = TxStandardnessResult::STANDARD;

    // Check version
    if (tx.nVersion < CTransaction::MIN_VERSION || tx.nVersion > CTransaction::CURRENT_VERSION) {
        reason = TxStandardnessResult::VERSION_INVALID;
        return false;
    }

    // Transactions must have inputs and outputs
    if (tx.vin.empty() || tx.vout.empty()) {
        reason = TxStandardnessResult::VERSION_INVALID;  // Reuse as "invalid structure"
        return false;
    }

    // Calculate serialized size
    DataStream ss;
    ::Serialize(ss, tx);
    size_t txSize = ss.size();

    // IIP-53: Check minimum transaction size (merkle-tx confusion attack prevention)
    if (txSize < consensus::ResourceLimits::MIN_TX_SIZE) {
        reason = TxStandardnessResult::TX_SIZE_TOO_SMALL;
        return false;
    }

    // Check transaction size (400KB for Dilithium5 with large signatures)
    if (txSize > MAX_STANDARD_TX_SIZE) {
        reason = TxStandardnessResult::TX_SIZE_TOO_LARGE;
        return false;
    }

    // Check inputs
    for (const auto& txin : tx.vin) {
        // scriptSig size check
        if (txin.scriptSig.size() > MAX_STANDARD_SCRIPTSIG_SIZE) {
            reason = TxStandardnessResult::SCRIPTSIG_SIZE;
            return false;
        }

        // scriptSig must be push-only
        CScript scriptSig(txin.scriptSig.begin(), txin.scriptSig.end());
        if (!scriptSig.IsPushOnly()) {
            reason = TxStandardnessResult::SCRIPTSIG_NOT_PUSHONLY;
            return false;
        }
    }

    // Check outputs
    size_t opReturnCount = 0;
    for (const auto& txout : tx.vout) {
        // scriptPubKey size check
        if (txout.scriptPubKey.size() > MAX_STANDARD_SCRIPTPUBKEY_SIZE) {
            reason = TxStandardnessResult::SCRIPTPUBKEY_SIZE;
            return false;
        }

        CScript scriptPubKey(txout.scriptPubKey.begin(), txout.scriptPubKey.end());

        // Check for OP_RETURN
        if (scriptPubKey.IsUnspendable()) {
            opReturnCount++;
            // Only one OP_RETURN allowed
            if (opReturnCount > 1) {
                reason = TxStandardnessResult::MULTI_OP_RETURN;
                return false;
            }
            // OP_RETURN data size limit
            if (txout.scriptPubKey.size() > maxOpReturnSize + 1) {  // +1 for OP_RETURN itself
                reason = TxStandardnessResult::SCRIPTPUBKEY_SIZE;
                return false;
            }
        } else {
            // Non-OP_RETURN outputs must be above dust threshold
            if (txout.nValue < DUST_THRESHOLD) {
                reason = TxStandardnessResult::OUTPUT_DUST;
                return false;
            }
        }
    }

    // Count sigops
    int64_t sigops = GetTransactionSigOpCount(tx);
    if (sigops > static_cast<int64_t>(MAX_STANDARD_TX_SIGOPS)) {
        reason = TxStandardnessResult::TOO_MANY_SIGOPS;
        return false;
    }

    return true;
}

bool NetProcessing::IsStandardTx(const CTransaction& tx) {
    TxStandardnessResult reason;
    return IsStandardTx(tx, reason);
}

// ============================================================================
// Orphan Transaction Handling
// ============================================================================

bool NetProcessing::AddOrphanTx(const CTransactionRef& tx, uint64_t fromPeer,
                                 const std::set<uint256>& missingInputs) {
    std::lock_guard<std::mutex> lock(m_orphanMutex);

    uint256 txid = tx->GetHash();

    // Already have this orphan
    if (m_orphanTxs.count(txid)) {
        return false;
    }

    // Limit orphan pool size
    if (m_orphanTxs.size() >= MAX_ORPHAN_TXS) {
        // First try to expire old orphans
        ExpireOrphans();

        // If still full, forcibly evict random orphan to make room
        // This prevents pool from becoming permanently full with non-expiring orphans
        while (m_orphanTxs.size() >= MAX_ORPHAN_TXS && !m_orphanTxs.empty()) {
            // Pick first entry (arbitrary selection)
            auto evictIt = m_orphanTxs.begin();
            uint256 evictTxid = evictIt->first;

            // Remove from parent index
            for (const uint256& parentTxid : evictIt->second.missingInputs) {
                auto parentIt = m_orphansByParent.find(parentTxid);
                if (parentIt != m_orphansByParent.end()) {
                    parentIt->second.erase(evictTxid);
                    if (parentIt->second.empty()) {
                        m_orphansByParent.erase(parentIt);
                    }
                }
            }

            m_orphanTxs.erase(evictIt);
        }
    }

    // Add orphan entry
    OrphanTxEntry entry;
    entry.tx = tx;
    entry.fromPeer = fromPeer;
    entry.timeReceived = std::chrono::steady_clock::now();
    entry.missingInputs = missingInputs;

    m_orphanTxs[txid] = std::move(entry);

    // SECURITY: Limit orphans per parent to prevent memory exhaustion
    // An attacker could send many orphans all claiming same missing parent
    constexpr size_t MAX_ORPHANS_PER_PARENT = 20;

    // Index by parent txid for quick lookup
    for (const uint256& parentTxid : missingInputs) {
        auto& parentSet = m_orphansByParent[parentTxid];
        if (parentSet.size() >= MAX_ORPHANS_PER_PARENT) {
            // Too many orphans waiting for this parent - evict oldest
            // This is a simple eviction; in practice, first entry is arbitrary
            if (!parentSet.empty()) {
                uint256 evictTxid = *parentSet.begin();
                parentSet.erase(parentSet.begin());
                // Also remove from main orphan map
                m_orphanTxs.erase(evictTxid);
            }
        }
        parentSet.insert(txid);
    }

    return true;
}

void NetProcessing::EraseOrphanTx(const uint256& txid) {
    std::lock_guard<std::mutex> lock(m_orphanMutex);

    auto it = m_orphanTxs.find(txid);
    if (it == m_orphanTxs.end()) {
        return;
    }

    // Remove from parent index
    for (const uint256& parentTxid : it->second.missingInputs) {
        auto parentIt = m_orphansByParent.find(parentTxid);
        if (parentIt != m_orphansByParent.end()) {
            parentIt->second.erase(txid);
            if (parentIt->second.empty()) {
                m_orphansByParent.erase(parentIt);
            }
        }
    }

    m_orphanTxs.erase(it);
}

bool NetProcessing::IsOrphan(const uint256& txid) const {
    std::lock_guard<std::mutex> lock(m_orphanMutex);
    return m_orphanTxs.count(txid) > 0;
}

size_t NetProcessing::OrphanPoolSize() const {
    std::lock_guard<std::mutex> lock(m_orphanMutex);
    return m_orphanTxs.size();
}

void NetProcessing::ExpireOrphans() {
    // Note: caller must hold m_orphanMutex
    auto now = std::chrono::steady_clock::now();

    std::vector<uint256> toErase;
    for (const auto& [txid, entry] : m_orphanTxs) {
        auto age = std::chrono::duration_cast<std::chrono::seconds>(
            now - entry.timeReceived);
        if (age > ORPHAN_TX_EXPIRE_TIME) {
            toErase.push_back(txid);
        }
    }

    for (const uint256& txid : toErase) {
        // Need to remove from parent index manually since we hold the lock
        auto it = m_orphanTxs.find(txid);
        if (it != m_orphanTxs.end()) {
            for (const uint256& parentTxid : it->second.missingInputs) {
                auto parentIt = m_orphansByParent.find(parentTxid);
                if (parentIt != m_orphansByParent.end()) {
                    parentIt->second.erase(txid);
                    if (parentIt->second.empty()) {
                        m_orphansByParent.erase(parentIt);
                    }
                }
            }
            m_orphanTxs.erase(it);
        }
    }
}

void NetProcessing::ProcessOrphanTx(const uint256& parentTxid) {
    // SECURITY: Use iterative approach instead of recursion to prevent
    // stack overflow from deep orphan tx chains
    std::vector<uint256> workQueue;
    workQueue.push_back(parentTxid);

    // Limit iterations to prevent DoS from circular orphan chains
    constexpr size_t MAX_ORPHAN_TX_CHAIN_DEPTH = 100;
    size_t processed = 0;

    while (!workQueue.empty() && processed < MAX_ORPHAN_TX_CHAIN_DEPTH) {
        uint256 currentParent = workQueue.back();
        workQueue.pop_back();

        std::vector<CTransactionRef> orphansToProcess;
        std::vector<uint64_t> fromPeers;

        {
            std::lock_guard<std::mutex> lock(m_orphanMutex);

            auto it = m_orphansByParent.find(currentParent);
            if (it == m_orphansByParent.end()) {
                continue;
            }

            // Collect orphans waiting for this parent
            for (const uint256& orphanTxid : it->second) {
                auto orphanIt = m_orphanTxs.find(orphanTxid);
                if (orphanIt != m_orphanTxs.end()) {
                    orphansToProcess.push_back(orphanIt->second.tx);
                    fromPeers.push_back(orphanIt->second.fromPeer);
                }
            }
        }

        // Process each orphan
        for (size_t i = 0; i < orphansToProcess.size(); ++i) {
            if (processed >= MAX_ORPHAN_TX_CHAIN_DEPTH) {
                break;
            }

            const CTransactionRef& tx = orphansToProcess[i];
            uint64_t fromPeer = fromPeers[i];
            uint256 txid = tx->GetHash();
            ++processed;

            // Remove from orphan pool first
            EraseOrphanTx(txid);

            // Check if all inputs are now available
            bool allInputsAvailable = true;
            std::set<uint256> stillMissing;

            for (const auto& txin : tx->vin) {
                if (!m_mempool->Exists(txin.prevout.hash)) {
                    allInputsAvailable = false;
                    stillMissing.insert(txin.prevout.hash);
                }
            }

            if (allInputsAvailable) {
                // Try to add to mempool
                uint32_t height = m_chainState ? m_chainState->ActiveHeight() : 0;
                if (m_mempool->AddTx(tx, 0, height)) {
                    RelayTransaction(txid, fromPeer);
                    // Queue this tx to check for orphans waiting on it
                    workQueue.push_back(txid);
                }
            } else {
                // Still missing inputs, re-add to orphan pool
                AddOrphanTx(tx, fromPeer, stillMissing);
            }
        }
    }
}

void NetProcessing::PeriodicMaintenance() {
    if (!m_initialized) {
        return;
    }

    // Expire old orphan transactions
    {
        std::lock_guard<std::mutex> lock(m_orphanMutex);
        ExpireOrphans();
    }

    // Expire old orphan blocks
    m_blockOrphans.ExpireOldOrphans();

    // Check for stale tip
    CheckStaleTip();

    // Clean up old compact block reconstruction state
    {
        std::lock_guard<std::mutex> lock(m_cmpctMutex);
        for (auto it = m_cmpctReconstruction.begin(); it != m_cmpctReconstruction.end(); ) {
            // Remove failed reconstructions
            if (it->second.IsFailed()) {
                it = m_cmpctReconstruction.erase(it);
            } else {
                ++it;
            }
        }
    }

    // =========================================================================
    // Mesh Network Maintenance - Request addresses for peer discovery
    // =========================================================================
    if (m_connman) {
        std::vector<uint64_t> peersToRequest;

        // Find peers we haven't requested addresses from yet
        {
            std::lock_guard<std::mutex> lock(m_peersMutex);
            for (auto& [peerId, state] : m_peers) {
                // Only request from peers with completed protocol handshake (VERSION/VERACK)
                auto* peer = m_connman->GetPeer(peerId);
                if (peer && peer->IsHandshakeComplete() && !peer->IsInbound() && !state.fGetAddrSent) {
                    peersToRequest.push_back(peerId);
                }
            }
        }

        // Send GETADDR to up to 3 peers per maintenance cycle
        constexpr size_t MAX_GETADDR_PER_CYCLE = 3;
        for (size_t i = 0; i < std::min(peersToRequest.size(), MAX_GETADDR_PER_CYCLE); ++i) {
            SendGetAddr(peersToRequest[i]);
        }
    }
}

// ============================================================================
// Transaction Inventory Management
// ============================================================================

void NetProcessing::MarkTxKnown(uint64_t peerId, const uint256& txid) {
    std::lock_guard<std::mutex> lock(m_peersMutex);
    auto it = m_peers.find(peerId);
    if (it != m_peers.end()) {
        it->second.knownTxs.insert(txid);
    }
}

bool NetProcessing::PeerKnowsTx(uint64_t peerId, const uint256& txid) const {
    std::lock_guard<std::mutex> lock(m_peersMutex);
    auto it = m_peers.find(peerId);
    if (it == m_peers.end()) {
        return false;
    }
    return it->second.knownTxs.count(txid) > 0;
}

// ============================================================================
// Compact Block Message Handlers (BIP152)
// ============================================================================

bool NetProcessing::ProcessSendCmpctMessage(uint64_t peerId, const std::vector<uint8_t>& payload) {
    logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessSendCmpctMessage",
        "Processing SENDCMPCT from peer " + std::to_string(peerId));

    if (payload.size() < 9) {
        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessSendCmpctMessage",
            "REJECTED: Peer " + std::to_string(peerId) + " SENDCMPCT payload too small: " + std::to_string(payload.size()));
        Misbehaving(peerId, 10);
        return false;
    }

    // Parse: bool announce, uint64_t version
    bool highBandwidth = payload[0] != 0;
    uint64_t version;
    std::memcpy(&version, payload.data() + 1, 8);

    logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessSendCmpctMessage",
        "Peer " + std::to_string(peerId) + " SENDCMPCT: version=" + std::to_string(version) +
        " highBandwidth=" + (highBandwidth ? "true" : "false"));

    // We only support version 1
    if (version != 1) {
        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessSendCmpctMessage",
            "Peer " + std::to_string(peerId) + " SENDCMPCT version " + std::to_string(version) +
            " not supported - ignoring");
        return true;  // Ignore unsupported versions
    }

    // BIP152: Don't enable high-bandwidth compact block mode during IBD.
    // During IBD we're downloading historical blocks, not racing for new ones.
    // HB mode sends unsolicited compact blocks which wastes bandwidth during IBD.
    // We still record that the peer supports compact blocks for later use.
    bool effectiveHighBandwidth = highBandwidth;
    if (blocksync::IsInitialBlockDownload()) {
        effectiveHighBandwidth = false;
        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessSendCmpctMessage",
            "Peer " + std::to_string(peerId) + " HB compact blocks disabled during IBD");
    }

    std::lock_guard<std::mutex> lock(m_peersMutex);
    auto it = m_peers.find(peerId);
    if (it != m_peers.end()) {
        it->second.fSupportsCompactBlocks = true;
        it->second.fHighBandwidthMode = effectiveHighBandwidth;
        it->second.nCmpctBlockVersion = version;
    }

    return true;
}

bool NetProcessing::ProcessCmpctBlockMessage(uint64_t peerId, const std::vector<uint8_t>& payload) {
    logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessCmpctBlockMessage",
        "Processing CMPCTBLOCK from peer " + std::to_string(peerId) + " size=" + std::to_string(payload.size()));

    try {
        DataStream ss(payload);
        blocksync::CompactBlock cmpct;
        ::Unserialize(ss, cmpct);

        uint256 hash = cmpct.GetHash();

        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessCmpctBlockMessage",
            "CMPCTBLOCK hash=" + hash.ToString().substr(0, 16) + "... shortTxCount=" +
            std::to_string(cmpct.shortTxIds.size()) + " prefilled=" + std::to_string(cmpct.prefilledTxs.size()));

        // Already have this block
        if (AlreadyHaveBlock(hash)) {
            logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessCmpctBlockMessage",
                "CMPCTBLOCK " + hash.ToString().substr(0, 16) + "... already known - skipping");
            return true;
        }

        // Validate compact block structure
        if (!cmpct.IsValid()) {
            logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessCmpctBlockMessage",
                "REJECTED: CMPCTBLOCK " + hash.ToString().substr(0, 16) + "... invalid structure");
            Misbehaving(peerId, 100);
            return false;
        }

        // Check if parent exists
        if (!m_chainState->HaveBlock(cmpct.header.hashPrevBlock)) {
            logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessCmpctBlockMessage",
                "CMPCTBLOCK " + hash.ToString().substr(0, 16) + "... missing parent " +
                cmpct.header.hashPrevBlock.ToString().substr(0, 16) + "... - requesting full block");
            // Parent not found - cannot process compact block
            // Request full block instead
            std::vector<net::CInv> inv;
            inv.emplace_back(net::InvType::MSG_BLOCK, hash);
            SendGetData(peerId, inv);
            return true;
        }

        // Try to reconstruct the block
        if (TryReconstructBlock(cmpct, peerId)) {
            logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessCmpctBlockMessage",
                "CMPCTBLOCK " + hash.ToString().substr(0, 16) + "... fully reconstructed from mempool");
            // Block fully reconstructed and processed
            return true;
        }

        // Need to request missing transactions
        {
            std::lock_guard<std::mutex> lock(m_cmpctMutex);
            auto it = m_cmpctReconstruction.find(hash);
            if (it != m_cmpctReconstruction.end() && !it->second.IsComplete()) {
                // Send getblocktxn request
                blocksync::BlockTransactionsRequest req;
                req.blockHash = hash;
                req.indexes = it->second.GetMissingIndexes();
                logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessCmpctBlockMessage",
                    "CMPCTBLOCK " + hash.ToString().substr(0, 16) + "... requesting " +
                    std::to_string(req.indexes.size()) + " missing txs via GETBLOCKTXN");
                SendGetBlockTxn(peerId, req);
            }
        }

        return true;
    } catch (const std::exception& e) {
        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessCmpctBlockMessage",
            "REJECTED: Peer " + std::to_string(peerId) + " malformed CMPCTBLOCK: " + std::string(e.what()));
        Misbehaving(peerId, 100);  // Malformed CMPCTBLOCK message
        return false;
    }
}

bool NetProcessing::ProcessGetBlockTxnMessage(uint64_t peerId, const std::vector<uint8_t>& payload) {
    try {
        DataStream ss(payload);
        blocksync::BlockTransactionsRequest req;
        ::Unserialize(ss, req);

        // SECURITY: Sanity check on number of indexes requested
        // A block can have at most ~65K transactions (uint16_t max)
        // But requesting more than the actual block size is suspicious
        constexpr size_t MAX_BLOCKTXN_INDEXES = 10000;
        if (req.indexes.size() > MAX_BLOCKTXN_INDEXES) {
            Misbehaving(peerId, 20);
            return false;
        }

        // Find the block
        auto* pindex = m_chainState->GetBlockIndex(req.blockHash);
        if (!pindex || !pindex->HasData()) {
            return true;  // Block not found
        }

        // Read the full block
        CBlock block;
        if (!m_chainState->GetBlockStore().ReadBlock(pindex->location, block)) {
            return true;  // Read failed
        }

        // Build response with requested transactions
        // SECURITY: Limit response size to prevent amplification attacks
        // With Dilithium5 signatures (~4.6KB each), cap total response
        constexpr size_t MAX_BLOCKTXN_RESPONSE_SIZE = 4 * 1024 * 1024;  // 4MB max
        size_t totalSize = 0;

        blocksync::BlockTransactions txs;
        txs.blockHash = req.blockHash;
        txs.txs.reserve(std::min(req.indexes.size(), static_cast<size_t>(1000)));

        for (uint16_t idx : req.indexes) {
            if (idx >= block.vtx.size()) {
                Misbehaving(peerId, 10);
                return false;
            }

            // Estimate transaction size
            size_t txSize = ::GetSerializeSize(*block.vtx[idx]);
            if (totalSize + txSize > MAX_BLOCKTXN_RESPONSE_SIZE) {
                // Response would be too large - stop here
                // This is not misbehavior, just a limit
                break;
            }

            txs.txs.push_back(block.vtx[idx]);
            totalSize += txSize;
        }

        SendBlockTxn(peerId, txs);
        return true;
    } catch (const std::exception&) {
        Misbehaving(peerId, 20);  // Malformed GETBLOCKTXN message
        return false;
    }
}

bool NetProcessing::ProcessBlockTxnMessage(uint64_t peerId, const std::vector<uint8_t>& payload) {
    try {
        DataStream ss(payload);
        blocksync::BlockTransactions txs;
        ::Unserialize(ss, txs);

        // Find the pending reconstruction
        std::lock_guard<std::mutex> lock(m_cmpctMutex);
        auto it = m_cmpctReconstruction.find(txs.blockHash);
        if (it == m_cmpctReconstruction.end()) {
            return true;  // No pending reconstruction
        }

        // Add transactions and try to complete
        if (!it->second.AddTransactions(txs)) {
            Misbehaving(peerId, 100);
            m_cmpctReconstruction.erase(it);
            return false;
        }

        if (it->second.IsComplete()) {
            // Block reconstructed - process it
            auto block = it->second.GetBlock();
            m_cmpctReconstruction.erase(it);

            if (block) {
                uint256 hash = block->GetHash();

                BlockValidationState state;
                if (!CheckBlock(*block, state, *m_params)) {
                    Misbehaving(peerId, 100);
                    return false;
                }

                storage::CBlockIndex* pindex = nullptr;
                if (m_chainState->AcceptBlock(std::make_shared<CBlock>(*block), &pindex)) {
                    m_chainState->ActivateBestChain();

                    // Update IBD state - critical for block relay
                    if (pindex) {
                        blocksync::GetIBDState().UpdateTip(pindex->nHeight, pindex->GetBlockTime(), uint256());
                        blocksync::GetIBDState().SetHeadersSynced(true);
                        UpdateStaleTipDetector(pindex->nHeight, pindex->GetBlockTime());
                    }

                    if (m_syncManager) {
                        m_syncManager->ProcessBlock(peerId, *block);
                    }

                    RelayBlock(hash);
                    ProcessOrphanBlocks(hash);
                }
            }
        }

        return true;
    } catch (const std::exception&) {
        Misbehaving(peerId, 100);  // Malformed BLOCKTXN message
        return false;
    }
}

// ============================================================================
// Block Orphan Handling
// ============================================================================

void NetProcessing::ProcessOrphanBlocks(const uint256& parentHash) {
    logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessOrphanBlocks",
        "Processing orphan blocks for parent " + parentHash.ToString().substr(0, 16) + "...");

    // SECURITY: Use iterative approach instead of recursion to prevent
    // stack overflow from deep orphan chains (attacker could send A->B->C->...->Z)
    std::vector<uint256> workQueue;
    workQueue.push_back(parentHash);

    // Limit iterations to prevent DoS from circular orphan chains
    constexpr size_t MAX_ORPHAN_CHAIN_DEPTH = 100;
    size_t processed = 0;
    size_t accepted = 0, rejected = 0;

    while (!workQueue.empty() && processed < MAX_ORPHAN_CHAIN_DEPTH) {
        uint256 currentParent = workQueue.back();
        workQueue.pop_back();

        // Get orphans waiting for this block
        auto orphans = m_blockOrphans.GetOrphansForParent(currentParent);
        if (orphans.empty()) {
            continue;
        }

        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessOrphanBlocks",
            "Found " + std::to_string(orphans.size()) + " orphans waiting for parent " +
            currentParent.ToString().substr(0, 16) + "...");

        // Process each orphan
        for (const auto& orphan : orphans) {
            if (processed >= MAX_ORPHAN_CHAIN_DEPTH) {
                logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessOrphanBlocks",
                    "Reached MAX_ORPHAN_CHAIN_DEPTH=" + std::to_string(MAX_ORPHAN_CHAIN_DEPTH) + " - stopping");
                break;
            }

            uint256 hash = orphan.block.GetHash();
            ++processed;

            // Remove from orphan pool first
            m_blockOrphans.RemoveOrphan(hash);

            // Validate and accept
            BlockValidationState state;
            if (!CheckBlock(orphan.block, state, *m_params)) {
                logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessOrphanBlocks",
                    "Orphan block " + hash.ToString().substr(0, 16) + "... failed CheckBlock: " +
                    state.GetRejectReason() + " - penalizing peer " + std::to_string(orphan.fromPeer));
                Misbehaving(orphan.fromPeer, 100);
                rejected++;
                continue;
            }

            auto blockPtr = std::make_shared<CBlock>(orphan.block);
            storage::CBlockIndex* pindex = nullptr;
            if (m_chainState->AcceptBlock(blockPtr, &pindex)) {
                logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessOrphanBlocks",
                    "Orphan block " + hash.ToString().substr(0, 16) + "... ACCEPTED at height " +
                    std::to_string(pindex ? pindex->nHeight : -1));

                m_chainState->ActivateBestChain();

                // Update IBD state - critical for block relay
                if (pindex) {
                    blocksync::GetIBDState().UpdateTip(pindex->nHeight, pindex->GetBlockTime(), uint256());
                    blocksync::GetIBDState().SetHeadersSynced(true);
                    UpdateStaleTipDetector(pindex->nHeight, pindex->GetBlockTime());
                }

                if (m_syncManager) {
                    m_syncManager->ProcessBlock(orphan.fromPeer, orphan.block);
                }

                RelayBlock(hash);
                accepted++;

                // Queue this block's hash to check for orphans waiting on it
                workQueue.push_back(hash);
            } else {
                logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessOrphanBlocks",
                    "Orphan block " + hash.ToString().substr(0, 16) + "... AcceptBlock returned false");
            }
        }
    }

    logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessOrphanBlocks",
        "ProcessOrphanBlocks complete: processed=" + std::to_string(processed) +
        " accepted=" + std::to_string(accepted) + " rejected=" + std::to_string(rejected));
}

void NetProcessing::UpdateStaleTipDetector(int height, int64_t timestamp) {
    blocksync::GetStaleTipDetector().UpdateTip(height, timestamp);
}

void NetProcessing::CheckStaleTip() {
    auto& detector = blocksync::GetStaleTipDetector();
    blocksync::StaleTipReason reason = detector.CheckStaleTip();

    if (reason != blocksync::StaleTipReason::NOT_STALE) {
        std::string reasonStr;
        switch (reason) {
            case blocksync::StaleTipReason::TIP_TOO_OLD: reasonStr = "TIP_TOO_OLD"; break;
            case blocksync::StaleTipReason::PEER_TIPS_AHEAD: reasonStr = "PEER_TIPS_AHEAD"; break;
            case blocksync::StaleTipReason::NO_PROGRESS: reasonStr = "NO_PROGRESS"; break;
            default: reasonStr = "UNKNOWN"; break;
        }

        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:CheckStaleTip",
            "STALE TIP detected: reason=" + reasonStr + " - requesting headers from all peers");

        // Stale tip detected - request headers from all peers
        std::lock_guard<std::mutex> lock(m_peersMutex);
        for (auto& [peerId, state] : m_peers) {
            auto locator = m_chainState->ActiveChain().GetLocator();
            SendGetHeaders(peerId, locator, uint256());
        }
    }
}

// ============================================================================
// Compact Block Helpers
// ============================================================================

bool NetProcessing::TryReconstructBlock(const blocksync::CompactBlock& cmpct, uint64_t peerId) {
    uint256 hash = cmpct.GetHash();

    // SECURITY: Per-peer limit on compact block reconstructions
    {
        std::lock_guard<std::mutex> lock(m_peersMutex);
        auto it = m_peers.find(peerId);
        if (it != m_peers.end()) {
            if (it->second.nPendingCmpctBlocks >= PeerState::MAX_CMPCT_PER_PEER) {
                // Too many from this peer - request full block instead
                std::vector<net::CInv> inv;
                inv.emplace_back(net::InvType::MSG_BLOCK, hash);
                SendGetData(peerId, inv);
                return false;
            }
        }
    }

    // Limit total pending reconstructions
    {
        std::lock_guard<std::mutex> lock(m_cmpctMutex);
        if (m_cmpctReconstruction.size() >= MAX_CMPCT_RECONSTRUCTION) {
            // Too many pending - request full block instead
            std::vector<net::CInv> inv;
            inv.emplace_back(net::InvType::MSG_BLOCK, hash);
            SendGetData(peerId, inv);
            return false;
        }
    }

    // Create reconstructor and try to fill from mempool
    blocksync::CompactBlockReconstructor reconstructor;
    if (!reconstructor.InitFromCompactBlock(cmpct, m_mempool)) {
        // Invalid compact block
        Misbehaving(peerId, 100);
        return false;
    }

    if (reconstructor.IsComplete()) {
        // Fully reconstructed from mempool!
        auto block = reconstructor.GetBlock();
        if (block) {
            BlockValidationState state;
            if (!CheckBlock(*block, state, *m_params)) {
                Misbehaving(peerId, 100);
                return false;
            }

            storage::CBlockIndex* pindex = nullptr;
            if (m_chainState->AcceptBlock(std::make_shared<CBlock>(*block), &pindex)) {
                m_chainState->ActivateBestChain();

                // Update IBD state - critical for block relay
                if (pindex) {
                    blocksync::GetIBDState().UpdateTip(pindex->nHeight, pindex->GetBlockTime(), uint256());
                    blocksync::GetIBDState().SetHeadersSynced(true);
                    UpdateStaleTipDetector(pindex->nHeight, pindex->GetBlockTime());
                }

                if (m_syncManager) {
                    m_syncManager->ProcessBlock(peerId, *block);
                }

                RelayBlock(hash);
                ProcessOrphanBlocks(hash);
            }
            return true;
        }
    }

    // Not complete - store for later
    {
        std::lock_guard<std::mutex> lock(m_cmpctMutex);
        m_cmpctReconstruction[hash] = std::move(reconstructor);
    }

    // SECURITY: Track pending compact blocks per peer
    {
        std::lock_guard<std::mutex> lock(m_peersMutex);
        auto it = m_peers.find(peerId);
        if (it != m_peers.end()) {
            it->second.nPendingCmpctBlocks++;
        }
    }

    return false;
}

void NetProcessing::CleanupCompactBlockState(const uint256& blockHash) {
    std::lock_guard<std::mutex> lock(m_cmpctMutex);
    m_cmpctReconstruction.erase(blockHash);
}

// ============================================================================
// Bloom Filter Message Handlers (BIP37)
// ============================================================================

bool NetProcessing::ProcessFilterLoadMessage(uint64_t peerId, const std::vector<uint8_t>& payload) {
    logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessFilterLoadMessage",
        "Processing FILTERLOAD from peer " + std::to_string(peerId) + " size=" + std::to_string(payload.size()));

    // SECURITY: Check payload size BEFORE deserializing to prevent memory exhaustion
    // Bloom filter payload: vData (up to 36KB) + nHashFuncs (4) + nTweak (4) + nFlags (1)
    // Plus CompactSize overhead for vData length (up to 5 bytes)
    constexpr size_t MAX_FILTERLOAD_PAYLOAD = net::MAX_BLOOM_FILTER_SIZE + 20;
    constexpr size_t MIN_FILTERLOAD_PAYLOAD = 1 + 4 + 4 + 1;  // Min 1 byte filter + fields

    if (payload.size() < MIN_FILTERLOAD_PAYLOAD) {
        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessFilterLoadMessage",
            "REJECTED: Peer " + std::to_string(peerId) + " FILTERLOAD too small: " + std::to_string(payload.size()));
        Misbehaving(peerId, 100);
        return false;
    }

    if (payload.size() > MAX_FILTERLOAD_PAYLOAD) {
        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessFilterLoadMessage",
            "REJECTED: Peer " + std::to_string(peerId) + " FILTERLOAD too large: " + std::to_string(payload.size()) +
            " > MAX=" + std::to_string(MAX_FILTERLOAD_PAYLOAD));
        Misbehaving(peerId, 100);  // Payload exceeds maximum bloom filter size
        return false;
    }

    // SECURITY: Pre-validate CompactSize before deserialization to prevent memory exhaustion
    // Read the CompactSize header without full deserialization
    uint64_t filterSize = 0;
    if (payload[0] < 253) {
        filterSize = payload[0];
    } else if (payload[0] == 253 && payload.size() >= 3) {
        filterSize = static_cast<uint64_t>(payload[1]) | (static_cast<uint64_t>(payload[2]) << 8);
    } else if (payload[0] == 254 && payload.size() >= 5) {
        filterSize = static_cast<uint64_t>(payload[1]) |
                     (static_cast<uint64_t>(payload[2]) << 8) |
                     (static_cast<uint64_t>(payload[3]) << 16) |
                     (static_cast<uint64_t>(payload[4]) << 24);
    } else if (payload[0] == 255 && payload.size() >= 9) {
        // 8-byte size - definitely too large
        Misbehaving(peerId, 100);
        return false;
    }

    // Validate filter size before allocation
    if (filterSize > net::MAX_BLOOM_FILTER_SIZE) {
        Misbehaving(peerId, 100);  // Filter size exceeds maximum
        return false;
    }

    // Deserialize the bloom filter
    DataStream ss(payload);
    net::CBloomFilter filter;
    try {
        ::Unserialize(ss, filter);
    } catch (const std::exception&) {
        Misbehaving(peerId, 100);
        return false;
    }

    // Validate filter parameters (double-check after deserialization)
    if (!filter.IsValid()) {
        Misbehaving(peerId, 100);
        return false;
    }

    // Additional validation: filter size must match what we pre-validated
    if (filter.GetSize() > net::MAX_BLOOM_FILTER_SIZE) {
        Misbehaving(peerId, 100);
        return false;
    }

    // Store filter for this peer
    std::lock_guard<std::mutex> lock(m_peersMutex);
    auto it = m_peers.find(peerId);
    if (it != m_peers.end()) {
        it->second.bloomFilter = std::make_unique<net::CBloomFilter>(filter);
        // By default, a peer loading a filter wants filtered transactions
        it->second.fRelayTxes = true;
    }

    return true;
}

bool NetProcessing::ProcessFilterAddMessage(uint64_t peerId, const std::vector<uint8_t>& payload) {
    // Check payload size (max element size is 520 bytes)
    if (payload.empty() || payload.size() > 520) {
        Misbehaving(peerId, 100);
        return false;
    }

    std::lock_guard<std::mutex> lock(m_peersMutex);
    auto it = m_peers.find(peerId);
    if (it == m_peers.end()) {
        return true;
    }

    // Cannot add to non-existent filter
    if (!it->second.bloomFilter) {
        Misbehaving(peerId, 100);
        return false;
    }

    // Add the element to the filter
    it->second.bloomFilter->insert(payload);

    return true;
}

bool NetProcessing::ProcessFilterClearMessage(uint64_t peerId) {
    std::lock_guard<std::mutex> lock(m_peersMutex);
    auto it = m_peers.find(peerId);
    if (it != m_peers.end()) {
        it->second.bloomFilter.reset();
        it->second.fRelayTxes = true;  // Resume normal relay
    }

    return true;
}

bool NetProcessing::ProcessMerkleBlockMessage(uint64_t peerId, const std::vector<uint8_t>& payload) {
    // We receive merkle blocks as a response to filtered block requests (SPV)
    // As a full node, we typically don't request merkle blocks, but we should
    // handle them gracefully
    DataStream ss(payload);
    net::CMerkleBlock merkleBlock;
    try {
        ::Unserialize(ss, merkleBlock);
    } catch (const std::exception&) {
        Misbehaving(peerId, 10);
        return false;
    }

    // Verify the merkle proof
    std::vector<uint256> vMatch;
    uint256 computedRoot = merkleBlock.ExtractMatches(vMatch);

    if (computedRoot != merkleBlock.header.hashMerkleRoot) {
        Misbehaving(peerId, 100);
        return false;
    }

    // As a full node, we ignore merkle blocks - we already have the full data
    return true;
}

// ============================================================================
// Fee Filter Message Handler (BIP133)
// ============================================================================

bool NetProcessing::ProcessFeeFilterMessage(uint64_t peerId, const std::vector<uint8_t>& payload) {
    logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessFeeFilterMessage",
        "Processing FEEFILTER from peer " + std::to_string(peerId));

    if (payload.size() < 8) {
        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessFeeFilterMessage",
            "REJECTED: Peer " + std::to_string(peerId) + " FEEFILTER payload too small");
        Misbehaving(peerId, 10);
        return false;
    }

    // Parse fee rate (int64_t in base units per 1000 bytes)
    int64_t minFeeRate;
    std::memcpy(&minFeeRate, payload.data(), 8);

    // Validate fee rate - just check for negative values
    // Don't penalize for high values (peer may have different policy)
    if (minFeeRate < 0) {
        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessFeeFilterMessage",
            "REJECTED: Peer " + std::to_string(peerId) + " FEEFILTER negative rate: " + std::to_string(minFeeRate));
        Misbehaving(peerId, 10);
        return false;
    }

    // Cap at MAX_MONEY to prevent overflow in fee calculations
    if (minFeeRate > MAX_MONEY) {
        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessFeeFilterMessage",
            "Peer " + std::to_string(peerId) + " FEEFILTER capped from " + std::to_string(minFeeRate) + " to MAX_MONEY");
        minFeeRate = MAX_MONEY;
    }

    logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessFeeFilterMessage",
        "Peer " + std::to_string(peerId) + " set feefilter to " + std::to_string(minFeeRate) + " sat/KB");

    // Store fee filter for this peer
    std::lock_guard<std::mutex> lock(m_peersMutex);
    auto it = m_peers.find(peerId);
    if (it != m_peers.end()) {
        it->second.minFeeFilter = minFeeRate;
    }

    return true;
}

// ============================================================================
// Compact Filter Message Handlers (BIP157/158)
// ============================================================================

// BIP 157 constants
static constexpr size_t MAX_GETCFILTERS_SIZE = 1000;   // Max filters per request
static constexpr size_t MAX_GETCFHEADERS_SIZE = 2000;  // Max headers per request
static constexpr size_t CFCHECKPT_INTERVAL = 1000;     // Checkpoint every 1000 blocks

bool NetProcessing::ProcessGetCFiltersMessage(uint64_t peerId, const std::vector<uint8_t>& payload) {
    // Check if block filter index is enabled
    if (!blockfilter::IsBlockFilterIndexEnabled()) {
        // We don't advertise NODE_COMPACT_FILTERS if index is disabled
        Misbehaving(peerId, 1);
        return true;
    }

    logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessGetCFiltersMessage",
        "Processing GETCFILTERS from peer " + std::to_string(peerId));

    try {
        DataStream ss(payload);

        // Parse: filter_type (1) + start_height (4) + stop_hash (32)
        uint8_t filterType;
        uint32_t startHeight;
        uint256 stopHash;

        ss >> filterType >> startHeight >> stopHash;

        // Only support basic filter type (0x00)
        if (filterType != static_cast<uint8_t>(blockfilter::FilterType::BASIC)) {
            logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessGetCFiltersMessage",
                "REJECTED: Peer " + std::to_string(peerId) + " requested unsupported filter type " +
                std::to_string(filterType));
            Misbehaving(peerId, 10);
            return false;
        }

        // Lookup stop block height
        int32_t stopHeight = -1;
        if (m_chainState) {
            auto* pindex = m_chainState->GetBlockIndex(stopHash);
            if (pindex) {
                stopHeight = pindex->nHeight;
            }
        }

        if (stopHeight < 0 || static_cast<uint32_t>(stopHeight) < startHeight) {
            logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessGetCFiltersMessage",
                "REJECTED: Peer " + std::to_string(peerId) + " invalid filter range");
            Misbehaving(peerId, 10);
            return false;
        }

        // Limit number of filters per request
        uint32_t count = stopHeight - startHeight + 1;
        if (count > MAX_GETCFILTERS_SIZE) {
            logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessGetCFiltersMessage",
                "REJECTED: Peer " + std::to_string(peerId) + " requested too many filters: " +
                std::to_string(count));
            Misbehaving(peerId, 10);
            return false;
        }

        auto& filterIndex = blockfilter::GetBasicBlockFilterIndex();

        // Send CFILTER messages for each block
        for (uint32_t height = startHeight; height <= static_cast<uint32_t>(stopHeight); ++height) {
            auto filter = filterIndex.GetFilter(static_cast<int32_t>(height));
            if (!filter) {
                // Filter not available - stop sending
                break;
            }

            // Build CFILTER response: filter_type (1) + block_hash (32) + filter_data (var)
            DataStream response;
            response << filterType;
            response << filter->GetBlockHash();

            // Serialize filter data
            auto filterData = filter->GetFilter().GetEncoded();
            response << CompactSize(filterData.size());
            response.write(reinterpret_cast<const char*>(filterData.data()), filterData.size());

            m_connman->SendMessage(peerId, std::string(net::msg::CFILTER),
                std::vector<uint8_t>(response.data(), response.data() + response.size()));
        }

        return true;

    } catch (const std::exception& e) {
        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessGetCFiltersMessage",
            "REJECTED: Peer " + std::to_string(peerId) + " malformed GETCFILTERS: " + std::string(e.what()));
        Misbehaving(peerId, 10);
        return false;
    }
}

bool NetProcessing::ProcessCFilterMessage(uint64_t peerId, const std::vector<uint8_t>& payload) {
    // As a full node, we don't request or process CFILTER messages
    // Receiving unsolicited filters is suspicious
    logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessCFilterMessage",
        "Ignoring unsolicited CFILTER from peer " + std::to_string(peerId));
    Misbehaving(peerId, 1);
    return true;
}

bool NetProcessing::ProcessGetCFHeadersMessage(uint64_t peerId, const std::vector<uint8_t>& payload) {
    // Check if block filter index is enabled
    if (!blockfilter::IsBlockFilterIndexEnabled()) {
        Misbehaving(peerId, 1);
        return true;
    }

    logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessGetCFHeadersMessage",
        "Processing GETCFHEADERS from peer " + std::to_string(peerId));

    try {
        DataStream ss(payload);

        // Parse: filter_type (1) + start_height (4) + stop_hash (32)
        uint8_t filterType;
        uint32_t startHeight;
        uint256 stopHash;

        ss >> filterType >> startHeight >> stopHash;

        // Only support basic filter type
        if (filterType != static_cast<uint8_t>(blockfilter::FilterType::BASIC)) {
            Misbehaving(peerId, 10);
            return false;
        }

        // Lookup stop block height
        int32_t stopHeight = -1;
        if (m_chainState) {
            auto* pindex = m_chainState->GetBlockIndex(stopHash);
            if (pindex) {
                stopHeight = pindex->nHeight;
            }
        }

        if (stopHeight < 0 || static_cast<uint32_t>(stopHeight) < startHeight) {
            Misbehaving(peerId, 10);
            return false;
        }

        // Limit number of headers per request
        uint32_t count = stopHeight - startHeight + 1;
        if (count > MAX_GETCFHEADERS_SIZE) {
            Misbehaving(peerId, 10);
            return false;
        }

        auto& filterIndex = blockfilter::GetBasicBlockFilterIndex();

        // Get previous filter header (at startHeight - 1)
        uint256 prevHeader;
        if (startHeight > 0) {
            prevHeader = filterIndex.GetFilterHeader(static_cast<int32_t>(startHeight) - 1);
        }
        // prevHeader is all zeros for genesis block (no previous header)

        // Get filter hashes
        auto headers = filterIndex.GetFilterHeaders(static_cast<int32_t>(startHeight), stopHeight);

        // Build CFHEADERS response: filter_type (1) + stop_hash (32) + prev_header (32) + filter_hashes (var)
        DataStream response;
        response << filterType;
        response << stopHash;
        response << prevHeader;
        response << CompactSize(headers.size());

        for (const auto& [filterHash, filterHeader] : headers) {
            response << filterHash;
        }

        m_connman->SendMessage(peerId, std::string(net::msg::CFHEADERS),
            std::vector<uint8_t>(response.data(), response.data() + response.size()));

        return true;

    } catch (const std::exception& e) {
        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessGetCFHeadersMessage",
            "REJECTED: Peer " + std::to_string(peerId) + " malformed GETCFHEADERS: " + std::string(e.what()));
        Misbehaving(peerId, 10);
        return false;
    }
}

bool NetProcessing::ProcessCFHeadersMessage(uint64_t peerId, const std::vector<uint8_t>& payload) {
    // As a full node, we don't request or process CFHEADERS messages
    logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessCFHeadersMessage",
        "Ignoring unsolicited CFHEADERS from peer " + std::to_string(peerId));
    Misbehaving(peerId, 1);
    return true;
}

bool NetProcessing::ProcessGetCFCheckptMessage(uint64_t peerId, const std::vector<uint8_t>& payload) {
    // Check if block filter index is enabled
    if (!blockfilter::IsBlockFilterIndexEnabled()) {
        Misbehaving(peerId, 1);
        return true;
    }

    logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessGetCFCheckptMessage",
        "Processing GETCFCHECKPT from peer " + std::to_string(peerId));

    try {
        DataStream ss(payload);

        // Parse: filter_type (1) + stop_hash (32)
        uint8_t filterType;
        uint256 stopHash;

        ss >> filterType >> stopHash;

        // Only support basic filter type
        if (filterType != static_cast<uint8_t>(blockfilter::FilterType::BASIC)) {
            Misbehaving(peerId, 10);
            return false;
        }

        // Lookup stop block height
        int32_t stopHeight = -1;
        if (m_chainState) {
            auto* pindex = m_chainState->GetBlockIndex(stopHash);
            if (pindex) {
                stopHeight = pindex->nHeight;
            }
        }

        if (stopHeight < 0) {
            Misbehaving(peerId, 10);
            return false;
        }

        auto& filterIndex = blockfilter::GetBasicBlockFilterIndex();

        // Build checkpoint headers (every CFCHECKPT_INTERVAL blocks)
        std::vector<uint256> checkpoints;
        for (int32_t height = CFCHECKPT_INTERVAL;
             height <= stopHeight;
             height += static_cast<int32_t>(CFCHECKPT_INTERVAL)) {
            uint256 header = filterIndex.GetFilterHeader(height);
            if (!header.IsNull()) {
                checkpoints.push_back(header);
            }
        }

        // Build CFCHECKPT response: filter_type (1) + stop_hash (32) + filter_headers (var)
        DataStream response;
        response << filterType;
        response << stopHash;
        response << CompactSize(checkpoints.size());

        for (const auto& header : checkpoints) {
            response << header;
        }

        m_connman->SendMessage(peerId, std::string(net::msg::CFCHECKPT),
            std::vector<uint8_t>(response.data(), response.data() + response.size()));

        return true;

    } catch (const std::exception& e) {
        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessGetCFCheckptMessage",
            "REJECTED: Peer " + std::to_string(peerId) + " malformed GETCFCHECKPT: " + std::string(e.what()));
        Misbehaving(peerId, 10);
        return false;
    }
}

bool NetProcessing::ProcessCFCheckptMessage(uint64_t peerId, const std::vector<uint8_t>& payload) {
    // As a full node, we don't request or process CFCHECKPT messages
    logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessCFCheckptMessage",
        "Ignoring unsolicited CFCHECKPT from peer " + std::to_string(peerId));
    Misbehaving(peerId, 1);
    return true;
}

// ============================================================================
// Other Message Handlers
// ============================================================================

bool NetProcessing::ProcessNotFoundMessage(uint64_t peerId, const std::vector<uint8_t>& payload) {
    logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessNotFoundMessage",
        "Processing NOTFOUND from peer " + std::to_string(peerId));

    try {
        // Parse inventory vector
        DataStream ss(payload);
        CompactSize countSize;
        ::Unserialize(ss, countSize);
        uint64_t count = countSize.n;

        if (count > MAX_INV_ITEMS) {
            logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessNotFoundMessage",
                "REJECTED: Peer " + std::to_string(peerId) + " NOTFOUND count " + std::to_string(count) +
                " exceeds MAX_INV_ITEMS");
            Misbehaving(peerId, 20);
            return false;
        }

        size_t txNotFound = 0, blockNotFound = 0;

        for (uint64_t i = 0; i < count; ++i) {
            net::CInv inv;
            ::Unserialize(ss, inv);

            // Mark the item as no longer requested from this peer
            std::lock_guard<std::mutex> lock(m_peersMutex);
            auto it = m_peers.find(peerId);
            if (it != m_peers.end()) {
                if (inv.type == net::InvType::MSG_TX) {
                    it->second.requestedTxs.erase(inv.hash);
                    txNotFound++;
                } else if (inv.type == net::InvType::MSG_BLOCK) {
                    it->second.requestedBlocks.erase(inv.hash);
                    blockNotFound++;
                }
            }
        }

        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessNotFoundMessage",
            "Peer " + std::to_string(peerId) + " reported NOTFOUND: txs=" + std::to_string(txNotFound) +
            " blocks=" + std::to_string(blockNotFound));

        return true;
    } catch (const std::exception& e) {
        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessNotFoundMessage",
            "REJECTED: Peer " + std::to_string(peerId) + " malformed NOTFOUND: " + std::string(e.what()));
        Misbehaving(peerId, 10);  // Malformed NOTFOUND message
        return false;
    }
}

bool NetProcessing::ProcessRejectMessage(uint64_t peerId, const std::vector<uint8_t>& payload) {
    // Reject message is deprecated (BIP61) but we still handle it for debugging
    DataStream ss(payload);
    net::RejectMsg msg;
    try {
        ::Unserialize(ss, msg);
    } catch (const std::exception& e) {
        logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessRejectMessage",
            "Peer " + std::to_string(peerId) + " malformed REJECT message: " + std::string(e.what()));
        // Malformed reject message - just ignore
        return true;
    }

    // Log the rejection for debugging purposes
    logging::GetLogger().Debug(logging::Category::NET, "netprocessing.cpp:ProcessRejectMessage",
        "REJECT from peer " + std::to_string(peerId) + ": message=" + msg.message +
        " code=" + std::to_string(static_cast<int>(msg.code)) + " reason=" + msg.reason +
        " data=" + (msg.data.IsNull() ? "null" : msg.data.ToString().substr(0, 16) + "..."));

    return true;
}

// ============================================================================
// Message Sending - SPV/Bloom
// ============================================================================

void NetProcessing::SendMerkleBlock(uint64_t peerId, const net::CMerkleBlock& merkleBlock) {
    if (!m_connman) return;

    DataStream ss;
    ::Serialize(ss, merkleBlock);

    std::vector<uint8_t> payload(ss.begin(), ss.end());
    m_connman->SendMessage(peerId, std::string(net::msg::MERKLEBLOCK), payload);
}

void NetProcessing::SendNotFound(uint64_t peerId, const std::vector<net::CInv>& inv) {
    if (!m_connman || inv.empty()) return;

    DataStream ss;
    CompactSize(inv.size()).Serialize(ss);
    for (const auto& item : inv) {
        ::Serialize(ss, item);
    }

    std::vector<uint8_t> payload(ss.begin(), ss.end());
    m_connman->SendMessage(peerId, std::string(net::msg::NOTFOUND), payload);
}

// ============================================================================
// Message Sending - Fee Filter
// ============================================================================

void NetProcessing::SendFeeFilter(uint64_t peerId, int64_t minFeeRate) {
    if (!m_connman) return;

    std::vector<uint8_t> payload(8);
    std::memcpy(payload.data(), &minFeeRate, 8);

    m_connman->SendMessage(peerId, std::string(net::msg::FEEFILTER), payload);
}

// ============================================================================
// Message Sending - Reject (deprecated but useful for debugging)
// ============================================================================

void NetProcessing::SendReject(uint64_t peerId, const std::string& message,
                                net::RejectCode code, const std::string& reason,
                                const uint256& data) {
    if (!m_connman) return;

    net::RejectMsg msg(message, code, reason, data);

    DataStream ss;
    ::Serialize(ss, msg);

    std::vector<uint8_t> payload(ss.begin(), ss.end());
    m_connman->SendMessage(peerId, std::string(net::msg::REJECT), payload);
}

// ============================================================================
// Relay Filtering Helpers
// ============================================================================

bool NetProcessing::PassesBloomFilter(uint64_t peerId, const CTransaction& tx) const {
    // SECURITY: Copy filter state under lock, then check outside lock
    // This prevents holding m_peersMutex during potentially expensive bloom filter
    // operations and maintains consistent lock ordering (peersMutex should not be
    // held when calling into other subsystems).
    bool fRelayTxes = true;
    std::unique_ptr<net::CBloomFilter> filterCopy;

    {
        std::lock_guard<std::mutex> lock(m_peersMutex);
        auto it = m_peers.find(peerId);
        if (it == m_peers.end()) {
            return false;
        }

        fRelayTxes = it->second.fRelayTxes;

        // If no bloom filter, relay to all (unless fRelayTxes is false)
        if (!it->second.bloomFilter) {
            return fRelayTxes;
        }

        // Copy the bloom filter for checking outside the lock
        filterCopy = std::make_unique<net::CBloomFilter>(*it->second.bloomFilter);
    }

    // Check if transaction matches the peer's bloom filter (outside lock)
    // Using IsRelevant() which is const-correct and doesn't modify the filter
    return filterCopy->IsRelevant(tx);
}

bool NetProcessing::PassesFeeFilter(uint64_t peerId, const CTransaction& tx) const {
    // SECURITY: Read peer state under lock, then query mempool outside lock.
    // This maintains consistent lock ordering: never hold m_peersMutex while
    // calling into other subsystems that may have their own locks.
    int64_t minFeeFilter = 0;

    {
        std::lock_guard<std::mutex> lock(m_peersMutex);
        auto it = m_peers.find(peerId);
        if (it == m_peers.end()) {
            return false;
        }

        minFeeFilter = it->second.minFeeFilter;
    }

    // No fee filter means accept all
    if (minFeeFilter == 0) {
        return true;
    }

    // Look up fee from mempool (outside peer lock)
    if (!m_mempool) {
        return true;  // No mempool, can't determine fee
    }

    const mempool::MempoolEntry* entry = m_mempool->GetEntry(tx.GetHash());
    if (!entry) {
        return true;  // Not in mempool, can't determine fee
    }

    // Calculate fee rate in sat/KB
    // GetFeeRate() returns sat/byte, convert to sat/KB
    double feeRateSatPerKB = entry->GetFeeRate() * 1000.0;

    // Compare against peer's minimum fee filter
    return feeRateSatPerKB >= static_cast<double>(minFeeFilter);
}

// ============================================================================
// Transaction Relay Tracking (for graceful shutdown)
// ============================================================================

size_t NetProcessing::GetTxRelayCount(const uint256& txid) const {
    std::lock_guard<std::mutex> lock(m_txRelayMutex);
    auto it = m_txRelayedTo.find(txid);
    if (it == m_txRelayedTo.end()) {
        return 0;
    }
    return it->second.size();
}

bool NetProcessing::IsTxSufficientlyRelayed(const uint256& txid) const {
    return GetTxRelayCount(txid) >= MIN_TX_RELAY_PEERS;
}

std::vector<uint256> NetProcessing::GetUnderRelayedTxs() const {
    std::vector<uint256> underRelayed;

    if (!m_mempool) {
        return underRelayed;
    }

    // Get all mempool transaction IDs
    auto mempoolTxs = m_mempool->GetAllTxIds();

    std::lock_guard<std::mutex> lock(m_txRelayMutex);
    for (const auto& txid : mempoolTxs) {
        auto it = m_txRelayedTo.find(txid);
        size_t relayCount = (it != m_txRelayedTo.end()) ? it->second.size() : 0;
        if (relayCount < MIN_TX_RELAY_PEERS) {
            underRelayed.push_back(txid);
        }
    }

    return underRelayed;
}

size_t NetProcessing::EnsureMempoolRelayed(std::chrono::milliseconds timeout) {
    if (!m_mempool || !m_connman) {
        return 0;
    }

    auto startTime = std::chrono::steady_clock::now();
    size_t failedToRelay = 0;
    size_t totalUnderRelayed = 0;

    logging::GetLogger().Info(logging::Category::NET, "netprocessing.cpp:EnsureMempoolRelayed",
        "Ensuring mempool transactions are relayed to at least " +
        std::to_string(MIN_TX_RELAY_PEERS) + " peers before shutdown");

    while (true) {
        // Get under-relayed transactions
        auto underRelayed = GetUnderRelayedTxs();

        if (underRelayed.empty()) {
            logging::GetLogger().Info(logging::Category::NET, "netprocessing.cpp:EnsureMempoolRelayed",
                "All mempool transactions sufficiently relayed");
            break;
        }

        if (totalUnderRelayed == 0) {
            totalUnderRelayed = underRelayed.size();
        }

        // Check timeout
        auto elapsed = std::chrono::steady_clock::now() - startTime;
        if (elapsed >= timeout) {
            failedToRelay = underRelayed.size();
            logging::GetLogger().Warning(logging::Category::NET, "netprocessing.cpp:EnsureMempoolRelayed",
                "Timeout reached with " + std::to_string(failedToRelay) +
                " transactions still under-relayed");
            break;
        }

        // Queue under-relayed transactions for relay
        for (const auto& txid : underRelayed) {
            RelayTransaction(txid, 0);
        }

        // Trigger message sending
        SendMessages();

        // Brief sleep to allow network I/O
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    if (totalUnderRelayed > 0) {
        logging::GetLogger().Info(logging::Category::NET, "netprocessing.cpp:EnsureMempoolRelayed",
            "Relay check complete: " + std::to_string(totalUnderRelayed - failedToRelay) +
            "/" + std::to_string(totalUnderRelayed) + " transactions successfully relayed");
    }

    return failedToRelay;
}

void NetProcessing::ClearTxRelayTracking(const uint256& txid) {
    std::lock_guard<std::mutex> lock(m_txRelayMutex);
    m_txRelayedTo.erase(txid);
}

} // namespace node
