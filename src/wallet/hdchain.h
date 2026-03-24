// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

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

// BIP-32 constants adapted for INTcoin
static constexpr uint32_t HARDENED_FLAG = 0x80000000;
static constexpr size_t SEED_MIN_LENGTH = 16;   // 128 bits
static constexpr size_t SEED_MAX_LENGTH = 64;   // 512 bits
static constexpr size_t CHAINCODE_LENGTH = 32;

// BIP-44 coin type for INTcoin
static constexpr uint32_t COIN_TYPE = 2210;

// Extended key version bytes (for ixpub/ixprv encoding)
static constexpr uint32_t MAINNET_PRIVATE = 0x0488ADE4;  // ixprv
static constexpr uint32_t MAINNET_PUBLIC  = 0x0488B21E;  // ixpub
static constexpr uint32_t TESTNET_PRIVATE = 0x04358394;  // tixprv
static constexpr uint32_t TESTNET_PUBLIC  = 0x043587CF;  // tixpub

// Legacy constants (for backward compatibility)
static constexpr uint32_t BIP44_PURPOSE = 44;
static constexpr uint32_t BIP44_COIN_TYPE = COIN_TYPE;
static constexpr uint32_t HARDENED_BIT = HARDENED_FLAG;
static constexpr size_t MASTER_SEED_SIZE = 32;

/**
 * Make a hardened index.
 */
constexpr uint32_t Hardened(uint32_t index) {
    return index | HARDENED_FLAG;
}

/**
 * Check if an index is hardened.
 */
constexpr bool IsHardened(uint32_t index) {
    return (index & HARDENED_FLAG) != 0;
}

// Chain code for HD derivation
using ChainCode = std::array<uint8_t, CHAINCODE_LENGTH>;

/**
 * HD derivation path component.
 */
struct HDPathComponent {
    uint32_t index;
    bool hardened;

    HDPathComponent() : index(0), hardened(false) {}
    HDPathComponent(uint32_t idx, bool hard = false) : index(idx), hardened(hard) {}

    uint32_t ToIndex() const {
        return hardened ? (index | HARDENED_FLAG) : index;
    }

    // Legacy alias
    uint32_t GetIndex() const { return ToIndex(); }

    std::string ToString() const;
    static std::optional<HDPathComponent> Parse(const std::string& str);
};

/**
 * BIP-32 derivation path (e.g., m/44'/2210'/0'/0/0).
 *
 * INTcoin uses BIP-44 paths with coin type 2210.
 */
class HDPath {
public:
    HDPath() = default;

    /**
     * Parse path from string.
     *
     * Format: m/44'/2210'/0'/0/0
     * ' or h/H indicates hardened derivation.
     */
    static std::optional<HDPath> Parse(const std::string& pathStr);

    /**
     * Create a BIP44 path for INTcoin.
     *
     * Path: m/44'/2210'/account'/change/index
     *
     * @param account  Account index (hardened)
     * @param change   0 = external (receiving), 1 = internal (change)
     * @param index    Address index
     */
    static HDPath BIP44(uint32_t account, uint32_t change, uint32_t index);

    /**
     * Create a BIP48 multisig path for INTcoin.
     *
     * Path: m/48'/2210'/account'/scriptType'/change/index
     *
     * @param account     Account index
     * @param scriptType  Script type (1=P2SH-P2WSH, 2=P2WSH native)
     * @param change      0 = external, 1 = internal
     * @param index       Address index
     */
    static HDPath BIP48Multisig(uint32_t account, uint32_t scriptType, uint32_t change, uint32_t index);

    // Path manipulation
    void Push(uint32_t index, bool hardened = false);
    void Push(const HDPathComponent& component);
    HDPath Parent() const;
    HDPath Child(uint32_t index, bool hardened = false) const;

    // Legacy interface
    HDPath& Append(uint32_t index, bool hardened = false);
    HDPath& AppendHardened(uint32_t index) { return Append(index, true); }

