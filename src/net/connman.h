// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_NET_CONNMAN_H
#define INTCOIN_NET_CONNMAN_H

#include <net/banman.h>
#include <net/i2p.h>
#include <net/netaddress.h>
#include <net/netgroup.h>
#include <net/params.h>
#include <net/peer.h>
#include <net/socket.h>
#include <net/transport.h>

#include <array>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <functional>
#include <list>
#include <map>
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

// Mesh network maintenance constants
static constexpr int64_t OUTBOUND_MAINTENANCE_INTERVAL = 10;  // Check outbound connections every 10 seconds
static constexpr int MIN_OUTBOUND_CONNECTIONS = 8;            // Minimum outbound peers to maintain
static constexpr int INBOUND_EVICTION_THRESHOLD = 125;        // Start evicting when inbound reaches this
static constexpr int INBOUND_EVICTION_COUNT = 5;              // Number of stale inbound to evict at once
static constexpr int64_t STALE_CONNECTION_TIMEOUT = 90;       // Seconds without activity = stale
static constexpr int MIN_PEERS_FOR_IP_CONSENSUS = 3;          // Peers needed to confirm external IP

// Connection type constants
static constexpr int MAX_BLOCK_RELAY_ONLY_CONNECTIONS = 2;    // Block-relay-only outbound
static constexpr int MAX_FEELER_CONNECTIONS = 1;              // Feeler connections
static constexpr int MAX_ANCHOR_CONNECTIONS = 2;              // Anchor connections (persistent block-relay)

// Feeler connection interval
static constexpr int64_t FEELER_INTERVAL = 120;               // 2 minutes between feeler attempts

// DNS seed throttling
static constexpr int64_t DNS_SEED_DELAY_INITIAL = 11;         // Seconds before first DNS lookup
static constexpr int64_t DNS_SEED_DELAY_PEER_THRESHOLD = 1000; // Wait longer if many addresses known

// Upload rate limiting
static constexpr uint64_t MAX_UPLOAD_BYTES_PER_SEC = 1024 * 1024;  // 1 MB/s upload limit
static constexpr size_t MAX_SEND_BUFFER_SIZE = 1024 * 1024;        // 1 MB send buffer per peer

// Local address discovery
static constexpr int64_t LOCAL_ADDRESS_REFRESH_INTERVAL = 24 * 60 * 60;  // 24 hours

// ASMap health check interval
static constexpr int64_t ASMAP_HEALTH_CHECK_INTERVAL = 24 * 60 * 60;  // 24 hours

// Number of file descriptors for message capture
static constexpr int NUM_FDS_MESSAGE_CAPTURE = 1;

// Upload target cycle duration
static constexpr int64_t UPLOAD_TARGET_CYCLE_SECONDS = 24 * 60 * 60;  // 24 hours

// Peers.dat persistence
static constexpr int64_t PEERS_DUMP_INTERVAL = 15 * 60;  // 15 minutes

// Address response caching (privacy protection)
static constexpr int64_t ADDR_RESPONSE_CACHE_EXPIRY = 24 * 60 * 60;  // 24 hours
static constexpr size_t MAX_ADDR_RESPONSE_CACHE_SIZE = 1000;  // Max addresses per cache

// I2P session pool
static constexpr size_t MAX_UNUSED_I2P_SESSIONS = 10;

// Private broadcast connections
static constexpr size_t MAX_PRIVATE_BROADCAST_CONNECTIONS = 64;

// Extra block-relay peer interval
static constexpr int64_t EXTRA_BLOCK_RELAY_ONLY_PEER_INTERVAL = 300;  // 5 minutes

/**
 * Connection type classification.
 *
 * Different connection types have different behaviors and priorities.
 */
enum class ConnectionType {
    /**
     * Full outbound connection: tx relay, block relay, addr relay.
     * These are our main connections for normal operation.
     */
    OUTBOUND_FULL_RELAY,

    /**
     * Block-relay-only: no tx relay, no addr relay.
     * Protects against eclipse attacks by having connections that
     * attackers can't identify through tx/addr relay timing.
     */
    BLOCK_RELAY,

    /**
     * Manual connection: user-specified via addnode RPC.
     * Never automatically disconnected.
     */
    MANUAL,

    /**
     * Feeler connection: short-lived to test if address is reachable.
     * Disconnected immediately after version handshake.
     */
    FEELER,

    /**
     * Anchor connection: persistent block-relay connection.
     * Survives restarts via anchors.dat to prevent eclipse on startup.
     */
    ANCHOR,

    /**
     * Inbound connection: peer connected to us.
     */
    INBOUND,

    /**
     * Address fetch: short-lived connection to get addresses.
     * Used for seed nodes and when address book is empty.
     */
    ADDR_FETCH,

