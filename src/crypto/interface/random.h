// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_CRYPTO_INTERFACE_RANDOM_H
#define INTCOIN_CRYPTO_INTERFACE_RANDOM_H

#include <crypto/interface/types.h>
#include <cstdint>

namespace crypto {

/**
 * Cryptographically Secure Random Number Generator (CSRNG).
 *
 * This module provides secure random bytes for:
 * - Key generation (signatures, KEM)
 * - Nonce generation (AEAD)
 * - Randomized operations
 *
 * Implementation uses the operating system's entropy source:
 * - Linux/macOS: /dev/urandom or getrandom()
 * - Windows: BCryptGenRandom()
 *
 * The RNG automatically seeds from OS entropy on first use.
 *
 * Thread Safety: All functions are thread-safe.
 */

/**
 * Fill buffer with cryptographically secure random bytes.
 *
 * @param[out] output  Buffer to fill with random bytes
 * @return CryptoError::OK on success, CryptoError::RNG_FAILURE on error
 */
CryptoError GetRandomBytes(MutableByteSpan output);

/**
 * Fill buffer with random bytes (assert on failure).
 * Use when RNG failure is unrecoverable.
 *
 * @param[out] output  Buffer to fill
 */
void GetStrongRandomBytes(MutableByteSpan output);

/**
 * Get a random 64-bit integer.
 *
 * @return Random uint64_t value
 */
uint64_t GetRandomUInt64();

/**
 * Get a random integer in range [0, max).
 *
 * @param max  Upper bound (exclusive)
 * @return Random value in [0, max)
 */
uint64_t GetRandomRange(uint64_t max);

/**
 * Generate random bytes as a fixed-size array.
 *
 * @tparam N  Number of bytes
 * @return Array of random bytes
 */
template<size_t N>
std::array<uint8_t, N> GetRandomArray() {
    std::array<uint8_t, N> result;
    GetStrongRandomBytes(MutableByteSpan{result.data(), N});
    return result;
}

/**
 * Add additional entropy to the RNG pool.
 * Called automatically, but can be called manually with external entropy.
 *
 * @param[in] entropy  Additional entropy bytes
 */
void AddEntropy(ByteSpan entropy);

/**
 * Check if the RNG is properly seeded.
 *
 * @return true if RNG has sufficient entropy
 */
bool IsRNGSeeded();

/**
 * Deterministic RNG for testing ONLY.
 *
 * DO NOT use in production. This allows reproducible tests by
 * seeding with a known value.
 */
class DeterministicRNG {
public:
    explicit DeterministicRNG(uint64_t seed);

    void Generate(MutableByteSpan output);
    uint64_t NextUInt64();

private:
    uint64_t m_state[4];  // ChaCha-based PRNG state
    uint32_t m_counter;
};

} // namespace crypto

#endif // INTCOIN_CRYPTO_INTERFACE_RANDOM_H
