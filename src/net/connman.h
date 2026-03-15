// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_NET_CONNMAN_H
#define INTCOIN_NET_CONNMAN_H

#include <net/banman.h>
#include <net/netaddress.h>
#include <net/netgroup.h>
#include <net/params.h>
#include <net/peer.h>
#include <net/socket.h>
#include <net/transport.h>

#include <atomic>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace net {

// Security constants
static constexpr size_t MAX_MESSAGES_PER_SOCKET_WRITE = 100;  // Limit messages per ProcessSocketWrite call
static constexpr int MAX_ACCEPT_CONNECTIONS_PER_SECOND = 10;  // Rate limit accept()
static constexpr int64_t HANDSHAKE_TIMEOUT_SECONDS = 60;      // Handshake timeout

/**
 * Connection manager options.
 */
struct ConnmanOptions {
    // Chain parameters
    ChainType chainType{ChainType::MAINNET};

    // Connection limits
    int nMaxOutbound{MAX_OUTBOUND_CONNECTIONS};
    int nMaxInbound{MAX_INBOUND_CONNECTIONS};

    // Transport settings
    bool fV2Transport{true};  // Prefer V2 (encrypted) transport

    // Listening
    bool fListen{true};
    uint16_t nListenPort{0};  // 0 = use default for chain

    // Timeouts
    int64_t nConnectTimeout{CONNECTION_TIMEOUT};
    int64_t nPingInterval{PING_INTERVAL};

    // Seed nodes
    std::vector<CService> vSeedNodes;

    // Bind addresses
    std::vector<CService> vBindAddrs;

    // Whitelist (never ban)
    std::vector<CSubNet> vWhitelist;
};

/**
 * Connection manager statistics.
 */
struct ConnmanStats {
    size_t nPeers{0};
    size_t nInbound{0};
    size_t nOutbound{0};
    uint64_t nTotalBytesSent{0};
    uint64_t nTotalBytesRecv{0};
    int64_t nStartTime{0};
};

/**
 * Callback for new connections.
 */
using ConnectionCallback = std::function<void(PeerId, bool /*inbound*/)>;

/**
 * Callback for disconnections.
 */
using DisconnectionCallback = std::function<void(PeerId, DisconnectReason)>;

/**
 * Callback for received messages.
 */
using MessageCallback = std::function<void(PeerId, const CNetMessage&)>;

/**
 * Connection manager - orchestrates all network connections.
 *
 * Responsibilities:
 * - Accepting inbound connections
 * - Making outbound connections
 * - Managing peer lifecycle
 * - Message routing
 * - Ban enforcement
 *
 * Thread Safety: All public methods are thread-safe.
 */
class ConnectionManager {
public:
    /**
     * Create connection manager.
     *
     * @param options  Configuration options
     * @param banman  Ban manager (optional, can be nullptr)
     */
    explicit ConnectionManager(const ConnmanOptions& options,
                               BanMan* banman = nullptr);

    ~ConnectionManager();

    // Non-copyable
    ConnectionManager(const ConnectionManager&) = delete;
    ConnectionManager& operator=(const ConnectionManager&) = delete;

    /**
     * Initialize the connection manager.
     *
     * Sets up listening sockets, DNS seed lookups, etc.
     *
     * @return true on success
     */
    bool Start();

    /**
     * Shut down the connection manager.
     *
     * Disconnects all peers and stops listening.
     */
    void Stop();

    /**
     * Check if running.
     */
    bool IsRunning() const { return m_running.load(); }

    /**
     * Get the chain parameters.
     */
    const ChainParams& GetChainParams() const { return m_chainParams; }

    /**
     * Connect to a peer.
     *
     * @param addr  Address to connect to
     * @return Peer ID, or -1 on failure
     */
    PeerId Connect(const CService& addr);

    /**
     * Disconnect a peer.
     *
     * @param id  Peer ID
     * @param reason  Reason for disconnection
     */
    void Disconnect(PeerId id, DisconnectReason reason = DisconnectReason::REQUESTED);

    /**
     * Disconnect all peers.
     */
    void DisconnectAll();

