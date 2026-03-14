// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <node/netprocessing.h>
#include <consensus/amount.h>
#include <consensus/validation.h>
#include <script/script.h>
#include <util/serialize.h>

#include <cstring>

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
    // Use a reasonable default based on pow limit (require ~1000 blocks of minimum work)
    uint256 minPresyncWork;
    minPresyncWork.SetHex("0000000000000000000000000000000000000000000000000000000000001000");

    uint256 genesisHash = m_params->hashGenesisBlock;
    m_headersPresync.Initialize(minPresyncWork, genesisHash);

    // If chain already has significant work, skip presync
    if (m_chainState->ActiveHeight() > 1000) {
        m_presyncComplete = true;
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
    if (!m_initialized) {
        return false;
    }

    // Route to appropriate handler
    if (command == net::msg::VERSION) {
        return ProcessVersionMessage(peerId, payload);
    } else if (command == net::msg::VERACK) {
        return ProcessVerackMessage(peerId);
    } else if (command == net::msg::INV) {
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
    } else if (command == net::msg::ADDR || command == net::msg::ADDRV2) {
        return ProcessAddrMessage(peerId, payload);
    } else if (command == net::msg::MEMPOOL) {
        return ProcessMemPoolMessage(peerId);
    } else if (command == net::msg::SENDHEADERS) {
        return ProcessSendHeadersMessage(peerId);
    } else if (command == net::msg::SENDCMPCT) {
        return ProcessSendCmpctMessage(peerId, payload);
    } else if (command == net::msg::CMPCTBLOCK) {
        return ProcessCmpctBlockMessage(peerId, payload);
    } else if (command == net::msg::GETBLOCKTXN) {
        return ProcessGetBlockTxnMessage(peerId, payload);
    } else if (command == net::msg::BLOCKTXN) {
        return ProcessBlockTxnMessage(peerId, payload);
    }

    return true;
}

void NetProcessing::SendMessages() {
    std::set<uint256> txsToRelay;
    std::set<uint256> blocksToRelay;

    {
        std::lock_guard<std::mutex> lock(m_relayMutex);
        txsToRelay = std::move(m_txsToRelay);
        blocksToRelay = std::move(m_blocksToRelay);
        m_txsToRelay.clear();
        m_blocksToRelay.clear();
    }

    std::vector<net::CInv> txInv;
    for (const uint256& txid : txsToRelay) {
        txInv.emplace_back(net::InvType::MSG_TX, txid);
    }

    std::vector<net::CInv> blockInv;
    for (const uint256& hash : blocksToRelay) {
        blockInv.emplace_back(net::InvType::MSG_BLOCK, hash);
    }

    std::lock_guard<std::mutex> lock(m_peersMutex);
    for (auto& [peerId, state] : m_peers) {
        if (!txInv.empty()) {
            std::vector<net::CInv> toSend;
            for (const auto& inv : txInv) {
                // Skip if peer already knows this tx
                if (state.knownTxs.count(inv.hash) != 0) {
                    continue;
                }

                // Apply rate limiting (max 7 tx/sec per peer)
                if (!state.txRateLimiter.TryConsume()) {
                    // Rate limited - defer this tx to next SendMessages() call
                    std::lock_guard<std::mutex> relayLock(m_relayMutex);
                    m_txsToRelay.insert(inv.hash);
                    continue;
                }

                toSend.push_back(inv);
                state.knownTxs.insert(inv.hash);
            }
            if (!toSend.empty()) {
                SendInv(peerId, toSend);
            }
        }

        if (!blockInv.empty()) {
            if (state.fPreferHeaders) {
                std::vector<CBlockHeader> headers;
                for (const auto& inv : blockInv) {
                    if (state.knownBlocks.count(inv.hash) == 0) {
                        auto* pindex = m_chainState->GetBlockIndex(inv.hash);
                        if (pindex) {
                            headers.push_back(pindex->GetBlockHeader());
                            state.knownBlocks.insert(inv.hash);
                        }
                    }
                }
                if (!headers.empty()) {
                    SendHeaders(peerId, headers);
                }
            } else {
                std::vector<net::CInv> toSend;
                for (const auto& inv : blockInv) {
                    if (state.knownBlocks.count(inv.hash) == 0) {
                        toSend.push_back(inv);
                        state.knownBlocks.insert(inv.hash);
                    }
                }
                if (!toSend.empty()) {
                    SendInv(peerId, toSend);
                }
            }
        }
    }
}

