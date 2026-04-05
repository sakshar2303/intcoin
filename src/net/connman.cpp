// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <net/connman.h>
#include <net/dnsseeds.h>
#include <net/netbase.h>
#include <net/selfconn.h>
#include <net/upnp.h>
#include <util/logging.h>

#include <algorithm>
#include <chrono>
#include <fstream>
#include <set>
#include <sstream>

#if defined(__linux__) || defined(__APPLE__) || defined(__FreeBSD__)
#include <ifaddrs.h>
#include <net/if.h>
#endif

namespace net {

// I/O polling interval (milliseconds)
static constexpr int IO_POLL_INTERVAL_MS = 50;

// File names for persistence
static const char* PEERS_FILENAME = "peers.dat";
static const char* ANCHORS_FILENAME = "anchors.dat";

std::string ConnectionTypeToString(ConnectionType type)
{
    switch (type) {
        case ConnectionType::OUTBOUND_FULL_RELAY: return "outbound-full-relay";
        case ConnectionType::BLOCK_RELAY: return "block-relay-only";
        case ConnectionType::MANUAL: return "manual";
        case ConnectionType::FEELER: return "feeler";
        case ConnectionType::ANCHOR: return "anchor";
        case ConnectionType::INBOUND: return "inbound";
        case ConnectionType::ADDR_FETCH: return "addr-fetch";
        case ConnectionType::PRIVATE_BROADCAST: return "private-broadcast";
        default: return "unknown";
    }
}

std::string TransportTypeToString(TransportProtocolType type)
{
    switch (type) {
        case TransportProtocolType::DETECTING: return "detecting";
        case TransportProtocolType::V1: return "v1";
        case TransportProtocolType::V2: return "v2";
        default: return "unknown";
    }
}

// Convert DisconnectReason to user-friendly string for logging
static const char* DisconnectReasonToString(DisconnectReason reason) {
    switch (reason) {
        case DisconnectReason::NONE: return "none";
        case DisconnectReason::REQUESTED: return "requested by us";
        case DisconnectReason::PEER_REQUESTED: return "requested by peer";
        case DisconnectReason::TIMEOUT_EXPIRED: return "connection timed out";
        case DisconnectReason::PROTOCOL_ERROR: return "protocol error";
        case DisconnectReason::HANDSHAKE_FAILED: return "handshake failed";
        case DisconnectReason::MISBEHAVING: return "peer misbehaving";
        case DisconnectReason::DUPLICATE_CONN: return "duplicate/self connection";
        case DisconnectReason::TOO_MANY_CONNECTIONS: return "too many connections";
        case DisconnectReason::BANNED: return "peer is banned";
        case DisconnectReason::SOCK_ERROR: return "socket error";
        case DisconnectReason::NETWORK_ERROR: return "network error";
        case DisconnectReason::CONNECTION_FAILED: return "connection failed";
        case DisconnectReason::PEER_DISCONNECTED: return "peer disconnected";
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

    // Register external IPs for self-connection detection (for NAT traversal)
    for (const auto& addr : m_options.vExternalIP) {
        GetSelfConnectionDetector().AddExternalAddress(addr, ExternalIPSource::MANUAL);
    }
    if (!m_options.vExternalIP.empty()) {
        logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:Start",
            "Registered " + std::to_string(m_options.vExternalIP.size()) + " external IP(s) for self-connection detection");
    }

    // Start I/O thread
    m_ioThreadRunning.store(true);
    m_ioThread = std::thread(&ConnectionManager::IOThreadFunc, this);

    // Start maintenance thread (outbound connection maintenance, inbound eviction)
    m_maintenanceThreadRunning.store(true);
    m_maintenanceThread = std::thread(&ConnectionManager::MaintenanceThreadFunc, this);

    return true;
}

void ConnectionManager::Stop()
{
    if (!m_running.load()) {
        return;
    }

    m_running.store(false);
    m_listening.store(false);

    // Stop maintenance thread
    m_maintenanceThreadRunning.store(false);
    if (m_maintenanceThread.joinable()) {
        m_maintenanceThread.join();
    }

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

void ConnectionManager::SetNetworkActive(bool active)
{
    bool wasActive = m_networkActive.exchange(active);

    if (wasActive == active) {
        return;  // No change
    }

    if (active) {
        LOG_INFO(logging::Category::NET, "Network activity enabled");
    } else {
        LOG_INFO(logging::Category::NET, "Network activity disabled - disconnecting peers");
        // Disconnect all non-manual peers when disabling network
        DisconnectAll();
    }
}

PeerId ConnectionManager::Connect(const CService& addr, ConnectionType connType)
{
    std::string addrStr = addr.ToString();
    std::string connTypeStr = ConnectionTypeToString(connType);

    if (!m_running.load()) {
        logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:Connect",
            "Cannot connect to " + addrStr + ": connection manager not running");
        return -1;
    }

    // Don't make new connections when network is inactive (allow manual connections)
    if (!m_networkActive.load() && connType != ConnectionType::MANUAL) {
        logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:Connect",
            "Cannot connect to " + addrStr + ": network is inactive");
        return -1;
    }

    // Check if banned (except for manual connections which bypass bans)
    if (connType != ConnectionType::MANUAL && m_banman && m_banman->IsBanned(addr)) {
        logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:Connect",
            "Cannot connect to " + addrStr + ": address is banned");
        return -1;
    }

    // Check if already connected (feelers are allowed to duplicate temporarily)
    if (connType != ConnectionType::FEELER && m_peerManager.IsConnected(addr)) {
        logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:Connect",
            "Cannot connect to " + addrStr + ": already connected");
        return -1;
    }

    // Check for self-connection (outbound uses IP-only check since we connect to their port)
    if (GetSelfConnectionDetector().ShouldRejectOutbound(static_cast<const CNetAddr&>(addr))) {
        logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:Connect",
            "Cannot connect to " + addrStr + ": self-connection detected");
        return -1;
    }

    // Check connection limits based on type
    size_t fullRelayCount = GetConnectionCount(ConnectionType::OUTBOUND_FULL_RELAY);
    size_t blockRelayCount = GetConnectionCount(ConnectionType::BLOCK_RELAY);
    size_t feelerCount = GetConnectionCount(ConnectionType::FEELER);

    switch (connType) {
        case ConnectionType::OUTBOUND_FULL_RELAY:
            if (fullRelayCount >= static_cast<size_t>(m_options.nMaxOutbound - m_options.nMaxBlockRelayOnly)) {
                logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:Connect",
                    "Cannot connect to " + addrStr + ": full-relay outbound limit reached");
                return -1;
            }
            break;
        case ConnectionType::BLOCK_RELAY:
        case ConnectionType::ANCHOR:
            if (blockRelayCount >= static_cast<size_t>(m_options.nMaxBlockRelayOnly)) {
                logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:Connect",
                    "Cannot connect to " + addrStr + ": block-relay-only limit reached");
                return -1;
            }
            break;
        case ConnectionType::FEELER:
            if (feelerCount >= static_cast<size_t>(m_options.nMaxFeeler)) {
                logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:Connect",
                    "Cannot connect to " + addrStr + ": feeler limit reached");
                return -1;
            }
            break;
        case ConnectionType::MANUAL:
            // Manual connections don't have a limit
            break;
        default:
            break;
    }

    // Check NETGROUP limits (eclipse attack prevention) - skip for feelers and manual
    if (connType != ConnectionType::FEELER && connType != ConnectionType::MANUAL) {
        if (!m_netGroupManager.AllowConnection(addr, false /* outbound */)) {
            logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:Connect",
                "Cannot connect to " + addrStr + ": netgroup limit reached (eclipse protection)");
            return -1;
        }
    }

    logging::GetLogger().Info(logging::Category::NET, "connman.cpp:Connect",
        "Initiating " + connTypeStr + " connection to " + addrStr);

    // Check if we should use a proxy for this connection
    std::optional<ProxySettings> proxySettings = GetProxy(addr.GetNetwork());
    std::unique_ptr<Socket> socket;
    bool connectionComplete = false;  // Track if connection is already established (proxy)

    if (proxySettings && proxySettings->proxy.IsValid()) {
        // Use SOCKS5 proxy
        Proxy proxy(proxySettings->proxy, proxySettings->randomizeCredentials);
        bool proxyFailed = false;

        logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:Connect",
            "Connecting through proxy " + proxy.ToString() + " to " + addrStr);

        socket = ::net::ConnectThroughProxy(proxy, static_cast<const CNetAddr&>(addr).ToString(), addr.GetPort(), proxyFailed);

        if (!socket) {
            if (proxyFailed) {
                logging::GetLogger().Warning(logging::Category::NET, "connman.cpp:Connect",
                    "Failed to connect to proxy " + proxy.ToString());
            } else {
                logging::GetLogger().Warning(logging::Category::NET, "connman.cpp:Connect",
                    "Proxy connection to " + addrStr + " failed (SOCKS5 error)");
            }
            return -1;
        }

        // Set non-blocking after SOCKS5 handshake completes
        socket->SetNonBlocking(true);
        connectionComplete = true;  // Proxy connection is already established

        logging::GetLogger().Info(logging::Category::NET, "connman.cpp:Connect",
            "Connected through proxy to " + addrStr);
    } else {
        // Direct connection
        socket = std::make_unique<Socket>();
        SocketOptions opts;
        opts.nonBlocking = true;
        opts.connectTimeout = m_options.nConnectTimeout * 1000;

        SocketError err = socket->Connect(addr, opts);
        if (err == SocketError::SUCCESS) {
            connectionComplete = true;  // Immediate connection (local)
        } else if (err != SocketError::IN_PROGRESS) {
            logging::GetLogger().Warning(logging::Category::NET, "connman.cpp:Connect",
                "Failed to connect to " + addrStr + ": socket error");
            return -1;
        }
    }

    // Create peer
    PeerId id = m_peerManager.GeneratePeerId();
    CAddress caddr(addr, NODE_NETWORK | NODE_PQ, GetTime());

    auto transport = CreateTransport(true /* initiator */);
    auto peer = std::make_unique<Peer>(id, caddr, PeerDirection::OUTBOUND, std::move(transport));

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

    // Track connection type
    {
        std::lock_guard<std::mutex> lock(m_connTypeMutex);
        m_connectionTypes[id] = connType;
    }

    // Record outbound connection in netgroup manager (skip for feelers)
    if (connType != ConnectionType::FEELER) {
        m_netGroupManager.RecordConnection(addr, false /* outbound */);
    }

    // If connection completed immediately (local or proxy connections)
    if (connectionComplete) {
        auto* peerPtr = m_peerManager.GetPeer(id);
        if (peerPtr) {
            peerPtr->SetState(PeerState::CONNECTED);
            peerPtr->StartHandshake();  // Start handshake timer
        }
        // Call OnPeerConnected FIRST to initialize handshake state
        // (InitiateHandshake sends our public key and sets state to KEY_SENT)
        OnPeerConnected(id);

        // THEN switch to READABLE events - now the transport is ready to receive
        std::lock_guard<std::mutex> lock(m_socketMutex);
        if (auto* sock = GetSocket(id)) {
            m_eventLoop.Modify(sock->GetHandle(), SocketEvent::READABLE | SocketEvent::ERR);
        }
    }

    return id;
}