    /**
     * Get a peer by ID.
     */
    Peer* GetPeer(PeerId id);
    const Peer* GetPeer(PeerId id) const;

    /**
     * Get all peer IDs.
     */
    std::vector<PeerId> GetPeerIds() const;

    /**
     * Get peer count.
     */
    size_t GetPeerCount() const;

    /**
     * Get connection statistics.
     */
    ConnmanStats GetStats() const;

    /**
     * Send a message to a peer.
     *
     * @param id  Peer ID
     * @param msg  Message to send
     * @return true if queued successfully
     */
    bool SendMessage(PeerId id, CNetMessage msg);

    /**
     * Send a message with raw payload.
     *
     * @param id  Peer ID
     * @param command  Message command
     * @param payload  Raw message payload
     * @return true if queued successfully
     */
    bool SendMessage(PeerId id, std::string_view command, const std::vector<uint8_t>& payload);

    /**
     * Broadcast a message to all peers.
     *
     * @param msg  Message to send
     * @param filter  Optional filter function (returns true to send)
     */
    void BroadcastMessage(const CNetMessage& msg,
                          std::function<bool(const Peer&)> filter = nullptr);

    /**
     * Queue a message using a builder function.
     *
     * @param id  Peer ID
     * @param command  Message command
     * @param builder  Function to serialize message payload
     * @return true if queued successfully
     */
    template<typename T>
    bool SendTypedMessage(PeerId id, std::string_view command, const T& payload);

    /**
     * Register connection callback.
     */
    void SetConnectionCallback(ConnectionCallback callback);

    /**
     * Register disconnection callback.
     */
    void SetDisconnectionCallback(DisconnectionCallback callback);

    /**
     * Register message callback.
     */
    void SetMessageCallback(MessageCallback callback);

    /**
     * Process pending I/O for all peers.
     *
     * This should be called regularly to process incoming messages
     * and send queued outgoing messages.
     */
    void ProcessIO();

    /**
     * Process a single peer's received data.
     *
     * @param id  Peer ID
     * @return Number of messages processed
     */
    size_t ProcessPeerMessages(PeerId id);

    /**
     * Add an address to connect to later.
     */
    void AddAddressToTry(const CAddress& addr);

    /**
     * Get addresses we know about.
     */
    std::vector<CAddress> GetAddresses(size_t maxCount) const;

    /**
     * Check if address is whitelisted.
     */
    bool IsWhitelisted(const CNetAddr& addr) const;

    /**
     * Report peer misbehavior.
     *
     * @param id  Peer ID
     * @param score  Misbehavior score to add
     * @param reason  Description
     * @return true if peer should be disconnected
     */
    bool Misbehaving(PeerId id, int score, const std::string& reason);

    /**
     * Get listening port.
     */
    uint16_t GetListenPort() const { return m_listenPort; }

    /**
     * Check if we're listening for connections.
     */
    bool IsListening() const { return m_listening.load(); }

    /**
     * Get local nonce (for self-connection detection).
     */
    uint64_t GetLocalNonce() const { return m_localNonce; }

    /**
     * Get the socket event loop for external monitoring.
     */
    SocketEventLoop& GetEventLoop() { return m_eventLoop; }

    // =========================================================================
    // Mesh Network Maintenance
    // =========================================================================

    /**
     * Try to maintain minimum outbound connections.
     *
     * If outbound count is below target, attempts to connect to addresses
     * from the address book or DNS seeds.
     *
     * @return Number of new connections attempted
     */
    size_t MaintainOutboundConnections();

    /**
     * Select an address to try to connect to.
     *
     * Returns an address from the address book that we're not already
     * connected to and haven't recently tried.
     *
     * @return Selected address, or empty CAddress if none available
     */
    CAddress SelectAddressToTry();

    /**
     * Get outbound connection count.
     */
    size_t GetOutboundCount() const;

    /**
     * Get target outbound connection count.
     */
    size_t GetTargetOutbound() const { return m_options.nMaxOutbound; }

    /**
     * Check if we need more outbound connections.
     */
    bool NeedsMoreOutbound() const;

