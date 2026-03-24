// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_PRIMITIVES_UINT256_H
#define INTCOIN_PRIMITIVES_UINT256_H

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <optional>
#include <ostream>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>

// Forward declarations for hex parsing
namespace detail {
    template <class uintN_t>
    std::optional<uintN_t> FromHex(std::string_view str);

    template <class uintN_t>
    std::optional<uintN_t> FromUserHex(std::string_view input);
}

/**
 * Template base class for fixed-size opaque blobs.
 */
template<unsigned int BITS>
class base_blob {
protected:
    static constexpr int WIDTH = BITS / 8;
    static_assert(BITS % 8 == 0, "BITS must be a multiple of 8");
    std::array<uint8_t, WIDTH> m_data;

public:
    constexpr base_blob() : m_data{} {}

    constexpr explicit base_blob(uint8_t v) : m_data{} {
        m_data[0] = v;
    }

    /**
     * Construct from span of bytes.
     *
     * @param data  Span of exactly WIDTH bytes
     * @throws std::invalid_argument if data.size() != WIDTH
     *
     * Security: Rejects wrong-sized data instead of silently truncating/padding
     * to prevent bugs where incorrect hash sizes are accidentally accepted.
     */
    explicit base_blob(const std::span<const uint8_t> data) {
        if (data.size() != WIDTH) {
            throw std::invalid_argument(
                "base_blob: expected " + std::to_string(WIDTH) +
                " bytes, got " + std::to_string(data.size()));
        }
        std::copy(data.begin(), data.end(), m_data.begin());
    }

    // Construct from hex string
    explicit base_blob(const std::string& hex);

    constexpr bool IsNull() const {
        return std::all_of(m_data.begin(), m_data.end(),
                           [](uint8_t b) { return b == 0; });
    }

    constexpr void SetNull() {
        std::fill(m_data.begin(), m_data.end(), 0);
    }

    // Comparison operators
    constexpr int Compare(const base_blob& other) const {
        // Compare from most significant byte (big-endian comparison)
        for (int i = WIDTH - 1; i >= 0; i--) {
            if (m_data[i] < other.m_data[i]) return -1;
            if (m_data[i] > other.m_data[i]) return 1;
        }
        return 0;
    }

    friend constexpr bool operator==(const base_blob& a, const base_blob& b) {
        return a.m_data == b.m_data;
    }

    friend constexpr bool operator!=(const base_blob& a, const base_blob& b) {
        return a.m_data != b.m_data;
    }

    friend constexpr bool operator<(const base_blob& a, const base_blob& b) {
        return a.Compare(b) < 0;
    }

    friend constexpr bool operator<=(const base_blob& a, const base_blob& b) {
        return a.Compare(b) <= 0;
    }

    friend constexpr bool operator>(const base_blob& a, const base_blob& b) {
        return a.Compare(b) > 0;
    }

    friend constexpr bool operator>=(const base_blob& a, const base_blob& b) {
        return a.Compare(b) >= 0;
    }

    // Data access
    constexpr uint8_t* data() { return m_data.data(); }
    constexpr const uint8_t* data() const { return m_data.data(); }
    constexpr uint8_t* begin() { return m_data.data(); }
    constexpr const uint8_t* begin() const { return m_data.data(); }
    constexpr uint8_t* end() { return m_data.data() + WIDTH; }
    constexpr const uint8_t* end() const { return m_data.data() + WIDTH; }
    static constexpr unsigned int size() { return WIDTH; }

    constexpr uint8_t& operator[](size_t pos) { return m_data[pos]; }
    constexpr const uint8_t& operator[](size_t pos) const { return m_data[pos]; }

    // Convert to hex string (little-endian, reversed for display)
    std::string GetHex() const;
    std::string ToString() const { return GetHex(); }

    // Set from hex string
    void SetHex(const char* psz);
    void SetHex(const std::string& str) { SetHex(str.c_str()); }

    // Serialization
    template<typename Stream>
    void Serialize(Stream& s) const {
        s.write(reinterpret_cast<const char*>(m_data.data()), WIDTH);
    }

