// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_UTIL_BASE64_H
#define INTCOIN_UTIL_BASE64_H

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace util {

// Standard RFC 4648 Base64 alphabet
constexpr char BASE64_CHARS[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

// Decode table for standard Base64
constexpr int8_t BASE64_DECODE_TABLE[256] = {
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,62,-1,-1,-1,63,  // +, /
    52,53,54,55,56,57,58,59,60,61,-1,-1,-1,-1,-1,-1,  // 0-9
    -1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9,10,11,12,13,14,  // A-O
    15,16,17,18,19,20,21,22,23,24,25,-1,-1,-1,-1,-1,  // P-Z
    -1,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,  // a-o
    41,42,43,44,45,46,47,48,49,50,51,-1,-1,-1,-1,-1,  // p-z
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
};

/**
 * Encode binary data to Base64 string.
 *
 * @param data Binary data to encode
 * @return Base64 encoded string
 */
inline std::string EncodeBase64(std::span<const uint8_t> data)
{
    std::string result;
    if (data.empty()) return result;

    result.reserve((data.size() + 2) / 3 * 4);

    size_t i = 0;
    while (i + 2 < data.size()) {
        uint32_t triple = (static_cast<uint32_t>(data[i]) << 16) |
                          (static_cast<uint32_t>(data[i + 1]) << 8) |
                          static_cast<uint32_t>(data[i + 2]);

        result += BASE64_CHARS[(triple >> 18) & 0x3F];
        result += BASE64_CHARS[(triple >> 12) & 0x3F];
        result += BASE64_CHARS[(triple >> 6) & 0x3F];
        result += BASE64_CHARS[triple & 0x3F];

        i += 3;
    }

    // Handle remaining bytes
    if (i < data.size()) {
        uint32_t val = static_cast<uint32_t>(data[i]) << 16;
        if (i + 1 < data.size()) {
            val |= static_cast<uint32_t>(data[i + 1]) << 8;
        }

        result += BASE64_CHARS[(val >> 18) & 0x3F];
        result += BASE64_CHARS[(val >> 12) & 0x3F];

        if (i + 1 < data.size()) {
            result += BASE64_CHARS[(val >> 6) & 0x3F];
            result += '=';
        } else {
            result += "==";
        }
    }

    return result;
}

/**
 * Encode vector to Base64.
 */
inline std::string EncodeBase64(const std::vector<uint8_t>& data)
{
    return EncodeBase64(std::span<const uint8_t>(data));
}

/**
 * Decode Base64 string to binary data.
 *
 * @param encoded Base64 encoded string
 * @return Decoded binary data, or nullopt if invalid
 */
inline std::optional<std::vector<uint8_t>> DecodeBase64(const std::string& encoded)
{
    std::vector<uint8_t> result;
    if (encoded.empty()) return result;

    // Remove padding and calculate output size
    size_t len = encoded.size();
    while (len > 0 && encoded[len - 1] == '=') {
        --len;
    }

    // Each 4 Base64 characters = 3 bytes
    result.reserve((len * 3) / 4);

    uint32_t accumulator = 0;
    int bits = 0;

    for (size_t i = 0; i < len; ++i) {
        unsigned char c = static_cast<unsigned char>(encoded[i]);
        int8_t val = BASE64_DECODE_TABLE[c];

        if (val < 0) {
            // Invalid character
            return std::nullopt;
        }

        accumulator = (accumulator << 6) | static_cast<uint8_t>(val);
        bits += 6;

        if (bits >= 8) {
            bits -= 8;
            result.push_back(static_cast<uint8_t>((accumulator >> bits) & 0xFF));
        }
    }

    return result;
}

} // namespace util

#endif // INTCOIN_UTIL_BASE64_H