    /**
     * Private broadcast: short-lived privacy network connection.
     * Used to relay our own transactions through Tor/I2P without
     * revealing our IP address.
     */
    PRIVATE_BROADCAST,
};

/**
 * Convert connection type to string.
 */
std::string ConnectionTypeToString(ConnectionType type);

/**
 * Transport protocol type for peer connections.
 */
enum class TransportProtocolType : uint8_t {
    DETECTING,  // Initial state, protocol not yet determined
    V1,         // Plaintext protocol (unencrypted)
    V2,         // Encrypted protocol (Kyber1024 handshake + ChaCha20)
};

/**
 * Convert transport protocol type to string.
 */
std::string TransportTypeToString(TransportProtocolType type);

/**
 * Cached address response for privacy protection.
 * Caching prevents timing attacks that could reveal network topology.
 */
struct CachedAddrResponse {
    std::vector<CAddress> m_addrs_response_cache;
    int64_t m_cache_entry_expiration{0};  // Unix timestamp
};

/**
 * Local address score for advertising.
 * Higher scores indicate more reliable addresses.
 */
enum class LocalAddressScore : int {
    NONE = 0,          // Not a local address
    IF = 1,            // Learned from network interface
    BIND = 2,          // Address we're bound to
    UPNP = 3,          // Discovered via UPnP
    NATPMP = 4,        // Discovered via NAT-PMP
    MANUAL = 5,        // Manually configured
};

/**
 * Local address entry.
 */
struct LocalAddress {
    CService address;
    LocalAddressScore score{LocalAddressScore::NONE};
    int64_t nLastSeen{0};
    int nPort{0};
};

/**
 * Proxy settings for connections.
 */
struct ProxySettings {
    CService proxy;
    bool randomizeCredentials{false};  // Use random user/pass per connection
    std::string username;
    std::string password;
};

/**
 * Connection manager options.
 */
struct ConnmanOptions {
    // Chain parameters
    ChainType chainType{ChainType::MAINNET};

    // Connection limits
    int nMaxOutbound{MAX_OUTBOUND_CONNECTIONS};
    int nMaxInbound{MAX_INBOUND_CONNECTIONS};
    int nMaxBlockRelayOnly{MAX_BLOCK_RELAY_ONLY_CONNECTIONS};
    int nMaxAnchor{MAX_ANCHOR_CONNECTIONS};
    int nMaxFeeler{MAX_FEELER_CONNECTIONS};

    // Note: V2 (post-quantum encrypted) transport is ALWAYS used.
    // Unencrypted V1 transport is not supported in INTcoin.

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

    // External IP addresses (for self-connection detection behind NAT)
    std::vector<CNetAddr> vExternalIP;

    // Proxy settings
    std::optional<ProxySettings> proxy;
    std::optional<ProxySettings> onionProxy;  // Separate proxy for Tor
    std::optional<ProxySettings> i2pProxy;    // I2P SAM proxy

    // Privacy settings
    bool fRelayAddresses{true};    // Relay addr messages
    bool fRelayTxes{true};         // Relay transaction inv
    bool fDiscoverLocalAddress{true};  // Auto-discover our external IP

    // Upload throttling
    uint64_t nMaxUploadBytesPerSec{MAX_UPLOAD_BYTES_PER_SEC};

    // Data directory for peers.dat, anchors.dat
    std::filesystem::path dataDir;
};

/**
 * Connection manager statistics.
 */
struct ConnmanStats {
    size_t nPeers{0};
    size_t nInbound{0};
    size_t nOutbound{0};
    size_t nOutboundFullRelay{0};
    size_t nOutboundBlockRelay{0};
    size_t nManual{0};
    size_t nFeeler{0};
    size_t nAnchor{0};
    uint64_t nTotalBytesSent{0};
    uint64_t nTotalBytesRecv{0};
    int64_t nStartTime{0};

    // Network diversity
    size_t nNetworkGroups{0};
    size_t nIPv4Peers{0};
    size_t nIPv6Peers{0};
    size_t nOnionPeers{0};
    size_t nI2PPeers{0};

    // Memory usage
    size_t nSendBufferBytes{0};
    size_t nRecvBufferBytes{0};
    size_t nAddressBookSize{0};

    // Upload rate
    uint64_t nUploadBytesPerSec{0};
};

/**
 * Per-node statistics for RPC and GUI.
 */
