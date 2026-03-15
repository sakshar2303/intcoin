// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <wallet/hdchain.h>
#include <wallet/bip39.h>
#include <crypto/crypto.h>
#include <crypto/impl/sha3/sha3.h>
#include <crypto/interface/random.h>

#include <algorithm>
#include <charconv>
#include <cstring>
#include <sstream>
#include <unordered_map>

namespace wallet {

// ============================================================================
// HDPath Implementation
// ============================================================================

std::optional<HDPath> HDPath::Parse(const std::string& path) {
    HDPath result;

    if (path.empty()) {
        return result;  // Empty path is valid (master)
    }

    std::istringstream ss(path);
    std::string token;

    // First token should be 'm' (master)
    if (!std::getline(ss, token, '/') || token != "m") {
        return std::nullopt;
    }

    // Parse remaining components
    while (std::getline(ss, token, '/')) {
        if (token.empty()) continue;

        bool hardened = false;
        if (token.back() == '\'' || token.back() == 'h' || token.back() == 'H') {
            hardened = true;
            token.pop_back();
        }

        uint32_t index;
        auto [ptr, ec] = std::from_chars(token.data(), token.data() + token.size(), index);
        if (ec != std::errc{} || ptr != token.data() + token.size()) {
            return std::nullopt;
        }

        result.Append(index, hardened);
    }

    return result;
}

HDPath HDPath::BIP44(uint32_t account, uint32_t change, uint32_t index) {
    HDPath path;
    path.AppendHardened(BIP44_PURPOSE);     // 44'
    path.AppendHardened(BIP44_COIN_TYPE);   // 2210'
    path.AppendHardened(account);           // account'
    path.Append(change, false);             // change (not hardened)
    path.Append(index, false);              // index (not hardened)
    return path;
}

HDPath& HDPath::Append(uint32_t index, bool hardened) {
    m_path.emplace_back(index, hardened);
    return *this;
}

std::string HDPath::ToString() const {
    std::ostringstream ss;
    ss << "m";
    for (const auto& component : m_path) {
        ss << "/" << component.index;
        if (component.hardened) {
            ss << "'";
        }
    }
    return ss.str();
}

// ============================================================================
// HDMasterKey Implementation
// ============================================================================

bool HDMasterKey::Generate() {
    // Generate 32 bytes of random entropy
    std::array<uint8_t, MASTER_SEED_SIZE> entropy;
    crypto::GetStrongRandomBytes(crypto::MutableByteSpan{entropy.data(), entropy.size()});

    return SetSeed(std::span<const uint8_t>(entropy.data(), entropy.size()));
}

bool HDMasterKey::SetSeed(std::span<const uint8_t> seed) {
    if (seed.size() < 16 || seed.size() > 64) {
        return false;
    }

    // Store the seed (zero-pad if needed)
    std::memset(m_seed.data(), 0, MASTER_SEED_SIZE);
    std::memcpy(m_seed.data(), seed.data(), std::min(seed.size(), size_t(MASTER_SEED_SIZE)));

    // Derive master entropy and chain code using HMAC-SHA3-256
    // Key: "INTcoin HD seed"
    // Data: seed
    // Output: 64 bytes (32 bytes entropy + 32 bytes chain code)
    static const uint8_t hmac_key[] = "INTcoin HD seed";

    // First pass: derive master entropy
    crypto::SHA3_256 hasher1;
    hasher1.Init();
    hasher1.Update(crypto::ByteSpan{hmac_key, sizeof(hmac_key) - 1});
    hasher1.Update(seed);
    auto hash1 = hasher1.Finalize();
    std::memcpy(m_masterEntropy.data(), hash1.data(), MASTER_SEED_SIZE);

    // Second pass: derive chain code
    crypto::SHA3_256 hasher2;
    hasher2.Init();
    hasher2.Update(crypto::ByteSpan{hash1.data(), hash1.size()});
    hasher2.Update(crypto::ByteSpan{hmac_key, sizeof(hmac_key) - 1});
    auto hash2 = hasher2.Finalize();
    std::memcpy(m_chainCode.begin(), hash2.data(), 32);

    m_valid = true;
    return true;
}

bool HDMasterKey::DeriveChild(uint32_t index, const uint8_t* parentEntropy,
                               const uint256& parentChainCode,
                               uint8_t* childEntropy, uint256& childChainCode) const {
    // Derive child entropy and chain code
    // For hardened derivation: Hash(chain_code || 0x00 || parent_entropy || index)
    // For normal derivation: Hash(chain_code || 0x01 || parent_pubkey || index)
    //
    // Since Dilithium5 keys are large, we always use hardened-style derivation
    // with the parent entropy, not the public key.

    crypto::SHA3_256 hasher;
    hasher.Init();

    // Include chain code
    hasher.Update(crypto::ByteSpan{parentChainCode.begin(), 32});

    // Include derivation type marker
    uint8_t marker = IsHardened(index) ? 0x00 : 0x01;
    hasher.Update(crypto::ByteSpan{&marker, 1});

    // Include parent entropy (32 bytes, first 32 of the full entropy)
    hasher.Update(crypto::ByteSpan{parentEntropy, MASTER_SEED_SIZE});

    // Include index (big-endian)
    uint8_t indexBytes[4];
    indexBytes[0] = (index >> 24) & 0xFF;
    indexBytes[1] = (index >> 16) & 0xFF;
    indexBytes[2] = (index >> 8) & 0xFF;
    indexBytes[3] = index & 0xFF;
    hasher.Update(crypto::ByteSpan{indexBytes, 4});

    auto hash = hasher.Finalize();
    std::memcpy(childEntropy, hash.data(), MASTER_SEED_SIZE);

    // Derive child chain code
    crypto::SHA3_256 chainHasher;
    chainHasher.Init();
    chainHasher.Update(crypto::ByteSpan{hash.data(), hash.size()});
    chainHasher.Update(crypto::ByteSpan{parentChainCode.begin(), 32});
    auto chainHash = chainHasher.Finalize();
    std::memcpy(childChainCode.begin(), chainHash.data(), 32);

    return true;
}

bool HDMasterKey::DeriveKey(const HDPath& path, CKey& key) const {
    if (!m_valid) {
        return false;
    }

    // Start with master entropy and chain code
    crypto::SecureArray<MASTER_SEED_SIZE> currentEntropy;
    std::memcpy(currentEntropy.data(), m_masterEntropy.data(), MASTER_SEED_SIZE);
    uint256 currentChainCode = m_chainCode;

    // Derive through the path
    for (const auto& component : path.GetPath()) {
        crypto::SecureArray<MASTER_SEED_SIZE> childEntropy;
        uint256 childChainCode;

        if (!DeriveChild(component.GetIndex(), currentEntropy.data(), currentChainCode,
                         childEntropy.data(), childChainCode)) {
            return false;
        }

        std::memcpy(currentEntropy.data(), childEntropy.data(), MASTER_SEED_SIZE);
        currentChainCode = childChainCode;
    }

    // Use the final entropy to generate a Dilithium5 key pair deterministically
    // We use the entropy as a seed for deterministic key generation
    auto& sig = crypto::GetSignatureScheme();

    // Create deterministic seed by hashing entropy with a domain separator
    crypto::SHA3_256 seedHasher;
    seedHasher.Init();
    static const uint8_t domain[] = "INTcoin Dilithium5 Key Generation";
    seedHasher.Update(crypto::ByteSpan{domain, sizeof(domain) - 1});
    seedHasher.Update(crypto::ByteSpan{currentEntropy.data(), MASTER_SEED_SIZE});
    auto seedHash = seedHasher.Finalize();

    // Generate key pair deterministically from the seed
    crypto::SecretKeyBytes sk;
    crypto::PublicKeyBytes pk;

    auto err = sig.GenerateKeyPairFromSeed(
        crypto::ByteSpan{seedHash.data(), seedHash.size()},
        sk, pk
    );

    if (err != crypto::CryptoError::OK) {
        return false;
    }

    // Set the key with both secret and public key
    return key.Set(sk.data(), sk.size(), pk.data(), pk.size());
}

// ============================================================================
// Helper Functions
// ============================================================================

uint32_t GetKeyFingerprint(const CPubKey& pubkey) {
    if (!pubkey.IsValid()) {
        return 0;
    }

    uint160 id = pubkey.GetID();
    uint32_t fingerprint;
    std::memcpy(&fingerprint, id.begin(), 4);
    return fingerprint;
}

// BIP39 helper functions - delegate to bip39 namespace implementation

bool MnemonicToSeed(const std::string& words, const std::string& passphrase,
                    std::array<uint8_t, 64>& seed) {
    seed = bip39::MnemonicToSeed(words, passphrase);
    return true;
}

std::string EntropyToMnemonic(std::span<const uint8_t> entropy) {
    return bip39::EntropyToMnemonic(entropy);
}

bool ValidateMnemonic(const std::string& words) {
    return bip39::ValidateMnemonic(words);
}

// ============================================================================
// Extended Key Implementation
// ============================================================================

// Bech32 charset for extended key encoding
static constexpr char EXTKEY_CHARSET[] = "qpzry9x8gf2tvdw0s3jn54khce6mua7l";

// Helper: Encode bytes to Bech32-style string
// Format: hrp + "1" + data_chars + checksum_chars
static std::string EncodeBech32(const std::string& hrp, const std::vector<uint8_t>& data) {
    std::string result = hrp + "1";  // HRP followed by separator

    // Convert 8-bit bytes to 5-bit groups
    std::vector<uint8_t> converted;
    uint32_t accumulator = 0;
    int bits = 0;

    for (uint8_t byte : data) {
        accumulator = (accumulator << 8) | byte;
        bits += 8;
        while (bits >= 5) {
            bits -= 5;
            converted.push_back((accumulator >> bits) & 0x1f);
        }
    }
    if (bits > 0) {
        converted.push_back((accumulator << (5 - bits)) & 0x1f);
    }

    // Encode to characters
    for (uint8_t val : converted) {
        result += EXTKEY_CHARSET[val];
    }

    // Add simple checksum (SHA3-256 of data, first 6 characters)
    crypto::SHA3_256 hasher;
    hasher.Init();
    hasher.Update(crypto::ByteSpan{data.data(), data.size()});
    auto checksum = hasher.Finalize();

    for (int i = 0; i < 6; i++) {
        result += EXTKEY_CHARSET[checksum[i] & 0x1f];
    }

    return result;
}

// Helper: Decode Bech32-style string to bytes
static bool DecodeBech32(const std::string& str, std::string& hrp, std::vector<uint8_t>& data) {
    // Find separator (last '1' in string)
    size_t pos = str.rfind('1');
    if (pos == std::string::npos || pos == 0 || pos + 7 > str.size()) {
        return false;
    }

    hrp = str.substr(0, pos);
    std::string dataStr = str.substr(pos + 1);

    // Need at least 6 characters for checksum
    if (dataStr.size() < 6) {
        return false;
    }

    // Decode characters to 5-bit values
    std::vector<uint8_t> values;
    for (size_t i = 0; i < dataStr.size() - 6; i++) {
        const char* p = std::strchr(EXTKEY_CHARSET, dataStr[i]);
        if (!p) {
            return false;
        }
        values.push_back(static_cast<uint8_t>(p - EXTKEY_CHARSET));
    }

    // Convert 5-bit values to 8-bit bytes
    uint32_t accumulator = 0;
    int bits = 0;
    for (uint8_t val : values) {
        accumulator = (accumulator << 5) | val;
        bits += 5;
        while (bits >= 8) {
            bits -= 8;
            data.push_back((accumulator >> bits) & 0xff);
        }
    }

    // Verify checksum
    crypto::SHA3_256 hasher;
    hasher.Init();
    hasher.Update(crypto::ByteSpan{data.data(), data.size()});
    auto checksum = hasher.Finalize();

    for (int i = 0; i < 6; i++) {
        const char* p = std::strchr(EXTKEY_CHARSET, dataStr[dataStr.size() - 6 + i]);
        if (!p || (checksum[i] & 0x1f) != static_cast<uint8_t>(p - EXTKEY_CHARSET)) {
            return false;
        }
    }

    return true;
}

// ============================================================================
// CExtPubKey Implementation
// ============================================================================

std::vector<uint8_t> CExtPubKey::Serialize(bool mainnet) const {
    std::vector<uint8_t> data;
    data.reserve(SERIALIZED_SIZE);

    // Version (4 bytes, big-endian)
    uint32_t version = mainnet ? MAINNET_VERSION : TESTNET_VERSION;
    data.push_back((version >> 24) & 0xff);
    data.push_back((version >> 16) & 0xff);
    data.push_back((version >> 8) & 0xff);
    data.push_back(version & 0xff);

    // Depth (1 byte)
    data.push_back(nDepth);

    // Parent fingerprint (4 bytes)
    data.push_back((nFingerprint >> 24) & 0xff);
    data.push_back((nFingerprint >> 16) & 0xff);
    data.push_back((nFingerprint >> 8) & 0xff);
    data.push_back(nFingerprint & 0xff);

    // Child index (4 bytes)
    data.push_back((nChild >> 24) & 0xff);
    data.push_back((nChild >> 16) & 0xff);
    data.push_back((nChild >> 8) & 0xff);
    data.push_back(nChild & 0xff);

    // Chain code (32 bytes)
    data.insert(data.end(), chaincode.begin(), chaincode.end());

    // Public key (2592 bytes)
    if (pubkey.IsValid()) {
        data.insert(data.end(), pubkey.begin(), pubkey.end());
    } else {
        data.resize(data.size() + KEY_SIZE, 0);
    }

    return data;
}

bool CExtPubKey::Unserialize(std::span<const uint8_t> data, bool& isMainnet) {
    if (data.size() < SERIALIZED_SIZE) {
        return false;
    }

    // Version
    uint32_t version = (uint32_t(data[0]) << 24) | (uint32_t(data[1]) << 16) |
                       (uint32_t(data[2]) << 8) | uint32_t(data[3]);

    if (version == MAINNET_VERSION) {
        isMainnet = true;
    } else if (version == TESTNET_VERSION) {
        isMainnet = false;
    } else {
        return false;
    }

    // Depth
    nDepth = data[4];

    // Parent fingerprint
    nFingerprint = (uint32_t(data[5]) << 24) | (uint32_t(data[6]) << 16) |
                   (uint32_t(data[7]) << 8) | uint32_t(data[8]);

    // Child index
    nChild = (uint32_t(data[9]) << 24) | (uint32_t(data[10]) << 16) |
             (uint32_t(data[11]) << 8) | uint32_t(data[12]);

    // Chain code
    std::copy(data.begin() + 13, data.begin() + 13 + CHAINCODE_SIZE, chaincode.begin());

    // Public key
    pubkey = CPubKey(data.data() + 13 + CHAINCODE_SIZE, KEY_SIZE);

    return pubkey.IsValid();
}

std::string CExtPubKey::Encode(bool mainnet) const {
    auto data = Serialize(mainnet);
    return EncodeBech32(mainnet ? "ixpub" : "ixpub_test", data);
}

std::optional<CExtPubKey> CExtPubKey::Decode(const std::string& str) {
    std::string hrp;
    std::vector<uint8_t> data;

    if (!DecodeBech32(str, hrp, data)) {
        return std::nullopt;
    }

    if (hrp != "ixpub" && hrp != "ixpub_test") {
        return std::nullopt;
    }

    CExtPubKey result;
    [[maybe_unused]] bool isMainnetFromData;
    if (!result.Unserialize(data, isMainnetFromData)) {
        return std::nullopt;
    }

    return result;
}

bool CExtPubKey::Derive(CExtPubKey& out, uint32_t nChildIn) const {
    // Non-hardened derivation only for public keys
    if (IsHardened(nChildIn)) {
        return false;
    }

    // For Dilithium5, we use a simplified derivation:
    // childChainCode = SHA3(parentChainCode || parentPubKey || childIndex)
    // The child pubkey derivation requires the private key, so we can't
    // derive new public keys directly. This is a limitation of Dilithium.
    //
    // In practice, extended public keys in Dilithium-based systems are
    // used primarily for verification and address generation, not for
    // deriving new child public keys.

    // For now, return false - extended public key derivation not supported
    // without the corresponding private key.
    (void)out;
    return false;
}

bool CExtPubKey::operator==(const CExtPubKey& other) const {
    return nDepth == other.nDepth &&
           nFingerprint == other.nFingerprint &&
           nChild == other.nChild &&
           chaincode == other.chaincode &&
           pubkey == other.pubkey;
}

// ============================================================================
// CExtKey Implementation
// ============================================================================

// SECURITY FIX: Use SecureVector for serialization to ensure key material is zeroed
crypto::SecureVector CExtKey::SerializeSecure(bool mainnet) const {
    crypto::SecureVector data(SERIALIZED_SIZE);
    size_t offset = 0;

    // Version (4 bytes, big-endian)
    uint32_t version = mainnet ? MAINNET_VERSION : TESTNET_VERSION;
    data[offset++] = (version >> 24) & 0xff;
    data[offset++] = (version >> 16) & 0xff;
    data[offset++] = (version >> 8) & 0xff;
    data[offset++] = version & 0xff;

    // Depth (1 byte)
    data[offset++] = nDepth;

    // Parent fingerprint (4 bytes)
    data[offset++] = (nFingerprint >> 24) & 0xff;
    data[offset++] = (nFingerprint >> 16) & 0xff;
    data[offset++] = (nFingerprint >> 8) & 0xff;
    data[offset++] = nFingerprint & 0xff;

    // Child index (4 bytes)
    data[offset++] = (nChild >> 24) & 0xff;
    data[offset++] = (nChild >> 16) & 0xff;
    data[offset++] = (nChild >> 8) & 0xff;
    data[offset++] = nChild & 0xff;

    // Chain code (32 bytes)
    std::memcpy(data.data() + offset, chaincode.data(), CHAINCODE_SIZE);
    offset += CHAINCODE_SIZE;

    // Private key (4896 bytes)
    if (key.IsValid()) {
        std::memcpy(data.data() + offset, key.begin(), KEY_SIZE);
    }
    offset += KEY_SIZE;

    // Public key (2592 bytes) - needed because Dilithium can't derive pubkey
    std::memcpy(data.data() + offset, pubkeyData.data(), crypto::DILITHIUM5_PUBKEY_SIZE);

    return data;
}

std::vector<uint8_t> CExtKey::Serialize(bool mainnet) const {
    // Use secure serialization and copy to regular vector
    // Note: Caller should handle the returned data securely
    crypto::SecureVector secure = SerializeSecure(mainnet);
    return std::vector<uint8_t>(secure.begin(), secure.end());
}

bool CExtKey::Unserialize(std::span<const uint8_t> data, bool& isMainnet) {
    if (data.size() < SERIALIZED_SIZE) {
        return false;
    }

    // SECURITY FIX: Copy data to SecureVector for safe handling
    crypto::SecureVector secureData(data.begin(), data.end());

    // Version
    uint32_t version = (uint32_t(secureData[0]) << 24) | (uint32_t(secureData[1]) << 16) |
                       (uint32_t(secureData[2]) << 8) | uint32_t(secureData[3]);

    if (version == MAINNET_VERSION) {
        isMainnet = true;
    } else if (version == TESTNET_VERSION) {
        isMainnet = false;
    } else {
        return false;
    }

    // Depth
    nDepth = secureData[4];

    // Parent fingerprint
    nFingerprint = (uint32_t(secureData[5]) << 24) | (uint32_t(secureData[6]) << 16) |
                   (uint32_t(secureData[7]) << 8) | uint32_t(secureData[8]);

    // Child index
    nChild = (uint32_t(secureData[9]) << 24) | (uint32_t(secureData[10]) << 16) |
             (uint32_t(secureData[11]) << 8) | uint32_t(secureData[12]);

    // Chain code
    std::copy(secureData.begin() + 13, secureData.begin() + 13 + CHAINCODE_SIZE, chaincode.begin());

    // Private key
    size_t keyOffset = 13 + CHAINCODE_SIZE;
    size_t pubOffset = keyOffset + KEY_SIZE;

    // Copy pubkey data
    std::copy(secureData.begin() + pubOffset, secureData.begin() + pubOffset + crypto::DILITHIUM5_PUBKEY_SIZE, pubkeyData.begin());

    // Set key with both sk and pk
    // secureData will be zeroed when it goes out of scope
    return key.Set(secureData.data() + keyOffset, KEY_SIZE, pubkeyData.data(), crypto::DILITHIUM5_PUBKEY_SIZE);
}

std::string CExtKey::Encode(bool mainnet) const {
    auto data = Serialize(mainnet);
    return EncodeBech32(mainnet ? "ixprv" : "ixprv_test", data);
}

std::optional<CExtKey> CExtKey::Decode(const std::string& str) {
    std::string hrp;
    std::vector<uint8_t> data;

    if (!DecodeBech32(str, hrp, data)) {
        return std::nullopt;
    }

    if (hrp != "ixprv" && hrp != "ixprv_test") {
        return std::nullopt;
    }

    CExtKey result;
    [[maybe_unused]] bool isMainnetFromData;
    if (!result.Unserialize(data, isMainnetFromData)) {
        return std::nullopt;
    }

    return result;
}

CExtPubKey CExtKey::Neuter() const {
    CExtPubKey result;
    result.nDepth = nDepth;
    result.nFingerprint = nFingerprint;
    result.nChild = nChild;
    result.chaincode = chaincode;
    result.pubkey = CPubKey(pubkeyData.data(), pubkeyData.size());
    return result;
}

bool CExtKey::Derive(CExtKey& out, uint32_t nChildIn) const {
    if (!key.IsValid()) {
        return false;
    }

    // Derive child chain code
    crypto::SHA3_256 hasher;
    hasher.Init();
    hasher.Update(crypto::ByteSpan{chaincode.data(), chaincode.size()});

    if (IsHardened(nChildIn)) {
        // Hardened derivation: use private key
        hasher.Update(crypto::ByteSpan{key.data(), key.size()});
    } else {
        // Normal derivation: use public key
        hasher.Update(crypto::ByteSpan{pubkeyData.data(), pubkeyData.size()});
    }

    uint8_t indexBytes[4];
    indexBytes[0] = (nChildIn >> 24) & 0xFF;
    indexBytes[1] = (nChildIn >> 16) & 0xFF;
    indexBytes[2] = (nChildIn >> 8) & 0xFF;
    indexBytes[3] = nChildIn & 0xFF;
    hasher.Update(crypto::ByteSpan{indexBytes, 4});

    auto derivedHash = hasher.Finalize();

    // Use hash as entropy for new key generation
    out.nDepth = nDepth + 1;
    out.nFingerprint = GetKeyFingerprint(CPubKey(pubkeyData.data(), pubkeyData.size()));
    out.nChild = nChildIn;

    // Derive child chain code
    crypto::SHA3_256 chainHasher;
    chainHasher.Init();
    chainHasher.Update(crypto::ByteSpan{derivedHash.data(), derivedHash.size()});
    chainHasher.Update(crypto::ByteSpan{chaincode.data(), chaincode.size()});
    auto childChain = chainHasher.Finalize();
    std::copy(childChain.begin(), childChain.end(), out.chaincode.begin());

    // Generate child key deterministically using the derived hash as seed
    auto& sig = crypto::GetSignatureScheme();
    crypto::SecretKeyBytes sk;
    crypto::PublicKeyBytes pk;

    auto err = sig.GenerateKeyPairFromSeed(
        crypto::ByteSpan{derivedHash.data(), derivedHash.size()},
        sk, pk
    );

    if (err != crypto::CryptoError::OK) {
        return false;
    }

    out.key.Set(sk.data(), sk.size(), pk.data(), pk.size());
    std::copy(pk.begin(), pk.end(), out.pubkeyData.begin());

    return true;
}

bool CExtKey::SetMaster(std::span<const uint8_t> seed) {
    if (seed.size() < 16 || seed.size() > 64) {
        return false;
    }

    nDepth = 0;
    nFingerprint = 0;
    nChild = 0;

    // Derive master entropy and chain code using HMAC-style construction
    static const uint8_t hmac_key[] = "INTcoin HD seed";

    crypto::SHA3_256 hasher;
    hasher.Init();
    hasher.Update(crypto::ByteSpan{hmac_key, sizeof(hmac_key) - 1});
    hasher.Update(seed);
    auto masterEntropy = hasher.Finalize();

    hasher.Init();
    hasher.Update(crypto::ByteSpan{masterEntropy.data(), masterEntropy.size()});
    hasher.Update(crypto::ByteSpan{hmac_key, sizeof(hmac_key) - 1});
    auto chainHash = hasher.Finalize();
    std::copy(chainHash.begin(), chainHash.end(), chaincode.begin());

    // Generate master key deterministically from the seed
    auto& sig = crypto::GetSignatureScheme();
    crypto::SecretKeyBytes sk;
    crypto::PublicKeyBytes pk;

    auto err = sig.GenerateKeyPairFromSeed(
        crypto::ByteSpan{masterEntropy.data(), masterEntropy.size()},
        sk, pk
    );

    if (err != crypto::CryptoError::OK) {
        return false;
    }

    key.Set(sk.data(), sk.size(), pk.data(), pk.size());
    std::copy(pk.begin(), pk.end(), pubkeyData.begin());

    return true;
}

// ============================================================================
// Convenience Functions
// ============================================================================

std::string EncodeExtPubKey(const CExtPubKey& key, bool mainnet) {
    return key.Encode(mainnet);
}

std::string EncodeExtKey(const CExtKey& key, bool mainnet) {
    return key.Encode(mainnet);
}

std::optional<CExtPubKey> DecodeExtPubKey(const std::string& str) {
    return CExtPubKey::Decode(str);
}

std::optional<CExtKey> DecodeExtKey(const std::string& str) {
    return CExtKey::Decode(str);
}

} // namespace wallet