void ConnectionManager::Disconnect(PeerId id, DisconnectReason reason)
{
    auto peer = m_peerManager.GetPeer(id);
    if (peer) {
        std::string peerAddr = peer->GetAddress().ToString();
        logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:Disconnect",
            "Disconnecting peer " + std::to_string(id) + " (" + peerAddr + "): " +
            DisconnectReasonToString(reason));

        // Mark for disconnection - netgroup tracking is removed in CleanupDisconnectedPeers()
        // to avoid double-decrement if both Disconnect() and cleanup run
        peer->RequestDisconnect(reason);

        // Close socket immediately to stop I/O
        {
            std::lock_guard<std::mutex> lock(m_socketMutex);
            auto it = m_sockets.find(id);
            if (it != m_sockets.end()) {
                m_eventLoop.Unregister(it->second->GetHandle());
                it->second->Close();
                m_sockets.erase(it);
                logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:Disconnect",
                    "Socket closed for peer " + std::to_string(id));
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

    // Connection type breakdown
    stats.nOutboundFullRelay = GetConnectionCount(ConnectionType::OUTBOUND_FULL_RELAY);
    stats.nOutboundBlockRelay = GetConnectionCount(ConnectionType::BLOCK_RELAY);
    stats.nManual = GetConnectionCount(ConnectionType::MANUAL);
    stats.nFeeler = GetConnectionCount(ConnectionType::FEELER);
    stats.nAnchor = GetConnectionCount(ConnectionType::ANCHOR);

    // Network diversity
    stats.nNetworkGroups = GetNetworkGroupCount();

    // Count peers by network type - use ForEachPeer for thread safety
    m_peerManager.ForEachPeer([&stats](const Peer& peer) {
        const auto& addr = peer.GetAddress();
        switch (addr.GetNetwork()) {
            case Network::IPV4: ++stats.nIPv4Peers; break;
            case Network::IPV6: ++stats.nIPv6Peers; break;
            case Network::ONION: ++stats.nOnionPeers; break;
            case Network::I2P: ++stats.nI2PPeers; break;
            default: break;
        }
        return true;  // Continue iteration
    });

    // Memory usage
    {
        std::lock_guard<std::mutex> lock(m_addrMutex);
        stats.nAddressBookSize = m_addressBook.size();
    }

    // Upload rate
    stats.nUploadBytesPerSec = m_currentUploadRate.load();

    return stats;
}

bool ConnectionManager::SendMessage(PeerId id, CNetMessage msg)
{
    auto peer = m_peerManager.GetPeer(id);
    if (!peer) {
        logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:SendMessage",
            "Cannot send message: peer " + std::to_string(id) + " not found");
        return false;
    }

    std::string cmdName = msg.header.GetCommand();
    size_t msgSize = MESSAGE_HEADER_SIZE + msg.payload.size();

    if (!peer->QueueMessage(std::move(msg))) {
        logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:SendMessage",
            "Peer " + std::to_string(id) + " failed to queue '" + cmdName + "' (queue full)");
        return false;
    }

    logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:SendMessage",
        "Peer " + std::to_string(id) + " (" + peer->GetAddress().ToString() + ") send '" +
        cmdName + "' queued, size=" + std::to_string(msgSize));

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