struct CNodeStats {
    PeerId nodeid{-1};
    CService addr;
    Network network{Network::UNROUTABLE};
    bool fInbound{false};
    bool fRelayTxes{false};
    int64_t nLastSend{0};
    int64_t nLastRecv{0};
    int64_t nLastTXTime{0};
    int64_t nLastBlockTime{0};
    int64_t nTimeConnected{0};
    int64_t nTimeOffset{0};
    std::string addrName;
    int nVersion{0};
    std::string strSubVer;
    bool fWhitelisted{false};
    uint64_t nSendBytes{0};
    uint64_t nRecvBytes{0};
    ConnectionType connType{ConnectionType::INBOUND};
    TransportProtocolType transportType{TransportProtocolType::DETECTING};
    int nMisbehavior{0};
    double dPingTime{0.0};
    double dPingWait{0.0};
    double dMinPing{0.0};
    int nStartingHeight{0};
    int nSyncHeight{0};
    uint64_t nServices{0};
    bool fPreferEvict{false};
};

/**
 * Added node parameters for manual connections.
 */
struct AddedNodeParams {
    std::string strAddedNode;
    // Note: V2 transport is always used (V1 not supported)
};

/**
 * Added node info for getaddednodeinfo RPC.
 */
struct AddedNodeInfo {
    std::string strAddedNode;
    bool fConnected{false};
    bool fInbound{false};
    CService resolvedAddress;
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
 * Callback for when transport handshake completes (peer ready to exchange messages).
 * This is when protocol-level handshake (VERSION/VERACK) should begin.
 */
using TransportReadyCallback = std::function<void(PeerId, bool /*inbound*/)>;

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
     * Graceful shutdown with disconnect notification.
     *
     * Sends GOODBYE message to all peers, flushes send queues,
     * then disconnects. This allows peers to clean up state.
     *
     * @param timeout_ms  Maximum time to wait for queue flush (default 5 seconds)
     */
    void GracefulShutdown(int timeout_ms = 5000);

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
     * @param connType  Connection type
     * @return Peer ID, or -1 on failure
     */
    PeerId Connect(const CService& addr, ConnectionType connType = ConnectionType::OUTBOUND_FULL_RELAY);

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
     * Disconnect a peer by address string.
     * @param node Address string (host:port)
     * @return true if peer was found and disconnected
     */
    bool DisconnectNode(const std::string& node);

    /**
     * Disconnect all peers in a subnet.
     * @param subnet Subnet to disconnect
     * @return Number of peers disconnected
     */
    size_t DisconnectNode(const CSubNet& subnet);

    /**
     * Disconnect all peers with a given address.
     * @param addr Address to disconnect
     * @return Number of peers disconnected
     */
    size_t DisconnectNode(const CNetAddr& addr);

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
     * Get peer count by connection direction.
     * @param direction IN, OUT, or BOTH
     * @return Number of connections matching direction
     */
    size_t GetNodeCount(PeerDirection direction) const;

    /**
     * Fill vector with stats for all connected peers.
     * @param vstats Output vector
     */
    void GetNodeStats(std::vector<CNodeStats>& vstats) const;

    /**
     * Get connection statistics.
     */
    ConnmanStats GetStats() const;

    /**
     * Get the ban manager.
     */
    BanMan* GetBanMan() { return m_banman; }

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
     * Register transport ready callback.
     * This is called when V2 handshake completes and peer is ready for VERSION/VERACK.
     */
    void SetTransportReadyCallback(TransportReadyCallback callback);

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
     * Check if the network is active.
     * When network is inactive, no new connections are made.
     */
    bool GetNetworkActive() const { return m_networkActive.load(); }

    /**
     * Enable or disable network activity.
     * @param active If false, disconnects all peers and stops making connections
     */
    void SetNetworkActive(bool active);

    /**
     * Get local nonce (for self-connection detection).
     */
    uint64_t GetLocalNonce() const { return m_localNonce; }

    /**
     * Get the socket event loop for external monitoring.
     */
    SocketEventLoop& GetEventLoop() { return m_eventLoop; }

    // =========================================================================
    // Service Flags
    // =========================================================================

    /**
     * Get services this node advertises.
     */
    uint64_t GetLocalServices() const { return m_localServices.load(); }

    /**
     * Add service flags to advertised services.
     */
    void AddLocalServices(uint64_t services) {
        m_localServices.fetch_or(services);
    }

    /**
     * Remove service flags from advertised services.
     */
    void RemoveLocalServices(uint64_t services) {
        m_localServices.fetch_and(~services);
    }

    // =========================================================================
    // Self-Connection Detection
    // =========================================================================

    /**
     * Check if nonce matches our outbound connection nonce.
     * Used during VERSION handshake to detect self-connections.
     * @param nonce Nonce received from peer
     * @return true if this nonce belongs to one of our outbound connections
     */
    bool CheckIncomingNonce(uint64_t nonce) const;

    // =========================================================================
    // Deterministic Randomization
    // =========================================================================

