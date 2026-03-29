// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <lightning/gossipsync.h>

#include <algorithm>
#include <ctime>
#include <cstring>
#ifdef USE_ZLIB
#include <zlib.h>
#endif

namespace lightning {

// ============================================================================
// Query Rate Limiter
// ============================================================================

QueryRateLimiter::QueryRateLimiter()
    : m_config{}
{
}

QueryRateLimiter::QueryRateLimiter(const Config& config)
    : m_config(config)
{
}

bool QueryRateLimiter::AllowQuery(uint64_t peer_id)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto now = std::chrono::steady_clock::now();
    auto& state = m_peer_states[peer_id];

    // Initialize window start if needed
    if (state.window_start == std::chrono::steady_clock::time_point{}) {
        state.window_start = now;
    }

    // Check if window has expired
    auto window_duration = std::chrono::seconds(m_config.window_seconds);
    if (now - state.window_start > window_duration) {
        // Reset window
        state.queries = 0;
        state.window_start = now;
    }

    // Check if within limits (allow burst)
    if (state.queries >= m_config.max_queries + m_config.burst_allowance) {
        state.rejected++;
        return false;
    }

    state.queries++;
    return true;
}

bool QueryRateLimiter::AllowChannelRangeQuery(uint64_t peer_id, uint32_t num_blocks)
{
    // First check general rate limit
    if (!AllowQuery(peer_id)) {
        return false;
    }

    // Check block range limit
    if (num_blocks > m_config.max_blocks_per_query) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_peer_states[peer_id].rejected++;
        return false;
    }

    return true;
}

bool QueryRateLimiter::AllowShortChannelIdsQuery(uint64_t peer_id, uint32_t num_scids)
{
    // First check general rate limit
    if (!AllowQuery(peer_id)) {
        return false;
    }

    // Check SCID count limit
    if (num_scids > m_config.max_scids_per_query) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_peer_states[peer_id].rejected++;
        return false;
    }

    return true;
}

void QueryRateLimiter::ResetPeer(uint64_t peer_id)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_peer_states.erase(peer_id);
}

QueryRateLimiter::PeerStats QueryRateLimiter::GetPeerStats(uint64_t peer_id) const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_peer_states.find(peer_id);
    if (it == m_peer_states.end()) {
        return PeerStats{};
    }

    PeerStats stats;
    stats.queries_in_window = it->second.queries;
    stats.queries_rejected = it->second.rejected;
    stats.window_start = it->second.window_start;
    return stats;
}

void QueryRateLimiter::UpdateConfig(const Config& config)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_config = config;
}

void QueryRateLimiter::CleanupExpiredWindows()
{
    auto now = std::chrono::steady_clock::now();
    auto window_duration = std::chrono::seconds(m_config.window_seconds * 2);  // Keep for 2x window

    for (auto it = m_peer_states.begin(); it != m_peer_states.end(); ) {
        if (now - it->second.window_start > window_duration) {
            it = m_peer_states.erase(it);
        } else {
            ++it;
        }
    }
}

// ============================================================================
// Query Channel Range Message
// ============================================================================

std::vector<uint8_t> QueryChannelRangeMessage::Serialize() const {
    std::vector<uint8_t> data;

    // chain_hash (32 bytes)
    data.insert(data.end(), chain_hash.begin(), chain_hash.end());

    // first_blocknum (4 bytes)
    data.push_back((first_blocknum >> 24) & 0xFF);
    data.push_back((first_blocknum >> 16) & 0xFF);
    data.push_back((first_blocknum >> 8) & 0xFF);
    data.push_back(first_blocknum & 0xFF);

    // number_of_blocks (4 bytes)
    data.push_back((number_of_blocks >> 24) & 0xFF);
    data.push_back((number_of_blocks >> 16) & 0xFF);
    data.push_back((number_of_blocks >> 8) & 0xFF);
    data.push_back(number_of_blocks & 0xFF);

    // Optional TLV for query_option_flags
    if (query_option_flags) {
        data.push_back(1);  // Type
        data.push_back(1);  // Length
        data.push_back(*query_option_flags);
    }

    return data;
}

