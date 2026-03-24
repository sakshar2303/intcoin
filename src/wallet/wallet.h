// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_WALLET_WALLET_H
#define INTCOIN_WALLET_WALLET_H

#include <crypto/crypto.h>
#include <crypto/interface/types.h>
#include <primitives/uint256.h>
#include <script/script.h>

#include <array>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace wallet {

/**
 * A private key (Dilithium5 secret key).
 *
 * Size: 4896 bytes (DILITHIUM5_SECRETKEY_SIZE)
 *
 * This class wraps the Dilithium5 secret key and provides:
 * - Key generation
 * - Signing
 * - Public key derivation
 * - Secure memory handling (automatic zeroing on destruction)
 */
class CKey {
public:
    static constexpr size_t SIZE = crypto::DILITHIUM5_SECRETKEY_SIZE;

    CKey();
    ~CKey();

    // Non-copyable (secret keys should not be copied)
    CKey(const CKey&) = delete;
    CKey& operator=(const CKey&) = delete;

    // Movable
    CKey(CKey&& other) noexcept;
    CKey& operator=(CKey&& other) noexcept;

    /**
     * Check if key is valid (has been set).
     */
    bool IsValid() const { return m_valid; }

    /**
     * Generate a new random key pair.
     *
     * @return true on success
     */
    bool MakeNewKey();

    /**
     * Set key from raw bytes with corresponding public key.
     *
     * @param sk    Secret key bytes (must be SIZE bytes)
     * @param pk    Public key bytes (must be CPubKey::SIZE bytes)
     * @return true if valid key
     */
    bool Set(const uint8_t* sk, size_t skLen, const uint8_t* pk, size_t pkLen);
    bool Set(std::span<const uint8_t> sk, std::span<const uint8_t> pk) {
        return Set(sk.data(), sk.size(), pk.data(), pk.size());
    }

    /**
     * Set key from raw bytes (legacy, pubkey will need to be stored separately).
     * Note: GetPubKey() will not work without the pubkey being set.
     *
     * @param data  Secret key bytes (must be SIZE bytes)
     * @return true if valid key
     */
    bool Set(const uint8_t* data, size_t len);
    bool Set(std::span<const uint8_t> data) { return Set(data.data(), data.size()); }

    /**
     * Get raw key bytes.
     */
    const uint8_t* data() const { return m_keydata.data(); }
    const uint8_t* begin() const { return m_keydata.data(); }
    const uint8_t* end() const { return m_keydata.data() + SIZE; }
    size_t size() const { return SIZE; }

    /**
     * Sign a message hash.
     *
     * @param hash  256-bit hash to sign
     * @param sig   Output signature
     * @return true on success
     */
    bool Sign(const uint256& hash, std::vector<uint8_t>& sig) const;

    /**
     * Sign arbitrary data.
     *
     * @param data  Data to sign
     * @param sig   Output signature
     * @return true on success
     */
    bool SignData(std::span<const uint8_t> data, std::vector<uint8_t>& sig) const;

    /**
     * Get the public key.
     */
    class CPubKey GetPubKey() const;

private:
    crypto::SecureArray<SIZE> m_keydata;
    std::array<uint8_t, crypto::DILITHIUM5_PUBKEY_SIZE> m_pubkey{};
    bool m_valid{false};
    bool m_hasPubkey{false};
};

/**
 * A public key (Dilithium5 public key).
 *
 * Size: 2592 bytes (DILITHIUM5_PUBKEY_SIZE)
 *
 * Public keys can be freely copied and shared.
 */
class CPubKey {
public:
    static constexpr size_t SIZE = crypto::DILITHIUM5_PUBKEY_SIZE;

    CPubKey() = default;

    /**
     * Construct from raw bytes.
     */
    explicit CPubKey(const uint8_t* data, size_t len);
    explicit CPubKey(std::span<const uint8_t> data) : CPubKey(data.data(), data.size()) {}
    explicit CPubKey(const std::vector<uint8_t>& data) : CPubKey(data.data(), data.size()) {}

    /**
     * Check if key is valid.
     */
    bool IsValid() const { return m_valid; }

    /**
     * Get raw key bytes.
     */
    const uint8_t* data() const { return m_keydata.data(); }
    const uint8_t* begin() const { return m_keydata.data(); }
    const uint8_t* end() const { return m_keydata.data() + (m_valid ? SIZE : 0); }
    size_t size() const { return m_valid ? SIZE : 0; }

    /**
     * Get key as vector.
     */
    std::vector<uint8_t> GetVch() const {
        return std::vector<uint8_t>(begin(), end());
    }

    /**
     * Verify a signature.
     *
     * @param hash  256-bit hash that was signed
     * @param sig   Signature to verify
     * @return true if signature is valid
     */
    bool Verify(const uint256& hash, std::span<const uint8_t> sig) const;

    /**
     * Verify signature on arbitrary data.
     */
    bool VerifyData(std::span<const uint8_t> data, std::span<const uint8_t> sig) const;

    /**
     * Get the key ID (SHA3-256 hash of public key, truncated to 20 bytes).
     *
     * Used for address generation (P2PKH equivalent).
     */
    uint160 GetID() const;

    /**
     * Get the full key hash (SHA3-256).
     */
    uint256 GetHash() const;

    /**
     * Comparison operators.
     */
    bool operator==(const CPubKey& other) const;
    bool operator!=(const CPubKey& other) const { return !(*this == other); }
    bool operator<(const CPubKey& other) const;

private:
    std::array<uint8_t, SIZE> m_keydata{};
    bool m_valid{false};
};

/**
 * Key identifier (20-byte hash of public key).
 *
 * This is the hash used in P2PKH-style addresses.
 */
class CKeyID : public uint160 {
public:
    CKeyID() : uint160() {}
    explicit CKeyID(const uint160& hash) : uint160(hash) {}
    explicit CKeyID(const CPubKey& pubkey) : uint160(pubkey.GetID()) {}
};

/**
 * Script identifier (20-byte hash of script).
 *
 * This is the hash used in P2SH-style addresses.
 */
class CScriptID : public uint160 {
public:
    CScriptID() : uint160() {}
    explicit CScriptID(const uint160& hash) : uint160(hash) {}
    explicit CScriptID(const CScript& script);
};

/**
 * Address destination types.
 */
using CTxDestination = std::variant<
    std::monostate,   // No destination (empty)
    CKeyID,           // P2PKH (pay to public key hash)
    CScriptID         // P2SH (pay to script hash)
>;

/**
 * Check if destination is valid.
 */
inline bool IsValidDestination(const CTxDestination& dest) {
    return !std::holds_alternative<std::monostate>(dest);
}

/**
 * Get the script for a destination.
 */
CScript GetScriptForDestination(const CTxDestination& dest);

/**
 * Extract destination from a script.
 */
bool ExtractDestination(const CScript& script, CTxDestination& dest);

/**
 * Wallet error codes.
 */
enum class WalletError {
    OK = 0,
    INVALID_KEY,
    KEY_NOT_FOUND,
    SIGNING_FAILED,
    VERIFICATION_FAILED,
    DATABASE_ERROR,
    ENCRYPTION_ERROR,
    LOCKED,
    ALREADY_EXISTS,
    INSUFFICIENT_FUNDS,
    INVALID_ADDRESS,
    INTERNAL_ERROR,
};

/**
 * Convert error to string.
 */
const char* WalletErrorString(WalletError err);

} // namespace wallet

#endif // INTCOIN_WALLET_WALLET_H
