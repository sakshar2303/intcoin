// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_UTIL_FASTRANGE_H
#define INTCOIN_UTIL_FASTRANGE_H

#include <cstdint>

/**
 * Fast range reduction without division (Lemire's fastrange algorithm).
 *
 * Maps an integer uniformly distributed in [0, 2^k) to [0, n) without
 * using division or modulo operations. Division is expensive (20-100 cycles),
 * while multiplication is cheap (3-4 cycles on modern CPUs).
 *
 * Algorithm: (uint64_t(x) * n) >> 32
 *
 * This computes floor((x * n) / 2^32), which maps x in [0, 2^32) to [0, n).
 * The mapping is nearly uniform: each output value appears either
 * floor(2^32 / n) or ceil(2^32 / n) times.
 *
 * Properties:
 * - No division or modulo operations
 * - Single multiplication + shift (very fast)
 * - Preserves uniformity well for random inputs
 * - Slight bias for non-power-of-2 ranges (negligible for most uses)
 *   The maximum bias is (n - 1) / 2^32, which is < 0.000001% for n < 2^20
 *
 * Use cases:
 * - Hash table indexing: FastRange32(hash, bucket_count)
 * - Random sampling: FastRange64(rng(), population_size)
 * - Load balancing: FastRange32(request_id, server_count)
 *
 * Reference:
 *   Daniel Lemire, "Fast Random Integer Generation in an Interval"
 *   ACM Transactions on Modeling and Computer Simulation, 2019
 *   https://arxiv.org/abs/1805.10941
 */

/**
 * Map a 32-bit value to range [0, n) without division.
 *
 * @param x  Input value in [0, 2^32)
 * @param n  Range limit (output will be in [0, n))
 * @return   Value in [0, n)
 *
 * Example:
 *   uint32_t hash = ComputeHash(key);
 *   uint32_t bucket = FastRange32(hash, num_buckets);
 */
constexpr uint32_t FastRange32(uint32_t x, uint32_t n) noexcept
{
    return (static_cast<uint64_t>(x) * static_cast<uint64_t>(n)) >> 32;
}

/**
 * Map a 64-bit value to a 64-bit range [0, n) without division.
 *
 * Uses the upper 64 bits of a 128-bit multiplication result.
 * This is the 64-bit extension of the fastrange algorithm.
 *
 * @param x  Input value in [0, 2^64)
 * @param n  Range limit (output will be in [0, n))
 * @return   Value in [0, n)
 *
 * Note: Requires 128-bit multiplication support. On most modern compilers
 * this is available via __uint128_t (GCC/Clang) or _umul128 (MSVC).
 */
inline uint64_t FastRange64(uint64_t x, uint64_t n) noexcept
{
#ifdef __SIZEOF_INT128__
    // GCC/Clang: native 128-bit integer support
    return static_cast<uint64_t>((static_cast<__uint128_t>(x) * static_cast<__uint128_t>(n)) >> 64);
#elif defined(_MSC_VER) && defined(_M_X64)
    // MSVC on x64: use intrinsic
    uint64_t high;
    _umul128(x, n, &high);
    return high;
#else
    // Fallback: manual 64-bit multiplication with 128-bit result
    // Split into 32-bit parts and combine
    uint64_t x_lo = x & 0xFFFFFFFF;
    uint64_t x_hi = x >> 32;
    uint64_t n_lo = n & 0xFFFFFFFF;
    uint64_t n_hi = n >> 32;

    // Four partial products
    uint64_t p0 = x_lo * n_lo;  // Low 64 bits (we discard most of this)
    uint64_t p1 = x_lo * n_hi;
    uint64_t p2 = x_hi * n_lo;
    uint64_t p3 = x_hi * n_hi;  // High 64 bits

    // Combine with carry propagation
    // We want bits [64..127] of the 128-bit result
    uint64_t carry = (p0 >> 32) + (p1 & 0xFFFFFFFF) + (p2 & 0xFFFFFFFF);
    return p3 + (p1 >> 32) + (p2 >> 32) + (carry >> 32);
#endif
}

/**
 * Map a 32-bit value to a 64-bit range [0, n) without division.
 *
 * This is useful when the input is a 32-bit hash but the range
 * may exceed 32 bits. Uses the standard 32-bit fastrange formula
 * since the input only has 32 bits of entropy.
 *
 * @param x  Input value in [0, 2^32)
 * @param n  Range limit (output will be in [0, n))
 * @return   Value in [0, n)
 */
constexpr uint64_t FastRange32to64(uint32_t x, uint64_t n) noexcept
{
    // For 32-bit input, we can only distinguish 2^32 outputs,
    // so use the same formula as FastRange32 but with 64-bit range
    return (static_cast<uint64_t>(x) * n) >> 32;
}

#endif // INTCOIN_UTIL_FASTRANGE_H