bool QueryChannelRangeMessage::Deserialize(const std::vector<uint8_t>& data) {
    if (data.size() < 40) return false;

    // chain_hash
    std::copy(data.begin(), data.begin() + 32, chain_hash.begin());

    // first_blocknum
    first_blocknum = (static_cast<uint32_t>(data[32]) << 24) |
                     (static_cast<uint32_t>(data[33]) << 16) |
                     (static_cast<uint32_t>(data[34]) << 8) |
                     static_cast<uint32_t>(data[35]);

    // number_of_blocks
    number_of_blocks = (static_cast<uint32_t>(data[36]) << 24) |
                       (static_cast<uint32_t>(data[37]) << 16) |
                       (static_cast<uint32_t>(data[38]) << 8) |
                       static_cast<uint32_t>(data[39]);

    // Parse TLV
    size_t offset = 40;
    while (offset + 2 <= data.size()) {
        uint8_t type = data[offset++];
        uint8_t length = data[offset++];
        if (offset + length > data.size()) break;

        if (type == 1 && length == 1) {
            query_option_flags = data[offset];
        }
        offset += length;
    }

    return true;
}

// ============================================================================
// Reply Channel Range Message
// ============================================================================

std::vector<uint8_t> ReplyChannelRangeMessage::Serialize() const {
    std::vector<uint8_t> data;

    // chain_hash
    data.insert(data.end(), chain_hash.begin(), chain_hash.end());

    // first_blocknum
    data.push_back((first_blocknum >> 24) & 0xFF);
    data.push_back((first_blocknum >> 16) & 0xFF);
    data.push_back((first_blocknum >> 8) & 0xFF);
    data.push_back(first_blocknum & 0xFF);

    // number_of_blocks
    data.push_back((number_of_blocks >> 24) & 0xFF);
    data.push_back((number_of_blocks >> 16) & 0xFF);
    data.push_back((number_of_blocks >> 8) & 0xFF);
    data.push_back(number_of_blocks & 0xFF);

    // sync_complete
    data.push_back(sync_complete);

    // encoded_short_channel_ids length (2 bytes)
    uint16_t len = static_cast<uint16_t>(encoded_short_channel_ids.size());
    data.push_back((len >> 8) & 0xFF);
    data.push_back(len & 0xFF);

    // encoded_short_channel_ids
    data.insert(data.end(), encoded_short_channel_ids.begin(),
                encoded_short_channel_ids.end());

    // TLV for timestamps
    if (!timestamps.empty()) {
        // Type 1 for timestamps
        data.push_back(1);
        size_t ts_len = timestamps.size() * 8;
        data.push_back((ts_len >> 8) & 0xFF);
        data.push_back(ts_len & 0xFF);

        for (const auto& [ts1, ts2] : timestamps) {
            data.push_back((ts1 >> 24) & 0xFF);
            data.push_back((ts1 >> 16) & 0xFF);
            data.push_back((ts1 >> 8) & 0xFF);
            data.push_back(ts1 & 0xFF);
            data.push_back((ts2 >> 24) & 0xFF);
            data.push_back((ts2 >> 16) & 0xFF);
            data.push_back((ts2 >> 8) & 0xFF);
            data.push_back(ts2 & 0xFF);
        }
    }

    return data;
}

bool ReplyChannelRangeMessage::Deserialize(const std::vector<uint8_t>& data) {
    if (data.size() < 43) return false;

    std::copy(data.begin(), data.begin() + 32, chain_hash.begin());

    first_blocknum = (static_cast<uint32_t>(data[32]) << 24) |
                     (static_cast<uint32_t>(data[33]) << 16) |
                     (static_cast<uint32_t>(data[34]) << 8) |
                     static_cast<uint32_t>(data[35]);

    number_of_blocks = (static_cast<uint32_t>(data[36]) << 24) |
                       (static_cast<uint32_t>(data[37]) << 16) |
                       (static_cast<uint32_t>(data[38]) << 8) |
                       static_cast<uint32_t>(data[39]);

    sync_complete = data[40];

    uint16_t len = (static_cast<uint16_t>(data[41]) << 8) |
                   static_cast<uint16_t>(data[42]);

    if (data.size() < 43 + static_cast<size_t>(len)) return false;

    encoded_short_channel_ids.assign(data.begin() + 43, data.begin() + 43 + static_cast<ptrdiff_t>(len));

    // Parse TLV for timestamps (simplified)
    // ...

    return true;
}

