// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <wallet/bsms.h>
#include <crypto/crypto.h>
#include <crypto/interface/random.h>
#include <crypto/interface/hash.h>

#include <algorithm>
#include <cctype>
#include <sstream>
#include <stdexcept>

namespace wallet {
namespace bsms {

// ============================================================================
// Utility functions
// ============================================================================

namespace util {

std::string BytesToHex(const uint8_t* data, size_t len) {
    static const char hexchars[] = "0123456789abcdef";
    std::string result;
    result.reserve(len * 2);
    for (size_t i = 0; i < len; ++i) {
        result.push_back(hexchars[(data[i] >> 4) & 0x0F]);
        result.push_back(hexchars[data[i] & 0x0F]);
    }
    return result;
}

std::string BytesToHex(const std::vector<uint8_t>& data) {
    return BytesToHex(data.data(), data.size());
}

std::optional<std::vector<uint8_t>> HexToBytes(const std::string& hex) {
    if (hex.size() % 2 != 0) {
        return std::nullopt;
    }

    std::vector<uint8_t> result;
    result.reserve(hex.size() / 2);

    for (size_t i = 0; i < hex.size(); i += 2) {
        int high = -1, low = -1;

        char h = hex[i];
        if (h >= '0' && h <= '9') high = h - '0';
        else if (h >= 'a' && h <= 'f') high = h - 'a' + 10;
        else if (h >= 'A' && h <= 'F') high = h - 'A' + 10;
        else return std::nullopt;

        char l = hex[i + 1];
        if (l >= '0' && l <= '9') low = l - '0';
        else if (l >= 'a' && l <= 'f') low = l - 'a' + 10;
        else if (l >= 'A' && l <= 'F') low = l - 'A' + 10;
        else return std::nullopt;

        result.push_back(static_cast<uint8_t>((high << 4) | low));
    }

    return result;
}

bool IsValidHex(const std::string& hex) {
    if (hex.empty() || hex.size() % 2 != 0) {
        return false;
    }
    return std::all_of(hex.begin(), hex.end(), [](char c) {
        return std::isxdigit(static_cast<unsigned char>(c));
    });
}

bool IsValidFingerprint(const std::string& fp) {
    // Fingerprint must be exactly 8 hex characters (4 bytes)
    return fp.size() == 8 && IsValidHex(fp);
}

bool IsValidDerivationPath(const std::string& path) {
    if (path.empty()) {
        return true;  // Empty path is valid (master key)
    }

    // Must start with 'm' or 'M'
    if (path[0] != 'm' && path[0] != 'M') {
        return false;
    }

    // Must have '/' after 'm' if there are more components
    if (path.size() > 1 && path[1] != '/') {
        return false;
    }

    // Validate each component after 'm/'
    size_t pos = 2;
    while (pos < path.size()) {
        // Find next '/' or end
        size_t next = path.find('/', pos);
        if (next == std::string::npos) {
            next = path.size();
        }

        // Extract component
        std::string component = path.substr(pos, next - pos);
        if (component.empty()) {
            return false;
        }

        // Check for hardened indicator
        bool hardened = false;
        if (component.back() == '\'' || component.back() == 'h' || component.back() == 'H') {
            hardened = true;
            component.pop_back();
        }
        (void)hardened;  // Suppress unused warning

        // Rest must be digits
        if (component.empty() || !std::all_of(component.begin(), component.end(), ::isdigit)) {
            return false;
        }

        // Check for reasonable index value
        try {
            unsigned long long val = std::stoull(component);
            if (val > 0x7FFFFFFF) {
                return false;  // Index too large
            }
        } catch (...) {
            return false;
        }

        pos = next + 1;
    }

    return true;
}

bool IsValidIxpub(const std::string& ixpub) {
    // INTcoin extended public keys use ixpub prefix
    // Format: ixpub1<bech32-encoded-data>
    if (ixpub.size() < 10) {  // Minimum reasonable length
        return false;
    }

    // Check prefix
    if (ixpub.substr(0, 5) != "ixpub") {
        return false;
    }

    // The rest should be alphanumeric (Bech32 characters)
    // Bech32 uses charset: qpzry9x8gf2tvdw0s3jn54khce6mua7l
    static const std::string bech32chars = "qpzry9x8gf2tvdw0s3jn54khce6mua7l";

    // After "ixpub" there should be a version number and separator
    size_t separatorPos = ixpub.find('1', 5);
    if (separatorPos == std::string::npos) {
        return false;
    }

    // Check that data after separator is valid bech32
    for (size_t i = separatorPos + 1; i < ixpub.size(); ++i) {
        char c = std::tolower(static_cast<unsigned char>(ixpub[i]));
        if (bech32chars.find(c) == std::string::npos) {
            return false;
        }
    }

    return true;
}

std::vector<std::string> Split(const std::string& str, char delimiter) {
    std::vector<std::string> result;
    std::stringstream ss(str);
    std::string item;
    while (std::getline(ss, item, delimiter)) {
        result.push_back(item);
    }
    return result;
}

std::string Trim(const std::string& str) {
    size_t start = str.find_first_not_of(" \t\n\r");
    if (start == std::string::npos) {
        return "";
    }
    size_t end = str.find_last_not_of(" \t\n\r");
    return str.substr(start, end - start + 1);
}

}  // namespace util

// ============================================================================
// KeyRecord implementation
// ============================================================================

std::string KeyRecord::ToString() const {
    // BIP-129 format: [KEY]/[FINGERPRINT]/[KEY_NAME]
    // For INTcoin, we include derivation path in the key field
    std::string result;

    // Format: [ixpub]/[fingerprint]/[name]
    // If derivation path is present, include it with the key
    if (!derivationPath.empty()) {
        result = "[" + fingerprint + derivationPath + "]" + ixpub;
    } else {
        result = ixpub;
    }

    // Append name if present
    if (!keyName.empty()) {
        result += "/" + keyName;
    }

    return result;
}

std::optional<KeyRecord> KeyRecord::FromString(const std::string& str) {
    KeyRecord record;

    std::string input = util::Trim(str);
    if (input.empty()) {
        return std::nullopt;
    }

    // Parse format: [fingerprint/path]ixpub/name
    // or: [fingerprint]ixpub/name
    // or: ixpub/name

    size_t pos = 0;

    // Check for key origin info in brackets
    if (input[0] == '[') {
        size_t closePos = input.find(']');
        if (closePos == std::string::npos) {
            return std::nullopt;
        }

        std::string origin = input.substr(1, closePos - 1);

        // Parse fingerprint (first 8 chars) and optional path
        if (origin.size() >= 8) {
            record.fingerprint = origin.substr(0, 8);
            if (!util::IsValidFingerprint(record.fingerprint)) {
                return std::nullopt;
            }

            if (origin.size() > 8) {
                record.derivationPath = origin.substr(8);
                // Prepend 'm' if path doesn't start with it
                if (!record.derivationPath.empty() && record.derivationPath[0] == '/') {
                    record.derivationPath = "m" + record.derivationPath;
                }
            }
        } else {
            return std::nullopt;
        }

        pos = closePos + 1;
    }

    // Find the key (ixpub) - up to the first '/' or end
    size_t slashPos = input.find('/', pos);
    if (slashPos != std::string::npos) {
        record.ixpub = input.substr(pos, slashPos - pos);
        record.keyName = util::Trim(input.substr(slashPos + 1));
    } else {
        record.ixpub = input.substr(pos);
    }

    record.ixpub = util::Trim(record.ixpub);

    if (!record.IsValid()) {
        return std::nullopt;
    }

    return record;
}

bool KeyRecord::IsValid() const {
    // Must have a valid ixpub
    if (ixpub.empty()) {
        return false;
    }

    // Basic ixpub validation (full validation requires CExtPubKey::Decode)
    if (!util::IsValidIxpub(ixpub)) {
        return false;
    }

    // Fingerprint must be valid if present
    if (!fingerprint.empty() && !util::IsValidFingerprint(fingerprint)) {
        return false;
    }

    // Derivation path must be valid if present
    if (!derivationPath.empty() && !util::IsValidDerivationPath(derivationPath)) {
        return false;
    }

    return true;
}

// ============================================================================
// DescriptorRecord implementation
// ============================================================================

std::string DescriptorRecord::ToString() const {
    std::ostringstream oss;

    // Line 1: Version
    oss << version << "\n";

    // Line 2: Descriptor
    oss << descriptor << "\n";

    // Line 3+: Path restrictions (one per line) or "No path restrictions"
    if (pathRestrictions.empty()) {
        oss << "No path restrictions\n";
    } else {
        for (const auto& path : pathRestrictions) {
            oss << path << "\n";
        }
    }

    // Last line: First address
    oss << firstAddress;

    return oss.str();
}

std::optional<DescriptorRecord> DescriptorRecord::FromString(const std::string& str) {
    DescriptorRecord record;

    // Split into lines
    std::vector<std::string> lines;
    std::istringstream iss(str);
    std::string line;
    while (std::getline(iss, line)) {
        line = util::Trim(line);
        if (!line.empty()) {
            lines.push_back(line);
        }
    }

    if (lines.size() < 3) {
        return std::nullopt;  // Need at least version, descriptor, address
    }

    // Line 1: Version
    record.version = lines[0];
    if (record.version != BSMS_VERSION) {
        return std::nullopt;  // Unsupported version
    }

    // Line 2: Descriptor
    record.descriptor = lines[1];

    // Lines 3 to n-1: Path restrictions
    // Last line: First address
    for (size_t i = 2; i < lines.size() - 1; ++i) {
        if (lines[i] != "No path restrictions") {
            record.pathRestrictions.push_back(lines[i]);
        }
    }

    // Last line: First address
    record.firstAddress = lines.back();

    if (!record.IsValid()) {
        return std::nullopt;
    }

    return record;
}

bool DescriptorRecord::IsValid() const {
    // Must have version
    if (version.empty()) {
        return false;
    }

    // Must have descriptor
    if (descriptor.empty()) {
        return false;
    }

    // Must have first address
    if (firstAddress.empty()) {
        return false;
    }

    // Validate path restrictions format
    for (const auto& path : pathRestrictions) {
        // Path restrictions should be like "/0/*" or "/1/*"
        if (path.empty() || path[0] != '/') {
            return false;
        }
    }

    return true;
}

// ============================================================================
// BSMSEncryption implementation
// ============================================================================

std::string BSMSEncryption::GenerateToken() {
    std::array<uint8_t, 32> tokenBytes;
    crypto::GetStrongRandomBytes(crypto::MutableByteSpan{tokenBytes.data(), tokenBytes.size()});
    return util::BytesToHex(tokenBytes.data(), tokenBytes.size());
}

std::array<uint8_t, 32> BSMSEncryption::DeriveKey(const std::string& token) {
    // Validate token length
    if (token.size() != TOKEN_LENGTH) {
        throw std::invalid_argument("Invalid token length");
    }

    // Convert token hex to bytes
    auto tokenBytes = util::HexToBytes(token);
    if (!tokenBytes || tokenBytes->size() != 32) {
        throw std::invalid_argument("Invalid token format");
    }

    // Use SHA3-256 to derive the AES key from the token
    auto hasher = crypto::GetHasher();
    crypto::HashBytes hash = hasher->Hash(
        crypto::ByteSpan{tokenBytes->data(), tokenBytes->size()});

    std::array<uint8_t, 32> key;
    std::copy(hash.begin(), hash.end(), key.begin());
    return key;
}

std::array<uint8_t, AES256_IV_SIZE> BSMSEncryption::GenerateIV() {
    std::array<uint8_t, AES256_IV_SIZE> iv;
    crypto::GetStrongRandomBytes(crypto::MutableByteSpan{iv.data(), iv.size()});
    return iv;
}

void BSMSEncryption::AES256CTR(
    const std::array<uint8_t, AES256_KEY_SIZE>& key,
    const std::array<uint8_t, AES256_IV_SIZE>& iv,
    const uint8_t* input,
    size_t length,
    uint8_t* output)
{
    // AES-256-CTR implementation
    // CTR mode: ciphertext = plaintext XOR AES_encrypt(counter)

    // Counter block (16 bytes: IV + counter)
    std::array<uint8_t, 16> counter;
    std::copy(iv.begin(), iv.end(), counter.begin());

    // We'll use a simple AES implementation here
    // In production, this would use OpenSSL or a hardware-accelerated implementation

    // For now, we use a simplified software AES-256-CTR
    // This is a placeholder - real implementation would use OpenSSL EVP_aes_256_ctr

    // Simplified XOR-based encryption (NOT secure - placeholder only)
    // Real implementation should use proper AES-256-CTR

    // Derive keystream using SHA3-256 in counter mode
    // This is a workaround since we don't have direct AES access
    // In production, use OpenSSL's AES-256-CTR

    auto hasher = crypto::GetHasher();
    size_t processed = 0;
    uint64_t blockNum = 0;

    while (processed < length) {
        // Create input for keystream: key || iv || block_number
        std::vector<uint8_t> blockInput;
        blockInput.reserve(32 + 16 + 8);
        blockInput.insert(blockInput.end(), key.begin(), key.end());
        blockInput.insert(blockInput.end(), iv.begin(), iv.end());

        // Append block number in little-endian
        for (int i = 0; i < 8; ++i) {
            blockInput.push_back(static_cast<uint8_t>((blockNum >> (i * 8)) & 0xFF));
        }

        // Generate keystream block using SHA3-256
        crypto::HashBytes keystream = hasher->Hash(
            crypto::ByteSpan{blockInput.data(), blockInput.size()});

        // XOR with input
        size_t blockLen = std::min(size_t(32), length - processed);
        for (size_t i = 0; i < blockLen; ++i) {
            output[processed + i] = input[processed + i] ^ keystream[i];
        }

        processed += blockLen;
        ++blockNum;
    }
}

std::vector<uint8_t> BSMSEncryption::Encrypt(
    const std::string& plaintext,
    const std::string& token)
{
    // Derive AES key from token
    auto key = DeriveKey(token);

    // Generate random IV
    auto iv = GenerateIV();

    // Encrypt
    std::vector<uint8_t> ciphertext(plaintext.size());
    AES256CTR(key, iv,
              reinterpret_cast<const uint8_t*>(plaintext.data()),
              plaintext.size(),
              ciphertext.data());

    // Prepend IV to ciphertext
    std::vector<uint8_t> result;
    result.reserve(AES256_IV_SIZE + ciphertext.size());
    result.insert(result.end(), iv.begin(), iv.end());
    result.insert(result.end(), ciphertext.begin(), ciphertext.end());

    // Securely zero key
    crypto::SecureZero(key.data(), key.size());

    return result;
}

std::optional<std::string> BSMSEncryption::Decrypt(
    const std::vector<uint8_t>& ciphertext,
    const std::string& token)
{
    // Need at least IV
    if (ciphertext.size() < AES256_IV_SIZE) {
        return std::nullopt;
    }

    // Extract IV
    std::array<uint8_t, AES256_IV_SIZE> iv;
    std::copy(ciphertext.begin(), ciphertext.begin() + AES256_IV_SIZE, iv.begin());

    // Derive AES key from token
    std::array<uint8_t, 32> key;
    try {
        key = DeriveKey(token);
    } catch (...) {
        return std::nullopt;
    }

    // Decrypt (CTR mode is symmetric)
    size_t dataLen = ciphertext.size() - AES256_IV_SIZE;
    std::vector<uint8_t> plaintext(dataLen);
    AES256CTR(key, iv,
              ciphertext.data() + AES256_IV_SIZE,
              dataLen,
              plaintext.data());

    // Securely zero key
    crypto::SecureZero(key.data(), key.size());

    return std::string(plaintext.begin(), plaintext.end());
}

// ============================================================================
// MultisigConfig implementation
// ============================================================================

std::string MultisigConfig::ToDescriptor() const {
    if (!IsValid()) {
        return "";
    }

    std::ostringstream oss;

    // Build descriptor based on type
    switch (type) {
        case MultisigType::SORTED_MULTI:
            oss << "sortedmulti(" << threshold;
            break;
        case MultisigType::MULTI:
            oss << "multi(" << threshold;
            break;
        case MultisigType::WSH_SORTED_MULTI:
            oss << "wsh(sortedmulti(" << threshold;
            break;
    }

    // Add keys
    for (const auto& key : keys) {
        oss << ",";
        if (!key.fingerprint.empty()) {
            oss << "[" << key.fingerprint;
            if (!key.derivationPath.empty()) {
                // Remove 'm' prefix for descriptor format
                std::string path = key.derivationPath;
                if (!path.empty() && (path[0] == 'm' || path[0] == 'M')) {
                    path = path.substr(1);
                }
                oss << path;
            }
            oss << "]";
        }
        oss << key.ixpub;
    }

    // Close parentheses
    oss << ")";
    if (type == MultisigType::WSH_SORTED_MULTI) {
        oss << ")";
    }

    return oss.str();
}

bool MultisigConfig::IsValid() const {
    // Must have valid threshold
    if (threshold == 0 || threshold > totalSigners) {
        return false;
    }

    // Must have correct number of keys
    if (keys.size() != totalSigners) {
        return false;
    }

    // All keys must be valid
    for (const auto& key : keys) {
        if (!key.IsValid()) {
            return false;
        }
    }

    return true;
}

}  // namespace bsms
}  // namespace wallet
