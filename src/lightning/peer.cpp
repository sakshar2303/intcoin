// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <lightning/peer.h>
#include <lightning/gossip_validation.h>
#include <crypto/impl/sha3/sha3.h>
#include <util/logging.h>
#include <util/serialize.h>

#include <algorithm>
#include <chrono>
#include <ctime>
#ifdef USE_ZLIB
#include <zlib.h>
#endif

#ifdef InitiateShutdown
#undef InitiateShutdown
#endif

namespace lightning {

// ============================================================================
// Features
// ============================================================================

namespace FeatureBits {

bool AreCompatible(uint64_t local, uint64_t remote) {
    // Check that we support all compulsory features the remote requires
    for (int bit = 0; bit < 64; bit += 2) {
        // Remote has compulsory feature
        if ((remote & (1ULL << bit)) != 0) {
            // We must support it (either compulsory or optional)
            if (!HasFeature(local, bit)) {
                return false;
            }
        }
        // We have compulsory feature
        if ((local & (1ULL << bit)) != 0) {
            // Remote must support it
            if (!HasFeature(remote, bit)) {
                return false;
            }
        }
    }
    return true;
}

std::string ToString(uint64_t features) {
    std::string result;

    auto addFeature = [&](uint64_t bit, const char* name) {
        if (HasFeature(features, bit)) {
            if (!result.empty()) result += ", ";
            result += name;
            if (IsCompulsory(features, bit)) {
                result += " (compulsory)";
            }
        }
    };

    addFeature(OPTION_DATA_LOSS_PROTECT, "data_loss_protect");
    addFeature(INITIAL_ROUTING_SYNC, "initial_routing_sync");
    addFeature(OPTION_UPFRONT_SHUTDOWN_SCRIPT, "upfront_shutdown_script");
    addFeature(GOSSIP_QUERIES, "gossip_queries");
    addFeature(VAR_ONION_OPTIN, "var_onion_optin");
    addFeature(GOSSIP_QUERIES_EX, "gossip_queries_ex");
    addFeature(OPTION_STATIC_REMOTEKEY, "static_remotekey");
    addFeature(PAYMENT_SECRET, "payment_secret");
    addFeature(BASIC_MPP, "basic_mpp");
    addFeature(OPTION_SUPPORT_LARGE_CHANNEL, "large_channel");
    addFeature(OPTION_ANCHOR_OUTPUTS, "anchor_outputs");
    addFeature(OPTION_ANCHORS_ZERO_FEE_HTLC_TX, "anchors_zero_fee");
    addFeature(OPTION_SHUTDOWN_ANYSEGWIT, "shutdown_anysegwit");
    addFeature(OPTION_DUAL_FUND, "dual_fund");
    addFeature(OPTION_SCID_ALIAS, "scid_alias");
    addFeature(OPTION_ZEROCONF, "zeroconf");
    addFeature(OPTION_TRAMPOLINE_ROUTING, "trampoline_routing");
    addFeature(OPTION_SPLICING, "splicing");
    addFeature(OPTION_POST_QUANTUM, "post_quantum");
    addFeature(OPTION_KYBER_TRANSPORT, "kyber_transport");

    return result.empty() ? "none" : result;
}

} // namespace FeatureBits

// ============================================================================
// LightningPeer
// ============================================================================

LightningPeer::LightningPeer(uint64_t peer_id, const wallet::CPubKey& node_id, bool inbound)
    : m_peer_id(peer_id)
    , m_node_id(node_id)
    , m_inbound(inbound)
    , m_connect_time(std::time(nullptr))
    , m_last_message_time(std::time(nullptr))
{
    m_state = PeerState::CONNECTING;
}

LightningPeer::~LightningPeer() = default;

PeerInfo LightningPeer::GetInfo() const {
    PeerInfo info;
    info.peer_id = m_peer_id;
    info.node_id = m_node_id;
    info.state = m_state;
    info.local_features = m_local_features;
    info.remote_features = m_remote_features;
    info.connect_time = m_connect_time;
    info.last_message_time = m_last_message_time;
    info.ping_time_ms = m_ping_rtt_ms;
    info.inbound = m_inbound;

    std::lock_guard<std::mutex> lock(m_channels_mutex);
    info.channels = m_channels;

    return info;
}

bool LightningPeer::ProcessMessage(MessageType type, const std::vector<uint8_t>& payload) {
    UpdateLastMessageTime();

    switch (type) {
        // Setup & Control
        case MessageType::INIT:
            return HandleInit(payload);
        case MessageType::PING:
            return HandlePing(payload);
        case MessageType::PONG:
            return HandlePong(payload);
        case MessageType::MSG_ERROR:
            return HandleError(payload);
        case MessageType::WARNING:
            return HandleWarning(payload);

        // Channel lifecycle
        case MessageType::OPEN_CHANNEL:
            return HandleOpenChannel(payload);
        case MessageType::ACCEPT_CHANNEL:
            return HandleAcceptChannel(payload);
        case MessageType::FUNDING_CREATED:
            return HandleFundingCreated(payload);
        case MessageType::FUNDING_SIGNED:
            return HandleFundingSigned(payload);
        case MessageType::CHANNEL_READY:
            return HandleChannelReady(payload);
        case MessageType::SHUTDOWN:
            return HandleShutdown(payload);
        case MessageType::CLOSING_SIGNED:
            return HandleClosingSigned(payload);

        // HTLC updates
        case MessageType::UPDATE_ADD_HTLC:
            return HandleUpdateAddHtlc(payload);
        case MessageType::UPDATE_FULFILL_HTLC:
            return HandleUpdateFulfillHtlc(payload);
        case MessageType::UPDATE_FAIL_HTLC:
            return HandleUpdateFailHtlc(payload);
        case MessageType::UPDATE_FAIL_MALFORMED_HTLC:
            return HandleUpdateFailMalformedHtlc(payload);

        // Commitment updates
        case MessageType::COMMITMENT_SIGNED:
            return HandleCommitmentSigned(payload);
        case MessageType::REVOKE_AND_ACK:
            return HandleRevokeAndAck(payload);
        case MessageType::UPDATE_FEE:
            return HandleUpdateFee(payload);

        // Channel reestablishment (BOLT #2)
        case MessageType::CHANNEL_REESTABLISH:
            return HandleChannelReestablish(payload);

        // Gossip
        case MessageType::CHANNEL_ANNOUNCEMENT:
            return HandleChannelAnnouncement(payload);
        case MessageType::NODE_ANNOUNCEMENT:
            return HandleNodeAnnouncement(payload);
        case MessageType::CHANNEL_UPDATE:
            return HandleChannelUpdate(payload);
        case MessageType::ANNOUNCEMENT_SIGNATURES:
            return HandleAnnouncementSignatures(payload);

        // Gossip queries (BOLT #7)
        case MessageType::QUERY_SHORT_CHANNEL_IDS:
            return HandleQueryShortChannelIds(payload);
        case MessageType::REPLY_SHORT_CHANNEL_IDS_END:
            return HandleReplyShortChannelIdsEnd(payload);
        case MessageType::QUERY_CHANNEL_RANGE:
            return HandleQueryChannelRange(payload);
        case MessageType::REPLY_CHANNEL_RANGE:
            return HandleReplyChannelRange(payload);
        case MessageType::GOSSIP_TIMESTAMP_FILTER:
            return HandleGossipTimestampFilter(payload);

        // Splicing (channel capacity adjustment)
        case MessageType::SPLICE_INIT:
            return HandleSpliceInit(payload);
        case MessageType::SPLICE_ACK:
            return HandleSpliceAck(payload);
        case MessageType::SPLICE_LOCKED:
            return HandleSpliceLocked(payload);

        // Dual-funding (interactive tx construction)
        case MessageType::TX_ADD_INPUT:
            return HandleTxAddInput(payload);
        case MessageType::TX_ADD_OUTPUT:
            return HandleTxAddOutput(payload);
        case MessageType::TX_REMOVE_INPUT:
            return HandleTxRemoveInput(payload);
        case MessageType::TX_REMOVE_OUTPUT:
            return HandleTxRemoveOutput(payload);
        case MessageType::TX_COMPLETE:
            return HandleTxComplete(payload);
        case MessageType::TX_SIGNATURES:
            return HandleTxSignatures(payload);
        case MessageType::TX_INIT_RBF:
            return HandleTxInitRbf(payload);
        case MessageType::TX_ACK_RBF:
            return HandleTxAckRbf(payload);
        case MessageType::TX_ABORT:
            return HandleTxAbort(payload);

        // Onion messages (BOLT #12)
        case MessageType::ONION_MESSAGE:
            return HandleOnionMessage(payload);

        default:
            // Unknown message type - ignore per BOLT #1
            return true;
    }
}

void LightningPeer::QueueMessage(MessageType type, const std::vector<uint8_t>& payload) {
    std::lock_guard<std::mutex> lock(m_queue_mutex);
    m_send_queue.push({type, payload});
}

std::optional<std::pair<MessageType, std::vector<uint8_t>>> LightningPeer::GetNextMessage() {
    std::lock_guard<std::mutex> lock(m_queue_mutex);
    if (m_send_queue.empty()) {
        return std::nullopt;
    }
    auto msg = m_send_queue.front();
    m_send_queue.pop();
    return msg;
}

void LightningPeer::SendInit() {
    // Build init message
    std::vector<uint8_t> payload;

    // Global features length (2 bytes) + global features (empty for now)
    payload.push_back(0);
    payload.push_back(0);

    // Local features length (2 bytes)
    uint16_t features_len = 8;  // 64 bits = 8 bytes
    payload.push_back((features_len >> 8) & 0xFF);
    payload.push_back(features_len & 0xFF);

    // Local features (little-endian)
    for (int i = 0; i < 8; i++) {
        payload.push_back((m_local_features >> (i * 8)) & 0xFF);
    }

    QueueMessage(MessageType::INIT, payload);
    m_state = PeerState::INIT_SENT;
}

void LightningPeer::SendPing() {
    // Build ping message
    std::vector<uint8_t> payload;

    // num_pong_bytes (2 bytes) - request some bytes back
    uint16_t pong_bytes = 4;
    payload.push_back((pong_bytes >> 8) & 0xFF);
    payload.push_back(pong_bytes & 0xFF);

    // byteslen (2 bytes) - padding we send
    uint16_t padding_len = 0;
    payload.push_back((padding_len >> 8) & 0xFF);
    payload.push_back(padding_len & 0xFF);

    m_pending_ping_bytes = pong_bytes;
    m_last_ping_time = std::time(nullptr);

    QueueMessage(MessageType::PING, payload);
}

void LightningPeer::ProcessPong(uint16_t bytes_len) {
    if (bytes_len == m_pending_ping_bytes) {
        int64_t now = std::time(nullptr);
        m_ping_rtt_ms = static_cast<uint32_t>((now - m_last_ping_time) * 1000);
        m_pending_ping_bytes = 0;
    }
}

void LightningPeer::AddChannel(const ChannelId& channel_id) {
    std::lock_guard<std::mutex> lock(m_channels_mutex);
    if (std::find(m_channels.begin(), m_channels.end(), channel_id) == m_channels.end()) {
        m_channels.push_back(channel_id);
    }
}

void LightningPeer::RemoveChannel(const ChannelId& channel_id) {
    std::lock_guard<std::mutex> lock(m_channels_mutex);
    m_channels.erase(
        std::remove(m_channels.begin(), m_channels.end(), channel_id),
        m_channels.end());
}

std::vector<ChannelId> LightningPeer::GetChannels() const {
    std::lock_guard<std::mutex> lock(m_channels_mutex);
    return m_channels;
}

// ============================================================================
// Interactive Transaction State Management (IIP-416)
// ============================================================================

InteractiveTxState* LightningPeer::StartInteractiveTx(const ChannelId& channel_id, bool is_initiator) {
    std::lock_guard<std::mutex> lock(m_interactive_tx_mutex);

    // Check if state already exists
    if (m_interactive_tx_states.find(channel_id) != m_interactive_tx_states.end()) {
        logging::GetLogger().Warning(logging::Category::NET, "LightningPeer::StartInteractiveTx",
            "Interactive tx state already exists for channel " + channel_id.id.ToString().substr(0, 16));
        return nullptr;
    }

    auto role = is_initiator ? InteractiveTxState::Role::INITIATOR : InteractiveTxState::Role::RESPONDER;
    auto state = std::make_unique<InteractiveTxState>(channel_id, role);
    InteractiveTxState* ptr = state.get();
    m_interactive_tx_states[channel_id] = std::move(state);

    logging::GetLogger().Debug(logging::Category::NET, "LightningPeer::StartInteractiveTx",
        "Started interactive tx for channel " + channel_id.id.ToString().substr(0, 16) +
        " as " + (is_initiator ? "initiator" : "responder"));

    return ptr;
}

InteractiveTxState* LightningPeer::GetInteractiveTxState(const ChannelId& channel_id) {
    std::lock_guard<std::mutex> lock(m_interactive_tx_mutex);
    auto it = m_interactive_tx_states.find(channel_id);
    return (it != m_interactive_tx_states.end()) ? it->second.get() : nullptr;
}

void LightningPeer::RemoveInteractiveTxState(const ChannelId& channel_id) {
    std::lock_guard<std::mutex> lock(m_interactive_tx_mutex);
    auto erased = m_interactive_tx_states.erase(channel_id);
    if (erased > 0) {
        logging::GetLogger().Debug(logging::Category::NET, "LightningPeer::RemoveInteractiveTxState",
            "Removed interactive tx state for channel " + channel_id.id.ToString().substr(0, 16));
    }
}

// ============================================================================
// Splice State Management (IIP-415)
// ============================================================================

SpliceState* LightningPeer::StartSplice(const ChannelId& channel_id, bool is_initiator) {
    std::lock_guard<std::mutex> lock(m_splice_mutex);

    // Check if splice already in progress
    if (m_splice_states.find(channel_id) != m_splice_states.end()) {
        logging::GetLogger().Warning(logging::Category::NET, "LightningPeer::StartSplice",
            "Splice already in progress for channel " + channel_id.id.ToString().substr(0, 16));
        return nullptr;
    }

    auto state = std::make_unique<SpliceState>(channel_id, is_initiator);
    SpliceState* ptr = state.get();
    m_splice_states[channel_id] = std::move(state);

    logging::GetLogger().Debug(logging::Category::NET, "LightningPeer::StartSplice",
        "Started splice for channel " + channel_id.id.ToString().substr(0, 16) +
        " as " + (is_initiator ? "initiator" : "responder"));

    return ptr;
}

SpliceState* LightningPeer::GetSpliceState(const ChannelId& channel_id) {
    std::lock_guard<std::mutex> lock(m_splice_mutex);
    auto it = m_splice_states.find(channel_id);
    return (it != m_splice_states.end()) ? it->second.get() : nullptr;
}

void LightningPeer::RemoveSpliceState(const ChannelId& channel_id) {
    std::lock_guard<std::mutex> lock(m_splice_mutex);
    auto erased = m_splice_states.erase(channel_id);
    if (erased > 0) {
        logging::GetLogger().Debug(logging::Category::NET, "LightningPeer::RemoveSpliceState",
            "Removed splice state for channel " + channel_id.id.ToString().substr(0, 16));
    }
}

void LightningPeer::InitiateShutdown() {
    m_state = PeerState::SHUTTING_DOWN;
}

void LightningPeer::UpdateLastMessageTime() {
    m_last_message_time = std::time(nullptr);
}

int64_t LightningPeer::GetTimeSinceLastMessage() const {
    return std::time(nullptr) - m_last_message_time;
}

bool LightningPeer::HandleInit(const std::vector<uint8_t>& payload) {
    if (payload.size() < 4) {
        return false;
    }

    size_t pos = 0;

    // Global features length
    uint16_t gflen = (payload[pos] << 8) | payload[pos + 1];
    pos += 2;

    if (pos + gflen > payload.size()) {
        return false;
    }
    pos += gflen;  // Skip global features

    // Local features length
    if (pos + 2 > payload.size()) {
        return false;
    }
    uint16_t lflen = (payload[pos] << 8) | payload[pos + 1];
    pos += 2;

    if (pos + lflen > payload.size()) {
        return false;
    }

    // Parse local features (little-endian)
    m_remote_features = 0;
    for (size_t i = 0; i < lflen && i < 8; i++) {
        m_remote_features |= static_cast<uint64_t>(payload[pos + i]) << (i * 8);
    }

    // Check compatibility
    if (!FeatureBits::AreCompatible(m_local_features, m_remote_features)) {
        logging::GetLogger().Warning(logging::Category::NET, "LightningPeer::HandleInit",
            "Feature incompatibility with peer " + std::to_string(m_peer_id));
        return false;
    }

    if (m_state == PeerState::INIT_SENT) {
        m_state = PeerState::CONNECTED;
        if (m_callbacks.on_connected) {
            m_callbacks.on_connected(m_peer_id, m_node_id);
        }
    } else {
        m_state = PeerState::INIT_RECEIVED;
        // Send our init
        SendInit();
        m_state = PeerState::CONNECTED;
        if (m_callbacks.on_connected) {
            m_callbacks.on_connected(m_peer_id, m_node_id);
        }
    }

    return true;
}

bool LightningPeer::HandlePing(const std::vector<uint8_t>& payload) {
    if (payload.size() < 4) {
        return false;
    }

    uint16_t num_pong_bytes = (payload[0] << 8) | payload[1];
    uint16_t byteslen = (payload[2] << 8) | payload[3];

    if (payload.size() < 4 + byteslen) {
        return false;
    }

    // Build pong response
    std::vector<uint8_t> pong_payload;

    // byteslen (2 bytes)
    pong_payload.push_back((num_pong_bytes >> 8) & 0xFF);
    pong_payload.push_back(num_pong_bytes & 0xFF);

    // Ignored bytes
    for (uint16_t i = 0; i < num_pong_bytes; i++) {
        pong_payload.push_back(0);
    }

    QueueMessage(MessageType::PONG, pong_payload);
    return true;
}

bool LightningPeer::HandlePong(const std::vector<uint8_t>& payload) {
    if (payload.size() < 2) {
        return false;
    }

    uint16_t byteslen = (payload[0] << 8) | payload[1];
    ProcessPong(byteslen);
    return true;
}

bool LightningPeer::HandleError(const std::vector<uint8_t>& payload) {
    if (payload.size() < 34) {
        return false;
    }

    // Channel ID (32 bytes)
    uint256 channel_hash;
    std::memcpy(channel_hash.begin(), payload.data(), 32);
    ChannelId channel_id(channel_hash);

    // Data length (2 bytes)
    uint16_t data_len = (payload[32] << 8) | payload[33];

    std::string error_msg;
    if (payload.size() >= 34 + data_len) {
        error_msg = std::string(payload.begin() + 34, payload.begin() + 34 + data_len);
    }

    logging::GetLogger().Warning(logging::Category::NET, "LightningPeer::HandleError",
        "Received error from peer " + std::to_string(m_peer_id) + ": " + error_msg);

    return true;
}

bool LightningPeer::HandleWarning(const std::vector<uint8_t>& payload) {
    // Same format as error
    return HandleError(payload);
}

bool LightningPeer::HandleChannelAnnouncement(const std::vector<uint8_t>& payload) {
    // Channel announcement validation is delegated to the PeerManager's GossipValidator
    // The callback provides the raw payload for validation

    // Minimum size check for Dilithium5:
    // 4 signatures (4 * 4627) + features(8) + chain_hash(32) + scid(8) + 4 pubkeys (4 * 2592)
    constexpr size_t MIN_SIZE = 4 * 4627 + 8 + 32 + 8 + 4 * 2592;

    if (payload.size() < MIN_SIZE) {
        logging::GetLogger().Warning(logging::Category::NET, "LightningPeer::HandleChannelAnnouncement",
            "Message too short: " + std::to_string(payload.size()) + " < " + std::to_string(MIN_SIZE));
        return false;
    }

    // Dispatch raw payload to callback for full validation by GossipManager
    if (m_callbacks.on_channel_announcement_raw) {
        m_callbacks.on_channel_announcement_raw(m_peer_id, payload);
    } else if (m_callbacks.on_channel_announcement) {
        // Legacy callback - parse basic info
        ChannelInfo info;
        m_callbacks.on_channel_announcement(info);
    }

    return true;
}

bool LightningPeer::HandleNodeAnnouncement(const std::vector<uint8_t>& payload) {
    // Node announcement validation delegated to GossipValidator
    // Minimum size: signature(4627) + features(8) + timestamp(4) + node_id(2592) + rgb(3) + alias(32) + addrlen(2)
    constexpr size_t MIN_SIZE = 4627 + 8 + 4 + 2592 + 3 + 32 + 2;

    if (payload.size() < MIN_SIZE) {
        logging::GetLogger().Warning(logging::Category::NET, "LightningPeer::HandleNodeAnnouncement",
            "Message too short: " + std::to_string(payload.size()) + " < " + std::to_string(MIN_SIZE));
        return false;
    }

    // Dispatch raw payload to callback for full validation
    if (m_callbacks.on_node_announcement_raw) {
        m_callbacks.on_node_announcement_raw(m_peer_id, payload);
    } else if (m_callbacks.on_node_announcement) {
        NodeInfo info;
        m_callbacks.on_node_announcement(info);
    }

    return true;
}

bool LightningPeer::HandleChannelUpdate(const std::vector<uint8_t>& payload) {
    // Channel update validation delegated to GossipValidator
    // Minimum size: signature(4627) + chain_hash(32) + scid(8) + timestamp(4) + flags(2) +
    //               cltv_delta(2) + htlc_min(8) + fee_base(4) + fee_prop(4)
    constexpr size_t MIN_SIZE = 4627 + 32 + 8 + 4 + 2 + 2 + 8 + 4 + 4;

    if (payload.size() < MIN_SIZE) {
        logging::GetLogger().Warning(logging::Category::NET, "LightningPeer::HandleChannelUpdate",
            "Message too short: " + std::to_string(payload.size()) + " < " + std::to_string(MIN_SIZE));
        return false;
    }

    // Dispatch raw payload to callback for full validation
    if (m_callbacks.on_channel_update_raw) {
        m_callbacks.on_channel_update_raw(m_peer_id, payload);
    } else if (m_callbacks.on_channel_update) {
        ChannelPolicy policy;
        m_callbacks.on_channel_update(policy);
    }

    return true;
}

// ============================================================================
// Channel Protocol Message Handlers
// ============================================================================

namespace {

// Helper functions for reading from byte vectors
uint16_t ReadU16BE(const uint8_t* data) {
    return (static_cast<uint16_t>(data[0]) << 8) | data[1];
}

uint32_t ReadU32BE(const uint8_t* data) {
    return (static_cast<uint32_t>(data[0]) << 24) |
           (static_cast<uint32_t>(data[1]) << 16) |
           (static_cast<uint32_t>(data[2]) << 8) |
           data[3];
}

uint64_t ReadU64BE(const uint8_t* data) {
    uint64_t result = 0;
    for (int i = 0; i < 8; ++i) {
        result = (result << 8) | data[i];
    }
    return result;
}

// Helper functions for writing to byte vectors (big-endian)
void WriteU16BE(std::vector<uint8_t>& vec, uint16_t val) {
    vec.push_back((val >> 8) & 0xFF);
    vec.push_back(val & 0xFF);
}

void WriteU32BE(std::vector<uint8_t>& vec, uint32_t val) {
    vec.push_back((val >> 24) & 0xFF);
    vec.push_back((val >> 16) & 0xFF);
    vec.push_back((val >> 8) & 0xFF);
    vec.push_back(val & 0xFF);
}

void WriteU64BE(std::vector<uint8_t>& vec, uint64_t val) {
    for (int i = 7; i >= 0; --i) {
        vec.push_back((val >> (i * 8)) & 0xFF);
    }
}

// Dilithium5 pubkey size
constexpr size_t DILITHIUM_PUBKEY_SIZE = 2592;
constexpr size_t DILITHIUM_SIG_SIZE = 4627;

}  // namespace

bool LightningPeer::HandleOpenChannel(const std::vector<uint8_t>& payload) {
    // open_channel per BOLT #2:
    // chain_hash (32) + temporary_channel_id (32) + funding_mint (8) + push_mint (8) +
    // dust_limit_mint (8) + max_htlc_value_in_flight_mint (8) + channel_reserve_mint (8) +
    // htlc_minimum_mint (8) + feerate_per_kw (4) + to_self_delay (2) + max_accepted_htlcs (2) +
    // funding_pubkey + revocation_basepoint + payment_basepoint + delayed_payment_basepoint +
    // htlc_basepoint + first_per_commitment_point (32) + channel_flags (1)
    // Minimum: 32 + 32 + 8*6 + 4 + 2 + 2 + 5*DILITHIUM_PUBKEY_SIZE + 32 + 1

    constexpr size_t MIN_SIZE = 32 + 32 + 48 + 4 + 4 + 5 * DILITHIUM_PUBKEY_SIZE + 32 + 1;
    if (payload.size() < MIN_SIZE) {
        logging::GetLogger().Warning(logging::Category::NET, "LightningPeer::HandleOpenChannel",
            "Message too short: " + std::to_string(payload.size()));
        return false;
    }

    size_t pos = 0;

    // chain_hash (32 bytes) - skip, we validate at higher layer
    pos += 32;

    // temporary_channel_id
    uint256 temp_id_hash;
    std::memcpy(temp_id_hash.begin(), payload.data() + pos, 32);
    ChannelId temp_channel_id(temp_id_hash);
    pos += 32;

    // funding_mint
    CAmount funding_mint = static_cast<CAmount>(ReadU64BE(payload.data() + pos));
    pos += 8;

    // push_mint
    CAmount push_mint = static_cast<CAmount>(ReadU64BE(payload.data() + pos));
    pos += 8;

    // Parse config
    ChannelConfig config;
    config.dust_limit_mint = static_cast<CAmount>(ReadU64BE(payload.data() + pos));
    pos += 8;
    config.max_htlc_value_in_flight_mint = static_cast<CAmount>(ReadU64BE(payload.data() + pos));
    pos += 8;
    config.channel_reserve_mint = static_cast<CAmount>(ReadU64BE(payload.data() + pos));
    pos += 8;
    config.htlc_minimum_mint = static_cast<CAmount>(ReadU64BE(payload.data() + pos));
    pos += 8;
    config.feerate_per_kw = ReadU32BE(payload.data() + pos);
    pos += 4;
    config.to_self_delay = ReadU16BE(payload.data() + pos);
    pos += 2;
    config.max_accepted_htlcs = ReadU16BE(payload.data() + pos);
    pos += 2;

    // Parse basepoints
    ChannelBasepoints basepoints;
    if (pos + 5 * DILITHIUM_PUBKEY_SIZE > payload.size()) {
        return false;
    }

    basepoints.funding = wallet::CPubKey(payload.data() + pos, DILITHIUM_PUBKEY_SIZE);
    pos += DILITHIUM_PUBKEY_SIZE;
    basepoints.revocation = wallet::CPubKey(payload.data() + pos, DILITHIUM_PUBKEY_SIZE);
    pos += DILITHIUM_PUBKEY_SIZE;
    basepoints.payment = wallet::CPubKey(payload.data() + pos, DILITHIUM_PUBKEY_SIZE);
    pos += DILITHIUM_PUBKEY_SIZE;
    basepoints.delayed_payment = wallet::CPubKey(payload.data() + pos, DILITHIUM_PUBKEY_SIZE);
    pos += DILITHIUM_PUBKEY_SIZE;
    basepoints.htlc = wallet::CPubKey(payload.data() + pos, DILITHIUM_PUBKEY_SIZE);
    pos += DILITHIUM_PUBKEY_SIZE;

    // first_per_commitment_point - stored in basepoints for convenience
    // (The actual per-commitment point would be derived, but we receive their first one)
    // Skip for now, handled at channel level
    pos += 32;

    // channel_flags
    // uint8_t channel_flags = payload[pos];
    pos += 1;

    // Dispatch to callback
    if (m_callbacks.on_open_channel) {
        m_callbacks.on_open_channel(m_peer_id, temp_channel_id, config, basepoints,
                                     funding_mint, push_mint);
    }

    return true;
}

bool LightningPeer::HandleAcceptChannel(const std::vector<uint8_t>& payload) {
    // accept_channel per BOLT #2:
    // temporary_channel_id (32) + dust_limit (8) + max_htlc_value_in_flight (8) +
    // channel_reserve (8) + htlc_minimum (8) + minimum_depth (4) + to_self_delay (2) +
    // max_accepted_htlcs (2) + funding_pubkey + revocation_basepoint + payment_basepoint +
    // delayed_payment_basepoint + htlc_basepoint + first_per_commitment_point (32)

    constexpr size_t MIN_SIZE = 32 + 8*4 + 4 + 2 + 2 + 5 * DILITHIUM_PUBKEY_SIZE + 32;
    if (payload.size() < MIN_SIZE) {
        logging::GetLogger().Warning(logging::Category::NET, "LightningPeer::HandleAcceptChannel",
            "Message too short: " + std::to_string(payload.size()));
        return false;
    }

    size_t pos = 0;

    // temporary_channel_id
    uint256 temp_id_hash;
    std::memcpy(temp_id_hash.begin(), payload.data() + pos, 32);
    ChannelId temp_channel_id(temp_id_hash);
    pos += 32;

    // Parse config
    ChannelConfig config;
    config.dust_limit_mint = static_cast<CAmount>(ReadU64BE(payload.data() + pos));
    pos += 8;
    config.max_htlc_value_in_flight_mint = static_cast<CAmount>(ReadU64BE(payload.data() + pos));
    pos += 8;
    config.channel_reserve_mint = static_cast<CAmount>(ReadU64BE(payload.data() + pos));
    pos += 8;
    config.htlc_minimum_mint = static_cast<CAmount>(ReadU64BE(payload.data() + pos));
    pos += 8;
    config.minimum_depth = ReadU32BE(payload.data() + pos);
    pos += 4;
    config.to_self_delay = ReadU16BE(payload.data() + pos);
    pos += 2;
    config.max_accepted_htlcs = ReadU16BE(payload.data() + pos);
    pos += 2;

    // Parse basepoints
    ChannelBasepoints basepoints;
    basepoints.funding = wallet::CPubKey(payload.data() + pos, DILITHIUM_PUBKEY_SIZE);
    pos += DILITHIUM_PUBKEY_SIZE;
    basepoints.revocation = wallet::CPubKey(payload.data() + pos, DILITHIUM_PUBKEY_SIZE);
    pos += DILITHIUM_PUBKEY_SIZE;
    basepoints.payment = wallet::CPubKey(payload.data() + pos, DILITHIUM_PUBKEY_SIZE);
    pos += DILITHIUM_PUBKEY_SIZE;
    basepoints.delayed_payment = wallet::CPubKey(payload.data() + pos, DILITHIUM_PUBKEY_SIZE);
    pos += DILITHIUM_PUBKEY_SIZE;
    basepoints.htlc = wallet::CPubKey(payload.data() + pos, DILITHIUM_PUBKEY_SIZE);
    pos += DILITHIUM_PUBKEY_SIZE;

    // first_per_commitment_point
    uint256 first_per_commitment_point;
    std::memcpy(first_per_commitment_point.begin(), payload.data() + pos, 32);
    pos += 32;

    // Dispatch to callback
    if (m_callbacks.on_accept_channel) {
        m_callbacks.on_accept_channel(m_peer_id, temp_channel_id, config, basepoints,
                                       first_per_commitment_point);
    }

    return true;
}

bool LightningPeer::HandleFundingCreated(const std::vector<uint8_t>& payload) {
    // funding_created per BOLT #2:
    // temporary_channel_id (32) + funding_txid (32) + funding_output_index (2) + signature

    constexpr size_t MIN_SIZE = 32 + 32 + 2;
    if (payload.size() < MIN_SIZE) {
        return false;
    }

    size_t pos = 0;

    // temporary_channel_id
    uint256 temp_id_hash;
    std::memcpy(temp_id_hash.begin(), payload.data() + pos, 32);
    ChannelId temp_channel_id(temp_id_hash);
    pos += 32;

    // funding_txid
    uint256 funding_txid;
    std::memcpy(funding_txid.begin(), payload.data() + pos, 32);
    pos += 32;

    // funding_output_index
    uint16_t funding_output_index = ReadU16BE(payload.data() + pos);
    pos += 2;

    // signature (remaining bytes, should be DILITHIUM_SIG_SIZE)
    std::vector<uint8_t> signature(payload.begin() + pos, payload.end());

    COutPoint funding_outpoint(funding_txid, funding_output_index);

    // Dispatch to callback
    if (m_callbacks.on_funding_created) {
        m_callbacks.on_funding_created(m_peer_id, temp_channel_id, funding_outpoint, signature);
    }

    return true;
}

bool LightningPeer::HandleFundingSigned(const std::vector<uint8_t>& payload) {
    // funding_signed per BOLT #2:
    // channel_id (32) + signature

    constexpr size_t MIN_SIZE = 32;
    if (payload.size() < MIN_SIZE) {
        return false;
    }

    size_t pos = 0;

    // channel_id
    uint256 channel_id_hash;
    std::memcpy(channel_id_hash.begin(), payload.data() + pos, 32);
    ChannelId channel_id(channel_id_hash);
    pos += 32;

    // signature
    std::vector<uint8_t> signature(payload.begin() + pos, payload.end());

    // Dispatch to callback
    if (m_callbacks.on_funding_signed) {
        m_callbacks.on_funding_signed(m_peer_id, channel_id, signature);
    }

    return true;
}

bool LightningPeer::HandleChannelReady(const std::vector<uint8_t>& payload) {
    // channel_ready (formerly funding_locked) per BOLT #2:
    // channel_id (32) + second_per_commitment_point (32)

    constexpr size_t MIN_SIZE = 32 + 32;
    if (payload.size() < MIN_SIZE) {
        return false;
    }

    size_t pos = 0;

    // channel_id
    uint256 channel_id_hash;
    std::memcpy(channel_id_hash.begin(), payload.data() + pos, 32);
    ChannelId channel_id(channel_id_hash);
    pos += 32;

    // second_per_commitment_point
    uint256 second_per_commitment_point;
    std::memcpy(second_per_commitment_point.begin(), payload.data() + pos, 32);
    pos += 32;

    // Dispatch to callback
    if (m_callbacks.on_channel_ready) {
        m_callbacks.on_channel_ready(m_peer_id, channel_id, second_per_commitment_point);
    }

    return true;
}

bool LightningPeer::HandleShutdown(const std::vector<uint8_t>& payload) {
    // shutdown per BOLT #2:
    // channel_id (32) + len (2) + scriptpubkey

    constexpr size_t MIN_SIZE = 32 + 2;
    if (payload.size() < MIN_SIZE) {
        return false;
    }

    size_t pos = 0;

    // channel_id
    uint256 channel_id_hash;
    std::memcpy(channel_id_hash.begin(), payload.data() + pos, 32);
    ChannelId channel_id(channel_id_hash);
    pos += 32;

    // scriptpubkey length
    uint16_t script_len = ReadU16BE(payload.data() + pos);
    pos += 2;

    if (pos + script_len > payload.size()) {
        return false;
    }

    // scriptpubkey
    CScript scriptpubkey(payload.begin() + pos, payload.begin() + pos + script_len);

    // Dispatch to callback
    if (m_callbacks.on_shutdown) {
        m_callbacks.on_shutdown(m_peer_id, channel_id, scriptpubkey);
    }

    return true;
}

bool LightningPeer::HandleClosingSigned(const std::vector<uint8_t>& payload) {
    // closing_signed per BOLT #2:
    // channel_id (32) + fee_mint (8) + signature

    constexpr size_t MIN_SIZE = 32 + 8;
    if (payload.size() < MIN_SIZE) {
        return false;
    }

    size_t pos = 0;

    // channel_id
    uint256 channel_id_hash;
    std::memcpy(channel_id_hash.begin(), payload.data() + pos, 32);
    ChannelId channel_id(channel_id_hash);
    pos += 32;

    // fee_mint
    CAmount fee_mint = static_cast<CAmount>(ReadU64BE(payload.data() + pos));
    pos += 8;

    // signature
    std::vector<uint8_t> signature(payload.begin() + pos, payload.end());

    // Dispatch to callback
    if (m_callbacks.on_closing_signed) {
        m_callbacks.on_closing_signed(m_peer_id, channel_id, fee_mint, signature);
    }

    return true;
}

// ============================================================================
// HTLC Message Handlers
// ============================================================================

bool LightningPeer::HandleUpdateAddHtlc(const std::vector<uint8_t>& payload) {
    // update_add_htlc per BOLT #2:
    // channel_id (32) + id (8) + amount_mint (8) + payment_hash (32) +
    // cltv_expiry (4) + onion_routing_packet (1366)

    constexpr size_t MIN_SIZE = 32 + 8 + 8 + 32 + 4;
    if (payload.size() < MIN_SIZE) {
        return false;
    }

    size_t pos = 0;

    // channel_id
    uint256 channel_id_hash;
    std::memcpy(channel_id_hash.begin(), payload.data() + pos, 32);
    ChannelId channel_id(channel_id_hash);
    pos += 32;

    // id
    uint64_t htlc_id = ReadU64BE(payload.data() + pos);
    pos += 8;

    // amount_mint
    CAmount amount_mint = static_cast<CAmount>(ReadU64BE(payload.data() + pos));
    pos += 8;

    // payment_hash
    uint256 payment_hash;
    std::memcpy(payment_hash.begin(), payload.data() + pos, 32);
    pos += 32;

    // cltv_expiry
    uint32_t cltv_expiry = ReadU32BE(payload.data() + pos);
    pos += 4;

    // onion_routing_packet (remaining bytes)
    std::vector<uint8_t> onion(payload.begin() + pos, payload.end());

    // Dispatch to callback
    if (m_callbacks.on_update_add_htlc) {
        m_callbacks.on_update_add_htlc(m_peer_id, channel_id, htlc_id, amount_mint,
                                        payment_hash, cltv_expiry, onion);
    }

    return true;
}

bool LightningPeer::HandleUpdateFulfillHtlc(const std::vector<uint8_t>& payload) {
    // update_fulfill_htlc per BOLT #2:
    // channel_id (32) + id (8) + payment_preimage (32)

    constexpr size_t EXPECTED_SIZE = 32 + 8 + 32;
    if (payload.size() < EXPECTED_SIZE) {
        return false;
    }

    size_t pos = 0;

    // channel_id
    uint256 channel_id_hash;
    std::memcpy(channel_id_hash.begin(), payload.data() + pos, 32);
    ChannelId channel_id(channel_id_hash);
    pos += 32;

    // id
    uint64_t htlc_id = ReadU64BE(payload.data() + pos);
    pos += 8;

    // payment_preimage
    uint256 preimage;
    std::memcpy(preimage.begin(), payload.data() + pos, 32);

    // Dispatch to callback
    if (m_callbacks.on_update_fulfill_htlc) {
        m_callbacks.on_update_fulfill_htlc(m_peer_id, channel_id, htlc_id, preimage);
    }

    return true;
}

bool LightningPeer::HandleUpdateFailHtlc(const std::vector<uint8_t>& payload) {
    // update_fail_htlc per BOLT #2:
    // channel_id (32) + id (8) + len (2) + reason

    constexpr size_t MIN_SIZE = 32 + 8 + 2;
    if (payload.size() < MIN_SIZE) {
        return false;
    }

    size_t pos = 0;

    // channel_id
    uint256 channel_id_hash;
    std::memcpy(channel_id_hash.begin(), payload.data() + pos, 32);
    ChannelId channel_id(channel_id_hash);
    pos += 32;

    // id
    uint64_t htlc_id = ReadU64BE(payload.data() + pos);
    pos += 8;

    // reason length
    uint16_t reason_len = ReadU16BE(payload.data() + pos);
    pos += 2;

    if (pos + reason_len > payload.size()) {
        return false;
    }

    // reason
    std::vector<uint8_t> reason(payload.begin() + pos, payload.begin() + pos + reason_len);

    // Dispatch to callback
    if (m_callbacks.on_update_fail_htlc) {
        m_callbacks.on_update_fail_htlc(m_peer_id, channel_id, htlc_id, reason);
    }

    return true;
}

bool LightningPeer::HandleUpdateFailMalformedHtlc(const std::vector<uint8_t>& payload) {
    // update_fail_malformed_htlc per BOLT #2:
    // channel_id (32) + id (8) + sha256_of_onion (32) + failure_code (2)

    constexpr size_t EXPECTED_SIZE = 32 + 8 + 32 + 2;
    if (payload.size() < EXPECTED_SIZE) {
        return false;
    }

    size_t pos = 0;

    // channel_id
    uint256 channel_id_hash;
    std::memcpy(channel_id_hash.begin(), payload.data() + pos, 32);
    ChannelId channel_id(channel_id_hash);
    pos += 32;

    // id
    uint64_t htlc_id = ReadU64BE(payload.data() + pos);
    pos += 8;

    // sha256_of_onion
    uint256 sha256_of_onion;
    std::memcpy(sha256_of_onion.begin(), payload.data() + pos, 32);
    pos += 32;

    // failure_code
    uint16_t failure_code = ReadU16BE(payload.data() + pos);

    // Dispatch to callback
    if (m_callbacks.on_update_fail_malformed_htlc) {
        m_callbacks.on_update_fail_malformed_htlc(m_peer_id, channel_id, htlc_id,
                                                   sha256_of_onion, failure_code);
    }

    return true;
}

// ============================================================================
// Commitment Message Handlers
// ============================================================================

bool LightningPeer::HandleCommitmentSigned(const std::vector<uint8_t>& payload) {
    // commitment_signed per BOLT #2:
    // channel_id (32) + signature + num_htlcs (2) + htlc_signature*num_htlcs

    constexpr size_t MIN_SIZE = 32 + DILITHIUM_SIG_SIZE + 2;
    if (payload.size() < MIN_SIZE) {
        return false;
    }

    size_t pos = 0;

    // channel_id
    uint256 channel_id_hash;
    std::memcpy(channel_id_hash.begin(), payload.data() + pos, 32);
    ChannelId channel_id(channel_id_hash);
    pos += 32;

    // signature
    std::vector<uint8_t> signature(payload.begin() + pos,
                                    payload.begin() + pos + DILITHIUM_SIG_SIZE);
    pos += DILITHIUM_SIG_SIZE;

    // num_htlcs
    uint16_t num_htlcs = ReadU16BE(payload.data() + pos);
    pos += 2;

    // Validate size
    if (pos + num_htlcs * DILITHIUM_SIG_SIZE > payload.size()) {
        return false;
    }

    // htlc_signatures
    std::vector<std::vector<uint8_t>> htlc_signatures;
    htlc_signatures.reserve(num_htlcs);
    for (uint16_t i = 0; i < num_htlcs; ++i) {
        htlc_signatures.emplace_back(payload.begin() + pos,
                                     payload.begin() + pos + DILITHIUM_SIG_SIZE);
        pos += DILITHIUM_SIG_SIZE;
    }

    // Dispatch to callback
    if (m_callbacks.on_commitment_signed) {
        m_callbacks.on_commitment_signed(m_peer_id, channel_id, signature, htlc_signatures);
    }

    return true;
}

bool LightningPeer::HandleRevokeAndAck(const std::vector<uint8_t>& payload) {
    // revoke_and_ack per BOLT #2:
    // channel_id (32) + per_commitment_secret (32) + next_per_commitment_point (32)

    constexpr size_t EXPECTED_SIZE = 32 + 32 + 32;
    if (payload.size() < EXPECTED_SIZE) {
        return false;
    }

    size_t pos = 0;

    // channel_id
    uint256 channel_id_hash;
    std::memcpy(channel_id_hash.begin(), payload.data() + pos, 32);
    ChannelId channel_id(channel_id_hash);
    pos += 32;

    // per_commitment_secret
    uint256 per_commitment_secret;
    std::memcpy(per_commitment_secret.begin(), payload.data() + pos, 32);
    pos += 32;

    // next_per_commitment_point
    uint256 next_per_commitment_point;
    std::memcpy(next_per_commitment_point.begin(), payload.data() + pos, 32);

    // Dispatch to callback
    if (m_callbacks.on_revoke_and_ack) {
        m_callbacks.on_revoke_and_ack(m_peer_id, channel_id, per_commitment_secret,
                                       next_per_commitment_point);
    }

    return true;
}

bool LightningPeer::HandleUpdateFee(const std::vector<uint8_t>& payload) {
    // update_fee per BOLT #2:
    // channel_id (32) + feerate_per_kw (4)

    constexpr size_t EXPECTED_SIZE = 32 + 4;
    if (payload.size() < EXPECTED_SIZE) {
        return false;
    }

    size_t pos = 0;

    // channel_id
    uint256 channel_id_hash;
    std::memcpy(channel_id_hash.begin(), payload.data() + pos, 32);
    ChannelId channel_id(channel_id_hash);
    pos += 32;

    // feerate_per_kw
    uint32_t feerate_per_kw = ReadU32BE(payload.data() + pos);

    // Dispatch to callback
    if (m_callbacks.on_update_fee) {
        m_callbacks.on_update_fee(m_peer_id, channel_id, feerate_per_kw);
    }

    return true;
}

bool LightningPeer::HandleAnnouncementSignatures(const std::vector<uint8_t>& payload) {
    // announcement_signatures per BOLT #7:
    // channel_id (32) + short_channel_id (8) + node_signature + bitcoin_signature

    constexpr size_t MIN_SIZE = 32 + 8 + 2 * DILITHIUM_SIG_SIZE;
    if (payload.size() < MIN_SIZE) {
        return false;
    }

    size_t pos = 0;

    // channel_id
    uint256 channel_id_hash;
    std::memcpy(channel_id_hash.begin(), payload.data() + pos, 32);
    ChannelId channel_id(channel_id_hash);
    pos += 32;

    // short_channel_id (8 bytes) - skip, we track separately
    pos += 8;

    // node_signature
    std::vector<uint8_t> node_signature(payload.begin() + pos,
                                         payload.begin() + pos + DILITHIUM_SIG_SIZE);
    pos += DILITHIUM_SIG_SIZE;

    // bitcoin_signature (actually dilithium in our case)
    std::vector<uint8_t> bitcoin_signature(payload.begin() + pos,
                                            payload.begin() + pos + DILITHIUM_SIG_SIZE);

    // Dispatch to callback
    if (m_callbacks.on_announcement_signatures) {
        m_callbacks.on_announcement_signatures(m_peer_id, channel_id,
                                                node_signature, bitcoin_signature);
    }

    return true;
}

// ============================================================================
// Channel Reestablishment (BOLT #2)
// ============================================================================

bool LightningPeer::HandleChannelReestablish(const std::vector<uint8_t>& payload) {
    // channel_reestablish per BOLT #2:
    // channel_id (32) + next_commitment_number (8) + next_revocation_number (8) +
    // your_last_per_commitment_secret (32) + my_current_per_commitment_point (32)
    // Optional: next_funding_txid (32) if option_splice is negotiated

    constexpr size_t MIN_SIZE = 32 + 8 + 8 + 32 + 32;
    if (payload.size() < MIN_SIZE) {
        logging::GetLogger().Warning(logging::Category::NET, "LightningPeer::HandleChannelReestablish",
            "Message too short: " + std::to_string(payload.size()));
        return false;
    }

    size_t pos = 0;

    // channel_id (32 bytes)
    uint256 channel_id_hash;
    std::memcpy(channel_id_hash.begin(), payload.data() + pos, 32);
    ChannelId channel_id(channel_id_hash);
    pos += 32;

    // next_commitment_number (8 bytes) - The commitment number of the next commitment_signed
    uint64_t next_commitment_number = ReadU64BE(payload.data() + pos);
    pos += 8;

    // next_revocation_number (8 bytes) - The revocation number of the next revoke_and_ack
    uint64_t next_revocation_number = ReadU64BE(payload.data() + pos);
    pos += 8;

    // your_last_per_commitment_secret (32 bytes)
    // This is the last per_commitment_secret the sender received (or all zeros if none)
    uint256 your_last_per_commitment_secret;
    std::memcpy(your_last_per_commitment_secret.begin(), payload.data() + pos, 32);
    pos += 32;

    // my_current_per_commitment_point (32 bytes)
    // This is the sender's current per_commitment_point
    uint256 my_current_per_commitment_point;
    std::memcpy(my_current_per_commitment_point.begin(), payload.data() + pos, 32);
    pos += 32;

    logging::GetLogger().Info(logging::Category::NET, "LightningPeer::HandleChannelReestablish",
        "Received channel_reestablish for channel " + channel_id.id.ToString().substr(0, 16) +
        " next_commitment=" + std::to_string(next_commitment_number) +
        " next_revocation=" + std::to_string(next_revocation_number));

    // Dispatch to callback for channel manager to handle reconciliation
    if (m_callbacks.on_channel_reestablish) {
        m_callbacks.on_channel_reestablish(m_peer_id, channel_id,
                                            next_commitment_number,
                                            next_revocation_number,
                                            your_last_per_commitment_secret,
                                            my_current_per_commitment_point);
    }

    return true;
}

// ============================================================================
// Gossip Queries (BOLT #7)
// ============================================================================

bool LightningPeer::HandleQueryShortChannelIds(const std::vector<uint8_t>& payload) {
    // query_short_channel_ids per BOLT #7:
    // chain_hash (32) + len (2) + encoded_short_ids (len bytes)
    // The encoded_short_ids can be zlib compressed (encoding_type = 1)

    constexpr size_t MIN_SIZE = 32 + 2;
    if (payload.size() < MIN_SIZE) {
        return false;
    }

    size_t pos = 0;

    // chain_hash (32 bytes)
    uint256 chain_hash;
    std::memcpy(chain_hash.begin(), payload.data() + pos, 32);
    pos += 32;

    // len (2 bytes)
    uint16_t len = ReadU16BE(payload.data() + pos);
    pos += 2;

    if (pos + len > payload.size()) {
        return false;
    }

    // Parse encoded_short_ids
    // First byte is encoding_type: 0 = uncompressed, 1 = zlib
    std::vector<uint64_t> short_channel_ids;

    if (len > 0) {
        uint8_t encoding_type = payload[pos];
        pos += 1;
        len -= 1;

        if (encoding_type == 0) {
            // Uncompressed: each short_channel_id is 8 bytes
            while (len >= 8) {
                uint64_t scid = ReadU64BE(payload.data() + pos);
                short_channel_ids.push_back(scid);
                pos += 8;
                len -= 8;
            }
        } else if (encoding_type == 1) {
#ifdef USE_ZLIB
            // Zlib compressed data - decompress first
            std::vector<uint8_t> compressed(payload.begin() + pos, payload.begin() + pos + len);

            // Estimate decompressed size (typically 5-10x compression ratio for SCIDs)
            constexpr size_t MAX_DECOMPRESSED_SIZE = 8 * 50000;  // Max 50k channels
            std::vector<uint8_t> decompressed;
            decompressed.resize(std::min(MAX_DECOMPRESSED_SIZE, compressed.size() * 10));

            uLongf decompressed_size = decompressed.size();
            int zresult = uncompress(
                decompressed.data(), &decompressed_size,
                compressed.data(), compressed.size());

            if (zresult == Z_BUF_ERROR && decompressed.size() < MAX_DECOMPRESSED_SIZE) {
                // Need more space, retry with max size
                decompressed.resize(MAX_DECOMPRESSED_SIZE);
                decompressed_size = MAX_DECOMPRESSED_SIZE;
                zresult = uncompress(
                    decompressed.data(), &decompressed_size,
                    compressed.data(), compressed.size());
            }

            if (zresult == Z_OK) {
                // Parse decompressed SCIDs (each is 8 bytes)
                size_t dpos = 0;
                while (dpos + 8 <= decompressed_size) {
                    uint64_t scid = ReadU64BE(decompressed.data() + dpos);
                    short_channel_ids.push_back(scid);
                    dpos += 8;
                }
            } else {
                logging::GetLogger().Warning(logging::Category::NET, "HandleQueryShortChannelIds",
                    "Zlib decompression failed: " + std::to_string(zresult));
            }
#else
            logging::GetLogger().Warning(logging::Category::NET, "HandleQueryShortChannelIds",
                "Zlib compressed query not supported (compiled without USE_ZLIB)");
#endif
        }
    }

    logging::GetLogger().Debug(logging::Category::NET, "HandleQueryShortChannelIds",
        "Received query for " + std::to_string(short_channel_ids.size()) + " channels");

    // Dispatch to callback - the callback is responsible for querying the
    // gossip database and sending channel_announcement/channel_update messages
    // for each requested channel before we send reply_short_channel_ids_end
    if (m_callbacks.on_query_short_channel_ids) {
        m_callbacks.on_query_short_channel_ids(m_peer_id, chain_hash, short_channel_ids);
    }

    // Send channel info for each requested channel (via callback or gossip sync)
    // The callback should have already queued channel_announcement and channel_update
    // messages for each channel we know about. Now send the end marker.

    // Send reply_short_channel_ids_end to indicate we've sent all available info
    std::vector<uint8_t> reply;
    reply.insert(reply.end(), chain_hash.begin(), chain_hash.end());
    // complete = 1 indicates we've sent all channel info for the requested channels
    // complete = 0 would indicate we need to continue (not typically used here)
    reply.push_back(1);  // complete = true
    QueueMessage(MessageType::REPLY_SHORT_CHANNEL_IDS_END, reply);

    return true;
}

bool LightningPeer::HandleReplyShortChannelIdsEnd(const std::vector<uint8_t>& payload) {
    // reply_short_channel_ids_end per BOLT #7:
    // chain_hash (32) + complete (1)

    constexpr size_t EXPECTED_SIZE = 32 + 1;
    if (payload.size() < EXPECTED_SIZE) {
        return false;
    }

    size_t pos = 0;

    // chain_hash (32 bytes)
    uint256 chain_hash;
    std::memcpy(chain_hash.begin(), payload.data() + pos, 32);
    pos += 32;

    // complete (1 byte)
    bool complete = payload[pos] != 0;

    logging::GetLogger().Debug(logging::Category::NET, "HandleReplyShortChannelIdsEnd",
        "Received reply_short_channel_ids_end, complete=" + std::to_string(complete));

    // This indicates the peer has finished sending channel_announcement/channel_update
    // messages in response to our query_short_channel_ids

    return true;
}

bool LightningPeer::HandleQueryChannelRange(const std::vector<uint8_t>& payload) {
    // query_channel_range per BOLT #7:
    // chain_hash (32) + first_blocknum (4) + number_of_blocks (4) + [query_option_flags]

    constexpr size_t MIN_SIZE = 32 + 4 + 4;
    if (payload.size() < MIN_SIZE) {
        return false;
    }

    size_t pos = 0;

    // chain_hash (32 bytes)
    uint256 chain_hash;
    std::memcpy(chain_hash.begin(), payload.data() + pos, 32);
    pos += 32;

    // first_blocknum (4 bytes)
    uint32_t first_block = ReadU32BE(payload.data() + pos);
    pos += 4;

    // number_of_blocks (4 bytes)
    uint32_t number_of_blocks = ReadU32BE(payload.data() + pos);
    pos += 4;

    logging::GetLogger().Debug(logging::Category::NET, "HandleQueryChannelRange",
        "Received query_channel_range: blocks " + std::to_string(first_block) +
        " to " + std::to_string(first_block + number_of_blocks));

    // Dispatch to callback
    if (m_callbacks.on_query_channel_range) {
        m_callbacks.on_query_channel_range(m_peer_id, chain_hash, first_block, number_of_blocks);
    }

    // Send reply_channel_range
    // In a full implementation, we would query our database for channels in this range
    std::vector<uint8_t> reply;
    reply.insert(reply.end(), chain_hash.begin(), chain_hash.end());
    WriteU32BE(reply, first_block);
    WriteU32BE(reply, number_of_blocks);
    reply.push_back(1);  // sync_complete = true
    WriteU16BE(reply, 1);  // len = 1 (just encoding type)
    reply.push_back(0);  // encoding_type = 0 (uncompressed), no channel ids

    QueueMessage(MessageType::REPLY_CHANNEL_RANGE, reply);

    return true;
}

bool LightningPeer::HandleReplyChannelRange(const std::vector<uint8_t>& payload) {
    // reply_channel_range per BOLT #7:
    // chain_hash (32) + first_blocknum (4) + number_of_blocks (4) +
    // sync_complete (1) + len (2) + encoded_short_ids (len bytes)

    constexpr size_t MIN_SIZE = 32 + 4 + 4 + 1 + 2;
    if (payload.size() < MIN_SIZE) {
        return false;
    }

    size_t pos = 0;

    // chain_hash (32 bytes)
    uint256 chain_hash;
    std::memcpy(chain_hash.begin(), payload.data() + pos, 32);
    pos += 32;

    // first_blocknum (4 bytes)
    uint32_t first_block = ReadU32BE(payload.data() + pos);
    pos += 4;

    // number_of_blocks (4 bytes)
    uint32_t number_of_blocks = ReadU32BE(payload.data() + pos);
    pos += 4;

    // sync_complete (1 byte)
    bool sync_complete = payload[pos] != 0;
    pos += 1;

    // len (2 bytes)
    uint16_t len = ReadU16BE(payload.data() + pos);
    pos += 2;

    // Parse encoded_short_ids
    std::vector<uint64_t> short_channel_ids;
    if (len > 0 && pos + len <= payload.size()) {
        uint8_t encoding_type = payload[pos];
        pos += 1;
        len -= 1;

        if (encoding_type == 0) {
            // Uncompressed
            while (len >= 8) {
                uint64_t scid = ReadU64BE(payload.data() + pos);
                short_channel_ids.push_back(scid);
                pos += 8;
                len -= 8;
            }
        }
    }

    logging::GetLogger().Debug(logging::Category::NET, "HandleReplyChannelRange",
        "Received reply_channel_range: " + std::to_string(short_channel_ids.size()) +
        " channels in blocks " + std::to_string(first_block) + "-" +
        std::to_string(first_block + number_of_blocks) +
        ", complete=" + std::to_string(sync_complete));

    // If we received channel IDs, query for their details
    if (!short_channel_ids.empty()) {
        // Send query_short_channel_ids to get full channel info
        std::vector<uint8_t> query;
        query.insert(query.end(), chain_hash.begin(), chain_hash.end());

        // Build encoded short_ids (uncompressed)
        std::vector<uint8_t> encoded;
        encoded.push_back(0);  // encoding_type = 0 (uncompressed)
        for (uint64_t scid : short_channel_ids) {
            WriteU64BE(encoded, scid);
        }

        WriteU16BE(query, static_cast<uint16_t>(encoded.size()));
        query.insert(query.end(), encoded.begin(), encoded.end());

        QueueMessage(MessageType::QUERY_SHORT_CHANNEL_IDS, query);
    }

    return true;
}

bool LightningPeer::HandleGossipTimestampFilter(const std::vector<uint8_t>& payload) {
    // gossip_timestamp_filter per BOLT #7:
    // chain_hash (32) + first_timestamp (4) + timestamp_range (4)

    constexpr size_t EXPECTED_SIZE = 32 + 4 + 4;
    if (payload.size() < EXPECTED_SIZE) {
        return false;
    }

    size_t pos = 0;

    // chain_hash (32 bytes)
    uint256 chain_hash;
    std::memcpy(chain_hash.begin(), payload.data() + pos, 32);
    pos += 32;

    // first_timestamp (4 bytes)
    uint32_t first_timestamp = ReadU32BE(payload.data() + pos);
    pos += 4;

    // timestamp_range (4 bytes)
    uint32_t timestamp_range = ReadU32BE(payload.data() + pos);
    pos += 4;

    logging::GetLogger().Debug(logging::Category::NET, "HandleGossipTimestampFilter",
        "Peer set gossip filter: first_timestamp=" + std::to_string(first_timestamp) +
        " range=" + std::to_string(timestamp_range));

    // Store the filter settings for this peer
    m_gossip_timestamp_filter_start = first_timestamp;
    m_gossip_timestamp_filter_end = (timestamp_range == 0xFFFFFFFF) ?
        0xFFFFFFFF : first_timestamp + timestamp_range;

    // Dispatch to callback
    if (m_callbacks.on_gossip_timestamp_filter) {
        m_callbacks.on_gossip_timestamp_filter(m_peer_id, first_timestamp, timestamp_range);
    }

    return true;
}

// ============================================================================
// Splicing Handlers (Channel Capacity Adjustment)
// ============================================================================

bool LightningPeer::HandleSpliceInit(const std::vector<uint8_t>& payload) {
    // splice_init per BOLT #2 proposal:
    // channel_id (32) + funding_contribution_mint (8) + funding_feerate_per_kw (4) +
    // locktime (4) + funding_pubkey (DILITHIUM_PUBKEY_SIZE)

    constexpr size_t MIN_SIZE = 32 + 8 + 4 + 4 + DILITHIUM_PUBKEY_SIZE;
    if (payload.size() < MIN_SIZE) {
        logging::GetLogger().Warning(logging::Category::NET, "LightningPeer::HandleSpliceInit",
            "Message too short: " + std::to_string(payload.size()));
        return false;
    }

    size_t pos = 0;

    // channel_id (32 bytes)
    uint256 channel_id_hash;
    std::memcpy(channel_id_hash.begin(), payload.data() + pos, 32);
    ChannelId channel_id(channel_id_hash);
    pos += 32;

    // funding_contribution_mint (8 bytes)
    CAmount funding_contribution_mint = static_cast<CAmount>(ReadU64BE(payload.data() + pos));
    pos += 8;

    // funding_feerate_per_kw (4 bytes)
    uint32_t funding_feerate_per_kw = ReadU32BE(payload.data() + pos);
    pos += 4;

    // locktime (4 bytes)
    uint32_t locktime = ReadU32BE(payload.data() + pos);
    pos += 4;

    // funding_pubkey (DILITHIUM_PUBKEY_SIZE bytes)
    wallet::CPubKey funding_pubkey(payload.data() + pos, DILITHIUM_PUBKEY_SIZE);
    pos += DILITHIUM_PUBKEY_SIZE;

    logging::GetLogger().Info(logging::Category::NET, "LightningPeer::HandleSpliceInit",
        "Received splice_init for channel " + channel_id.id.ToString().substr(0, 16) +
        " contribution=" + std::to_string(funding_contribution_mint) +
        " feerate=" + std::to_string(funding_feerate_per_kw));

    // Create splice state as responder (peer initiated)
    SpliceState* splice = StartSplice(channel_id, false);
    if (splice) {
        splice->SetTheirContribution(funding_contribution_mint);
        splice->AdvancePhase(SpliceState::Phase::INITIATED);

        // Also create interactive tx state for the splice transaction
        InteractiveTxState* tx_state = StartInteractiveTx(channel_id, false);
        if (tx_state) {
            tx_state->SetLocktime(locktime);
            tx_state->SetFeerate(funding_feerate_per_kw);
        }
    }

    // Dispatch to callback
    if (m_callbacks.on_splice_init) {
        m_callbacks.on_splice_init(m_peer_id, channel_id, funding_contribution_mint,
                                    funding_feerate_per_kw, locktime, funding_pubkey);
    }

    return true;
}

bool LightningPeer::HandleSpliceAck(const std::vector<uint8_t>& payload) {
    // splice_ack per BOLT #2 proposal:
    // channel_id (32) + funding_contribution_mint (8) + funding_pubkey (DILITHIUM_PUBKEY_SIZE)

    constexpr size_t MIN_SIZE = 32 + 8 + DILITHIUM_PUBKEY_SIZE;
    if (payload.size() < MIN_SIZE) {
        logging::GetLogger().Warning(logging::Category::NET, "LightningPeer::HandleSpliceAck",
            "Message too short: " + std::to_string(payload.size()));
        return false;
    }

    size_t pos = 0;

    // channel_id (32 bytes)
    uint256 channel_id_hash;
    std::memcpy(channel_id_hash.begin(), payload.data() + pos, 32);
    ChannelId channel_id(channel_id_hash);
    pos += 32;

    // funding_contribution_mint (8 bytes)
    CAmount funding_contribution_mint = static_cast<CAmount>(ReadU64BE(payload.data() + pos));
    pos += 8;

    // funding_pubkey (DILITHIUM_PUBKEY_SIZE bytes)
    wallet::CPubKey funding_pubkey(payload.data() + pos, DILITHIUM_PUBKEY_SIZE);
    pos += DILITHIUM_PUBKEY_SIZE;

    logging::GetLogger().Info(logging::Category::NET, "LightningPeer::HandleSpliceAck",
        "Received splice_ack for channel " + channel_id.id.ToString().substr(0, 16) +
        " contribution=" + std::to_string(funding_contribution_mint));

    // Update splice state (we initiated, so we should have state)
    SpliceState* splice = GetSpliceState(channel_id);
    if (splice) {
        splice->SetTheirContribution(funding_contribution_mint);
        splice->AdvancePhase(SpliceState::Phase::ACKNOWLEDGED);

        // Transition to interactive tx construction
        splice->AdvancePhase(SpliceState::Phase::CONSTRUCTING);
    } else {
        logging::GetLogger().Warning(logging::Category::NET, "LightningPeer::HandleSpliceAck",
            "Received splice_ack but no splice state for channel " +
            channel_id.id.ToString().substr(0, 16));
    }

    // Dispatch to callback
    if (m_callbacks.on_splice_ack) {
        m_callbacks.on_splice_ack(m_peer_id, channel_id, funding_contribution_mint, funding_pubkey);
    }

    return true;
}

bool LightningPeer::HandleSpliceLocked(const std::vector<uint8_t>& payload) {
    // splice_locked per BOLT #2 proposal:
    // channel_id (32) + splice_txid (32)

    constexpr size_t EXPECTED_SIZE = 32 + 32;
    if (payload.size() < EXPECTED_SIZE) {
        logging::GetLogger().Warning(logging::Category::NET, "LightningPeer::HandleSpliceLocked",
            "Message too short: " + std::to_string(payload.size()));
        return false;
    }

    size_t pos = 0;

    // channel_id (32 bytes)
    uint256 channel_id_hash;
    std::memcpy(channel_id_hash.begin(), payload.data() + pos, 32);
    ChannelId channel_id(channel_id_hash);
    pos += 32;

    // splice_txid (32 bytes)
    uint256 splice_txid;
    std::memcpy(splice_txid.begin(), payload.data() + pos, 32);
    pos += 32;

    logging::GetLogger().Info(logging::Category::NET, "LightningPeer::HandleSpliceLocked",
        "Received splice_locked for channel " + channel_id.id.ToString().substr(0, 16) +
        " txid=" + splice_txid.ToString().substr(0, 16));

    // Update splice state
    SpliceState* splice = GetSpliceState(channel_id);
    if (splice) {
        splice->SetRemoteLocked();

        if (splice->BothLocked()) {
            logging::GetLogger().Info(logging::Category::NET, "LightningPeer::HandleSpliceLocked",
                "Both parties locked splice for channel " +
                channel_id.id.ToString().substr(0, 16) + " - splice complete");

            splice->AdvancePhase(SpliceState::Phase::LOCKED);

            // Clean up states after successful splice
            RemoveInteractiveTxState(channel_id);
            RemoveSpliceState(channel_id);
        }
    } else {
        logging::GetLogger().Warning(logging::Category::NET, "LightningPeer::HandleSpliceLocked",
            "Received splice_locked but no splice state for channel " +
            channel_id.id.ToString().substr(0, 16));
    }

    // Dispatch to callback
    if (m_callbacks.on_splice_locked) {
        m_callbacks.on_splice_locked(m_peer_id, channel_id, splice_txid);
    }

    return true;
}

// ============================================================================
// Dual-Funding Handlers (Interactive Transaction Construction)
// ============================================================================

bool LightningPeer::HandleTxAddInput(const std::vector<uint8_t>& payload) {
    // tx_add_input per BOLT #2 (dual-funding):
    // channel_id (32) + serial_id (8) + prevtx_len (2) + prevtx + prevtx_vout (4) + sequence (4)

    constexpr size_t MIN_SIZE = 32 + 8 + 2;
    if (payload.size() < MIN_SIZE) {
        return false;
    }

    size_t pos = 0;

    // channel_id (32 bytes)
    uint256 channel_id_hash;
    std::memcpy(channel_id_hash.begin(), payload.data() + pos, 32);
    ChannelId channel_id(channel_id_hash);
    pos += 32;

    // serial_id (8 bytes)
    uint64_t serial_id = ReadU64BE(payload.data() + pos);
    pos += 8;

    // prevtx_len (2 bytes)
    uint16_t prevtx_len = ReadU16BE(payload.data() + pos);
    pos += 2;

    // Validate remaining payload size
    if (pos + prevtx_len + 4 + 4 > payload.size()) {
        logging::GetLogger().Warning(logging::Category::NET, "LightningPeer::HandleTxAddInput",
            "Payload too short for prevtx + vout + sequence");
        return false;
    }

    // Deserialize prevtx to extract txid
    uint256 prevtx_hash;
    if (prevtx_len > 0) {
        try {
            // Extract prevtx bytes
            std::vector<uint8_t> prevtx_data(payload.begin() + pos, payload.begin() + pos + prevtx_len);

            // Deserialize into CMutableTransaction
            DataStream ss(prevtx_data);
            CMutableTransaction mtx;
            ss >> mtx;

            // Compute txid from the deserialized transaction
            CTransaction tx(std::move(mtx.vin), std::move(mtx.vout), mtx.nVersion, mtx.nLockTime);
            prevtx_hash = tx.GetHash();

            logging::GetLogger().Debug(logging::Category::NET, "LightningPeer::HandleTxAddInput",
                "Deserialized prevtx with hash " + prevtx_hash.ToString().substr(0, 16));
        } catch (const std::exception& e) {
            logging::GetLogger().Warning(logging::Category::NET, "LightningPeer::HandleTxAddInput",
                "Failed to deserialize prevtx: " + std::string(e.what()));
            return false;
        }
    }
    pos += prevtx_len;

    // prevtx_vout (4 bytes)
    uint32_t prevtx_vout = ReadU32BE(payload.data() + pos);
    pos += 4;

    // sequence (4 bytes)
    uint32_t sequence = ReadU32BE(payload.data() + pos);
    pos += 4;

    // Create outpoint from deserialized prevtx hash
    COutPoint prevout(prevtx_hash, prevtx_vout);

    logging::GetLogger().Debug(logging::Category::NET, "LightningPeer::HandleTxAddInput",
        "Received tx_add_input for channel " + channel_id.id.ToString().substr(0, 16) +
        " serial_id=" + std::to_string(serial_id));

    // Update interactive tx state
    InteractiveTxState* tx_state = GetInteractiveTxState(channel_id);
    if (tx_state) {
        // Validate serial ID parity (must be from remote)
        if (!tx_state->ValidateSerialIdParity(serial_id, true)) {
            logging::GetLogger().Warning(logging::Category::NET, "LightningPeer::HandleTxAddInput",
                "Invalid serial ID parity for remote input");
            return false;
        }

        // Look up UTXO value if callback is available
        CAmount input_value = 0;
        if (m_callbacks.get_utxo_value) {
            input_value = m_callbacks.get_utxo_value(prevout);
            if (input_value == 0) {
                logging::GetLogger().Warning(logging::Category::NET, "LightningPeer::HandleTxAddInput",
                    "UTXO not found for input " + prevout.ToString());
            }
        }

        // Add input to state with looked-up value
        if (!tx_state->AddInput(serial_id, prevout, sequence, input_value, false)) {
            logging::GetLogger().Warning(logging::Category::NET, "LightningPeer::HandleTxAddInput",
                "Failed to add input to interactive tx state");
            return false;
        }
    }

    // Dispatch to callback
    if (m_callbacks.on_tx_add_input) {
        m_callbacks.on_tx_add_input(m_peer_id, channel_id, serial_id, prevout, sequence);
    }

    return true;
}

bool LightningPeer::HandleTxAddOutput(const std::vector<uint8_t>& payload) {
    // tx_add_output per BOLT #2 (dual-funding):
    // channel_id (32) + serial_id (8) + mint (8) + script_len (2) + script

    constexpr size_t MIN_SIZE = 32 + 8 + 8 + 2;
    if (payload.size() < MIN_SIZE) {
        return false;
    }

    size_t pos = 0;

    // channel_id (32 bytes)
    uint256 channel_id_hash;
    std::memcpy(channel_id_hash.begin(), payload.data() + pos, 32);
    ChannelId channel_id(channel_id_hash);
    pos += 32;

    // serial_id (8 bytes)
    uint64_t serial_id = ReadU64BE(payload.data() + pos);
    pos += 8;

    // mint (8 bytes)
    CAmount amount = static_cast<CAmount>(ReadU64BE(payload.data() + pos));
    pos += 8;

    // script_len (2 bytes)
    uint16_t script_len = ReadU16BE(payload.data() + pos);
    pos += 2;

    if (pos + script_len > payload.size()) {
        return false;
    }

    // script
    CScript script(payload.begin() + pos, payload.begin() + pos + script_len);
    pos += script_len;

    logging::GetLogger().Debug(logging::Category::NET, "LightningPeer::HandleTxAddOutput",
        "Received tx_add_output for channel " + channel_id.id.ToString().substr(0, 16) +
        " serial_id=" + std::to_string(serial_id) + " amount=" + std::to_string(amount));

    // Update interactive tx state
    InteractiveTxState* tx_state = GetInteractiveTxState(channel_id);
    if (tx_state) {
        // Validate serial ID parity (must be from remote)
        if (!tx_state->ValidateSerialIdParity(serial_id, true)) {
            logging::GetLogger().Warning(logging::Category::NET, "LightningPeer::HandleTxAddOutput",
                "Invalid serial ID parity for remote output");
            return false;
        }

        // Add output to state
        if (!tx_state->AddOutput(serial_id, amount, script, false)) {
            logging::GetLogger().Warning(logging::Category::NET, "LightningPeer::HandleTxAddOutput",
                "Failed to add output to interactive tx state");
            return false;
        }
    }

    // Dispatch to callback
    if (m_callbacks.on_tx_add_output) {
        m_callbacks.on_tx_add_output(m_peer_id, channel_id, serial_id, amount, script);
    }

    return true;
}

bool LightningPeer::HandleTxRemoveInput(const std::vector<uint8_t>& payload) {
    // tx_remove_input per BOLT #2 (dual-funding):
    // channel_id (32) + serial_id (8)

    constexpr size_t EXPECTED_SIZE = 32 + 8;
    if (payload.size() < EXPECTED_SIZE) {
        return false;
    }

    size_t pos = 0;

    // channel_id (32 bytes)
    uint256 channel_id_hash;
    std::memcpy(channel_id_hash.begin(), payload.data() + pos, 32);
    ChannelId channel_id(channel_id_hash);
    pos += 32;

    // serial_id (8 bytes)
    uint64_t serial_id = ReadU64BE(payload.data() + pos);
    pos += 8;

    logging::GetLogger().Debug(logging::Category::NET, "LightningPeer::HandleTxRemoveInput",
        "Received tx_remove_input for channel " + channel_id.id.ToString().substr(0, 16) +
        " serial_id=" + std::to_string(serial_id));

    // Update interactive tx state
    InteractiveTxState* tx_state = GetInteractiveTxState(channel_id);
    if (tx_state) {
        if (!tx_state->RemoveInput(serial_id)) {
            logging::GetLogger().Warning(logging::Category::NET, "LightningPeer::HandleTxRemoveInput",
                "Failed to remove input from interactive tx state");
            return false;
        }
    }

    // Dispatch to callback
    if (m_callbacks.on_tx_remove_input) {
        m_callbacks.on_tx_remove_input(m_peer_id, channel_id, serial_id);
    }

    return true;
}

bool LightningPeer::HandleTxRemoveOutput(const std::vector<uint8_t>& payload) {
    // tx_remove_output per BOLT #2 (dual-funding):
    // channel_id (32) + serial_id (8)

    constexpr size_t EXPECTED_SIZE = 32 + 8;
    if (payload.size() < EXPECTED_SIZE) {
        return false;
    }

    size_t pos = 0;

    // channel_id (32 bytes)
    uint256 channel_id_hash;
    std::memcpy(channel_id_hash.begin(), payload.data() + pos, 32);
    ChannelId channel_id(channel_id_hash);
    pos += 32;

    // serial_id (8 bytes)
    uint64_t serial_id = ReadU64BE(payload.data() + pos);
    pos += 8;

    logging::GetLogger().Debug(logging::Category::NET, "LightningPeer::HandleTxRemoveOutput",
        "Received tx_remove_output for channel " + channel_id.id.ToString().substr(0, 16) +
        " serial_id=" + std::to_string(serial_id));

    // Update interactive tx state
    InteractiveTxState* tx_state = GetInteractiveTxState(channel_id);
    if (tx_state) {
        if (!tx_state->RemoveOutput(serial_id)) {
            logging::GetLogger().Warning(logging::Category::NET, "LightningPeer::HandleTxRemoveOutput",
                "Failed to remove output from interactive tx state");
            return false;
        }
    }

    // Dispatch to callback
    if (m_callbacks.on_tx_remove_output) {
        m_callbacks.on_tx_remove_output(m_peer_id, channel_id, serial_id);
    }

    return true;
}

bool LightningPeer::HandleTxComplete(const std::vector<uint8_t>& payload) {
    // tx_complete per BOLT #2 (dual-funding):
    // channel_id (32)

    constexpr size_t EXPECTED_SIZE = 32;
    if (payload.size() < EXPECTED_SIZE) {
        return false;
    }

    size_t pos = 0;

    // channel_id (32 bytes)
    uint256 channel_id_hash;
    std::memcpy(channel_id_hash.begin(), payload.data() + pos, 32);
    ChannelId channel_id(channel_id_hash);
    pos += 32;

    logging::GetLogger().Debug(logging::Category::NET, "LightningPeer::HandleTxComplete",
        "Received tx_complete for channel " + channel_id.id.ToString().substr(0, 16));

    // Update interactive tx state
    InteractiveTxState* tx_state = GetInteractiveTxState(channel_id);
    if (tx_state) {
        tx_state->SetRemoteComplete();

        if (tx_state->BothComplete()) {
            logging::GetLogger().Info(logging::Category::NET, "LightningPeer::HandleTxComplete",
                "Both parties complete for channel " + channel_id.id.ToString().substr(0, 16) +
                " - ready for signatures");

            // Validate transaction before proceeding
            std::string error;
            if (!tx_state->Validate(error)) {
                logging::GetLogger().Warning(logging::Category::NET, "LightningPeer::HandleTxComplete",
                    "Transaction validation failed: " + error);
                // Would send tx_abort in production
            }
        }
    }

    // Dispatch to callback
    if (m_callbacks.on_tx_complete) {
        m_callbacks.on_tx_complete(m_peer_id, channel_id);
    }

    return true;
}

bool LightningPeer::HandleTxSignatures(const std::vector<uint8_t>& payload) {
    // tx_signatures per BOLT #2 (dual-funding):
    // channel_id (32) + txid (32) + num_witnesses (2) + witness_data...

    constexpr size_t MIN_SIZE = 32 + 32 + 2;
    if (payload.size() < MIN_SIZE) {
        return false;
    }

    size_t pos = 0;

    // channel_id (32 bytes)
    uint256 channel_id_hash;
    std::memcpy(channel_id_hash.begin(), payload.data() + pos, 32);
    ChannelId channel_id(channel_id_hash);
    pos += 32;

    // txid (32 bytes)
    uint256 txid;
    std::memcpy(txid.begin(), payload.data() + pos, 32);
    pos += 32;

    // num_witnesses (2 bytes)
    uint16_t num_witnesses = ReadU16BE(payload.data() + pos);
    pos += 2;

    // Parse witnesses
    std::vector<std::vector<uint8_t>> witnesses;
    witnesses.reserve(num_witnesses);

    for (uint16_t i = 0; i < num_witnesses && pos < payload.size(); ++i) {
        if (pos + 2 > payload.size()) break;
        uint16_t witness_len = ReadU16BE(payload.data() + pos);
        pos += 2;

        if (pos + witness_len > payload.size()) break;
        witnesses.emplace_back(payload.begin() + pos, payload.begin() + pos + witness_len);
        pos += witness_len;
    }

    logging::GetLogger().Debug(logging::Category::NET, "LightningPeer::HandleTxSignatures",
        "Received tx_signatures for channel " + channel_id.id.ToString().substr(0, 16) +
        " txid=" + txid.ToString().substr(0, 16) +
        " witnesses=" + std::to_string(witnesses.size()));

    // Dispatch to callback
    if (m_callbacks.on_tx_signatures) {
        m_callbacks.on_tx_signatures(m_peer_id, channel_id, txid, witnesses);
    }

    return true;
}

bool LightningPeer::HandleTxInitRbf(const std::vector<uint8_t>& payload) {
    // tx_init_rbf per BOLT #2 (dual-funding):
    // channel_id (32) + locktime (4) + feerate (4) + [funding_output_contribution]

    constexpr size_t MIN_SIZE = 32 + 4 + 4;
    if (payload.size() < MIN_SIZE) {
        return false;
    }

    size_t pos = 0;

    // channel_id (32 bytes)
    uint256 channel_id_hash;
    std::memcpy(channel_id_hash.begin(), payload.data() + pos, 32);
    ChannelId channel_id(channel_id_hash);
    pos += 32;

    // locktime (4 bytes)
    uint32_t locktime = ReadU32BE(payload.data() + pos);
    pos += 4;

    // feerate (4 bytes)
    uint32_t feerate = ReadU32BE(payload.data() + pos);
    pos += 4;

    // Note: We use a dummy txid since it's constructed during the RBF process
    uint256 txid;

    logging::GetLogger().Debug(logging::Category::NET, "LightningPeer::HandleTxInitRbf",
        "Received tx_init_rbf for channel " + channel_id.id.ToString().substr(0, 16) +
        " locktime=" + std::to_string(locktime) + " feerate=" + std::to_string(feerate));

    // Dispatch to callback
    if (m_callbacks.on_tx_init_rbf) {
        m_callbacks.on_tx_init_rbf(m_peer_id, channel_id, txid, locktime, feerate);
    }

    return true;
}

bool LightningPeer::HandleTxAckRbf(const std::vector<uint8_t>& payload) {
    // tx_ack_rbf per BOLT #2 (dual-funding):
    // channel_id (32) + [funding_output_contribution]

    constexpr size_t MIN_SIZE = 32;
    if (payload.size() < MIN_SIZE) {
        return false;
    }

    size_t pos = 0;

    // channel_id (32 bytes)
    uint256 channel_id_hash;
    std::memcpy(channel_id_hash.begin(), payload.data() + pos, 32);
    ChannelId channel_id(channel_id_hash);
    pos += 32;

    // Optional: funding_output_contribution
    CAmount funding_contribution_mint = 0;
    if (pos + 8 <= payload.size()) {
        funding_contribution_mint = static_cast<CAmount>(ReadU64BE(payload.data() + pos));
        pos += 8;
    }

    logging::GetLogger().Debug(logging::Category::NET, "LightningPeer::HandleTxAckRbf",
        "Received tx_ack_rbf for channel " + channel_id.id.ToString().substr(0, 16));

    // Dispatch to callback
    if (m_callbacks.on_tx_ack_rbf) {
        m_callbacks.on_tx_ack_rbf(m_peer_id, channel_id, funding_contribution_mint);
    }

    return true;
}

bool LightningPeer::HandleTxAbort(const std::vector<uint8_t>& payload) {
    // tx_abort per BOLT #2 (dual-funding):
    // channel_id (32) + data_len (2) + data

    constexpr size_t MIN_SIZE = 32 + 2;
    if (payload.size() < MIN_SIZE) {
        return false;
    }

    size_t pos = 0;

    // channel_id (32 bytes)
    uint256 channel_id_hash;
    std::memcpy(channel_id_hash.begin(), payload.data() + pos, 32);
    ChannelId channel_id(channel_id_hash);
    pos += 32;

    // data_len (2 bytes)
    uint16_t data_len = ReadU16BE(payload.data() + pos);
    pos += 2;

    // Reason data
    std::string reason;
    if (pos + data_len <= payload.size()) {
        reason = std::string(payload.begin() + pos, payload.begin() + pos + data_len);
    }

    logging::GetLogger().Info(logging::Category::NET, "LightningPeer::HandleTxAbort",
        "Received tx_abort for channel " + channel_id.id.ToString().substr(0, 16) +
        " reason=" + reason);

    // Abort interactive tx state
    InteractiveTxState* tx_state = GetInteractiveTxState(channel_id);
    if (tx_state) {
        tx_state->Abort(reason);
        RemoveInteractiveTxState(channel_id);
    }

    // Also abort any active splice
    SpliceState* splice = GetSpliceState(channel_id);
    if (splice) {
        splice->AdvancePhase(SpliceState::Phase::FAILED);
        RemoveSpliceState(channel_id);
    }

    // Dispatch to callback
    if (m_callbacks.on_tx_abort) {
        m_callbacks.on_tx_abort(m_peer_id, channel_id, reason);
    }

    return true;
}

// ============================================================================
// Onion Message Handler (BOLT #12)
// ============================================================================

bool LightningPeer::HandleOnionMessage(const std::vector<uint8_t>& payload) {
    // onion_message per BOLT #12:
    // blinding_point (2592 for Dilithium5) + encrypted_data_len (2) + encrypted_data + [tlvs]

    constexpr size_t MIN_SIZE = DILITHIUM_PUBKEY_SIZE + 2;
    if (payload.size() < MIN_SIZE) {
        logging::GetLogger().Warning(logging::Category::NET, "LightningPeer::HandleOnionMessage",
            "Message too short: " + std::to_string(payload.size()));
        return false;
    }

    size_t pos = 0;

    // blinding_point (pubkey for route blinding)
    wallet::CPubKey blinding_point(payload.data() + pos, DILITHIUM_PUBKEY_SIZE);
    pos += DILITHIUM_PUBKEY_SIZE;

    // encrypted_data_len (2 bytes)
    if (pos + 2 > payload.size()) {
        return false;
    }
    uint16_t encrypted_data_len = ReadU16BE(payload.data() + pos);
    pos += 2;

    // encrypted_data
    if (pos + encrypted_data_len > payload.size()) {
        return false;
    }
    std::vector<uint8_t> encrypted_data(payload.begin() + pos, payload.begin() + pos + encrypted_data_len);
    pos += encrypted_data_len;

    // Remaining bytes are TLV stream (contains the actual onion message content)
    std::vector<uint8_t> onion_data(payload.begin() + pos, payload.end());

    logging::GetLogger().Debug(logging::Category::NET, "LightningPeer::HandleOnionMessage",
        "Received onion_message with " + std::to_string(encrypted_data_len) +
        " bytes encrypted data, " + std::to_string(onion_data.size()) + " bytes TLV");

    // Dispatch to callback for processing (invoice requests, invoice responses, etc.)
    if (m_callbacks.on_onion_message) {
        // Combine encrypted data and TLV for callback
        std::vector<uint8_t> full_data;
        full_data.reserve(encrypted_data.size() + onion_data.size());
        full_data.insert(full_data.end(), encrypted_data.begin(), encrypted_data.end());
        full_data.insert(full_data.end(), onion_data.begin(), onion_data.end());
        m_callbacks.on_onion_message(m_peer_id, full_data);
    }

    return true;
}

// ============================================================================
// PeerManager
// ============================================================================

PeerManager::PeerManager(const wallet::CKey& node_key, const Config& config)
    : m_node_key(node_key)
    , m_node_pubkey(node_key.GetPubKey())
    , m_config(config)
{
    // Initialize gossip validator with default config
    GossipValidator::Config validator_config;
    validator_config.chain_hash = m_chain_hash;
    m_gossip_validator = std::make_unique<GossipValidator>(validator_config);
}

void PeerManager::SetNodeInfo(const std::string& alias, uint32_t color,
                               const std::vector<std::string>& addresses) {
    m_node_alias = alias;
    m_node_color = color;
    m_listen_addresses = addresses;
}

PeerManager::~PeerManager() {
    Stop();
}

void PeerManager::Start() {
    if (m_running.exchange(true)) {
        return;  // Already running
    }

    m_maintenance_thread = std::thread(&PeerManager::MaintenanceLoop, this);

    logging::GetLogger().Info(logging::Category::NET, "PeerManager::Start",
        "Lightning peer manager started");
}

void PeerManager::Stop() {
    if (!m_running.exchange(false)) {
        return;  // Already stopped
    }

    if (m_maintenance_thread.joinable()) {
        m_maintenance_thread.join();
    }

    // Disconnect all peers
    std::lock_guard<std::mutex> lock(m_peers_mutex);
    for (auto& [id, peer] : m_peers) {
        peer->InitiateShutdown();
    }
    m_peers.clear();
    m_node_to_peer.clear();

    logging::GetLogger().Info(logging::Category::NET, "PeerManager::Stop",
        "Lightning peer manager stopped");
}

uint64_t PeerManager::ConnectPeer(const std::string& address,
                                   const std::optional<wallet::CPubKey>& node_id)
{
    std::lock_guard<std::mutex> lock(m_peers_mutex);

    // Check if already connected
    if (node_id) {
        auto key = std::vector<uint8_t>(node_id->begin(), node_id->end());
        if (m_node_to_peer.find(key) != m_node_to_peer.end()) {
            return m_node_to_peer[key];
        }
    }

    // Check max peers
    if (m_peers.size() >= m_config.max_peers) {
        logging::GetLogger().Warning(logging::Category::NET, "PeerManager::ConnectPeer",
            "Max peers reached, cannot connect to " + address);
        return 0;
    }

    // Create peer (node_id will be validated during handshake if not provided)
    wallet::CPubKey expected_id = node_id.value_or(wallet::CPubKey{});
    auto peer = CreatePeer(expected_id, false);
    if (!peer) {
        return 0;
    }

    peer->SendInit();

    logging::GetLogger().Info(logging::Category::NET, "PeerManager::ConnectPeer",
        "Connecting to peer at " + address);

    return peer->GetId();
}

void PeerManager::DisconnectPeer(uint64_t peer_id, const std::string& reason) {
    std::lock_guard<std::mutex> lock(m_peers_mutex);

    auto it = m_peers.find(peer_id);
    if (it == m_peers.end()) {
        return;
    }

    auto peer = it->second;
    peer->InitiateShutdown();

    if (m_callbacks.on_disconnected) {
        m_callbacks.on_disconnected(peer_id, reason);
    }

    RemovePeer(peer_id);
}

std::shared_ptr<LightningPeer> PeerManager::GetPeer(uint64_t peer_id) const {
    std::lock_guard<std::mutex> lock(m_peers_mutex);
    auto it = m_peers.find(peer_id);
    return (it != m_peers.end()) ? it->second : nullptr;
}

std::shared_ptr<LightningPeer> PeerManager::GetPeerByNodeId(const wallet::CPubKey& node_id) const {
    std::lock_guard<std::mutex> lock(m_peers_mutex);
    auto key = std::vector<uint8_t>(node_id.begin(), node_id.end());
    auto it = m_node_to_peer.find(key);
    if (it == m_node_to_peer.end()) {
        return nullptr;
    }
    auto peer_it = m_peers.find(it->second);
    return (peer_it != m_peers.end()) ? peer_it->second : nullptr;
}

std::vector<std::shared_ptr<LightningPeer>> PeerManager::GetPeers() const {
    std::lock_guard<std::mutex> lock(m_peers_mutex);
    std::vector<std::shared_ptr<LightningPeer>> result;
    result.reserve(m_peers.size());
    for (const auto& [_, peer] : m_peers) {
        result.push_back(peer);
    }
    return result;
}

std::vector<PeerInfo> PeerManager::GetPeerInfos() const {
    std::lock_guard<std::mutex> lock(m_peers_mutex);
    std::vector<PeerInfo> result;
    result.reserve(m_peers.size());
    for (const auto& [_, peer] : m_peers) {
        result.push_back(peer->GetInfo());
    }
    return result;
}

size_t PeerManager::GetPeerCount() const {
    std::lock_guard<std::mutex> lock(m_peers_mutex);
    return m_peers.size();
}

bool PeerManager::IsConnected(const wallet::CPubKey& node_id) const {
    std::lock_guard<std::mutex> lock(m_peers_mutex);
    auto key = std::vector<uint8_t>(node_id.begin(), node_id.end());
    return m_node_to_peer.find(key) != m_node_to_peer.end();
}

void PeerManager::SetCallbacks(const PeerCallbacks& callbacks) {
    m_callbacks = callbacks;
}

uint64_t PeerManager::HandleInboundConnection(const wallet::CPubKey& node_id, const std::string& address) {
    std::lock_guard<std::mutex> lock(m_peers_mutex);

    // Check if already connected
    auto key = std::vector<uint8_t>(node_id.begin(), node_id.end());
    if (m_node_to_peer.find(key) != m_node_to_peer.end()) {
        return 0;  // Already connected
    }

    // Check max peers
    if (m_peers.size() >= m_config.max_peers) {
        return 0;
    }

    auto peer = CreatePeer(node_id, true);
    if (!peer) {
        return 0;
    }

    logging::GetLogger().Info(logging::Category::NET, "PeerManager::HandleInboundConnection",
        "Accepted inbound connection from " + address);

    return peer->GetId();
}

void PeerManager::RequestGossipSync(uint64_t peer_id, uint32_t first_timestamp) {
    auto peer = GetPeer(peer_id);
    if (!peer || !peer->IsConnected()) {
        return;
    }

    // Build gossip_timestamp_filter message
    std::vector<uint8_t> payload;

    // chain_hash (32 bytes) - mainnet genesis
    uint256 chain_hash;  // Default to zeros for now
    payload.insert(payload.end(), chain_hash.begin(), chain_hash.end());

    // first_timestamp (4 bytes)
    payload.push_back((first_timestamp >> 24) & 0xFF);
    payload.push_back((first_timestamp >> 16) & 0xFF);
    payload.push_back((first_timestamp >> 8) & 0xFF);
    payload.push_back(first_timestamp & 0xFF);

    // timestamp_range (4 bytes) - request all future updates
    uint32_t range = 0xFFFFFFFF;
    payload.push_back((range >> 24) & 0xFF);
    payload.push_back((range >> 16) & 0xFF);
    payload.push_back((range >> 8) & 0xFF);
    payload.push_back(range & 0xFF);

    peer->QueueMessage(MessageType::GOSSIP_TIMESTAMP_FILTER, payload);
}

void PeerManager::BroadcastChannelAnnouncement(const ChannelInfo& channel) {
    // For channel announcements, we need both node keys and bitcoin keys
    // This is typically called when we are one of the channel parties
    // The caller should provide the signing keys via a separate method

    logging::GetLogger().Info(logging::Category::NET, "PeerManager::BroadcastChannelAnnouncement",
        "Broadcasting channel announcement for SCID " + channel.short_channel_id.ToString());

    // Store announcement for later signing when we have keys
    // In practice, the channel manager would call SignAndBroadcastChannelAnnouncement
    // with the appropriate keys
}

void PeerManager::BroadcastChannelUpdate(const ChannelPolicy& policy) {
    // Serialize the channel update with our node key
    std::vector<uint8_t> payload = SerializeChannelUpdate(
        policy,
        m_chain_hash,
        0,  // direction - should be determined by channel
        policy.disabled,
        m_node_key);

    if (payload.empty()) {
        logging::GetLogger().Error(logging::Category::NET, "PeerManager::BroadcastChannelUpdate",
            "Failed to serialize channel update");
        return;
    }

    logging::GetLogger().Info(logging::Category::NET, "PeerManager::BroadcastChannelUpdate",
        "Broadcasting channel update for SCID " + policy.short_channel_id.ToString());

    auto peers = GetPeers();
    for (const auto& peer : peers) {
        if (peer->IsConnected()) {
            peer->QueueMessage(MessageType::CHANNEL_UPDATE, payload);
        }
    }
}

void PeerManager::BroadcastNodeAnnouncement() {
    // Build node info from our state
    NodeInfo info;
    info.node_id = m_node_pubkey;
    info.alias = m_node_alias;
    info.color = m_node_color;
    info.features = FeatureBits::GetDefaultFeatures();
    info.timestamp = static_cast<uint32_t>(std::time(nullptr));
    info.addresses = m_listen_addresses;

    // Serialize with signature
    std::vector<uint8_t> payload = SerializeNodeAnnouncement(info, m_node_key);

    if (payload.empty()) {
        logging::GetLogger().Error(logging::Category::NET, "PeerManager::BroadcastNodeAnnouncement",
            "Failed to serialize node announcement");
        return;
    }

    logging::GetLogger().Info(logging::Category::NET, "PeerManager::BroadcastNodeAnnouncement",
        "Broadcasting node announcement");

    auto peers = GetPeers();
    for (const auto& peer : peers) {
        if (peer->IsConnected()) {
            peer->QueueMessage(MessageType::NODE_ANNOUNCEMENT, payload);
        }
    }
}

// ============================================================================
// BOLT 12 Onion Messages
// ============================================================================

bool PeerManager::SendOnionMessage(const BlindedPath& path, const uint8_t* data, size_t data_len) {
    if (!m_running || !path.IsValid()) {
        return false;
    }

    // Find the peer connected to the introduction node
    auto peer = GetPeerByNodeId(path.introduction_node_id);
    if (!peer || !peer->IsConnected()) {
        return false;
    }

    // Build onion message
    // The message format is:
    // - Blinding key (pubkey)
    // - Encrypted payload for each hop
    // - Final payload (invoice request)
    std::vector<uint8_t> message;

    // Add blinding key
    const auto& blinding_key = path.blinding_key.GetVch();
    message.insert(message.end(), blinding_key.begin(), blinding_key.end());

    // Add each blinded hop's data
    for (const auto& hop : path.hops) {
        // Blinded node ID is a 32-byte compact identifier
        message.insert(message.end(), hop.blinded_node_id.begin(), hop.blinded_node_id.end());

        // Encrypted data length (2 bytes, big-endian)
        uint16_t data_size = static_cast<uint16_t>(hop.encrypted_recipient_data.size());
        message.push_back(static_cast<uint8_t>(data_size >> 8));
        message.push_back(static_cast<uint8_t>(data_size & 0xFF));

        message.insert(message.end(),
                       hop.encrypted_recipient_data.begin(),
                       hop.encrypted_recipient_data.end());
    }

    // Add final payload (invoice request data)
    message.insert(message.end(), data, data + data_len);

    // Queue the onion message
    peer->QueueMessage(MessageType::ONION_MESSAGE, message);

    return true;
}

std::optional<Bolt12Invoice> PeerManager::GetPendingBolt12Invoice(const uint256& offer_id) {
    std::lock_guard<std::mutex> lock(m_bolt12_mutex);

    auto it = m_pending_bolt12_invoices.find(offer_id);
    if (it == m_pending_bolt12_invoices.end()) {
        return std::nullopt;
    }

    // Move the invoice out and remove from pending
    auto invoice = std::move(it->second);
    m_pending_bolt12_invoices.erase(it);

    return invoice;
}

void PeerManager::HandleOnionMessage(const std::vector<uint8_t>& message_data) {
    // Attempt to decode as BOLT 12 invoice
    // The message contains the lni1... encoded invoice
    std::string invoice_str(message_data.begin(), message_data.end());

    auto invoice = Bolt12Invoice::Decode(invoice_str);
    if (invoice && invoice->Verify()) {
        std::lock_guard<std::mutex> lock(m_bolt12_mutex);
        m_pending_bolt12_invoices[invoice->GetOfferId()] = *invoice;
    }
}

void PeerManager::MaintenanceLoop() {
    while (m_running) {
        std::this_thread::sleep_for(std::chrono::seconds(1));

        if (!m_running) break;

        int64_t now = std::time(nullptr);

        std::vector<uint64_t> to_disconnect;

        {
            std::lock_guard<std::mutex> lock(m_peers_mutex);
            for (auto& [id, peer] : m_peers) {
                // Check for idle timeout
                if (peer->GetTimeSinceLastMessage() * 1000 > m_config.idle_timeout_ms) {
                    to_disconnect.push_back(id);
                    continue;
                }

                // Send periodic pings
                if (peer->IsConnected()) {
                    // Simple ping every 30 seconds
                    static int64_t last_ping = 0;
                    if (now - last_ping > 30) {
                        peer->SendPing();
                        last_ping = now;
                    }
                }
            }
        }

        // Disconnect idle peers
        for (uint64_t id : to_disconnect) {
            DisconnectPeer(id, "idle timeout");
        }
    }
}

std::shared_ptr<LightningPeer> PeerManager::CreatePeer(const wallet::CPubKey& node_id, bool inbound) {
    uint64_t peer_id = m_next_peer_id++;
    auto peer = std::make_shared<LightningPeer>(peer_id, node_id, inbound);
    peer->SetCallbacks(m_callbacks);

    m_peers[peer_id] = peer;

    if (node_id.IsValid()) {
        auto key = std::vector<uint8_t>(node_id.begin(), node_id.end());
        m_node_to_peer[key] = peer_id;
    }

    return peer;
}

void PeerManager::RemovePeer(uint64_t peer_id) {
    auto it = m_peers.find(peer_id);
    if (it == m_peers.end()) {
        return;
    }

    const auto& node_id = it->second->GetNodeId();
    if (node_id.IsValid()) {
        auto key = std::vector<uint8_t>(node_id.begin(), node_id.end());
        m_node_to_peer.erase(key);
    }

    m_peers.erase(it);
}

// ============================================================================
// GossipManager
// ============================================================================

GossipManager::GossipManager(NetworkGraph& graph, PeerManager& peers)
    : m_graph(graph), m_peers(peers)
{
}

bool GossipManager::ProcessChannelAnnouncement(const std::vector<uint8_t>& data, uint64_t from_peer) {
    // Verify signature
    if (!VerifyChannelAnnouncement(data)) {
        return false;
    }

    // Parse announcement
    // Format: signature_node1 + signature_node2 + features + chain_hash +
    //         short_channel_id + node_id_1 + node_id_2 + bitcoin_key_1 + bitcoin_key_2
    // (Simplified parsing)

    if (data.size() < 32 + 8 + 2592 + 2592) {
        return false;
    }

    // Check if we've seen this
    crypto::SHA3_256 hasher;
    hasher.Update(std::span<const uint8_t>(data.data(), data.size()));
    auto hash_arr = hasher.Finalize();
    uint256 hash(std::span<const uint8_t>(hash_arr.data(), hash_arr.size()));

    if (m_seen_announcements.find(hash) != m_seen_announcements.end()) {
        return false;  // Already seen
    }

    if (m_seen_announcements.size() >= MAX_SEEN_CACHE) {
        // Remove oldest (simplified - just clear half)
        auto it = m_seen_announcements.begin();
        for (size_t i = 0; i < MAX_SEEN_CACHE / 2 && it != m_seen_announcements.end(); i++) {
            it = m_seen_announcements.erase(it);
        }
    }
    m_seen_announcements.insert(hash);

    // Add to graph (actual parsing would be more detailed)
    ChannelInfo channel;
    // ... parse channel info from data ...

    m_graph.AddChannel(channel);

    return true;
}

bool GossipManager::ProcessChannelUpdate(const std::vector<uint8_t>& data, uint64_t from_peer) {
    if (!VerifyChannelUpdate(data)) {
        return false;
    }

    // Parse update
    ChannelPolicy policy;
    // ... parse policy from data ...

    m_graph.UpdatePolicy(policy);
    return true;
}

bool GossipManager::ProcessNodeAnnouncement(const std::vector<uint8_t>& data, uint64_t from_peer) {
    if (!VerifyNodeAnnouncement(data)) {
        return false;
    }

    // Parse announcement
    NodeInfo node;
    // ... parse node info from data ...

    m_graph.AddNode(node);
    return true;
}

std::vector<uint8_t> GossipManager::CreateChannelAnnouncement(
    const ChannelInfo& channel,
    const wallet::CKey& node_key)
{
    std::vector<uint8_t> data;

    // Build announcement data (simplified)
    // Would include: node signatures, features, chain_hash, short_channel_id,
    //                node_id_1, node_id_2, bitcoin_key_1, bitcoin_key_2

    return data;
}

std::vector<uint8_t> GossipManager::CreateChannelUpdate(
    const ChannelPolicy& policy,
    const wallet::CKey& node_key)
{
    std::vector<uint8_t> data;

    // Build update data
    // Would include: signature, chain_hash, short_channel_id, timestamp,
    //                message_flags, channel_flags, cltv_expiry_delta,
    //                htlc_minimum_mint, fee_base_mint, fee_proportional_millionths

    return data;
}

std::vector<uint8_t> GossipManager::CreateNodeAnnouncement(
    const NodeInfo& node,
    const wallet::CKey& node_key)
{
    std::vector<uint8_t> data;

    // Build announcement
    // Would include: signature, features, timestamp, node_id, rgb_color,
    //                alias, addresses

    return data;
}

std::vector<ShortChannelId> GossipManager::GetChannelsToSync(uint32_t since_timestamp) {
    std::vector<ShortChannelId> result;

    auto channels = m_graph.GetAllChannels();
    for (const auto* channel : channels) {
        uint32_t latest = 0;
        if (channel->policy1_to_2) {
            latest = std::max(latest, channel->policy1_to_2->timestamp);
        }
        if (channel->policy2_to_1) {
            latest = std::max(latest, channel->policy2_to_1->timestamp);
        }

        if (latest >= since_timestamp) {
            result.push_back(channel->short_channel_id);
        }
    }

    return result;
}

void GossipManager::PruneStaleGossip(uint32_t max_age_seconds) {
    m_graph.PruneStaleChannels(max_age_seconds);
}

bool GossipManager::VerifyChannelAnnouncement(const std::vector<uint8_t>& data) {
    // Would verify Dilithium5 signatures from both nodes
    // For now, return true (simplified)
    return data.size() >= 100;  // Basic length check
}

bool GossipManager::VerifyChannelUpdate(const std::vector<uint8_t>& data) {
    // Would verify Dilithium5 signature
    return data.size() >= 50;
}

bool GossipManager::VerifyNodeAnnouncement(const std::vector<uint8_t>& data) {
    // Would verify Dilithium5 signature
    return data.size() >= 50;
}

} // namespace lightning
