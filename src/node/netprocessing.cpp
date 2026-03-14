// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <node/netprocessing.h>
#include <consensus/validation.h>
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
    m_initialized = true;
    return true;
}

void NetProcessing::Shutdown() {
    std::lock_guard<std::mutex> lock(m_peersMutex);
    m_peers.clear();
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
                if (state.knownTxs.count(inv.hash) == 0) {
                    toSend.push_back(inv);
                    state.knownTxs.insert(inv.hash);
                }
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
}

void NetProcessing::RelayTransaction(const uint256& txid) {
    std::lock_guard<std::mutex> lock(m_relayMutex);
    m_txsToRelay.insert(txid);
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

    if (AlreadyHaveTx(txid)) {
        return true;
    }

    TxValidationState state;
    if (!CheckTransaction(*tx, state)) {
        Misbehaving(peerId, 10);
        return false;
    }

    uint32_t height = m_chainState ? m_chainState->ActiveHeight() : 0;
    if (m_mempool->AddTx(tx, 0, height)) {
        RelayTransaction(txid);
    }

    return true;
}

bool NetProcessing::ProcessBlockMessage(uint64_t peerId, const std::vector<uint8_t>& payload) {
    DataStream ss(payload);
    auto block = std::make_shared<CBlock>();
    ::Unserialize(ss, *block);

    uint256 hash = block->GetHash();

    MarkBlockAsReceived(peerId, hash);

    BlockValidationState state;
    if (!CheckBlock(*block, state, *m_params)) {
        Misbehaving(peerId, 100);
        return false;
    }

    storage::CBlockIndex* pindex = nullptr;
    if (m_chainState->AcceptBlock(block, &pindex)) {
        m_chainState->ActivateBestChain();

        if (m_syncManager) {
            m_syncManager->ProcessBlock(peerId, *block);
        }

        RelayBlock(hash);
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

    for (const auto& header : headers) {
        m_chainState->AcceptBlockHeader(header);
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
    return false;
}

} // namespace node