void ConnectionManager::SetTransportReadyCallback(TransportReadyCallback callback)
{
    m_transportReadyCallback = std::move(callback);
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
        std::string peerAddr = peer->GetAddress().ToString();
        size_t bufferSize = peer->GetRecvBufferSize();

        // Debug: Log handshake state
        if (bufferSize > 0) {
            logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:ProcessPeerMessages",
                "Peer " + std::to_string(id) + " (" + peerAddr + ") processing handshake, buffer=" +
                std::to_string(bufferSize) + " bytes, inbound=" + (peer->IsInbound() ? "yes" : "no"));
        }

        size_t bytesConsumed;
        std::vector<uint8_t> response;

        auto result = transport.ProcessHandshake(
            crypto::ByteSpan{peer->GetRecvData(), peer->GetRecvBufferSize()},
            bytesConsumed,
            response);

        if (bytesConsumed > 0) {
            peer->ConsumeRecvData(bytesConsumed);
            logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:ProcessPeerMessages",
                "Peer " + std::to_string(id) + " (" + peerAddr + ") consumed " +
                std::to_string(bytesConsumed) + " handshake bytes");
        }

        if (!response.empty()) {
            logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:ProcessPeerMessages",
                "Peer " + std::to_string(id) + " (" + peerAddr + ") sending " +
                std::to_string(response.size()) + " byte handshake response");

            // Send handshake response over socket
            {
            std::lock_guard<std::mutex> lock(m_socketMutex);
            Socket* sock = GetSocket(id);
            if (sock) {
                size_t offset = 0;
                while (offset < response.size()) {
                    size_t bytesSent;
                    SocketError err = sock->Send(response.data() + offset, response.size() - offset, bytesSent);

                    if (err == SocketError::WOULD_BLOCK) {
                        // Can't send more now - for handshake this shouldn't happen
                        logging::GetLogger().Warning(logging::Category::NET, "connman.cpp:ProcessPeerMessages",
                            "Peer " + std::to_string(id) + " (" + peerAddr + ") send would block during handshake");
                        break;
                    }

                    if (err != SocketError::SUCCESS) {
                        logging::GetLogger().Warning(logging::Category::NET, "connman.cpp:ProcessPeerMessages",
                            "Peer " + std::to_string(id) + " (" + peerAddr + ") send error during handshake: " +
                            std::to_string(static_cast<int>(err)));
                        peer->RequestDisconnect(DisconnectReason::NETWORK_ERROR);
                        return 0;
                    }

                    offset += bytesSent;
                    m_totalBytesSent.fetch_add(bytesSent);
                }

                logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:ProcessPeerMessages",
                    "Peer " + std::to_string(id) + " (" + peerAddr + ") sent handshake response successfully");
            }
            } // release m_socketMutex
        }

        if (result == TransportResult::SUCCESS && transport.IsReady()) {
            peer->SetState(PeerState::READY);
            logging::GetLogger().Info(logging::Category::NET, "connman.cpp:ProcessPeerMessages",
                "Peer " + std::to_string(id) + " (" + peerAddr + ") V2 handshake complete");
            // Transport handshake complete - notify for protocol-level handshake (VERSION/VERACK)
            if (m_transportReadyCallback) {
                m_transportReadyCallback(id, peer->IsInbound());
            }
        } else if (result == TransportResult::HANDSHAKE_FAILED) {
            logging::GetLogger().Warning(logging::Category::NET, "connman.cpp:ProcessPeerMessages",
                "Peer " + std::to_string(id) + " (" + peerAddr + ") V2 handshake FAILED");
            peer->RequestDisconnect(DisconnectReason::HANDSHAKE_FAILED);
        } else if (result == TransportResult::NEED_MORE_DATA && bufferSize > 0) {
            logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:ProcessPeerMessages",
                "Peer " + std::to_string(id) + " (" + peerAddr + ") waiting for more handshake data, have " +
                std::to_string(peer->GetRecvBufferSize()) + " bytes");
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
            logging::GetLogger().Warning(logging::Category::NET, "connman.cpp:ProcessSocket",
                "DecryptMessage failed for peer " + std::to_string(id) +
                " result=" + std::to_string(static_cast<int>(result)) +
                " bufsize=" + std::to_string(peer->GetRecvBufferSize()));
            peer->RequestDisconnect(DisconnectReason::PROTOCOL_ERROR);
            break;
        }

        peer->ConsumeRecvData(bytesConsumed);
        peer->UpdateLastRecv();

        std::string cmdName = msg.header.GetCommand();
        logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:ProcessPeerMessages",
            "Peer " + std::to_string(id) + " (" + peer->GetAddress().ToString() +
            ") received '" + cmdName + "' msg: payload=" +
            std::to_string(msg.payload.size()) + " bytes");

        // Invoke message callback
        if (m_messageCallback) {
            m_messageCallback(id, msg);
        }

        ++messagesProcessed;
    }

    // Helper lambda to send data over socket with partial send handling
    auto sendDataToSocket = [&](const uint8_t* data, size_t len, size_t& totalSent) -> bool {
        Socket* sock = nullptr;
        {
            std::lock_guard<std::mutex> lock(m_socketMutex);
            sock = GetSocket(id);
        }
        if (!sock) return false;

        totalSent = 0;
        while (totalSent < len) {
            size_t bytesSent;
            SocketError err = sock->Send(data + totalSent, len - totalSent, bytesSent);

            if (err == SocketError::WOULD_BLOCK) {
                // Socket would block - caller should queue remaining data
                return false;
            }

            if (err != SocketError::SUCCESS) {
                peer->RequestDisconnect(DisconnectReason::NETWORK_ERROR);
                return false;
            }

            totalSent += bytesSent;
        }
        return true;
    };

    // First, drain any pending partial send data from previous WOULD_BLOCK
    if (peer->HasPendingSendData()) {
        size_t pendingSize = peer->GetPendingSendSize();
        const uint8_t* pendingData = peer->GetPendingSendData();

        size_t bytesSent = 0;
        bool complete = sendDataToSocket(pendingData, pendingSize, bytesSent);

        if (bytesSent > 0) {
            peer->ConsumePendingSendData(bytesSent);
            peer->GetStats().nBytesSent += bytesSent;
            peer->UpdateLastSend();
            m_totalBytesSent.fetch_add(bytesSent);
        }

        if (!complete) {
            // Still have pending data, don't process new messages
            return messagesProcessed;
        }
    }

    // Process send queue (with per-iteration message limit to prevent monopolization)
    size_t messageCount = 0;
    size_t queueSize = peer->GetSendQueueSize();
    if (queueSize > 0) {
        logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:ProcessSocket",
            "Peer " + std::to_string(id) + " processing send queue: " +
            std::to_string(queueSize) + " messages waiting");
    }
    while (peer->HasMessagesToSend() && messageCount < MAX_MESSAGES_PER_SOCKET_WRITE) {
        auto msgOpt = peer->GetNextMessage();
        if (!msgOpt) break;

        std::vector<uint8_t> data;
        auto result = transport.EncryptMessage(*msgOpt, data);

        if (result != TransportResult::SUCCESS) {
            logging::GetLogger().Warning(logging::Category::NET, "connman.cpp:ProcessSocket",
                "EncryptMessage failed for peer " + std::to_string(id) +
                " cmd=" + msgOpt->header.GetCommand() +
                " result=" + std::to_string(static_cast<int>(result)) +
                " ready=" + (transport.IsReady() ? "yes" : "no"));
            peer->RequestDisconnect(DisconnectReason::PROTOCOL_ERROR);
            break;
        }

        // Send encrypted message over socket
        size_t bytesSent = 0;
        bool complete = sendDataToSocket(data.data(), data.size(), bytesSent);

        if (bytesSent > 0) {
            peer->GetStats().nBytesSent += bytesSent;
            peer->UpdateLastSend();
            m_totalBytesSent.fetch_add(bytesSent);
        }

        if (complete) {
            // All data sent successfully
            peer->GetStats().nMessagesSent++;
            logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:ProcessSocket",
                "Peer " + std::to_string(id) + " sent '" + msgOpt->header.GetCommand() +
                "' encrypted=" + std::to_string(data.size()) + " bytes");
        } else if (bytesSent < data.size()) {
            // Partial send - queue remaining data for later
            peer->QueuePartialSend(data, bytesSent);
            break;  // Don't process more messages until pending is drained
        }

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
    std::string peerAddr = addr.ToString();

    // Don't ban whitelisted peers
    if (IsWhitelisted(addr)) {
        logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:Misbehaving",
            "Peer " + std::to_string(id) + " (" + peerAddr + ") misbehavior ignored (whitelisted): " +
            reason + " (score=" + std::to_string(score) + ")");
        return false;
    }

    logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:Misbehaving",
        "Peer " + std::to_string(id) + " (" + peerAddr + ") misbehavior: " +
        reason + " (score=" + std::to_string(score) + ")");

    // Track misbehavior
    if (m_misbehaviorTracker) {
        if (m_misbehaviorTracker->Misbehaving(addr, score)) {
            // Threshold exceeded
            logging::GetLogger().Warning(logging::Category::NET, "connman.cpp:Misbehaving",
                "Peer " + std::to_string(id) + " (" + peerAddr +
                ") exceeded misbehavior threshold - banning");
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
    // INTcoin only supports V2 (post-quantum encrypted) transport
    return net::CreateTransport(m_chainParams.pchMessageStart, initiator);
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
            logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:OnPeerConnected",
                "Sending " + std::to_string(handshakeData.size()) + " byte V2 pubkey to peer " +
                std::to_string(id) + " (" + peerAddr + ")");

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
                        logging::GetLogger().Warning(logging::Category::NET, "connman.cpp:OnPeerConnected",
                            "Send would block on initial handshake to peer " + std::to_string(id) + " (" + peerAddr + ") - sent " +
                            std::to_string(offset) + "/" + std::to_string(handshakeData.size()) + " bytes");
                        break;
                    }

                    if (err != SocketError::SUCCESS) {
                        logging::GetLogger().Warning(logging::Category::NET, "connman.cpp:OnPeerConnected",
                            "Failed to send handshake data to peer " + std::to_string(id) + " (" + peerAddr + "): error " +
                            std::to_string(static_cast<int>(err)));
                        peer->RequestDisconnect(DisconnectReason::NETWORK_ERROR);
                        return;
                    }

                    offset += bytesSent;
                    m_totalBytesSent.fetch_add(bytesSent);
                }

                logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:OnPeerConnected",
                    "Sent V2 pubkey to peer " + std::to_string(id) + " (" + peerAddr + ") - waiting for response");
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

            // Remove connection type tracking
            {
                std::lock_guard<std::mutex> lock(m_connTypeMutex);
                m_connectionTypes.erase(id);
            }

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
        logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:HandleSocketEvent",
            "Peer " + std::to_string(id) + " socket error event received");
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
                logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:HandleSocketEvent",
                    "Peer " + std::to_string(id) + " TCP connection established");
                peer->SetState(PeerState::CONNECTED);
                // Switch to read events
                m_eventLoop.Modify(sock->GetHandle(), SocketEvent::READABLE | SocketEvent::ERR);
                OnPeerConnected(id);
            } else if (err != SocketError::IN_PROGRESS && err != SocketError::WOULD_BLOCK) {
                logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:HandleSocketEvent",
                    "Peer " + std::to_string(id) + " connection failed: error=" +
                    std::to_string(static_cast<int>(err)));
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
        auto peer = std::make_unique<Peer>(id, caddr, PeerDirection::INBOUND, std::move(transport));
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

    std::string peerAddr = peer->GetAddress().ToString();

    // SECURITY: Use thread-local buffer instead of stack allocation
    // 65KB on stack can cause overflow on systems with limited stack size
    static thread_local std::vector<uint8_t> buffer(65536);
    size_t bytesReceived;
    size_t totalReceived = 0;

    while (true) {
        SocketError err = sock->Receive(buffer.data(), buffer.size(), bytesReceived);

        if (err == SocketError::WOULD_BLOCK) {
            break;  // No more data available
        }

        if (err == SocketError::CONNECTION_RESET) {
            logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:ProcessSocketRead",
                "Peer " + std::to_string(id) + " (" + peerAddr + ") connection reset");
            peer->RequestDisconnect(DisconnectReason::PEER_DISCONNECTED);
            break;
        }

        if (err != SocketError::SUCCESS) {
            logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:ProcessSocketRead",
                "Peer " + std::to_string(id) + " (" + peerAddr + ") recv error: " + std::to_string(static_cast<int>(err)));
            peer->RequestDisconnect(DisconnectReason::NETWORK_ERROR);
            break;
        }

        if (bytesReceived == 0) {
            break;
        }

        totalReceived += bytesReceived;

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

    // Log significant data reception (helps debug handshake issues)
    if (totalReceived > 0 && !peer->GetTransport().IsReady()) {
        logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:ProcessSocketRead",
            "Peer " + std::to_string(id) + " (" + peerAddr + ") received " +
            std::to_string(totalReceived) + " bytes (handshake), buffer=" +
            std::to_string(peer->GetRecvBufferSize()) + " bytes");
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
    auto& transport = peer->GetTransport();

    // Don't try to send encrypted messages until handshake is complete
    if (!transport.IsReady()) {
        if (peer->HasMessagesToSend()) {
            logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:ProcessSocketWrite",
                "Peer " + std::to_string(id) + " has " + std::to_string(peer->GetSendQueueSize()) +
                " queued msgs but transport not ready");
        }
        return;
    }

    size_t queueSize = peer->GetSendQueueSize();
    if (queueSize > 0) {
        logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:ProcessSocketWrite",
            "Peer " + std::to_string(id) + " ProcessSocketWrite with " +
            std::to_string(queueSize) + " queued messages");
    }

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

        // Send data
        size_t offset = 0;
        while (offset < data.size()) {
            size_t bytesSent;
            SocketError err = sock->Send(data.data() + offset, data.size() - offset, bytesSent);

            if (err == SocketError::WOULD_BLOCK) {
                // Can't send more now, re-queue remaining data for next cycle
                if (offset < data.size()) {
                    peer->QueuePartialSend(data, offset);
                }
                break;
            }

            if (err != SocketError::SUCCESS) {
                peer->RequestDisconnect(DisconnectReason::NETWORK_ERROR);
                return;
            }

            offset += bytesSent;
            peer->GetStats().nBytesSent += bytesSent;
            m_totalBytesSent.fetch_add(bytesSent);
        }

        peer->GetStats().nMessagesSent++;

        logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:ProcessSocketWrite",
            "Peer " + std::to_string(id) + " sent '" + msgOpt->header.GetCommand() +
            "' encrypted=" + std::to_string(data.size()) + " bytes");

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

    // Try to connect immediately (non-blocking) with MANUAL type
    CService service(addr, m_listenPort);
    if (service.IsValid()) {
        Connect(service, ConnectionType::MANUAL);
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

    // Get list of all peer addresses (connected or connecting) to avoid duplicates
    std::set<std::string> peerAddrs;
    auto peerIds = m_peerManager.GetPeerIds();
    for (PeerId id : peerIds) {
        auto* peer = m_peerManager.GetPeer(id);
        if (peer) {
            // Exclude all peers, not just connected - prevents multiple connection
            // attempts to the same address while previous attempt is still pending
            peerAddrs.insert(peer->GetAddress().ToString());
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

        // Skip if we already have a peer for this address (connected or connecting)
        if (peerAddrs.count(addr.ToString())) {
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
    size_t attempts = 0;
    constexpr size_t maxAttempts = 10;  // Prevent infinite loops on self-connections
    size_t outbound = GetOutboundCount();
    size_t target = static_cast<size_t>(m_options.nMaxOutbound);

    // If we're below target, try to make more connections
    while (outbound < target && attempts < maxAttempts) {
        ++attempts;
        // First, try to select from address book
        CAddress addr = SelectAddressToTry();

        if (!addr.IsValid()) {
            // No addresses available, try DNS seeds
            SeedFromDNS();
            addr = SelectAddressToTry();
        }

        if (!addr.IsValid()) {
            // Still no addresses, use hardcoded fixed seeds
            // Build set of addresses we already have peers for
            std::set<std::string> existingPeerAddrs;
            auto peerIds = m_peerManager.GetPeerIds();
            for (PeerId pid : peerIds) {
                auto* peer = m_peerManager.GetPeer(pid);
                if (peer) {
                    existingPeerAddrs.insert(peer->GetAddress().ToString());
                }
            }

            const auto& seeds = m_chainParams.vFixedSeeds;
            logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:MakeConnections",
                "Using fixed seeds, count=" + std::to_string(seeds.size()));

            // Try each seed, skipping ones we already have connections to
            int64_t now = GetTime();
            for (const auto& seed : seeds) {
                if (!seed.IsValid()) continue;

                // Skip if we already have a peer for this address
                if (existingPeerAddrs.count(seed.ToString())) {
                    continue;
                }

                // Skip self
                if (GetSelfConnectionDetector().ShouldRejectOutbound(static_cast<const CNetAddr&>(seed))) {
                    continue;
                }

                addr = CAddress(seed, NODE_NETWORK, now);
                logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:MakeConnections",
                    "Selected seed: " + seed.ToString());
                break;
            }
        }

        if (!addr.IsValid()) {
            break;  // No addresses to try
        }

        // Skip self-connections (check IP only - we connect to their port, not ours)
        if (GetSelfConnectionDetector().ShouldRejectOutbound(static_cast<const CNetAddr&>(addr))) {
            // Only log first self-connection skip to avoid spam
            if (attempts == 1) {
                logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:MaintainOutboundConnections",
                    "Skipping self-connection to " + addr.ToString());
            }
            continue;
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

void ConnectionManager::MaintenanceThreadFunc()
{
    logging::GetLogger().Info(logging::Category::NET, "connman.cpp:MaintenanceThreadFunc",
        "Mesh network maintenance thread started");

    while (m_maintenanceThreadRunning.load()) {
        // Sleep for maintenance interval
        std::this_thread::sleep_for(std::chrono::seconds(OUTBOUND_MAINTENANCE_INTERVAL));

        if (!m_maintenanceThreadRunning.load() || !m_running.load()) {
            break;
        }

        // 1. Maintain minimum outbound connections
        size_t outbound = GetOutboundCount();
        if (outbound < static_cast<size_t>(MIN_OUTBOUND_CONNECTIONS)) {
            logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:MaintenanceThreadFunc",
                "Outbound connections (" + std::to_string(outbound) +
                ") below minimum (" + std::to_string(MIN_OUTBOUND_CONNECTIONS) + "), attempting new connections");
            MaintainOutboundConnections();
        }

        // 2. Evict stale inbound connections if approaching limit
        size_t inbound = GetConnectionCount(ConnectionType::INBOUND);
        if (inbound >= static_cast<size_t>(INBOUND_EVICTION_THRESHOLD)) {
            logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:MaintenanceThreadFunc",
                "Inbound connections (" + std::to_string(inbound) +
                ") at eviction threshold, evicting stale connections");
            EvictStaleInbound();
        }

        // 3. Check handshake timeouts
        CheckHandshakeTimeouts();

        // 4. Process reconnection queue for added nodes
        ProcessReconnections();

        // 5. External IP consensus is established via RecordPeerReportedAddress
        // when we receive our address in VERSION messages (no action needed here)

        // 6. Cleanup disconnected peers
        CleanupDisconnectedPeers();
    }

    logging::GetLogger().Info(logging::Category::NET, "connman.cpp:MaintenanceThreadFunc",
        "Mesh network maintenance thread stopped");
}

void ConnectionManager::GracefulShutdown(int timeout_ms)
{
    logging::GetLogger().Info(logging::Category::NET, "connman.cpp:GracefulShutdown",
        "Initiating graceful shutdown");

    // 1. Broadcast GOODBYE to all peers
    BroadcastGoodbye();

    // 2. Flush all send queues (try to send pending messages)
    FlushSendQueues(timeout_ms);

    // 3. Regular stop
    Stop();

    logging::GetLogger().Info(logging::Category::NET, "connman.cpp:GracefulShutdown",
        "Graceful shutdown complete");
}

void ConnectionManager::BroadcastGoodbye()
{
    auto peerIds = m_peerManager.GetPeerIds();

    // Create GOODBYE message with empty payload
    CNetMessage goodbyeMsg(m_chainParams.pchMessageStart, msg::GOODBYE, std::vector<uint8_t>{});

    size_t sentCount = 0;
    for (PeerId id : peerIds) {
        auto* peer = m_peerManager.GetPeer(id);
        if (peer && peer->IsReady()) {
            if (SendMessage(id, goodbyeMsg)) {
                ++sentCount;
            }
        }
    }

    logging::GetLogger().Info(logging::Category::NET, "connman.cpp:BroadcastGoodbye",
        "Sent GOODBYE to " + std::to_string(sentCount) + " peers");
}

bool ConnectionManager::FlushSendQueues(int timeout_ms)
{
    auto startTime = std::chrono::steady_clock::now();
    auto timeout = std::chrono::milliseconds(timeout_ms);

    while (std::chrono::steady_clock::now() - startTime < timeout) {
        bool pendingData = false;

        auto peerIds = m_peerManager.GetPeerIds();
        for (PeerId id : peerIds) {
            auto* peer = m_peerManager.GetPeer(id);
            if (!peer) continue;

            // Check if peer has pending send data
            if (peer->HasPendingSendData()) {
                pendingData = true;
                ProcessSocketWrite(id);
            }
        }

        if (!pendingData) {
            // All queues flushed
            return true;
        }

        // Brief sleep to allow I/O
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }

    logging::GetLogger().Warning(logging::Category::NET, "connman.cpp:FlushSendQueues",
        "Timeout waiting for send queues to flush");
    return false;
}

size_t ConnectionManager::EvictStaleInbound(size_t count)
{
    auto stalePeers = GetStaleInboundPeers(STALE_CONNECTION_TIMEOUT);

    size_t evicted = 0;
    for (PeerId id : stalePeers) {
        if (evicted >= count) break;

        auto* peer = m_peerManager.GetPeer(id);
        if (peer) {
            logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:EvictStaleInbound",
                "Evicting stale inbound peer " + std::to_string(id) +
                " (" + peer->GetAddress().ToString() + ")");
            Disconnect(id, DisconnectReason::TOO_MANY_CONNECTIONS);
            ++evicted;
        }
    }

    if (evicted > 0) {
        logging::GetLogger().Info(logging::Category::NET, "connman.cpp:EvictStaleInbound",
            "Evicted " + std::to_string(evicted) + " stale inbound connections");
    }

    return evicted;
}

