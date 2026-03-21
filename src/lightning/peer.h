// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_LIGHTNING_PEER_H
#define INTCOIN_LIGHTNING_PEER_H

#include <lightning/channel.h>
#include <lightning/messages.h>
#include <lightning/router.h>
#include <primitives/uint256.h>
#include <wallet/wallet.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <queue>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace lightning {

/**
 * Lightning peer connection state.
 */
enum class PeerState {
    DISCONNECTED,
    CONNECTING,
    INIT_SENT,
    INIT_RECEIVED,
    CONNECTED,
    SHUTTING_DOWN
};

/**
 * Lightning feature bits per BOLT #9.
 */
namespace FeatureBits {
    // Compulsory features (even bits)
    constexpr uint64_t OPTION_DATA_LOSS_PROTECT = 0;
    constexpr uint64_t INITIAL_ROUTING_SYNC = 2;
    constexpr uint64_t OPTION_UPFRONT_SHUTDOWN_SCRIPT = 4;
    constexpr uint64_t GOSSIP_QUERIES = 6;
    constexpr uint64_t VAR_ONION_OPTIN = 8;
    constexpr uint64_t GOSSIP_QUERIES_EX = 10;
    constexpr uint64_t OPTION_STATIC_REMOTEKEY = 12;
    constexpr uint64_t PAYMENT_SECRET = 14;
    constexpr uint64_t BASIC_MPP = 16;
    constexpr uint64_t OPTION_SUPPORT_LARGE_CHANNEL = 18;
    constexpr uint64_t OPTION_ANCHOR_OUTPUTS = 20;
    constexpr uint64_t OPTION_ANCHORS_ZERO_FEE_HTLC_TX = 22;
    constexpr uint64_t OPTION_SHUTDOWN_ANYSEGWIT = 26;

    // INTcoin-specific features
    constexpr uint64_t OPTION_POST_QUANTUM = 100;  // Dilithium5 signatures
    constexpr uint64_t OPTION_KYBER_TRANSPORT = 102;  // Kyber1024 key exchange

    /**
     * Check if a feature is set (either compulsory or optional).
     */
    inline bool HasFeature(uint64_t features, uint64_t bit) {
        return (features & (1ULL << bit)) != 0 || (features & (1ULL << (bit + 1))) != 0;
    }

    /**
     * Check if a feature is compulsory (even bit).
     */
    inline bool IsCompulsory(uint64_t features, uint64_t bit) {
        return (features & (1ULL << bit)) != 0;
    }

    /**
     * Set a feature as optional (odd bit).
     */
    inline void SetOptional(uint64_t& features, uint64_t bit) {
        features |= (1ULL << (bit + 1));
    }

    /**
     * Set a feature as compulsory (even bit).
     */
    inline void SetCompulsory(uint64_t& features, uint64_t bit) {
        features |= (1ULL << bit);
    }

    /**
     * Get default features for INTcoin Lightning.
     */
    inline uint64_t GetDefaultFeatures() {
        uint64_t features = 0;
        SetOptional(features, OPTION_DATA_LOSS_PROTECT);
        SetOptional(features, OPTION_STATIC_REMOTEKEY);
        SetOptional(features, PAYMENT_SECRET);
        SetOptional(features, BASIC_MPP);
        SetCompulsory(features, OPTION_POST_QUANTUM);
        SetCompulsory(features, OPTION_KYBER_TRANSPORT);
        return features;
    }

    /**
     * Check feature compatibility between local and remote.
     */
    bool AreCompatible(uint64_t local, uint64_t remote);

    /**
     * Get human-readable feature names.
     */
    std::string ToString(uint64_t features);
}

/**
 * Lightning peer information.
 */