void NetProcessing::InitializePeer(uint64_t peerId, int height, const uint256& bestBlock) {
    std::lock_guard<std::mutex> lock(m_peersMutex);

    PeerState state;
    state.peerId = peerId;
    state.startingHeight = height;
    state.bestKnownBlock = bestBlock;
    state.lastRecv = std::chrono::steady_clock::now();
    state.lastSend = state.lastRecv;

    m_peers[peerId] = state;

    if (m_syncManager) {
        m_syncManager->RegisterPeer(peerId, height, bestBlock);
    }
}

void NetProcessing::FinalizeNode(uint64_t peerId) {
    std::lock_guard<std::mutex> lock(m_peersMutex);
    m_peers.erase(peerId);

    if (m_syncManager) {
        m_syncManager->UnregisterPeer(peerId);
    }

    // Clean up block orphans from this peer
    m_blockOrphans.RemoveOrphansForPeer(peerId);
}

void NetProcessing::RelayTransaction(const uint256& txid, uint64_t excludePeer) {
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
    std::lock_guard<std::mutex> lock(m_relayMutex);
    m_blocksToRelay.insert(blockHash);
}

bool NetProcessing::ShouldRequestHeaders(uint64_t peerId) const {
    std::lock_guard<std::mutex> lock(m_peersMutex);
    auto it = m_peers.find(peerId);
    if (it == m_peers.end()) return false;
    return !it->second.fSyncHeaders;
}

bool NetProcessing::Misbehaving(uint64_t peerId, int howmuch) {
    std::lock_guard<std::mutex> lock(m_peersMutex);

    auto it = m_peers.find(peerId);
    if (it == m_peers.end()) return false;

    it->second.nMisbehavior += howmuch;

    if (it->second.nMisbehavior >= MISBEHAVIOR_THRESHOLD) {
        return true;
    }

    return false;
}

// ============================================================================
// Message Handlers
// ============================================================================

bool NetProcessing::ProcessVersionMessage(uint64_t peerId, const std::vector<uint8_t>& payload) {
    SendVerack(peerId);
    return true;
}

bool NetProcessing::ProcessVerackMessage(uint64_t peerId) {
    if (ShouldRequestHeaders(peerId)) {
        auto locator = m_chainState->ActiveChain().GetLocator();
        SendGetHeaders(peerId, locator, uint256());
    }
    return true;
}

bool NetProcessing::ProcessInvMessage(uint64_t peerId, const std::vector<uint8_t>& payload) {
    DataStream ss(payload);
    std::vector<net::CInv> inv;

    CompactSize cs;
    ::Unserialize(ss, cs);
    uint64_t count = cs.n;

    if (count > MAX_INV_ITEMS) {
        Misbehaving(peerId, 20);
        return false;
    }

    inv.resize(count);
    for (uint64_t i = 0; i < count; i++) {
        ::Unserialize(ss, inv[i]);
    }

    std::vector<net::CInv> getData;
    for (const auto& item : inv) {
        if (item.type == net::InvType::MSG_TX) {
            if (!AlreadyHaveTx(item.hash)) {
                getData.push_back(item);
            }
        } else if (item.type == net::InvType::MSG_BLOCK) {
            if (!AlreadyHaveBlock(item.hash)) {
                getData.push_back(item);
            }
        }
    }

    if (!getData.empty()) {
        SendGetData(peerId, getData);
    }

    return true;
}