std::vector<PeerId> ConnectionManager::GetStaleInboundPeers(int64_t timeout) const
{
    std::vector<std::pair<PeerId, int64_t>> staleList;  // peer ID, seconds since last activity
    int64_t now = GetTime();

    auto peerIds = m_peerManager.GetPeerIds();
    for (PeerId id : peerIds) {
        auto* peer = m_peerManager.GetPeer(id);
        if (!peer || !peer->IsInbound() || !peer->IsReady()) continue;

        // Calculate time since last activity
        const auto& stats = peer->GetStats();
        int64_t lastActivity = std::max(stats.nLastRecv, stats.nLastSend);
        int64_t idleTime = now - lastActivity;

        if (idleTime > timeout) {
            staleList.push_back({id, idleTime});
        }
    }

    // Sort by staleness (longest idle first)
    std::sort(staleList.begin(), staleList.end(),
        [](const auto& a, const auto& b) { return a.second > b.second; });

    // Extract just the peer IDs
    std::vector<PeerId> result;
    result.reserve(staleList.size());
    for (const auto& [id, _] : staleList) {
        result.push_back(id);
    }

    return result;
}

bool ConnectionManager::HasExternalIPConsensus() const
{
    std::lock_guard<std::mutex> lock(m_localAddrMutex);
    for (const auto& [addr, count] : m_peerReportedAddresses) {
        if (count >= MIN_PEERS_FOR_IP_CONSENSUS) {
            return true;
        }
    }
    return false;
}

CNetAddr ConnectionManager::GetExternalIPFromConsensus() const
{
    std::lock_guard<std::mutex> lock(m_localAddrMutex);
    CService bestAddr;
    int bestCount = 0;

    for (const auto& [addr, count] : m_peerReportedAddresses) {
        if (count > bestCount && count >= MIN_PEERS_FOR_IP_CONSENSUS) {
            bestAddr = addr;
            bestCount = count;
        }
    }

    // bestCount > 0 implies bestCount >= MIN_PEERS_FOR_IP_CONSENSUS due to loop condition
    // NOLINTNEXTLINE(readability-simplify-boolean-expr) lgtm[cpp/constant-comparison]: bestCount can be 0 if map is empty
    if (bestCount > 0) {
        return static_cast<CNetAddr>(bestAddr);
    }
    return CNetAddr{};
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
                std::string peerAddr = peer->GetAddress().ToString();
                const auto& hs = peer->GetHandshakeState();
                logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:CheckHandshakeTimeouts",
                    "Peer " + std::to_string(id) + " (" + peerAddr + ") handshake timeout. " +
                    "verSent=" + (hs.versionSent.load() ? "Y" : "N") +
                    " verRecv=" + (hs.versionReceived.load() ? "Y" : "N") +
                    " verackSent=" + (hs.verackSent.load() ? "Y" : "N") +
                    " verackRecv=" + (hs.verackReceived.load() ? "Y" : "N") +
                    " transportReady=" + (peer->GetTransport().IsReady() ? "Y" : "N"));
                peer->RequestDisconnect(DisconnectReason::TIMEOUT_EXPIRED);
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

// ============================================================================
// Connection Type Management
// ============================================================================

size_t ConnectionManager::GetConnectionCount(ConnectionType type) const
{
    std::lock_guard<std::mutex> lock(m_connTypeMutex);
    size_t count = 0;
    for (const auto& [id, connType] : m_connectionTypes) {
        if (connType == type) {
            ++count;
        }
    }
    return count;
}

ConnectionType ConnectionManager::GetConnectionType(PeerId id) const
{
    std::lock_guard<std::mutex> lock(m_connTypeMutex);
    auto it = m_connectionTypes.find(id);
    if (it != m_connectionTypes.end()) {
        return it->second;
    }
    // Check if inbound
    auto peer = m_peerManager.GetPeer(id);
    if (peer && peer->IsInbound()) {
        return ConnectionType::INBOUND;
    }
    return ConnectionType::OUTBOUND_FULL_RELAY;  // Default
}

bool ConnectionManager::SupportsTransactionRelay(ConnectionType type)
{
    switch (type) {
        case ConnectionType::OUTBOUND_FULL_RELAY:
        case ConnectionType::MANUAL:
        case ConnectionType::INBOUND:
            return true;
        case ConnectionType::BLOCK_RELAY:
        case ConnectionType::FEELER:
        case ConnectionType::ANCHOR:
            return false;
        default:
            return false;
    }
}

bool ConnectionManager::SupportsAddressRelay(ConnectionType type)
{
    switch (type) {
        case ConnectionType::OUTBOUND_FULL_RELAY:
        case ConnectionType::INBOUND:
        case ConnectionType::ADDR_FETCH:
            return true;
        case ConnectionType::BLOCK_RELAY:
        case ConnectionType::MANUAL:
        case ConnectionType::FEELER:
        case ConnectionType::ANCHOR:
        case ConnectionType::PRIVATE_BROADCAST:
            return false;
        default:
            return false;
    }
}

// ============================================================================
// Feeler Connections
// ============================================================================

PeerId ConnectionManager::StartFeelerConnection()
{
    if (!CanStartFeeler()) {
        return -1;
    }

    // Select a random address to test
    CAddress addr = SelectAddressToTry();
    if (!addr.IsValid()) {
        return -1;
    }

    PeerId id = Connect(addr, ConnectionType::FEELER);
    if (id != -1) {
        m_currentFeeler.store(id);
        m_lastFeelerTime.store(GetTime());
    }

    return id;
}

