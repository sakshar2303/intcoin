// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_PRIMITIVES_ARITH_UINT256_H
#define INTCOIN_PRIMITIVES_ARITH_UINT256_H

#include <compare>
#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>

class uint256;

/**
 * Exception type for arithmetic uint operations.
 */
class uint_error : public std::runtime_error {
public:
    explicit uint_error(const std::string& str) : std::runtime_error(str) {}
};

/**
 * Template base class for unsigned big integers.
 *
 * Used for arithmetic operations on large numbers (difficulty targets, etc).
 * Unlike base_blob which is for opaque data, this supports full arithmetic.
 */
template <unsigned int BITS>
class base_uint {
protected:
    static_assert(BITS / 32 > 0 && BITS % 32 == 0,
                  "Template parameter BITS must be a positive multiple of 32.");
    static constexpr int WIDTH = BITS / 32;

    /** Big integer represented with 32-bit digits, least-significant first. */
    uint32_t pn[WIDTH];

public:
    constexpr base_uint() {
        for (int i = 0; i < WIDTH; i++)
            pn[i] = 0;
    }

    base_uint(const base_uint& b) = default;
    base_uint& operator=(const base_uint& b) = default;

    constexpr base_uint(uint64_t b) {
        pn[0] = static_cast<uint32_t>(b);
        pn[1] = static_cast<uint32_t>(b >> 32);
        for (int i = 2; i < WIDTH; i++)
            pn[i] = 0;
    }

    base_uint operator~() const {
        base_uint ret;
        for (int i = 0; i < WIDTH; i++)
            ret.pn[i] = ~pn[i];
        return ret;
    }

    base_uint operator-() const {
        base_uint ret;
        for (int i = 0; i < WIDTH; i++)
            ret.pn[i] = ~pn[i];
        ++ret;
        return ret;
    }

    double getdouble() const {
        double ret = 0.0;
        double fact = 1.0;
        for (int i = 0; i < WIDTH; i++) {
            ret += fact * pn[i];
            fact *= 4294967296.0;  // 2^32
        }
        return ret;
    }

    base_uint& operator=(uint64_t b) {
        pn[0] = static_cast<uint32_t>(b);
        pn[1] = static_cast<uint32_t>(b >> 32);
        for (int i = 2; i < WIDTH; i++)
            pn[i] = 0;
        return *this;
    }

    base_uint& operator^=(const base_uint& b) {
        for (int i = 0; i < WIDTH; i++)
            pn[i] ^= b.pn[i];
        return *this;
    }

    base_uint& operator&=(const base_uint& b) {
        for (int i = 0; i < WIDTH; i++)
            pn[i] &= b.pn[i];
        return *this;
    }

    base_uint& operator|=(const base_uint& b) {
        for (int i = 0; i < WIDTH; i++)
            pn[i] |= b.pn[i];
        return *this;
    }

    base_uint& operator^=(uint64_t b) {
        pn[0] ^= static_cast<uint32_t>(b);
        pn[1] ^= static_cast<uint32_t>(b >> 32);
        return *this;
    }

    base_uint& operator|=(uint64_t b) {
        pn[0] |= static_cast<uint32_t>(b);
        pn[1] |= static_cast<uint32_t>(b >> 32);
        return *this;
    }

    base_uint& operator<<=(unsigned int shift) {
        base_uint a(*this);
        for (int i = 0; i < WIDTH; i++)
            pn[i] = 0;
        int k = shift / 32;
        shift = shift % 32;
        for (int i = 0; i < WIDTH; i++) {
            if (i + k + 1 < WIDTH && shift != 0)
                pn[i + k + 1] |= (a.pn[i] >> (32 - shift));
            if (i + k < WIDTH)
                pn[i + k] |= (a.pn[i] << shift);
        }
        return *this;
    }

    base_uint& operator>>=(unsigned int shift) {
        base_uint a(*this);
        for (int i = 0; i < WIDTH; i++)
            pn[i] = 0;
        int k = shift / 32;
        shift = shift % 32;
        for (int i = 0; i < WIDTH; i++) {
            if (i - k - 1 >= 0 && shift != 0)
                pn[i - k - 1] |= (a.pn[i] << (32 - shift));
            if (i - k >= 0)
                pn[i - k] |= (a.pn[i] >> shift);
        }
        return *this;
    }

    base_uint& operator+=(const base_uint& b) {
        uint64_t carry = 0;
        for (int i = 0; i < WIDTH; i++) {
            uint64_t n = carry + pn[i] + b.pn[i];
            pn[i] = n & 0xffffffff;
            carry = n >> 32;
        }
        return *this;
    }

    base_uint& operator-=(const base_uint& b) {
        *this += -b;
        return *this;
    }

