// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_CRYPTO_IMPL_KYBER1024_H
#define INTCOIN_CRYPTO_IMPL_KYBER1024_H

#include <crypto/interface/kem.h>

namespace crypto {

/**
 * Kyber1024 Key Encapsulation Mechanism Implementation
 *
 * Kyber is a lattice-based KEM selected by NIST for post-quantum
 * standardization. Kyber1024 provides approximately 128-bit
 * post-quantum security (equivalent to AES-256).
 *
 * Key Sizes:
 * - Public Key:     1568 bytes
 * - Secret Key:     3168 bytes
 * - Ciphertext:     1568 bytes
 * - Shared Secret:  32 bytes
 *
 * Performance (approximate, varies by CPU):
 * - Key Generation:  ~0.1 ms
 * - Encapsulation:   ~0.1 ms
 * - Decapsulation:   ~0.1 ms
 *
 * This implementation wraps liboqs (Open Quantum Safe).
 *
 * Usage in V2 Transport:
 * Both peers generate Kyber keypairs. Each encapsulates to the other's
 * public key. The two shared secrets are combined via HKDF to derive
 * the session key:
 *
 *   session_key = HKDF(ss_initiator || ss_responder, "V2Transport")
 *
 * Thread Safety: All methods are thread-safe.
 */
class Kyber1024KEM final : public IKeyEncapsulation {
public:
    Kyber1024KEM();
    ~Kyber1024KEM() override;

    // Non-copyable, non-movable
    Kyber1024KEM(const Kyber1024KEM&) = delete;
    Kyber1024KEM& operator=(const Kyber1024KEM&) = delete;

    // IKeyEncapsulation interface
    std::string Name() const override { return "Kyber1024"; }

    size_t PublicKeySize() const override { return KYBER1024_PUBKEY_SIZE; }
    size_t SecretKeySize() const override { return KYBER1024_SECRETKEY_SIZE; }
    size_t CiphertextSize() const override { return KYBER1024_CIPHERTEXT_SIZE; }
    size_t SharedSecretSize() const override { return KYBER1024_SHARED_SECRET_SIZE; }

    CryptoError GenerateKeyPair(SecretKeyBytes& sk, PublicKeyBytes& pk) const override;
    CryptoError GenerateKeyPairFromSeed(ByteSpan seed, SecretKeyBytes& sk, PublicKeyBytes& pk) const override;
    CryptoError Encapsulate(ByteSpan pk, CiphertextBytes& ct, SharedSecretBytes& ss) const override;
    CryptoError Decapsulate(ByteSpan sk, ByteSpan ct, SharedSecretBytes& ss) const override;
    bool ValidatePublicKey(ByteSpan pk) const override;
    bool ValidateCiphertext(ByteSpan ct) const override;

private:
    // liboqs context (opaque pointer)
    void* m_oqs_kem;
};

} // namespace crypto

#endif // INTCOIN_CRYPTO_IMPL_KYBER1024_H