    /**
     * Get a deterministic randomizer seeded with our nonce.
     * Used for peer selection to prevent predictable ordering.
     * @param id Identifier to mix into the seed
     * @return SipHash key pair
     */
    std::pair<uint64_t, uint64_t> GetDeterministicRandomizer(uint64_t id) const;

    // =========================================================================
    // Peer Iteration
    // =========================================================================

    /**
     * Execute callback on a specific peer if connected.
     * @param id Peer ID
     * @param func Callback function (returns true to continue)
     * @return true if peer was found and callback executed
     */
    bool ForNode(PeerId id, std::function<bool(Peer*)> func);
    bool ForNode(PeerId id, std::function<bool(const Peer*)> func) const;

    /**
     * Execute callback on all fully-connected peers.
     * @param func Callback function
     */
    void ForEachNode(std::function<void(Peer*)> func);
    void ForEachNode(std::function<void(const Peer*)> func) const;

    // =========================================================================
    // Upload Target Management
    // =========================================================================

    /**
     * Get configured maximum outbound bytes per cycle.
     */
    uint64_t GetMaxOutboundTarget() const { return m_maxOutboundTarget; }

    /**
     * Set maximum outbound target.
     * @param limit Maximum bytes per 24-hour cycle (0 = unlimited)
     */
    void SetMaxOutboundTarget(uint64_t limit) { m_maxOutboundTarget = limit; }

    /**
     * Check if upload limit reached.
     * @param historicalBlockServingLimit Allow serving old blocks even at limit
     * @return true if limit reached
     */
    bool OutboundTargetReached(bool historicalBlockServingLimit) const;

    /**
     * Get remaining upload budget for current cycle.
     */
    uint64_t GetOutboundTargetBytesLeft() const;

    /**
     * Get time remaining in current upload limit cycle.
     * @return Seconds until cycle reset
     */
    int64_t GetMaxOutboundTimeLeftInCycle() const;

    // =========================================================================
    // Byte Counters
    // =========================================================================

    /**
     * Get total bytes received from all peers.
     */
    uint64_t GetTotalBytesRecv() const { return m_totalBytesRecv.load(); }

    /**
     * Get total bytes sent to all peers.
     */
    uint64_t GetTotalBytesSent() const { return m_totalBytesSent.load(); }

    // =========================================================================
    // Message Handler
    // =========================================================================

    /**
     * Signal message processing thread to wake up.
     */
    void WakeMessageHandler();

    // =========================================================================
    // Inactivity Checks
    // =========================================================================

    /**
     * Determine if inactivity checks should apply to a peer.
     * Some peers are exempt (e.g., block-relay-only during IBD).
     */
    bool ShouldRunInactivityChecks(PeerId id) const;

    /**
     * Check if multiple manual or full-relay connections exist on a network.
     */
    bool MultipleManualOrFullOutboundConns(Network net) const;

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

    /**
     * Evict stale inbound connections to make room for new ones.
     *
     * Called when inbound connections approach the limit. Selects peers
     * based on staleness (time since last message) and evicts the stalest.
     *
     * @param count  Number of connections to evict (default INBOUND_EVICTION_COUNT)
     * @return Number of connections evicted
     */
    size_t EvictStaleInbound(size_t count = INBOUND_EVICTION_COUNT);

    /**
     * Get list of stale inbound connections.
     *
     * @param timeout  Seconds of inactivity to consider stale
     * @return Vector of peer IDs sorted by staleness (stalest first)
     */
    std::vector<PeerId> GetStaleInboundPeers(int64_t timeout = STALE_CONNECTION_TIMEOUT) const;

    /**
     * Flush all pending send queues.
     *
     * Attempts to send all queued messages before returning.
     * Used during graceful shutdown.
     *
     * @param timeout_ms  Maximum time to wait
     * @return true if all queues flushed
     */
    bool FlushSendQueues(int timeout_ms = 3000);

    /**
     * Broadcast GOODBYE message to all connected peers.
     *
     * Notifies peers that we are disconnecting gracefully.
     */
    void BroadcastGoodbye();

    /**
     * Check if external IP has been determined by peer consensus.
     *
     * @return true if MIN_PEERS_FOR_IP_CONSENSUS peers have reported same IP
     */
    bool HasExternalIPConsensus() const;

    /**
     * Get the external IP determined by peer consensus.
     *
     * @return External IP, or empty CNetAddr if no consensus yet
     */
    CNetAddr GetExternalIPFromConsensus() const;

    // =========================================================================
    // I2P Session Pool Management
    // =========================================================================

    /**
     * Initialize the I2P session manager.
     *
     * Creates a SAM session for I2P connections. Must be called before
     * any I2P connections can be made.
     *
     * @param config  I2P session configuration
     * @return true if initialization succeeded
     */
    bool InitializeI2P(const I2PSessionManager::Config& config);