    template<typename Stream>
    void Unserialize(Stream& s) {
        s.read(reinterpret_cast<char*>(m_data.data()), WIDTH);
    }

    // Stream output for debugging/testing
    friend std::ostream& operator<<(std::ostream& os, const base_blob& blob) {
        return os << blob.GetHex();
    }
};

/**
 * 160-bit opaque blob (for addresses, Hash160)
 */
class uint160 : public base_blob<160> {
public:
    using base_blob<160>::base_blob;

    /**
     * Parse from hex string.
     * @param str 40-character hex string
     * @return Parsed value, or nullopt if invalid
     */
    static std::optional<uint160> FromHex(std::string_view str);

    /**
     * Parse from user input (allows 0x prefix, shorter strings).
     * @param str Hex string (may be shorter, may have 0x prefix)
     * @return Parsed value, or nullopt if invalid
     */
    static std::optional<uint160> FromUserHex(std::string_view str);
};

/**
 * 256-bit opaque blob (for hashes, txids, block hashes)
 */
class uint256 : public base_blob<256> {
public:
    using base_blob<256>::base_blob;

    static const uint256 ZERO;
    static const uint256 ONE;

    /**
     * Parse from hex string.
     * @param str 64-character hex string
     * @return Parsed value, or nullopt if invalid
     */
    static std::optional<uint256> FromHex(std::string_view str);

    /**
     * Parse from user input (allows 0x prefix, shorter strings).
     * @param str Hex string (may be shorter, may have 0x prefix)
     * @return Parsed value, or nullopt if invalid
     */
    static std::optional<uint256> FromUserHex(std::string_view str);

    /**
     * A cheap hash for use in unordered_map/set.
     * Just returns the first 8 bytes as uint64_t.
     */
    uint64_t GetCheapHash() const {
        uint64_t result;
        std::memcpy(&result, m_data.data(), 8);
        return result;
    }

    /**
     * Get 64-bit value at specified position.
     * @param pos Position (0-3 for uint256)
     * @return 64-bit value at that position
     */
    uint64_t GetUint64(int pos) const {
        uint64_t result;
        std::memcpy(&result, m_data.data() + pos * 8, 8);
        return result;
    }

    /**
     * Arithmetic comparisons (for PoW target comparison)
     * Treats the blob as a little-endian 256-bit number.
     */
    bool IsArithmeticLess(const uint256& other) const {
        for (int i = WIDTH - 1; i >= 0; i--) {
            if (m_data[i] < other.m_data[i]) return true;
            if (m_data[i] > other.m_data[i]) return false;
        }
        return false;
    }
};

// ============================================================================
// Implementation
// ============================================================================

namespace {
    constexpr char hexmap[] = "0123456789abcdef";

    constexpr int HexDigit(char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    }

    /**
     * Check if a string contains only valid hex characters.
     */
    inline bool IsHex(std::string_view str) {
        for (char c : str) {
            if (HexDigit(c) < 0) return false;
        }
        return true;
    }

    /**
     * Remove a prefix from a string_view if present.
     */
    inline std::string_view RemovePrefix(std::string_view str, std::string_view prefix) {
        if (str.size() >= prefix.size() &&
            str.substr(0, prefix.size()) == prefix) {
            return str.substr(prefix.size());
        }
        return str;
    }
}

