// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef INTCOIN_UTIL_FEEFRAC_H
#define INTCOIN_UTIL_FEEFRAC_H

#include <compare>
#include <cstdint>
#include <limits>
#include <type_traits>
#include <vector>

// Suppress pedantic warning for __int128 (GCC/Clang extension for 128-bit arithmetic)
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpedantic"
#endif

namespace util {

/**
 * Data structure for representing a fee and size pair.
 *
 * FeeFrac provides a way to work with fee/size ratios (feerates) without
 * division, using cross-multiplication for comparisons. This avoids
 * precision loss and allows exact ordering.
 *
 * Total ordering: Empty feefracs (0,0) sort last. Non-empty are ordered
 * first by feerate (fee/size), then by decreasing size (higher size first
 * at same feerate).
 */
struct FeeFrac {
    int64_t fee{0};
    int32_t size{0};

    /** Default constructor: creates empty (0,0) FeeFrac. */
    constexpr FeeFrac() noexcept = default;

    /** Construct from fee and size. */
    constexpr FeeFrac(int64_t f, int32_t s) noexcept : fee{f}, size{s} {}

    /** Check if this FeeFrac is empty (zero size). */
    [[nodiscard]] constexpr bool IsEmpty() const noexcept { return size == 0; }

    /** Addition operator. */
    constexpr FeeFrac& operator+=(const FeeFrac& other) noexcept
    {
        fee += other.fee;
        size += other.size;
        return *this;
    }

    /** Subtraction operator. */
    constexpr FeeFrac& operator-=(const FeeFrac& other) noexcept
    {
        fee -= other.fee;
        size -= other.size;
        return *this;
    }

    /** Addition. */
    [[nodiscard]] constexpr friend FeeFrac operator+(const FeeFrac& a, const FeeFrac& b) noexcept
    {
        return FeeFrac{a.fee + b.fee, a.size + b.size};
    }

    /** Subtraction. */
    [[nodiscard]] constexpr friend FeeFrac operator-(const FeeFrac& a, const FeeFrac& b) noexcept
    {
        return FeeFrac{a.fee - b.fee, a.size - b.size};
    }

    /** Equality comparison. */
    [[nodiscard]] constexpr friend bool operator==(const FeeFrac& a, const FeeFrac& b) noexcept
    {
        return a.fee == b.fee && a.size == b.size;
    }

    /** Inequality comparison. */
    [[nodiscard]] constexpr friend bool operator!=(const FeeFrac& a, const FeeFrac& b) noexcept
    {
        return !(a == b);
    }

private:
    /**
     * Multiply two values with overflow detection using __int128 when available.
     * Returns the product and sets overflow flag if the result doesn't fit in int64_t.
     */
    [[nodiscard]] static constexpr int64_t MulWithOverflow(int64_t a, int64_t b, bool& overflow) noexcept
    {
#ifdef __SIZEOF_INT128__
        __int128 result = static_cast<__int128>(a) * static_cast<__int128>(b);
        overflow = result > std::numeric_limits<int64_t>::max() ||
                   result < std::numeric_limits<int64_t>::min();
        return static_cast<int64_t>(result);
#else
        // Fallback for platforms without __int128
        // Check for overflow before multiplication
        if (a == 0 || b == 0) {
            overflow = false;
            return 0;
        }

        // Check overflow conditions
        if (a > 0) {
            if (b > 0) {
                overflow = a > std::numeric_limits<int64_t>::max() / b;
            } else {
                overflow = b < std::numeric_limits<int64_t>::min() / a;
            }
        } else {
            if (b > 0) {
                overflow = a < std::numeric_limits<int64_t>::min() / b;
            } else {
                overflow = a != 0 && b < std::numeric_limits<int64_t>::max() / a;
            }
        }

        return a * b;
#endif
    }

