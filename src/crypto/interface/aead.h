// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_CRYPTO_INTERFACE_AEAD_H
#define INTCOIN_CRYPTO_INTERFACE_AEAD_H

#include <crypto/interface/types.h>
#include <memory>
#include <string>

namespace crypto {

/**
 * Abstract interface for Authenticated Encryption with Associated Data (AEAD).
 *
 * Used for:
 * - V2 P2P transport message encryption
 * - Wallet file encryption
 *
 * AEAD provides both confidentiality and integrity. The authentication tag
 * ensures the ciphertext hasn't been tampered with.
 *
 * Thread Safety: Each instance maintains internal state and is NOT thread-safe.
 * Create separate instances for concurrent use.
 *
 * Example usage:
 *   auto aead = CreateChaCha20Poly1305();
 *
 *   // Encrypt
 *   std::vector<uint8_t> ciphertext(plaintext.size() + aead->TagSize());
 *   aead->Encrypt(key, nonce, aad, plaintext, ciphertext);
 *
 *   // Decrypt
 *   std::vector<uint8_t> decrypted(ciphertext.size() - aead->TagSize());
 *   if (aead->Decrypt(key, nonce, aad, ciphertext, decrypted) != CryptoError::OK) {
 *       // Authentication failed
 *   }
 */
class IAEAD {
public:
    virtual ~IAEAD() = default;

    // Algorithm identification
    virtual std::string Name() const = 0;

    // Size constants
    virtual size_t KeySize() const = 0;
    virtual size_t NonceSize() const = 0;
    virtual size_t TagSize() const = 0;

    /**
     * Encrypt and authenticate data.
     *
     * @param[in]  key        Encryption key (must be KeySize() bytes)
     * @param[in]  nonce      Nonce (must be NonceSize() bytes, MUST be unique per key)
     * @param[in]  aad        Additional authenticated data (not encrypted, but authenticated)
     * @param[in]  plaintext  Data to encrypt
     * @param[out] output     Ciphertext + tag (must be plaintext.size() + TagSize() bytes)
     * @return CryptoError::OK on success
     */
    virtual CryptoError Encrypt(ByteSpan key, ByteSpan nonce, ByteSpan aad,
                                ByteSpan plaintext, MutableByteSpan output) const = 0;

    /**
     * Decrypt and verify data.
     *
     * @param[in]  key         Decryption key (must be KeySize() bytes)
     * @param[in]  nonce       Nonce used during encryption
     * @param[in]  aad         Additional authenticated data (must match encryption)
     * @param[in]  ciphertext  Ciphertext + tag (must be at least TagSize() bytes)
     * @param[out] output      Decrypted plaintext (must be ciphertext.size() - TagSize() bytes)
     * @return CryptoError::OK on success, CryptoError::INVALID_TAG if authentication fails
     */
    virtual CryptoError Decrypt(ByteSpan key, ByteSpan nonce, ByteSpan aad,
                                ByteSpan ciphertext, MutableByteSpan output) const = 0;

    /**
     * Convenience: encrypt and return new vector.
     */
    std::vector<uint8_t> Encrypt(ByteSpan key, ByteSpan nonce, ByteSpan aad,
                                  ByteSpan plaintext) const {
        std::vector<uint8_t> output(plaintext.size() + TagSize());
        Encrypt(key, nonce, aad, plaintext, MutableByteSpan{output.data(), output.size()});
        return output;
    }

    /**
     * Convenience: decrypt and return new vector (throws on auth failure).
     */
    std::vector<uint8_t> Decrypt(ByteSpan key, ByteSpan nonce, ByteSpan aad,
                                  ByteSpan ciphertext) const {
        if (ciphertext.size() < TagSize()) {
            return {};
        }
        std::vector<uint8_t> output(ciphertext.size() - TagSize());
        if (Decrypt(key, nonce, aad, ciphertext, MutableByteSpan{output.data(), output.size()}) != CryptoError::OK) {
            return {};
        }
        return output;
    }
};

/**
 * Forward-secret AEAD cipher (FSChaCha20Poly1305).
 *
 * Used in V2 P2P transport. After every message, the key is ratcheted
 * forward, providing forward secrecy: compromising the current key
 * doesn't reveal past messages.
 *
 * Key ratcheting: After N encryptions/decryptions, derive new key from
 * current key using HKDF.
 */
class IForwardSecretAEAD {
public:
    virtual ~IForwardSecretAEAD() = default;

    // Size constants
    virtual size_t KeySize() const = 0;
    virtual size_t TagSize() const = 0;

    /**
     * Initialize cipher with session key.
     *
     * @param[in] key        Initial session key
     * @param[in] rekey_interval  Number of messages before automatic rekey (0 = never)
     */
    virtual void Initialize(ByteSpan key, uint32_t rekey_interval = 224) = 0;

    /**
     * Encrypt message (increments internal counter).
     *
     * @param[in]  aad        Additional authenticated data
     * @param[in]  plaintext  Data to encrypt
     * @param[out] output     Ciphertext + tag
     * @return CryptoError::OK on success
     */
    virtual CryptoError Encrypt(ByteSpan aad, ByteSpan plaintext,
                                MutableByteSpan output) = 0;

    /**
     * Decrypt message (increments internal counter).
     *
     * @param[in]  aad         Additional authenticated data
     * @param[in]  ciphertext  Ciphertext + tag
     * @param[out] output      Decrypted plaintext
     * @return CryptoError::OK on success, CryptoError::INVALID_TAG on auth failure
     */
    virtual CryptoError Decrypt(ByteSpan aad, ByteSpan ciphertext,
                                MutableByteSpan output) = 0;

    /**
     * Get current message counter.
     */
    virtual uint64_t GetCounter() const = 0;

    /**
     * Force rekey (derive new key from current key).
     */
    virtual void Rekey() = 0;
};

// Factory functions
std::unique_ptr<IAEAD> CreateChaCha20Poly1305();
std::unique_ptr<IForwardSecretAEAD> CreateFSChaCha20Poly1305();

} // namespace crypto

#endif // INTCOIN_CRYPTO_INTERFACE_AEAD_H