    /**
     * Check if I2P is available and initialized.
     */
    bool IsI2PEnabled() const;

    /**
     * Get our I2P destination address.
     *
     * @return I2P destination, or invalid destination if I2P not enabled
     */
    I2PDestination GetI2PDestination() const;

    /**
     * Get I2P session pool statistics.
     */
    struct I2PPoolInfo {
        size_t sessionsCreated;
        size_t sessionsReused;
        size_t sessionsExpired;
        size_t currentPoolSize;
        size_t maxPoolSize;
        bool isRunning;
    };
    I2PPoolInfo GetI2PPoolInfo() const;

    /**
     * Pre-create I2P sessions to reduce connection latency.
     *
     * Creates sessions in advance that can be immediately used
     * when an I2P connection is requested.
     *
     * @param count  Number of sessions to pre-create
     */
    void PrewarmI2PSessions(size_t count);

    /**
     * Release an I2P session back to the pool for reuse.
     *
     * @param session  Session to return (ownership transferred)
     */
    void ReleaseI2PSession(std::unique_ptr<SAMSession> session);

    /**
     * Acquire an I2P session from the pool.
     *
     * Returns an existing session from the pool if available,
     * or creates a new one.
     *
     * @return Session, or nullptr on failure
     */
    std::unique_ptr<SAMSession> AcquireI2PSession();

    // =========================================================================
    // Connection Type Management
    // =========================================================================

    /**
     * Get count of connections by type.
     */
    size_t GetConnectionCount(ConnectionType type) const;

    /**
     * Get connection type for a peer.
     */
    ConnectionType GetConnectionType(PeerId id) const;

    /**
     * Check if a connection type supports transaction relay.
     */
    static bool SupportsTransactionRelay(ConnectionType type);

    /**
     * Check if a connection type supports address relay.
     */
    static bool SupportsAddressRelay(ConnectionType type);

    // =========================================================================
    // Feeler Connections
    // =========================================================================

    /**
     * Start a feeler connection to test if an address is reachable.
     * The connection is disconnected after the version handshake.
     * @return Peer ID, or -1 if no feeler slot available
     */
    PeerId StartFeelerConnection();

    /**
     * Check if we can start a feeler connection.
     */
    bool CanStartFeeler() const;

    /**
     * Called when feeler connection completes handshake.
     */
    void OnFeelerComplete(PeerId id, bool success);

    // =========================================================================
    // Anchor Connections (Eclipse Attack Protection)
    // =========================================================================

    /**
     * Load anchor addresses from anchors.dat.
     * Called on startup to reconnect to known-good block-relay peers.
     */
    size_t LoadAnchors();

    /**
     * Save anchor addresses to anchors.dat.
     * Called periodically and on shutdown.
     */
    bool SaveAnchors() const;

    /**
     * Get current anchor addresses.
     */
    std::vector<CAddress> GetAnchors() const;

    /**
     * Clear anchor addresses (used on shutdown after clean sync).
     */
    void ClearAnchors();

    // =========================================================================
    // Local Address Discovery
    // =========================================================================

    /**
     * Add a local address we can be reached at.
     */
    bool AddLocalAddress(const CService& addr, LocalAddressScore score);

    /**
     * Remove a local address.
     */
    void RemoveLocalAddress(const CService& addr);

    /**
     * Get our best local address for a given peer.
     * Prefers addresses reachable from the peer's network.
     */
    CService GetLocalAddress(const CNetAddr& peerAddr) const;

    /**
     * Get all known local addresses.
     */
    std::vector<LocalAddress> GetLocalAddresses() const;

    /**
     * Check if an address is one of our local addresses.
     */
    bool IsLocalAddress(const CService& addr) const;

    /**
     * Discover local addresses from network interfaces.
     */
    void DiscoverLocalAddresses();

    /**
     * Record that a peer told us our address.
     * Used for consensus on external IP.
     */
    void RecordPeerReportedAddress(const CService& addr, PeerId fromPeer);

    // =========================================================================
    // Proxy Support
    // =========================================================================

    /**
     * Connect through a proxy.
     */
    PeerId ConnectThroughProxy(const CService& target, const ProxySettings& proxy,
                               ConnectionType connType = ConnectionType::OUTBOUND_FULL_RELAY);

    /**
     * Get proxy for a network type.
     */
    std::optional<ProxySettings> GetProxy(Network netType) const;

    /**
     * Check if proxy is set for a network type.
     */
    bool HasProxy(Network netType) const;

    // =========================================================================
    // Upload Rate Limiting
    // =========================================================================

    /**
     * Check if we can send more data (upload throttling).
     */
    bool CanSend() const;

    /**
     * Get current upload rate (bytes/sec).
     */
    uint64_t GetUploadRate() const;

