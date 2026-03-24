// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_CRYPTO_INTERFACE_HASH_H
#define INTCOIN_CRYPTO_INTERFACE_HASH_H

#include <crypto/interface/types.h>
#include <algorithm>
#include <memory>
#include <string>

namespace crypto {

/**
 * Abstract interface for cryptographic hash functions.
 *
 * Supports both one-shot hashing and incremental (streaming) hashing.
 * Used for block hashing, merkle trees, address derivation, etc.
 *
 * Thread Safety: Each instance maintains internal state and is NOT thread-safe.
 * Create separate instances for concurrent use.
 *
 * Example usage (one-shot):
 *   auto hasher = CreateSHA3_256();
 *   HashBytes result;
 *   hasher->Hash(data, result);
 *
 * Example usage (streaming):
 *   auto hasher = CreateSHA3_256();
 *   hasher->Init();
 *   hasher->Update(chunk1);
 *   hasher->Update(chunk2);
 *   HashBytes result;
 *   hasher->Finalize(result);
 */
class IHashFunction {
public:
    virtual ~IHashFunction() = default;

    // Algorithm identification
    virtual std::string Name() const = 0;

    // Output size in bytes
    virtual size_t OutputSize() const = 0;

    // Block size in bytes (for HMAC computation)
    virtual size_t BlockSize() const = 0;

    /**
     * Compute hash in one shot.
     *
     * @param[in]  data    Input data
     * @param[out] output  Hash output (must be OutputSize() bytes)
     */
    virtual void Hash(ByteSpan data, MutableByteSpan output) const = 0;

    /**
     * Convenience method: compute hash and return as HashBytes.
     *
     * @param[in] data  Input data
     * @return Hash output
     */
    virtual HashBytes Hash(ByteSpan data) const {
        HashBytes result;
        Hash(data, MutableByteSpan{result.data(), result.size()});
        return result;
    }

    // Streaming interface

    /**
     * Initialize for new hash computation.
     * Must be called before Update() if reusing an instance.
     */
    virtual void Init() = 0;

    /**
     * Add data to hash computation.
     *
     * @param[in] data  Data to add
     * @return true on success, false if called after Finalize without Init
     */
    virtual bool Update(ByteSpan data) = 0;

    /**
     * Finalize hash computation and output result.
     * After finalization, Init() must be called before Update() can be used again.
     *
     * @param[out] output  Hash output (must be OutputSize() bytes)
     * @return true on success, false if already finalized or output buffer too small
     */
    virtual bool Finalize(MutableByteSpan output) = 0;

    /**
     * Convenience method: finalize and return as HashBytes.
     *
     * @return Hash output
     */
    virtual HashBytes Finalize() {
        HashBytes result;
        Finalize(MutableByteSpan{result.data(), result.size()});
        return result;
    }

    /**
     * Create a copy of this hasher with the current state.
     * Useful for computing intermediate hashes without losing state.
     *
     * @return Clone with current state
     */
    virtual std::unique_ptr<IHashFunction> Clone() const = 0;
};

/**
 * HMAC (Hash-based Message Authentication Code) interface.
 *
 * Provides keyed hashing for message authentication.
 * Uses the underlying hash function in HMAC construction.
 *
 * Example usage:
 *   auto hmac = CreateHMAC_SHA3_256(key);
 *   hmac->Update(data);
 *   HashBytes mac = hmac->Finalize();
 */
class IHMAC {
public:
    virtual ~IHMAC() = default;

    // Output size in bytes
    virtual size_t OutputSize() const = 0;

    /**
     * Initialize HMAC with a key.
     *
     * @param[in] key  HMAC key
     */
    virtual void Init(ByteSpan key) = 0;

    /**
     * Add data to HMAC computation.
     *
     * @param[in] data  Data to add
     */
    virtual void Update(ByteSpan data) = 0;

    /**
     * Finalize HMAC computation.
     *
     * @param[out] output  MAC output (must be OutputSize() bytes)
     */
    virtual void Finalize(MutableByteSpan output) = 0;

    /**
     * Convenience method: finalize and return as HashBytes.
     */
    virtual HashBytes Finalize() {
        HashBytes result;
        Finalize(MutableByteSpan{result.data(), result.size()});
        return result;
    }

    /**
     * One-shot HMAC computation.
     *
     * @param[in]  key     HMAC key
     * @param[in]  data    Data to authenticate
     * @param[out] output  MAC output
     */
    virtual void Compute(ByteSpan key, ByteSpan data, MutableByteSpan output) = 0;
};

/**
 * HKDF (HMAC-based Key Derivation Function) interface.
 *
 * Used for deriving keys from shared secrets (e.g., after KEM).
 * Implements RFC 5869 HKDF.
 */
class IHKDF {
public:
    virtual ~IHKDF() = default;

    /**
     * Extract and expand key material.
     *
     * @param[in]  salt    Optional salt (can be empty)
     * @param[in]  ikm     Input keying material
     * @param[in]  info    Context/application-specific info
     * @param[out] okm     Output keying material
     */
    virtual void DeriveKey(ByteSpan salt, ByteSpan ikm, ByteSpan info,
                           MutableByteSpan okm) const = 0;

    /**
     * Extract step only (PRK = HMAC(salt, IKM)).
     */
    virtual void Extract(ByteSpan salt, ByteSpan ikm, MutableByteSpan prk) const = 0;

    /**
     * Expand step only (OKM from PRK).
     */
    virtual void Expand(ByteSpan prk, ByteSpan info, MutableByteSpan okm) const = 0;
};

// Factory functions
std::unique_ptr<IHashFunction> CreateSHA3_256();
std::unique_ptr<IHMAC> CreateHMAC_SHA3_256();
std::unique_ptr<IHKDF> CreateHKDF_SHA3_256();

// Utility: compute Hash160 (SHA3-256 truncated to 20 bytes)
inline std::array<uint8_t, 20> Hash160(const IHashFunction& hasher, ByteSpan data) {
    HashBytes full = hasher.Hash(data);
    std::array<uint8_t, 20> result;
    std::copy_n(full.begin(), 20, result.begin());
    return result;
}

} // namespace crypto

#endif // INTCOIN_CRYPTO_INTERFACE_HASH_H