struct PeerInfo {
    uint64_t peer_id{0};              // Internal peer ID
    wallet::CPubKey node_id;          // Remote node's public key
    std::string address;              // Network address (IP:port or .onion)
    PeerState state{PeerState::DISCONNECTED};
    uint64_t local_features{0};       // Our advertised features
    uint64_t remote_features{0};      // Their advertised features
    int64_t connect_time{0};          // When connected
    int64_t last_message_time{0};     // Last message received
    uint32_t ping_time_ms{0};         // Latest ping RTT
    bool inbound{false};              // Is inbound connection

    // Channel state
    std::vector<ChannelId> channels;   // Active channels with this peer

    // Gossip sync state
    uint32_t gossip_timestamp{0};     // Last gossip timestamp
    bool gossip_sync_complete{false}; // Initial sync done
};

/**
 * Pending HTLC information for tracking.
 */
struct PendingHTLC {
    uint256 payment_hash;
    ChannelId channel_id;
    uint64_t htlc_id;
    CAmount amount_mint;
    uint32_t cltv_expiry;
    int64_t timestamp;
    bool incoming;

    // For forwarding
    std::optional<ChannelId> forward_channel;
    std::optional<uint64_t> forward_htlc_id;
};

/**
 * Callbacks for Lightning peer events.
 */
struct PeerCallbacks {
    // Connection events
    std::function<void(uint64_t peer_id, const wallet::CPubKey& node_id)> on_connected;
    std::function<void(uint64_t peer_id, const std::string& reason)> on_disconnected;

    // Channel events
    std::function<void(const ChannelId& channel_id, uint64_t peer_id)> on_channel_opened;
    std::function<void(const ChannelId& channel_id, const std::string& reason)> on_channel_closed;
    std::function<void(const ChannelId& channel_id, ChannelState old_state, ChannelState new_state)> on_channel_state_changed;

    // Payment events
    std::function<void(const uint256& payment_hash, CAmount amount)> on_payment_received;
    std::function<void(const uint256& payment_hash, bool success, const std::string& error)> on_payment_complete;
    std::function<void(const PendingHTLC& htlc)> on_htlc_forward_request;

    // Gossip events
    std::function<void(const ChannelInfo& channel)> on_channel_announcement;
    std::function<void(const ChannelPolicy& policy)> on_channel_update;
    std::function<void(const NodeInfo& node)> on_node_announcement;
};

/**
 * Lightning peer connection.
 *
 * Manages a single connection to a Lightning Network peer.
 */
class LightningPeer {
public:
    LightningPeer(uint64_t peer_id, const wallet::CPubKey& node_id, bool inbound);
    ~LightningPeer();

    // Prevent copying
    LightningPeer(const LightningPeer&) = delete;
    LightningPeer& operator=(const LightningPeer&) = delete;

    /**
     * Get peer ID.
     */
    uint64_t GetId() const { return m_peer_id; }

    /**
     * Get remote node ID.
     */
    const wallet::CPubKey& GetNodeId() const { return m_node_id; }

    /**
     * Get current state.
     */
    PeerState GetState() const { return m_state; }

    /**
     * Get peer info.
     */
    PeerInfo GetInfo() const;

    /**
     * Process an incoming message.
     */
    bool ProcessMessage(MessageType type, const std::vector<uint8_t>& payload);

    /**
     * Queue a message for sending.
     */
    void QueueMessage(MessageType type, const std::vector<uint8_t>& payload);

    /**
     * Get next message to send.
     */
    std::optional<std::pair<MessageType, std::vector<uint8_t>>> GetNextMessage();

    /**
     * Send init message.
     */
    void SendInit();

    /**
     * Send ping message.
     */
    void SendPing();

    /**
     * Process pong response.
     */
    void ProcessPong(uint16_t bytes_len);

    /**
     * Add a channel to this peer.
     */
    void AddChannel(const ChannelId& channel_id);

    /**
     * Remove a channel from this peer.
     */
    void RemoveChannel(const ChannelId& channel_id);

    /**
     * Get channels with this peer.
     */
    std::vector<ChannelId> GetChannels() const;

    /**
     * Set callbacks.
     */
    void SetCallbacks(const PeerCallbacks& callbacks) { m_callbacks = callbacks; }