std::vector<ShortChannelId> ReplyChannelRangeMessage::DecodeChannelIds() const {
    return DecodeShortChannelIds(encoded_short_channel_ids);
}

// ============================================================================
// Query Short Channel IDs Message
// ============================================================================

std::vector<uint8_t> QueryShortChannelIdsMessage::Serialize() const {
    std::vector<uint8_t> data;

    data.insert(data.end(), chain_hash.begin(), chain_hash.end());

    uint16_t len = static_cast<uint16_t>(encoded_short_channel_ids.size());
    data.push_back((len >> 8) & 0xFF);
    data.push_back(len & 0xFF);

    data.insert(data.end(), encoded_short_channel_ids.begin(),
                encoded_short_channel_ids.end());

    // TLV for query_flags
    if (!query_flags.empty()) {
        data.push_back(1);  // Type
        data.push_back(static_cast<uint8_t>(query_flags.size()));
        data.insert(data.end(), query_flags.begin(), query_flags.end());
    }

    return data;
}

bool QueryShortChannelIdsMessage::Deserialize(const std::vector<uint8_t>& data) {
    if (data.size() < 34) return false;

    std::copy(data.begin(), data.begin() + 32, chain_hash.begin());

    uint16_t len = (static_cast<uint16_t>(data[32]) << 8) |
                   static_cast<uint16_t>(data[33]);

    if (data.size() < 34 + static_cast<size_t>(len)) return false;

    encoded_short_channel_ids.assign(data.begin() + 34, data.begin() + 34 + static_cast<ptrdiff_t>(len));

    return true;
}

void QueryShortChannelIdsMessage::SetChannelIds(
    const std::vector<ShortChannelId>& scids) {
    encoded_short_channel_ids = EncodeShortChannelIds(scids, true);
}

std::vector<ShortChannelId> QueryShortChannelIdsMessage::GetChannelIds() const {
    return DecodeShortChannelIds(encoded_short_channel_ids);
}

// ============================================================================
// Reply Short Channel IDs End Message
// ============================================================================

std::vector<uint8_t> ReplyShortChannelIdsEndMessage::Serialize() const {
    std::vector<uint8_t> data;
    data.insert(data.end(), chain_hash.begin(), chain_hash.end());
    data.push_back(full_information);
    return data;
}

bool ReplyShortChannelIdsEndMessage::Deserialize(const std::vector<uint8_t>& data) {
    if (data.size() < 33) return false;
    std::copy(data.begin(), data.begin() + 32, chain_hash.begin());
    full_information = data[32];
    return true;
}

// ============================================================================
// Gossip Timestamp Filter Message
// ============================================================================

std::vector<uint8_t> GossipTimestampFilterMessage::Serialize() const {
    std::vector<uint8_t> data;
    data.insert(data.end(), chain_hash.begin(), chain_hash.end());

    data.push_back((first_timestamp >> 24) & 0xFF);
    data.push_back((first_timestamp >> 16) & 0xFF);
    data.push_back((first_timestamp >> 8) & 0xFF);
    data.push_back(first_timestamp & 0xFF);

    data.push_back((timestamp_range >> 24) & 0xFF);
    data.push_back((timestamp_range >> 16) & 0xFF);
    data.push_back((timestamp_range >> 8) & 0xFF);
    data.push_back(timestamp_range & 0xFF);

    return data;
}

bool GossipTimestampFilterMessage::Deserialize(const std::vector<uint8_t>& data) {
    if (data.size() < 40) return false;

    std::copy(data.begin(), data.begin() + 32, chain_hash.begin());

    first_timestamp = (static_cast<uint32_t>(data[32]) << 24) |
                      (static_cast<uint32_t>(data[33]) << 16) |
                      (static_cast<uint32_t>(data[34]) << 8) |
                      static_cast<uint32_t>(data[35]);

    timestamp_range = (static_cast<uint32_t>(data[36]) << 24) |
                      (static_cast<uint32_t>(data[37]) << 16) |
                      (static_cast<uint32_t>(data[38]) << 8) |
                      static_cast<uint32_t>(data[39]);

    return true;
}