namespace detail {

/**
 * Parse a hex string into a uintN_t blob.
 *
 * The hex representation is in reverse byte order (most significant byte first).
 * Returns nullopt if:
 *   - Input length is not exactly uintN_t::size() * 2
 *   - Any character is not a valid hex digit
 *
 * @tparam uintN_t The blob type (uint160, uint256, etc.)
 * @param str Hex string (exactly WIDTH*2 characters)
 * @return Parsed blob or nullopt on failure
 */
template <class uintN_t>
std::optional<uintN_t> FromHex(std::string_view str) {
    if (uintN_t::size() * 2 != str.size() || !IsHex(str)) {
        return std::nullopt;
    }

    uintN_t rv;
    uint8_t* p1 = rv.begin();
    uint8_t* pend = rv.end();
    size_t digits = str.size();

    // Parse from end of string (least significant) to beginning
    while (digits > 0 && p1 < pend) {
        *p1 = static_cast<uint8_t>(HexDigit(str[--digits]));
        if (digits > 0) {
            *p1 |= static_cast<uint8_t>(HexDigit(str[--digits]) << 4);
            p1++;
        }
    }
    return rv;
}

/**
 * Parse a hex string with user-friendly handling.
 *
 * Like FromHex but also:
 *   - Allows "0x" or "0X" prefix
 *   - Pads with leading zeros if shorter than expected
 *
 * Designed for parsing user input from RPC/CLI.
 *
 * @tparam uintN_t The blob type (uint160, uint256, etc.)
 * @param input Hex string (may be shorter, may have 0x prefix)
 * @return Parsed blob or nullopt on failure
 */
template <class uintN_t>
std::optional<uintN_t> FromUserHex(std::string_view input) {
    // Remove optional 0x prefix
    input = RemovePrefix(input, "0x");
    input = RemovePrefix(input, "0X");

    constexpr auto expected_size = uintN_t::size() * 2;

    if (input.size() > expected_size) {
        return std::nullopt;  // Too long
    }

    if (input.size() < expected_size) {
        // Pad with leading zeros
        std::string padded(expected_size, '0');
        std::copy(input.begin(), input.end(),
                  padded.begin() + (expected_size - input.size()));
        return FromHex<uintN_t>(padded);
    }

    return FromHex<uintN_t>(input);
}

} // namespace detail

// uint160 static method implementations
inline std::optional<uint160> uint160::FromHex(std::string_view str) {
    return detail::FromHex<uint160>(str);
}

inline std::optional<uint160> uint160::FromUserHex(std::string_view str) {
    return detail::FromUserHex<uint160>(str);
}

// uint256 static method implementations
inline std::optional<uint256> uint256::FromHex(std::string_view str) {
    return detail::FromHex<uint256>(str);
}

inline std::optional<uint256> uint256::FromUserHex(std::string_view str) {
    return detail::FromUserHex<uint256>(str);
}

// base_blob method implementations
template<unsigned int BITS>
std::string base_blob<BITS>::GetHex() const {
    std::string result;
    result.reserve(WIDTH * 2);
    // Reverse for display (most significant byte first)
    for (int i = WIDTH - 1; i >= 0; i--) {
        result.push_back(hexmap[m_data[i] >> 4]);
        result.push_back(hexmap[m_data[i] & 0xF]);
    }
    return result;
}

template<unsigned int BITS>
void base_blob<BITS>::SetHex(const char* psz) {
    m_data.fill(0);

    // Skip leading spaces
    while (*psz == ' ') psz++;

    // Skip 0x prefix
    if (psz[0] == '0' && (psz[1] == 'x' || psz[1] == 'X')) {
        psz += 2;
    }

    // Hex string is reversed (most significant byte first)
    size_t len = std::strlen(psz);
    size_t start = (len > WIDTH * 2) ? (len - WIDTH * 2) : 0;

    int i = WIDTH - 1;
    for (size_t p = start; p < len && i >= 0; p += 2) {
        int hi = HexDigit(psz[p]);
        int lo = (p + 1 < len) ? HexDigit(psz[p + 1]) : 0;
        if (hi < 0 || lo < 0) break;
        m_data[i--] = static_cast<uint8_t>((hi << 4) | lo);
    }
}

template<unsigned int BITS>
base_blob<BITS>::base_blob(const std::string& hex) : m_data{} {
    SetHex(hex);
}

// Static constants
inline const uint256 uint256::ZERO{};
inline const uint256 uint256::ONE{uint8_t{1}};

// Hash for use in std::unordered_map/set
namespace std {
    template<>
    struct hash<uint256> {
        size_t operator()(const uint256& u) const {
            return static_cast<size_t>(u.GetCheapHash());
        }
    };

    template<>
    struct hash<uint160> {
        size_t operator()(const uint160& u) const {
            uint64_t result;
            std::memcpy(&result, u.data(), 8);
            return static_cast<size_t>(result);
        }
    };
}

#endif // INTCOIN_PRIMITIVES_UINT256_H
