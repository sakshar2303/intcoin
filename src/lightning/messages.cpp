// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <lightning/messages.h>

#include <cstring>

namespace lightning {

// ============================================================================
// Helper Functions
// ============================================================================

namespace {

void WriteU16BE(std::vector<uint8_t>& out, uint16_t val) {
    out.push_back((val >> 8) & 0xFF);
    out.push_back(val & 0xFF);
}

void WriteU32BE(std::vector<uint8_t>& out, uint32_t val) {
    out.push_back((val >> 24) & 0xFF);
    out.push_back((val >> 16) & 0xFF);
    out.push_back((val >> 8) & 0xFF);
    out.push_back(val & 0xFF);
}

void WriteU64BE(std::vector<uint8_t>& out, uint64_t val) {
    for (int i = 7; i >= 0; --i) {
        out.push_back((val >> (i * 8)) & 0xFF);
    }
}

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

void WriteVarInt(std::vector<uint8_t>& out, uint64_t val) {
    // BigSize encoding per BOLT #1
    if (val < 0xFD) {
        out.push_back(static_cast<uint8_t>(val));
    } else if (val < 0x10000) {
        out.push_back(0xFD);
        WriteU16BE(out, static_cast<uint16_t>(val));
    } else if (val < 0x100000000ULL) {
        out.push_back(0xFE);
        WriteU32BE(out, static_cast<uint32_t>(val));
    } else {
        out.push_back(0xFF);
        WriteU64BE(out, val);
    }
}

std::pair<uint64_t, size_t> ReadVarInt(const uint8_t* data, size_t len) {
    if (len < 1) return {0, 0};

    uint8_t first = data[0];
    if (first < 0xFD) {
        return {first, 1};
    } else if (first == 0xFD && len >= 3) {
        return {ReadU16BE(data + 1), 3};
    } else if (first == 0xFE && len >= 5) {
        return {ReadU32BE(data + 1), 5};
    } else if (first == 0xFF && len >= 9) {
        return {ReadU64BE(data + 1), 9};
    }
    return {0, 0};
}

} // anonymous namespace

// ============================================================================
// Features
// ============================================================================

void Features::SetFeature(FeatureBit bit, bool compulsory) {
    uint16_t bitNum = static_cast<uint16_t>(bit);
    if (!compulsory) {
        bitNum += 1;  // Optional features are odd-numbered
    }

    size_t byteIdx = bitNum / 8;
    uint8_t bitMask = 1 << (bitNum % 8);

    if (byteIdx >= m_flags.size()) {
        m_flags.resize(byteIdx + 1, 0);
    }
    m_flags[byteIdx] |= bitMask;
}

bool Features::HasFeature(FeatureBit bit) const {
    return HasCompulsory(bit) || HasOptional(bit);
}

bool Features::HasCompulsory(FeatureBit bit) const {
    uint16_t bitNum = static_cast<uint16_t>(bit);
    size_t byteIdx = bitNum / 8;
    if (byteIdx >= m_flags.size()) return false;
    return (m_flags[byteIdx] & (1 << (bitNum % 8))) != 0;
}

bool Features::HasOptional(FeatureBit bit) const {
    uint16_t bitNum = static_cast<uint16_t>(bit) + 1;
    size_t byteIdx = bitNum / 8;
    if (byteIdx >= m_flags.size()) return false;
    return (m_flags[byteIdx] & (1 << (bitNum % 8))) != 0;
}

bool Features::IsCompatible(const Features& other) const {
    // Check that we support all their compulsory features
    for (size_t i = 0; i < other.m_flags.size(); ++i) {
        uint8_t their_flags = other.m_flags[i];
        // Check even bits (compulsory)
        for (int bit = 0; bit < 8; bit += 2) {
            if (their_flags & (1 << bit)) {
                // They require this feature
                size_t byteIdx = i;
                if (byteIdx >= m_flags.size()) return false;
                // We must support it (either compulsory or optional)
                if (!(m_flags[byteIdx] & (3 << bit))) return false;
            }
        }
    }
    return true;
}

std::vector<uint8_t> Features::Serialize() const {
    return m_flags;
}

Features Features::Deserialize(const std::vector<uint8_t>& data) {
    Features f;
    f.m_flags = data;
    return f;
}

Features Features::Default() {
    Features f;
    f.SetFeature(FeatureBit::OPTION_DATA_LOSS_PROTECT, false);
    f.SetFeature(FeatureBit::OPTION_STATIC_REMOTEKEY, false);
    f.SetFeature(FeatureBit::VAR_ONION_OPTIN, false);
    f.SetFeature(FeatureBit::PAYMENT_SECRET, false);
    return f;
}

// ============================================================================
// Init Message
// ============================================================================

std::vector<uint8_t> InitMessage::Serialize() const {
    std::vector<uint8_t> out;
    WriteU16BE(out, static_cast<uint16_t>(MessageType::INIT));

    // Global features length + data
    auto gf = global_features.Serialize();
    WriteU16BE(out, static_cast<uint16_t>(gf.size()));
    out.insert(out.end(), gf.begin(), gf.end());

    // Features length + data
    auto f = features.Serialize();
    WriteU16BE(out, static_cast<uint16_t>(f.size()));
    out.insert(out.end(), f.begin(), f.end());

    // TLV extension
    out.insert(out.end(), init_tlv.begin(), init_tlv.end());

    return out;
}

bool InitMessage::Deserialize(const std::vector<uint8_t>& data) {
    if (data.size() < 4) return false;

    size_t pos = 0;

    // Global features
    uint16_t gflen = ReadU16BE(data.data() + pos);
    pos += 2;
    if (pos + gflen > data.size()) return false;
    global_features = Features::Deserialize(
        std::vector<uint8_t>(data.begin() + pos, data.begin() + pos + gflen));
    pos += gflen;

    // Features
    if (pos + 2 > data.size()) return false;
    uint16_t flen = ReadU16BE(data.data() + pos);
    pos += 2;
    if (pos + flen > data.size()) return false;
    features = Features::Deserialize(
        std::vector<uint8_t>(data.begin() + pos, data.begin() + pos + flen));
    pos += flen;

    // TLV extension (rest of message)
    if (pos < data.size()) {
        init_tlv.assign(data.begin() + pos, data.end());
    }

    return true;
}

// ============================================================================
// Error Message
// ============================================================================

std::vector<uint8_t> ErrorMessage::Serialize() const {
    std::vector<uint8_t> out;
    WriteU16BE(out, static_cast<uint16_t>(MessageType::ERROR));
    out.insert(out.end(), channel_id.id.begin(), channel_id.id.end());
    WriteU16BE(out, static_cast<uint16_t>(message.size()));
    out.insert(out.end(), message.begin(), message.end());
    return out;
}

bool ErrorMessage::Deserialize(const std::vector<uint8_t>& data) {
    if (data.size() < 34) return false;
    std::memcpy(channel_id.id.data(), data.data(), 32);
    uint16_t len = ReadU16BE(data.data() + 32);
    if (data.size() < 34 + len) return false;
    message.assign(data.begin() + 34, data.begin() + 34 + len);
    return true;
}

// ============================================================================
// Ping/Pong Messages
// ============================================================================

std::vector<uint8_t> PingMessage::Serialize() const {
    std::vector<uint8_t> out;
    WriteU16BE(out, static_cast<uint16_t>(MessageType::PING));
    WriteU16BE(out, num_pong_bytes);
    WriteU16BE(out, static_cast<uint16_t>(ignored.size()));
    out.insert(out.end(), ignored.begin(), ignored.end());
    return out;
}

bool PingMessage::Deserialize(const std::vector<uint8_t>& data) {
    if (data.size() < 4) return false;
    num_pong_bytes = ReadU16BE(data.data());
    uint16_t len = ReadU16BE(data.data() + 2);
    if (data.size() < 4 + len) return false;
    ignored.assign(data.begin() + 4, data.begin() + 4 + len);
    return true;
}

std::vector<uint8_t> PongMessage::Serialize() const {
    std::vector<uint8_t> out;
    WriteU16BE(out, static_cast<uint16_t>(MessageType::PONG));
    WriteU16BE(out, static_cast<uint16_t>(ignored.size()));
    out.insert(out.end(), ignored.begin(), ignored.end());
    return out;
}

bool PongMessage::Deserialize(const std::vector<uint8_t>& data) {
    if (data.size() < 2) return false;
    uint16_t len = ReadU16BE(data.data());
    if (data.size() < 2 + len) return false;
    ignored.assign(data.begin() + 2, data.begin() + 2 + len);
    return true;
}

// ============================================================================
// Warning Message
// ============================================================================

std::vector<uint8_t> WarningMessage::Serialize() const {
    std::vector<uint8_t> out;
    WriteU16BE(out, static_cast<uint16_t>(MessageType::WARNING));
    out.insert(out.end(), channel_id.id.begin(), channel_id.id.end());
    WriteU16BE(out, static_cast<uint16_t>(message.size()));
    out.insert(out.end(), message.begin(), message.end());
    return out;
}

bool WarningMessage::Deserialize(const std::vector<uint8_t>& data) {
    if (data.size() < 34) return false;
    std::memcpy(channel_id.id.data(), data.data(), 32);
    uint16_t len = ReadU16BE(data.data() + 32);
    if (data.size() < 34 + len) return false;
    message.assign(data.begin() + 34, data.begin() + 34 + len);
    return true;
}

// ============================================================================
// Stub implementations for remaining messages
// ============================================================================

// Dilithium5 pubkey size constant
constexpr size_t DILITHIUM_PUBKEY_SIZE = 2592;

// OpenChannelMessage
std::vector<uint8_t> OpenChannelMessage::Serialize() const {
    std::vector<uint8_t> out;
    WriteU16BE(out, static_cast<uint16_t>(MessageType::OPEN_CHANNEL));

    // chain_hash (32)
    out.insert(out.end(), chain_hash.begin(), chain_hash.end());

    // temporary_channel_id (32)
    out.insert(out.end(), temporary_channel_id.id.begin(), temporary_channel_id.id.end());

    // Amounts and parameters
    WriteU64BE(out, funding_mint);
    WriteU64BE(out, push_mint);
    WriteU64BE(out, dust_limit_mint);
    WriteU64BE(out, max_htlc_value_in_flight_mint);
    WriteU64BE(out, channel_reserve_mint);
    WriteU64BE(out, htlc_minimum_mint);
    WriteU32BE(out, feerate_per_kw);
    WriteU16BE(out, to_self_delay);
    WriteU16BE(out, max_accepted_htlcs);

    // Serialize Dilithium5 pubkeys (5 x 2592 bytes)
    auto serializePubkey = [&out](const wallet::CPubKey& pubkey) {
        if (pubkey.IsValid() && pubkey.size() == DILITHIUM_PUBKEY_SIZE) {
            out.insert(out.end(), pubkey.begin(), pubkey.end());
        } else {
            // Pad with zeros if invalid
            out.resize(out.size() + DILITHIUM_PUBKEY_SIZE, 0);
        }
    };

    serializePubkey(funding_pubkey);
    serializePubkey(revocation_basepoint);
    serializePubkey(payment_basepoint);
    serializePubkey(delayed_payment_basepoint);
    serializePubkey(htlc_basepoint);

    // first_per_commitment_point (32)
    out.insert(out.end(), first_per_commitment_point.begin(), first_per_commitment_point.end());

    // channel_flags (1)
    out.push_back(channel_flags);

    return out;
}

bool OpenChannelMessage::Deserialize(const std::vector<uint8_t>& data) {
    // Minimum size: 32 + 32 + 8*6 + 4 + 2 + 2 + 5*2592 + 32 + 1
    constexpr size_t MIN_SIZE = 32 + 32 + 48 + 4 + 4 + 5 * DILITHIUM_PUBKEY_SIZE + 32 + 1;
    if (data.size() < MIN_SIZE) return false;

    size_t pos = 0;

    // chain_hash (32)
    std::memcpy(chain_hash.data(), data.data() + pos, 32);
    pos += 32;

    // temporary_channel_id (32)
    std::memcpy(temporary_channel_id.id.data(), data.data() + pos, 32);
    pos += 32;

    // Amounts and parameters
    funding_mint = ReadU64BE(data.data() + pos); pos += 8;
    push_mint = ReadU64BE(data.data() + pos); pos += 8;
    dust_limit_mint = ReadU64BE(data.data() + pos); pos += 8;
    max_htlc_value_in_flight_mint = ReadU64BE(data.data() + pos); pos += 8;
    channel_reserve_mint = ReadU64BE(data.data() + pos); pos += 8;
    htlc_minimum_mint = ReadU64BE(data.data() + pos); pos += 8;
    feerate_per_kw = ReadU32BE(data.data() + pos); pos += 4;
    to_self_delay = ReadU16BE(data.data() + pos); pos += 2;
    max_accepted_htlcs = ReadU16BE(data.data() + pos); pos += 2;

    // Deserialize Dilithium5 pubkeys
    funding_pubkey = wallet::CPubKey(data.data() + pos, DILITHIUM_PUBKEY_SIZE);
    pos += DILITHIUM_PUBKEY_SIZE;
    revocation_basepoint = wallet::CPubKey(data.data() + pos, DILITHIUM_PUBKEY_SIZE);
    pos += DILITHIUM_PUBKEY_SIZE;
    payment_basepoint = wallet::CPubKey(data.data() + pos, DILITHIUM_PUBKEY_SIZE);
    pos += DILITHIUM_PUBKEY_SIZE;
    delayed_payment_basepoint = wallet::CPubKey(data.data() + pos, DILITHIUM_PUBKEY_SIZE);
    pos += DILITHIUM_PUBKEY_SIZE;
    htlc_basepoint = wallet::CPubKey(data.data() + pos, DILITHIUM_PUBKEY_SIZE);
    pos += DILITHIUM_PUBKEY_SIZE;

    // first_per_commitment_point (32)
    std::memcpy(first_per_commitment_point.data(), data.data() + pos, 32);
    pos += 32;

    // channel_flags (1)
    channel_flags = data[pos];

    return true;
}

// AcceptChannelMessage
std::vector<uint8_t> AcceptChannelMessage::Serialize() const {
    std::vector<uint8_t> out;
    WriteU16BE(out, static_cast<uint16_t>(MessageType::ACCEPT_CHANNEL));

    // temporary_channel_id (32)
    out.insert(out.end(), temporary_channel_id.id.begin(), temporary_channel_id.id.end());

    // Parameters
    WriteU64BE(out, dust_limit_mint);
    WriteU64BE(out, max_htlc_value_in_flight_mint);
    WriteU64BE(out, channel_reserve_mint);
    WriteU64BE(out, htlc_minimum_mint);
    WriteU32BE(out, minimum_depth);
    WriteU16BE(out, to_self_delay);
    WriteU16BE(out, max_accepted_htlcs);

    // Serialize Dilithium5 pubkeys (5 x 2592 bytes)
    auto serializePubkey = [&out](const wallet::CPubKey& pubkey) {
        if (pubkey.IsValid() && pubkey.size() == DILITHIUM_PUBKEY_SIZE) {
            out.insert(out.end(), pubkey.begin(), pubkey.end());
        } else {
            // Pad with zeros if invalid
            out.resize(out.size() + DILITHIUM_PUBKEY_SIZE, 0);
        }
    };

    serializePubkey(funding_pubkey);
    serializePubkey(revocation_basepoint);
    serializePubkey(payment_basepoint);
    serializePubkey(delayed_payment_basepoint);
    serializePubkey(htlc_basepoint);

    // first_per_commitment_point (32)
    out.insert(out.end(), first_per_commitment_point.begin(), first_per_commitment_point.end());

    return out;
}

bool AcceptChannelMessage::Deserialize(const std::vector<uint8_t>& data) {
    // Minimum size: 32 + 8*4 + 4 + 2 + 2 + 5*2592 + 32
    constexpr size_t MIN_SIZE = 32 + 32 + 4 + 4 + 5 * DILITHIUM_PUBKEY_SIZE + 32;
    if (data.size() < MIN_SIZE) return false;

    size_t pos = 0;

    // temporary_channel_id (32)
    std::memcpy(temporary_channel_id.id.data(), data.data() + pos, 32);
    pos += 32;

    // Parameters
    dust_limit_mint = ReadU64BE(data.data() + pos); pos += 8;
    max_htlc_value_in_flight_mint = ReadU64BE(data.data() + pos); pos += 8;
    channel_reserve_mint = ReadU64BE(data.data() + pos); pos += 8;
    htlc_minimum_mint = ReadU64BE(data.data() + pos); pos += 8;
    minimum_depth = ReadU32BE(data.data() + pos); pos += 4;
    to_self_delay = ReadU16BE(data.data() + pos); pos += 2;
    max_accepted_htlcs = ReadU16BE(data.data() + pos); pos += 2;

    // Deserialize Dilithium5 pubkeys
    funding_pubkey = wallet::CPubKey(data.data() + pos, DILITHIUM_PUBKEY_SIZE);
    pos += DILITHIUM_PUBKEY_SIZE;
    revocation_basepoint = wallet::CPubKey(data.data() + pos, DILITHIUM_PUBKEY_SIZE);
    pos += DILITHIUM_PUBKEY_SIZE;
    payment_basepoint = wallet::CPubKey(data.data() + pos, DILITHIUM_PUBKEY_SIZE);
    pos += DILITHIUM_PUBKEY_SIZE;
    delayed_payment_basepoint = wallet::CPubKey(data.data() + pos, DILITHIUM_PUBKEY_SIZE);
    pos += DILITHIUM_PUBKEY_SIZE;
    htlc_basepoint = wallet::CPubKey(data.data() + pos, DILITHIUM_PUBKEY_SIZE);
    pos += DILITHIUM_PUBKEY_SIZE;

    // first_per_commitment_point (32)
    std::memcpy(first_per_commitment_point.data(), data.data() + pos, 32);

    return true;
}

// FundingCreatedMessage
std::vector<uint8_t> FundingCreatedMessage::Serialize() const {
    std::vector<uint8_t> out;
    WriteU16BE(out, static_cast<uint16_t>(MessageType::FUNDING_CREATED));
    out.insert(out.end(), temporary_channel_id.id.begin(), temporary_channel_id.id.end());
    out.insert(out.end(), funding_txid.begin(), funding_txid.end());
    WriteU16BE(out, funding_output_index);
    WriteU16BE(out, static_cast<uint16_t>(signature.size()));
    out.insert(out.end(), signature.begin(), signature.end());
    return out;
}

bool FundingCreatedMessage::Deserialize(const std::vector<uint8_t>& data) {
    if (data.size() < 66) return false;
    std::memcpy(temporary_channel_id.id.data(), data.data(), 32);
    std::memcpy(funding_txid.data(), data.data() + 32, 32);
    funding_output_index = ReadU16BE(data.data() + 64);
    return true;
}

// FundingSignedMessage
std::vector<uint8_t> FundingSignedMessage::Serialize() const {
    std::vector<uint8_t> out;
    WriteU16BE(out, static_cast<uint16_t>(MessageType::FUNDING_SIGNED));
    out.insert(out.end(), channel_id.id.begin(), channel_id.id.end());
    WriteU16BE(out, static_cast<uint16_t>(signature.size()));
    out.insert(out.end(), signature.begin(), signature.end());
    return out;
}

bool FundingSignedMessage::Deserialize(const std::vector<uint8_t>& data) {
    if (data.size() < 32) return false;
    std::memcpy(channel_id.id.data(), data.data(), 32);
    return true;
}

// ChannelReadyMessage
std::vector<uint8_t> ChannelReadyMessage::Serialize() const {
    std::vector<uint8_t> out;
    WriteU16BE(out, static_cast<uint16_t>(MessageType::CHANNEL_READY));
    out.insert(out.end(), channel_id.id.begin(), channel_id.id.end());
    out.insert(out.end(), second_per_commitment_point.begin(), second_per_commitment_point.end());
    return out;
}

bool ChannelReadyMessage::Deserialize(const std::vector<uint8_t>& data) {
    if (data.size() < 64) return false;
    std::memcpy(channel_id.id.data(), data.data(), 32);
    std::memcpy(second_per_commitment_point.data(), data.data() + 32, 32);
    return true;
}

// ShutdownMessage
std::vector<uint8_t> ShutdownMessage::Serialize() const {
    std::vector<uint8_t> out;
    WriteU16BE(out, static_cast<uint16_t>(MessageType::SHUTDOWN));
    out.insert(out.end(), channel_id.id.begin(), channel_id.id.end());
    WriteU16BE(out, static_cast<uint16_t>(scriptpubkey.size()));
    out.insert(out.end(), scriptpubkey.begin(), scriptpubkey.end());
    return out;
}

bool ShutdownMessage::Deserialize(const std::vector<uint8_t>& data) {
    if (data.size() < 34) return false;
    std::memcpy(channel_id.id.data(), data.data(), 32);
    uint16_t len = ReadU16BE(data.data() + 32);
    if (data.size() < 34 + len) return false;
    scriptpubkey = CScript(data.begin() + 34, data.begin() + 34 + len);
    return true;
}

// ClosingSignedMessage
std::vector<uint8_t> ClosingSignedMessage::Serialize() const {
    std::vector<uint8_t> out;
    WriteU16BE(out, static_cast<uint16_t>(MessageType::CLOSING_SIGNED));
    out.insert(out.end(), channel_id.id.begin(), channel_id.id.end());
    WriteU64BE(out, fee_mint);
    WriteU16BE(out, static_cast<uint16_t>(signature.size()));
    out.insert(out.end(), signature.begin(), signature.end());
    return out;
}

bool ClosingSignedMessage::Deserialize(const std::vector<uint8_t>& data) {
    if (data.size() < 40) return false;
    std::memcpy(channel_id.id.data(), data.data(), 32);
    fee_mint = ReadU64BE(data.data() + 32);
    return true;
}

// UpdateAddHtlcMessage
std::vector<uint8_t> UpdateAddHtlcMessage::Serialize() const {
    std::vector<uint8_t> out;
    WriteU16BE(out, static_cast<uint16_t>(MessageType::UPDATE_ADD_HTLC));
    out.insert(out.end(), channel_id.id.begin(), channel_id.id.end());
    WriteU64BE(out, htlc_id);
    WriteU64BE(out, amount_mint);
    out.insert(out.end(), payment_hash.begin(), payment_hash.end());
    WriteU32BE(out, cltv_expiry);
    out.insert(out.end(), onion_routing_packet.begin(), onion_routing_packet.end());
    return out;
}

bool UpdateAddHtlcMessage::Deserialize(const std::vector<uint8_t>& data) {
    if (data.size() < 84) return false;
    std::memcpy(channel_id.id.data(), data.data(), 32);
    htlc_id = ReadU64BE(data.data() + 32);
    amount_mint = ReadU64BE(data.data() + 40);
    std::memcpy(payment_hash.data(), data.data() + 48, 32);
    cltv_expiry = ReadU32BE(data.data() + 80);
    if (data.size() > 84) {
        onion_routing_packet.assign(data.begin() + 84, data.end());
    }
    return true;
}

// UpdateFulfillHtlcMessage
std::vector<uint8_t> UpdateFulfillHtlcMessage::Serialize() const {
    std::vector<uint8_t> out;
    WriteU16BE(out, static_cast<uint16_t>(MessageType::UPDATE_FULFILL_HTLC));
    out.insert(out.end(), channel_id.id.begin(), channel_id.id.end());
    WriteU64BE(out, htlc_id);
    out.insert(out.end(), payment_preimage.begin(), payment_preimage.end());
    return out;
}

bool UpdateFulfillHtlcMessage::Deserialize(const std::vector<uint8_t>& data) {
    if (data.size() < 72) return false;
    std::memcpy(channel_id.id.data(), data.data(), 32);
    htlc_id = ReadU64BE(data.data() + 32);
    std::memcpy(payment_preimage.data(), data.data() + 40, 32);
    return true;
}

// UpdateFailHtlcMessage
std::vector<uint8_t> UpdateFailHtlcMessage::Serialize() const {
    std::vector<uint8_t> out;
    WriteU16BE(out, static_cast<uint16_t>(MessageType::UPDATE_FAIL_HTLC));
    out.insert(out.end(), channel_id.id.begin(), channel_id.id.end());
    WriteU64BE(out, htlc_id);
    WriteU16BE(out, static_cast<uint16_t>(reason.size()));
    out.insert(out.end(), reason.begin(), reason.end());
    return out;
}

bool UpdateFailHtlcMessage::Deserialize(const std::vector<uint8_t>& data) {
    if (data.size() < 42) return false;
    std::memcpy(channel_id.id.data(), data.data(), 32);
    htlc_id = ReadU64BE(data.data() + 32);
    uint16_t len = ReadU16BE(data.data() + 40);
    if (data.size() < 42 + len) return false;
    reason.assign(data.begin() + 42, data.begin() + 42 + len);
    return true;
}

// UpdateFailMalformedHtlcMessage
std::vector<uint8_t> UpdateFailMalformedHtlcMessage::Serialize() const {
    std::vector<uint8_t> out;
    WriteU16BE(out, static_cast<uint16_t>(MessageType::UPDATE_FAIL_MALFORMED_HTLC));
    out.insert(out.end(), channel_id.id.begin(), channel_id.id.end());
    WriteU64BE(out, htlc_id);
    out.insert(out.end(), sha256_of_onion.begin(), sha256_of_onion.end());
    WriteU16BE(out, failure_code);
    return out;
}

bool UpdateFailMalformedHtlcMessage::Deserialize(const std::vector<uint8_t>& data) {
    if (data.size() < 74) return false;
    std::memcpy(channel_id.id.data(), data.data(), 32);
    htlc_id = ReadU64BE(data.data() + 32);
    std::memcpy(sha256_of_onion.data(), data.data() + 40, 32);
    failure_code = ReadU16BE(data.data() + 72);
    return true;
}

// CommitmentSignedMessage
std::vector<uint8_t> CommitmentSignedMessage::Serialize() const {
    std::vector<uint8_t> out;
    WriteU16BE(out, static_cast<uint16_t>(MessageType::COMMITMENT_SIGNED));
    out.insert(out.end(), channel_id.id.begin(), channel_id.id.end());
    WriteU16BE(out, static_cast<uint16_t>(signature.size()));
    out.insert(out.end(), signature.begin(), signature.end());
    WriteU16BE(out, static_cast<uint16_t>(htlc_signatures.size()));
    for (const auto& sig : htlc_signatures) {
        WriteU16BE(out, static_cast<uint16_t>(sig.size()));
        out.insert(out.end(), sig.begin(), sig.end());
    }
    return out;
}

bool CommitmentSignedMessage::Deserialize(const std::vector<uint8_t>& data) {
    if (data.size() < 36) return false;
    std::memcpy(channel_id.id.data(), data.data(), 32);
    uint16_t sigLen = ReadU16BE(data.data() + 32);
    if (data.size() < 34 + sigLen) return false;
    signature.assign(data.begin() + 34, data.begin() + 34 + sigLen);
    return true;
}

// RevokeAndAckMessage
std::vector<uint8_t> RevokeAndAckMessage::Serialize() const {
    std::vector<uint8_t> out;
    WriteU16BE(out, static_cast<uint16_t>(MessageType::REVOKE_AND_ACK));
    out.insert(out.end(), channel_id.id.begin(), channel_id.id.end());
    out.insert(out.end(), per_commitment_secret.begin(), per_commitment_secret.end());
    out.insert(out.end(), next_per_commitment_point.begin(), next_per_commitment_point.end());
    return out;
}

bool RevokeAndAckMessage::Deserialize(const std::vector<uint8_t>& data) {
    if (data.size() < 96) return false;
    std::memcpy(channel_id.id.data(), data.data(), 32);
    std::memcpy(per_commitment_secret.data(), data.data() + 32, 32);
    std::memcpy(next_per_commitment_point.data(), data.data() + 64, 32);
    return true;
}

// UpdateFeeMessage
std::vector<uint8_t> UpdateFeeMessage::Serialize() const {
    std::vector<uint8_t> out;
    WriteU16BE(out, static_cast<uint16_t>(MessageType::UPDATE_FEE));
    out.insert(out.end(), channel_id.id.begin(), channel_id.id.end());
    WriteU32BE(out, feerate_per_kw);
    return out;
}

bool UpdateFeeMessage::Deserialize(const std::vector<uint8_t>& data) {
    if (data.size() < 36) return false;
    std::memcpy(channel_id.id.data(), data.data(), 32);
    feerate_per_kw = ReadU32BE(data.data() + 32);
    return true;
}

// Gossip messages (BOLT #7)
// Note: Dilithium5 signatures are 4627 bytes, pubkeys are 2592 bytes

std::vector<uint8_t> ChannelAnnouncementMessage::Serialize() const {
    std::vector<uint8_t> out;
    WriteU16BE(out, static_cast<uint16_t>(MessageType::CHANNEL_ANNOUNCEMENT));

    // Signatures (with u16 length prefix each for Dilithium variable-length)
    WriteU16BE(out, static_cast<uint16_t>(node_signature_1.size()));
    out.insert(out.end(), node_signature_1.begin(), node_signature_1.end());
    WriteU16BE(out, static_cast<uint16_t>(node_signature_2.size()));
    out.insert(out.end(), node_signature_2.begin(), node_signature_2.end());
    WriteU16BE(out, static_cast<uint16_t>(bitcoin_signature_1.size()));
    out.insert(out.end(), bitcoin_signature_1.begin(), bitcoin_signature_1.end());
    WriteU16BE(out, static_cast<uint16_t>(bitcoin_signature_2.size()));
    out.insert(out.end(), bitcoin_signature_2.begin(), bitcoin_signature_2.end());

    // Features (with u16 length prefix)
    auto feat = features.Serialize();
    WriteU16BE(out, static_cast<uint16_t>(feat.size()));
    out.insert(out.end(), feat.begin(), feat.end());

    // Fixed fields
    out.insert(out.end(), chain_hash.begin(), chain_hash.end());
    WriteU64BE(out, short_channel_id);

    // Node IDs (Dilithium5 pubkeys)
    WriteU16BE(out, static_cast<uint16_t>(node_id_1.size()));
    out.insert(out.end(), node_id_1.begin(), node_id_1.end());
    WriteU16BE(out, static_cast<uint16_t>(node_id_2.size()));
    out.insert(out.end(), node_id_2.begin(), node_id_2.end());

    // Bitcoin keys (also Dilithium5 pubkeys for INTcoin)
    WriteU16BE(out, static_cast<uint16_t>(bitcoin_key_1.size()));
    out.insert(out.end(), bitcoin_key_1.begin(), bitcoin_key_1.end());
    WriteU16BE(out, static_cast<uint16_t>(bitcoin_key_2.size()));
    out.insert(out.end(), bitcoin_key_2.begin(), bitcoin_key_2.end());

    return out;
}

bool ChannelAnnouncementMessage::Deserialize(const std::vector<uint8_t>& data) {
    size_t pos = 0;

    // Read signatures
    auto read_sig = [&](std::vector<uint8_t>& sig) -> bool {
        if (pos + 2 > data.size()) return false;
        uint16_t len = ReadU16BE(data.data() + pos);
        pos += 2;
        if (pos + len > data.size()) return false;
        sig.assign(data.begin() + pos, data.begin() + pos + len);
        pos += len;
        return true;
    };

    if (!read_sig(node_signature_1)) return false;
    if (!read_sig(node_signature_2)) return false;
    if (!read_sig(bitcoin_signature_1)) return false;
    if (!read_sig(bitcoin_signature_2)) return false;

    // Read features
    if (pos + 2 > data.size()) return false;
    uint16_t feat_len = ReadU16BE(data.data() + pos);
    pos += 2;
    if (pos + feat_len > data.size()) return false;
    features = Features::Deserialize(std::vector<uint8_t>(data.begin() + pos, data.begin() + pos + feat_len));
    pos += feat_len;

    // Read fixed fields
    if (pos + 32 + 8 > data.size()) return false;
    std::memcpy(chain_hash.data(), data.data() + pos, 32);
    pos += 32;
    short_channel_id = ReadU64BE(data.data() + pos);
    pos += 8;

    // Read pubkeys
    auto read_pubkey = [&](wallet::CPubKey& pk) -> bool {
        if (pos + 2 > data.size()) return false;
        uint16_t len = ReadU16BE(data.data() + pos);
        pos += 2;
        if (pos + len > data.size()) return false;
        pk = wallet::CPubKey(data.data() + pos, len);
        pos += len;
        return true;
    };

    if (!read_pubkey(node_id_1)) return false;
    if (!read_pubkey(node_id_2)) return false;
    if (!read_pubkey(bitcoin_key_1)) return false;
    if (!read_pubkey(bitcoin_key_2)) return false;

    return true;
}

std::vector<uint8_t> NodeAnnouncementMessage::Serialize() const {
    std::vector<uint8_t> out;
    WriteU16BE(out, static_cast<uint16_t>(MessageType::NODE_ANNOUNCEMENT));

    // Signature (with u16 length prefix)
    WriteU16BE(out, static_cast<uint16_t>(signature.size()));
    out.insert(out.end(), signature.begin(), signature.end());

    // Features (with u16 length prefix)
    auto feat = features.Serialize();
    WriteU16BE(out, static_cast<uint16_t>(feat.size()));
    out.insert(out.end(), feat.begin(), feat.end());

    // Timestamp
    WriteU32BE(out, timestamp);

    // Node ID (Dilithium5 pubkey with u16 length prefix)
    WriteU16BE(out, static_cast<uint16_t>(node_id.size()));
    out.insert(out.end(), node_id.begin(), node_id.end());

    // RGB color (3 bytes)
    out.insert(out.end(), rgb_color.begin(), rgb_color.end());

    // Alias (32 bytes)
    out.insert(out.end(), alias.begin(), alias.end());

    // Addresses (with u16 length prefix)
    WriteU16BE(out, static_cast<uint16_t>(addresses.size()));
    out.insert(out.end(), addresses.begin(), addresses.end());

    return out;
}

bool NodeAnnouncementMessage::Deserialize(const std::vector<uint8_t>& data) {
    size_t pos = 0;

    // Read signature
    if (pos + 2 > data.size()) return false;
    uint16_t sig_len = ReadU16BE(data.data() + pos);
    pos += 2;
    if (pos + sig_len > data.size()) return false;
    signature.assign(data.begin() + pos, data.begin() + pos + sig_len);
    pos += sig_len;

    // Read features
    if (pos + 2 > data.size()) return false;
    uint16_t feat_len = ReadU16BE(data.data() + pos);
    pos += 2;
    if (pos + feat_len > data.size()) return false;
    features = Features::Deserialize(std::vector<uint8_t>(data.begin() + pos, data.begin() + pos + feat_len));
    pos += feat_len;

    // Read timestamp
    if (pos + 4 > data.size()) return false;
    timestamp = ReadU32BE(data.data() + pos);
    pos += 4;

    // Read node ID
    if (pos + 2 > data.size()) return false;
    uint16_t pk_len = ReadU16BE(data.data() + pos);
    pos += 2;
    if (pos + pk_len > data.size()) return false;
    node_id = wallet::CPubKey(data.data() + pos, pk_len);
    pos += pk_len;

    // Read RGB color
    if (pos + 3 > data.size()) return false;
    std::memcpy(rgb_color.data(), data.data() + pos, 3);
    pos += 3;

    // Read alias
    if (pos + 32 > data.size()) return false;
    std::memcpy(alias.data(), data.data() + pos, 32);
    pos += 32;

    // Read addresses
    if (pos + 2 > data.size()) return false;
    uint16_t addr_len = ReadU16BE(data.data() + pos);
    pos += 2;
    if (pos + addr_len > data.size()) return false;
    addresses.assign(data.begin() + pos, data.begin() + pos + addr_len);
    pos += addr_len;

    return true;
}

std::vector<uint8_t> ChannelUpdateMessage::Serialize() const {
    std::vector<uint8_t> out;
    WriteU16BE(out, static_cast<uint16_t>(MessageType::CHANNEL_UPDATE));

    // Signature (with u16 length prefix)
    WriteU16BE(out, static_cast<uint16_t>(signature.size()));
    out.insert(out.end(), signature.begin(), signature.end());

    // Fixed fields
    out.insert(out.end(), chain_hash.begin(), chain_hash.end());
    WriteU64BE(out, short_channel_id);
    WriteU32BE(out, timestamp);
    out.push_back(message_flags);
    out.push_back(channel_flags);
    WriteU16BE(out, cltv_expiry_delta);
    WriteU64BE(out, htlc_minimum_mint);
    WriteU32BE(out, fee_base_mint);
    WriteU32BE(out, fee_proportional_millionths);

    // Optional htlc_maximum_mint (if message_flags bit 0 is set)
    if ((message_flags & 0x01) && htlc_maximum_mint) {
        WriteU64BE(out, *htlc_maximum_mint);
    }

    return out;
}

bool ChannelUpdateMessage::Deserialize(const std::vector<uint8_t>& data) {
    size_t pos = 0;

    // Read signature
    if (pos + 2 > data.size()) return false;
    uint16_t sig_len = ReadU16BE(data.data() + pos);
    pos += 2;
    if (pos + sig_len > data.size()) return false;
    signature.assign(data.begin() + pos, data.begin() + pos + sig_len);
    pos += sig_len;

    // Read fixed fields (32 + 8 + 4 + 1 + 1 + 2 + 8 + 4 + 4 = 64 bytes)
    if (pos + 64 > data.size()) return false;

    std::memcpy(chain_hash.data(), data.data() + pos, 32);
    pos += 32;
    short_channel_id = ReadU64BE(data.data() + pos);
    pos += 8;
    timestamp = ReadU32BE(data.data() + pos);
    pos += 4;
    message_flags = data[pos++];
    channel_flags = data[pos++];
    cltv_expiry_delta = ReadU16BE(data.data() + pos);
    pos += 2;
    htlc_minimum_mint = ReadU64BE(data.data() + pos);
    pos += 8;
    fee_base_mint = ReadU32BE(data.data() + pos);
    pos += 4;
    fee_proportional_millionths = ReadU32BE(data.data() + pos);
    pos += 4;

    // Read optional htlc_maximum_mint
    if ((message_flags & 0x01) && pos + 8 <= data.size()) {
        htlc_maximum_mint = ReadU64BE(data.data() + pos);
        pos += 8;
    } else {
        htlc_maximum_mint = std::nullopt;
    }

    return true;
}

// ============================================================================
// MessageCodec
// ============================================================================

std::vector<uint8_t> MessageCodec::Encode(const Message& msg) {
    return msg.Serialize();
}

std::unique_ptr<Message> MessageCodec::Decode(const std::vector<uint8_t>& data) {
    if (data.size() < 2) return nullptr;

    auto type = GetMessageType(data);
    if (!type) return nullptr;

    std::unique_ptr<Message> msg;
    std::vector<uint8_t> payload(data.begin() + 2, data.end());

    switch (*type) {
        case MessageType::INIT:
            msg = std::make_unique<InitMessage>();
            break;
        case MessageType::ERROR:
            msg = std::make_unique<ErrorMessage>();
            break;
        case MessageType::WARNING:
            msg = std::make_unique<WarningMessage>();
            break;
        case MessageType::PING:
            msg = std::make_unique<PingMessage>();
            break;
        case MessageType::PONG:
            msg = std::make_unique<PongMessage>();
            break;
        case MessageType::OPEN_CHANNEL:
            msg = std::make_unique<OpenChannelMessage>();
            break;
        case MessageType::ACCEPT_CHANNEL:
            msg = std::make_unique<AcceptChannelMessage>();
            break;
        case MessageType::FUNDING_CREATED:
            msg = std::make_unique<FundingCreatedMessage>();
            break;
        case MessageType::FUNDING_SIGNED:
            msg = std::make_unique<FundingSignedMessage>();
            break;
        case MessageType::CHANNEL_READY:
            msg = std::make_unique<ChannelReadyMessage>();
            break;
        case MessageType::SHUTDOWN:
            msg = std::make_unique<ShutdownMessage>();
            break;
        case MessageType::CLOSING_SIGNED:
            msg = std::make_unique<ClosingSignedMessage>();
            break;
        case MessageType::UPDATE_ADD_HTLC:
            msg = std::make_unique<UpdateAddHtlcMessage>();
            break;
        case MessageType::UPDATE_FULFILL_HTLC:
            msg = std::make_unique<UpdateFulfillHtlcMessage>();
            break;
        case MessageType::UPDATE_FAIL_HTLC:
            msg = std::make_unique<UpdateFailHtlcMessage>();
            break;
        case MessageType::UPDATE_FAIL_MALFORMED_HTLC:
            msg = std::make_unique<UpdateFailMalformedHtlcMessage>();
            break;
        case MessageType::COMMITMENT_SIGNED:
            msg = std::make_unique<CommitmentSignedMessage>();
            break;
        case MessageType::REVOKE_AND_ACK:
            msg = std::make_unique<RevokeAndAckMessage>();
            break;
        case MessageType::UPDATE_FEE:
            msg = std::make_unique<UpdateFeeMessage>();
            break;
        default:
            return nullptr;
    }

    if (msg && msg->Deserialize(payload)) {
        return msg;
    }
    return nullptr;
}

std::optional<MessageType> MessageCodec::GetMessageType(const std::vector<uint8_t>& data) {
    if (data.size() < 2) return std::nullopt;
    return static_cast<MessageType>(ReadU16BE(data.data()));
}

const char* MessageCodec::GetMessageTypeName(MessageType type) {
    switch (type) {
        case MessageType::INIT: return "init";
        case MessageType::ERROR: return "error";
        case MessageType::WARNING: return "warning";
        case MessageType::PING: return "ping";
        case MessageType::PONG: return "pong";
        case MessageType::OPEN_CHANNEL: return "open_channel";
        case MessageType::ACCEPT_CHANNEL: return "accept_channel";
        case MessageType::FUNDING_CREATED: return "funding_created";
        case MessageType::FUNDING_SIGNED: return "funding_signed";
        case MessageType::CHANNEL_READY: return "channel_ready";
        case MessageType::SHUTDOWN: return "shutdown";
        case MessageType::CLOSING_SIGNED: return "closing_signed";
        case MessageType::UPDATE_ADD_HTLC: return "update_add_htlc";
        case MessageType::UPDATE_FULFILL_HTLC: return "update_fulfill_htlc";
        case MessageType::UPDATE_FAIL_HTLC: return "update_fail_htlc";
        case MessageType::UPDATE_FAIL_MALFORMED_HTLC: return "update_fail_malformed_htlc";
        case MessageType::COMMITMENT_SIGNED: return "commitment_signed";
        case MessageType::REVOKE_AND_ACK: return "revoke_and_ack";
        case MessageType::UPDATE_FEE: return "update_fee";
        case MessageType::CHANNEL_ANNOUNCEMENT: return "channel_announcement";
        case MessageType::NODE_ANNOUNCEMENT: return "node_announcement";
        case MessageType::CHANNEL_UPDATE: return "channel_update";
        default: return "unknown";
    }
}

// ============================================================================
// TLVStream
// ============================================================================

TLVStream::TLVStream(const std::vector<uint8_t>& data) {
    Deserialize(data);
}

void TLVStream::Add(uint64_t type, const std::vector<uint8_t>& value) {
    TLVRecord record;
    record.type = type;
    record.value = value;
    m_records.push_back(record);
}

std::optional<std::vector<uint8_t>> TLVStream::Get(uint64_t type) const {
    for (const auto& record : m_records) {
        if (record.type == type) {
            return record.value;
        }
    }
    return std::nullopt;
}

bool TLVStream::Has(uint64_t type) const {
    for (const auto& record : m_records) {
        if (record.type == type) {
            return true;
        }
    }
    return false;
}

std::vector<uint8_t> TLVStream::Serialize() const {
    std::vector<uint8_t> out;
    for (const auto& record : m_records) {
        WriteVarInt(out, record.type);
        WriteVarInt(out, record.value.size());
        out.insert(out.end(), record.value.begin(), record.value.end());
    }
    return out;
}

bool TLVStream::Deserialize(const std::vector<uint8_t>& data) {
    m_records.clear();
    size_t pos = 0;

    while (pos < data.size()) {
        auto [type, typeLen] = ReadVarInt(data.data() + pos, data.size() - pos);
        if (typeLen == 0) return false;
        pos += typeLen;

        auto [length, lenLen] = ReadVarInt(data.data() + pos, data.size() - pos);
        if (lenLen == 0) return false;
        pos += lenLen;

        if (pos + length > data.size()) return false;

        TLVRecord record;
        record.type = type;
        record.value.assign(data.begin() + pos, data.begin() + pos + length);
        m_records.push_back(record);

        pos += length;
    }

    return true;
}

// ============================================================================
// Splicing Messages
// ============================================================================

std::vector<uint8_t> SpliceInitMessage::Serialize() const {
    std::vector<uint8_t> out;
    WriteU16BE(out, static_cast<uint16_t>(MessageType::SPLICE_INIT));
    out.insert(out.end(), channel_id.id.begin(), channel_id.id.end());
    WriteU64BE(out, static_cast<uint64_t>(relative_satoshis));
    WriteU32BE(out, funding_feerate_perkw);
    WriteU32BE(out, locktime);

    // Funding pubkey
    if (funding_pubkey.IsValid()) {
        out.insert(out.end(), funding_pubkey.begin(), funding_pubkey.end());
    } else {
        out.resize(out.size() + DILITHIUM_PUBKEY_SIZE, 0);
    }

    // TLV for require_confirmed_inputs
    if (require_confirmed_inputs) {
        WriteVarInt(out, 2);  // TLV type
        WriteVarInt(out, 0);  // Length (presence only)
    }

    return out;
}

bool SpliceInitMessage::Deserialize(const std::vector<uint8_t>& data) {
    if (data.size() < 32 + 8 + 4 + 4 + DILITHIUM_PUBKEY_SIZE) return false;

    size_t pos = 0;
    std::memcpy(channel_id.id.data(), data.data() + pos, 32);
    pos += 32;

    relative_satoshis = static_cast<int64_t>(ReadU64BE(data.data() + pos));
    pos += 8;

    funding_feerate_perkw = ReadU32BE(data.data() + pos);
    pos += 4;

    locktime = ReadU32BE(data.data() + pos);
    pos += 4;

    funding_pubkey = wallet::CPubKey(data.data() + pos, DILITHIUM_PUBKEY_SIZE);
    pos += DILITHIUM_PUBKEY_SIZE;

    // Parse TLV
    require_confirmed_inputs = false;
    while (pos < data.size()) {
        auto [type, typeLen] = ReadVarInt(data.data() + pos, data.size() - pos);
        if (typeLen == 0) break;
        pos += typeLen;

        auto [length, lenLen] = ReadVarInt(data.data() + pos, data.size() - pos);
        if (lenLen == 0) break;
        pos += lenLen;

        if (type == 2) {
            require_confirmed_inputs = true;
        }
        pos += length;
    }

    return true;
}

std::vector<uint8_t> SpliceAckMessage::Serialize() const {
    std::vector<uint8_t> out;
    WriteU16BE(out, static_cast<uint16_t>(MessageType::SPLICE_ACK));
    out.insert(out.end(), channel_id.id.begin(), channel_id.id.end());
    WriteU64BE(out, static_cast<uint64_t>(relative_satoshis));

    if (funding_pubkey.IsValid()) {
        out.insert(out.end(), funding_pubkey.begin(), funding_pubkey.end());
    } else {
        out.resize(out.size() + DILITHIUM_PUBKEY_SIZE, 0);
    }

    if (require_confirmed_inputs) {
        WriteVarInt(out, 2);
        WriteVarInt(out, 0);
    }

    return out;
}

bool SpliceAckMessage::Deserialize(const std::vector<uint8_t>& data) {
    if (data.size() < 32 + 8 + DILITHIUM_PUBKEY_SIZE) return false;

    size_t pos = 0;
    std::memcpy(channel_id.id.data(), data.data() + pos, 32);
    pos += 32;

    relative_satoshis = static_cast<int64_t>(ReadU64BE(data.data() + pos));
    pos += 8;

    funding_pubkey = wallet::CPubKey(data.data() + pos, DILITHIUM_PUBKEY_SIZE);
    pos += DILITHIUM_PUBKEY_SIZE;

    require_confirmed_inputs = false;
    while (pos < data.size()) {
        auto [type, typeLen] = ReadVarInt(data.data() + pos, data.size() - pos);
        if (typeLen == 0) break;
        pos += typeLen;
        auto [length, lenLen] = ReadVarInt(data.data() + pos, data.size() - pos);
        if (lenLen == 0) break;
        pos += lenLen;
        if (type == 2) require_confirmed_inputs = true;
        pos += length;
    }

    return true;
}

std::vector<uint8_t> SpliceLockedMessage::Serialize() const {
    std::vector<uint8_t> out;
    WriteU16BE(out, static_cast<uint16_t>(MessageType::SPLICE_LOCKED));
    out.insert(out.end(), channel_id.id.begin(), channel_id.id.end());
    out.insert(out.end(), splice_txid.begin(), splice_txid.end());
    return out;
}

bool SpliceLockedMessage::Deserialize(const std::vector<uint8_t>& data) {
    if (data.size() < 64) return false;
    std::memcpy(channel_id.id.data(), data.data(), 32);
    std::memcpy(splice_txid.data(), data.data() + 32, 32);
    return true;
}

// ============================================================================
// Dual-Funding Messages
// ============================================================================

std::vector<uint8_t> TxAddInputMessage::Serialize() const {
    std::vector<uint8_t> out;
    WriteU16BE(out, static_cast<uint16_t>(MessageType::TX_ADD_INPUT));
    out.insert(out.end(), channel_id.id.begin(), channel_id.id.end());
    WriteU64BE(out, serial_id);
    WriteU16BE(out, static_cast<uint16_t>(prevtx.size()));
    out.insert(out.end(), prevtx.begin(), prevtx.end());
    WriteU32BE(out, prevtx_vout);
    WriteU32BE(out, sequence);
    return out;
}

bool TxAddInputMessage::Deserialize(const std::vector<uint8_t>& data) {
    if (data.size() < 32 + 8 + 2 + 4 + 4) return false;

    size_t pos = 0;
    std::memcpy(channel_id.id.data(), data.data() + pos, 32);
    pos += 32;

    serial_id = ReadU64BE(data.data() + pos);
    pos += 8;

    uint16_t prevtx_len = ReadU16BE(data.data() + pos);
    pos += 2;

    if (pos + prevtx_len + 8 > data.size()) return false;
    prevtx.assign(data.begin() + pos, data.begin() + pos + prevtx_len);
    pos += prevtx_len;

    prevtx_vout = ReadU32BE(data.data() + pos);
    pos += 4;

    sequence = ReadU32BE(data.data() + pos);
    return true;
}

std::vector<uint8_t> TxAddOutputMessage::Serialize() const {
    std::vector<uint8_t> out;
    WriteU16BE(out, static_cast<uint16_t>(MessageType::TX_ADD_OUTPUT));
    out.insert(out.end(), channel_id.id.begin(), channel_id.id.end());
    WriteU64BE(out, serial_id);
    WriteU64BE(out, sats);
    WriteU16BE(out, static_cast<uint16_t>(script.size()));
    out.insert(out.end(), script.begin(), script.end());
    return out;
}

bool TxAddOutputMessage::Deserialize(const std::vector<uint8_t>& data) {
    if (data.size() < 32 + 8 + 8 + 2) return false;

    size_t pos = 0;
    std::memcpy(channel_id.id.data(), data.data() + pos, 32);
    pos += 32;

    serial_id = ReadU64BE(data.data() + pos);
    pos += 8;

    sats = ReadU64BE(data.data() + pos);
    pos += 8;

    uint16_t script_len = ReadU16BE(data.data() + pos);
    pos += 2;

    if (pos + script_len > data.size()) return false;
    script = CScript(data.begin() + pos, data.begin() + pos + script_len);
    return true;
}

std::vector<uint8_t> TxRemoveInputMessage::Serialize() const {
    std::vector<uint8_t> out;
    WriteU16BE(out, static_cast<uint16_t>(MessageType::TX_REMOVE_INPUT));
    out.insert(out.end(), channel_id.id.begin(), channel_id.id.end());
    WriteU64BE(out, serial_id);
    return out;
}

bool TxRemoveInputMessage::Deserialize(const std::vector<uint8_t>& data) {
    if (data.size() < 40) return false;
    std::memcpy(channel_id.id.data(), data.data(), 32);
    serial_id = ReadU64BE(data.data() + 32);
    return true;
}

std::vector<uint8_t> TxRemoveOutputMessage::Serialize() const {
    std::vector<uint8_t> out;
    WriteU16BE(out, static_cast<uint16_t>(MessageType::TX_REMOVE_OUTPUT));
    out.insert(out.end(), channel_id.id.begin(), channel_id.id.end());
    WriteU64BE(out, serial_id);
    return out;
}

bool TxRemoveOutputMessage::Deserialize(const std::vector<uint8_t>& data) {
    if (data.size() < 40) return false;
    std::memcpy(channel_id.id.data(), data.data(), 32);
    serial_id = ReadU64BE(data.data() + 32);
    return true;
}

std::vector<uint8_t> TxCompleteMessage::Serialize() const {
    std::vector<uint8_t> out;
    WriteU16BE(out, static_cast<uint16_t>(MessageType::TX_COMPLETE));
    out.insert(out.end(), channel_id.id.begin(), channel_id.id.end());
    return out;
}

bool TxCompleteMessage::Deserialize(const std::vector<uint8_t>& data) {
    if (data.size() < 32) return false;
    std::memcpy(channel_id.id.data(), data.data(), 32);
    return true;
}

std::vector<uint8_t> TxSignaturesMessage::Serialize() const {
    std::vector<uint8_t> out;
    WriteU16BE(out, static_cast<uint16_t>(MessageType::TX_SIGNATURES));
    out.insert(out.end(), channel_id.id.begin(), channel_id.id.end());
    out.insert(out.end(), txid.begin(), txid.end());

    WriteU16BE(out, static_cast<uint16_t>(witnesses.size()));
    for (const auto& witness : witnesses) {
        WriteU16BE(out, static_cast<uint16_t>(witness.size()));
        out.insert(out.end(), witness.begin(), witness.end());
    }
    return out;
}

bool TxSignaturesMessage::Deserialize(const std::vector<uint8_t>& data) {
    if (data.size() < 66) return false;

    size_t pos = 0;
    std::memcpy(channel_id.id.data(), data.data() + pos, 32);
    pos += 32;

    std::memcpy(txid.data(), data.data() + pos, 32);
    pos += 32;

    uint16_t num_witnesses = ReadU16BE(data.data() + pos);
    pos += 2;

    witnesses.clear();
    for (uint16_t i = 0; i < num_witnesses && pos + 2 <= data.size(); ++i) {
        uint16_t witness_len = ReadU16BE(data.data() + pos);
        pos += 2;
        if (pos + witness_len > data.size()) break;
        witnesses.emplace_back(data.begin() + pos, data.begin() + pos + witness_len);
        pos += witness_len;
    }

    return true;
}

std::vector<uint8_t> TxInitRbfMessage::Serialize() const {
    std::vector<uint8_t> out;
    WriteU16BE(out, static_cast<uint16_t>(MessageType::TX_INIT_RBF));
    out.insert(out.end(), channel_id.id.begin(), channel_id.id.end());
    WriteU32BE(out, locktime);
    WriteU32BE(out, feerate);

    // TLV: funding_output_contribution
    WriteVarInt(out, 0);  // TLV type
    WriteVarInt(out, 8);  // Length
    WriteU64BE(out, static_cast<uint64_t>(funding_output_contribution));

    if (require_confirmed_inputs) {
        WriteVarInt(out, 2);
        WriteVarInt(out, 0);
    }

    return out;
}

bool TxInitRbfMessage::Deserialize(const std::vector<uint8_t>& data) {
    if (data.size() < 40) return false;

    size_t pos = 0;
    std::memcpy(channel_id.id.data(), data.data() + pos, 32);
    pos += 32;

    locktime = ReadU32BE(data.data() + pos);
    pos += 4;

    feerate = ReadU32BE(data.data() + pos);
    pos += 4;

    // Parse TLVs
    funding_output_contribution = 0;
    require_confirmed_inputs = false;

    while (pos < data.size()) {
        auto [type, typeLen] = ReadVarInt(data.data() + pos, data.size() - pos);
        if (typeLen == 0) break;
        pos += typeLen;
        auto [length, lenLen] = ReadVarInt(data.data() + pos, data.size() - pos);
        if (lenLen == 0) break;
        pos += lenLen;

        if (type == 0 && length == 8 && pos + 8 <= data.size()) {
            funding_output_contribution = static_cast<int64_t>(ReadU64BE(data.data() + pos));
        } else if (type == 2) {
            require_confirmed_inputs = true;
        }
        pos += length;
    }

    return true;
}

std::vector<uint8_t> TxAckRbfMessage::Serialize() const {
    std::vector<uint8_t> out;
    WriteU16BE(out, static_cast<uint16_t>(MessageType::TX_ACK_RBF));
    out.insert(out.end(), channel_id.id.begin(), channel_id.id.end());

    WriteVarInt(out, 0);
    WriteVarInt(out, 8);
    WriteU64BE(out, static_cast<uint64_t>(funding_output_contribution));

    if (require_confirmed_inputs) {
        WriteVarInt(out, 2);
        WriteVarInt(out, 0);
    }

    return out;
}

bool TxAckRbfMessage::Deserialize(const std::vector<uint8_t>& data) {
    if (data.size() < 32) return false;

    std::memcpy(channel_id.id.data(), data.data(), 32);
    size_t pos = 32;

    funding_output_contribution = 0;
    require_confirmed_inputs = false;

    while (pos < data.size()) {
        auto [type, typeLen] = ReadVarInt(data.data() + pos, data.size() - pos);
        if (typeLen == 0) break;
        pos += typeLen;
        auto [length, lenLen] = ReadVarInt(data.data() + pos, data.size() - pos);
        if (lenLen == 0) break;
        pos += lenLen;

        if (type == 0 && length == 8 && pos + 8 <= data.size()) {
            funding_output_contribution = static_cast<int64_t>(ReadU64BE(data.data() + pos));
        } else if (type == 2) {
            require_confirmed_inputs = true;
        }
        pos += length;
    }

    return true;
}

std::vector<uint8_t> TxAbortMessage::Serialize() const {
    std::vector<uint8_t> out;
    WriteU16BE(out, static_cast<uint16_t>(MessageType::TX_ABORT));
    out.insert(out.end(), channel_id.id.begin(), channel_id.id.end());
    WriteU16BE(out, static_cast<uint16_t>(data.size()));
    out.insert(out.end(), data.begin(), data.end());
    return out;
}

bool TxAbortMessage::Deserialize(const std::vector<uint8_t>& in_data) {
    if (in_data.size() < 34) return false;

    std::memcpy(channel_id.id.data(), in_data.data(), 32);
    uint16_t data_len = ReadU16BE(in_data.data() + 32);

    if (34 + data_len > in_data.size()) return false;
    data.assign(in_data.begin() + 34, in_data.begin() + 34 + data_len);

    return true;
}

} // namespace lightning
