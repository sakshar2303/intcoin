// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_WALLET_BSMS_H
#define INTCOIN_WALLET_BSMS_H

#include <version.h>

#include <string>
#include <vector>
#include <optional>
#include <array>
#include <cstdint>

namespace wallet {
namespace bsms {

// BIP-129: BSMS specification version (defined in version.h)
static constexpr const char* BSMS_VERSION = version::BSMS_VERSION_STRING;
static constexpr const char* BSMS_FILE_EXTENSION = ".bsms";
static constexpr const char* BSMS_ENCRYPTED_EXTENSION = ".dat";

// Token length for encryption (hex string)
static constexpr size_t TOKEN_LENGTH = 64;  // 32 bytes as hex

// AES-256 key/IV sizes
static constexpr size_t AES256_KEY_SIZE = 32;
static constexpr size_t AES256_IV_SIZE = 16;

// Signer roles per BIP-129
enum class SignerRole {
    COORDINATOR,  // Initiates setup, gathers keys, distributes descriptor
    SIGNER        // Contributes public key, receives descriptor
};

// Key record from signer (Round 1)
// Format: [XPUB]/[FINGERPRINT]/[KEY_NAME]
// Adapted for INTcoin: uses ixpub (Dilithium5 extended public key)
struct KeyRecord {
    std::string ixpub;           // Extended public key (ixpub1...)
    std::string fingerprint;     // Master key fingerprint (8 hex chars)
    std::string keyName;         // Human-readable name
    std::string derivationPath;  // e.g., "m/48'/2210'/0'/2'"

    // Serialize to BIP-129 format
    std::string ToString() const;

    // Parse from BIP-129 format
    static std::optional<KeyRecord> FromString(const std::string& str);

    // Validate the key record
    bool IsValid() const;
};

// Descriptor record from coordinator (Round 2)
// Per BIP-129: version, descriptor, path restrictions, first address
struct DescriptorRecord {
    std::string version;              // "BSMS 1.0"
    std::string descriptor;           // Output descriptor (adapted for Dilithium5)
    std::vector<std::string> pathRestrictions;  // e.g., "/0/*", "/1/*"
    std::string firstAddress;         // Wallet's first receiving address

    // Serialize to BIP-129 format
    std::string ToString() const;

    // Parse from BIP-129 format
    static std::optional<DescriptorRecord> FromString(const std::string& str);

    // Validate the descriptor record
    bool IsValid() const;
};

// Encryption/decryption using AES-256-CTR per BIP-129
// Uses TOKEN as key derivation input
class BSMSEncryption {
public:
    // Generate random TOKEN (32 bytes, returned as 64 hex chars)
    static std::string GenerateToken();

    // Encrypt data with TOKEN
    static std::vector<uint8_t> Encrypt(
        const std::string& plaintext,
        const std::string& token);

    // Decrypt data with TOKEN
    static std::optional<std::string> Decrypt(
        const std::vector<uint8_t>& ciphertext,
        const std::string& token);

private:
    // Derive AES key from TOKEN using SHA3-256
    static std::array<uint8_t, 32> DeriveKey(const std::string& token);

    // Generate random IV for AES-CTR
    static std::array<uint8_t, AES256_IV_SIZE> GenerateIV();

    // AES-256-CTR encryption/decryption (same operation)
    static void AES256CTR(
        const std::array<uint8_t, AES256_KEY_SIZE>& key,
        const std::array<uint8_t, AES256_IV_SIZE>& iv,
        const uint8_t* input,
        size_t length,
        uint8_t* output);
};

// Multisig policy types supported
enum class MultisigType {
    SORTED_MULTI,    // sortedmulti(k, key1, key2, ...)
    MULTI,           // multi(k, key1, key2, ...)
    WSH_SORTED_MULTI // wsh(sortedmulti(...))  -- if witness supported
};

// Multisig configuration
struct MultisigConfig {
    MultisigType type;
    uint32_t threshold;     // k in k-of-n
    uint32_t totalSigners;  // n in k-of-n
    std::vector<KeyRecord> keys;

    // Generate descriptor from config
    std::string ToDescriptor() const;

    // Validate configuration
    bool IsValid() const;
};

// Utility functions
namespace util {

// Convert bytes to hex string
std::string BytesToHex(const uint8_t* data, size_t len);
std::string BytesToHex(const std::vector<uint8_t>& data);

// Convert hex string to bytes
std::optional<std::vector<uint8_t>> HexToBytes(const std::string& hex);

// Validate hex string
bool IsValidHex(const std::string& hex);

// Validate fingerprint (8 hex chars)
bool IsValidFingerprint(const std::string& fp);

// Validate derivation path
bool IsValidDerivationPath(const std::string& path);

// Validate ixpub format
bool IsValidIxpub(const std::string& ixpub);

// Split string by delimiter
std::vector<std::string> Split(const std::string& str, char delimiter);

// Trim whitespace
std::string Trim(const std::string& str);

}  // namespace util

}  // namespace bsms
}  // namespace wallet

#endif  // INTCOIN_WALLET_BSMS_H