    /**
     * Record bytes sent for rate limiting.
     */
    void RecordBytesSent(size_t bytes);

    // =========================================================================
    // Peer Persistence (peers.dat)
    // =========================================================================

    /**
     * Save peer addresses to peers.dat.
     */
    bool SavePeers() const;

    /**
     * Load peer addresses from peers.dat.
     */
    size_t LoadPeers();

    /**
     * Get path to peers.dat file.
     */
    std::filesystem::path GetPeersPath() const;

    // =========================================================================
    // Network Diversity
    // =========================================================================

    /**
     * Get number of unique network groups connected.
     */
    size_t GetNetworkGroupCount() const;

    /**
     * Check if connecting to an address would improve diversity.
     */
    bool WouldImproveDiversity(const CNetAddr& addr) const;

    /**
     * Get diversity score (0-100).
     * Higher means better network diversity.
     */
    int GetDiversityScore() const;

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
     * Add a node with transport options.
     * @param params Node parameters including V2 transport preference
     * @return true if added successfully
     */
    bool AddNode(const AddedNodeParams& params);

    /**
     * Check if an address is in the added nodes list.
     * @param addr Address to check
     * @return true if present
     */
    bool AddedNodesContain(const CAddress& addr) const;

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
     * Get info about all added nodes and their connection status.
     * @param include_connected Include currently connected added nodes
     * @return Vector of added node info
     */
    std::vector<AddedNodeInfo> GetAddedNodeInfo(bool include_connected = true) const;

    /**
     * Add an outbound connection to a specific address.
     * Public interface for programmatic connection.
     * @param address Address to connect to
     * @param conn_type Connection type
     * @return true if connection initiated
     */
    bool AddConnection(const std::string& address, ConnectionType conn_type);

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

    // =========================================================================
    // Address Response Caching (Privacy)
    // =========================================================================

    /**
     * Get cached address response for a peer.
     * Creates new cache entry if none exists or expired.
     * @param peer The requesting peer
     * @return Vector of addresses to respond with
     */
    std::vector<CAddress> GetCachedAddrResponse(const Peer& peer);

    /**
     * Clear all address response caches.
     */
    void ClearAddrResponseCaches();

    // =========================================================================
    // Per-Network Statistics
    // =========================================================================

    /**
     * Get connection count by network type.
     * @param network The network type
     * @return Number of connections on that network
     */
    size_t GetNetworkConnectionCount(Network network) const;

    /**
     * Update per-network connection count.
     * @param network The network type
     * @param delta Change amount (+1 for connect, -1 for disconnect)
     */
    void UpdateNetworkConnectionCount(Network network, int delta);

    // =========================================================================
    // Reconnection Queue
    // =========================================================================

    /**
     * Queue a reconnection attempt.
     */
    void QueueReconnection(const CAddress& addr, ConnectionType connType);

    /**
     * Process queued reconnections.
     */
    void ProcessReconnections();

    // =========================================================================
    // Extra Block-Relay Peers
    // =========================================================================

    /**
     * Check if we should try to connect to an extra block-relay peer.
     */
    bool ShouldTryAnotherOutboundPeer() const { return m_tryAnotherOutboundPeer.load(); }

    /**
     * Set flag to try another outbound peer.
     */
    void SetTryAnotherOutboundPeer(bool flag) { m_tryAnotherOutboundPeer.store(flag); }

    /**
     * Check if we should start extra block-relay-only connections.
     */
    bool ShouldStartExtraBlockRelayPeers() const { return m_startExtraBlockRelayPeers.load(); }

    /**
     * Enable extra block-relay-only peer connections.
     * Should be called after initial block sync completes.
     */
    void EnableExtraBlockRelayPeers() { m_startExtraBlockRelayPeers.store(true); }

    /**
     * Get count of full-relay outbound connections.
     */
    size_t GetFullOutboundConnCount() const;

    /**
     * Get count of full-relay connections exceeding target.
     */
    size_t GetExtraFullOutboundCount() const;

    /**
     * Get count of block-relay connections exceeding limit.
     */
    size_t GetExtraBlockRelayCount() const;

    // =========================================================================
    // Message Capture
    // =========================================================================

    /**
     * Enable/disable message capture mode for debugging.
     */
    void SetCaptureMessages(bool capture) { m_captureMessages.store(capture); }

    /**
     * Check if message capture is enabled.
     */
    bool IsCaptureMessages() const { return m_captureMessages.load(); }

    // =========================================================================
    // NodesSnapshot RAII Helper
    // =========================================================================

    /**
     * RAII helper to safely iterate over connected peers.
     * Creates a snapshot of current peer IDs and holds references
     * to prevent premature cleanup during iteration.
     */
    class NodesSnapshot {
    public:
        explicit NodesSnapshot(const ConnectionManager& connman, bool shuffle = false);
        ~NodesSnapshot() = default;