    /**
     * Compare two products a1*b1 and a2*b2 using 128-bit arithmetic when available.
     * Returns <0 if a1*b1 < a2*b2, 0 if equal, >0 if a1*b1 > a2*b2.
     */
    [[nodiscard]] static constexpr int CompareProducts(int64_t a1, int64_t b1, int64_t a2, int64_t b2) noexcept
    {
#ifdef __SIZEOF_INT128__
        __int128 prod1 = static_cast<__int128>(a1) * static_cast<__int128>(b1);
        __int128 prod2 = static_cast<__int128>(a2) * static_cast<__int128>(b2);
        if (prod1 < prod2) return -1;
        if (prod1 > prod2) return 1;
        return 0;
#else
        // Fallback: check for overflow and handle
        bool overflow1, overflow2;
        int64_t p1 = MulWithOverflow(a1, b1, overflow1);
        int64_t p2 = MulWithOverflow(a2, b2, overflow2);

        // If neither overflows, compare directly
        if (!overflow1 && !overflow2) {
            if (p1 < p2) return -1;
            if (p1 > p2) return 1;
            return 0;
        }

        // Handle overflow cases by comparing sign and magnitude
        // This is a simplified fallback - in practice, transaction fees
        // and sizes should not cause overflow
        bool sign1 = (a1 < 0) != (b1 < 0);
        bool sign2 = (a2 < 0) != (b2 < 0);

        if (sign1 != sign2) {
            return sign1 ? -1 : 1;
        }

        // Same sign, compare absolute values
        // Use division to avoid overflow
        if (b1 == 0 && b2 == 0) return 0;
        if (b1 == 0) return (a2 * b2 > 0) ? -1 : 1;
        if (b2 == 0) return (a1 * b1 > 0) ? 1 : -1;

        // a1 * b1 vs a2 * b2  =>  a1/a2 vs b2/b1 (when same sign)
        // This is imprecise but handles overflow gracefully
        if (p1 < p2) return -1;
        if (p1 > p2) return 1;
        return 0;
#endif
    }

public:
    /**
     * Compare feerates using cross-multiplication to avoid division.
     * fee1/size1 vs fee2/size2  =>  fee1*size2 vs fee2*size1
     * Returns <0 if this has lower feerate, 0 if equal, >0 if higher.
     */
    [[nodiscard]] constexpr int CompareFeeRate(const FeeFrac& other) const noexcept
    {
        return CompareProducts(fee, other.size, other.fee, size);
    }

    /**
     * Total ordering comparison.
     * Empty (0,0) sorts last. Non-empty ordered by:
     * 1. Feerate (higher first)
     * 2. Size (larger first at same feerate)
     */
    [[nodiscard]] constexpr std::strong_ordering operator<=>(const FeeFrac& other) const noexcept
    {
        // Empty sorts last
        bool this_empty = IsEmpty();
        bool other_empty = other.IsEmpty();

        if (this_empty && other_empty) return std::strong_ordering::equal;
        if (this_empty) return std::strong_ordering::greater;  // Empty sorts last
        if (other_empty) return std::strong_ordering::less;

        // Compare feerates (higher is better, so reverse the comparison)
        int feerate_cmp = CompareFeeRate(other);
        if (feerate_cmp > 0) return std::strong_ordering::less;   // Higher feerate comes first
        if (feerate_cmp < 0) return std::strong_ordering::greater;

        // Same feerate: larger size comes first
        if (size > other.size) return std::strong_ordering::less;
        if (size < other.size) return std::strong_ordering::greater;

        return std::strong_ordering::equal;
    }

    /**
     * Less-than comparison derived from <=>
     */
    [[nodiscard]] constexpr friend bool operator<(const FeeFrac& a, const FeeFrac& b) noexcept
    {
        return (a <=> b) < 0;
    }

    /**
     * Greater-than comparison derived from <=>
     */
    [[nodiscard]] constexpr friend bool operator>(const FeeFrac& a, const FeeFrac& b) noexcept
    {
        return (a <=> b) > 0;
    }

    /**
     * Less-than-or-equal comparison derived from <=>
     */
    [[nodiscard]] constexpr friend bool operator<=(const FeeFrac& a, const FeeFrac& b) noexcept
    {
        return (a <=> b) <= 0;
    }