bool NetProcessing::ProcessGetDataMessage(uint64_t peerId, const std::vector<uint8_t>& payload) {
    DataStream ss(payload);
    std::vector<net::CInv> inv;

    CompactSize cs;
    ::Unserialize(ss, cs);
    uint64_t count = cs.n;

    if (count > MAX_INV_ITEMS) {
        Misbehaving(peerId, 20);
        return false;
    }

    inv.resize(count);
    for (uint64_t i = 0; i < count; i++) {
        ::Unserialize(ss, inv[i]);
    }

    for (const auto& item : inv) {
        if (item.type == net::InvType::MSG_TX) {
            auto tx = m_mempool->Get(item.hash);
            if (tx) {
                SendTx(peerId, *tx);
            }
        } else if (item.type == net::InvType::MSG_BLOCK) {
            auto* pindex = m_chainState->GetBlockIndex(item.hash);
            if (pindex && pindex->HasData()) {
                CBlock block;
                if (m_chainState->GetBlockStore().ReadBlock(pindex->location, block)) {
                    SendBlock(peerId, block);
                }
            }
        }
    }

    return true;
}

bool NetProcessing::ProcessGetBlocksMessage(uint64_t peerId, const std::vector<uint8_t>& payload) {
    DataStream ss(payload);

    int32_t version;
    ::Unserialize(ss, version);

    std::vector<uint256> locator;
    CompactSize cs;
    ::Unserialize(ss, cs);
    uint64_t count = cs.n;
    locator.resize(count);
    for (uint64_t i = 0; i < count; i++) {
        ::Unserialize(ss, locator[i]);
    }

    uint256 hashStop;
    ::Unserialize(ss, hashStop);

    storage::CBlockIndex* pindex = nullptr;
    for (const uint256& hash : locator) {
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
}

bool NetProcessing::ProcessGetHeadersMessage(uint64_t peerId, const std::vector<uint8_t>& payload) {
    DataStream ss(payload);

    int32_t version;
    ::Unserialize(ss, version);

    std::vector<uint256> locator;
    CompactSize cs;
    ::Unserialize(ss, cs);
    uint64_t count = cs.n;
    locator.resize(count);
    for (uint64_t i = 0; i < count; i++) {
        ::Unserialize(ss, locator[i]);
    }

    uint256 hashStop;
    ::Unserialize(ss, hashStop);

    storage::CBlockIndex* pindex = nullptr;
    for (const uint256& hash : locator) {
        pindex = m_chainState->GetBlockIndex(hash);
        if (pindex && m_chainState->ActiveChain().Contains(pindex)) {
            break;
        }
    }

    if (!pindex) {
        pindex = m_chainState->ActiveChain().Genesis();
    }

    std::vector<CBlockHeader> headers;
    pindex = m_chainState->ActiveChain()[pindex->nHeight + 1];

    while (pindex && headers.size() < MAX_HEADERS_RESULTS) {
        headers.push_back(pindex->GetBlockHeader());
        if (pindex->GetBlockHash() == hashStop) break;
        pindex = m_chainState->ActiveChain()[pindex->nHeight + 1];
    }

    SendHeaders(peerId, headers);
    return true;
}

bool NetProcessing::ProcessTxMessage(uint64_t peerId, const std::vector<uint8_t>& payload) {
    DataStream ss(payload);
    CMutableTransaction mtx;
    ::Unserialize(ss, mtx);

    CTransactionRef tx = MakeTransactionRef(mtx);
    uint256 txid = tx->GetHash();

    MarkTxAsReceived(peerId, txid);

    // Already have this transaction
    if (AlreadyHaveTx(txid)) {
        return true;
    }

    // Already in orphan pool
    if (IsOrphan(txid)) {
        return true;
    }

    // Check basic consensus rules
    TxValidationState state;
    if (!CheckTransaction(*tx, state)) {
        Misbehaving(peerId, 10);
        return false;
    }

    // Check standardness rules (policy)
    TxStandardnessResult stdReason;
    if (!IsStandardTx(*tx, stdReason)) {
        // Non-standard transactions are rejected but don't penalize peer heavily
        // (they might have different policy)
        Misbehaving(peerId, 1);
        return false;
    }

    // Try to add to mempool
    uint32_t height = m_chainState ? m_chainState->ActiveHeight() : 0;
    if (m_mempool->AddTx(tx, 0, height)) {
        // Successfully added - relay to other peers
        RelayTransaction(txid, peerId);

        // Check if any orphans can now be processed
        ProcessOrphanTx(txid);
    } else {
        // Failed to add - might be due to missing inputs (orphan)
        // Collect missing parent txids
        std::set<uint256> missingInputs;
        for (const auto& txin : tx->vin) {
            // Check if this input's parent is in mempool
            if (!m_mempool->Exists(txin.prevout.hash)) {
                missingInputs.insert(txin.prevout.hash);
            }
        }

        // If we have missing inputs, treat as orphan
        if (!missingInputs.empty()) {
            AddOrphanTx(tx, peerId, missingInputs);
        }
    }

    return true;
}

bool NetProcessing::ProcessBlockMessage(uint64_t peerId, const std::vector<uint8_t>& payload) {
    DataStream ss(payload);
    auto block = std::make_shared<CBlock>();
    ::Unserialize(ss, *block);

    uint256 hash = block->GetHash();

    MarkBlockAsReceived(peerId, hash);

    // Already have this block
    if (AlreadyHaveBlock(hash)) {
        return true;
    }

    // Basic validation
    BlockValidationState state;
    if (!CheckBlock(*block, state, *m_params)) {
        Misbehaving(peerId, 100);
        return false;
    }

    // Check if parent exists
    if (!m_chainState->HaveBlock(block->hashPrevBlock)) {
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
        m_chainState->ActivateBestChain();

        // Update stale tip detector
        if (pindex) {
            UpdateStaleTipDetector(pindex->nHeight, pindex->GetBlockTime());
        }

        if (m_syncManager) {
            m_syncManager->ProcessBlock(peerId, *block);
        }

        RelayBlock(hash);

        // Process any orphan blocks waiting for this block
        ProcessOrphanBlocks(hash);
    }

    return true;
}

bool NetProcessing::ProcessHeadersMessage(uint64_t peerId, const std::vector<uint8_t>& payload) {
    DataStream ss(payload);

    CompactSize cs;
    ::Unserialize(ss, cs);
    uint64_t count = cs.n;

    if (count > MAX_HEADERS_RESULTS) {
        Misbehaving(peerId, 20);
        return false;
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

    // Update best peer height for stale tip detection
    if (!headers.empty()) {
        // Estimate peer height from header count
        int peerHeight = m_chainState->ActiveHeight() + static_cast<int>(headers.size());
        blocksync::GetStaleTipDetector().UpdateBestPeerHeight(peerHeight);
    }

    if (m_syncManager) {
        m_syncManager->ProcessHeaders(peerId, headers);
    }

    if (headers.size() == MAX_HEADERS_RESULTS) {
        auto locator = m_chainState->ActiveChain().GetLocator();
        SendGetHeaders(peerId, locator, uint256());
    }

    return true;
}

bool NetProcessing::ProcessPingMessage(uint64_t peerId, const std::vector<uint8_t>& payload) {
    if (payload.size() >= 8) {
        uint64_t nonce;
        std::memcpy(&nonce, payload.data(), 8);
        SendPong(peerId, nonce);
    }
    return true;
}

bool NetProcessing::ProcessPongMessage(uint64_t peerId, const std::vector<uint8_t>& payload) {
    auto now = std::chrono::steady_clock::now();

    std::lock_guard<std::mutex> lock(m_peersMutex);
    auto it = m_peers.find(peerId);
    if (it != m_peers.end()) {
        auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(
            now - it->second.lastPing);
        it->second.nPingUsecTime = elapsed.count();
    }

    return true;
}

bool NetProcessing::ProcessGetAddrMessage(uint64_t peerId) {
    return true;
}

bool NetProcessing::ProcessAddrMessage(uint64_t peerId, const std::vector<uint8_t>& payload) {
    return true;
}

bool NetProcessing::ProcessMemPoolMessage(uint64_t peerId) {
    std::vector<net::CInv> inv;

    // Note: MempoolStats doesn't provide tx list, so we'd need to
    // iterate - for now, leave empty
    // TODO: Add method to get transaction IDs from mempool

    if (!inv.empty()) {
        SendInv(peerId, inv);
    }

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

// ============================================================================
// Message Sending (Stubs - implement with actual network sending)
// ============================================================================

void NetProcessing::SendVersion(uint64_t peerId) { }
void NetProcessing::SendVerack(uint64_t peerId) { }
void NetProcessing::SendInv(uint64_t peerId, const std::vector<net::CInv>& inv) { }
void NetProcessing::SendGetData(uint64_t peerId, const std::vector<net::CInv>& inv) { }
void NetProcessing::SendGetHeaders(uint64_t peerId, const std::vector<uint256>& locator,
                                    const uint256& stop) { }
void NetProcessing::SendHeaders(uint64_t peerId, const std::vector<CBlockHeader>& headers) { }
void NetProcessing::SendBlock(uint64_t peerId, const CBlock& block) { }
void NetProcessing::SendTx(uint64_t peerId, const CTransaction& tx) { }

void NetProcessing::SendPing(uint64_t peerId) {
    std::lock_guard<std::mutex> lock(m_peersMutex);
    auto it = m_peers.find(peerId);
    if (it != m_peers.end()) {
        it->second.lastPing = std::chrono::steady_clock::now();
    }
}

void NetProcessing::SendPong(uint64_t peerId, uint64_t nonce) { }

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
        it->second.knownBlocks.insert(hash);
    }
}

void NetProcessing::MarkTxAsReceived(uint64_t peerId, const uint256& hash) {
    std::lock_guard<std::mutex> lock(m_peersMutex);
    auto it = m_peers.find(peerId);
    if (it != m_peers.end()) {
        it->second.requestedTxs.erase(hash);
        it->second.knownTxs.insert(hash);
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

bool NetProcessing::IsStandardTx(const CTransaction& tx, TxStandardnessResult& reason) {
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
            if (txout.scriptPubKey.size() > MAX_OP_RETURN_SIZE + 1) {  // +1 for OP_RETURN itself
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
        // Evict oldest orphan
        ExpireOrphans();
        if (m_orphanTxs.size() >= MAX_ORPHAN_TXS) {
            return false;
        }
    }

    // Add orphan entry
    OrphanTxEntry entry;
    entry.tx = tx;
    entry.fromPeer = fromPeer;
    entry.timeReceived = std::chrono::steady_clock::now();
    entry.missingInputs = missingInputs;

    m_orphanTxs[txid] = std::move(entry);

    // Index by parent txid for quick lookup
    for (const uint256& parentTxid : missingInputs) {
        m_orphansByParent[parentTxid].insert(txid);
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
    std::vector<CTransactionRef> orphansToProcess;
    std::vector<uint64_t> fromPeers;

    {
        std::lock_guard<std::mutex> lock(m_orphanMutex);

        auto it = m_orphansByParent.find(parentTxid);
        if (it == m_orphansByParent.end()) {
            return;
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
        const CTransactionRef& tx = orphansToProcess[i];
        uint64_t fromPeer = fromPeers[i];
        uint256 txid = tx->GetHash();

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
                // Recursively check if this tx resolves other orphans
                ProcessOrphanTx(txid);
            }
        } else {
            // Still missing inputs, re-add to orphan pool
            AddOrphanTx(tx, fromPeer, stillMissing);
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
    if (payload.size() < 9) {
        Misbehaving(peerId, 10);
        return false;
    }

    // Parse: bool announce, uint64_t version
    bool highBandwidth = payload[0] != 0;
    uint64_t version;
    std::memcpy(&version, payload.data() + 1, 8);

    // We only support version 1
    if (version != 1) {
        return true;  // Ignore unsupported versions
    }

    std::lock_guard<std::mutex> lock(m_peersMutex);
    auto it = m_peers.find(peerId);
    if (it != m_peers.end()) {
        it->second.fSupportsCompactBlocks = true;
        it->second.fHighBandwidthMode = highBandwidth;
        it->second.nCmpctBlockVersion = version;
    }

    return true;
}

bool NetProcessing::ProcessCmpctBlockMessage(uint64_t peerId, const std::vector<uint8_t>& payload) {
    DataStream ss(payload);
    blocksync::CompactBlock cmpct;
    ::Unserialize(ss, cmpct);

    uint256 hash = cmpct.GetHash();

    // Already have this block
    if (AlreadyHaveBlock(hash)) {
        return true;
    }

    // Validate compact block structure
    if (!cmpct.IsValid()) {
        Misbehaving(peerId, 100);
        return false;
    }

    // Check if parent exists
    if (!m_chainState->HaveBlock(cmpct.header.hashPrevBlock)) {
        // Parent not found - cannot process compact block
        // Request full block instead
        std::vector<net::CInv> inv;
        inv.emplace_back(net::InvType::MSG_BLOCK, hash);
        SendGetData(peerId, inv);
        return true;
    }

    // Try to reconstruct the block
    if (TryReconstructBlock(cmpct, peerId)) {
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
            SendGetBlockTxn(peerId, req);
        }
    }

    return true;
}

bool NetProcessing::ProcessGetBlockTxnMessage(uint64_t peerId, const std::vector<uint8_t>& payload) {
    DataStream ss(payload);
    blocksync::BlockTransactionsRequest req;
    ::Unserialize(ss, req);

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
    blocksync::BlockTransactions txs;
    txs.blockHash = req.blockHash;
    txs.txs.reserve(req.indexes.size());

    for (uint16_t idx : req.indexes) {
        if (idx >= block.vtx.size()) {
            Misbehaving(peerId, 10);
            return false;
        }
        txs.txs.push_back(block.vtx[idx]);
    }

    SendBlockTxn(peerId, txs);
    return true;
}

bool NetProcessing::ProcessBlockTxnMessage(uint64_t peerId, const std::vector<uint8_t>& payload) {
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

                if (pindex) {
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
}

// ============================================================================
// Compact Block Sending
// ============================================================================

void NetProcessing::SendSendCmpct(uint64_t peerId, bool highBandwidth, uint64_t version) {
    // Stub - implement with actual network sending
}

void NetProcessing::SendCmpctBlock(uint64_t peerId, const CBlock& block) {
    // Stub - implement with actual network sending
}

void NetProcessing::SendGetBlockTxn(uint64_t peerId, const blocksync::BlockTransactionsRequest& req) {
    // Stub - implement with actual network sending
}

void NetProcessing::SendBlockTxn(uint64_t peerId, const blocksync::BlockTransactions& txs) {
    // Stub - implement with actual network sending
}

// ============================================================================
// Block Orphan Handling
// ============================================================================

void NetProcessing::ProcessOrphanBlocks(const uint256& parentHash) {
    // Get orphans waiting for this block
    auto orphans = m_blockOrphans.GetOrphansForParent(parentHash);
    if (orphans.empty()) {
        return;
    }

    // Process each orphan
    for (const auto& orphan : orphans) {
        uint256 hash = orphan.block.GetHash();

        // Remove from orphan pool first
        m_blockOrphans.RemoveOrphan(hash);

        // Validate and accept
        BlockValidationState state;
        if (!CheckBlock(orphan.block, state, *m_params)) {
            Misbehaving(orphan.fromPeer, 100);
            continue;
        }

        auto blockPtr = std::make_shared<CBlock>(orphan.block);
        storage::CBlockIndex* pindex = nullptr;
        if (m_chainState->AcceptBlock(blockPtr, &pindex)) {
            m_chainState->ActivateBestChain();

            if (pindex) {
                UpdateStaleTipDetector(pindex->nHeight, pindex->GetBlockTime());
            }

            if (m_syncManager) {
                m_syncManager->ProcessBlock(orphan.fromPeer, orphan.block);
            }

            RelayBlock(hash);

            // Recursively process orphans waiting for this block
            ProcessOrphanBlocks(hash);
        }
    }
}

void NetProcessing::UpdateStaleTipDetector(int height, int64_t timestamp) {
    blocksync::GetStaleTipDetector().UpdateTip(height, timestamp);
}

void NetProcessing::CheckStaleTip() {
    auto& detector = blocksync::GetStaleTipDetector();
    blocksync::StaleTipReason reason = detector.CheckStaleTip();

    if (reason != blocksync::StaleTipReason::NOT_STALE) {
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

    // Limit pending reconstructions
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

                if (pindex) {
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

    return false;
}

void NetProcessing::CleanupCompactBlockState(const uint256& blockHash) {
    std::lock_guard<std::mutex> lock(m_cmpctMutex);
    m_cmpctReconstruction.erase(blockHash);
}

} // namespace node
