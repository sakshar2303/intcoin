// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_UTIL_OVERFLOW_H
#define INTCOIN_UTIL_OVERFLOW_H

#include <cstdint>
#include <limits>
#include <optional>
#include <type_traits>

namespace util {

// ============================================================================
// Compiler Builtin Detection
// ============================================================================

// Check for compiler builtins availability
#if defined(__GNUC__) || defined(__clang__)
#define HAVE_BUILTIN_OVERFLOW 1
#else
#define HAVE_BUILTIN_OVERFLOW 0
#endif

// ============================================================================
// Overflow-Detecting Arithmetic (returns true on overflow)
// ============================================================================

/**
 * Add two integers with overflow detection.
 *
 * @param a First operand
 * @param b Second operand
 * @param result Output parameter for the result (only valid if no overflow)
 * @return true if overflow occurred, false otherwise
 */
template<typename T>
[[nodiscard]] constexpr bool AddOverflow(T a, T b, T* result) noexcept
{
    static_assert(std::is_integral_v<T>, "AddOverflow requires integral type");

#if HAVE_BUILTIN_OVERFLOW
    return __builtin_add_overflow(a, b, result);
#else
    if constexpr (std::is_unsigned_v<T>) {
        // Unsigned: overflow if result wraps (becomes less than operand)
        *result = a + b;
        return *result < a;
    } else {
        // Signed: check for overflow before performing addition
        if (b > 0 && a > std::numeric_limits<T>::max() - b) {
            return true; // Positive overflow
        }
        if (b < 0 && a < std::numeric_limits<T>::min() - b) {
            return true; // Negative overflow
        }
        *result = a + b;
        return false;
    }
#endif
}

/**
 * Subtract two integers with overflow detection.
 *
 * @param a First operand (minuend)
 * @param b Second operand (subtrahend)
 * @param result Output parameter for the result (only valid if no overflow)
 * @return true if overflow occurred, false otherwise
 */
template<typename T>
[[nodiscard]] constexpr bool SubOverflow(T a, T b, T* result) noexcept
{
    static_assert(std::is_integral_v<T>, "SubOverflow requires integral type");

#if HAVE_BUILTIN_OVERFLOW
    return __builtin_sub_overflow(a, b, result);
#else
    if constexpr (std::is_unsigned_v<T>) {
        // Unsigned: overflow (underflow) if b > a
        *result = a - b;
        return b > a;
    } else {
        // Signed: check for overflow before performing subtraction
        if (b < 0 && a > std::numeric_limits<T>::max() + b) {
            return true; // Positive overflow
        }
        if (b > 0 && a < std::numeric_limits<T>::min() + b) {
            return true; // Negative overflow
        }
        *result = a - b;
        return false;
    }
#endif
}

/**
 * Multiply two integers with overflow detection.
 *
 * @param a First operand
 * @param b Second operand
 * @param result Output parameter for the result (only valid if no overflow)
 * @return true if overflow occurred, false otherwise
 */
template<typename T>
[[nodiscard]] constexpr bool MulOverflow(T a, T b, T* result) noexcept
{
    static_assert(std::is_integral_v<T>, "MulOverflow requires integral type");

#if HAVE_BUILTIN_OVERFLOW
    return __builtin_mul_overflow(a, b, result);
#else
    if constexpr (std::is_unsigned_v<T>) {
        // Unsigned: overflow if a * b > max, which is a > max / b (when b != 0)
        if (a == 0 || b == 0) {
            *result = 0;
            return false;
        }
        if (a > std::numeric_limits<T>::max() / b) {
            return true;
        }
        *result = a * b;
        return false;
    } else {
        // Signed multiplication overflow detection
        if (a == 0 || b == 0) {
            *result = 0;
            return false;
        }

        // Handle special case of min value (can't negate safely)
        if (a == std::numeric_limits<T>::min()) {
            // min * b overflows unless b is 0 or 1
            if (b != 1) {
                return true;
            }
            *result = a;
            return false;
        }
        if (b == std::numeric_limits<T>::min()) {
            // a * min overflows unless a is 0 or 1
            if (a != 1) {
                return true;
            }
            *result = b;
            return false;
        }

        // Check overflow using absolute values
        T abs_a = a < 0 ? -a : a;
        T abs_b = b < 0 ? -b : b;

        if (abs_a > std::numeric_limits<T>::max() / abs_b) {
            return true;
        }

        // Check for overflow to min when result should be negative
        T product = a * b;
        bool result_negative = (a < 0) != (b < 0);
        if (result_negative && product > 0) {
            return true;
        }
        if (!result_negative && product < 0) {
            return true;
        }

        *result = product;
        return false;
    }
#endif
}

// ============================================================================
// Checked Arithmetic (returns std::optional)
// ============================================================================

/**
 * Add two integers, returning nullopt on overflow.
 *
 * @param a First operand
 * @param b Second operand
 * @return std::optional containing the result, or nullopt on overflow
 */
template<typename T>
[[nodiscard]] constexpr std::optional<T> CheckedAdd(T a, T b) noexcept
{
    T result;
    if (AddOverflow(a, b, &result)) {
        return std::nullopt;
    }
    return result;
}

/**
 * Subtract two integers, returning nullopt on overflow.
 *
 * @param a First operand (minuend)
 * @param b Second operand (subtrahend)
 * @return std::optional containing the result, or nullopt on overflow
 */
template<typename T>
[[nodiscard]] constexpr std::optional<T> CheckedSub(T a, T b) noexcept
{
    T result;
    if (SubOverflow(a, b, &result)) {
        return std::nullopt;
    }
    return result;
}

/**
 * Multiply two integers, returning nullopt on overflow.
 *
 * @param a First operand
 * @param b Second operand
 * @return std::optional containing the result, or nullopt on overflow
 */
template<typename T>
[[nodiscard]] constexpr std::optional<T> CheckedMul(T a, T b) noexcept
{
    T result;
    if (MulOverflow(a, b, &result)) {
        return std::nullopt;
    }
    return result;
}

// ============================================================================
// Saturating Arithmetic (clamps to min/max on overflow)
// ============================================================================

/**
 * Add two integers with saturation (clamps to max/min on overflow).
 *
 * For unsigned types: saturates to max on overflow
 * For signed types: saturates to max on positive overflow, min on negative overflow
 *
 * @param a First operand
 * @param b Second operand
 * @return The sum, or the saturated value on overflow
 */
template<typename T>
[[nodiscard]] constexpr T SaturatingAdd(T a, T b) noexcept
{
    static_assert(std::is_integral_v<T>, "SaturatingAdd requires integral type");

    T result;
    if (AddOverflow(a, b, &result)) {
        if constexpr (std::is_unsigned_v<T>) {
            return std::numeric_limits<T>::max();
        } else {
            // For signed: determine direction of overflow
            // If b is positive and we overflowed, it's positive overflow
            // If b is negative and we overflowed, it's negative overflow
            return (b > 0) ? std::numeric_limits<T>::max()
                           : std::numeric_limits<T>::min();
        }
    }
    return result;
}

/**
 * Subtract two integers with saturation (clamps to max/min on overflow).
 *
 * For unsigned types: saturates to 0 on underflow
 * For signed types: saturates to max on positive overflow, min on negative overflow
 *
 * @param a First operand (minuend)
 * @param b Second operand (subtrahend)
 * @return The difference, or the saturated value on overflow
 */
template<typename T>
[[nodiscard]] constexpr T SaturatingSub(T a, T b) noexcept
{
    static_assert(std::is_integral_v<T>, "SaturatingSub requires integral type");

    T result;
    if (SubOverflow(a, b, &result)) {
        if constexpr (std::is_unsigned_v<T>) {
            return T{0}; // Underflow for unsigned
        } else {
            // For signed: a - b overflows
            // If b is negative (like subtracting -5 = adding 5) and we overflow, it's positive
            // If b is positive (subtracting a large number) and we overflow, it's negative
            return (b < 0) ? std::numeric_limits<T>::max()
                           : std::numeric_limits<T>::min();
        }
    }
    return result;
}

/**
 * Multiply two integers with saturation (clamps to max/min on overflow).
 *
 * For unsigned types: saturates to max on overflow
 * For signed types: saturates based on sign of result
 *
 * @param a First operand
 * @param b Second operand
 * @return The product, or the saturated value on overflow
 */
template<typename T>
[[nodiscard]] constexpr T SaturatingMul(T a, T b) noexcept
{
    static_assert(std::is_integral_v<T>, "SaturatingMul requires integral type");

    T result;
    if (MulOverflow(a, b, &result)) {
        if constexpr (std::is_unsigned_v<T>) {
            return std::numeric_limits<T>::max();
        } else {
            // Determine sign of intended result
            bool negative = (a < 0) != (b < 0);
            return negative ? std::numeric_limits<T>::min()
                            : std::numeric_limits<T>::max();
        }
    }
    return result;
}

// ============================================================================
// Convenience Type Aliases
// ============================================================================

// Common integer type explicit instantiations for documentation purposes
// All template functions work with: int8_t, uint8_t, int16_t, uint16_t,
// int32_t, uint32_t, int64_t, uint64_t, and size_t

} // namespace util

#endif // INTCOIN_UTIL_OVERFLOW_H