        // Non-copyable but movable
        NodesSnapshot(const NodesSnapshot&) = delete;
        NodesSnapshot& operator=(const NodesSnapshot&) = delete;
        NodesSnapshot(NodesSnapshot&&) = default;
        NodesSnapshot& operator=(NodesSnapshot&&) = default;

        /**
         * Get the list of peer IDs in this snapshot.
         */
        const std::vector<PeerId>& Nodes() const { return m_peerIds; }

        /**
         * Get number of peers in snapshot.
         */
        size_t size() const { return m_peerIds.size(); }

        /**
         * Check if snapshot is empty.
         */
        bool empty() const { return m_peerIds.empty(); }

    private:
        std::vector<PeerId> m_peerIds;
    };

private:
    ConnmanOptions m_options;
    ChainParams m_chainParams;
    BanMan* m_banman;

    std::atomic<bool> m_running{false};
    std::atomic<bool> m_listening{false};
    std::atomic<bool> m_networkActive{true};  // Network active state (can be toggled via RPC)
    uint16_t m_listenPort{0};
    uint64_t m_localNonce{0};

    // Peer management
    PeerManager m_peerManager;

    // Connection type tracking
    mutable std::mutex m_connTypeMutex;
    std::map<PeerId, ConnectionType> m_connectionTypes;

    // Socket management
    SocketEventLoop m_eventLoop;
    std::unique_ptr<ListenSocket> m_listenSocket;
    std::map<PeerId, std::unique_ptr<Socket>> m_sockets;
    mutable std::mutex m_socketMutex;

    // I/O thread
    std::thread m_ioThread;
    std::atomic<bool> m_ioThreadRunning{false};

    // Maintenance thread (outbound connection maintenance, inbound eviction)
    std::thread m_maintenanceThread;
    std::atomic<bool> m_maintenanceThreadRunning{false};

    // Address management
    mutable std::mutex m_addrMutex;
    std::vector<CAddress> m_addressBook;

    // Added nodes (persistent manual connections)
    mutable std::mutex m_addedNodesMutex;
    std::set<std::string> m_addedNodes;

    // Anchor addresses (eclipse protection)
    mutable std::mutex m_anchorMutex;
    std::vector<CAddress> m_anchors;
    int64_t m_lastAnchorSave{0};

    // Local addresses we can be reached at
    mutable std::mutex m_localAddrMutex;
    std::vector<LocalAddress> m_localAddresses;
    std::map<CService, int> m_peerReportedAddresses;  // Count of peers reporting each address

    // Feeler connection tracking
    std::atomic<int64_t> m_lastFeelerTime{0};
    std::atomic<PeerId> m_currentFeeler{-1};

    // Upload rate limiting
    mutable std::mutex m_uploadMutex;
    std::deque<std::pair<int64_t, size_t>> m_uploadHistory;  // timestamp -> bytes sent
    std::atomic<uint64_t> m_currentUploadRate{0};

    // DNS seed throttling
    std::atomic<int64_t> m_lastDNSSeedTime{0};
    std::atomic<bool> m_dnsSeedDone{false};

    // Peer persistence
    std::atomic<int64_t> m_lastPeersDump{0};

    // Callbacks
    ConnectionCallback m_connectionCallback;
    DisconnectionCallback m_disconnectionCallback;
    MessageCallback m_messageCallback;
    TransportReadyCallback m_transportReadyCallback;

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

    // Per-network connection counts (indexed by Network enum)
    mutable std::mutex m_networkCountsMutex;
    std::array<size_t, 7> m_networkConnCounts{};  // IPV4, IPV6, ONION, I2P, CJDNS, INTERNAL, UNROUTABLE

    // Address response caching (keyed by network + local socket for privacy)
    mutable std::mutex m_addrCacheMutex;
    std::map<uint64_t, CachedAddrResponse> m_addrResponseCaches;

    // I2P session pooling (reuse sessions to reduce I2P network load)
    // Uses I2PSessionManager for SAM session management and connection pooling
    mutable std::mutex m_i2pSessionsMutex;
    std::unique_ptr<I2PSessionManager> m_i2pSessionManager;

    // Pool of unused I2P sessions that can be reused for new connections
    // Sessions are created on demand and pooled when connections close
    std::vector<std::unique_ptr<SAMSession>> m_unusedI2PSessions;

    // Track I2P session pool statistics
    struct I2PSessionPoolStats {
        size_t sessionsCreated{0};
        size_t sessionsReused{0};
        size_t sessionsExpired{0};
        size_t currentPoolSize{0};
    };
    I2PSessionPoolStats m_i2pPoolStats;