    // Accessors
    bool IsEmpty() const { return m_components.empty(); }
    bool Empty() const { return IsEmpty(); }  // Legacy alias
    size_t Depth() const { return m_components.size(); }
    const std::vector<HDPathComponent>& Components() const { return m_components; }
    const std::vector<HDPathComponent>& GetPath() const { return m_components; }  // Legacy alias

    // Serialization
    std::string ToString() const;

private:
    std::vector<HDPathComponent> m_components;
    bool m_isMaster{true};
};

/**
 * BIP-32 extended public key (adapted for Dilithium5).
 *
 * Serialized format:
 * - Version: 4 bytes (network + key type identifier)
 * - Depth: 1 byte (0 for master, increases with each derivation)
 * - Parent fingerprint: 4 bytes (first 4 bytes of parent pubkey hash)
 * - Child index: 4 bytes (derivation index, hardened has bit 31 set)
 * - Chain code: 32 bytes
 * - Public key: 2592 bytes (Dilithium5)
 *
 * Total: 2637 bytes, encoded as Bech32 string with ixpub prefix.
 *
 * Note: Dilithium5 cannot derive child public keys from parent public key.
 * All derivation must use the private key (CExtKey).
 */
class CExtPubKey {
public:
    static constexpr size_t KEY_SIZE = crypto::DILITHIUM5_PUBKEY_SIZE;
    static constexpr size_t SERIALIZED_SIZE = 4 + 1 + 4 + 4 + CHAINCODE_LENGTH + KEY_SIZE;  // 2637

    // Version bytes
    static constexpr uint32_t MAINNET_VERSION = MAINNET_PUBLIC;
    static constexpr uint32_t TESTNET_VERSION = TESTNET_PUBLIC;

    CExtPubKey() = default;

    // Get underlying pubkey
    const CPubKey& GetPubKey() const { return m_pubKey; }

    // Accessors
    const ChainCode& GetChainCode() const { return m_chainCode; }
    uint8_t GetDepth() const { return m_depth; }
    uint32_t GetChildNum() const { return m_childNum; }
    const std::array<uint8_t, 4>& GetFingerprint() const { return m_fingerprint; }

    // Legacy accessors (direct member access pattern)
    uint8_t nDepth{0};
    uint32_t nFingerprint{0};
    uint32_t nChild{0};
    std::array<uint8_t, CHAINCODE_LENGTH> chaincode{};
    CPubKey pubkey;

    // Serialization (ixpub format)
    std::string Encode(bool mainnet = true) const;
    static std::optional<CExtPubKey> Decode(const std::string& str);

    // Binary serialization
    std::vector<uint8_t> Serialize(bool mainnet = true) const;
    bool Deserialize(const std::vector<uint8_t>& data);
    bool Unserialize(std::span<const uint8_t> data, bool& isMainnet);

    /**
     * Derive child extended public key.
     *
     * Note: Dilithium5 cannot derive child public keys from parent public key.
     * This always returns false - use CExtKey::Derive() instead.
     */
    bool Derive(CExtPubKey& out, uint32_t nChild) const;

    bool IsValid() const { return m_pubKey.IsValid() || pubkey.IsValid(); }

    bool operator==(const CExtPubKey& other) const;
    bool operator!=(const CExtPubKey& other) const { return !(*this == other); }

private:
    friend class CExtKey;
    CPubKey m_pubKey;
    ChainCode m_chainCode{};
    uint8_t m_depth{0};
    std::array<uint8_t, 4> m_fingerprint{};
    uint32_t m_childNum{0};
};