    /**
     * Seed addresses from DNS if needed.
     */
    void SeedFromDNS();

    // =========================================================================
    // Added Node Management (persistent manual connections)
    // =========================================================================

    /**
     * Add a node to the persistent connection list.
     *
     * The connection manager will continuously try to maintain connections
     * to added nodes, reconnecting if they disconnect.
     *
     * @param addr  Address to add (host:port)
     * @return true if added successfully (false if already present)
     */
    bool AddNode(const std::string& addr);

    /**
     * Remove a node from the persistent connection list.
     *
     * @param addr  Address to remove
     * @return true if removed (false if not found)
     */
    bool RemoveNode(const std::string& addr);

    /**
     * Get list of added nodes.
     *
     * @return Vector of added node addresses
     */
    std::vector<std::string> GetAddedNodes() const;

    /**
     * Save added nodes to disk.
     *
     * @param path  File path to save to
     * @return true on success
     */
    bool SaveAddedNodes(const std::filesystem::path& path) const;

    /**
     * Load added nodes from disk.
     *
     * @param path  File path to load from
     * @return Number of nodes loaded
     */
    size_t LoadAddedNodes(const std::filesystem::path& path);

private:
    ConnmanOptions m_options;
    ChainParams m_chainParams;
    BanMan* m_banman;

    std::atomic<bool> m_running{false};
    std::atomic<bool> m_listening{false};
    uint16_t m_listenPort{0};
    uint64_t m_localNonce{0};

    // Peer management
    PeerManager m_peerManager;

    // Socket management
    SocketEventLoop m_eventLoop;
    std::unique_ptr<ListenSocket> m_listenSocket;
    std::map<PeerId, std::unique_ptr<Socket>> m_sockets;
    mutable std::mutex m_socketMutex;

    // I/O thread
    std::thread m_ioThread;
    std::atomic<bool> m_ioThreadRunning{false};

    // Address management
    mutable std::mutex m_addrMutex;
    std::vector<CAddress> m_addressBook;

    // Added nodes (persistent manual connections)
    mutable std::mutex m_addedNodesMutex;
    std::set<std::string> m_addedNodes;

    // Callbacks
    ConnectionCallback m_connectionCallback;
    DisconnectionCallback m_disconnectionCallback;
    MessageCallback m_messageCallback;

    // Misbehavior tracking (if no external banman)
    std::unique_ptr<MisbehaviorTracker> m_misbehaviorTracker;

    // Network group manager for eclipse attack prevention
    NetGroupManager m_netGroupManager;

    // Accept rate limiting
    std::atomic<int64_t> m_lastAcceptTime{0};
    std::atomic<int> m_acceptCount{0};

    // Statistics
    mutable std::mutex m_statsMutex;
    int64_t m_startTime{0};
    std::atomic<uint64_t> m_totalBytesSent{0};
    std::atomic<uint64_t> m_totalBytesRecv{0};

    // Internal methods
    std::unique_ptr<ITransport> CreateTransport(bool initiator);
    void ProcessInboundHandshake(Peer& peer);
    void ProcessOutboundHandshake(Peer& peer);
    void OnPeerConnected(PeerId id);
    void OnPeerDisconnected(PeerId id, DisconnectReason reason);
    void CleanupDisconnectedPeers();

    // Socket I/O methods
    void IOThreadFunc();
    void HandleSocketEvent(PeerId id, SocketEvent events);
    void HandleListenEvent();
    void ProcessSocketRead(PeerId id);
    void ProcessSocketWrite(PeerId id);
    Socket* GetSocket(PeerId id);

    // Security methods
    void CheckHandshakeTimeouts();
    bool CheckAcceptRateLimit();
};

// Template implementation
template<typename T>
bool ConnectionManager::SendTypedMessage(PeerId id, std::string_view command, const T& payload)
{
    auto peer = GetPeer(id);
    if (!peer || !peer->IsReady()) {
        return false;
    }

    CNetMessage msg = MakeMessage(m_chainParams.pchMessageStart, command, payload);
    return SendMessage(id, std::move(msg));
}

} // namespace net

#endif // INTCOIN_NET_CONNMAN_H
