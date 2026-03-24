// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <lightning/tlv_validation.h>
#include <lightning/messages.h>

#include <algorithm>
#include <cstring>

namespace lightning {

// ============================================================================
// TLVValidator
// ============================================================================

TLVValidationResult TLVValidator::Validate(
    const std::vector<uint8_t>& data,
    const std::vector<uint64_t>& known_types,
    std::string& error) const
{
    std::vector<ParsedTLV> records;
    return ParseAndValidate(data, known_types, records, error);
}

TLVValidationResult TLVValidator::ParseAndValidate(
    const std::vector<uint8_t>& data,
    const std::vector<uint64_t>& known_types,
    std::vector<ParsedTLV>& records,
    std::string& error) const
{
    records.clear();
    size_t pos = 0;
    uint64_t last_type = 0;
    bool first_record = true;

    while (pos < data.size()) {
        ParsedTLV record;
        size_t start_pos = pos;

        // Read type (BigSize)
        uint64_t type;
        size_t type_start = pos;
        if (!ReadBigSize(data, pos, type)) {
            error = "Failed to read TLV type at position " + std::to_string(start_pos);
            return TLVValidationResult::INVALID_BIGSIZE;
        }

        // Validate canonical encoding
        if (!IsCanonicalBigSize(type, pos - type_start)) {
            error = "Non-canonical BigSize encoding for type";
            return TLVValidationResult::INVALID_BIGSIZE;
        }

        // Check type ordering (must be strictly ascending)
        if (!first_record && type <= last_type) {
            if (type == last_type) {
                error = "Duplicate TLV type " + std::to_string(type);
                return TLVValidationResult::DUPLICATE_TYPE;
            } else {
                error = "TLV types not in ascending order: " +
                        std::to_string(last_type) + " followed by " + std::to_string(type);
                return TLVValidationResult::INVALID_TYPE_ORDER;
            }
        }

        // Read length (BigSize)
        uint64_t length;
        size_t length_start = pos;
        if (!ReadBigSize(data, pos, length)) {
            error = "Failed to read TLV length for type " + std::to_string(type);
            return TLVValidationResult::INVALID_BIGSIZE;
        }

        // Validate canonical encoding
        if (!IsCanonicalBigSize(length, pos - length_start)) {
            error = "Non-canonical BigSize encoding for length";
            return TLVValidationResult::INVALID_BIGSIZE;
        }

        // Check we have enough data
        if (pos + length > data.size()) {
            error = "TLV record truncated: need " + std::to_string(length) +
                    " bytes but only " + std::to_string(data.size() - pos) + " available";
            return TLVValidationResult::TRUNCATED_RECORD;
        }

        // Check for unknown even types (required but not understood)
        if (IsEvenType(type) && !IsKnownType(type, known_types)) {
            error = "Unknown required TLV type " + std::to_string(type);
            return TLVValidationResult::UNKNOWN_EVEN_TYPE;
        }

        // Read value
        record.type = type;
        record.value.assign(data.begin() + pos, data.begin() + pos + length);
        record.total_size = pos + length - start_pos;
        pos += length;

        // Only store known types (skip unknown odd types)
        if (IsKnownType(type, known_types)) {
            records.push_back(record);
        }

        last_type = type;
        first_record = false;
    }

    return TLVValidationResult::VALID;
}

bool TLVValidator::ReadBigSize(
    const std::vector<uint8_t>& data,
    size_t& pos,
    uint64_t& value)
{
    if (pos >= data.size()) {
        return false;
    }

    uint8_t first = data[pos++];

    if (first < 0xFD) {
        // 1-byte encoding
        value = first;
        return true;
    } else if (first == 0xFD) {
        // 3-byte encoding (2-byte value)
        if (pos + 2 > data.size()) return false;
        value = (static_cast<uint64_t>(data[pos]) << 8) |
                static_cast<uint64_t>(data[pos + 1]);
        pos += 2;
        return true;
    } else if (first == 0xFE) {
        // 5-byte encoding (4-byte value)
        if (pos + 4 > data.size()) return false;
        value = (static_cast<uint64_t>(data[pos]) << 24) |
                (static_cast<uint64_t>(data[pos + 1]) << 16) |
                (static_cast<uint64_t>(data[pos + 2]) << 8) |
                static_cast<uint64_t>(data[pos + 3]);
        pos += 4;
        return true;
    } else {  // first == 0xFF
        // 9-byte encoding (8-byte value)
        if (pos + 8 > data.size()) return false;
        value = (static_cast<uint64_t>(data[pos]) << 56) |
                (static_cast<uint64_t>(data[pos + 1]) << 48) |
                (static_cast<uint64_t>(data[pos + 2]) << 40) |
                (static_cast<uint64_t>(data[pos + 3]) << 32) |
                (static_cast<uint64_t>(data[pos + 4]) << 24) |
                (static_cast<uint64_t>(data[pos + 5]) << 16) |
                (static_cast<uint64_t>(data[pos + 6]) << 8) |
                static_cast<uint64_t>(data[pos + 7]);
        pos += 8;
        return true;
    }
}

std::vector<uint8_t> TLVValidator::WriteBigSize(uint64_t value)
{
    std::vector<uint8_t> result;

    if (value < 0xFD) {
        result.push_back(static_cast<uint8_t>(value));
    } else if (value <= 0xFFFF) {
        result.push_back(0xFD);
        result.push_back(static_cast<uint8_t>(value >> 8));
        result.push_back(static_cast<uint8_t>(value));
    } else if (value <= 0xFFFFFFFF) {
        result.push_back(0xFE);
        result.push_back(static_cast<uint8_t>(value >> 24));
        result.push_back(static_cast<uint8_t>(value >> 16));
        result.push_back(static_cast<uint8_t>(value >> 8));
        result.push_back(static_cast<uint8_t>(value));
    } else {
        result.push_back(0xFF);
        result.push_back(static_cast<uint8_t>(value >> 56));
        result.push_back(static_cast<uint8_t>(value >> 48));
        result.push_back(static_cast<uint8_t>(value >> 40));
        result.push_back(static_cast<uint8_t>(value >> 32));
        result.push_back(static_cast<uint8_t>(value >> 24));
        result.push_back(static_cast<uint8_t>(value >> 16));
        result.push_back(static_cast<uint8_t>(value >> 8));
        result.push_back(static_cast<uint8_t>(value));
    }

    return result;
}

bool TLVValidator::IsKnownType(uint64_t type, const std::vector<uint64_t>& known_types)
{
    return std::find(known_types.begin(), known_types.end(), type) != known_types.end();
}

bool TLVValidator::IsCanonicalBigSize(uint64_t value, size_t encoded_size)
{
    // Values must use the smallest possible encoding
    if (value < 0xFD) {
        return encoded_size == 1;
    } else if (value <= 0xFFFF) {
        return encoded_size == 3;
    } else if (value <= 0xFFFFFFFF) {
        return encoded_size == 5;
    } else {
        return encoded_size == 9;
    }
}

// ============================================================================
// TLVTypes
// ============================================================================

namespace TLVTypes {

std::vector<uint64_t> GetKnownTypes(uint16_t message_type)
{
    switch (static_cast<MessageType>(message_type)) {
        case MessageType::OPEN_CHANNEL:
            return {
                OPEN_CHANNEL_UPFRONT_SHUTDOWN_SCRIPT,
                OPEN_CHANNEL_CHANNEL_TYPE,
                OPEN_CHANNEL_REQUIRE_CONFIRMED_INPUTS
            };

        case MessageType::ACCEPT_CHANNEL:
            return {
                ACCEPT_CHANNEL_UPFRONT_SHUTDOWN_SCRIPT,
                ACCEPT_CHANNEL_CHANNEL_TYPE,
                ACCEPT_CHANNEL_REQUIRE_CONFIRMED_INPUTS
            };

        case MessageType::CHANNEL_READY:
            return {
                CHANNEL_READY_SHORT_CHANNEL_ID
            };

        case MessageType::CLOSING_SIGNED:
            return {
                CLOSING_SIGNED_FEE_RANGE
            };

        case MessageType::UPDATE_ADD_HTLC:
            return {
                UPDATE_ADD_HTLC_BLINDING_POINT
            };

        case MessageType::ONION_MESSAGE:
            return {
                ONION_MESSAGE_REPLY_PATH,
                ONION_MESSAGE_INVOICE_REQUEST,
                ONION_MESSAGE_INVOICE,
                ONION_MESSAGE_INVOICE_ERROR
            };

        default:
            return {};
    }
}

} // namespace TLVTypes

// ============================================================================
// FeeRange
// ============================================================================

std::vector<uint8_t> FeeRange::Serialize() const
{
    std::vector<uint8_t> result;

    // min_fee_satoshis (8 bytes)
    for (int i = 7; i >= 0; --i) {
        result.push_back(static_cast<uint8_t>(min_fee_satoshis >> (i * 8)));
    }

    // max_fee_satoshis (8 bytes)
    for (int i = 7; i >= 0; --i) {
        result.push_back(static_cast<uint8_t>(max_fee_satoshis >> (i * 8)));
    }

    return result;
}

std::optional<FeeRange> FeeRange::Deserialize(const std::vector<uint8_t>& data)
{
    if (data.size() != 16) {
        return std::nullopt;
    }

    FeeRange range;

    // min_fee_satoshis
    range.min_fee_satoshis = 0;
    for (int i = 0; i < 8; ++i) {
        range.min_fee_satoshis = (range.min_fee_satoshis << 8) | data[i];
    }

    // max_fee_satoshis
    range.max_fee_satoshis = 0;
    for (int i = 0; i < 8; ++i) {
        range.max_fee_satoshis = (range.max_fee_satoshis << 8) | data[8 + i];
    }

    return range;
}

// ============================================================================
// ChannelType
// ============================================================================

ChannelType ChannelType::StaticRemotekey()
{
    ChannelType type;
    // Set bit 12 (option_static_remotekey)
    type.features.resize(2, 0);
    type.features[0] = 0x10;  // Bit 12 in first byte (little endian bit ordering)
    return type;
}

ChannelType ChannelType::Anchors()
{
    ChannelType type;
    // Set bits 12 (static_remotekey) and 20 (anchors)
    type.features.resize(3, 0);
    type.features[0] = 0x10;  // Bit 12
    type.features[2] = 0x10;  // Bit 20
    return type;
}

ChannelType ChannelType::AnchorsZeroFeeHtlc()
{
    ChannelType type;
    // Set bits 12 (static_remotekey), 20 (anchors), and 22 (anchors_zero_fee)
    type.features.resize(3, 0);
    type.features[0] = 0x10;  // Bit 12
    type.features[2] = 0x50;  // Bits 20 and 22
    return type;
}

std::vector<uint8_t> ChannelType::Serialize() const
{
    return features;
}

std::optional<ChannelType> ChannelType::Deserialize(const std::vector<uint8_t>& data)
{
    ChannelType type;
    type.features = data;
    return type;
}

} // namespace lightning