    /**
     * Mark as connected.
     */
    void SetConnected() { m_state = PeerState::CONNECTED; }

    /**
     * Start shutdown.
     */
    void InitiateShutdown();

    /**
     * Check if peer is usable.
     */
    bool IsConnected() const { return m_state == PeerState::CONNECTED; }

    /**
     * Update last message time.
     */
    void UpdateLastMessageTime();

    /**
     * Get time since last message.
     */
    int64_t GetTimeSinceLastMessage() const;

private:
    uint64_t m_peer_id;
    wallet::CPubKey m_node_id;
    PeerState m_state{PeerState::DISCONNECTED};
    bool m_inbound;

    uint64_t m_local_features{FeatureBits::GetDefaultFeatures()};
    uint64_t m_remote_features{0};

    int64_t m_connect_time{0};
    int64_t m_last_message_time{0};
    int64_t m_last_ping_time{0};
    uint32_t m_ping_rtt_ms{0};
    uint16_t m_pending_ping_bytes{0};

    std::vector<ChannelId> m_channels;
    mutable std::mutex m_channels_mutex;

    std::queue<std::pair<MessageType, std::vector<uint8_t>>> m_send_queue;
    mutable std::mutex m_queue_mutex;

    PeerCallbacks m_callbacks;

    // Message handlers
    bool HandleInit(const std::vector<uint8_t>& payload);
    bool HandlePing(const std::vector<uint8_t>& payload);
    bool HandlePong(const std::vector<uint8_t>& payload);
    bool HandleError(const std::vector<uint8_t>& payload);
    bool HandleWarning(const std::vector<uint8_t>& payload);
};

/**
 * Lightning peer manager.
 *
 * Manages connections to Lightning Network peers.
 */
class PeerManager {
public:
    /**
     * Configuration for peer manager.
     */
    struct Config {
        size_t max_peers{125};
        size_t target_outbound{8};
        int64_t ping_interval_ms{30000};
        int64_t connection_timeout_ms{10000};
        int64_t idle_timeout_ms{120000};
        bool enable_gossip{true};
    };

    PeerManager(const wallet::CKey& node_key, const Config& config);
    ~PeerManager();

    /**
     * Start the peer manager.
     */
    void Start();

    /**
     * Stop the peer manager.
     */
    void Stop();

    /**
     * Get our node public key.
     */
    const wallet::CPubKey& GetNodeId() const { return m_node_pubkey; }

    /**
     * Connect to a peer.
     *
     * @param address Network address (IP:port or .onion:port)
     * @param node_id Optional expected node ID
     * @return Peer ID on success, 0 on failure
     */
    uint64_t ConnectPeer(const std::string& address,
                         const std::optional<wallet::CPubKey>& node_id = std::nullopt);

    /**
     * Disconnect a peer.
     */
    void DisconnectPeer(uint64_t peer_id, const std::string& reason = "");

    /**
     * Get peer by ID.
     */
    std::shared_ptr<LightningPeer> GetPeer(uint64_t peer_id) const;

    /**
     * Get peer by node ID.
     */
    std::shared_ptr<LightningPeer> GetPeerByNodeId(const wallet::CPubKey& node_id) const;

    /**
     * Get all connected peers.
     */
    std::vector<std::shared_ptr<LightningPeer>> GetPeers() const;

    /**
     * Get peer info for all peers.
     */
    std::vector<PeerInfo> GetPeerInfos() const;

    /**
     * Get number of connected peers.
     */
    size_t GetPeerCount() const;

    /**
     * Check if we're connected to a node.
     */
    bool IsConnected(const wallet::CPubKey& node_id) const;

    /**
     * Set callbacks.
     */
    void SetCallbacks(const PeerCallbacks& callbacks);

    /**
     * Process incoming data from a peer.
     */
    void ProcessIncomingData(uint64_t peer_id, const std::vector<uint8_t>& data);

    /**
     * Get outgoing data for a peer.
     */
    std::vector<uint8_t> GetOutgoingData(uint64_t peer_id);

