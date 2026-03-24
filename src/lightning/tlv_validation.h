// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_LIGHTNING_TLV_VALIDATION_H
#define INTCOIN_LIGHTNING_TLV_VALIDATION_H

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace lightning {

/**
 * TLV validation result per BOLT #1.
 */
enum class TLVValidationResult {
    VALID,
    INVALID_TYPE_ORDER,         // Types not in ascending order
    DUPLICATE_TYPE,             // Same type appears twice
    UNKNOWN_EVEN_TYPE,          // Unknown even (required) type
    INVALID_LENGTH,             // Length doesn't match data
    TRUNCATED_RECORD,           // Not enough data for record
    INVALID_BIGSIZE,            // Malformed BigSize encoding
    TYPE_TOO_LARGE              // Type exceeds maximum
};

/**
 * Parsed TLV record.
 */
struct ParsedTLV {
    uint64_t type{0};
    std::vector<uint8_t> value;
    size_t total_size{0};  // Type + length + value bytes consumed
};

/**
 * TLV stream validator per BOLT #1.
 *
 * Validates TLV encoding rules:
 * - Types must be in strictly ascending order
 * - Unknown odd types are ignored
 * - Unknown even types cause failure (they're required)
 * - BigSize encoding must be canonical
 */
class TLVValidator {
public:
    TLVValidator() = default;

    /**
     * Validate a TLV stream.
     *
     * @param data Raw TLV bytes
     * @param known_types Set of types we understand
     * @param error Output error message
     * @return Validation result
     */
    TLVValidationResult Validate(
        const std::vector<uint8_t>& data,
        const std::vector<uint64_t>& known_types,
        std::string& error) const;

    /**
     * Parse and validate TLV records.
     *
     * @param data Raw TLV bytes
     * @param known_types Types we understand
     * @param records Output parsed records
     * @param error Output error message
     * @return Validation result
     */
    TLVValidationResult ParseAndValidate(
        const std::vector<uint8_t>& data,
        const std::vector<uint64_t>& known_types,
        std::vector<ParsedTLV>& records,
        std::string& error) const;

    /**
     * Read a BigSize value from data.
     *
     * BigSize encoding per BOLT #1:
     * - 0x00-0xFC: 1 byte
     * - 0xFD: 3 bytes (0xFD + 2 byte value, 253-65535)
     * - 0xFE: 5 bytes (0xFE + 4 byte value, 65536-4294967295)
     * - 0xFF: 9 bytes (0xFF + 8 byte value, 4294967296+)
     *
     * @param data Data to read from
     * @param pos Current position (updated on success)
     * @param value Output value
     * @return True if successfully read
     */
    static bool ReadBigSize(
        const std::vector<uint8_t>& data,
        size_t& pos,
        uint64_t& value);

    /**
     * Write a BigSize value.
     *
     * @param value Value to encode
     * @return Encoded bytes
     */
    static std::vector<uint8_t> WriteBigSize(uint64_t value);

    /**
     * Check if a type is "even" (required/known).
     *
     * Even types are required - if we don't understand them, fail.
     * Odd types are optional - can be safely ignored.
     */
    static bool IsEvenType(uint64_t type) { return (type & 1) == 0; }

    /**
     * Check if a type is in the known set.
     */
    static bool IsKnownType(uint64_t type, const std::vector<uint64_t>& known_types);

private:
    /**
     * Validate BigSize encoding is canonical.
     *
     * Values must use the smallest possible encoding.
     */
    static bool IsCanonicalBigSize(uint64_t value, size_t encoded_size);
};

/**
 * Known TLV types for various message contexts.
 */
namespace TLVTypes {

// open_channel TLV types
constexpr uint64_t OPEN_CHANNEL_UPFRONT_SHUTDOWN_SCRIPT = 0;
constexpr uint64_t OPEN_CHANNEL_CHANNEL_TYPE = 1;
constexpr uint64_t OPEN_CHANNEL_REQUIRE_CONFIRMED_INPUTS = 2;

// accept_channel TLV types
constexpr uint64_t ACCEPT_CHANNEL_UPFRONT_SHUTDOWN_SCRIPT = 0;
constexpr uint64_t ACCEPT_CHANNEL_CHANNEL_TYPE = 1;
constexpr uint64_t ACCEPT_CHANNEL_REQUIRE_CONFIRMED_INPUTS = 2;

// channel_ready TLV types
constexpr uint64_t CHANNEL_READY_SHORT_CHANNEL_ID = 1;

// shutdown TLV types
// (none defined yet)

// closing_signed TLV types
constexpr uint64_t CLOSING_SIGNED_FEE_RANGE = 1;

// update_add_htlc TLV types
constexpr uint64_t UPDATE_ADD_HTLC_BLINDING_POINT = 0;

// onion_message TLV types
constexpr uint64_t ONION_MESSAGE_REPLY_PATH = 2;
constexpr uint64_t ONION_MESSAGE_INVOICE_REQUEST = 64;
constexpr uint64_t ONION_MESSAGE_INVOICE = 66;
constexpr uint64_t ONION_MESSAGE_INVOICE_ERROR = 68;

/**
 * Get known types for a message type.
 */
std::vector<uint64_t> GetKnownTypes(uint16_t message_type);

} // namespace TLVTypes

/**
 * Fee range for closing_signed TLV.
 */
struct FeeRange {
    uint64_t min_fee_satoshis{0};
    uint64_t max_fee_satoshis{0};

    std::vector<uint8_t> Serialize() const;
    static std::optional<FeeRange> Deserialize(const std::vector<uint8_t>& data);
};

/**
 * Channel type for negotiation.
 */
struct ChannelType {
    std::vector<uint8_t> features;  // Feature bits that define this channel type

    // Standard channel types
    static ChannelType StaticRemotekey();
    static ChannelType Anchors();
    static ChannelType AnchorsZeroFeeHtlc();

    std::vector<uint8_t> Serialize() const;
    static std::optional<ChannelType> Deserialize(const std::vector<uint8_t>& data);

    bool operator==(const ChannelType& other) const {
        return features == other.features;
    }
};

} // namespace lightning

#endif // INTCOIN_LIGHTNING_TLV_VALIDATION_H
