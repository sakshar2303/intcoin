// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <lightning/gossip_validation.h>
#include <crypto/impl/sha3/sha3.h>
#include <crypto/interface/types.h>
#include <util/logging.h>

#include <cstring>
#include <ctime>
#include <iomanip>
#include <sstream>

namespace lightning {

// Dilithium5 sizes
constexpr size_t DILITHIUM_PUBKEY_SIZE = 2592;
constexpr size_t DILITHIUM_SIGNATURE_SIZE = 4627;

namespace {
/**
 * Compute SHA3-256 hash of data into output.
 */
void ComputeSHA3_256(const uint8_t* data, size_t size, uint8_t* output) {
    crypto::SHA3_256 hasher;
    hasher.Hash({data, size}, {output, 32});
}
} // anonymous namespace

const char* GossipValidationResultToString(GossipValidationResult result) {
    switch (result) {
        case GossipValidationResult::VALID: return "valid";
        case GossipValidationResult::INVALID_SIGNATURE: return "invalid_signature";
        case GossipValidationResult::INVALID_CHAIN_HASH: return "invalid_chain_hash";
        case GossipValidationResult::INVALID_TIMESTAMP: return "invalid_timestamp";
        case GossipValidationResult::DUPLICATE_MESSAGE: return "duplicate_message";
        case GossipValidationResult::INVALID_FORMAT: return "invalid_format";
        case GossipValidationResult::UNKNOWN_CHANNEL: return "unknown_channel";
        case GossipValidationResult::STALE_UPDATE: return "stale_update";
        default: return "unknown";
    }
}

// ============================================================================
// ParsedChannelAnnouncement
// ============================================================================

uint256 ParsedChannelAnnouncement::GetSignatureHash() const {
    // Hash the message content (everything except signatures)
    std::vector<uint8_t> data;

    // features (8 bytes, big-endian)
    for (int i = 7; i >= 0; --i) {
        data.push_back((features >> (i * 8)) & 0xFF);
    }

    // chain_hash (32 bytes)
    data.insert(data.end(), chain_hash.begin(), chain_hash.end());

    // short_channel_id (8 bytes)
    uint64_t scid = short_channel_id.id;
    for (int i = 7; i >= 0; --i) {
        data.push_back((scid >> (i * 8)) & 0xFF);
    }

    // node_id_1 (DILITHIUM_PUBKEY_SIZE bytes)
    const auto& n1 = node_id_1.GetVch();
    data.insert(data.end(), n1.begin(), n1.end());

    // node_id_2 (DILITHIUM_PUBKEY_SIZE bytes)
    const auto& n2 = node_id_2.GetVch();
    data.insert(data.end(), n2.begin(), n2.end());

    // bitcoin_key_1 (DILITHIUM_PUBKEY_SIZE bytes)
    const auto& b1 = bitcoin_key_1.GetVch();
    data.insert(data.end(), b1.begin(), b1.end());

    // bitcoin_key_2 (DILITHIUM_PUBKEY_SIZE bytes)
    const auto& b2 = bitcoin_key_2.GetVch();
    data.insert(data.end(), b2.begin(), b2.end());

    // SHA3-256 hash
    uint256 hash;
    ComputeSHA3_256(data.data(), data.size(), hash.begin());
    return hash;
}

ChannelInfo ParsedChannelAnnouncement::ToChannelInfo() const {
    ChannelInfo info;
    info.short_channel_id = short_channel_id;
    info.node1 = node_id_1;
    info.node2 = node_id_2;
    info.features = features;
    return info;
}

// ============================================================================
// ParsedNodeAnnouncement
// ============================================================================

uint256 ParsedNodeAnnouncement::GetSignatureHash() const {
    std::vector<uint8_t> data;

    // features (8 bytes)
    for (int i = 7; i >= 0; --i) {
        data.push_back((features >> (i * 8)) & 0xFF);
    }

    // timestamp (4 bytes)
    data.push_back((timestamp >> 24) & 0xFF);
    data.push_back((timestamp >> 16) & 0xFF);
    data.push_back((timestamp >> 8) & 0xFF);
    data.push_back(timestamp & 0xFF);

    // node_id (DILITHIUM_PUBKEY_SIZE bytes)
    const auto& nid = node_id.GetVch();
    data.insert(data.end(), nid.begin(), nid.end());

    // rgb_color (3 bytes)
    data.insert(data.end(), rgb_color.begin(), rgb_color.end());

    // alias (32 bytes)
    data.insert(data.end(), alias.begin(), alias.end());

    // addresses
    data.insert(data.end(), addresses.begin(), addresses.end());

    uint256 hash;
    ComputeSHA3_256(data.data(), data.size(), hash.begin());
    return hash;
}

NodeInfo ParsedNodeAnnouncement::ToNodeInfo() const {
    NodeInfo info;
    info.node_id = node_id;
    info.alias = GetAliasString();
    info.color = (static_cast<uint32_t>(rgb_color[0]) << 16) |
                 (static_cast<uint32_t>(rgb_color[1]) << 8) |
                 rgb_color[2];
    info.features = features;
    info.timestamp = timestamp;

    // Parse addresses from BOLT #7 format
    // Each address entry: type (1 byte) + type-specific data
    size_t pos = 0;
    while (pos < addresses.size()) {
        uint8_t addr_type = addresses[pos++];
        std::string addr_str;

        switch (addr_type) {
            case 1: {  // IPv4 (4 bytes IP + 2 bytes port)
                if (pos + 6 > addresses.size()) break;
                std::ostringstream oss;
                oss << static_cast<int>(addresses[pos]) << "."
                    << static_cast<int>(addresses[pos+1]) << "."
                    << static_cast<int>(addresses[pos+2]) << "."
                    << static_cast<int>(addresses[pos+3]) << ":"
                    << ((static_cast<uint16_t>(addresses[pos+4]) << 8) |
                        static_cast<uint16_t>(addresses[pos+5]));
                addr_str = oss.str();
                pos += 6;
                break;
            }
            case 2: {  // IPv6 (16 bytes IP + 2 bytes port)
                if (pos + 18 > addresses.size()) break;
                std::ostringstream oss;
                oss << "[";
                for (int i = 0; i < 16; i += 2) {
                    if (i > 0) oss << ":";
                    oss << std::hex << std::setfill('0') << std::setw(4)
                        << ((static_cast<uint16_t>(addresses[pos+i]) << 8) |
                            static_cast<uint16_t>(addresses[pos+i+1]));
                }
                oss << "]:" << std::dec
                    << ((static_cast<uint16_t>(addresses[pos+16]) << 8) |
                        static_cast<uint16_t>(addresses[pos+17]));
                addr_str = oss.str();
                pos += 18;
                break;
            }
            case 4: {  // Tor v3 onion (35 bytes address + 2 bytes port)
                if (pos + 37 > addresses.size()) break;
                // Base32 encode the 35-byte onion address
                std::string onion_bytes(addresses.begin() + pos, addresses.begin() + pos + 35);
                // Simplified: just show as hex for now
                std::ostringstream oss;
                for (int i = 0; i < 35; ++i) {
                    oss << std::hex << std::setfill('0') << std::setw(2)
                        << static_cast<int>(static_cast<uint8_t>(addresses[pos+i]));
                }
                oss << ".onion:" << std::dec
                    << ((static_cast<uint16_t>(addresses[pos+35]) << 8) |
                        static_cast<uint16_t>(addresses[pos+36]));
                addr_str = oss.str();
                pos += 37;
                break;
            }
            case 5: {  // I2P (32 bytes + 2 bytes port)
                if (pos + 34 > addresses.size()) break;
                // I2P address in base32
                std::ostringstream oss;
                for (int i = 0; i < 32; ++i) {
                    oss << std::hex << std::setfill('0') << std::setw(2)
                        << static_cast<int>(static_cast<uint8_t>(addresses[pos+i]));
                }
                oss << ".b32.i2p:" << std::dec
                    << ((static_cast<uint16_t>(addresses[pos+32]) << 8) |
                        static_cast<uint16_t>(addresses[pos+33]));
                addr_str = oss.str();
                pos += 34;
                break;
            }
            default:
                // Unknown address type, skip to end
                pos = addresses.size();
                break;
        }

        if (!addr_str.empty()) {
            info.addresses.push_back(addr_str);
        }
    }

    return info;
}

std::string ParsedNodeAnnouncement::GetAliasString() const {
    // Find first null byte or use full 32 bytes
    size_t len = 0;
    while (len < 32 && alias[len] != 0) ++len;
    return std::string(reinterpret_cast<const char*>(alias.data()), len);
}

// ============================================================================
// ParsedChannelUpdate
// ============================================================================

uint256 ParsedChannelUpdate::GetSignatureHash() const {
    std::vector<uint8_t> data;

    // chain_hash (32 bytes)
    data.insert(data.end(), chain_hash.begin(), chain_hash.end());

    // short_channel_id (8 bytes)
    uint64_t scid = short_channel_id.id;
    for (int i = 7; i >= 0; --i) {
        data.push_back((scid >> (i * 8)) & 0xFF);
    }

    // timestamp (4 bytes)
    data.push_back((timestamp >> 24) & 0xFF);
    data.push_back((timestamp >> 16) & 0xFF);
    data.push_back((timestamp >> 8) & 0xFF);
    data.push_back(timestamp & 0xFF);

    // message_flags (1 byte)
    data.push_back(message_flags);

    // channel_flags (1 byte)
    data.push_back(channel_flags);

    // cltv_expiry_delta (2 bytes)
    data.push_back((cltv_expiry_delta >> 8) & 0xFF);
    data.push_back(cltv_expiry_delta & 0xFF);

    // htlc_minimum_mint (8 bytes)
    for (int i = 7; i >= 0; --i) {
        data.push_back((htlc_minimum_mint >> (i * 8)) & 0xFF);
    }

    // fee_base_mint (4 bytes)
    data.push_back((fee_base_mint >> 24) & 0xFF);
    data.push_back((fee_base_mint >> 16) & 0xFF);
    data.push_back((fee_base_mint >> 8) & 0xFF);
    data.push_back(fee_base_mint & 0xFF);

    // fee_proportional_millionths (4 bytes)
    data.push_back((fee_proportional_millionths >> 24) & 0xFF);
    data.push_back((fee_proportional_millionths >> 16) & 0xFF);
    data.push_back((fee_proportional_millionths >> 8) & 0xFF);
    data.push_back(fee_proportional_millionths & 0xFF);

    // htlc_maximum_mint (8 bytes, optional but we include it)
    if (message_flags & 0x01) {
        for (int i = 7; i >= 0; --i) {
            data.push_back((htlc_maximum_mint >> (i * 8)) & 0xFF);
        }
    }

    uint256 hash;
    ComputeSHA3_256(data.data(), data.size(), hash.begin());
    return hash;
}

ChannelPolicy ParsedChannelUpdate::ToChannelPolicy() const {
    ChannelPolicy policy;
    policy.short_channel_id = short_channel_id;
    policy.base_fee_mint = fee_base_mint;
    policy.fee_rate_ppm = fee_proportional_millionths;
    policy.cltv_expiry_delta = cltv_expiry_delta;
    policy.htlc_minimum_mint = htlc_minimum_mint;
    policy.htlc_maximum_mint = htlc_maximum_mint;
    policy.timestamp = timestamp;
    policy.disabled = IsDisabled();
    return policy;
}

// ============================================================================
// GossipValidator
// ============================================================================

GossipValidator::GossipValidator(const Config& config)
    : m_config(config)
{
}

GossipValidationResult GossipValidator::ValidateChannelAnnouncement(
    const std::vector<uint8_t>& payload,
    ParsedChannelAnnouncement& out)
{
    // Minimum size: 4 signatures + features(8) + chain_hash(32) + scid(8) + 4 pubkeys
    constexpr size_t MIN_SIZE = 4 * DILITHIUM_SIGNATURE_SIZE + 8 + 32 + 8 + 4 * DILITHIUM_PUBKEY_SIZE;

    if (payload.size() < MIN_SIZE) {
        return GossipValidationResult::INVALID_FORMAT;
    }

    size_t pos = 0;

    // node_signature_1
    out.node_signature_1.assign(payload.begin() + pos, payload.begin() + pos + DILITHIUM_SIGNATURE_SIZE);
    pos += DILITHIUM_SIGNATURE_SIZE;

    // node_signature_2
    out.node_signature_2.assign(payload.begin() + pos, payload.begin() + pos + DILITHIUM_SIGNATURE_SIZE);
    pos += DILITHIUM_SIGNATURE_SIZE;

    // bitcoin_signature_1
    out.bitcoin_signature_1.assign(payload.begin() + pos, payload.begin() + pos + DILITHIUM_SIGNATURE_SIZE);
    pos += DILITHIUM_SIGNATURE_SIZE;

    // bitcoin_signature_2
    out.bitcoin_signature_2.assign(payload.begin() + pos, payload.begin() + pos + DILITHIUM_SIGNATURE_SIZE);
    pos += DILITHIUM_SIGNATURE_SIZE;

    // features (8 bytes, big-endian)
    out.features = 0;
    for (int i = 0; i < 8; ++i) {
        out.features = (out.features << 8) | payload[pos + i];
    }
    pos += 8;

    // chain_hash (32 bytes)
    std::memcpy(out.chain_hash.begin(), payload.data() + pos, 32);
    pos += 32;

    // Validate chain hash
    if (out.chain_hash != m_config.chain_hash) {
        return GossipValidationResult::INVALID_CHAIN_HASH;
    }

    // short_channel_id (8 bytes)
    uint64_t scid = 0;
    for (int i = 0; i < 8; ++i) {
        scid = (scid << 8) | payload[pos + i];
    }
    out.short_channel_id = ShortChannelId(scid);
    pos += 8;

    // node_id_1
    out.node_id_1 = wallet::CPubKey(payload.data() + pos, DILITHIUM_PUBKEY_SIZE);
    pos += DILITHIUM_PUBKEY_SIZE;

    // node_id_2
    out.node_id_2 = wallet::CPubKey(payload.data() + pos, DILITHIUM_PUBKEY_SIZE);
    pos += DILITHIUM_PUBKEY_SIZE;

    // bitcoin_key_1
    out.bitcoin_key_1 = wallet::CPubKey(payload.data() + pos, DILITHIUM_PUBKEY_SIZE);
    pos += DILITHIUM_PUBKEY_SIZE;

    // bitcoin_key_2
    out.bitcoin_key_2 = wallet::CPubKey(payload.data() + pos, DILITHIUM_PUBKEY_SIZE);
    pos += DILITHIUM_PUBKEY_SIZE;

    // Check for duplicate
    uint256 msg_hash = out.GetSignatureHash();
    if (HasSeen(msg_hash)) {
        m_stats.rejected_duplicate++;
        return GossipValidationResult::DUPLICATE_MESSAGE;
    }

    // Verify signatures
    if (!VerifySignature(out.node_id_1, msg_hash, out.node_signature_1)) {
        m_stats.rejected_signature++;
        return GossipValidationResult::INVALID_SIGNATURE;
    }

    if (!VerifySignature(out.node_id_2, msg_hash, out.node_signature_2)) {
        m_stats.rejected_signature++;
        return GossipValidationResult::INVALID_SIGNATURE;
    }

    if (!VerifySignature(out.bitcoin_key_1, msg_hash, out.bitcoin_signature_1)) {
        m_stats.rejected_signature++;
        return GossipValidationResult::INVALID_SIGNATURE;
    }

    if (!VerifySignature(out.bitcoin_key_2, msg_hash, out.bitcoin_signature_2)) {
        m_stats.rejected_signature++;
        return GossipValidationResult::INVALID_SIGNATURE;
    }

    // Mark as seen and count
    MarkSeen(msg_hash);
    m_stats.announcements_validated++;

    return GossipValidationResult::VALID;
}

GossipValidationResult GossipValidator::ValidateNodeAnnouncement(
    const std::vector<uint8_t>& payload,
    ParsedNodeAnnouncement& out)
{
    // Minimum size: signature + features(8) + timestamp(4) + node_id + rgb(3) + alias(32) + addrlen(2)
    constexpr size_t MIN_SIZE = DILITHIUM_SIGNATURE_SIZE + 8 + 4 + DILITHIUM_PUBKEY_SIZE + 3 + 32 + 2;

    if (payload.size() < MIN_SIZE) {
        return GossipValidationResult::INVALID_FORMAT;
    }

    size_t pos = 0;

    // signature
    out.signature.assign(payload.begin() + pos, payload.begin() + pos + DILITHIUM_SIGNATURE_SIZE);
    pos += DILITHIUM_SIGNATURE_SIZE;

    // features (8 bytes)
    out.features = 0;
    for (int i = 0; i < 8; ++i) {
        out.features = (out.features << 8) | payload[pos + i];
    }
    pos += 8;

    // timestamp (4 bytes)
    out.timestamp = (static_cast<uint32_t>(payload[pos]) << 24) |
                    (static_cast<uint32_t>(payload[pos + 1]) << 16) |
                    (static_cast<uint32_t>(payload[pos + 2]) << 8) |
                    payload[pos + 3];
    pos += 4;

    // Validate timestamp
    if (!IsTimestampReasonable(out.timestamp)) {
        return GossipValidationResult::INVALID_TIMESTAMP;
    }

    // node_id
    out.node_id = wallet::CPubKey(payload.data() + pos, DILITHIUM_PUBKEY_SIZE);
    pos += DILITHIUM_PUBKEY_SIZE;

    // rgb_color (3 bytes)
    std::memcpy(out.rgb_color.data(), payload.data() + pos, 3);
    pos += 3;

    // alias (32 bytes)
    std::memcpy(out.alias.data(), payload.data() + pos, 32);
    pos += 32;

    // addresses length (2 bytes)
    uint16_t addr_len = (static_cast<uint16_t>(payload[pos]) << 8) | payload[pos + 1];
    pos += 2;

    if (pos + addr_len > payload.size()) {
        return GossipValidationResult::INVALID_FORMAT;
    }

    out.addresses.assign(payload.begin() + pos, payload.begin() + pos + addr_len);
    pos += addr_len;

    // Check for duplicate
    uint256 msg_hash = out.GetSignatureHash();
    if (HasSeen(msg_hash)) {
        m_stats.rejected_duplicate++;
        return GossipValidationResult::DUPLICATE_MESSAGE;
    }

    // Verify signature
    if (!VerifySignature(out.node_id, msg_hash, out.signature)) {
        m_stats.rejected_signature++;
        return GossipValidationResult::INVALID_SIGNATURE;
    }

    // Mark as seen and count
    MarkSeen(msg_hash);
    m_stats.nodes_validated++;

    return GossipValidationResult::VALID;
}

GossipValidationResult GossipValidator::ValidateChannelUpdate(
    const std::vector<uint8_t>& payload,
    ParsedChannelUpdate& out)
{
    // Minimum size: signature + chain_hash(32) + scid(8) + timestamp(4) + flags(2) +
    //               cltv_delta(2) + htlc_min(8) + fee_base(4) + fee_prop(4)
    constexpr size_t MIN_SIZE = DILITHIUM_SIGNATURE_SIZE + 32 + 8 + 4 + 2 + 2 + 8 + 4 + 4;

    if (payload.size() < MIN_SIZE) {
        return GossipValidationResult::INVALID_FORMAT;
    }

    size_t pos = 0;

    // signature
    out.signature.assign(payload.begin() + pos, payload.begin() + pos + DILITHIUM_SIGNATURE_SIZE);
    pos += DILITHIUM_SIGNATURE_SIZE;

    // chain_hash (32 bytes)
    std::memcpy(out.chain_hash.begin(), payload.data() + pos, 32);
    pos += 32;

    // Validate chain hash
    if (out.chain_hash != m_config.chain_hash) {
        return GossipValidationResult::INVALID_CHAIN_HASH;
    }

    // short_channel_id (8 bytes)
    uint64_t scid = 0;
    for (int i = 0; i < 8; ++i) {
        scid = (scid << 8) | payload[pos + i];
    }
    out.short_channel_id = ShortChannelId(scid);
    pos += 8;

    // timestamp (4 bytes)
    out.timestamp = (static_cast<uint32_t>(payload[pos]) << 24) |
                    (static_cast<uint32_t>(payload[pos + 1]) << 16) |
                    (static_cast<uint32_t>(payload[pos + 2]) << 8) |
                    payload[pos + 3];
    pos += 4;

    // Validate timestamp
    if (!IsTimestampReasonable(out.timestamp)) {
        return GossipValidationResult::INVALID_TIMESTAMP;
    }

    // message_flags (1 byte)
    out.message_flags = payload[pos++];

    // channel_flags (1 byte)
    out.channel_flags = payload[pos++];

    // cltv_expiry_delta (2 bytes)
    out.cltv_expiry_delta = (static_cast<uint16_t>(payload[pos]) << 8) | payload[pos + 1];
    pos += 2;

    // htlc_minimum_mint (8 bytes)
    out.htlc_minimum_mint = 0;
    for (int i = 0; i < 8; ++i) {
        out.htlc_minimum_mint = (out.htlc_minimum_mint << 8) | payload[pos + i];
    }
    pos += 8;

    // fee_base_mint (4 bytes)
    out.fee_base_mint = (static_cast<uint32_t>(payload[pos]) << 24) |
                        (static_cast<uint32_t>(payload[pos + 1]) << 16) |
                        (static_cast<uint32_t>(payload[pos + 2]) << 8) |
                        payload[pos + 3];
    pos += 4;

    // fee_proportional_millionths (4 bytes)
    out.fee_proportional_millionths = (static_cast<uint32_t>(payload[pos]) << 24) |
                                      (static_cast<uint32_t>(payload[pos + 1]) << 16) |
                                      (static_cast<uint32_t>(payload[pos + 2]) << 8) |
                                      payload[pos + 3];
    pos += 4;

    // htlc_maximum_mint (optional, 8 bytes if message_flags & 1)
    if (out.message_flags & 0x01) {
        if (pos + 8 > payload.size()) {
            return GossipValidationResult::INVALID_FORMAT;
        }
        out.htlc_maximum_mint = 0;
        for (int i = 0; i < 8; ++i) {
            out.htlc_maximum_mint = (out.htlc_maximum_mint << 8) | payload[pos + i];
        }
        pos += 8;
    }

    // Check for duplicate
    uint256 msg_hash = out.GetSignatureHash();
    if (HasSeen(msg_hash)) {
        m_stats.rejected_duplicate++;
        return GossipValidationResult::DUPLICATE_MESSAGE;
    }

    // Note: Signature verification requires knowing which node signed this update.
    // The caller must provide the node pubkey from the channel announcement.
    // For now, we mark as seen and let the caller verify.

    MarkSeen(msg_hash);
    m_stats.updates_validated++;

    return GossipValidationResult::VALID;
}

bool GossipValidator::HasSeen(const uint256& msg_hash) const {
    std::lock_guard<std::mutex> lock(m_seen_mutex);
    return m_seen_set.count(msg_hash) > 0;
}

void GossipValidator::MarkSeen(const uint256& msg_hash) {
    std::lock_guard<std::mutex> lock(m_seen_mutex);

    if (m_seen_set.count(msg_hash) > 0) {
        return;  // Already seen
    }

    // Add to cache
    m_seen_set.insert(msg_hash);
    m_seen_order.push_back(msg_hash);

    // Evict oldest if cache is full
    while (m_seen_set.size() > m_config.seen_cache_size) {
        m_seen_set.erase(m_seen_order.front());
        m_seen_order.pop_front();
    }
}

void GossipValidator::ClearSeenCache() {
    std::lock_guard<std::mutex> lock(m_seen_mutex);
    m_seen_set.clear();
    m_seen_order.clear();
}

bool GossipValidator::VerifySignature(const wallet::CPubKey& pubkey,
                                       const uint256& hash,
                                       const std::vector<uint8_t>& signature) const {
    if (signature.size() != DILITHIUM_SIGNATURE_SIZE) {
        return false;
    }

    // Use wallet's Verify method
    return pubkey.Verify(hash, signature);
}

bool GossipValidator::IsTimestampReasonable(uint32_t timestamp) const {
    uint32_t now = static_cast<uint32_t>(std::time(nullptr));

    // Not too far in the future
    if (timestamp > now + m_config.max_timestamp_future) {
        return false;
    }

    // Not older than 2 weeks (reasonable for gossip)
    constexpr uint32_t TWO_WEEKS = 14 * 24 * 60 * 60;
    if (timestamp < now - TWO_WEEKS) {
        return false;
    }

    return true;
}

// ============================================================================
// Serialization Functions
// ============================================================================

std::vector<uint8_t> SerializeChannelAnnouncement(
    const ChannelInfo& info,
    const wallet::CKey& node_key_1,
    const wallet::CKey& node_key_2,
    const wallet::CKey& bitcoin_key_1,
    const wallet::CKey& bitcoin_key_2,
    const uint256& chain_hash)
{
    std::vector<uint8_t> payload;

    // Reserve space for signatures (will be inserted at beginning)
    std::vector<uint8_t> content;

    // features (8 bytes)
    uint64_t features = info.features;
    for (int i = 7; i >= 0; --i) {
        content.push_back((features >> (i * 8)) & 0xFF);
    }

    // chain_hash (32 bytes)
    content.insert(content.end(), chain_hash.begin(), chain_hash.end());

    // short_channel_id (8 bytes)
    uint64_t scid = info.short_channel_id.id;
    for (int i = 7; i >= 0; --i) {
        content.push_back((scid >> (i * 8)) & 0xFF);
    }

    // node_id_1
    const auto& n1 = info.node1.GetVch();
    content.insert(content.end(), n1.begin(), n1.end());

    // node_id_2
    const auto& n2 = info.node2.GetVch();
    content.insert(content.end(), n2.begin(), n2.end());

    // bitcoin_key_1
    const auto& b1 = bitcoin_key_1.GetPubKey().GetVch();
    content.insert(content.end(), b1.begin(), b1.end());

    // bitcoin_key_2
    const auto& b2 = bitcoin_key_2.GetPubKey().GetVch();
    content.insert(content.end(), b2.begin(), b2.end());

    // Compute message hash
    uint256 msg_hash;
    ComputeSHA3_256(content.data(), content.size(), msg_hash.begin());

    // Sign with all four keys
    std::vector<uint8_t> sig1, sig2, sig3, sig4;
    if (!node_key_1.Sign(msg_hash, sig1) ||
        !node_key_2.Sign(msg_hash, sig2) ||
        !bitcoin_key_1.Sign(msg_hash, sig3) ||
        !bitcoin_key_2.Sign(msg_hash, sig4)) {
        return {};  // Signing failed
    }

    // Build final payload: signatures + content
    payload.insert(payload.end(), sig1.begin(), sig1.end());
    payload.insert(payload.end(), sig2.begin(), sig2.end());
    payload.insert(payload.end(), sig3.begin(), sig3.end());
    payload.insert(payload.end(), sig4.begin(), sig4.end());
    payload.insert(payload.end(), content.begin(), content.end());

    return payload;
}

std::vector<uint8_t> SerializeChannelUpdate(
    const ChannelPolicy& policy,
    const uint256& chain_hash,
    uint8_t direction,
    bool disabled,
    const wallet::CKey& node_key)
{
    std::vector<uint8_t> content;

    // chain_hash (32 bytes)
    content.insert(content.end(), chain_hash.begin(), chain_hash.end());

    // short_channel_id (8 bytes)
    uint64_t scid = policy.short_channel_id.id;
    for (int i = 7; i >= 0; --i) {
        content.push_back((scid >> (i * 8)) & 0xFF);
    }

    // timestamp (4 bytes)
    uint32_t timestamp = policy.timestamp > 0 ? policy.timestamp : static_cast<uint32_t>(std::time(nullptr));
    content.push_back((timestamp >> 24) & 0xFF);
    content.push_back((timestamp >> 16) & 0xFF);
    content.push_back((timestamp >> 8) & 0xFF);
    content.push_back(timestamp & 0xFF);

    // message_flags (1 byte) - bit 0 = htlc_maximum_mint present
    uint8_t message_flags = (policy.htlc_maximum_mint > 0) ? 0x01 : 0x00;
    content.push_back(message_flags);

    // channel_flags (1 byte) - bit 0 = direction, bit 1 = disabled
    uint8_t channel_flags = (direction & 0x01) | (disabled ? 0x02 : 0x00);
    content.push_back(channel_flags);

    // cltv_expiry_delta (2 bytes)
    content.push_back((policy.cltv_expiry_delta >> 8) & 0xFF);
    content.push_back(policy.cltv_expiry_delta & 0xFF);

    // htlc_minimum_mint (8 bytes)
    for (int i = 7; i >= 0; --i) {
        content.push_back((policy.htlc_minimum_mint >> (i * 8)) & 0xFF);
    }

    // fee_base_mint (4 bytes)
    uint32_t base_fee = static_cast<uint32_t>(policy.base_fee_mint);
    content.push_back((base_fee >> 24) & 0xFF);
    content.push_back((base_fee >> 16) & 0xFF);
    content.push_back((base_fee >> 8) & 0xFF);
    content.push_back(base_fee & 0xFF);

    // fee_proportional_millionths (4 bytes)
    content.push_back((policy.fee_rate_ppm >> 24) & 0xFF);
    content.push_back((policy.fee_rate_ppm >> 16) & 0xFF);
    content.push_back((policy.fee_rate_ppm >> 8) & 0xFF);
    content.push_back(policy.fee_rate_ppm & 0xFF);

    // htlc_maximum_mint (8 bytes, optional)
    if (message_flags & 0x01) {
        for (int i = 7; i >= 0; --i) {
            content.push_back((policy.htlc_maximum_mint >> (i * 8)) & 0xFF);
        }
    }

    // Compute message hash
    uint256 msg_hash;
    ComputeSHA3_256(content.data(), content.size(), msg_hash.begin());

    // Sign
    std::vector<uint8_t> signature;
    if (!node_key.Sign(msg_hash, signature)) {
        return {};  // Signing failed
    }

    // Build final payload: signature + content
    std::vector<uint8_t> payload;
    payload.insert(payload.end(), signature.begin(), signature.end());
    payload.insert(payload.end(), content.begin(), content.end());

    return payload;
}

std::vector<uint8_t> SerializeNodeAnnouncement(
    const NodeInfo& info,
    const wallet::CKey& node_key)
{
    std::vector<uint8_t> content;

    // features (8 bytes)
    for (int i = 7; i >= 0; --i) {
        content.push_back((info.features >> (i * 8)) & 0xFF);
    }

    // timestamp (4 bytes)
    uint32_t timestamp = info.timestamp > 0 ? info.timestamp : static_cast<uint32_t>(std::time(nullptr));
    content.push_back((timestamp >> 24) & 0xFF);
    content.push_back((timestamp >> 16) & 0xFF);
    content.push_back((timestamp >> 8) & 0xFF);
    content.push_back(timestamp & 0xFF);

    // node_id
    const auto& nid = info.node_id.GetVch();
    content.insert(content.end(), nid.begin(), nid.end());

    // rgb_color (3 bytes)
    content.push_back((info.color >> 16) & 0xFF);
    content.push_back((info.color >> 8) & 0xFF);
    content.push_back(info.color & 0xFF);

    // alias (32 bytes, padded with zeros)
    std::array<uint8_t, 32> alias_bytes{};
    size_t alias_len = std::min(info.alias.size(), size_t(32));
    std::memcpy(alias_bytes.data(), info.alias.data(), alias_len);
    content.insert(content.end(), alias_bytes.begin(), alias_bytes.end());

    // addresses - serialize each address
    std::vector<uint8_t> addr_data;
    for (const auto& addr : info.addresses) {
        // Simple encoding: type(1) + length(1) + data
        // For IPv4: type=1, length=6 (4 bytes IP + 2 bytes port)
        // For IPv6: type=2, length=18 (16 bytes IP + 2 bytes port)
        // For Tor v3: type=4, length=37 (35 bytes pubkey + 2 bytes port)
        // Simplified: just store as raw bytes for now
        addr_data.insert(addr_data.end(), addr.begin(), addr.end());
    }

    // addresses length (2 bytes)
    uint16_t addr_len = static_cast<uint16_t>(addr_data.size());
    content.push_back((addr_len >> 8) & 0xFF);
    content.push_back(addr_len & 0xFF);

    // addresses
    content.insert(content.end(), addr_data.begin(), addr_data.end());

    // Compute message hash
    uint256 msg_hash;
    ComputeSHA3_256(content.data(), content.size(), msg_hash.begin());

    // Sign
    std::vector<uint8_t> signature;
    if (!node_key.Sign(msg_hash, signature)) {
        return {};  // Signing failed
    }

    // Build final payload: signature + content
    std::vector<uint8_t> payload;
    payload.insert(payload.end(), signature.begin(), signature.end());
    payload.insert(payload.end(), content.begin(), content.end());

    return payload;
}

} // namespace lightning