    /**
     * Handle inbound connection.
     */
    uint64_t HandleInboundConnection(const wallet::CPubKey& node_id, const std::string& address);

    /**
     * Get network graph.
     */
    NetworkGraph& GetNetworkGraph() { return m_graph; }
    const NetworkGraph& GetNetworkGraph() const { return m_graph; }

    /**
     * Request gossip sync from a peer.
     */
    void RequestGossipSync(uint64_t peer_id, uint32_t first_timestamp = 0);

    /**
     * Broadcast a channel announcement.
     */
    void BroadcastChannelAnnouncement(const ChannelInfo& channel);

    /**
     * Broadcast a channel update.
     */
    void BroadcastChannelUpdate(const ChannelPolicy& policy);

    /**
     * Broadcast a node announcement.
     */
    void BroadcastNodeAnnouncement();

private:
    wallet::CPubKey m_node_pubkey;
    Config m_config;
    std::atomic<bool> m_running{false};

    mutable std::mutex m_peers_mutex;
    std::map<uint64_t, std::shared_ptr<LightningPeer>> m_peers;
    std::map<std::vector<uint8_t>, uint64_t> m_node_to_peer;  // node_id -> peer_id
    uint64_t m_next_peer_id{1};

    NetworkGraph m_graph;
    PeerCallbacks m_callbacks;

    std::thread m_maintenance_thread;

    /**
     * Maintenance loop (pings, timeouts, etc).
     */
    void MaintenanceLoop();

    /**
     * Create a new peer.
     */
    std::shared_ptr<LightningPeer> CreatePeer(const wallet::CPubKey& node_id, bool inbound);

    /**
     * Remove a peer.
     */
    void RemovePeer(uint64_t peer_id);

    /**
     * Handle gossip message.
     */
    void HandleGossip(uint64_t peer_id, MessageType type, const std::vector<uint8_t>& payload);
};

/**
 * Gossip manager for network graph updates.
 */
class GossipManager {
public:
    GossipManager(NetworkGraph& graph, PeerManager& peers);

    /**
     * Process a channel announcement.
     */
    bool ProcessChannelAnnouncement(const std::vector<uint8_t>& data, uint64_t from_peer);

    /**
     * Process a channel update.
     */
    bool ProcessChannelUpdate(const std::vector<uint8_t>& data, uint64_t from_peer);

    /**
     * Process a node announcement.
     */
    bool ProcessNodeAnnouncement(const std::vector<uint8_t>& data, uint64_t from_peer);

    /**
     * Create channel announcement for our channel.
     */
    std::vector<uint8_t> CreateChannelAnnouncement(
        const ChannelInfo& channel,
        const wallet::CKey& node_key);

    /**
     * Create channel update for our channel.
     */
    std::vector<uint8_t> CreateChannelUpdate(
        const ChannelPolicy& policy,
        const wallet::CKey& node_key);

    /**
     * Create node announcement.
     */
    std::vector<uint8_t> CreateNodeAnnouncement(
        const NodeInfo& node,
        const wallet::CKey& node_key);

    /**
     * Get channels to sync.
     */
    std::vector<ShortChannelId> GetChannelsToSync(uint32_t since_timestamp);

    /**
     * Prune stale gossip.
     */
    void PruneStaleGossip(uint32_t max_age_seconds);

private:
    NetworkGraph& m_graph;
    PeerManager& m_peers;

    // Track recently seen gossip to avoid re-broadcasting
    std::set<uint256> m_seen_announcements;
    static constexpr size_t MAX_SEEN_CACHE = 10000;

    /**
     * Verify announcement signatures.
     */
    bool VerifyChannelAnnouncement(const std::vector<uint8_t>& data);
    bool VerifyChannelUpdate(const std::vector<uint8_t>& data);
    bool VerifyNodeAnnouncement(const std::vector<uint8_t>& data);
};

} // namespace lightning

#endif // INTCOIN_LIGHTNING_PEER_H
