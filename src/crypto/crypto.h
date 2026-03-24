// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_CRYPTO_CRYPTO_H
#define INTCOIN_CRYPTO_CRYPTO_H

/**
 * INTcoin Cryptographic Layer
 *
 * This module provides all cryptographic primitives used by INTcoin:
 *
 * POST-QUANTUM ALGORITHMS (Production):
 * - Dilithium5: Digital signatures (NIST Level 5, 128-bit post-quantum security)
 * - Kyber1024: Key encapsulation mechanism (NIST Level 5)
 * - SHA3-256: Hash function (Keccak-based, 256-bit output)
 *
 * SYMMETRIC CRYPTOGRAPHY:
 * - ChaCha20-Poly1305: AEAD for P2P transport and wallet encryption
 * - FSChaCha20Poly1305: Forward-secret AEAD with key ratcheting
 * - HKDF-SHA3-256: Key derivation
 *
 * RANDOM NUMBER GENERATION:
 * - OS-entropy based CSRNG
 *
 * All algorithms are accessed through abstract interfaces, allowing:
 * - Clean separation between interface and implementation
 * - Easy testing with mock implementations
 * - Future algorithm upgrades without API changes
 *
 * SECURITY NOTES:
 * - All secret keys are stored in SecureVector/SecureArray with automatic zeroing
 * - RNG uses OS entropy (getrandom/BCryptGenRandom)
 * - No classical (pre-quantum) algorithms are used in production
 */

// Core types and utilities
#include <crypto/interface/types.h>

// Algorithm interfaces
#include <crypto/interface/signature.h>
#include <crypto/interface/kem.h>
#include <crypto/interface/hash.h>
#include <crypto/interface/aead.h>
#include <crypto/interface/random.h>

#include <algorithm>

namespace crypto {

/**
 * Initialize the cryptographic subsystem.
 *
 * Must be called once at application startup before using any
 * cryptographic functions. Initializes:
 * - Random number generator
 * - Post-quantum library (liboqs)
 *
 * @return CryptoError::OK on success
 */
CryptoError Initialize();

/**
 * Shutdown the cryptographic subsystem.
 *
 * Securely wipes any cached keys and releases resources.
 */
void Shutdown();

/**
 * Check if the crypto subsystem is initialized.
 */
bool IsInitialized();

/**
 * Get version string for the crypto library.
 */
const char* GetVersion();

/**
 * Get the active signature scheme.
 *
 * Returns the singleton Dilithium5 instance used throughout the application.
 * The instance is created on first call and persists until Shutdown().
 */
ISignatureScheme& GetSignatureScheme();

/**
 * Get the active KEM.
 *
 * Returns the singleton Kyber1024 instance.
 */
IKeyEncapsulation& GetKEM();

/**
 * Get the active hash function.
 *
 * Returns a NEW SHA3-256 instance (each hasher maintains internal state).
 */
std::unique_ptr<IHashFunction> GetHasher();

/**
 * Get the active AEAD cipher.
 *
 * Returns a NEW ChaCha20-Poly1305 instance.
 */
std::unique_ptr<IAEAD> GetAEAD();

// Convenience: one-shot hash
inline HashBytes Hash256(ByteSpan data) {
    return GetHasher()->Hash(data);
}

// Convenience: hash to 20 bytes (for addresses)
inline std::array<uint8_t, 20> Hash160(ByteSpan data) {
    HashBytes full = Hash256(data);
    std::array<uint8_t, 20> result;
    std::copy_n(full.begin(), 20, result.begin());
    return result;
}

} // namespace crypto

#endif // INTCOIN_CRYPTO_CRYPTO_H
