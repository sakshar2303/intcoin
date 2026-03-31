// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_PRIMITIVES_ADDRESS_H
#define INTCOIN_PRIMITIVES_ADDRESS_H

#include <primitives/uint256.h>

#include <array>
#include <cstring>
#include <string>
#include <variant>
#include <vector>

/**
 * Bech32 character set for encoding (BIP173).
 */
constexpr char BECH32_CHARSET[] = "qpzry9x8gf2tvdw0s3jn54khce6mua7l";

/**
 * Bech32 checksum length (6 characters per BIP173).
 */
constexpr size_t BECH32_CHECKSUM_LENGTH = 6;

namespace bech32 {

/**
 * Bech32 polymod - BCH code for error detection.
 * Implements the generator polynomial from BIP173.
 */
inline uint32_t Polymod(const std::vector<uint8_t>& values)
{
    // Generator polynomial coefficients
    constexpr uint32_t GEN[5] = {
        0x3b6a57b2, 0x26508e6d, 0x1ea119fa, 0x3d4233dd, 0x2a1462b3
    };

    uint32_t chk = 1;
    for (uint8_t v : values) {
        uint8_t top = chk >> 25;
        chk = ((chk & 0x1ffffff) << 5) ^ v;
        for (int i = 0; i < 5; ++i) {
            if ((top >> i) & 1) {
                chk ^= GEN[i];
            }
        }
    }
    return chk;
}

/**
 * Expand the human-readable part for checksum computation.
 */
inline std::vector<uint8_t> HrpExpand(const std::string& hrp)
{
    std::vector<uint8_t> ret;
    ret.reserve(hrp.size() * 2 + 1);

    // High bits of each character
    for (char c : hrp) {
        ret.push_back(static_cast<uint8_t>(c) >> 5);
    }
    ret.push_back(0);
    // Low bits of each character
    for (char c : hrp) {
        ret.push_back(static_cast<uint8_t>(c) & 0x1f);
    }
    return ret;
}

/**
 * Verify the checksum of a Bech32 string.
 * @param hrp Human-readable part (e.g., "int")
 * @param data 5-bit encoded data including checksum
 * @return true if checksum is valid
 */
inline bool VerifyChecksum(const std::string& hrp, const std::vector<uint8_t>& data)
{
    std::vector<uint8_t> values = HrpExpand(hrp);
    values.insert(values.end(), data.begin(), data.end());
    return Polymod(values) == 1;
}

/**
 * Create a 6-character Bech32 checksum.
 * @param hrp Human-readable part
 * @param data 5-bit encoded data (without checksum)
 * @return 6 checksum values (5-bit each)
 */
inline std::vector<uint8_t> CreateChecksum(const std::string& hrp, const std::vector<uint8_t>& data)
{
    std::vector<uint8_t> values = HrpExpand(hrp);
    values.insert(values.end(), data.begin(), data.end());
    // Append 6 zeros for checksum placeholder
    values.insert(values.end(), 6, 0);

    uint32_t polymod = Polymod(values) ^ 1;

    std::vector<uint8_t> checksum(6);
    for (int i = 0; i < 6; ++i) {
        checksum[i] = (polymod >> (5 * (5 - i))) & 0x1f;
    }
    return checksum;
}

/**
 * Convert 8-bit bytes to 5-bit groups for Bech32 encoding.
 */
inline std::vector<uint8_t> ConvertTo5Bit(const std::vector<uint8_t>& data)
{
    std::vector<uint8_t> ret;
    uint32_t accumulator = 0;
    int bits = 0;

    for (uint8_t byte : data) {
        accumulator = (accumulator << 8) | byte;
        bits += 8;
        while (bits >= 5) {
            bits -= 5;
            ret.push_back((accumulator >> bits) & 0x1f);
        }
    }
    // Pad remaining bits with zeros
    if (bits > 0) {
        ret.push_back((accumulator << (5 - bits)) & 0x1f);
    }
    return ret;
}

/**
 * Convert 5-bit groups back to 8-bit bytes.
 * @param data 5-bit values
 * @param output Output byte vector
 * @return true if conversion succeeded (proper padding)
 */
inline bool ConvertFrom5Bit(const std::vector<uint8_t>& data, std::vector<uint8_t>& output)
{
    uint32_t accumulator = 0;
    int bits = 0;

    for (uint8_t v : data) {
        if (v > 31) return false;  // Invalid 5-bit value
        accumulator = (accumulator << 5) | v;
        bits += 5;
        while (bits >= 8) {
            bits -= 8;
            output.push_back((accumulator >> bits) & 0xff);
        }
    }

    // Check that remaining bits are zero padding
    if (bits > 0) {
        uint8_t padding_mask = static_cast<uint8_t>((1 << bits) - 1);
        if ((accumulator & padding_mask) != 0) {
            return false;  // Non-zero padding bits
        }
    }
    return true;
}

} // namespace bech32