bool ConnectionManager::CanStartFeeler() const
{
    // Check if enough time has passed since last feeler
    int64_t now = GetTime();
    if (now - m_lastFeelerTime.load() < FEELER_INTERVAL) {
        return false;
    }

    // Check if we already have an active feeler
    PeerId current = m_currentFeeler.load();
    if (current != -1) {
        auto peer = m_peerManager.GetPeer(current);
        if (peer && peer->IsConnected()) {
            return false;
        }
    }

    return true;
}

void ConnectionManager::OnFeelerComplete(PeerId id, bool success)
{
    if (m_currentFeeler.load() == id) {
        m_currentFeeler.store(-1);
    }

    // Mark address as good or bad based on success
    auto peer = m_peerManager.GetPeer(id);
    if (peer) {
        const CAddress& addr = peer->GetAddress();
        if (success) {
            // Address is reachable - could update AddrMan here
            logging::GetLogger().Debug(logging::Category::NET, "connman.cpp:OnFeelerComplete",
                "Feeler to " + addr.ToString() + " succeeded");
        }
    }

    // Disconnect the feeler
    Disconnect(id, DisconnectReason::REQUESTED);
}

void ConnectionManager::ScheduleFeeler()
{
    if (CanStartFeeler()) {
        StartFeelerConnection();
    }
}

void ConnectionManager::ProcessFeelerResult(PeerId id, bool reachable)
{
    OnFeelerComplete(id, reachable);
}

// ============================================================================
// Anchor Connections (Eclipse Attack Protection)
// ============================================================================

size_t ConnectionManager::LoadAnchors()
{
    if (m_options.dataDir.empty()) {
        return 0;
    }

    std::filesystem::path anchorsPath = m_options.dataDir / ANCHORS_FILENAME;
    if (!std::filesystem::exists(anchorsPath)) {
        return 0;
    }

    std::ifstream file(anchorsPath, std::ios::binary);
    if (!file) {
        return 0;
    }

    std::lock_guard<std::mutex> lock(m_anchorMutex);
    m_anchors.clear();

    size_t count = 0;
    std::string line;
    while (std::getline(file, line)) {
        // Trim whitespace
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) {
            line.pop_back();
        }
        if (line.empty()) continue;

        CService service(line, m_chainParams.nDefaultPort);
        if (service.IsValid()) {
            m_anchors.emplace_back(service, NODE_NETWORK, GetTime());
            ++count;
        }
    }

    return count;
}

bool ConnectionManager::SaveAnchors() const
{
    if (m_options.dataDir.empty()) {
        return false;
    }

    std::filesystem::path anchorsPath = m_options.dataDir / ANCHORS_FILENAME;

    // Collect current anchor candidates
    auto candidates = SelectAnchorCandidates();
    if (candidates.empty()) {
        return true;  // Nothing to save
    }

    std::ofstream file(anchorsPath);
    if (!file) {
        return false;
    }

    for (const auto& addr : candidates) {
        file << addr.ToString() << '\n';
    }

    return file.good();
}

std::vector<CAddress> ConnectionManager::GetAnchors() const
{
    std::lock_guard<std::mutex> lock(m_anchorMutex);
    return m_anchors;
}

void ConnectionManager::ClearAnchors()
{
    std::lock_guard<std::mutex> lock(m_anchorMutex);
    m_anchors.clear();

    // Also delete the file
    if (!m_options.dataDir.empty()) {
        std::filesystem::path anchorsPath = m_options.dataDir / ANCHORS_FILENAME;
        std::filesystem::remove(anchorsPath);
    }
}

void ConnectionManager::UpdateAnchors()
{
    // Save anchors periodically
    int64_t now = GetTime();
    if (now - m_lastAnchorSave > 60 * 60) {  // Every hour
        SaveAnchors();
        m_lastAnchorSave = now;
    }
}

std::vector<CAddress> ConnectionManager::SelectAnchorCandidates() const
{
    std::vector<CAddress> candidates;

    // Select block-relay-only connections as anchor candidates
    std::lock_guard<std::mutex> lock(m_connTypeMutex);
    for (const auto& [id, connType] : m_connectionTypes) {
        if (connType == ConnectionType::BLOCK_RELAY || connType == ConnectionType::ANCHOR) {
            auto peer = m_peerManager.GetPeer(id);
            if (peer && peer->IsReady()) {
                candidates.push_back(peer->GetAddress());
                if (candidates.size() >= static_cast<size_t>(m_options.nMaxAnchor)) {
                    break;
                }
            }
        }
    }

    return candidates;
}

// ============================================================================
// Local Address Discovery
// ============================================================================

bool ConnectionManager::AddLocalAddress(const CService& addr, LocalAddressScore score)
{
    if (!addr.IsValid() || addr.IsLocal()) {
        return false;
    }

    std::lock_guard<std::mutex> lock(m_localAddrMutex);

    // Check if already present
    for (auto& local : m_localAddresses) {
        if (local.address == addr) {
            // Update score if better
            if (static_cast<int>(score) > static_cast<int>(local.score)) {
                local.score = score;
            }
            local.nLastSeen = GetTime();
            return true;
        }
    }

    // Add new
    LocalAddress local;
    local.address = addr;
    local.score = score;
    local.nLastSeen = GetTime();
    local.nPort = addr.GetPort();
    m_localAddresses.push_back(local);

    return true;
}

void ConnectionManager::RemoveLocalAddress(const CService& addr)
{
    std::lock_guard<std::mutex> lock(m_localAddrMutex);
    m_localAddresses.erase(
        std::remove_if(m_localAddresses.begin(), m_localAddresses.end(),
            [&addr](const LocalAddress& local) {
                return local.address == addr;
            }),
        m_localAddresses.end());
}

CService ConnectionManager::GetLocalAddress(const CNetAddr& peerAddr) const
{
    std::lock_guard<std::mutex> lock(m_localAddrMutex);

    if (m_localAddresses.empty()) {
        return CService();
    }

    // Find best matching address
    // Prefer addresses that are reachable from the peer's network
    const LocalAddress* best = nullptr;
    int bestScore = -1;

    for (const auto& local : m_localAddresses) {
        int score = static_cast<int>(local.score);

        // Prefer same network type
        if (local.address.GetNetwork() == peerAddr.GetNetwork()) {
            score += 10;
        }

        // Prefer routable addresses
        if (local.address.IsRoutable()) {
            score += 5;
        }

        if (score > bestScore) {
            bestScore = score;
            best = &local;
        }
    }

    return best ? best->address : CService();
}

std::vector<LocalAddress> ConnectionManager::GetLocalAddresses() const
{
    std::lock_guard<std::mutex> lock(m_localAddrMutex);
    return m_localAddresses;
}

bool ConnectionManager::IsLocalAddress(const CService& addr) const
{
    std::lock_guard<std::mutex> lock(m_localAddrMutex);
    for (const auto& local : m_localAddresses) {
        if (local.address == addr) {
            return true;
        }
    }
    return false;
}

void ConnectionManager::DiscoverLocalAddresses()
{
    // 1. Add explicitly bound addresses
    for (const auto& bind : m_options.vBindAddrs) {
        if (bind.IsRoutable()) {
            AddLocalAddress(bind, LocalAddressScore::BIND);
        }
    }

    // 2. Enumerate network interfaces using getifaddrs()
#if defined(__linux__) || defined(__APPLE__) || defined(__FreeBSD__)
    struct ifaddrs* ifap = nullptr;
    if (getifaddrs(&ifap) == 0) {
        for (struct ifaddrs* ifa = ifap; ifa != nullptr; ifa = ifa->ifa_next) {
            if (ifa->ifa_addr == nullptr) continue;

            // Skip loopback and down interfaces
            if ((ifa->ifa_flags & IFF_LOOPBACK) || !(ifa->ifa_flags & IFF_UP)) {
                continue;
            }

            CService addr;
            if (ifa->ifa_addr->sa_family == AF_INET) {
                struct sockaddr_in* sin = reinterpret_cast<struct sockaddr_in*>(ifa->ifa_addr);
                addr = CService(*sin);
                addr.SetPort(m_listenPort);
            } else if (ifa->ifa_addr->sa_family == AF_INET6) {
                struct sockaddr_in6* sin6 = reinterpret_cast<struct sockaddr_in6*>(ifa->ifa_addr);
                addr = CService(*sin6);
                addr.SetPort(m_listenPort);
            } else {
                continue;
            }

            if (addr.IsRoutable()) {
                AddLocalAddress(addr, LocalAddressScore::IF);
            }
        }
        freeifaddrs(ifap);
    }
#endif

    // Note: NAT-PMP and UPnP external address discovery is handled separately
    // by the port mapping modules when they initialize. Those modules should call
    // AddLocalAddress() and m_selfConnDetector.AddExternalAddress() when they
    // discover external IPs.
}

void ConnectionManager::RecordPeerReportedAddress(const CService& addr, PeerId fromPeer)
{
    if (!addr.IsValid() || !addr.IsRoutable()) {
        return;
    }

    std::lock_guard<std::mutex> lock(m_localAddrMutex);
    m_peerReportedAddresses[addr]++;

    // If multiple peers report the same address, it's likely our external IP
    if (m_peerReportedAddresses[addr] >= 3) {
        // Check if already in local addresses
        bool found = false;
        for (const auto& local : m_localAddresses) {
            if (local.address == addr) {
                found = true;
                break;
            }
        }

        if (!found) {
            LocalAddress local;
            local.address = addr;
            local.score = LocalAddressScore::IF;  // Learned from peers
            local.nLastSeen = GetTime();
            local.nPort = addr.GetPort();
            m_localAddresses.push_back(local);

            logging::GetLogger().Info(logging::Category::NET, "connman.cpp:RecordPeerReportedAddress",
                "Discovered external address: " + addr.ToString());
        }
    }
}

void ConnectionManager::UpdateLocalAddressTimestamps()
{
    int64_t now = GetTime();
    std::lock_guard<std::mutex> lock(m_localAddrMutex);

    // Remove stale addresses
    m_localAddresses.erase(
        std::remove_if(m_localAddresses.begin(), m_localAddresses.end(),
            [now](const LocalAddress& local) {
                // Keep addresses seen in the last 24 hours
                return (now - local.nLastSeen) > LOCAL_ADDRESS_REFRESH_INTERVAL;
            }),
        m_localAddresses.end());
}

