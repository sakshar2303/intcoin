// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <net/connman.h>

#include <algorithm>
#include <chrono>

namespace net {

// I/O polling interval (milliseconds)
static constexpr int IO_POLL_INTERVAL_MS = 50;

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

    // Initialize socket subsystem
    if (!InitSocketSubsystem()) {
        return false;
    }

    m_startTime = GetTime();
    m_running.store(true);

    // Start listening socket
    if (m_options.fListen) {
        m_listenSocket = std::make_unique<ListenSocket>();

        // Bind to all interfaces
        CService bindAddr;
        std::array<uint8_t, 4> anyAddr = {0, 0, 0, 0};
        bindAddr.SetIPv4(anyAddr);
        bindAddr.SetPort(m_listenPort);

        SocketError err = m_listenSocket->Listen(bindAddr, 128);
        if (err == SocketError::SUCCESS) {
            m_listening.store(true);

            // Register listen socket with event loop
            m_eventLoop.Register(
                m_listenSocket->GetHandle(),
                SocketEvent::READABLE,
                [this](SocketHandle, SocketEvent) {
                    HandleListenEvent();
                });
        } else {
            m_listenSocket.reset();
        }
    }

    // Start I/O thread
    m_ioThreadRunning.store(true);
    m_ioThread = std::thread(&ConnectionManager::IOThreadFunc, this);

    return true;
}

void ConnectionManager::Stop()
{
    if (!m_running.load()) {
        return;
    }

    m_running.store(false);
    m_listening.store(false);

    // Stop I/O thread
    m_ioThreadRunning.store(false);
    m_eventLoop.Interrupt();
    if (m_ioThread.joinable()) {
        m_ioThread.join();
    }

    // Close listen socket
    if (m_listenSocket) {
        m_eventLoop.Unregister(m_listenSocket->GetHandle());
        m_listenSocket->Close();
        m_listenSocket.reset();
    }

    // Disconnect all peers
    DisconnectAll();

    // Close all sockets
    {
        std::lock_guard<std::mutex> lock(m_socketMutex);
        for (auto& [id, sock] : m_sockets) {
            if (sock) {
                m_eventLoop.Unregister(sock->GetHandle());
                sock->Close();
            }
        }
        m_sockets.clear();
    }

    CleanupSocketSubsystem();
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

    // Create socket
    auto socket = std::make_unique<Socket>();
    SocketOptions opts;
    opts.nonBlocking = true;
    opts.connectTimeout = m_options.nConnectTimeout * 1000;

    SocketError err = socket->Connect(addr, opts);
    if (err != SocketError::SUCCESS && err != SocketError::IN_PROGRESS) {
        return -1;
    }

    // Create peer
    PeerId id = m_peerManager.GeneratePeerId();
    CAddress caddr(addr, NODE_NETWORK | NODE_PQ, GetTime());

    auto transport = CreateTransport(true /* initiator */);
    auto peer = std::make_unique<Peer>(id, caddr, ConnectionDirection::OUTBOUND, std::move(transport));

    peer->SetState(PeerState::CONNECTING);

    // Store socket
    SocketHandle handle = socket->GetHandle();
    {
        std::lock_guard<std::mutex> lock(m_socketMutex);
        m_sockets[id] = std::move(socket);
    }

    // Register socket with event loop (watch for writability = connection complete)
    m_eventLoop.Register(
        handle,
        SocketEvent::WRITABLE | SocketEvent::ERROR,
        [this, id](SocketHandle, SocketEvent events) {
            HandleSocketEvent(id, events);
        });

    if (!m_peerManager.AddPeer(std::move(peer))) {
        std::lock_guard<std::mutex> lock(m_socketMutex);
        m_eventLoop.Unregister(handle);
        m_sockets.erase(id);
        return -1;
    }

    // If connection completed immediately (local connections)
    if (err == SocketError::SUCCESS) {
        std::lock_guard<std::mutex> lock(m_socketMutex);
        if (auto* sock = GetSocket(id)) {
            // Switch to read events
            m_eventLoop.Modify(sock->GetHandle(), SocketEvent::READABLE | SocketEvent::ERROR);
        }
        auto* peer = m_peerManager.GetPeer(id);
        if (peer) {
            peer->SetState(PeerState::CONNECTED);
        }
        OnPeerConnected(id);
    }

    return id;
}

