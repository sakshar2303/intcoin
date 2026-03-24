// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_UTIL_STRENCODINGS_H
#define INTCOIN_UTIL_STRENCODINGS_H

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace util {

/**
 * Hex encoding utilities.
 */

namespace detail {
    constexpr char hexmap[] = "0123456789abcdef";

    constexpr int HexDigit(char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    }
} // namespace detail

/**
 * Check if a string contains only valid hexadecimal characters.
 *
 * @param str String to check
 * @return true if all characters are valid hex (0-9, a-f, A-F)
 */
inline bool IsHex(const std::string& str) {
    if (str.empty()) return false;
    for (char c : str) {
        if (detail::HexDigit(c) < 0) return false;
    }
    return true;
}

/**
 * Parse a hexadecimal string to bytes.
 *
 * @param str Hex string (even length)
 * @return Parsed bytes, or empty vector on error
 */
inline std::vector<uint8_t> ParseHex(const std::string& str) {
    std::vector<uint8_t> result;
    result.reserve(str.size() / 2);

    for (size_t i = 0; i + 1 < str.size(); i += 2) {
        int hi = detail::HexDigit(str[i]);
        int lo = detail::HexDigit(str[i + 1]);
        if (hi < 0 || lo < 0) break;
        result.push_back(static_cast<uint8_t>((hi << 4) | lo));
    }
    return result;
}

/**
 * Convert bytes to lowercase hex string.
 *
 * @param data Byte vector
 * @return Hex string (2 chars per byte)
 */
inline std::string HexStr(const std::vector<uint8_t>& data) {
    std::string result;
    result.reserve(data.size() * 2);
    for (uint8_t b : data) {
        result += detail::hexmap[(b >> 4) & 0xF];
        result += detail::hexmap[b & 0xF];
    }
    return result;
}

/**
 * Convert byte pointer to lowercase hex string.
 *
 * @param data Byte pointer
 * @param len Number of bytes
 * @return Hex string (2 chars per byte)
 */
inline std::string HexStr(const uint8_t* data, size_t len) {
    std::string result;
    result.reserve(len * 2);
    for (size_t i = 0; i < len; ++i) {
        result += detail::hexmap[(data[i] >> 4) & 0xF];
        result += detail::hexmap[data[i] & 0xF];
    }
    return result;
}

/**
 * Convert fixed-size array to lowercase hex string.
 *
 * @param data Byte array
 * @return Hex string (2 chars per byte)
 */
template<size_t N>
inline std::string HexStr(const std::array<uint8_t, N>& data) {
    return HexStr(data.data(), data.size());
}

/**
 * Convert any container with begin()/end() to hex string.
 *
 * Works with CScript, std::span, etc.
 *
 * @param container Container of bytes
 * @return Hex string
 */
template<typename T>
requires requires(T t) {
    { *t.begin() } -> std::convertible_to<uint8_t>;
    { t.end() };
}
inline std::string HexStr(const T& container) {
    std::string result;
    result.reserve(std::distance(container.begin(), container.end()) * 2);
    for (auto it = container.begin(); it != container.end(); ++it) {
        uint8_t b = static_cast<uint8_t>(*it);
        result += detail::hexmap[(b >> 4) & 0xF];
        result += detail::hexmap[b & 0xF];
    }
    return result;
}

} // namespace util

// Convenience: bring into global namespace for compatibility
using util::HexStr;
using util::ParseHex;
using util::IsHex;

#endif // INTCOIN_UTIL_STRENCODINGS_H
