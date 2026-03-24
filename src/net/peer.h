// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_NET_PEER_H
#define INTCOIN_NET_PEER_H

#include <net/netaddress.h>
#include <net/protocol.h>
#include <net/transport.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <queue>
#include <string>
#include <vector>

namespace net {

// Security limits for peer buffers
static constexpr size_t MAX_SEND_QUEUE_SIZE = 10 * 1024 * 1024;    // 10 MB send queue limit
static constexpr size_t MAX_RECV_BUFFER_SIZE = 10 * 1024 * 1024;   // 10 MB receive buffer limit
static constexpr size_t RECV_BUFFER_COMPACT_THRESHOLD = 64 * 1024; // Compact when consumed > 64KB

/**
 * Peer connection state.
 */
enum class PeerState {
    DISCONNECTED,       // Not connected
    CONNECTING,         // TCP connection in progress
    CONNECTED,          // TCP connected, handshake pending
    HANDSHAKING,        // Protocol handshake in progress
    READY,              // Fully connected and ready
    DISCONNECTING,      // Disconnect in progress
};

/**
 * Peer connection direction.
 */
enum class PeerDirection {
    INBOUND,            // Peer connected to us
    OUTBOUND,           // We connected to peer
    BOTH,               // Both directions (for counting)
};

/**
 * Reason for disconnection.
 */
enum class DisconnectReason {
    NONE,
    REQUESTED,          // We requested disconnect
    PEER_REQUESTED,     // Peer requested disconnect
    TIMEOUT_EXPIRED,    // Connection timed out (not TIMEOUT - Windows macro)
    PROTOCOL_ERROR,     // Protocol violation
    HANDSHAKE_FAILED,   // Handshake failed
    MISBEHAVING,        // Peer misbehaved
    DUPLICATE_CONN,     // Duplicate connection
    TOO_MANY_CONNECTIONS,
    BANNED,
    SOCK_ERROR,         // Socket error (not SOCKET_ERROR - Windows macro)
    NETWORK_ERROR,      // General network error
    CONNECTION_FAILED,  // Connection attempt failed
    PEER_DISCONNECTED,  // Peer disconnected normally (not DISCONNECTED - used elsewhere)
};

/**
 * VERSION/VERACK handshake state for dual-acknowledgment protocol.
 *
 * Both peers must exchange VERSION and VERACK before the connection
 * is considered ready for normal message processing.
 *
 * Flow:
 *   1. Both peers send VERSION after transport is established
 *   2. Upon receiving VERSION, send VERACK
 *   3. Connection ready when both VERSION and VERACK received
 *
 * Thread Safety: Uses atomic bools for thread-safe flag access.
 */
struct HandshakeState {
    // Our side (atomic for thread safety)
    std::atomic<bool> versionSent{false};        // We sent our VERSION
    std::atomic<bool> verackSent{false};         // We sent VERACK (after receiving their VERSION)

    // Their side (atomic for thread safety)
    std::atomic<bool> versionReceived{false};    // We received their VERSION
    std::atomic<bool> verackReceived{false};     // We received their VERACK

    // Timing (atomic for thread safety)
    std::atomic<int64_t> handshakeStartTime{0};  // When handshake started (Unix timestamp)
    std::atomic<int64_t> versionSentTime{0};     // When we sent VERSION
    std::atomic<int64_t> versionRecvTime{0};     // When we received VERSION

    // Check if handshake is complete (both sides acknowledged)
    bool IsComplete() const {
        return versionSent.load() && verackSent.load() &&
               versionReceived.load() && verackReceived.load();
    }

    // Check if we're waiting for peer's response
    bool IsWaitingForPeer() const {
        return versionSent.load() && (!versionReceived.load() || !verackReceived.load());
    }

    // Check if handshake timed out (default: 60 seconds)
    bool IsTimedOut(int64_t nowSeconds, int64_t timeoutSeconds = 60) const {
        int64_t startTime = handshakeStartTime.load();
        if (startTime == 0) return false;
        return (nowSeconds - startTime) > timeoutSeconds;
    }

    // Reset handshake state
    void Reset() {
        versionSent.store(false);
        verackSent.store(false);
        versionReceived.store(false);
        verackReceived.store(false);
        handshakeStartTime.store(0);
        versionSentTime.store(0);
        versionRecvTime.store(0);
    }
};

/**
 * Per-peer rate limiting configuration.
 */
struct PeerRateLimits {
    uint64_t nMaxSendBytesPerSec{0};    // 0 = unlimited
    uint64_t nMaxRecvBytesPerSec{0};    // 0 = unlimited
    uint32_t nMaxAddrPerDay{1000};      // Max ADDR messages per day
    uint32_t nMaxInvPerSec{100};        // Max INV items per second