// ============================================================================
// Gossip Sync Manager
// ============================================================================

GossipSyncManager::GossipSyncManager(NetworkGraph& graph, const uint256& chain_hash)
    : m_graph(graph), m_chain_hash(chain_hash) {}

GossipSyncManager::~GossipSyncManager() = default;

void GossipSyncManager::StartInitialSync(uint64_t peer_id, uint32_t first_block,
                                          uint32_t num_blocks) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_peer_states.find(peer_id);
    if (it == m_peer_states.end()) {
        RegisterPeer(peer_id);
        it = m_peer_states.find(peer_id);
    }

    auto& state = it->second;
    state.range_query_active = true;
    state.range_first_block = first_block;
    state.range_num_blocks = num_blocks > 0 ? num_blocks : 0xFFFFFFFF;
    state.range_received_blocks = 0;
    state.pending_channel_ids.clear();

    // Send initial range query
    SendQueryChannelRange(peer_id, first_block, BLOCKS_PER_RANGE_REPLY,
                          QueryFlags::WANT_TIMESTAMPS);
}

bool GossipSyncManager::IsSyncInProgress(uint64_t peer_id) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    auto it = m_peer_states.find(peer_id);
    if (it == m_peer_states.end()) return false;
    return it->second.range_query_active || it->second.scid_query_active;
}

bool GossipSyncManager::IsSyncComplete(uint64_t peer_id) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    auto it = m_peer_states.find(peer_id);
    if (it == m_peer_states.end()) return false;
    return it->second.initial_sync_complete;
}

float GossipSyncManager::GetSyncProgress(uint64_t peer_id) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    auto it = m_peer_states.find(peer_id);
    if (it == m_peer_states.end()) return 0.0f;

    const auto& state = it->second;
    if (state.initial_sync_complete) return 1.0f;
    if (!state.range_query_active) return 0.0f;
    if (state.range_num_blocks == 0) return 0.0f;

    return static_cast<float>(state.range_received_blocks) /
           static_cast<float>(state.range_num_blocks);
}

void GossipSyncManager::HandleQueryChannelRange(
    uint64_t peer_id, const QueryChannelRangeMessage& msg) {

    // Verify chain hash
    if (msg.chain_hash != m_chain_hash) {
        return;
    }

    // Check rate limit
    if (!m_rate_limiter.AllowChannelRangeQuery(peer_id, msg.number_of_blocks)) {
        // Rate limited - silently drop the request
        // Could optionally send an error message
        return;
    }

    // Get channels in range
    auto scids = GetChannelsInRange(msg.first_blocknum, msg.number_of_blocks);

    // Send replies in chunks
    for (size_t i = 0; i < scids.size(); i += MAX_SCIDS_PER_REPLY) {
        size_t end = std::min(i + MAX_SCIDS_PER_REPLY, scids.size());
        std::vector<ShortChannelId> chunk(scids.begin() + i, scids.begin() + end);

        bool complete = (end >= scids.size());
        SendReplyChannelRange(peer_id, msg.first_blocknum, msg.number_of_blocks,
                              chunk, complete);
    }

    // If no channels, still send empty reply
    if (scids.empty()) {
        SendReplyChannelRange(peer_id, msg.first_blocknum, msg.number_of_blocks,
                              {}, true);
    }
}