/**
 * BIP-32 extended private key (adapted for Dilithium5).
 *
 * Serialized format:
 * - Version: 4 bytes (network + key type identifier)
 * - Depth: 1 byte
 * - Parent fingerprint: 4 bytes
 * - Child index: 4 bytes
 * - Chain code: 32 bytes
 * - Private key: 4896 bytes (Dilithium5)
 * - Public key: 2592 bytes (needed because Dilithium5 cannot derive pubkey from sk)
 *
 * Total: 7533 bytes, encoded as Bech32 string with ixprv prefix.
 *
 * Uses SHAKE256 for key derivation (instead of HMAC-SHA512) for quantum resistance.
 */
class CExtKey {
public:
    static constexpr size_t KEY_SIZE = crypto::DILITHIUM5_SECRETKEY_SIZE;
    static constexpr size_t SERIALIZED_SIZE = 4 + 1 + 4 + 4 + CHAINCODE_LENGTH + KEY_SIZE + crypto::DILITHIUM5_PUBKEY_SIZE;

    // Version bytes
    static constexpr uint32_t MAINNET_VERSION = MAINNET_PRIVATE;
    static constexpr uint32_t TESTNET_VERSION = TESTNET_PRIVATE;

    CExtKey() = default;

    /**
     * Generate master key from seed per BIP-32.
     *
     * Uses SHAKE256 instead of HMAC-SHA512 for Dilithium5 compatibility.
     * Domain separator: "INTcoin HD seed"
     */
    bool SetMaster(const std::vector<uint8_t>& seed);
    bool SetMaster(std::span<const uint8_t> seed);

    /**
     * Derive child key.
     *
     * Note: Dilithium5 doesn't support public derivation.
     * Non-hardened derivation uses public key data but still requires
     * the private key to generate the child key pair.
     */
    bool Derive(CExtKey& out, uint32_t index) const;
    bool DerivePath(CExtKey& out, const HDPath& path) const;

    // Get extended public key
    CExtPubKey GetExtPubKey() const;
    CExtPubKey Neuter() const { return GetExtPubKey(); }  // Legacy alias

    // Get underlying key
    const CKey& GetKey() const { return m_key; }
    CKey& GetKey() { return m_key; }

    // Accessors
    const ChainCode& GetChainCode() const { return m_chainCode; }
    uint8_t GetDepth() const { return m_depth; }
    uint32_t GetChildNum() const { return m_childNum; }
    const std::array<uint8_t, 4>& GetFingerprint() const { return m_fingerprint; }

    // Legacy accessors (direct member access pattern)
    uint8_t nDepth{0};
    uint32_t nFingerprint{0};
    uint32_t nChild{0};
    std::array<uint8_t, CHAINCODE_LENGTH> chaincode{};
    CKey key;
    std::array<uint8_t, crypto::DILITHIUM5_PUBKEY_SIZE> pubkeyData{};

    // Serialization (ixprv format)
    std::string Encode(bool mainnet = true) const;
    static std::optional<CExtKey> Decode(const std::string& str);

    // Binary serialization
    std::vector<uint8_t> Serialize(bool mainnet = true) const;
    crypto::SecureVector SerializeSecure(bool mainnet = true) const;
    bool Deserialize(const std::vector<uint8_t>& data);
    bool Unserialize(std::span<const uint8_t> data, bool& isMainnet);

    bool IsValid() const { return m_key.IsValid() || key.IsValid(); }

private:
    CKey m_key;
    ChainCode m_chainCode{};
    uint8_t m_depth{0};
    std::array<uint8_t, 4> m_fingerprint{};
    uint32_t m_childNum{0};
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
     * @param seed  16-64 byte seed (e.g., from BIP39 mnemonic)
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

    bool IsHD() const { return !path.IsEmpty(); }
};

/**
 * Calculate key fingerprint (first 4 bytes of SHA3-256 of pubkey).
 */
std::array<uint8_t, 4> CalculateFingerprint(const CPubKey& pubKey);

/**
 * Generate master key fingerprint (first 4 bytes of pubkey hash).
 * Returns as uint32_t for backward compatibility.
 */
uint32_t GetKeyFingerprint(const CPubKey& pubkey);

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