    bool IsUnlimited() const {
        return nMaxSendBytesPerSec == 0 && nMaxRecvBytesPerSec == 0;
    }
};

/**
 * Per-peer rate limiting state.
 */
struct PeerRateState {
    // Rolling window for bandwidth calculation
    int64_t nWindowStart{0};            // Start of current window (Unix timestamp)
    uint64_t nBytesSentInWindow{0};     // Bytes sent in current window
    uint64_t nBytesRecvInWindow{0};     // Bytes received in current window

    // ADDR rate limiting
    int64_t nAddrDayStart{0};           // Start of ADDR day (Unix timestamp)
    uint32_t nAddrCount{0};             // ADDR count in current day

    // INV rate limiting (per-second)
    int64_t nInvSecondStart{0};         // Start of INV second
    uint32_t nInvCount{0};              // INV count in current second

    // Throttling state
    bool fSendThrottled{false};         // Currently throttled on send
    bool fRecvThrottled{false};         // Currently throttled on recv
    int64_t nThrottledUntil{0};         // Throttled until this time

    void ResetWindow(int64_t now) {
        nWindowStart = now;
        nBytesSentInWindow = 0;
        nBytesRecvInWindow = 0;
    }
};

/**
 * Statistics for a peer connection.
 */
struct PeerStats {
    // Bytes transferred
    uint64_t nBytesSent{0};
    uint64_t nBytesRecv{0};

    // Messages transferred
    uint64_t nMessagesSent{0};
    uint64_t nMessagesRecv{0};

    // Timing
    int64_t nConnectTime{0};        // Unix timestamp of connection
    int64_t nLastSend{0};           // Unix timestamp of last send
    int64_t nLastRecv{0};           // Unix timestamp of last receive
    int64_t nLastPing{0};           // Unix timestamp of last ping sent
    int64_t nLastPong{0};           // Unix timestamp of last pong received

    // Ping/latency
    int64_t nPingTime{0};           // Last measured ping time (microseconds)
    int64_t nMinPingTime{0};        // Minimum observed ping time
    uint64_t nPingNonce{0};         // Nonce for current outstanding ping

    // Version info
    int32_t nVersion{0};            // Peer's protocol version
    uint64_t nServices{0};          // Peer's service flags
    std::string strSubVer;          // Peer's user agent
    int32_t nStartingHeight{0};     // Peer's best known height at connect
    bool fRelay{true};              // Whether peer relays transactions

    // Rate limiting
    PeerRateLimits rateLimits;      // Rate limit configuration
    PeerRateState rateState;        // Current rate state
};

/**
 * Unique peer identifier.
 */
using PeerId = int64_t;

/**
 * Represents a connection to a peer.
 *
 * Thread Safety: Methods are thread-safe unless otherwise noted.
 */
class Peer {
public:
    /**
     * Create a peer connection.
     *
     * @param id  Unique peer identifier
     * @param addr  Peer address
     * @param direction  Connection direction
     * @param transport  Transport layer for this connection
     */
    Peer(PeerId id, const CAddress& addr, PeerDirection direction,
         std::unique_ptr<ITransport> transport);

    ~Peer();

    // Non-copyable
    Peer(const Peer&) = delete;
    Peer& operator=(const Peer&) = delete;

    // Movable
    Peer(Peer&& other) noexcept;
    Peer& operator=(Peer&& other) noexcept;

    // Identification
    PeerId GetId() const { return m_id; }
    const CAddress& GetAddress() const { return m_addr; }
    PeerDirection GetDirection() const { return m_direction; }
    bool IsInbound() const { return m_direction == PeerDirection::INBOUND; }
    bool IsOutbound() const { return m_direction == PeerDirection::OUTBOUND; }

    // State
    PeerState GetState() const;
    void SetState(PeerState state);
    bool IsConnected() const;
    bool IsReady() const;

    // Disconnect
    void RequestDisconnect(DisconnectReason reason);
    bool ShouldDisconnect() const;
    DisconnectReason GetDisconnectReason() const;

    // Transport
    ITransport& GetTransport() { return *m_transport; }
    const ITransport& GetTransport() const { return *m_transport; }
    TransportVersion GetTransportVersion() const { return m_transport->Version(); }

    // Statistics
    const PeerStats& GetStats() const { return m_stats; }
    PeerStats& GetStats() { return m_stats; }

    // Timing
    void UpdateLastSend();
    void UpdateLastRecv();
    int64_t GetLastSend() const { return m_stats.nLastSend; }
    int64_t GetLastRecv() const { return m_stats.nLastRecv; }
    int64_t GetConnectTime() const { return m_stats.nConnectTime; }