void GossipSyncManager::HandleReplyChannelRange(
    uint64_t peer_id, const ReplyChannelRangeMessage& msg) {

    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_peer_states.find(peer_id);
    if (it == m_peer_states.end()) return;

    auto& state = it->second;
    if (!state.range_query_active) return;

    // Decode and store channel IDs
    auto scids = msg.DecodeChannelIds();
    ProcessReceivedChannelIds(peer_id, scids);

    state.range_received_blocks += msg.number_of_blocks;

    if (msg.sync_complete) {
        state.range_query_active = false;

        // Start querying for channel details
        if (!state.pending_channel_ids.empty()) {
            state.scid_query_active = true;
            ContinueScidQuery(peer_id);
        } else {
            state.initial_sync_complete = true;
        }
    } else {
        // Request next range
        uint32_t next_block = msg.first_blocknum + msg.number_of_blocks;
        SendQueryChannelRange(peer_id, next_block, BLOCKS_PER_RANGE_REPLY,
                              QueryFlags::WANT_TIMESTAMPS);
    }
}

void GossipSyncManager::HandleQueryShortChannelIds(
    uint64_t peer_id, const QueryShortChannelIdsMessage& msg) {

    if (msg.chain_hash != m_chain_hash) return;

    auto scids = msg.GetChannelIds();

    // Check rate limit
    if (!m_rate_limiter.AllowShortChannelIdsQuery(peer_id, static_cast<uint32_t>(scids.size()))) {
        // Rate limited - send empty reply
        SendReplyShortChannelIdsEnd(peer_id, false);
        return;
    }

    // Send gossip for each requested channel
    for (const auto& scid : scids) {
        SendChannelGossip(peer_id, scid);
    }

    // Send end message
    SendReplyShortChannelIdsEnd(peer_id, true);
}

void GossipSyncManager::HandleReplyShortChannelIdsEnd(
    uint64_t peer_id, const ReplyShortChannelIdsEndMessage& msg) {

    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_peer_states.find(peer_id);
    if (it == m_peer_states.end()) return;

    auto& state = it->second;

    // Continue with remaining SCIDs
    if (!state.pending_channel_ids.empty()) {
        ContinueScidQuery(peer_id);
    } else {
        state.scid_query_active = false;
        state.initial_sync_complete = true;
    }
}

void GossipSyncManager::HandleGossipTimestampFilter(
    uint64_t peer_id, const GossipTimestampFilterMessage& msg) {

    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_peer_states.find(peer_id);
    if (it == m_peer_states.end()) {
        RegisterPeer(peer_id);
        it = m_peer_states.find(peer_id);
    }

    it->second.gossip_timestamp_filter = msg.first_timestamp;
    it->second.gossip_timestamp_range = msg.timestamp_range;
}

void GossipSyncManager::SendQueryChannelRange(
    uint64_t peer_id, uint32_t first_block, uint32_t num_blocks, uint8_t options) {

    QueryChannelRangeMessage msg;
    msg.chain_hash = m_chain_hash;
    msg.first_blocknum = first_block;
    msg.number_of_blocks = num_blocks;

    if (options != 0) {
        msg.query_option_flags = options;
    }

    if (m_send_message) {
        m_send_message(peer_id, MessageType::QUERY_CHANNEL_RANGE, msg.Serialize());
    }
}

void GossipSyncManager::SendReplyChannelRange(
    uint64_t peer_id, uint32_t first_block, uint32_t num_blocks,
    const std::vector<ShortChannelId>& scids, bool complete) {

    ReplyChannelRangeMessage msg;
    msg.chain_hash = m_chain_hash;
    msg.first_blocknum = first_block;
    msg.number_of_blocks = num_blocks;
    msg.sync_complete = complete ? 1 : 0;
    msg.encoded_short_channel_ids = EncodeShortChannelIds(scids, true);

    if (m_send_message) {
        m_send_message(peer_id, MessageType::REPLY_CHANNEL_RANGE, msg.Serialize());
    }
}

void GossipSyncManager::SendQueryShortChannelIds(
    uint64_t peer_id, const std::vector<ShortChannelId>& scids) {

    QueryShortChannelIdsMessage msg;
    msg.chain_hash = m_chain_hash;
    msg.SetChannelIds(scids);

    if (m_send_message) {
        m_send_message(peer_id, MessageType::QUERY_SHORT_CHANNEL_IDS,
                       msg.Serialize());
    }
}

void GossipSyncManager::SendChannelGossip(uint64_t peer_id, ShortChannelId scid) {
    const ChannelInfo* channel = m_graph.GetChannel(scid);
    if (!channel) return;

    // Would send channel_announcement and channel_updates here
    // ...
}

