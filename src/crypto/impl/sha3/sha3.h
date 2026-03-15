// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_CRYPTO_IMPL_SHA3_H
#define INTCOIN_CRYPTO_IMPL_SHA3_H

#include <crypto/interface/hash.h>
#include <array>

namespace crypto {

/**
 * SHA3-256 Hash Function Implementation
 *
 * SHA3 is based on the Keccak sponge construction, standardized by NIST
 * in FIPS 202. Unlike SHA-2, SHA3 is not vulnerable to length-extension
 * attacks.
 *
 * Properties:
 * - Output Size:  32 bytes (256 bits)
 * - Block Size:   136 bytes (1088 bits, rate for SHA3-256)
 * - Security:     128-bit collision resistance, 256-bit preimage resistance
 *
 * Used for:
 * - Block header hashing
 * - Transaction hashing (txid, wtxid)
 * - Merkle tree computation
 * - Address generation (Hash160 = first 20 bytes of SHA3-256)
 *
 * Thread Safety: Each instance maintains internal state and is NOT thread-safe.
 * Create separate instances for concurrent hashing.
 */
class SHA3_256 final : public IHashFunction {
public:
    static constexpr size_t OUTPUT_SIZE = 32;
    static constexpr size_t BLOCK_SIZE = 136;  // (1600 - 2*256) / 8

    SHA3_256();
    ~SHA3_256() override;

    // IHashFunction interface
    std::string Name() const override { return "SHA3-256"; }
    size_t OutputSize() const override { return OUTPUT_SIZE; }
    size_t BlockSize() const override { return BLOCK_SIZE; }

    void Hash(ByteSpan data, MutableByteSpan output) const override;
    void Init() override;

    /**
     * Update hash state with more data.
     * @param data Data to hash
     * @return true on success, false if called after Finalize without Init
     */
    bool Update(ByteSpan data) override;

    /**
     * Finalize the hash computation and output the digest.
     * @param output Buffer for the hash output (must be at least OUTPUT_SIZE)
     * @return true on success, false if already finalized or output too small
     */
    bool Finalize(MutableByteSpan output) override;

    using IHashFunction::Finalize;  // Bring in the convenience overload
    using IHashFunction::Hash;      // Bring in the convenience overload
    std::unique_ptr<IHashFunction> Clone() const override;

private:
    // Keccak state: 5x5 array of 64-bit lanes = 1600 bits
    std::array<uint64_t, 25> m_state;
    std::array<uint8_t, BLOCK_SIZE> m_buffer;
    size_t m_buffer_pos;
    bool m_finalized;

    void Absorb(const uint8_t* data, size_t len);
    void Squeeze(uint8_t* output);
    void KeccakF1600();
};

/**
 * HMAC-SHA3-256 Implementation
 */
class HMAC_SHA3_256 final : public IHMAC {
public:
    HMAC_SHA3_256();
    ~HMAC_SHA3_256() override;

    size_t OutputSize() const override { return 32; }

    void Init(ByteSpan key) override;
    void Update(ByteSpan data) override;
    void Finalize(MutableByteSpan output) override;
    void Compute(ByteSpan key, ByteSpan data, MutableByteSpan output) override;

private:
    SHA3_256 m_inner;
    SHA3_256 m_outer;
    std::array<uint8_t, SHA3_256::BLOCK_SIZE> m_opad;
};

/**
 * HKDF-SHA3-256 Implementation (RFC 5869)
 */
class HKDF_SHA3_256 final : public IHKDF {
public:
    void DeriveKey(ByteSpan salt, ByteSpan ikm, ByteSpan info,
                   MutableByteSpan okm) const override;
    void Extract(ByteSpan salt, ByteSpan ikm, MutableByteSpan prk) const override;
    void Expand(ByteSpan prk, ByteSpan info, MutableByteSpan okm) const override;
};

/**
 * SHAKE256 Extendable Output Function (XOF)
 *
 * SHAKE256 is a member of the SHA-3 family, defined in FIPS 202.
 * It can produce variable-length output, making it ideal for:
 * - Key derivation
 * - Deterministic RNG seeding
 * - Expanding entropy into larger buffers
 *
 * Security: 256-bit security level
 * Rate: 1088 bits (136 bytes)
 *
 * Thread Safety: Each instance maintains internal state and is NOT thread-safe.
 */
class SHAKE256 {
public:
    static constexpr size_t BLOCK_SIZE = 136;  // (1600 - 2*256) / 8

    SHAKE256();
    ~SHAKE256();

    /**
     * Initialize the state for a new hash operation.
     */
    void Init();

    /**
     * Absorb data into the sponge.
     */
    void Update(ByteSpan data);

    /**
     * Squeeze output from the sponge (extendable output).
     * Can be called multiple times to generate arbitrary length output.
     *
     * @param output Buffer to fill with output bytes
     */
    void Squeeze(MutableByteSpan output);

    /**
     * One-shot: absorb data and squeeze output in one call.
     */
    static void Hash(ByteSpan data, MutableByteSpan output);

private:
    // Keccak state: 5x5 array of 64-bit lanes = 1600 bits
    std::array<uint64_t, 25> m_state;
    std::array<uint8_t, BLOCK_SIZE> m_buffer;
    size_t m_buffer_pos;
    bool m_squeezing;

    void AbsorbBlock();
    void Pad();
    void KeccakF1600();
};

} // namespace crypto

#endif // INTCOIN_CRYPTO_IMPL_SHA3_H