    // Message queue
    /**
     * Queue a message for sending.
     * @param msg Message to queue
     * @return true if queued, false if queue is full (exceeds MAX_SEND_QUEUE_SIZE)
     */
    bool QueueMessage(CNetMessage msg);
    bool HasMessagesToSend() const;
    std::optional<CNetMessage> GetNextMessage();
    size_t GetSendQueueSize() const;
    size_t GetSendQueueBytes() const;

    // Partial send buffer (for when socket would block mid-send)
    /**
     * Queue raw bytes for sending when socket write would block.
     * @param data Data bytes
     * @param offset Start position of unsent data
     * @return true if queued
     */
    bool QueuePartialSend(const std::vector<uint8_t>& data, size_t offset);

    /**
     * Check if there's pending partial send data.
     */
    bool HasPendingSendData() const;

    /**
     * Get pending send data.
     * @return Pointer to pending data and its size, or nullptr if none
     */
    const uint8_t* GetPendingSendData() const;
    size_t GetPendingSendSize() const;

    /**
     * Consume sent bytes from pending buffer.
     */
    void ConsumePendingSendData(size_t bytes);

    // Receive buffer
    /**
     * Append data to receive buffer.
     * @param data Data to append
     * @param len Length of data
     * @return true if appended, false if buffer would exceed MAX_RECV_BUFFER_SIZE
     */
    bool AppendRecvData(const uint8_t* data, size_t len);

    /**
     * Get pointer to unprocessed receive buffer data.
     * Returns a contiguous span of data that can be processed.
     */
    const uint8_t* GetRecvData() const {
        return m_recvBuffer.data() + m_recvBufferOffset;
    }
    size_t GetRecvBufferSize() const {
        return m_recvBuffer.size() - m_recvBufferOffset;
    }

    /**
     * Consume processed data from receive buffer.
     * Uses efficient offset-based tracking with periodic compaction.
     */
    void ConsumeRecvData(size_t len);

    // Version info (from VERSION message)
    void SetVersionInfo(int32_t version, uint64_t services,
                        const std::string& subVer, int32_t height, bool relay);
    bool HasVersionInfo() const { return m_stats.nVersion > 0; }

    // VERSION/VERACK handshake management
    HandshakeState& GetHandshakeState() { return m_handshakeState; }
    const HandshakeState& GetHandshakeState() const { return m_handshakeState; }

    /**
     * Mark VERSION as sent. Call when sending VERSION message.
     */
    void MarkVersionSent();

    /**
     * Mark VERSION as received. Call when receiving VERSION message.
     */
    void MarkVersionReceived();

    /**
     * Mark VERACK as sent. Call when sending VERACK message.
     */
    void MarkVerackSent();

    /**
     * Mark VERACK as received. Call when receiving VERACK message.
     */
    void MarkVerackReceived();

    /**
     * Check if handshake is complete (both VERSION and VERACK exchanged).
     */
    bool IsHandshakeComplete() const { return m_handshakeState.IsComplete(); }

    /**
     * Check if handshake has timed out.
     * @param timeoutSeconds Timeout in seconds (default 60)
     */
    bool IsHandshakeTimedOut(int64_t timeoutSeconds = 60) const;

    /**
     * Start the handshake timer.
     */
    void StartHandshake();

    // Ping management
    void SendPing(uint64_t nonce);
    bool HasOutstandingPing() const { return m_stats.nPingNonce != 0; }
    bool ProcessPong(uint64_t nonce);
    int64_t GetPingTime() const { return m_stats.nPingTime; }
    int64_t GetMinPingTime() const { return m_stats.nMinPingTime; }

    // Service flags
    bool HasService(ServiceFlags flag) const {
        return (m_stats.nServices & flag) == flag;
    }
    bool SupportsPostQuantum() const { return HasService(NODE_PQ); }

    // Rate limiting
    /**
     * Set rate limits for this peer.
     */
    void SetRateLimits(const PeerRateLimits& limits) {
        m_stats.rateLimits = limits;
    }

    /**
     * Get current rate limits.
     */
    const PeerRateLimits& GetRateLimits() const {
        return m_stats.rateLimits;
    }

    /**
     * Check if sending is currently throttled.
     * @param now Current Unix timestamp
     * @return true if should not send
     */
    bool IsSendThrottled(int64_t now) const;

    /**
     * Check if receiving is currently throttled.
     * @param now Current Unix timestamp
     * @return true if should not receive
     */
    bool IsRecvThrottled(int64_t now) const;

    /**
     * Record bytes sent for rate limiting.
     * @param bytes Number of bytes sent
     * @param now Current Unix timestamp
     * @return true if within limits, false if should throttle
     */
    bool RecordBytesSent(uint64_t bytes, int64_t now);