void GossipSyncManager::SendReplyShortChannelIdsEnd(uint64_t peer_id, bool full_info) {
    ReplyShortChannelIdsEndMessage msg;
    msg.chain_hash = m_chain_hash;
    msg.full_information = full_info ? 1 : 0;

    if (m_send_message) {
        m_send_message(peer_id, MessageType::REPLY_SHORT_CHANNEL_IDS_END,
                       msg.Serialize());
    }
}

void GossipSyncManager::SendGossipTimestampFilter(
    uint64_t peer_id, uint32_t first_timestamp, uint32_t range) {

    GossipTimestampFilterMessage msg;
    msg.chain_hash = m_chain_hash;
    msg.first_timestamp = first_timestamp;
    msg.timestamp_range = range;

    if (m_send_message) {
        m_send_message(peer_id, MessageType::GOSSIP_TIMESTAMP_FILTER,
                       msg.Serialize());
    }
}

bool GossipSyncManager::PassesTimestampFilter(uint64_t peer_id, uint32_t timestamp) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_peer_states.find(peer_id);
    if (it == m_peer_states.end()) return true;

    const auto& state = it->second;
    uint32_t filter_end = state.gossip_timestamp_filter + state.gossip_timestamp_range;

    return timestamp >= state.gossip_timestamp_filter && timestamp <= filter_end;
}

std::vector<ShortChannelId> GossipSyncManager::GetChannelsInRange(
    uint32_t first_block, uint32_t num_blocks) const {

    std::vector<ShortChannelId> result;

    auto channels = m_graph.GetAllChannels();
    for (const auto* channel : channels) {
        uint32_t block = channel->short_channel_id.GetBlockHeight();
        if (block >= first_block && block < first_block + num_blocks) {
            result.push_back(channel->short_channel_id);
        }
    }

    // Sort by SCID
    std::sort(result.begin(), result.end());

    return result;
}

std::vector<std::pair<uint32_t, uint32_t>> GossipSyncManager::GetChannelTimestamps(
    const std::vector<ShortChannelId>& scids) const {

    std::vector<std::pair<uint32_t, uint32_t>> timestamps;
    timestamps.reserve(scids.size());

    for (const auto& scid : scids) {
        const ChannelInfo* channel = m_graph.GetChannel(scid);
        if (channel) {
            uint32_t ts1 = channel->policy1_to_2 ? channel->policy1_to_2->timestamp : 0;
            uint32_t ts2 = channel->policy2_to_1 ? channel->policy2_to_1->timestamp : 0;
            timestamps.emplace_back(ts1, ts2);
        } else {
            timestamps.emplace_back(0, 0);
        }
    }

    return timestamps;
}

std::vector<std::pair<uint32_t, uint32_t>> GossipSyncManager::GetChannelChecksums(
    const std::vector<ShortChannelId>& scids) const {

    std::vector<std::pair<uint32_t, uint32_t>> checksums;
    checksums.reserve(scids.size());

    for (const auto& scid : scids) {
        const ChannelInfo* channel = m_graph.GetChannel(scid);
        if (channel) {
            uint32_t cs1 = channel->policy1_to_2 ?
                           CalculateGossipChecksum(*channel->policy1_to_2) : 0;
            uint32_t cs2 = channel->policy2_to_1 ?
                           CalculateGossipChecksum(*channel->policy2_to_1) : 0;
            checksums.emplace_back(cs1, cs2);
        } else {
            checksums.emplace_back(0, 0);
        }
    }

    return checksums;
}

void GossipSyncManager::RegisterPeer(uint64_t peer_id) {
    std::lock_guard<std::mutex> lock(m_mutex);
    GossipSyncState state{};
    state.peer_id = peer_id;
    m_peer_states[peer_id] = state;
}

void GossipSyncManager::UnregisterPeer(uint64_t peer_id) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_peer_states.erase(peer_id);
    m_rate_limiter.ResetPeer(peer_id);
}