void ConnectionManager::Disconnect(PeerId id, DisconnectReason reason)
{
    auto peer = m_peerManager.GetPeer(id);
    if (peer) {
        peer->RequestDisconnect(reason);

        // Close socket
        {
            std::lock_guard<std::mutex> lock(m_socketMutex);
            auto it = m_sockets.find(id);
            if (it != m_sockets.end()) {
                m_eventLoop.Unregister(it->second->GetHandle());
                it->second->Close();
                m_sockets.erase(it);
            }
        }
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

    // Enable write events to send the message
    {
        std::lock_guard<std::mutex> lock(m_socketMutex);
        if (auto* sock = GetSocket(id)) {
            m_eventLoop.Modify(sock->GetHandle(),
                               SocketEvent::READABLE | SocketEvent::WRITABLE | SocketEvent::ERROR);
        }
    }

    return true;
}

bool ConnectionManager::SendMessage(PeerId id, std::string_view command, const std::vector<uint8_t>& payload)
{
    CNetMessage msg(m_chainParams.pchMessageStart, command, payload);
    return SendMessage(id, std::move(msg));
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

            // Close and remove socket
            {
                std::lock_guard<std::mutex> lock(m_socketMutex);
                auto it = m_sockets.find(id);
                if (it != m_sockets.end()) {
                    m_eventLoop.Unregister(it->second->GetHandle());
                    it->second->Close();
                    m_sockets.erase(it);
                }
            }

            OnPeerDisconnected(id, reason);
            m_peerManager.RemovePeer(id);
        }
    }
}

// ============================================================================
// Socket I/O Implementation
// ============================================================================

void ConnectionManager::IOThreadFunc()
{
    while (m_ioThreadRunning.load()) {
        // Poll for events
        int result = m_eventLoop.Poll(IO_POLL_INTERVAL_MS);

        if (result < 0) {
            // Error - brief sleep to avoid spin
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }

        // Process pending messages for all peers
        ProcessIO();
    }
}

void ConnectionManager::HandleSocketEvent(PeerId id, SocketEvent events)
{
    auto peer = m_peerManager.GetPeer(id);
    if (!peer) return;

    // Check for errors
    if (events & SocketEvent::ERROR) {
        Disconnect(id, DisconnectReason::NETWORK_ERROR);
        return;
    }

    // Handle based on connection state
    if (peer->GetState() == PeerState::CONNECTING) {
        // Connection attempt completed
        Socket* sock = nullptr;
        {
            std::lock_guard<std::mutex> lock(m_socketMutex);
            sock = GetSocket(id);
        }

        if (sock) {
            SocketError err = sock->WaitConnect(0);  // Non-blocking check
            if (err == SocketError::SUCCESS) {
                peer->SetState(PeerState::CONNECTED);
                // Switch to read events
                m_eventLoop.Modify(sock->GetHandle(), SocketEvent::READABLE | SocketEvent::ERROR);
                OnPeerConnected(id);
            } else if (err != SocketError::IN_PROGRESS && err != SocketError::WOULD_BLOCK) {
                Disconnect(id, DisconnectReason::CONNECTION_FAILED);
            }
        }
        return;
    }

    // Handle read/write events
    if (events & SocketEvent::READABLE) {
        ProcessSocketRead(id);
    }

    if (events & SocketEvent::WRITABLE) {
        ProcessSocketWrite(id);
    }
}