    /**
     * Record bytes received for rate limiting.
     * @param bytes Number of bytes received
     * @param now Current Unix timestamp
     * @return true if within limits, false if should throttle
     */
    bool RecordBytesRecv(uint64_t bytes, int64_t now);

    /**
     * Record ADDR message for rate limiting.
     * @param count Number of addresses in message
     * @param now Current Unix timestamp
     * @return true if within limits
     */
    bool RecordAddrMessage(uint32_t count, int64_t now);

    /**
     * Record INV items for rate limiting.
     * @param count Number of INV items
     * @param now Current Unix timestamp
     * @return true if within limits
     */
    bool RecordInvItems(uint32_t count, int64_t now);

    /**
     * Get current send rate (bytes per second).
     */
    uint64_t GetSendRate() const;

    /**
     * Get current receive rate (bytes per second).
     */
    uint64_t GetRecvRate() const;

    // String representation
    std::string ToString() const;

private:
    PeerId m_id;
    CAddress m_addr;
    PeerDirection m_direction;

    std::atomic<PeerState> m_state{PeerState::DISCONNECTED};
    std::atomic<DisconnectReason> m_disconnectReason{DisconnectReason::NONE};

    std::unique_ptr<ITransport> m_transport;

    PeerStats m_stats;

    // VERSION/VERACK handshake state
    HandshakeState m_handshakeState;

    // Send queue (protected by mutex)
    mutable std::mutex m_sendMutex;
    std::queue<CNetMessage> m_sendQueue;
    size_t m_sendQueueBytes{0};  // Track total bytes in send queue

    // Pending send buffer (raw bytes waiting to be sent, protected by m_sendMutex)
    std::vector<uint8_t> m_pendingSendBuffer;
    size_t m_pendingSendOffset{0};  // Start of unsent data

    // Receive buffer (not thread-safe, caller must synchronize)
    // Uses offset-based consumption with periodic compaction for O(1) amortized consume
    std::vector<uint8_t> m_recvBuffer;
    size_t m_recvBufferOffset{0};  // Start of unprocessed data
};

/**
 * Peer manager - tracks all connected peers.
 *
 * Thread Safety: All methods are thread-safe.
 */
class PeerManager {
public:
    PeerManager() = default;
    ~PeerManager() = default;

    // Non-copyable
    PeerManager(const PeerManager&) = delete;
    PeerManager& operator=(const PeerManager&) = delete;

    /**
     * Generate a new unique peer ID.
     */
    PeerId GeneratePeerId();

    /**
     * Add a peer.
     *
     * @param peer  Peer to add (takes ownership)
     * @return true if added, false if duplicate ID
     */
    bool AddPeer(std::unique_ptr<Peer> peer);

    /**
     * Remove a peer by ID.
     *
     * @param id  Peer ID
     * @return The removed peer, or nullptr if not found
     */
    std::unique_ptr<Peer> RemovePeer(PeerId id);

    /**
     * Get a peer by ID.
     *
     * @param id  Peer ID
     * @return Pointer to peer, or nullptr if not found
     */
    Peer* GetPeer(PeerId id);
    const Peer* GetPeer(PeerId id) const;

    /**
     * Get a peer by address.
     */
    Peer* GetPeerByAddress(const CService& addr);

    /**
     * Check if we're connected to an address.
     */
    bool IsConnected(const CService& addr) const;

    /**
     * Get all peer IDs.
     */
    std::vector<PeerId> GetPeerIds() const;

    /**
     * Get peer count.
     */
    size_t GetPeerCount() const;
    size_t GetInboundCount() const;
    size_t GetOutboundCount() const;

    /**
     * Iterate over all peers.
     *
     * @param func  Function to call for each peer (returns false to stop iteration)
     */
    void ForEachPeer(std::function<bool(Peer&)> func);
    void ForEachPeer(std::function<bool(const Peer&)> func) const;

    /**
     * Get peers needing service (messages to send, etc.).
     */
    std::vector<PeerId> GetPeersWithPendingMessages() const;

    /**
     * Disconnect all peers.
     */
    void DisconnectAll(DisconnectReason reason);

private:
    mutable std::mutex m_mutex;
    std::map<PeerId, std::unique_ptr<Peer>> m_peers;
    std::atomic<PeerId> m_nextId{1};
};

/**
 * Get current Unix timestamp in seconds.
 */
int64_t GetTime();

/**
 * Get current timestamp in microseconds.
 */
int64_t GetTimeMicros();

/**
 * Generate a random nonce for ping/pong.
 */
uint64_t GetRandNonce();

} // namespace net

#endif // INTCOIN_NET_PEER_H