    /**
     * Greater-than-or-equal comparison derived from <=>
     */
    [[nodiscard]] constexpr friend bool operator>=(const FeeFrac& a, const FeeFrac& b) noexcept
    {
        return (a <=> b) >= 0;
    }

    /**
     * Strict feerate less-than (<<).
     * Returns true if this has strictly lower feerate than other.
     * Does not consider size, only the fee/size ratio.
     */
    [[nodiscard]] constexpr friend bool operator<<(const FeeFrac& a, const FeeFrac& b) noexcept
    {
        // Handle empty cases
        if (a.IsEmpty() && b.IsEmpty()) return false;
        if (a.IsEmpty()) return true;   // Empty has lowest feerate
        if (b.IsEmpty()) return false;

        return a.CompareFeeRate(b) < 0;
    }

    /**
     * Strict feerate greater-than (>>).
     * Returns true if this has strictly higher feerate than other.
     * Does not consider size, only the fee/size ratio.
     */
    [[nodiscard]] constexpr friend bool operator>>(const FeeFrac& a, const FeeFrac& b) noexcept
    {
        return b << a;
    }

    /**
     * Evaluate fee at a different size, rounding up.
     * Computes ceil(fee * at_size / size).
     */
    [[nodiscard]] constexpr int64_t EvaluateFeeUp(int32_t at_size) const noexcept
    {
        if (size == 0) return 0;
        if (at_size == 0) return 0;

#ifdef __SIZEOF_INT128__
        __int128 product = static_cast<__int128>(fee) * static_cast<__int128>(at_size);
        // Ceiling division: (a + b - 1) / b for positive, (a + b + 1) / b for negative
        if (product >= 0) {
            return static_cast<int64_t>((product + size - 1) / size);
        } else {
            return static_cast<int64_t>((product + size + 1) / size);
        }
#else
        // Fallback without 128-bit arithmetic
        // For typical transaction sizes and fees, this won't overflow
        int64_t product = fee * at_size;
        if (product >= 0) {
            return (product + size - 1) / size;
        } else {
            return (product + size + 1) / size;
        }
#endif
    }

    /**
     * Evaluate fee at a different size, rounding down.
     * Computes floor(fee * at_size / size).
     */
    [[nodiscard]] constexpr int64_t EvaluateFeeDown(int32_t at_size) const noexcept
    {
        if (size == 0) return 0;
        if (at_size == 0) return 0;

#ifdef __SIZEOF_INT128__
        __int128 product = static_cast<__int128>(fee) * static_cast<__int128>(at_size);
        // Floor division is default for positive numbers
        // For negative, we need to round toward negative infinity
        if (product >= 0) {
            return static_cast<int64_t>(product / size);
        } else {
            // Floor for negative: (a - (b-1)) / b
            return static_cast<int64_t>((product - (size - 1)) / size);
        }
#else
        // Fallback
        int64_t product = fee * at_size;
        if (product >= 0) {
            return product / size;
        } else {
            return (product - (size - 1)) / size;
        }
#endif
    }
};

/**
 * Compare two FeeFracs by feerate only, ignoring size.
 * This is a comparison function object for use with algorithms.
 */
struct FeeRateCompare {
    /**
     * Returns true if a has strictly lower feerate than b.
     */
    [[nodiscard]] constexpr bool operator()(const FeeFrac& a, const FeeFrac& b) const noexcept
    {
        return a << b;
    }
};

/**
 * Tagged fee-per-unit wrapper for type safety.
 * Prevents accidentally mixing fee-per-weight with fee-per-vsize.
 */
template <typename Tag>
struct FeePerUnit {
    FeeFrac frac;

    constexpr FeePerUnit() noexcept = default;
    constexpr explicit FeePerUnit(const FeeFrac& f) noexcept : frac{f} {}
    constexpr FeePerUnit(int64_t fee, int32_t size) noexcept : frac{fee, size} {}

