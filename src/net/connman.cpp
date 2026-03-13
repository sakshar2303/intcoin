// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <net/connman.h>

#include <algorithm>

namespace net {

ConnectionManager::ConnectionManager(const ConnmanOptions& options, BanMan* banman)
    : m_options{options}
    , m_banman{banman}
{
    // Get chain parameters
    m_chainParams = net::GetChainParams(options.chainType);

    // Set listen port
    m_listenPort = options.nListenPort > 0 ? options.nListenPort : m_chainParams.nDefaultPort;

    // Generate local nonce for self-connection detection
    m_localNonce = GetRandNonce();

    // Always create misbehavior tracker
    m_misbehaviorTracker = std::make_unique<MisbehaviorTracker>();
}

ConnectionManager::~ConnectionManager()
{
    Stop();
}

bool ConnectionManager::Start()
{
    if (m_running.load()) {
        return true;
    }

    m_startTime = GetTime();
    m_running.store(true);

    // Start listening (in a real implementation, this would create a socket)
    if (m_options.fListen) {
        m_listening.store(true);
    }

    return true;
}

void ConnectionManager::Stop()
{
    if (!m_running.load()) {
        return;
    }

    m_running.store(false);
    m_listening.store(false);

    // Disconnect all peers
    DisconnectAll();
}

PeerId ConnectionManager::Connect(const CService& addr)
{
    if (!m_running.load()) {
        return -1;
    }

    // Check if banned
    if (m_banman && m_banman->IsBanned(addr)) {
        return -1;
    }

    // Check if already connected
    if (m_peerManager.IsConnected(addr)) {
        return -1;
    }

    // Check connection limits
    if (m_peerManager.GetOutboundCount() >= static_cast<size_t>(m_options.nMaxOutbound)) {
        return -1;
    }

    // Create peer
    PeerId id = m_peerManager.GeneratePeerId();
    CAddress caddr(addr, NODE_NETWORK | NODE_PQ, GetTime());

    auto transport = CreateTransport(true /* initiator */);
    auto peer = std::make_unique<Peer>(id, caddr, ConnectionDirection::OUTBOUND, std::move(transport));

    peer->SetState(PeerState::CONNECTING);

    // In a real implementation, we would initiate the TCP connection here
    // For now, simulate immediate connection
    peer->SetState(PeerState::CONNECTED);

    if (!m_peerManager.AddPeer(std::move(peer))) {
        return -1;
    }

    OnPeerConnected(id);
    return id;
}

void ConnectionManager::Disconnect(PeerId id, DisconnectReason reason)
{
    auto peer = m_peerManager.GetPeer(id);
    if (peer) {
        peer->RequestDisconnect(reason);
    }
}

void ConnectionManager::DisconnectAll()
{
    m_peerManager.DisconnectAll(DisconnectReason::REQUESTED);
    CleanupDisconnectedPeers();
}

Peer* ConnectionManager::GetPeer(PeerId id)
{
    return m_peerManager.GetPeer(id);
}

const Peer* ConnectionManager::GetPeer(PeerId id) const
{
    return m_peerManager.GetPeer(id);
}

std::vector<PeerId> ConnectionManager::GetPeerIds() const
{
    return m_peerManager.GetPeerIds();
}

size_t ConnectionManager::GetPeerCount() const
{
    return m_peerManager.GetPeerCount();
}

ConnmanStats ConnectionManager::GetStats() const
{
    ConnmanStats stats;
    stats.nPeers = m_peerManager.GetPeerCount();
    stats.nInbound = m_peerManager.GetInboundCount();
    stats.nOutbound = m_peerManager.GetOutboundCount();
    stats.nTotalBytesSent = m_totalBytesSent.load();
    stats.nTotalBytesRecv = m_totalBytesRecv.load();
    stats.nStartTime = m_startTime;
    return stats;
}

bool ConnectionManager::SendMessage(PeerId id, CNetMessage msg)
{
    auto peer = m_peerManager.GetPeer(id);
    if (!peer) {
        return false;
    }

    peer->QueueMessage(std::move(msg));
    return true;
}

void ConnectionManager::BroadcastMessage(const CNetMessage& msg,
                                          std::function<bool(const Peer&)> filter)
{
    m_peerManager.ForEachPeer([&](Peer& peer) {
        if (peer.IsReady()) {
            if (!filter || filter(peer)) {
                peer.QueueMessage(msg);
            }
        }
        return true;  // Continue iteration
    });
}

void ConnectionManager::SetConnectionCallback(ConnectionCallback callback)
{
    m_connectionCallback = std::move(callback);
}

void ConnectionManager::SetDisconnectionCallback(DisconnectionCallback callback)
{
    m_disconnectionCallback = std::move(callback);
}

void ConnectionManager::SetMessageCallback(MessageCallback callback)
{
    m_messageCallback = std::move(callback);
}

void ConnectionManager::ProcessIO()
{
    // Process messages for all peers
    auto peerIds = m_peerManager.GetPeerIds();

    for (PeerId id : peerIds) {
        ProcessPeerMessages(id);
    }

    // Clean up disconnected peers
    CleanupDisconnectedPeers();
}

size_t ConnectionManager::ProcessPeerMessages(PeerId id)
{
    auto peer = m_peerManager.GetPeer(id);
    if (!peer || !peer->IsConnected()) {
        return 0;
    }

    size_t messagesProcessed = 0;
    auto& transport = peer->GetTransport();

    // Process handshake if not ready
    if (!transport.IsReady()) {
        auto& recvBuffer = peer->GetRecvBuffer();

        size_t bytesConsumed;
        std::vector<uint8_t> response;

        auto result = transport.ProcessHandshake(
            crypto::ByteSpan{recvBuffer.data(), recvBuffer.size()},
            bytesConsumed,
            response);

        if (bytesConsumed > 0) {
            peer->ConsumeRecvData(bytesConsumed);
        }

        if (!response.empty()) {
            // In a real implementation, send response over socket
            m_totalBytesSent.fetch_add(response.size());
        }

        if (result == TransportResult::SUCCESS && transport.IsReady()) {
            peer->SetState(PeerState::READY);
        } else if (result == TransportResult::HANDSHAKE_FAILED) {
            peer->RequestDisconnect(DisconnectReason::HANDSHAKE_FAILED);
        }

        return 0;
    }

    // Process received messages
    auto& recvBuffer = peer->GetRecvBuffer();

    while (!recvBuffer.empty()) {
        CNetMessage msg;
        size_t bytesConsumed;

        auto result = transport.DecryptMessage(
            crypto::ByteSpan{recvBuffer.data(), recvBuffer.size()},
            bytesConsumed,
            msg);

        if (result == TransportResult::NEED_MORE_DATA) {
            break;
        }

        if (result != TransportResult::SUCCESS) {
            peer->RequestDisconnect(DisconnectReason::PROTOCOL_ERROR);
            break;
        }

        peer->ConsumeRecvData(bytesConsumed);
        peer->UpdateLastRecv();

        // Invoke message callback
        if (m_messageCallback) {
            m_messageCallback(id, msg);
        }

        ++messagesProcessed;
    }

    // Process send queue
    while (peer->HasMessagesToSend()) {
        auto msgOpt = peer->GetNextMessage();
        if (!msgOpt) break;

        std::vector<uint8_t> data;
        auto result = transport.EncryptMessage(*msgOpt, data);

        if (result != TransportResult::SUCCESS) {
            peer->RequestDisconnect(DisconnectReason::PROTOCOL_ERROR);
            break;
        }

        // In a real implementation, send over socket
        peer->GetStats().nBytesSent += data.size();
        peer->GetStats().nMessagesSent++;
        peer->UpdateLastSend();

        m_totalBytesSent.fetch_add(data.size());
    }

    return messagesProcessed;
}

void ConnectionManager::AddAddressToTry(const CAddress& addr)
{
    if (!addr.IsValid() || !addr.IsRoutable()) {
        return;
    }

    std::lock_guard<std::mutex> lock(m_addrMutex);

    // Check if already in book
    for (const auto& existing : m_addressBook) {
        if (existing.ToString() == addr.ToString()) {
            return;
        }
    }

    m_addressBook.push_back(addr);
}

std::vector<CAddress> ConnectionManager::GetAddresses(size_t maxCount) const
{
    std::lock_guard<std::mutex> lock(m_addrMutex);

    if (m_addressBook.size() <= maxCount) {
        return m_addressBook;
    }

    std::vector<CAddress> result;
    result.reserve(maxCount);

    // Return random subset
    std::vector<size_t> indices(m_addressBook.size());
    for (size_t i = 0; i < indices.size(); ++i) {
        indices[i] = i;
    }

    // Simple shuffle using rand (in production, use better RNG)
    for (size_t i = indices.size() - 1; i > 0; --i) {
        size_t j = static_cast<size_t>(GetRandNonce() % (i + 1));
        std::swap(indices[i], indices[j]);
    }

    for (size_t i = 0; i < maxCount; ++i) {
        result.push_back(m_addressBook[indices[i]]);
    }

    return result;
}

bool ConnectionManager::IsWhitelisted(const CNetAddr& addr) const
{
    for (const auto& subnet : m_options.vWhitelist) {
        if (subnet.Match(addr)) {
            return true;
        }
    }
    return false;
}

bool ConnectionManager::Misbehaving(PeerId id, int score, const std::string& reason)
{
    auto peer = m_peerManager.GetPeer(id);
    if (!peer) {
        return false;
    }

    const auto& addr = peer->GetAddress();

    // Don't ban whitelisted peers
    if (IsWhitelisted(addr)) {
        return false;
    }

    // Track misbehavior
    if (m_misbehaviorTracker) {
        if (m_misbehaviorTracker->Misbehaving(addr, score)) {
            // Threshold exceeded
            if (m_banman) {
                m_banman->Ban(addr, BanReason::NODE_MISBEHAVING);
                peer->RequestDisconnect(DisconnectReason::BANNED);
            } else {
                peer->RequestDisconnect(DisconnectReason::MISBEHAVING);
            }
            return true;
        }
    }

    return false;
}

std::unique_ptr<ITransport> ConnectionManager::CreateTransport(bool initiator)
{
    return net::CreateTransport(m_chainParams.pchMessageStart,
                                m_options.fV2Transport,
                                initiator);
}

void ConnectionManager::OnPeerConnected(PeerId id)
{
    auto peer = m_peerManager.GetPeer(id);
    if (!peer) return;

    // Start handshake for outbound connections
    if (peer->IsOutbound()) {
        auto& transport = peer->GetTransport();

        std::vector<uint8_t> handshakeData;
        auto result = transport.InitiateHandshake(handshakeData);

        if (result != TransportResult::SUCCESS) {
            peer->RequestDisconnect(DisconnectReason::HANDSHAKE_FAILED);
            return;
        }

        if (!handshakeData.empty()) {
            // In a real implementation, send over socket
            m_totalBytesSent.fetch_add(handshakeData.size());
        }

        peer->SetState(PeerState::HANDSHAKING);
    } else {
        peer->SetState(PeerState::HANDSHAKING);
    }

    // Invoke callback
    if (m_connectionCallback) {
        m_connectionCallback(id, peer->IsInbound());
    }
}

void ConnectionManager::OnPeerDisconnected(PeerId id, DisconnectReason reason)
{
    // Invoke callback
    if (m_disconnectionCallback) {
        m_disconnectionCallback(id, reason);
    }
}

void ConnectionManager::CleanupDisconnectedPeers()
{
    auto peerIds = m_peerManager.GetPeerIds();

    for (PeerId id : peerIds) {
        auto peer = m_peerManager.GetPeer(id);
        if (peer && peer->ShouldDisconnect()) {
            auto reason = peer->GetDisconnectReason();
            OnPeerDisconnected(id, reason);
            m_peerManager.RemovePeer(id);
        }
    }
}

} // namespace net