    base_uint& operator+=(uint64_t b64) {
        base_uint b;
        b = b64;
        *this += b;
        return *this;
    }

    base_uint& operator-=(uint64_t b64) {
        base_uint b;
        b = b64;
        *this += -b;
        return *this;
    }

    base_uint& operator*=(uint32_t b32) {
        uint64_t carry = 0;
        for (int i = 0; i < WIDTH; i++) {
            uint64_t n = carry + static_cast<uint64_t>(b32) * pn[i];
            pn[i] = n & 0xffffffff;
            carry = n >> 32;
        }
        return *this;
    }

    base_uint& operator*=(const base_uint& b) {
        base_uint a;
        for (int j = 0; j < WIDTH; j++) {
            uint64_t carry = 0;
            for (int i = 0; i + j < WIDTH; i++) {
                uint64_t n = carry + a.pn[i + j] +
                             static_cast<uint64_t>(pn[j]) * b.pn[i];
                a.pn[i + j] = n & 0xffffffff;
                carry = n >> 32;
            }
        }
        *this = a;
        return *this;
    }

    base_uint& operator/=(const base_uint& b) {
        base_uint div = b;      // make a copy for shifting
        base_uint num = *this;  // make a copy for remainder
        *this = 0;              // quotient

        int numBits = num.bits();
        int divBits = div.bits();
        if (divBits == 0)
            throw uint_error("Division by zero");
        if (divBits > numBits)
            return *this;  // result is 0

        int shift = numBits - divBits;
        div <<= shift;
        while (shift >= 0) {
            if (num >= div) {
                num -= div;
                pn[shift / 32] |= (1U << (shift & 31));
            }
            div >>= 1;
            shift--;
        }
        return *this;
    }

    base_uint& operator++() {
        int i = 0;
        while (i < WIDTH && ++pn[i] == 0)
            i++;
        return *this;
    }

    base_uint operator++(int) {
        const base_uint ret = *this;
        ++(*this);
        return ret;
    }

    base_uint& operator--() {
        int i = 0;
        while (i < WIDTH && --pn[i] == std::numeric_limits<uint32_t>::max())
            i++;
        return *this;
    }

    base_uint operator--(int) {
        const base_uint ret = *this;
        --(*this);
        return ret;
    }

    /**
     * Numeric ordering.
     * Compares from most significant to least significant digit.
     */
    int CompareTo(const base_uint& b) const {
        for (int i = WIDTH - 1; i >= 0; i--) {
            if (pn[i] < b.pn[i])
                return -1;
            if (pn[i] > b.pn[i])
                return 1;
        }
        return 0;
    }

    bool EqualTo(uint64_t b) const {
        for (int i = WIDTH - 1; i >= 2; i--) {
            if (pn[i] != 0)
                return false;
        }
        if (pn[1] != static_cast<uint32_t>(b >> 32))
            return false;
        if (pn[0] != static_cast<uint32_t>(b))
            return false;
        return true;
    }

    friend inline base_uint operator+(const base_uint& a, const base_uint& b) {
        return base_uint(a) += b;
    }
    friend inline base_uint operator-(const base_uint& a, const base_uint& b) {
        return base_uint(a) -= b;
    }
    friend inline base_uint operator*(const base_uint& a, const base_uint& b) {
        return base_uint(a) *= b;
    }
    friend inline base_uint operator/(const base_uint& a, const base_uint& b) {
        return base_uint(a) /= b;
    }
    friend inline base_uint operator|(const base_uint& a, const base_uint& b) {
        return base_uint(a) |= b;
    }
    friend inline base_uint operator&(const base_uint& a, const base_uint& b) {
        return base_uint(a) &= b;
    }
    friend inline base_uint operator^(const base_uint& a, const base_uint& b) {
        return base_uint(a) ^= b;
    }
    friend inline base_uint operator>>(const base_uint& a, int shift) {
        return base_uint(a) >>= shift;
    }
    friend inline base_uint operator<<(const base_uint& a, int shift) {
        return base_uint(a) <<= shift;
    }
    friend inline base_uint operator*(const base_uint& a, uint32_t b) {
        return base_uint(a) *= b;
    }
    friend inline bool operator==(const base_uint& a, const base_uint& b) {
        return std::memcmp(a.pn, b.pn, sizeof(a.pn)) == 0;
    }
    friend inline std::strong_ordering operator<=>(const base_uint& a, const base_uint& b) {
        return a.CompareTo(b) <=> 0;
    }
    friend inline bool operator==(const base_uint& a, uint64_t b) {
        return a.EqualTo(b);
    }

