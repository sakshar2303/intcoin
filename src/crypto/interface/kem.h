// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_CRYPTO_INTERFACE_KEM_H
#define INTCOIN_CRYPTO_INTERFACE_KEM_H

#include <crypto/interface/types.h>
#include <memory>
#include <string>

namespace crypto {

/**
 * Abstract interface for Key Encapsulation Mechanisms (KEM).
 *
 * KEMs are used for secure key exchange in the V2 P2P transport protocol.
 * Unlike Diffie-Hellman, KEMs use an encapsulate/decapsulate model:
 *
 * 1. Alice generates keypair (sk_a, pk_a), sends pk_a to Bob
 * 2. Bob encapsulates: (ciphertext, shared_secret) = Encapsulate(pk_a)
 * 3. Bob sends ciphertext to Alice
 * 4. Alice decapsulates: shared_secret = Decapsulate(sk_a, ciphertext)
 * 5. Both now have the same shared_secret
 *
 * For mutual authentication, both parties perform encapsulation and
 * combine the resulting shared secrets.
 *
 * Thread Safety: Implementations must be thread-safe for concurrent calls.
 *
 * Example usage:
 *   auto kem = CreateKyber1024();
 *
 *   // Alice generates keypair
 *   SecretKeyBytes sk_alice;
 *   PublicKeyBytes pk_alice;
 *   kem->GenerateKeyPair(sk_alice, pk_alice);
 *
 *   // Bob encapsulates to Alice's public key
 *   CiphertextBytes ct;
 *   SharedSecretBytes ss_bob;
 *   kem->Encapsulate(pk_alice, ct, ss_bob);
 *
 *   // Alice decapsulates
 *   SharedSecretBytes ss_alice;
 *   kem->Decapsulate(sk_alice, ct, ss_alice);
 *
 *   // ss_alice == ss_bob
 */
class IKeyEncapsulation {
public:
    virtual ~IKeyEncapsulation() = default;

    // Algorithm identification
    virtual std::string Name() const = 0;

    // Size constants
    virtual size_t PublicKeySize() const = 0;
    virtual size_t SecretKeySize() const = 0;
    virtual size_t CiphertextSize() const = 0;
    virtual size_t SharedSecretSize() const = 0;

    /**
     * Generate a new key pair.
     *
     * @param[out] sk  Secret key (will be resized to SecretKeySize())
     * @param[out] pk  Public key (will be resized to PublicKeySize())
     * @return CryptoError::OK on success
     */
    virtual CryptoError GenerateKeyPair(SecretKeyBytes& sk, PublicKeyBytes& pk) const = 0;

    /**
     * Generate a key pair deterministically from a seed.
     *
     * @param[in]  seed  Seed (at least 32 bytes)
     * @param[out] sk    Secret key (will be resized to SecretKeySize())
     * @param[out] pk    Public key (will be resized to PublicKeySize())
     * @return CryptoError::OK on success
     */
    virtual CryptoError GenerateKeyPairFromSeed(ByteSpan seed, SecretKeyBytes& sk, PublicKeyBytes& pk) const = 0;

    /**
     * Encapsulate: generate ciphertext and shared secret from public key.
     *
     * @param[in]  pk  Recipient's public key (must be PublicKeySize() bytes)
     * @param[out] ct  Ciphertext (will be resized to CiphertextSize())
     * @param[out] ss  Shared secret (32 bytes)
     * @return CryptoError::OK on success
     */
    virtual CryptoError Encapsulate(ByteSpan pk, CiphertextBytes& ct, SharedSecretBytes& ss) const = 0;

    /**
     * Decapsulate: recover shared secret from ciphertext using secret key.
     *
     * @param[in]  sk  Our secret key (must be SecretKeySize() bytes)
     * @param[in]  ct  Ciphertext from peer (must be CiphertextSize() bytes)
     * @param[out] ss  Recovered shared secret (32 bytes)
     * @return CryptoError::OK on success, CryptoError::DECAPSULATION_FAILED on failure
     */
    virtual CryptoError Decapsulate(ByteSpan sk, ByteSpan ct, SharedSecretBytes& ss) const = 0;

    /**
     * Validate that a public key is well-formed.
     *
     * @param[in] pk  Public key to validate
     * @return true if valid format
     */
    virtual bool ValidatePublicKey(ByteSpan pk) const = 0;

    /**
     * Validate that a ciphertext is well-formed.
     *
     * @param[in] ct  Ciphertext to validate
     * @return true if valid format
     */
    virtual bool ValidateCiphertext(ByteSpan ct) const = 0;
};

// Factory functions for creating KEM instances
std::unique_ptr<IKeyEncapsulation> CreateKyber1024();

} // namespace crypto

#endif // INTCOIN_CRYPTO_INTERFACE_KEM_H
