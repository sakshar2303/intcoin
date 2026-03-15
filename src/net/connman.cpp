// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <net/connman.h>
#include <net/dnsseeds.h>
#include <util/logging.h>

#include <algorithm>
#include <chrono>
#include <fstream>
#include <set>

namespace net {

// I/O polling interval (milliseconds)
static constexpr int IO_POLL_INTERVAL_MS = 50;

// Convert DisconnectReason to user-friendly string for logging
static const char* DisconnectReasonToString(DisconnectReason reason) {
    switch (reason) {
        case DisconnectReason::NONE: return "none";
        case DisconnectReason::REQUESTED: return "requested by us";
        case DisconnectReason::PEER_REQUESTED: return "requested by peer";
        case DisconnectReason::TIMEOUT: return "connection timed out";
        case DisconnectReason::PROTOCOL_ERROR: return "protocol error";
        case DisconnectReason::HANDSHAKE_FAILED: return "handshake failed";
        case DisconnectReason::MISBEHAVING: return "peer misbehaving";
        case DisconnectReason::DUPLICATE_CONN: return "duplicate/self connection";
        case DisconnectReason::TOO_MANY_CONNECTIONS: return "too many connections";
        case DisconnectReason::BANNED: return "peer is banned";
        case DisconnectReason::SOCKET_ERROR: return "socket error";
        case DisconnectReason::NETWORK_ERROR: return "network error";
        case DisconnectReason::CONNECTION_FAILED: return "connection failed";
        case DisconnectReason::DISCONNECTED: return "peer disconnected";
        default: return "unknown";
    }
}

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
    std::string addrStr = addr.ToString();

    if (!m_running.load()) {
        logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:Connect",
            "Cannot connect to " + addrStr + ": connection manager not running");
        return -1;
    }

    // Check if banned
    if (m_banman && m_banman->IsBanned(addr)) {
        logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:Connect",
            "Cannot connect to " + addrStr + ": address is banned");
        return -1;
    }

    // Check if already connected
    if (m_peerManager.IsConnected(addr)) {
        logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:Connect",
            "Cannot connect to " + addrStr + ": already connected");
        return -1;
    }

    // Check connection limits
    if (m_peerManager.GetOutboundCount() >= static_cast<size_t>(m_options.nMaxOutbound)) {
        logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:Connect",
            "Cannot connect to " + addrStr + ": outbound connection limit reached (" +
            std::to_string(m_options.nMaxOutbound) + ")");
        return -1;
    }

    // Check NETGROUP limits (eclipse attack prevention)
    if (!m_netGroupManager.AllowConnection(addr, false /* outbound */)) {
        logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:Connect",
            "Cannot connect to " + addrStr + ": netgroup connection limit reached (eclipse protection)");
        return -1;
    }

    logging::GetLogger().Info(logging::Category::NET, "connman.cpp:Connect",
        "Initiating outbound connection to " + addrStr);

    // Create socket
    auto socket = std::make_unique<Socket>();
    SocketOptions opts;
    opts.nonBlocking = true;
    opts.connectTimeout = m_options.nConnectTimeout * 1000;

    SocketError err = socket->Connect(addr, opts);
    if (err != SocketError::SUCCESS && err != SocketError::IN_PROGRESS) {
        logging::GetLogger().Warning(logging::Category::NET, "connman.cpp:Connect",
            "Failed to connect to " + addrStr + ": socket error");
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
        SocketEvent::WRITABLE | SocketEvent::ERR,
        [this, id](SocketHandle, SocketEvent events) {
            HandleSocketEvent(id, events);
        });

    if (!m_peerManager.AddPeer(std::move(peer))) {
        std::lock_guard<std::mutex> lock(m_socketMutex);
        m_eventLoop.Unregister(handle);
        m_sockets.erase(id);
        return -1;
    }

    // Record outbound connection in netgroup manager
    m_netGroupManager.RecordConnection(addr, false /* outbound */);

    // If connection completed immediately (local connections)
    if (err == SocketError::SUCCESS) {
        std::lock_guard<std::mutex> lock(m_socketMutex);
        if (auto* sock = GetSocket(id)) {
            // Switch to read events
            m_eventLoop.Modify(sock->GetHandle(), SocketEvent::READABLE | SocketEvent::ERR);
        }
        auto* peerPtr = m_peerManager.GetPeer(id);
        if (peerPtr) {
            peerPtr->SetState(PeerState::CONNECTED);
            peerPtr->StartHandshake();  // Start handshake timer
        }
        OnPeerConnected(id);
    }

    return id;
}

