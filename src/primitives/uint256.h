// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_PRIMITIVES_UINT256_H
#define INTCOIN_PRIMITIVES_UINT256_H

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <ostream>
#include <span>
#include <stdexcept>
#include <string>

/**
 * Template base class for fixed-size opaque blobs.
 */
template<unsigned int BITS>
class base_blob {
protected:
    static constexpr int WIDTH = BITS / 8;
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
        for (uint8_t b : m_data) {
            if (b != 0) return false;
        }
        return true;
    }

    constexpr void SetNull() {
        m_data.fill(0);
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
     * A cheap hash for use in unordered_map/set.
     * Just returns the first 8 bytes as uint64_t.
     */
    uint64_t GetCheapHash() const {
        uint64_t result;
        std::memcpy(&result, m_data.data(), 8);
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

// Implementation of hex conversion

namespace {
    constexpr char hexmap[] = "0123456789abcdef";

    constexpr int HexDigit(char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    }
}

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