bool ConnectionManager::IsReachableFromPeer(const CService& addr, const CNetAddr& peerAddr) const
{
    // Same network type is generally reachable
    if (addr.GetNetwork() == peerAddr.GetNetwork()) {
        return true;
    }

    // IPv4 can reach IPv4-compatible IPv6
    if (peerAddr.IsIPv4() && addr.IsIPv4MappedIPv6()) {
        return true;
    }

    return false;
}

// ============================================================================
// Proxy Support
// ============================================================================

PeerId ConnectionManager::ConnectThroughProxy(const CService& target, const ProxySettings& proxy,
                                              ConnectionType connType)
{
    // For now, just connect directly
    // Full proxy implementation would:
    // 1. Connect to proxy
    // 2. Send SOCKS5 handshake
    // 3. Request connection to target
    return Connect(target, connType);
}

std::optional<ProxySettings> ConnectionManager::GetProxy(Network netType) const
{
    switch (netType) {
        case Network::ONION:
            // Prefer onion-specific proxy, fall back to general proxy
            if (m_options.onionProxy.has_value()) {
                return m_options.onionProxy;
            }
            return m_options.proxy;
        case Network::I2P:
            // Prefer I2P-specific proxy, fall back to general proxy
            if (m_options.i2pProxy.has_value()) {
                return m_options.i2pProxy;
            }
            return m_options.proxy;
        default:
            return m_options.proxy;
    }
}

bool ConnectionManager::HasProxy(Network netType) const
{
    return GetProxy(netType).has_value();
}

// ============================================================================
// Upload Rate Limiting
// ============================================================================

bool ConnectionManager::CanSend() const
{
    return m_currentUploadRate.load() < m_options.nMaxUploadBytesPerSec;
}

uint64_t ConnectionManager::GetUploadRate() const
{
    return m_currentUploadRate.load();
}

void ConnectionManager::RecordBytesSent(size_t bytes)
{
    int64_t now = GetTime();

    std::lock_guard<std::mutex> lock(m_uploadMutex);
    m_uploadHistory.emplace_back(now, bytes);

    // Prune old entries and calculate rate
    PruneUploadHistory();
}

void ConnectionManager::UpdateUploadRate()
{
    std::lock_guard<std::mutex> lock(m_uploadMutex);
    PruneUploadHistory();
}

void ConnectionManager::PruneUploadHistory()
{
    // Remove entries older than 1 second
    int64_t cutoff = GetTime() - 1;

    while (!m_uploadHistory.empty() && m_uploadHistory.front().first < cutoff) {
        m_uploadHistory.pop_front();
    }

    // Calculate current rate
    uint64_t totalBytes = 0;
    for (const auto& entry : m_uploadHistory) {
        totalBytes += entry.second;
    }
    m_currentUploadRate.store(totalBytes);
}

// ============================================================================
// Peer Persistence (peers.dat)
// ============================================================================

bool ConnectionManager::SavePeers() const
{
    if (m_options.dataDir.empty()) {
        return false;
    }

    std::filesystem::path peersPath = m_options.dataDir / PEERS_FILENAME;

    std::lock_guard<std::mutex> lock(m_addrMutex);

    std::ofstream file(peersPath);
    if (!file) {
        return false;
    }

    // Simple format: one address per line with timestamp
    for (const auto& addr : m_addressBook) {
        file << addr.ToString() << " " << addr.nTime << '\n';
    }

    return file.good();
}

size_t ConnectionManager::LoadPeers()
{
    if (m_options.dataDir.empty()) {
        return 0;
    }

    std::filesystem::path peersPath = m_options.dataDir / PEERS_FILENAME;
    if (!std::filesystem::exists(peersPath)) {
        return 0;
    }

    std::ifstream file(peersPath);
    if (!file) {
        return 0;
    }

    std::lock_guard<std::mutex> lock(m_addrMutex);

    size_t count = 0;
    std::string line;
    while (std::getline(file, line)) {
        // Parse "address timestamp"
        std::istringstream iss(line);
        std::string addrStr;
        int64_t timestamp = 0;
        iss >> addrStr >> timestamp;

        if (addrStr.empty()) continue;

        CService service(addrStr, m_chainParams.nDefaultPort);
        if (service.IsValid() && service.IsRoutable()) {
            CAddress addr(service, NODE_NETWORK, timestamp > 0 ? timestamp : GetTime());
            m_addressBook.push_back(addr);
            ++count;
        }
    }

    return count;
}

std::filesystem::path ConnectionManager::GetPeersPath() const
{
    if (m_options.dataDir.empty()) {
        return {};
    }
    return m_options.dataDir / PEERS_FILENAME;
}

void ConnectionManager::SchedulePeersDump()
{
    int64_t now = GetTime();
    if (now - m_lastPeersDump.load() >= PEERS_DUMP_INTERVAL) {
        m_lastPeersDump.store(now);
        SavePeers();
    }
}

void ConnectionManager::DumpPeersIfNeeded()
{
    SchedulePeersDump();
}

// ============================================================================
// Network Diversity
// ============================================================================

size_t ConnectionManager::GetNetworkGroupCount() const
{
    return m_netGroupManager.GetGroupCount();
}

bool ConnectionManager::WouldImproveDiversity(const CNetAddr& addr) const
{
    // Get the group ID for this address
    uint64_t groupId = m_netGroupManager.GetGroup(addr);

    // Check if we already have outbound connections in this group
    size_t existingCount = m_netGroupManager.GetOutboundCountForGroup(groupId);

    // If we have no outbound connections in this group, it would improve diversity
    if (existingCount == 0) {
        return true;
    }

    // Also check if we have few groups overall - more groups = better diversity
    size_t totalGroups = m_netGroupManager.GetOutboundGroupCount();
    size_t totalOutbound = m_peerManager.GetOutboundCount();

    // If we have fewer groups than half our outbound connections, prefer new groups
    // At this point existingCount > 0, so adding to this group won't improve diversity
    if (totalOutbound > 0 && totalGroups < (totalOutbound / 2 + 1)) {
        return false;
    }

    // We have enough group diversity, allow connections to existing groups
    return false;
}

int ConnectionManager::GetDiversityScore() const
{
    // Calculate diversity based on:
    // 1. Number of unique network groups
    // 2. Distribution across IPv4/IPv6/Tor/I2P
    // 3. Geographic distribution (if available)

    size_t totalPeers = m_peerManager.GetPeerCount();
    if (totalPeers == 0) {
        return 0;
    }

    size_t groups = GetNetworkGroupCount();
    size_t ipv4 = 0, ipv6 = 0, onion = 0, i2p = 0;

    auto peerIds = m_peerManager.GetPeerIds();
    for (PeerId id : peerIds) {
        auto peer = m_peerManager.GetPeer(id);
        if (!peer) continue;

        const auto& addr = peer->GetAddress();
        switch (addr.GetNetwork()) {
            case Network::IPV4: ++ipv4; break;
            case Network::IPV6: ++ipv6; break;
            case Network::ONION: ++onion; break;
            case Network::I2P: ++i2p; break;
            default: break;
        }
    }

    // Score calculation (simplified)
    int score = 0;

    // Network groups (max 50 points)
    score += std::min(50, static_cast<int>(groups * 5));

    // Network type diversity (max 50 points)
    int networkTypes = (ipv4 > 0 ? 1 : 0) + (ipv6 > 0 ? 1 : 0) +
                       (onion > 0 ? 1 : 0) + (i2p > 0 ? 1 : 0);
    score += networkTypes * 12;

    return std::min(100, score);
}

// ============================================================================
// DNS Seeding
// ============================================================================

void ConnectionManager::ThrottledDNSSeed()
{
    if (!ShouldQueryDNSSeeds()) {
        return;
    }

    m_lastDNSSeedTime.store(GetTime());
    SeedFromDNS();
    m_dnsSeedDone.store(true);
}

bool ConnectionManager::ShouldQueryDNSSeeds() const
{
    // Don't query if we already did
    if (m_dnsSeedDone.load()) {
        return false;
    }

    int64_t now = GetTime();
    int64_t startTime = m_startTime;

    // Wait initial delay
    if (now - startTime < DNS_SEED_DELAY_INITIAL) {
        return false;
    }

    // If we have many addresses, delay longer
    {
        std::lock_guard<std::mutex> lock(m_addrMutex);
        if (m_addressBook.size() >= DNS_SEED_DELAY_PEER_THRESHOLD) {
            // Wait longer if we have many addresses
            if (now - startTime < 60) {  // Wait 60 seconds if many addresses
                return false;
            }
        }
    }

    return true;
}

// ============================================================================
// Address Response Caching (Privacy)
// ============================================================================

std::vector<CAddress> ConnectionManager::GetCachedAddrResponse(const Peer& peer)
{
    // Generate cache key from network type + local socket
    // This prevents cross-network address scraping attacks
    uint64_t cacheKey = static_cast<uint64_t>(peer.GetAddress().GetNetwork());
    cacheKey ^= static_cast<uint64_t>(peer.GetId()) << 16;  // Include peer-specific info

    std::lock_guard<std::mutex> lock(m_addrCacheMutex);

    auto it = m_addrResponseCaches.find(cacheKey);
    int64_t now = GetTime();

    // Check if cache exists and is not expired
    if (it != m_addrResponseCaches.end() && it->second.m_cache_entry_expiration > now) {
        return it->second.m_addrs_response_cache;
    }

    // Build new cache entry
    CachedAddrResponse cache;
    cache.m_cache_entry_expiration = now + ADDR_RESPONSE_CACHE_EXPIRY;

    // Get addresses from address book, limiting to max cache size
    {
        std::lock_guard<std::mutex> addrLock(m_addrMutex);
        size_t count = std::min(m_addressBook.size(), MAX_ADDR_RESPONSE_CACHE_SIZE);
        cache.m_addrs_response_cache.reserve(count);

        for (size_t i = 0; i < count; i++) {
            cache.m_addrs_response_cache.push_back(m_addressBook[i]);
        }
    }

    // Store in cache
    m_addrResponseCaches[cacheKey] = std::move(cache);

    return m_addrResponseCaches[cacheKey].m_addrs_response_cache;
}

void ConnectionManager::ClearAddrResponseCaches()
{
    std::lock_guard<std::mutex> lock(m_addrCacheMutex);
    m_addrResponseCaches.clear();
}

// ============================================================================
// Per-Network Connection Counts
// ============================================================================

size_t ConnectionManager::GetNetworkConnectionCount(Network network) const
{
    std::lock_guard<std::mutex> lock(m_networkCountsMutex);
    size_t idx = static_cast<size_t>(network);
    if (idx >= m_networkConnCounts.size()) {
        return 0;
    }
    return m_networkConnCounts[idx];
}