    /** Hex encoding of the number (most significant digits first). */
    std::string GetHex() const {
        static const char hexmap[] = "0123456789abcdef";
        std::string result;
        result.reserve(WIDTH * 8);
        for (int i = WIDTH - 1; i >= 0; i--) {
            for (int j = 28; j >= 0; j -= 4) {
                result.push_back(hexmap[(pn[i] >> j) & 0xf]);
            }
        }
        // Remove leading zeros but keep at least one digit
        size_t firstNonZero = result.find_first_not_of('0');
        if (firstNonZero == std::string::npos) {
            return "0";
        }
        return result.substr(firstNonZero);
    }

    std::string ToString() const {
        return GetHex();
    }

    unsigned int size() const {
        return sizeof(pn);
    }

    /**
     * Returns the position of the highest bit set plus one,
     * or zero if the value is zero.
     */
    unsigned int bits() const {
        for (int pos = WIDTH - 1; pos >= 0; pos--) {
            if (pn[pos]) {
                for (int nbits = 31; nbits > 0; nbits--) {
                    if (pn[pos] & (1U << nbits))
                        return 32 * pos + nbits + 1;
                }
                return 32 * pos + 1;
            }
        }
        return 0;
    }

    uint64_t GetLow64() const {
        static_assert(WIDTH >= 2, "WIDTH must be at least 2");
        return pn[0] | (static_cast<uint64_t>(pn[1]) << 32);
    }
};

/**
 * 256-bit unsigned big integer.
 *
 * Used for difficulty target calculations and compact encoding (nBits).
 */
class arith_uint256 : public base_uint<256> {
public:
    constexpr arith_uint256() = default;
    constexpr arith_uint256(const base_uint<256>& b) : base_uint<256>(b) {}
    constexpr arith_uint256(uint64_t b) : base_uint<256>(b) {}

    /**
     * The "compact" format is a representation of a whole number N
     * using an unsigned 32-bit number similar to floating point.
     *
     * The most significant 8 bits are the unsigned exponent of base 256.
     * This exponent can be thought of as "number of bytes of N".
     * The lower 23 bits are the mantissa.
     * Bit number 24 (0x800000) represents the sign of N.
     *
     * N = (-1^sign) * mantissa * 256^(exponent-3)
     *
     * Examples:
     *   0x1234560000 is compact 0x05123456
     *   0xc0de000000 is compact 0x0600c0de
     *
     * INTcoin uses this format for encoding difficulty targets (nBits field).
     * Since targets are unsigned 256-bit quantities, the sign bit complexity
     * is largely historical.
     */
    arith_uint256& SetCompact(uint32_t nCompact, bool* pfNegative = nullptr,
                              bool* pfOverflow = nullptr) {
        int nSize = nCompact >> 24;
        uint32_t nWord = nCompact & 0x007fffff;
        if (nSize <= 3) {
            nWord >>= 8 * (3 - nSize);
            *this = nWord;
        } else {
            *this = nWord;
            *this <<= 8 * (nSize - 3);
        }
        if (pfNegative)
            *pfNegative = nWord != 0 && (nCompact & 0x00800000) != 0;
        if (pfOverflow)
            *pfOverflow = nWord != 0 &&
                          ((nSize > 34) ||
                           (nWord > 0xff && nSize > 33) ||
                           (nWord > 0xffff && nSize > 32));
        return *this;
    }

    uint32_t GetCompact(bool fNegative = false) const {
        int nSize = (bits() + 7) / 8;
        uint32_t nCompact = 0;
        if (nSize <= 3) {
            nCompact = GetLow64() << 8 * (3 - nSize);
        } else {
            arith_uint256 bn = *this >> 8 * (nSize - 3);
            nCompact = bn.GetLow64();
        }
        // The 0x00800000 bit denotes the sign.
        // Thus, if it is already set, divide the mantissa by 256 and
        // increase the exponent.
        if (nCompact & 0x00800000) {
            nCompact >>= 8;
            nSize++;
        }
        if (nSize > 0xff) {
            // Overflow - return max value
            return 0xff000000;
        }
        nCompact |= nSize << 24;
        nCompact |= (fNegative && (nCompact & 0x007fffff) ? 0x00800000 : 0);
        return nCompact;
    }

    friend uint256 ArithToUint256(const arith_uint256&);
    friend arith_uint256 UintToArith256(const uint256&);
};

// Ensure trivially copyable for performance
static_assert(std::is_trivially_copyable_v<arith_uint256>);

/**
 * Convert arith_uint256 to uint256 (opaque blob).
 */
uint256 ArithToUint256(const arith_uint256& a);

/**
 * Convert uint256 (opaque blob) to arith_uint256.
 */
arith_uint256 UintToArith256(const uint256& a);

#endif // INTCOIN_PRIMITIVES_ARITH_UINT256_H
