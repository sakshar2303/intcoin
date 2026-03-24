// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_LIGHTNING_GOSSIPSYNC_H
#define INTCOIN_LIGHTNING_GOSSIPSYNC_H

#include <lightning/messages.h>
#include <lightning/router.h>
#include <primitives/uint256.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <vector>

namespace lightning {

// ============================================================================
// Query Rate Limiter
// ============================================================================

/**
 * Rate limiter for gossip queries.
 *
 * Prevents DoS attacks by limiting the rate of queries per peer.
 * Uses a token bucket algorithm with configurable limits.
 */
class QueryRateLimiter {
public:
    /**
     * Rate limit configuration.
     */
    struct Config {
        // Maximum queries per time window
        uint32_t max_queries{10};

        // Time window in seconds
        uint32_t window_seconds{60};

        // Maximum range of blocks per query_channel_range
        uint32_t max_blocks_per_query{10000};

        // Maximum number of short_channel_ids per query
        uint32_t max_scids_per_query{8000};

        // Burst allowance (extra queries allowed in short bursts)
        uint32_t burst_allowance{5};
    };

    QueryRateLimiter();
    explicit QueryRateLimiter(const Config& config);

    /**
     * Check if a query is allowed for a peer.
     *
     * @param peer_id Peer identifier
     * @return True if query is allowed, false if rate limited
     */
    bool AllowQuery(uint64_t peer_id);

    /**
     * Check if a channel range query is within limits.
     *
     * @param peer_id Peer identifier
     * @param num_blocks Number of blocks requested
     * @return True if allowed
     */
    bool AllowChannelRangeQuery(uint64_t peer_id, uint32_t num_blocks);

    /**
     * Check if a short channel IDs query is within limits.
     *
     * @param peer_id Peer identifier
     * @param num_scids Number of short channel IDs requested
     * @return True if allowed
     */
    bool AllowShortChannelIdsQuery(uint64_t peer_id, uint32_t num_scids);

    /**
     * Reset rate limit state for a peer.
     *
     * Called when peer disconnects.
     */
    void ResetPeer(uint64_t peer_id);

    /**
     * Get rate limit statistics for a peer.
     */
    struct PeerStats {
        uint32_t queries_in_window{0};
        uint32_t queries_rejected{0};
        std::chrono::steady_clock::time_point window_start;
    };
    PeerStats GetPeerStats(uint64_t peer_id) const;

    /**
     * Update configuration.
     */
    void UpdateConfig(const Config& config);

private:
    struct PeerState {
        uint32_t queries{0};
        uint32_t rejected{0};
        std::chrono::steady_clock::time_point window_start;
    };

    Config m_config;
    mutable std::mutex m_mutex;
    std::map<uint64_t, PeerState> m_peer_states;

    void CleanupExpiredWindows();
};

/**
 * BOLT #7: P2P Node and Channel Discovery - Gossip Sync
 *
 * This module implements gossip synchronization queries:
 * - query_channel_range: Request channel IDs in a block range
 * - reply_channel_range: Response with channel IDs
 * - query_short_channel_ids: Request full gossip for specific channels
 * - reply_short_channel_ids_end: Indicates query completion
 * - gossip_timestamp_filter: Set timestamp filter for gossip
 */

// ============================================================================
// Gossip Query Messages
// ============================================================================

/**
 * Query channel range message (type 263).
 *
 * Requests short_channel_ids for channels in a block height range.
 */
struct QueryChannelRangeMessage : Message {
    uint256 chain_hash;
    uint32_t first_blocknum{0};
    uint32_t number_of_blocks{0};

    // Optional TLV
    std::optional<uint8_t> query_option_flags;  // timestamps, checksums

    MessageType GetType() const override { return MessageType::QUERY_CHANNEL_RANGE; }
    std::vector<uint8_t> Serialize() const override;
    bool Deserialize(const std::vector<uint8_t>& data) override;
};

/**
 * Reply channel range message (type 264).
 *
 * Contains short_channel_ids for a portion of the queried range.
 */
struct ReplyChannelRangeMessage : Message {
    uint256 chain_hash;
    uint32_t first_blocknum{0};
    uint32_t number_of_blocks{0};
    uint8_t sync_complete{0};  // 1 = final message in range