void ConnectionManager::HandleListenEvent()
{
    if (!m_listenSocket || !m_listening.load()) return;

    // Accept new connections
    while (true) {
        CService clientAddr;
        auto clientSocket = m_listenSocket->Accept(clientAddr);
        if (!clientSocket) break;  // No more pending connections

        // Check if banned
        if (m_banman && m_banman->IsBanned(clientAddr)) {
            clientSocket->Close();
            continue;
        }

        // Check connection limits
        if (m_peerManager.GetInboundCount() >= static_cast<size_t>(m_options.nMaxInbound)) {
            clientSocket->Close();
            continue;
        }

        // Create peer
        PeerId id = m_peerManager.GeneratePeerId();
        CAddress caddr(clientAddr, NODE_NETWORK | NODE_PQ, GetTime());

        auto transport = CreateTransport(false /* responder */);
        auto peer = std::make_unique<Peer>(id, caddr, ConnectionDirection::INBOUND, std::move(transport));
        peer->SetState(PeerState::CONNECTED);

        // Store socket and register with event loop
        SocketHandle handle = clientSocket->GetHandle();
        {
            std::lock_guard<std::mutex> lock(m_socketMutex);
            m_sockets[id] = std::move(clientSocket);
        }

        m_eventLoop.Register(
            handle,
            SocketEvent::READABLE | SocketEvent::ERROR,
            [this, id](SocketHandle, SocketEvent events) {
                HandleSocketEvent(id, events);
            });

        if (!m_peerManager.AddPeer(std::move(peer))) {
            std::lock_guard<std::mutex> lock(m_socketMutex);
            m_eventLoop.Unregister(handle);
            m_sockets.erase(id);
            continue;
        }

        OnPeerConnected(id);
    }
}

void ConnectionManager::ProcessSocketRead(PeerId id)
{
    auto peer = m_peerManager.GetPeer(id);
    if (!peer) return;

    Socket* sock = nullptr;
    {
        std::lock_guard<std::mutex> lock(m_socketMutex);
        sock = GetSocket(id);
    }
    if (!sock) return;

    // Read data into peer's receive buffer
    uint8_t buffer[65536];
    size_t bytesReceived;

    while (true) {
        SocketError err = sock->Receive(buffer, sizeof(buffer), bytesReceived);

        if (err == SocketError::WOULD_BLOCK) {
            break;  // No more data available
        }

        if (err == SocketError::CONNECTION_RESET) {
            peer->RequestDisconnect(DisconnectReason::DISCONNECTED);
            break;
        }

        if (err != SocketError::SUCCESS) {
            peer->RequestDisconnect(DisconnectReason::NETWORK_ERROR);
            break;
        }

        if (bytesReceived == 0) {
            break;
        }

        // Add to peer's receive buffer
        peer->AppendRecvData(buffer, bytesReceived);
        m_totalBytesRecv.fetch_add(bytesReceived);

        if (bytesReceived < sizeof(buffer)) {
            break;  // Got less than requested, no more data
        }
    }
}

void ConnectionManager::ProcessSocketWrite(PeerId id)
{
    auto peer = m_peerManager.GetPeer(id);
    if (!peer) return;

    Socket* sock = nullptr;
    {
        std::lock_guard<std::mutex> lock(m_socketMutex);
        sock = GetSocket(id);
    }
    if (!sock) return;

    // Send queued messages
    while (peer->HasMessagesToSend()) {
        auto msgOpt = peer->GetNextMessage();
        if (!msgOpt) break;

        auto& transport = peer->GetTransport();
        std::vector<uint8_t> data;
        auto result = transport.EncryptMessage(*msgOpt, data);

        if (result != TransportResult::SUCCESS) {
            peer->RequestDisconnect(DisconnectReason::PROTOCOL_ERROR);
            break;
        }

        // Send data
        size_t offset = 0;
        while (offset < data.size()) {
            size_t bytesSent;
            SocketError err = sock->Send(data.data() + offset, data.size() - offset, bytesSent);

            if (err == SocketError::WOULD_BLOCK) {
                // Can't send more now, re-queue remaining data
                // For simplicity, we'll retry later
                break;
            }

            if (err != SocketError::SUCCESS) {
                peer->RequestDisconnect(DisconnectReason::NETWORK_ERROR);
                return;
            }

            offset += bytesSent;
            peer->GetStats().nBytesSent += bytesSent;
            peer->GetStats().nMessagesSent++;
            m_totalBytesSent.fetch_add(bytesSent);
        }

        peer->UpdateLastSend();
    }

    // If no more messages to send, stop watching for writability
    if (!peer->HasMessagesToSend()) {
        m_eventLoop.Modify(sock->GetHandle(), SocketEvent::READABLE | SocketEvent::ERROR);
    }
}

Socket* ConnectionManager::GetSocket(PeerId id)
{
    auto it = m_sockets.find(id);
    return it != m_sockets.end() ? it->second.get() : nullptr;
}

} // namespace net