bool GossipSyncManager::IsRateLimited(uint64_t peer_id) const {
    // Check if the peer has been rate limited
    auto stats = m_rate_limiter.GetPeerStats(peer_id);
    return stats.queries_rejected > 0;
}

std::optional<GossipSyncState> GossipSyncManager::GetPeerState(uint64_t peer_id) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    auto it = m_peer_states.find(peer_id);
    if (it != m_peer_states.end()) {
        return it->second;
    }
    return std::nullopt;
}

std::vector<uint64_t> GossipSyncManager::GetPeers() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    std::vector<uint64_t> peers;
    for (const auto& [id, state] : m_peer_states) {
        peers.push_back(id);
    }
    return peers;
}

GossipSyncManager::SyncStats GossipSyncManager::GetStats() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    SyncStats stats;

    for (const auto& [id, state] : m_peer_states) {
        stats.total_channels_synced += state.channels_synced;
        stats.total_nodes_synced += state.nodes_synced;
        stats.pending_scid_queries += state.pending_channel_ids.size();
        if (state.range_query_active) {
            stats.active_range_queries++;
        }
    }

    return stats;
}

void GossipSyncManager::ContinueScidQuery(uint64_t peer_id) {
    auto it = m_peer_states.find(peer_id);
    if (it == m_peer_states.end()) return;

    auto& state = it->second;
    if (state.pending_channel_ids.empty()) {
        state.scid_query_active = false;
        state.initial_sync_complete = true;
        return;
    }

    // Take batch of SCIDs
    size_t batch_size = std::min(state.pending_channel_ids.size(), MAX_SCIDS_PER_QUERY);
    std::vector<ShortChannelId> batch(
        state.pending_channel_ids.begin(),
        state.pending_channel_ids.begin() + batch_size);

    state.pending_channel_ids.erase(
        state.pending_channel_ids.begin(),
        state.pending_channel_ids.begin() + batch_size);

    state.scid_query_sent += batch_size;
    SendQueryShortChannelIds(peer_id, batch);
}

void GossipSyncManager::ProcessReceivedChannelIds(
    uint64_t peer_id, const std::vector<ShortChannelId>& scids) {

    auto it = m_peer_states.find(peer_id);
    if (it == m_peer_states.end()) return;

    auto& state = it->second;

    // Filter to channels we don't have or are outdated
    for (const auto& scid : scids) {
        if (NeedsChannelData(scid, 0)) {
            state.pending_channel_ids.push_back(scid);
        }
    }
}

bool GossipSyncManager::NeedsChannelData(ShortChannelId scid, uint32_t timestamp) const {
    const ChannelInfo* channel = m_graph.GetChannel(scid);
    if (!channel) return true;

    // Check if we have outdated policy
    if (timestamp > 0) {
        uint32_t our_ts = 0;
        if (channel->policy1_to_2) our_ts = std::max(our_ts, channel->policy1_to_2->timestamp);
        if (channel->policy2_to_1) our_ts = std::max(our_ts, channel->policy2_to_1->timestamp);
        return timestamp > our_ts;
    }

    return false;
}

// ============================================================================
// Encoding Utilities
// ============================================================================

std::vector<uint8_t> EncodeShortChannelIds(
    const std::vector<ShortChannelId>& scids, bool compress) {

    // Encode as raw 8-byte values
    std::vector<uint8_t> raw;
    raw.reserve(scids.size() * 8);

    for (const auto& scid : scids) {
        for (int i = 7; i >= 0; --i) {
            raw.push_back((scid.id >> (i * 8)) & 0xFF);
        }
    }

#ifdef USE_ZLIB
    if (compress && !raw.empty()) {
        auto compressed = ZlibCompress(raw);
        if (!compressed.empty() && compressed.size() < raw.size()) {
            std::vector<uint8_t> result;
            result.push_back(static_cast<uint8_t>(EncodingType::ZLIB_COMPRESSED));
            result.insert(result.end(), compressed.begin(), compressed.end());
            return result;
        }
    }
#else
    (void)compress;  // Suppress unused parameter warning
#endif

    // Uncompressed
    std::vector<uint8_t> result;
    result.push_back(static_cast<uint8_t>(EncodingType::UNCOMPRESSED));
    result.insert(result.end(), raw.begin(), raw.end());
    return result;
}