void ConnectionManager::Disconnect(PeerId id, DisconnectReason reason)
{
    auto peer = m_peerManager.GetPeer(id);
    if (peer) {
        // Remove from netgroup tracking
        m_netGroupManager.RemoveConnection(peer->GetAddress(), peer->IsInbound());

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
                               SocketEvent::READABLE | SocketEvent::WRITABLE | SocketEvent::ERR);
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
        size_t bytesConsumed;
        std::vector<uint8_t> response;

        auto result = transport.ProcessHandshake(
            crypto::ByteSpan{peer->GetRecvData(), peer->GetRecvBufferSize()},
            bytesConsumed,
            response);

        if (bytesConsumed > 0) {
            peer->ConsumeRecvData(bytesConsumed);
        }

        if (!response.empty()) {
            // Send handshake response over socket
            Socket* sock = nullptr;
            {
                std::lock_guard<std::mutex> lock(m_socketMutex);
                sock = GetSocket(id);
            }
            if (sock) {
                size_t offset = 0;
                while (offset < response.size()) {
                    size_t bytesSent;
                    SocketError err = sock->Send(response.data() + offset, response.size() - offset, bytesSent);

                    if (err == SocketError::WOULD_BLOCK) {
                        // Can't send more now - for handshake this shouldn't happen
                        break;
                    }

                    if (err != SocketError::SUCCESS) {
                        peer->RequestDisconnect(DisconnectReason::NETWORK_ERROR);
                        return 0;
                    }

                    offset += bytesSent;
                    m_totalBytesSent.fetch_add(bytesSent);
                }
            }
        }

        if (result == TransportResult::SUCCESS && transport.IsReady()) {
            peer->SetState(PeerState::READY);
        } else if (result == TransportResult::HANDSHAKE_FAILED) {
            peer->RequestDisconnect(DisconnectReason::HANDSHAKE_FAILED);
        }

        return 0;
    }

    // Process received messages
    while (peer->GetRecvBufferSize() > 0) {
        CNetMessage msg;
        size_t bytesConsumed;

        auto result = transport.DecryptMessage(
            crypto::ByteSpan{peer->GetRecvData(), peer->GetRecvBufferSize()},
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

    // Process send queue (with per-iteration message limit to prevent monopolization)
    size_t messageCount = 0;
    while (peer->HasMessagesToSend() && messageCount < MAX_MESSAGES_PER_SOCKET_WRITE) {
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
        ++messageCount;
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

    std::string peerAddr = peer->GetAddress().ToString();
    std::string direction = peer->IsInbound() ? "inbound" : "outbound";

    logging::GetLogger().Info(logging::Category::NET, "connman.cpp:OnPeerConnected",
        "Connection established with peer " + std::to_string(id) + " (" + peerAddr + ") [" + direction + "] - starting handshake");

    // Start handshake for outbound connections
    if (peer->IsOutbound()) {
        auto& transport = peer->GetTransport();

        std::vector<uint8_t> handshakeData;
        auto result = transport.InitiateHandshake(handshakeData);

        if (result != TransportResult::SUCCESS) {
            logging::GetLogger().Warning(logging::Category::NET, "connman.cpp:OnPeerConnected",
                "Failed to initiate handshake with peer " + std::to_string(id) + " (" + peerAddr + ")");
            peer->RequestDisconnect(DisconnectReason::HANDSHAKE_FAILED);
            return;
        }

        if (!handshakeData.empty()) {
            // Send initial handshake data over socket
            Socket* sock = nullptr;
            {
                std::lock_guard<std::mutex> lock(m_socketMutex);
                sock = GetSocket(id);
            }
            if (sock) {
                size_t offset = 0;
                while (offset < handshakeData.size()) {
                    size_t bytesSent;
                    SocketError err = sock->Send(handshakeData.data() + offset, handshakeData.size() - offset, bytesSent);

                    if (err == SocketError::WOULD_BLOCK) {
                        // Socket not ready - this shouldn't happen immediately after connect
                        break;
                    }

                    if (err != SocketError::SUCCESS) {
                        logging::GetLogger().Warning(logging::Category::NET, "connman.cpp:OnPeerConnected",
                            "Failed to send handshake data to peer " + std::to_string(id) + " (" + peerAddr + ")");
                        peer->RequestDisconnect(DisconnectReason::NETWORK_ERROR);
                        return;
                    }

                    offset += bytesSent;
                    m_totalBytesSent.fetch_add(bytesSent);
                }
            } else {
                logging::GetLogger().Warning(logging::Category::NET, "connman.cpp:OnPeerConnected",
                    "No socket found for peer " + std::to_string(id));
                peer->RequestDisconnect(DisconnectReason::NETWORK_ERROR);
                return;
            }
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
    // Log the disconnection with reason
    logging::GetLogger().Info(logging::Category::NET, "connman.cpp:OnPeerDisconnected",
        "Peer " + std::to_string(id) + " disconnected: " + DisconnectReasonToString(reason));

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
            std::string peerAddr = peer->GetAddress().ToString();

            logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:CleanupDisconnectedPeers",
                "Cleaning up peer " + std::to_string(id) + " (" + peerAddr + "): " + DisconnectReasonToString(reason));

            // Remove from netgroup tracking BEFORE removing peer
            m_netGroupManager.RemoveConnection(peer->GetAddress(), peer->IsInbound());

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
    int64_t lastHandshakeCheck = 0;

    while (m_ioThreadRunning.load()) {
        // Poll for events
        int result = m_eventLoop.Poll(IO_POLL_INTERVAL_MS);

        if (result < 0) {
            // Error - brief sleep to avoid spin
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }

        // Process pending messages for all peers
        ProcessIO();

        // Periodically check for handshake timeouts (every ~1 second)
        int64_t now = GetTime();
        if (now > lastHandshakeCheck) {
            lastHandshakeCheck = now;
            CheckHandshakeTimeouts();
        }
    }
}

void ConnectionManager::HandleSocketEvent(PeerId id, SocketEvent events)
{
    auto peer = m_peerManager.GetPeer(id);
    if (!peer) return;

    // Check for errors
    if (events & SocketEvent::ERR) {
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
                m_eventLoop.Modify(sock->GetHandle(), SocketEvent::READABLE | SocketEvent::ERR);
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
        // Rate limit: max MAX_ACCEPT_CONNECTIONS_PER_SECOND per second
        if (!CheckAcceptRateLimit()) {
            break;  // Rate limit exceeded, stop accepting for now
        }

        CService clientAddr;
        auto clientSocket = m_listenSocket->Accept(clientAddr);
        if (!clientSocket) break;  // No more pending connections

        std::string addrStr = clientAddr.ToString();

        // Check if banned
        if (m_banman && m_banman->IsBanned(clientAddr)) {
            logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:HandleListenEvent",
                "Rejected inbound connection from " + addrStr + ": address is banned");
            clientSocket->Close();
            continue;
        }

        // Check NETGROUP limits before accepting (eclipse attack prevention)
        if (!m_netGroupManager.AllowConnection(clientAddr, true /* inbound */)) {
            logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:HandleListenEvent",
                "Rejected inbound connection from " + addrStr + ": netgroup limit reached (eclipse protection)");
            clientSocket->Close();
            continue;
        }

        // Atomic check-and-increment for inbound limit (prevent race condition)
        // Get lock to atomically check limit and add peer
        {
            // First check outside lock for early exit
            if (m_peerManager.GetInboundCount() >= static_cast<size_t>(m_options.nMaxInbound)) {
                logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:HandleListenEvent",
                    "Rejected inbound connection from " + addrStr + ": inbound connection limit reached (" +
                    std::to_string(m_options.nMaxInbound) + ")");
                clientSocket->Close();
                continue;
            }
        }

        logging::GetLogger().Info(logging::Category::NET, "connman.cpp:HandleListenEvent",
            "Accepted inbound connection from " + addrStr);

        // Create peer
        PeerId id = m_peerManager.GeneratePeerId();
        CAddress caddr(clientAddr, NODE_NETWORK | NODE_PQ, GetTime());

        auto transport = CreateTransport(false /* responder */);
        auto peer = std::make_unique<Peer>(id, caddr, ConnectionDirection::INBOUND, std::move(transport));
        peer->SetState(PeerState::CONNECTED);
        peer->StartHandshake();  // Start handshake timer for timeout enforcement

        // Store socket and register with event loop
        SocketHandle handle = clientSocket->GetHandle();
        {
            std::lock_guard<std::mutex> lock(m_socketMutex);

            // Double-check inbound limit under lock to prevent race
            if (m_peerManager.GetInboundCount() >= static_cast<size_t>(m_options.nMaxInbound)) {
                clientSocket->Close();
                continue;
            }

            m_sockets[id] = std::move(clientSocket);
        }

        m_eventLoop.Register(
            handle,
            SocketEvent::READABLE | SocketEvent::ERR,
            [this, id](SocketHandle, SocketEvent events) {
                HandleSocketEvent(id, events);
            });

        if (!m_peerManager.AddPeer(std::move(peer))) {
            std::lock_guard<std::mutex> lock(m_socketMutex);
            m_eventLoop.Unregister(handle);
            m_sockets.erase(id);
            continue;
        }

        // Record connection in netgroup manager
        m_netGroupManager.RecordConnection(clientAddr, true /* inbound */);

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

    // SECURITY: Use thread-local buffer instead of stack allocation
    // 65KB on stack can cause overflow on systems with limited stack size
    static thread_local std::vector<uint8_t> buffer(65536);
    size_t bytesReceived;

    while (true) {
        SocketError err = sock->Receive(buffer.data(), buffer.size(), bytesReceived);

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

        // Add to peer's receive buffer (returns false if buffer limit exceeded)
        if (!peer->AppendRecvData(buffer.data(), bytesReceived)) {
            // Receive buffer overflow - disconnect peer
            peer->RequestDisconnect(DisconnectReason::MISBEHAVING);
            break;
        }
        m_totalBytesRecv.fetch_add(bytesReceived);

        if (bytesReceived < buffer.size()) {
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

    // Send queued messages (with per-iteration limit to prevent monopolization)
    size_t messageCount = 0;
    while (peer->HasMessagesToSend() && messageCount < MAX_MESSAGES_PER_SOCKET_WRITE) {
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
        ++messageCount;
    }

    // If no more messages to send, stop watching for writability
    if (!peer->HasMessagesToSend()) {
        m_eventLoop.Modify(sock->GetHandle(), SocketEvent::READABLE | SocketEvent::ERR);
    }
}

Socket* ConnectionManager::GetSocket(PeerId id)
{
    auto it = m_sockets.find(id);
    return it != m_sockets.end() ? it->second.get() : nullptr;
}

// =============================================================================
// Added Node Management
// =============================================================================

bool ConnectionManager::AddNode(const std::string& addr)
{
    std::lock_guard lock(m_addedNodesMutex);

    // Check if already added
    if (m_addedNodes.count(addr) > 0) {
        return false;
    }

    m_addedNodes.insert(addr);

    // Try to connect immediately (non-blocking)
    CService service(addr, m_listenPort);
    if (service.IsValid()) {
        Connect(service);
    }

    return true;
}

bool ConnectionManager::RemoveNode(const std::string& addr)
{
    std::lock_guard lock(m_addedNodesMutex);

    auto it = m_addedNodes.find(addr);
    if (it == m_addedNodes.end()) {
        return false;
    }

    m_addedNodes.erase(it);

    // Also disconnect if currently connected
    CService service(addr, m_listenPort);
    if (service.IsValid()) {
        auto peerIds = GetPeerIds();
        for (PeerId id : peerIds) {
            auto* peer = GetPeer(id);
            if (peer && peer->GetAddress().ToString() == addr) {
                Disconnect(id, DisconnectReason::REQUESTED);
                break;
            }
        }
    }

    return true;
}

std::vector<std::string> ConnectionManager::GetAddedNodes() const
{
    std::lock_guard lock(m_addedNodesMutex);
    return std::vector<std::string>(m_addedNodes.begin(), m_addedNodes.end());
}

bool ConnectionManager::SaveAddedNodes(const std::filesystem::path& path) const
{
    std::lock_guard lock(m_addedNodesMutex);

    std::ofstream file(path);
    if (!file) {
        return false;
    }

    // Simple format: one address per line
    for (const auto& addr : m_addedNodes) {
        file << addr << '\n';
    }

    return file.good();
}

size_t ConnectionManager::LoadAddedNodes(const std::filesystem::path& path)
{
    std::ifstream file(path);
    if (!file) {
        return 0;
    }

    std::lock_guard lock(m_addedNodesMutex);

    size_t count = 0;
    std::string line;
    while (std::getline(file, line)) {
        // Trim whitespace
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' ')) {
            line.pop_back();
        }
        while (!line.empty() && (line.front() == ' ')) {
            line.erase(0, 1);
        }

        // Skip empty lines and comments
        if (line.empty() || line[0] == '#') {
            continue;
        }

        // Validate and add
        CService service(line, m_listenPort);
        if (service.IsValid()) {
            m_addedNodes.insert(line);
            ++count;
        }
    }

    return count;
}

// ============================================================================
// Mesh Network Maintenance
// ============================================================================

size_t ConnectionManager::GetOutboundCount() const
{
    return m_peerManager.GetOutboundCount();
}

bool ConnectionManager::NeedsMoreOutbound() const
{
    return GetOutboundCount() < static_cast<size_t>(m_options.nMaxOutbound);
}

CAddress ConnectionManager::SelectAddressToTry()
{
    std::lock_guard<std::mutex> lock(m_addrMutex);

    if (m_addressBook.empty()) {
        return CAddress();
    }

    // Get list of currently connected addresses to avoid duplicates
    std::set<std::string> connectedAddrs;
    auto peerIds = m_peerManager.GetPeerIds();
    for (PeerId id : peerIds) {
        auto* peer = m_peerManager.GetPeer(id);
        if (peer && peer->IsConnected()) {
            connectedAddrs.insert(peer->GetAddress().ToString());
        }
    }

    // Shuffle address book for random selection
    std::vector<size_t> indices(m_addressBook.size());
    for (size_t i = 0; i < indices.size(); ++i) {
        indices[i] = i;
    }
    for (size_t i = indices.size() - 1; i > 0; --i) {
        size_t j = static_cast<size_t>(GetRandNonce() % (i + 1));
        std::swap(indices[i], indices[j]);
    }

    // Find an address we're not already connected to
    for (size_t idx : indices) {
        const CAddress& addr = m_addressBook[idx];

        // Skip if already connected
        if (connectedAddrs.count(addr.ToString())) {
            continue;
        }

        // Skip local addresses
        if (addr.IsLocal() || !addr.IsRoutable()) {
            continue;
        }

        // Check if banned
        if (m_banman && m_banman->IsBanned(addr)) {
            continue;
        }

        return addr;
    }

    return CAddress();
}

void ConnectionManager::SeedFromDNS()
{
    // Only seed if we have few addresses
    {
        std::lock_guard<std::mutex> lock(m_addrMutex);
        if (m_addressBook.size() >= 100) {
            return;  // Already have enough addresses
        }
    }

    // Create DNS seeder and look up seeds
    net::DNSSeeder seeder;
    seeder.Initialize(m_options.chainType);

    auto addrs = seeder.LookupSeeds();

    int64_t now = GetTime();
    for (const auto& service : addrs) {
        CAddress addr(service, NODE_NETWORK, now);
        AddAddressToTry(addr);
    }
}

size_t ConnectionManager::MaintainOutboundConnections()
{
    if (!m_running.load()) {
        return 0;
    }

    size_t connectionsMade = 0;
    size_t outbound = GetOutboundCount();
    size_t target = static_cast<size_t>(m_options.nMaxOutbound);

    // If we're below target, try to make more connections
    while (outbound < target) {
        // First, try to select from address book
        CAddress addr = SelectAddressToTry();

        if (!addr.IsValid()) {
            // No addresses available, try DNS seeds
            SeedFromDNS();
            addr = SelectAddressToTry();
        }

        if (!addr.IsValid()) {
            // Still no addresses, use hardcoded fixed seeds
            const auto& seeds = m_chainParams.vFixedSeeds;
            logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:MakeConnections",
                "Using fixed seeds, count=" + std::to_string(seeds.size()));
            if (!seeds.empty()) {
                size_t idx = static_cast<size_t>(GetRandNonce() % seeds.size());
                int64_t now = GetTime();
                const auto& seed = seeds[idx];
                logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:MakeConnections",
                    "Selected seed[" + std::to_string(idx) + "]: " + seed.ToString() +
                    " valid=" + (seed.IsValid() ? "true" : "false"));
                addr = CAddress(seed, NODE_NETWORK, now);
            }
        }

        if (!addr.IsValid()) {
            break;  // No addresses to try
        }

        // Try to connect
        PeerId id = Connect(addr);
        if (id != static_cast<PeerId>(-1)) {
            ++connectionsMade;
            ++outbound;
        }

        // Don't try too many at once
        if (connectionsMade >= 3) {
            break;
        }
    }

    return connectionsMade;
}

// ============================================================================
// Security Methods
// ============================================================================

void ConnectionManager::CheckHandshakeTimeouts()
{
    auto peerIds = m_peerManager.GetPeerIds();

    for (PeerId id : peerIds) {
        auto* peer = m_peerManager.GetPeer(id);
        if (!peer) continue;

        // Only check peers that are handshaking (not yet READY)
        auto state = peer->GetState();
        if (state == PeerState::HANDSHAKING || state == PeerState::CONNECTED) {
            if (peer->IsHandshakeTimedOut(HANDSHAKE_TIMEOUT_SECONDS)) {
                peer->RequestDisconnect(DisconnectReason::TIMEOUT);
            }
        }
    }
}

bool ConnectionManager::CheckAcceptRateLimit()
{
    int64_t now = GetTime();
    int64_t lastTime = m_lastAcceptTime.load();

    // Reset counter if a second has passed
    if (now > lastTime) {
        m_lastAcceptTime.store(now);
        m_acceptCount.store(1);
        return true;
    }

    // Check if we've exceeded the rate limit
    int count = m_acceptCount.fetch_add(1) + 1;
    return count <= MAX_ACCEPT_CONNECTIONS_PER_SECOND;
}

} // namespace net