    // Encoded short_channel_ids (zlib compressed)
    std::vector<uint8_t> encoded_short_channel_ids;

    // Optional TLV for timestamps
    std::vector<std::pair<uint32_t, uint32_t>> timestamps;  // node1, node2

    // Optional TLV for checksums
    std::vector<std::pair<uint32_t, uint32_t>> checksums;   // node1, node2

    MessageType GetType() const override { return MessageType::REPLY_CHANNEL_RANGE; }
    std::vector<uint8_t> Serialize() const override;
    bool Deserialize(const std::vector<uint8_t>& data) override;

    /**
     * Decode short_channel_ids from encoded data.
     */
    std::vector<ShortChannelId> DecodeChannelIds() const;
};

/**
 * Query short channel IDs message (type 261).
 *
 * Requests full gossip messages for specific channels.
 */
struct QueryShortChannelIdsMessage : Message {
    uint256 chain_hash;
    std::vector<uint8_t> encoded_short_channel_ids;

    // Optional TLV query flags
    std::vector<uint8_t> query_flags;  // Per-SCID flags

    MessageType GetType() const override { return MessageType::QUERY_SHORT_CHANNEL_IDS; }
    std::vector<uint8_t> Serialize() const override;
    bool Deserialize(const std::vector<uint8_t>& data) override;

    /**
     * Encode short_channel_ids for transmission.
     */
    void SetChannelIds(const std::vector<ShortChannelId>& scids);

    /**
     * Decode short_channel_ids from message.
     */
    std::vector<ShortChannelId> GetChannelIds() const;
};

/**
 * Reply short channel IDs end message (type 262).
 *
 * Indicates completion of gossip query.
 */
struct ReplyShortChannelIdsEndMessage : Message {
    uint256 chain_hash;
    uint8_t full_information{1};  // 1 = all info sent, 0 = partial

    MessageType GetType() const override { return MessageType::REPLY_SHORT_CHANNEL_IDS_END; }
    std::vector<uint8_t> Serialize() const override;
    bool Deserialize(const std::vector<uint8_t>& data) override;
};

/**
 * Gossip timestamp filter message (type 265).
 *
 * Sets filter for receiving gossip only after certain timestamp.
 */
struct GossipTimestampFilterMessage : Message {
    uint256 chain_hash;
    uint32_t first_timestamp{0};
    uint32_t timestamp_range{0xFFFFFFFF};

    MessageType GetType() const override { return MessageType::GOSSIP_TIMESTAMP_FILTER; }
    std::vector<uint8_t> Serialize() const override;
    bool Deserialize(const std::vector<uint8_t>& data) override;
};

// ============================================================================
// Encoding Formats
// ============================================================================

/**
 * Encoding type for short_channel_ids.
 */
enum class EncodingType : uint8_t {
    UNCOMPRESSED = 0,       // Plain 8-byte SCIDs
    ZLIB_COMPRESSED = 1     // Zlib compressed
};

/**
 * Query flag bits.
 */
namespace QueryFlags {
    constexpr uint8_t WANT_CHECKSUMS = 0x01;
    constexpr uint8_t WANT_TIMESTAMPS = 0x02;
}

// ============================================================================
// Gossip Sync State
// ============================================================================

/**
 * State of gossip sync with a peer.
 */
struct GossipSyncState {
    uint64_t peer_id{0};
    bool initial_sync_complete{false};

    // Range query state
    bool range_query_active{false};
    uint32_t range_first_block{0};
    uint32_t range_num_blocks{0};
    uint32_t range_received_blocks{0};
    std::vector<ShortChannelId> pending_channel_ids;

    // SCID query state
    bool scid_query_active{false};
    size_t scid_query_sent{0};
    size_t scid_query_received{0};

    // Timestamp filter
    uint32_t gossip_timestamp_filter{0};
    uint32_t gossip_timestamp_range{0xFFFFFFFF};