/**
 * Encode a 160-bit hash as a Bech32 address string with checksum.
 *
 * @param hash      The 160-bit hash
 * @param prefix    Address prefix ("int1q" for P2PKH, "int1s" for P2SH)
 * @return Bech32-encoded address string with 6-character checksum
 *
 * The address format is: <prefix><base32-data><6-char-checksum>
 * This implements BIP173 Bech32 with error detection capability.
 */
inline std::string EncodeHash160(const uint160& hash, const std::string& prefix)
{
    // Extract HRP from prefix (everything before '1')
    size_t separatorPos = prefix.find('1');
    if (separatorPos == std::string::npos) {
        // No separator, use whole prefix as HRP (shouldn't happen with proper prefixes)
        separatorPos = prefix.length();
    }
    std::string hrp = prefix.substr(0, separatorPos);

    // Convert hash to 5-bit groups
    std::vector<uint8_t> data(hash.begin(), hash.end());
    std::vector<uint8_t> data5bit = bech32::ConvertTo5Bit(data);

    // Include witness version if present in prefix (e.g., 'q' = version 0)
    std::vector<uint8_t> fullData;
    if (separatorPos < prefix.length()) {
        // Get version character after '1'
        for (size_t i = separatorPos + 1; i < prefix.length(); ++i) {
            const char* p = std::strchr(BECH32_CHARSET, prefix[i]);
            if (p) {
                fullData.push_back(static_cast<uint8_t>(p - BECH32_CHARSET));
            }
        }
    }
    fullData.insert(fullData.end(), data5bit.begin(), data5bit.end());

    // Create checksum
    std::vector<uint8_t> checksum = bech32::CreateChecksum(hrp, fullData);

    // Build result string
    std::string result = hrp + '1';
    for (uint8_t v : fullData) {
        result += BECH32_CHARSET[v];
    }
    for (uint8_t v : checksum) {
        result += BECH32_CHARSET[v];
    }

    return result;
}

/**
 * Decode a Bech32 address string to a 160-bit hash.
 *
 * @param str           Bech32-encoded address string
 * @param hash          Output hash
 * @param isPubkeyHash  Output: true if P2PKH, false if P2SH
 * @return true if decoding and checksum verification succeeded
 */
inline bool DecodeHash160(const std::string& str, uint160& hash, bool& isPubkeyHash)
{
    // Find the separator '1'
    size_t sepPos = str.rfind('1');
    if (sepPos == std::string::npos || sepPos == 0 || sepPos + 7 > str.length()) {
        return false;  // No separator, at start, or too short for checksum
    }

    std::string hrp = str.substr(0, sepPos);
    std::string dataStr = str.substr(sepPos + 1);

    // Decode the data part
    std::vector<uint8_t> data5bit;
    data5bit.reserve(dataStr.size());
    for (char c : dataStr) {
        const char* p = std::strchr(BECH32_CHARSET, c);
        if (!p) {
            // Try lowercase
            p = std::strchr(BECH32_CHARSET, static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
            if (!p) return false;
        }
        data5bit.push_back(static_cast<uint8_t>(p - BECH32_CHARSET));
    }

    // Verify checksum
    if (!bech32::VerifyChecksum(hrp, data5bit)) {
        return false;
    }

    // Remove checksum (last 6 values)
    if (data5bit.size() < BECH32_CHECKSUM_LENGTH + 1) {
        return false;  // Too short
    }
    data5bit.resize(data5bit.size() - BECH32_CHECKSUM_LENGTH);

    // Check HRP and extract address type
    if (hrp == "int") {
        // Mainnet
        if (data5bit.empty()) return false;
        uint8_t version = data5bit[0];
        if (version == 0x00) {  // 'q' in charset
            isPubkeyHash = true;
        } else if (version == 0x10) {  // 's' in charset
            isPubkeyHash = false;
        } else {
            return false;  // Unknown version
        }
        data5bit.erase(data5bit.begin());
    } else if (hrp == "tint" || hrp == "sint" || hrp == "rint") {
        // Testnet / Signet / Regtest
        if (data5bit.empty()) return false;
        uint8_t version = data5bit[0];
        if (version == 0x00) {  // 'q'
            isPubkeyHash = true;
        } else if (version == 0x10) {  // 's'
            isPubkeyHash = false;
        } else {
            return false;
        }
        data5bit.erase(data5bit.begin());
    } else {
        return false;  // Unknown network
    }

    // Convert from 5-bit to 8-bit
    std::vector<uint8_t> decoded;
    if (!bech32::ConvertFrom5Bit(data5bit, decoded)) {
        return false;
    }

    // Check if we have exactly 20 bytes for a hash160
    if (decoded.size() != 20) {
        return false;
    }

    // Construct the hash
    std::copy(decoded.begin(), decoded.end(), hash.begin());
    return true;
}

#endif // INTCOIN_PRIMITIVES_ADDRESS_H
