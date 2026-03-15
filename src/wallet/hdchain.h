// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_WALLET_HDCHAIN_H
#define INTCOIN_WALLET_HDCHAIN_H

#include <wallet/wallet.h>
#include <crypto/interface/types.h>
#include <primitives/uint256.h>

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace wallet {

/**
 * BIP44 path constants for INTcoin.
 *
 * Path: m/purpose'/coin_type'/account'/change/address_index
 *
 * - purpose = 44' (BIP44)
 * - coin_type = 2210' (INTcoin, matching mainnet port)
 */
static constexpr uint32_t BIP44_PURPOSE = 44;
static constexpr uint32_t BIP44_COIN_TYPE = 2210;  // INTcoin coin type

/**
 * Hardened derivation indicator (bit 31 set).
 */
static constexpr uint32_t HARDENED_BIT = 0x80000000;

/**
 * Make a hardened index.
 */
constexpr uint32_t Hardened(uint32_t index) {
    return index | HARDENED_BIT;
}

/**
 * Check if an index is hardened.
 */
constexpr bool IsHardened(uint32_t index) {
    return (index & HARDENED_BIT) != 0;
}

/**
 * Master seed size (32 bytes = 256 bits).
 */
static constexpr size_t MASTER_SEED_SIZE = 32;

/**
 * Derivation path component.
 */
struct HDPathComponent {
    uint32_t index;
    bool hardened;

    HDPathComponent(uint32_t idx, bool hard = false)
        : index(idx), hardened(hard) {}

    uint32_t GetIndex() const {
        return hardened ? (index | HARDENED_BIT) : index;
    }
};

/**
 * HD derivation path.
 *
 * Example: m/44'/2210'/0'/0/0
 */
class HDPath {
public:
    HDPath() = default;

    /**
     * Parse path from string.
     *
     * Format: m/44'/2210'/0'/0/0
     * ' indicates hardened derivation.
     */
    static std::optional<HDPath> Parse(const std::string& path);

    /**
     * Create a BIP44 path for INTcoin.
     *
     * @param account  Account index (hardened)
     * @param change   0 = external (receiving), 1 = internal (change)
     * @param index    Address index
     */
    static HDPath BIP44(uint32_t account, uint32_t change, uint32_t index);

    /**
     * Add a component to the path.
     */
    HDPath& Append(uint32_t index, bool hardened = false);
    HDPath& AppendHardened(uint32_t index) { return Append(index, true); }

    /**
     * Get path as string.
     */
    std::string ToString() const;

    /**
     * Get path components.
     */
    const std::vector<HDPathComponent>& GetPath() const { return m_path; }
    size_t Depth() const { return m_path.size(); }
    bool Empty() const { return m_path.empty(); }

private:
    std::vector<HDPathComponent> m_path;
};

/**
 * HD master key (derived from seed).
 *
 * The master key is the root of the HD tree. All child keys
 * are derived deterministically from this master.
 */
class HDMasterKey {
public:
    HDMasterKey() = default;

    /**
     * Generate from random entropy.
     */
    bool Generate();

    /**
     * Initialize from seed bytes.
     *
     * @param seed  32-byte seed (e.g., from BIP39 mnemonic)
     */
    bool SetSeed(std::span<const uint8_t> seed);

    /**
     * Check if master key is valid.
     */
    bool IsValid() const { return m_valid; }

    /**
     * Get the master chain code.
     */
    const uint256& GetChainCode() const { return m_chainCode; }

    /**
     * Get the master seed (for backup).
     */
    std::span<const uint8_t> GetSeed() const {
        return std::span<const uint8_t>(m_seed.data(), MASTER_SEED_SIZE);
    }

    /**
     * Derive a child key at the given path.
     *
     * @param path  Derivation path (e.g., m/44'/2210'/0'/0/0)
     * @param key   Output: derived private key
     * @return true on success
     */
    bool DeriveKey(const HDPath& path, CKey& key) const;

    /**
     * Derive key at a single child index.
     *
     * Internal use for path traversal.
     */
    bool DeriveChild(uint32_t index, const uint8_t* parentEntropy,
                     const uint256& parentChainCode,
                     uint8_t* childEntropy, uint256& childChainCode) const;

private:
    crypto::SecureArray<MASTER_SEED_SIZE> m_seed;
    crypto::SecureArray<MASTER_SEED_SIZE> m_masterEntropy;
    uint256 m_chainCode;
    bool m_valid{false};
};

/**
 * HD key derivation info stored with keys.
 */
struct HDKeyMetadata {
    HDPath path;
    uint256 masterFingerprint;  // First 4 bytes of master pubkey hash

    bool IsHD() const { return !path.Empty(); }
};

/**
 * Extended public key (ixpub).
 *
 * Serialized format:
 * - Version: 4 bytes (network + key type identifier)
 * - Depth: 1 byte (0 for master, increases with each derivation)
 * - Parent fingerprint: 4 bytes (first 4 bytes of parent pubkey hash)
 * - Child index: 4 bytes (derivation index, hardened has bit 31 set)
 * - Chain code: 32 bytes
 * - Public key: 2592 bytes (Dilithium5)
 *
 * Total: 2637 bytes, encoded as ~3600 Bech32 characters.
 */
class CExtPubKey {
public:
    static constexpr size_t KEY_SIZE = crypto::DILITHIUM5_PUBKEY_SIZE;
    static constexpr size_t CHAINCODE_SIZE = 32;
    static constexpr size_t SERIALIZED_SIZE = 4 + 1 + 4 + 4 + CHAINCODE_SIZE + KEY_SIZE; // 2637

    // Version bytes (magic)
    static constexpr uint32_t MAINNET_VERSION = 0x0488B21E;  // ixpub
    static constexpr uint32_t TESTNET_VERSION = 0x043587CF;  // ixpub_test

    uint8_t nDepth{0};
    uint32_t nFingerprint{0};
    uint32_t nChild{0};
    std::array<uint8_t, CHAINCODE_SIZE> chaincode{};
    CPubKey pubkey;

    CExtPubKey() = default;

    /**
     * Serialize to raw bytes.
     */
    std::vector<uint8_t> Serialize(bool mainnet = true) const;

    /**
     * Deserialize from raw bytes.
     */
    bool Unserialize(std::span<const uint8_t> data, bool& isMainnet);

    /**
     * Encode to ixpub string (Bech32-style).
     */
    std::string Encode(bool mainnet = true) const;

    /**
     * Decode from ixpub string.
     */
    static std::optional<CExtPubKey> Decode(const std::string& str);

    /**
     * Derive child extended public key.
     * Note: Only non-hardened derivation is possible from public key.
     */
    bool Derive(CExtPubKey& out, uint32_t nChild) const;

    bool IsValid() const { return pubkey.IsValid(); }

    bool operator==(const CExtPubKey& other) const;
    bool operator!=(const CExtPubKey& other) const { return !(*this == other); }
};

/**
 * Extended private key (ixprv).
 *
 * Serialized format:
 * - Version: 4 bytes (network + key type identifier)
 * - Depth: 1 byte
 * - Parent fingerprint: 4 bytes
 * - Child index: 4 bytes
 * - Chain code: 32 bytes
 * - Private key: 4896 bytes (Dilithium5)
 *
 * Total: 4941 bytes, encoded as ~6750 Bech32 characters.
 */
class CExtKey {
public:
    static constexpr size_t KEY_SIZE = crypto::DILITHIUM5_SECRETKEY_SIZE;
    static constexpr size_t CHAINCODE_SIZE = 32;
    static constexpr size_t SERIALIZED_SIZE = 4 + 1 + 4 + 4 + CHAINCODE_SIZE + KEY_SIZE + crypto::DILITHIUM5_PUBKEY_SIZE;

    // Version bytes (magic)
    static constexpr uint32_t MAINNET_VERSION = 0x0488ADE4;  // ixprv
    static constexpr uint32_t TESTNET_VERSION = 0x04358394;  // ixprv_test

    uint8_t nDepth{0};
    uint32_t nFingerprint{0};
    uint32_t nChild{0};
    std::array<uint8_t, CHAINCODE_SIZE> chaincode{};
    CKey key;
    // We also store the pubkey since Dilithium can't derive pubkey from secret
    std::array<uint8_t, crypto::DILITHIUM5_PUBKEY_SIZE> pubkeyData{};

    CExtKey() = default;

    /**
     * Serialize to raw bytes.
     */
    std::vector<uint8_t> Serialize(bool mainnet = true) const;

    /**
     * Serialize to SecureVector (zeros on destruction).
     * SECURITY: Use this when handling key material that needs secure cleanup.
     */
    crypto::SecureVector SerializeSecure(bool mainnet = true) const;

    /**
     * Deserialize from raw bytes.
     */
    bool Unserialize(std::span<const uint8_t> data, bool& isMainnet);

    /**
     * Encode to ixprv string (Bech32-style).
     */
    std::string Encode(bool mainnet = true) const;

    /**
     * Decode from ixprv string.
     */
    static std::optional<CExtKey> Decode(const std::string& str);

    /**
     * Get the corresponding extended public key.
     */
    CExtPubKey Neuter() const;

    /**
     * Derive child extended private key.
     */
    bool Derive(CExtKey& out, uint32_t nChild) const;

    /**
     * Set master key from seed.
     */
    bool SetMaster(std::span<const uint8_t> seed);

    bool IsValid() const { return key.IsValid(); }
};

/**
 * Encode extended key to ixpub/ixprv string.
 */
std::string EncodeExtPubKey(const CExtPubKey& key, bool mainnet = true);
std::string EncodeExtKey(const CExtKey& key, bool mainnet = true);

/**
 * Decode ixpub/ixprv string to extended key.
 */
std::optional<CExtPubKey> DecodeExtPubKey(const std::string& str);
std::optional<CExtKey> DecodeExtKey(const std::string& str);

/**
 * Generate master key fingerprint (first 4 bytes of pubkey hash).
 */
uint32_t GetKeyFingerprint(const CPubKey& pubkey);

/**
 * Convert mnemonic words to seed bytes.
 *
 * @param words     Space-separated mnemonic words (12, 15, 18, 21, or 24 words)
 * @param passphrase Optional passphrase (BIP39)
 * @param seed      Output: 64-byte seed
 * @return true if valid mnemonic
 */
bool MnemonicToSeed(const std::string& words, const std::string& passphrase,
                    std::array<uint8_t, 64>& seed);

/**
 * Generate mnemonic from entropy.
 *
 * @param entropy   16-32 bytes of entropy (128-256 bits)
 * @return Space-separated mnemonic words
 */
std::string EntropyToMnemonic(std::span<const uint8_t> entropy);

/**
 * Validate mnemonic checksum.
 */
bool ValidateMnemonic(const std::string& words);

} // namespace wallet

#endif // INTCOIN_WALLET_HDCHAIN_H