void ConnectionManager::UpdateNetworkConnectionCount(Network network, int delta)
{
    std::lock_guard<std::mutex> lock(m_networkCountsMutex);
    size_t idx = static_cast<size_t>(network);
    if (idx >= m_networkConnCounts.size()) {
        return;
    }

    if (delta > 0) {
        m_networkConnCounts[idx] += static_cast<size_t>(delta);
    } else if (delta < 0 && m_networkConnCounts[idx] >= static_cast<size_t>(-delta)) {
        m_networkConnCounts[idx] -= static_cast<size_t>(-delta);
    } else {
        m_networkConnCounts[idx] = 0;
    }
}

// ============================================================================
// Reconnection Queue
// ============================================================================

void ConnectionManager::QueueReconnection(const CAddress& addr, ConnectionType connType)
{
    std::lock_guard<std::mutex> lock(m_reconnectionsMutex);
    m_reconnections.push_back({addr, connType});
}

void ConnectionManager::ProcessReconnections()
{
    std::list<ReconnectionInfo> toProcess;

    {
        std::lock_guard<std::mutex> lock(m_reconnectionsMutex);
        std::swap(toProcess, m_reconnections);
    }

    for (const auto& recon : toProcess) {
        // Attempt reconnection
        Connect(recon.addr, recon.connType);
    }
}

// ============================================================================
// NodesSnapshot Implementation
// ============================================================================

ConnectionManager::NodesSnapshot::NodesSnapshot(const ConnectionManager& connman, bool shuffle)
{
    m_peerIds = connman.GetPeerIds();

    if (shuffle && m_peerIds.size() > 1) {
        // Simple Fisher-Yates shuffle
        for (size_t i = m_peerIds.size() - 1; i > 0; --i) {
            size_t j = static_cast<size_t>(GetRandNonce()) % (i + 1);
            std::swap(m_peerIds[i], m_peerIds[j]);
        }
    }
}

// ============================================================================
// Node Count and Stats
// ============================================================================

size_t ConnectionManager::GetNodeCount(PeerDirection direction) const
{
    size_t count = 0;
    auto peerIds = m_peerManager.GetPeerIds();

    std::lock_guard<std::mutex> lock(m_connTypeMutex);
    for (PeerId id : peerIds) {
        auto it = m_connectionTypes.find(id);
        if (it == m_connectionTypes.end()) continue;

        bool isInbound = (it->second == ConnectionType::INBOUND);
        switch (direction) {
            case PeerDirection::INBOUND:
                if (isInbound) ++count;
                break;
            case PeerDirection::OUTBOUND:
                if (!isInbound) ++count;
                break;
            case PeerDirection::BOTH:
                ++count;
                break;
        }
    }
    return count;
}

void ConnectionManager::GetNodeStats(std::vector<CNodeStats>& vstats) const
{
    vstats.clear();

    // Copy connection types while holding its mutex to avoid holding two mutexes
    std::map<PeerId, ConnectionType> connTypes;
    {
        std::lock_guard<std::mutex> lock(m_connTypeMutex);
        connTypes = m_connectionTypes;
    }

    // Use ForEachPeer to safely iterate - it holds the peer mutex for the duration
    // This prevents peers from being destroyed while we're accessing them
    m_peerManager.ForEachPeer([&vstats, &connTypes](const Peer& peer) {
        const PeerStats& peerStats = peer.GetStats();
        PeerId id = peer.GetId();

        CNodeStats stats;
        stats.nodeid = id;
        stats.addr = peer.GetAddress();
        stats.network = peer.GetAddress().GetNetwork();
        stats.nTimeConnected = peer.GetConnectTime();
        stats.addrName = peer.GetAddress().ToString();
        stats.nVersion = peerStats.nVersion;
        stats.strSubVer = peerStats.strSubVer;
        stats.nSendBytes = peerStats.nBytesSent;
        stats.nRecvBytes = peerStats.nBytesRecv;
        stats.nServices = peerStats.nServices;
        stats.nStartingHeight = peerStats.nStartingHeight;
        stats.nLastSend = peerStats.nLastSend;
        stats.nLastRecv = peerStats.nLastRecv;
        stats.dPingTime = static_cast<double>(peerStats.nPingTime) / 1e6;
        stats.dMinPing = static_cast<double>(peerStats.nMinPingTime) / 1e6;

        auto it = connTypes.find(id);
        if (it != connTypes.end()) {
            stats.connType = it->second;
            stats.fInbound = (it->second == ConnectionType::INBOUND);
        }

        vstats.push_back(stats);
        return true;  // Continue iteration
    });
}

// ============================================================================
// Disconnect Overloads
// ============================================================================

bool ConnectionManager::DisconnectNode(const std::string& node)
{
    CService service(node, m_chainParams.nDefaultPort);
    if (!service.IsValid()) return false;

    // Find the peer ID while holding the mutex, then disconnect outside the mutex
    PeerId targetId = -1;
    m_peerManager.ForEachPeer([&targetId, &service](const Peer& peer) {
        if (peer.GetAddress() == service) {
            targetId = peer.GetId();
            return false;  // Stop iteration
        }
        return true;  // Continue iteration
    });

    if (targetId != -1) {
        Disconnect(targetId, DisconnectReason::REQUESTED);
        return true;
    }
    return false;
}

size_t ConnectionManager::DisconnectNode(const CSubNet& subnet)
{
    size_t count = 0;
    auto peerIds = m_peerManager.GetPeerIds();

    for (PeerId id : peerIds) {
        auto peer = m_peerManager.GetPeer(id);
        if (peer && subnet.Match(peer->GetAddress())) {
            Disconnect(id, DisconnectReason::REQUESTED);
            ++count;
        }
    }
    return count;
}

size_t ConnectionManager::DisconnectNode(const CNetAddr& addr)
{
    size_t count = 0;
    auto peerIds = m_peerManager.GetPeerIds();

    for (PeerId id : peerIds) {
        auto peer = m_peerManager.GetPeer(id);
        if (peer) {
            CNetAddr peerAddr = peer->GetAddress();
            if (peerAddr == addr) {
                Disconnect(id, DisconnectReason::REQUESTED);
                ++count;
            }
        }
    }
    return count;
}

// ============================================================================
// Self-Connection Detection
// ============================================================================

bool ConnectionManager::CheckIncomingNonce(uint64_t nonce) const
{
    if (nonce == 0) return false;
    if (nonce == m_localNonce) return true;

    std::lock_guard<std::mutex> lock(m_outboundNoncesMutex);
    return m_outboundNonces.count(nonce) > 0;
}

// ============================================================================
// Deterministic Randomization
// ============================================================================

std::pair<uint64_t, uint64_t> ConnectionManager::GetDeterministicRandomizer(uint64_t id) const
{
    // Mix our local nonce with the provided id to create deterministic but unpredictable keys
    uint64_t k0 = m_localNonce ^ (id * 0x9e3779b97f4a7c15ULL);
    uint64_t k1 = m_localNonce ^ ((id + 1) * 0x9e3779b97f4a7c15ULL);
    return {k0, k1};
}

// ============================================================================
// Peer Iteration
// ============================================================================

bool ConnectionManager::ForNode(PeerId id, std::function<bool(Peer*)> func)
{
    auto peer = m_peerManager.GetPeer(id);
    if (!peer) return false;
    return func(peer);
}

bool ConnectionManager::ForNode(PeerId id, std::function<bool(const Peer*)> func) const
{
    auto peer = m_peerManager.GetPeer(id);
    if (!peer) return false;
    return func(peer);
}

void ConnectionManager::ForEachNode(std::function<void(Peer*)> func)
{
    auto peerIds = m_peerManager.GetPeerIds();
    for (PeerId id : peerIds) {
        auto peer = m_peerManager.GetPeer(id);
        if (peer && peer->IsReady()) {
            func(peer);
        }
    }
}

void ConnectionManager::ForEachNode(std::function<void(const Peer*)> func) const
{
    auto peerIds = m_peerManager.GetPeerIds();
    for (PeerId id : peerIds) {
        auto peer = m_peerManager.GetPeer(id);
        if (peer && peer->IsReady()) {
            func(peer);
        }
    }
}

// ============================================================================
// Upload Target Management
// ============================================================================

bool ConnectionManager::OutboundTargetReached(bool historicalBlockServingLimit) const
{
    if (m_maxOutboundTarget == 0) return false;  // Unlimited

    uint64_t cycleStart = m_outboundCycleStartTime.load();
    uint64_t now = static_cast<uint64_t>(GetTime());

    // Check if we're in a new cycle
    if (now - cycleStart >= UPLOAD_TARGET_CYCLE_SECONDS) {
        return false;  // New cycle starts
    }

    uint64_t bytesSent = m_outboundCycleBytesSent.load();

    if (historicalBlockServingLimit) {
        // Allow 50% more for serving historical blocks
        return bytesSent >= (m_maxOutboundTarget * 3 / 2);
    }

    return bytesSent >= m_maxOutboundTarget;
}

uint64_t ConnectionManager::GetOutboundTargetBytesLeft() const
{
    if (m_maxOutboundTarget == 0) return UINT64_MAX;  // Unlimited

    uint64_t bytesSent = m_outboundCycleBytesSent.load();
    if (bytesSent >= m_maxOutboundTarget) return 0;

    return m_maxOutboundTarget - bytesSent;
}

int64_t ConnectionManager::GetMaxOutboundTimeLeftInCycle() const
{
    uint64_t cycleStart = m_outboundCycleStartTime.load();
    int64_t now = GetTime();
    int64_t elapsed = now - static_cast<int64_t>(cycleStart);

    if (elapsed >= UPLOAD_TARGET_CYCLE_SECONDS) {
        return 0;
    }

    return UPLOAD_TARGET_CYCLE_SECONDS - elapsed;
}

// ============================================================================
// Message Handler
// ============================================================================

void ConnectionManager::WakeMessageHandler()
{
    std::lock_guard<std::mutex> lock(m_msgHandlerMutex);
    m_msgHandlerCondVar.notify_one();
}

// ============================================================================
// Inactivity Checks
// ============================================================================

bool ConnectionManager::ShouldRunInactivityChecks(PeerId id) const
{
    std::lock_guard<std::mutex> lock(m_connTypeMutex);
    auto it = m_connectionTypes.find(id);
    if (it == m_connectionTypes.end()) return true;

    // Don't run inactivity checks on block-relay-only peers during sync
    // They may be idle but still valuable for block propagation
    if (it->second == ConnectionType::BLOCK_RELAY ||
        it->second == ConnectionType::ANCHOR) {
        // Could check IBD state here
        return true;  // Run checks anyway for now
    }

    return true;
}

