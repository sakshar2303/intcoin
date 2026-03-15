// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_PRIMITIVES_ADDRESS_H
#define INTCOIN_PRIMITIVES_ADDRESS_H

#include <primitives/uint256.h>

#include <cstring>
#include <string>
#include <variant>
#include <vector>

/**
 * Bech32 character set for encoding.
 */
constexpr char BECH32_CHARSET[] = "qpzry9x8gf2tvdw0s3jn54khce6mua7l";

/**
 * Encode a 160-bit hash as a Bech32-style address string.
 *
 * @param hash      The 160-bit hash
 * @param prefix    Address prefix ("int1q" for P2PKH, "int1s" for P2SH)
 * @return Bech32-encoded address string
 *
 * @warning This is a simplified Bech32 encoding WITHOUT a checksum.
 * Unlike BIP173 Bech32, this encoding cannot detect transcription errors.
 * A future version should implement full BIP173 with a 6-character checksum
 * to prevent funds loss due to address typos. For now, applications MUST
 * implement additional validation (e.g., address confirmation dialogs,
 * copy-paste only, QR codes) to mitigate this risk.
 */
inline std::string EncodeHash160(const uint160& hash, const std::string& prefix)
{
    std::vector<uint8_t> data(hash.begin(), hash.end());
    std::string result = prefix;

    // Simple base32 encoding (simplified bech32)
    for (size_t i = 0; i < data.size(); i += 5) {
        uint64_t chunk = 0;
        size_t bits = 0;
        for (size_t j = 0; j < 5 && i + j < data.size(); ++j) {
            chunk = (chunk << 8) | data[i + j];
            bits += 8;
        }

        // Output 5-bit characters
        while (bits >= 5) {
            bits -= 5;
            result += BECH32_CHARSET[(chunk >> bits) & 0x1f];
        }
        if (bits > 0) {
            result += BECH32_CHARSET[(chunk << (5 - bits)) & 0x1f];
        }
    }

    return result;
}

/**
 * Decode a Bech32 address string to a 160-bit hash.
 *
 * @param str           Bech32-encoded address string
 * @param hash          Output hash
 * @param isPubkeyHash  Output: true if P2PKH, false if P2SH
 * @return true if decoding succeeded
 */
inline bool DecodeHash160(const std::string& str, uint160& hash, bool& isPubkeyHash)
{
    // Check prefix
    if (str.length() < 6) {
        return false;
    }

    bool isP2PKH = (str.substr(0, 5) == "int1q");
    bool isP2SH = (str.substr(0, 5) == "int1s");
    bool isTestnetP2PKH = (str.length() >= 6 && str.substr(0, 6) == "tint1q");
    bool isTestnetP2SH = (str.length() >= 6 && str.substr(0, 6) == "tint1s");

    if (!isP2PKH && !isP2SH && !isTestnetP2PKH && !isTestnetP2SH) {
        return false;
    }

    isPubkeyHash = isP2PKH || isTestnetP2PKH;
    size_t prefixLen = (isTestnetP2PKH || isTestnetP2SH) ? 6 : 5;
    std::string data = str.substr(prefixLen);

    // Decode bech32 characters to bytes
    std::vector<uint8_t> decoded;
    uint64_t accumulator = 0;
    size_t bits = 0;

    for (char c : data) {
        const char* p = std::strchr(BECH32_CHARSET, c);
        if (!p) {
            return false;
        }

        int value = static_cast<int>(p - BECH32_CHARSET);
        accumulator = (accumulator << 5) | value;
        bits += 5;

        if (bits >= 8) {
            bits -= 8;
            decoded.push_back(static_cast<uint8_t>((accumulator >> bits) & 0xff));
        }
    }

    // Validate remaining bits are zero padding (proper Bech32 alignment)
    if (bits > 0 && bits < 5) {
        // Remaining bits should be zero for valid encoding
        uint8_t padding_mask = static_cast<uint8_t>((1 << bits) - 1);
        if ((accumulator & padding_mask) != 0) {
            return false;  // Non-zero padding bits
        }
    }

    // Check if we have exactly 20 bytes for a hash160
    // Reject addresses with extra bytes to prevent malformed addresses
    if (decoded.size() != 20) {
        return false;
    }

    // Construct the hash
    std::copy(decoded.begin(), decoded.end(), hash.begin());
    return true;
}

#endif // INTCOIN_PRIMITIVES_ADDRESS_H
