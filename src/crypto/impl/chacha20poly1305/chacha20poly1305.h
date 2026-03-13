// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_CRYPTO_IMPL_CHACHA20POLY1305_H
#define INTCOIN_CRYPTO_IMPL_CHACHA20POLY1305_H

#include <crypto/interface/aead.h>
#include <array>

namespace crypto {

/**
 * ChaCha20-Poly1305 AEAD Implementation
 *
 * RFC 8439 construction combining:
 * - ChaCha20 stream cipher for encryption
 * - Poly1305 MAC for authentication
 *
 * Properties:
 * - Key Size:   32 bytes
 * - Nonce Size: 12 bytes (IETF variant)
 * - Tag Size:   16 bytes
 *
 * Used for:
 * - V2 P2P transport message encryption
 * - Wallet file encryption
 *
 * IMPORTANT: The nonce MUST be unique for each encryption with the same key.
 * Nonce reuse completely breaks security.
 *
 * Thread Safety: Stateless operations are thread-safe.
 */
class ChaCha20Poly1305 final : public IAEAD {
public:
    static constexpr size_t KEY_SIZE = 32;
    static constexpr size_t NONCE_SIZE = 12;
    static constexpr size_t TAG_SIZE = 16;

    ChaCha20Poly1305() = default;
    ~ChaCha20Poly1305() override = default;

    // IAEAD interface
    std::string Name() const override { return "ChaCha20-Poly1305"; }
    size_t KeySize() const override { return KEY_SIZE; }
    size_t NonceSize() const override { return NONCE_SIZE; }
    size_t TagSize() const override { return TAG_SIZE; }

    CryptoError Encrypt(ByteSpan key, ByteSpan nonce, ByteSpan aad,
                        ByteSpan plaintext, MutableByteSpan output) const override;

    CryptoError Decrypt(ByteSpan key, ByteSpan nonce, ByteSpan aad,
                        ByteSpan ciphertext, MutableByteSpan output) const override;
};

/**
 * ChaCha20 Stream Cipher
 *
 * Used internally by ChaCha20-Poly1305 and can be used standalone
 * for stream encryption.
 */
class ChaCha20 {
public:
    static constexpr size_t KEY_SIZE = 32;
    static constexpr size_t NONCE_SIZE = 12;
    static constexpr size_t BLOCK_SIZE = 64;

    ChaCha20() = default;

    /**
     * Set key and nonce.
     */
    void SetKey(ByteSpan key);
    void SetNonce(ByteSpan nonce);

    /**
     * Seek to a specific block position.
     */
    void Seek(uint32_t block_counter);

    /**
     * Generate keystream and XOR with input.
     * For encryption: output = plaintext XOR keystream
     * For decryption: output = ciphertext XOR keystream (same operation)
     */
    void Crypt(ByteSpan input, MutableByteSpan output);

    /**
     * Generate keystream bytes directly.
     */
    void Keystream(MutableByteSpan output);

private:
    std::array<uint32_t, 8> m_key{};
    std::array<uint32_t, 3> m_nonce{};
    uint32_t m_counter{0};

    void Block(uint8_t output[64]);
};

/**
 * Poly1305 Message Authentication Code
 */
class Poly1305 {
public:
    static constexpr size_t KEY_SIZE = 32;
    static constexpr size_t TAG_SIZE = 16;

    Poly1305() = default;

    void Init(ByteSpan key);
    void Update(ByteSpan data);
    void Finalize(MutableByteSpan output);

    /**
     * One-shot MAC computation.
     */
    static void Compute(ByteSpan key, ByteSpan data, MutableByteSpan output);

private:
    // Accumulator (130-bit number stored as 5 x 26-bit limbs)
    uint32_t m_h[5]{};
    // Key parts
    uint32_t m_r[5]{};  // Clamped r
    uint32_t m_s[4]{};  // s
    // Buffer for incomplete blocks
    std::array<uint8_t, 16> m_buffer{};
    size_t m_buffer_pos{0};

    void ProcessBlock(const uint8_t* block, bool is_final);
};

/**
 * Forward-Secret ChaCha20-Poly1305 (FSChaCha20Poly1305)
 *
 * Used in V2 P2P transport. Automatically ratchets the key after
 * a configured number of messages to provide forward secrecy.
 *
 * The internal counter provides the nonce, eliminating the need
 * for explicit nonce management.
 */
class FSChaCha20Poly1305 final : public IForwardSecretAEAD {
public:
    FSChaCha20Poly1305() = default;
    ~FSChaCha20Poly1305() override;

    // IForwardSecretAEAD interface
    size_t KeySize() const override { return 32; }
    size_t TagSize() const override { return 16; }

    void Initialize(ByteSpan key, uint32_t rekey_interval = 224) override;
    CryptoError Encrypt(ByteSpan aad, ByteSpan plaintext,
                        MutableByteSpan output) override;
    CryptoError Decrypt(ByteSpan aad, ByteSpan ciphertext,
                        MutableByteSpan output) override;
    uint64_t GetCounter() const override { return m_counter; }
    void Rekey() override;

private:
    SecureArray<32> m_key;
    uint64_t m_counter{0};
    uint32_t m_rekey_interval{224};

    void DeriveNonce(uint8_t nonce[12]) const;
};

} // namespace crypto

#endif // INTCOIN_CRYPTO_IMPL_CHACHA20POLY1305_H
