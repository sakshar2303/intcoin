// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_CRYPTO_IMPL_DILITHIUM5_H
#define INTCOIN_CRYPTO_IMPL_DILITHIUM5_H

#include <crypto/interface/signature.h>

namespace crypto {

/**
 * Dilithium5 Digital Signature Implementation
 *
 * Dilithium is a lattice-based signature scheme selected by NIST for
 * post-quantum standardization. Level 5 provides approximately 128-bit
 * post-quantum security (equivalent to AES-256).
 *
 * Key Sizes:
 * - Public Key:  2592 bytes
 * - Secret Key:  4864 bytes
 * - Signature:   4595 bytes
 *
 * Performance (approximate, varies by CPU):
 * - Key Generation: ~0.3 ms
 * - Signing:        ~1.0 ms
 * - Verification:   ~0.3 ms
 *
 * This implementation wraps liboqs (Open Quantum Safe).
 *
 * Thread Safety: All methods are thread-safe.
 */
class Dilithium5Signature final : public ISignatureScheme {
public:
    Dilithium5Signature();
    ~Dilithium5Signature() override;

    // Non-copyable, non-movable (singleton pattern)
    Dilithium5Signature(const Dilithium5Signature&) = delete;
    Dilithium5Signature& operator=(const Dilithium5Signature&) = delete;

    // ISignatureScheme interface
    std::string Name() const override { return "Dilithium5"; }

    size_t PublicKeySize() const override { return DILITHIUM5_PUBKEY_SIZE; }
    size_t SecretKeySize() const override { return DILITHIUM5_SECRETKEY_SIZE; }
    size_t SignatureSize() const override { return DILITHIUM5_SIGNATURE_SIZE; }

    CryptoError GenerateKeyPair(SecretKeyBytes& sk, PublicKeyBytes& pk) const override;
    CryptoError Sign(ByteSpan sk, ByteSpan message, SignatureBytes& sig) const override;
    CryptoError Verify(ByteSpan pk, ByteSpan message, ByteSpan sig) const override;
    CryptoError DerivePublicKey(ByteSpan sk, PublicKeyBytes& pk) const override;
    bool ValidatePublicKey(ByteSpan pk) const override;
    bool ValidateSignature(ByteSpan sig) const override;

    /**
     * Generate a key pair deterministically from a seed.
     *
     * Uses SHAKE256 to expand the seed into randomness for key generation,
     * providing reproducible key derivation for HD wallets.
     *
     * @param seed  32-byte seed (deterministic input)
     * @param sk    Output: secret key
     * @param pk    Output: public key
     * @return CryptoError::OK on success
     */
    CryptoError GenerateKeyPairFromSeed(ByteSpan seed, SecretKeyBytes& sk, PublicKeyBytes& pk) const override;

private:
    // liboqs context (opaque pointer)
    void* m_oqs_sig;
};

} // namespace crypto

#endif // INTCOIN_CRYPTO_IMPL_DILITHIUM5_H