    // Statistics
    size_t channels_synced{0};
    size_t nodes_synced{0};
    int64_t last_message_time{0};
};

// ============================================================================
// Gossip Sync Manager
// ============================================================================

/**
 * Callback for sending gossip messages.
 */
using GossipMessageCallback = std::function<
    void(uint64_t peer_id, MessageType type, const std::vector<uint8_t>& data)>;

/**
 * Gossip synchronization manager.
 *
 * Coordinates initial gossip sync and ongoing gossip updates.
 */
class GossipSyncManager {
public:
    GossipSyncManager(NetworkGraph& graph, const uint256& chain_hash);
    ~GossipSyncManager();

    /**
     * Set message sender callback.
     */
    void SetMessageCallback(GossipMessageCallback callback) {
        m_send_message = std::move(callback);
    }

    // ========================================================================
    // Initial Sync
    // ========================================================================

    /**
     * Start initial gossip sync with a peer.
     *
     * @param peer_id Peer to sync with
     * @param first_block Starting block height
     * @param num_blocks Number of blocks to query (0 = to chain tip)
     */
    void StartInitialSync(uint64_t peer_id, uint32_t first_block = 0,
                          uint32_t num_blocks = 0);

    /**
     * Check if initial sync is in progress.
     */
    bool IsSyncInProgress(uint64_t peer_id) const;

    /**
     * Check if initial sync is complete.
     */
    bool IsSyncComplete(uint64_t peer_id) const;

    /**
     * Get sync progress (0.0 - 1.0).
     */
    float GetSyncProgress(uint64_t peer_id) const;

    // ========================================================================
    // Message Handling
    // ========================================================================

    /**
     * Handle query_channel_range from peer.
     */
    void HandleQueryChannelRange(uint64_t peer_id,
                                  const QueryChannelRangeMessage& msg);

    /**
     * Handle reply_channel_range from peer.
     */
    void HandleReplyChannelRange(uint64_t peer_id,
                                  const ReplyChannelRangeMessage& msg);

    /**
     * Handle query_short_channel_ids from peer.
     */
    void HandleQueryShortChannelIds(uint64_t peer_id,
                                     const QueryShortChannelIdsMessage& msg);

    /**
     * Handle reply_short_channel_ids_end from peer.
     */
    void HandleReplyShortChannelIdsEnd(uint64_t peer_id,
                                        const ReplyShortChannelIdsEndMessage& msg);

    /**
     * Handle gossip_timestamp_filter from peer.
     */
    void HandleGossipTimestampFilter(uint64_t peer_id,
                                      const GossipTimestampFilterMessage& msg);

    // ========================================================================
    // Channel Range Queries
    // ========================================================================

    /**
     * Send query_channel_range to peer.
     */
    void SendQueryChannelRange(uint64_t peer_id, uint32_t first_block,
                                uint32_t num_blocks, uint8_t options = 0);

    /**
     * Send reply_channel_range to peer.
     */
    void SendReplyChannelRange(uint64_t peer_id, uint32_t first_block,
                                uint32_t num_blocks,
                                const std::vector<ShortChannelId>& scids,
                                bool complete);

    // ========================================================================
    // SCID Queries
    // ========================================================================

    /**
     * Send query_short_channel_ids to peer.
     */
    void SendQueryShortChannelIds(uint64_t peer_id,
                                   const std::vector<ShortChannelId>& scids);

    /**
     * Send reply with channel gossip.
     */
    void SendChannelGossip(uint64_t peer_id, ShortChannelId scid);

    /**
     * Send reply_short_channel_ids_end.
     */
    void SendReplyShortChannelIdsEnd(uint64_t peer_id, bool full_info);

    // ========================================================================
    // Timestamp Filters
    // ========================================================================

    /**
     * Send gossip_timestamp_filter to peer.
     */
    void SendGossipTimestampFilter(uint64_t peer_id, uint32_t first_timestamp,
                                    uint32_t range = 0xFFFFFFFF);

    /**
     * Check if gossip message passes peer's filter.
     */
    bool PassesTimestampFilter(uint64_t peer_id, uint32_t timestamp) const;

    // ========================================================================
    // Graph Queries
    // ========================================================================

    /**
     * Get channels in a block range.
     */
    std::vector<ShortChannelId> GetChannelsInRange(uint32_t first_block,
                                                    uint32_t num_blocks) const;