    // Reconnection queue
    struct ReconnectionInfo {
        CAddress addr;
        ConnectionType connType;
        // Note: V2 transport is always used (V1 not supported)
    };
    mutable std::mutex m_reconnectionsMutex;
    std::list<ReconnectionInfo> m_reconnections;

    // Extra block-relay peer flag (triggers extra connection attempt)
    std::atomic<bool> m_tryAnotherOutboundPeer{false};
    std::atomic<bool> m_startExtraBlockRelayPeers{false};

    // Onion-specific listening binds
    std::vector<CService> m_onionBinds;

    // Message capture mode for debugging
    std::atomic<bool> m_captureMessages{false};

    // Whitelist permission flags
    bool m_whitelistForceRelay{false};
    bool m_whitelistRelay{true};

    // Service flags we advertise
    std::atomic<uint64_t> m_localServices{0};

    // Upload target management
    uint64_t m_maxOutboundTarget{0};  // 0 = unlimited
    std::atomic<uint64_t> m_outboundCycleStartTime{0};
    std::atomic<uint64_t> m_outboundCycleBytesSent{0};

    // Message handler semaphore
    mutable std::mutex m_msgHandlerMutex;
    std::condition_variable m_msgHandlerCondVar;

    // Outbound nonces for self-connection detection
    mutable std::mutex m_outboundNoncesMutex;
    std::set<uint64_t> m_outboundNonces;

    // Internal methods
    std::unique_ptr<ITransport> CreateTransport(bool initiator);
    void ProcessInboundHandshake(Peer& peer);
    void ProcessOutboundHandshake(Peer& peer);
    void OnPeerConnected(PeerId id);
    void OnPeerDisconnected(PeerId id, DisconnectReason reason);
    void CleanupDisconnectedPeers();

    // Socket I/O methods
    void IOThreadFunc();
    void MaintenanceThreadFunc();  // Background mesh network maintenance
    void HandleSocketEvent(PeerId id, SocketEvent events);
    void HandleListenEvent();
    void ProcessSocketRead(PeerId id);
    void ProcessSocketWrite(PeerId id);
    Socket* GetSocket(PeerId id);

    // Security methods
    void CheckHandshakeTimeouts();
    bool CheckAcceptRateLimit();

    // Feeler management
    void ScheduleFeeler();
    void ProcessFeelerResult(PeerId id, bool reachable);

    // Anchor management
    void UpdateAnchors();
    std::vector<CAddress> SelectAnchorCandidates() const;

    // Local address management
    void UpdateLocalAddressTimestamps();
    bool IsReachableFromPeer(const CService& addr, const CNetAddr& peerAddr) const;

    // Upload rate calculation
    void UpdateUploadRate();
    void PruneUploadHistory();

    // Peer persistence
    void SchedulePeersDump();
    void DumpPeersIfNeeded();

    // DNS seeding
    void ThrottledDNSSeed();
    bool ShouldQueryDNSSeeds() const;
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

// ============================================================================
// Global Helper Functions
// ============================================================================

/**
 * Discover local addresses from network interfaces.
 * Populates local address map with interface addresses.
 * @param connman Connection manager to add addresses to
 */
void Discover(ConnectionManager& connman);

/**
 * Get the default listening port for the current chain.
 * @param chainType Chain type
 * @return Default port
 */
uint16_t GetListenPort(ChainType chainType);

/**
 * Clear all known local addresses.
 * @param connman Connection manager
 */
void ClearLocal(ConnectionManager& connman);

/**
 * Add a local address with reliability score.
 * @param connman Connection manager
 * @param addr Address to add
 * @param score Reliability score
 * @return true if added
 */
bool AddLocal(ConnectionManager& connman, const CService& addr, LocalAddressScore score);

/**
 * Add a local address (without port).
 * @param connman Connection manager
 * @param addr Address to add
 * @param port Port to use
 * @param score Reliability score
 * @return true if added
 */
bool AddLocal(ConnectionManager& connman, const CNetAddr& addr, uint16_t port, LocalAddressScore score);

/**
 * Remove a known local address.
 * @param connman Connection manager
 * @param addr Address to remove
 */
void RemoveLocal(ConnectionManager& connman, const CService& addr);

/**
 * Check if address has been seen locally.
 * @param connman Connection manager
 * @param addr Address to check
 * @return true if seen
 */
bool SeenLocal(const ConnectionManager& connman, const CService& addr);

/**
 * Get best local address to advertise to a peer.
 * @param connman Connection manager
 * @param peerAddr Peer address
 * @return Best local address
 */
CService GetLocalAddress(const ConnectionManager& connman, const CNetAddr& peerAddr);

} // namespace net

#endif // INTCOIN_NET_CONNMAN_H