bool ConnectionManager::MultipleManualOrFullOutboundConns(Network net) const
{
    int count = 0;
    auto peerIds = m_peerManager.GetPeerIds();

    std::lock_guard<std::mutex> lock(m_connTypeMutex);
    for (PeerId id : peerIds) {
        auto it = m_connectionTypes.find(id);
        if (it == m_connectionTypes.end()) continue;

        if (it->second == ConnectionType::MANUAL ||
            it->second == ConnectionType::OUTBOUND_FULL_RELAY) {
            auto peer = m_peerManager.GetPeer(id);
            if (peer && peer->GetAddress().GetNetwork() == net) {
                ++count;
                if (count >= 2) return true;
            }
        }
    }
    return false;
}

// ============================================================================
// Added Node Management (Extended)
// ============================================================================

bool ConnectionManager::AddNode(const AddedNodeParams& params)
{
    return AddNode(params.strAddedNode);
}

bool ConnectionManager::AddedNodesContain(const CAddress& addr) const
{
    std::string addrStr = addr.ToString();

    std::lock_guard<std::mutex> lock(m_addedNodesMutex);
    for (const auto& node : m_addedNodes) {
        CService service(node, m_chainParams.nDefaultPort);
        if (service == addr) return true;
    }
    return false;
}

std::vector<AddedNodeInfo> ConnectionManager::GetAddedNodeInfo(bool include_connected) const
{
    std::vector<AddedNodeInfo> result;

    std::lock_guard<std::mutex> lock(m_addedNodesMutex);
    for (const auto& node : m_addedNodes) {
        AddedNodeInfo info;
        info.strAddedNode = node;

        CService service(node, m_chainParams.nDefaultPort);
        info.resolvedAddress = service;

        // Check if connected
        auto peerIds = m_peerManager.GetPeerIds();
        for (PeerId id : peerIds) {
            auto peer = m_peerManager.GetPeer(id);
            if (peer && peer->GetAddress() == service) {
                info.fConnected = true;
                std::lock_guard<std::mutex> ctLock(m_connTypeMutex);
                auto it = m_connectionTypes.find(id);
                info.fInbound = (it != m_connectionTypes.end() &&
                                 it->second == ConnectionType::INBOUND);
                break;
            }
        }

        if (include_connected || !info.fConnected) {
            result.push_back(info);
        }
    }

    return result;
}

bool ConnectionManager::AddConnection(const std::string& address, ConnectionType conn_type)
{
    CService service(address, m_chainParams.nDefaultPort);
    if (!service.IsValid()) return false;

    // INTcoin only supports V2 (post-quantum encrypted) transport
    PeerId id = Connect(service, conn_type);
    return id != -1;
}

// ============================================================================
// Extra Outbound Connection Counting
// ============================================================================

size_t ConnectionManager::GetFullOutboundConnCount() const
{
    return GetConnectionCount(ConnectionType::OUTBOUND_FULL_RELAY);
}

size_t ConnectionManager::GetExtraFullOutboundCount() const
{
    size_t current = GetFullOutboundConnCount();
    size_t target = static_cast<size_t>(m_options.nMaxOutbound);
    return current > target ? current - target : 0;
}

size_t ConnectionManager::GetExtraBlockRelayCount() const
{
    size_t current = GetConnectionCount(ConnectionType::BLOCK_RELAY);
    size_t target = static_cast<size_t>(m_options.nMaxBlockRelayOnly);
    return current > target ? current - target : 0;
}

// ============================================================================
// Global Helper Functions
// ============================================================================

void Discover(ConnectionManager& connman)
{
    connman.DiscoverLocalAddresses();
}

// ============================================================================
// I2P Session Pool Management
// ============================================================================

bool ConnectionManager::InitializeI2P(const I2PSessionManager::Config& config)
{
    std::lock_guard<std::mutex> lock(m_i2pSessionsMutex);

    if (m_i2pSessionManager && m_i2pSessionManager->IsRunning()) {
        return true;  // Already initialized
    }

    m_i2pSessionManager = std::make_unique<I2PSessionManager>();
    if (!m_i2pSessionManager->Initialize(config)) {
        logging::GetLogger().Error(logging::Category::NET,
            "ConnectionManager::InitializeI2P",
            "Failed to initialize I2P session manager");
        m_i2pSessionManager.reset();
        return false;
    }

    if (!m_i2pSessionManager->Start()) {
        logging::GetLogger().Error(logging::Category::NET,
            "ConnectionManager::InitializeI2P",
            "Failed to start I2P session manager");
        m_i2pSessionManager.reset();
        return false;
    }

    logging::GetLogger().Info(logging::Category::NET,
        "ConnectionManager::InitializeI2P",
        "I2P session manager initialized successfully");
    return true;
}

bool ConnectionManager::IsI2PEnabled() const
{
    std::lock_guard<std::mutex> lock(m_i2pSessionsMutex);
    return m_i2pSessionManager && m_i2pSessionManager->IsRunning();
}

I2PDestination ConnectionManager::GetI2PDestination() const
{
    std::lock_guard<std::mutex> lock(m_i2pSessionsMutex);
    if (m_i2pSessionManager && m_i2pSessionManager->IsRunning()) {
        return m_i2pSessionManager->GetDestination();
    }
    return I2PDestination();
}

ConnectionManager::I2PPoolInfo ConnectionManager::GetI2PPoolInfo() const
{
    std::lock_guard<std::mutex> lock(m_i2pSessionsMutex);

    I2PPoolInfo info;
    info.sessionsCreated = m_i2pPoolStats.sessionsCreated;
    info.sessionsReused = m_i2pPoolStats.sessionsReused;
    info.sessionsExpired = m_i2pPoolStats.sessionsExpired;
    info.currentPoolSize = m_unusedI2PSessions.size();
    info.maxPoolSize = MAX_UNUSED_I2P_SESSIONS;
    info.isRunning = m_i2pSessionManager && m_i2pSessionManager->IsRunning();

    return info;
}

void ConnectionManager::PrewarmI2PSessions(size_t count)
{
    std::lock_guard<std::mutex> lock(m_i2pSessionsMutex);

    if (!m_i2pSessionManager || !m_i2pSessionManager->IsRunning()) {
        return;
    }

    // Limit prewarming to available pool slots
    size_t available = MAX_UNUSED_I2P_SESSIONS - m_unusedI2PSessions.size();
    count = std::min(count, available);

    for (size_t i = 0; i < count; ++i) {
        auto session = std::make_unique<SAMSession>();

        // Initialize session with SAM router
        if (m_options.i2pProxy) {
            auto result = session->Connect(
                static_cast<const CNetAddr&>(m_options.i2pProxy->proxy).ToString(),
                m_options.i2pProxy->proxy.GetPort());

            if (result == SAMResult::OK) {
                std::string sessionId = "intcoin_pool_" + std::to_string(m_i2pPoolStats.sessionsCreated++);
                result = session->CreateSession(sessionId);

                if (result == SAMResult::OK) {
                    m_unusedI2PSessions.push_back(std::move(session));
                    m_i2pPoolStats.currentPoolSize++;
                }
            }
        }
    }

    logging::GetLogger().Debug(logging::Category::NET,
        "ConnectionManager::PrewarmI2PSessions",
        "Pre-created " + std::to_string(count) + " I2P sessions, pool size: " +
        std::to_string(m_unusedI2PSessions.size()));
}

void ConnectionManager::ReleaseI2PSession(std::unique_ptr<SAMSession> session)
{
    std::lock_guard<std::mutex> lock(m_i2pSessionsMutex);

    if (!session || !session->IsConnected()) {
        return;  // Session not usable
    }

    if (m_unusedI2PSessions.size() >= MAX_UNUSED_I2P_SESSIONS) {
        // Pool full, let session be destroyed
        m_i2pPoolStats.sessionsExpired++;
        return;
    }

    m_unusedI2PSessions.push_back(std::move(session));
    m_i2pPoolStats.currentPoolSize++;
}

std::unique_ptr<SAMSession> ConnectionManager::AcquireI2PSession()
{
    std::lock_guard<std::mutex> lock(m_i2pSessionsMutex);

    // Try to get session from pool first
    if (!m_unusedI2PSessions.empty()) {
        auto session = std::move(m_unusedI2PSessions.back());
        m_unusedI2PSessions.pop_back();
        m_i2pPoolStats.currentPoolSize--;
        m_i2pPoolStats.sessionsReused++;

        if (session && session->IsConnected()) {
            return session;
        }
        // Session expired, try next one
    }

    // No pooled session available, create new one
    if (!m_options.i2pProxy) {
        return nullptr;
    }

    auto session = std::make_unique<SAMSession>();
    auto result = session->Connect(
        static_cast<const CNetAddr&>(m_options.i2pProxy->proxy).ToString(),
        m_options.i2pProxy->proxy.GetPort());

    if (result != SAMResult::OK) {
        logging::GetLogger().Debug(logging::Category::NET,
            "ConnectionManager::AcquireI2PSession",
            "Failed to connect to SAM router");
        return nullptr;
    }

    std::string sessionId = "intcoin_conn_" + std::to_string(m_i2pPoolStats.sessionsCreated++);
    result = session->CreateSession(sessionId);

    if (result != SAMResult::OK) {
        logging::GetLogger().Debug(logging::Category::NET,
            "ConnectionManager::AcquireI2PSession",
            "Failed to create SAM session");
        return nullptr;
    }

    return session;
}

// ============================================================================
// Utility Functions
// ============================================================================

uint16_t GetListenPort(ChainType chainType)
{
    const ChainParams& params = GetChainParams(chainType);
    return params.nDefaultPort;
}

void ClearLocal(ConnectionManager& connman)
{
    auto addrs = connman.GetLocalAddresses();
    for (const auto& addr : addrs) {
        connman.RemoveLocalAddress(addr.address);
    }
}

bool AddLocal(ConnectionManager& connman, const CService& addr, LocalAddressScore score)
{
    return connman.AddLocalAddress(addr, score);
}

bool AddLocal(ConnectionManager& connman, const CNetAddr& addr, uint16_t port, LocalAddressScore score)
{
    CService service(addr, port);
    return connman.AddLocalAddress(service, score);
}

void RemoveLocal(ConnectionManager& connman, const CService& addr)
{
    connman.RemoveLocalAddress(addr);
}

bool SeenLocal(const ConnectionManager& connman, const CService& addr)
{
    return connman.IsLocalAddress(addr);
}

CService GetLocalAddress(const ConnectionManager& connman, const CNetAddr& peerAddr)
{
    return connman.GetLocalAddress(peerAddr);
}

} // namespace net