    /**
     * Get channel timestamps.
     */
    std::vector<std::pair<uint32_t, uint32_t>> GetChannelTimestamps(
        const std::vector<ShortChannelId>& scids) const;

    /**
     * Get channel checksums.
     */
    std::vector<std::pair<uint32_t, uint32_t>> GetChannelChecksums(
        const std::vector<ShortChannelId>& scids) const;

    // ========================================================================
    // Peer Management
    // ========================================================================

    /**
     * Register a new peer.
     */
    void RegisterPeer(uint64_t peer_id);

    /**
     * Unregister a peer.
     */
    void UnregisterPeer(uint64_t peer_id);

    /**
     * Get peer sync state.
     */
    std::optional<GossipSyncState> GetPeerState(uint64_t peer_id) const;

    /**
     * Get all registered peers.
     */
    std::vector<uint64_t> GetPeers() const;

    // ========================================================================
    // Statistics
    // ========================================================================

    struct SyncStats {
        size_t total_channels_synced{0};
        size_t total_nodes_synced{0};
        size_t pending_scid_queries{0};
        size_t active_range_queries{0};
    };

    SyncStats GetStats() const;

    /**
     * Check if a query from a peer is rate limited.
     *
     * @param peer_id Peer identifier
     * @return True if query should be rejected due to rate limiting
     */
    bool IsRateLimited(uint64_t peer_id) const;

    /**
     * Get the rate limiter (for configuration).
     */
    QueryRateLimiter& GetRateLimiter() { return m_rate_limiter; }
    const QueryRateLimiter& GetRateLimiter() const { return m_rate_limiter; }

private:
    NetworkGraph& m_graph;
    uint256 m_chain_hash;
    GossipMessageCallback m_send_message;
    QueryRateLimiter m_rate_limiter;

    std::map<uint64_t, GossipSyncState> m_peer_states;
    mutable std::mutex m_mutex;

    // Query batching
    static constexpr size_t MAX_SCIDS_PER_QUERY = 100;
    static constexpr size_t MAX_SCIDS_PER_REPLY = 8000;
    static constexpr uint32_t BLOCKS_PER_RANGE_REPLY = 1000;

    /**
     * Continue SCID queries for peer after receiving channel info.
     */
    void ContinueScidQuery(uint64_t peer_id);

    /**
     * Process received channel IDs from range query.
     */
    void ProcessReceivedChannelIds(uint64_t peer_id,
                                    const std::vector<ShortChannelId>& scids);

    /**
     * Check if we need channel data (not already in graph or outdated).
     */
    bool NeedsChannelData(ShortChannelId scid, uint32_t timestamp) const;
};

// ============================================================================
// Encoding/Compression Utilities
// ============================================================================

/**
 * Encode short_channel_ids for transmission.
 *
 * @param scids Channel IDs to encode
 * @param compress Use zlib compression
 * @return Encoded data with type prefix
 */
std::vector<uint8_t> EncodeShortChannelIds(
    const std::vector<ShortChannelId>& scids,
    bool compress = true);

/**
 * Decode short_channel_ids from received data.
 *
 * @param data Encoded data with type prefix
 * @return Decoded channel IDs
 */
std::vector<ShortChannelId> DecodeShortChannelIds(
    const std::vector<uint8_t>& data);

#ifdef USE_ZLIB
/**
 * Compress data using zlib.
 */
std::vector<uint8_t> ZlibCompress(const std::vector<uint8_t>& data);

/**
 * Decompress zlib data.
 */
std::vector<uint8_t> ZlibDecompress(const std::vector<uint8_t>& data,
                                     size_t max_size = 1000000);
#endif

/**
 * Calculate gossip checksum for channel update.
 *
 * CRC32 of: [signature | chain_hash | short_channel_id | timestamp |
 *            message_flags | channel_flags | cltv_expiry_delta |
 *            htlc_minimum_mint | fee_base_mint | fee_proportional_millionths |
 *            htlc_maximum_mint]
 */
uint32_t CalculateGossipChecksum(const ChannelPolicy& policy);

} // namespace lightning

#endif // INTCOIN_LIGHTNING_GOSSIPSYNC_H
