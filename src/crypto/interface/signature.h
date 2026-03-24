// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_CRYPTO_INTERFACE_SIGNATURE_H
#define INTCOIN_CRYPTO_INTERFACE_SIGNATURE_H

#include <crypto/interface/types.h>
#include <memory>
#include <string>

namespace crypto {

/**
 * Abstract interface for digital signature schemes.
 *
 * This interface supports post-quantum signature algorithms (e.g., Dilithium5)
 * as well as classical algorithms (e.g., ECDSA) for testing purposes.
 *
 * Thread Safety: Implementations must be thread-safe for concurrent calls
 * to Sign() and Verify() with different key instances.
 *
 * Example usage:
 *   auto scheme = CreateDilithium5();
 *   SecretKeyBytes sk;
 *   PublicKeyBytes pk;
 *   scheme->GenerateKeyPair(sk, pk);
 *
 *   std::vector<uint8_t> message = {...};
 *   SignatureBytes sig;
 *   scheme->Sign(sk, message, sig);
 *
 *   bool valid = scheme->Verify(pk, message, sig);
 */
class ISignatureScheme {
public:
    virtual ~ISignatureScheme() = default;

    // Algorithm identification
    virtual std::string Name() const = 0;

    // Size constants
    virtual size_t PublicKeySize() const = 0;
    virtual size_t SecretKeySize() const = 0;
    virtual size_t SignatureSize() const = 0;

    /**
     * Generate a new key pair.
     *
     * @param[out] sk  Secret key (will be resized to SecretKeySize())
     * @param[out] pk  Public key (will be resized to PublicKeySize())
     * @return CryptoError::OK on success
     */
    virtual CryptoError GenerateKeyPair(SecretKeyBytes& sk, PublicKeyBytes& pk) const = 0;

    /**
     * Sign a message.
     *
     * @param[in]  sk       Secret key (must be SecretKeySize() bytes)
     * @param[in]  message  Message to sign
     * @param[out] sig      Signature (will be resized to SignatureSize())
     * @return CryptoError::OK on success
     */
    virtual CryptoError Sign(ByteSpan sk, ByteSpan message, SignatureBytes& sig) const = 0;

    /**
     * Verify a signature.
     *
     * @param[in] pk       Public key (must be PublicKeySize() bytes)
     * @param[in] message  Original message
     * @param[in] sig      Signature to verify
     * @return CryptoError::OK if valid, CryptoError::VERIFICATION_FAILED otherwise
     */
    virtual CryptoError Verify(ByteSpan pk, ByteSpan message, ByteSpan sig) const = 0;

    /**
     * Derive public key from secret key.
     *
     * @param[in]  sk  Secret key
     * @param[out] pk  Derived public key
     * @return CryptoError::OK on success
     */
    virtual CryptoError DerivePublicKey(ByteSpan sk, PublicKeyBytes& pk) const = 0;

    /**
     * Validate that a public key is well-formed.
     *
     * @param[in] pk  Public key to validate
     * @return true if valid format
     */
    virtual bool ValidatePublicKey(ByteSpan pk) const = 0;

    /**
     * Validate that a signature is well-formed (not cryptographic verification).
     *
     * @param[in] sig  Signature to validate
     * @return true if valid format
     */
    virtual bool ValidateSignature(ByteSpan sig) const = 0;

    /**
     * Generate a key pair deterministically from a seed.
     *
     * This enables HD wallet functionality by deriving reproducible keys
     * from a master seed. Uses SHAKE256 XOF for entropy expansion.
     *
     * @param[in]  seed  32-byte deterministic seed
     * @param[out] sk    Secret key
     * @param[out] pk    Public key
     * @return CryptoError::OK on success
     */
    virtual CryptoError GenerateKeyPairFromSeed(ByteSpan seed, SecretKeyBytes& sk, PublicKeyBytes& pk) const {
        // Default implementation: not supported
        (void)seed; (void)sk; (void)pk;
        return CryptoError::INTERNAL_ERROR;
    }
};

// Factory functions for creating signature scheme instances
std::unique_ptr<ISignatureScheme> CreateDilithium5();

} // namespace crypto

#endif // INTCOIN_CRYPTO_INTERFACE_SIGNATURE_H