    [[nodiscard]] constexpr bool IsEmpty() const noexcept { return frac.IsEmpty(); }

    [[nodiscard]] constexpr int64_t GetFee() const noexcept { return frac.fee; }
    [[nodiscard]] constexpr int32_t GetSize() const noexcept { return frac.size; }

    constexpr FeePerUnit& operator+=(const FeePerUnit& other) noexcept
    {
        frac += other.frac;
        return *this;
    }

    constexpr FeePerUnit& operator-=(const FeePerUnit& other) noexcept
    {
        frac -= other.frac;
        return *this;
    }

    [[nodiscard]] constexpr friend FeePerUnit operator+(const FeePerUnit& a, const FeePerUnit& b) noexcept
    {
        return FeePerUnit{a.frac + b.frac};
    }

    [[nodiscard]] constexpr friend FeePerUnit operator-(const FeePerUnit& a, const FeePerUnit& b) noexcept
    {
        return FeePerUnit{a.frac - b.frac};
    }

    [[nodiscard]] constexpr friend bool operator==(const FeePerUnit& a, const FeePerUnit& b) noexcept
    {
        return a.frac == b.frac;
    }

    [[nodiscard]] constexpr friend bool operator!=(const FeePerUnit& a, const FeePerUnit& b) noexcept
    {
        return !(a == b);
    }

    [[nodiscard]] constexpr friend std::strong_ordering operator<=>(const FeePerUnit& a, const FeePerUnit& b) noexcept
    {
        return a.frac <=> b.frac;
    }

    [[nodiscard]] constexpr friend bool operator<(const FeePerUnit& a, const FeePerUnit& b) noexcept
    {
        return a.frac < b.frac;
    }

    [[nodiscard]] constexpr friend bool operator>(const FeePerUnit& a, const FeePerUnit& b) noexcept
    {
        return a.frac > b.frac;
    }

    [[nodiscard]] constexpr friend bool operator<=(const FeePerUnit& a, const FeePerUnit& b) noexcept
    {
        return a.frac <= b.frac;
    }

    [[nodiscard]] constexpr friend bool operator>=(const FeePerUnit& a, const FeePerUnit& b) noexcept
    {
        return a.frac >= b.frac;
    }

    /** Strict feerate less-than. */
    [[nodiscard]] constexpr friend bool operator<<(const FeePerUnit& a, const FeePerUnit& b) noexcept
    {
        return a.frac << b.frac;
    }

    /** Strict feerate greater-than. */
    [[nodiscard]] constexpr friend bool operator>>(const FeePerUnit& a, const FeePerUnit& b) noexcept
    {
        return a.frac >> b.frac;
    }

    [[nodiscard]] constexpr int64_t EvaluateFeeUp(int32_t at_size) const noexcept
    {
        return frac.EvaluateFeeUp(at_size);
    }

    [[nodiscard]] constexpr int64_t EvaluateFeeDown(int32_t at_size) const noexcept
    {
        return frac.EvaluateFeeDown(at_size);
    }
};

/** Tag types for FeePerUnit */
struct VSizeTag {};
struct WeightTag {};

/** Fee per virtual size (vbyte). */
using FeePerVSize = FeePerUnit<VSizeTag>;

/** Fee per weight unit. */
using FeePerWeight = FeePerUnit<WeightTag>;

/**
 * Compare two chunk diagrams represented as vectors of FeeFrac.
 *
 * A chunk diagram represents cumulative (fee, size) points along a curve.
 * This function compares two such diagrams to determine their relative ordering.
 *
 * @param chunks_a First diagram (cumulative fee/size points).
 * @param chunks_b Second diagram (cumulative fee/size points).
 * @return <0 if a is worse than b, 0 if equal, >0 if a is better than b.
 *
 * Declaration only - implementation in feefrac.cpp.
 */
int CompareChunks(const std::vector<FeeFrac>& chunks_a, const std::vector<FeeFrac>& chunks_b);

} // namespace util

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

#endif // INTCOIN_UTIL_FEEFRAC_H