std::vector<ShortChannelId> DecodeShortChannelIds(const std::vector<uint8_t>& data) {
    std::vector<ShortChannelId> result;
    if (data.empty()) return result;

    std::vector<uint8_t> raw;
    [[maybe_unused]] EncodingType type = static_cast<EncodingType>(data[0]);

#ifdef USE_ZLIB
    if (type == EncodingType::ZLIB_COMPRESSED) {
        raw = ZlibDecompress(
            std::vector<uint8_t>(data.begin() + 1, data.end()),
            8 * 1000000);  // Max 1M channels
    } else
#endif
    {
        raw.assign(data.begin() + 1, data.end());
    }

    // Parse 8-byte SCIDs
    for (size_t i = 0; i + 8 <= raw.size(); i += 8) {
        uint64_t id = 0;
        for (int j = 0; j < 8; ++j) {
            id = (id << 8) | raw[i + j];
        }
        result.emplace_back(id);
    }

    return result;
}

#ifdef USE_ZLIB
std::vector<uint8_t> ZlibCompress(const std::vector<uint8_t>& data) {
    if (data.empty()) return {};

    std::vector<uint8_t> compressed;
    compressed.resize(compressBound(data.size()));

    uLongf compressed_size = compressed.size();
    int result = compress2(
        compressed.data(), &compressed_size,
        data.data(), data.size(),
        Z_DEFAULT_COMPRESSION);

    if (result != Z_OK) {
        return {};
    }

    compressed.resize(compressed_size);
    return compressed;
}

std::vector<uint8_t> ZlibDecompress(const std::vector<uint8_t>& data, size_t max_size) {
    if (data.empty()) return {};

    std::vector<uint8_t> decompressed;
    decompressed.resize(std::min(max_size, data.size() * 10));

    uLongf decompressed_size = decompressed.size();
    int result = uncompress(
        decompressed.data(), &decompressed_size,
        data.data(), data.size());

    if (result == Z_BUF_ERROR && decompressed.size() < max_size) {
        // Need more space
        decompressed.resize(max_size);
        decompressed_size = max_size;
        result = uncompress(
            decompressed.data(), &decompressed_size,
            data.data(), data.size());
    }

    if (result != Z_OK) {
        return {};
    }

    decompressed.resize(decompressed_size);
    return decompressed;
}
#endif // USE_ZLIB

uint32_t CalculateGossipChecksum(const ChannelPolicy& policy) {
    // CRC32 of policy fields
    std::vector<uint8_t> data;

    // short_channel_id
    for (int i = 7; i >= 0; --i) {
        data.push_back((policy.short_channel_id.id >> (i * 8)) & 0xFF);
    }

    // timestamp
    for (int i = 3; i >= 0; --i) {
        data.push_back((policy.timestamp >> (i * 8)) & 0xFF);
    }

    // cltv_expiry_delta
    data.push_back((policy.cltv_expiry_delta >> 8) & 0xFF);
    data.push_back(policy.cltv_expiry_delta & 0xFF);

    // htlc_minimum_mint
    for (int i = 7; i >= 0; --i) {
        data.push_back((policy.htlc_minimum_mint >> (i * 8)) & 0xFF);
    }

    // fee_base_mint
    for (int i = 3; i >= 0; --i) {
        data.push_back((policy.base_fee_mint >> (i * 8)) & 0xFF);
    }

    // fee_proportional_millionths
    for (int i = 3; i >= 0; --i) {
        data.push_back((policy.fee_rate_ppm >> (i * 8)) & 0xFF);
    }

#ifdef USE_ZLIB
    return crc32(0, data.data(), data.size());
#else
    // Simple CRC32 fallback when zlib is not available
    uint32_t crc = 0xFFFFFFFF;
    for (size_t i = 0; i < data.size(); ++i) {
        crc ^= data[i];
        for (int j = 0; j < 8; ++j) {
            crc = (crc >> 1) ^ (0xEDB88320 & (-(crc & 1)));
        }
    }
    return ~crc;
#endif
}

} // namespace lightning
