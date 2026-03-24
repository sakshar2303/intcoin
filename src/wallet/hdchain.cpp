// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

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
// HDPathComponent Implementation
// ============================================================================

std::string HDPathComponent::ToString() const {
    std::string result = std::to_string(index);
    if (hardened) {
        result += "'";
    }
    return result;
}

std::optional<HDPathComponent> HDPathComponent::Parse(const std::string& str) {
    if (str.empty()) {
        return std::nullopt;
    }

    std::string numStr = str;
    bool hardened = false;

    if (numStr.back() == '\'' || numStr.back() == 'h' || numStr.back() == 'H') {
        hardened = true;
        numStr.pop_back();
    }

    if (numStr.empty()) {
        return std::nullopt;
    }

    uint32_t index;
    auto [ptr, ec] = std::from_chars(numStr.data(), numStr.data() + numStr.size(), index);
    if (ec != std::errc{} || ptr != numStr.data() + numStr.size()) {
        return std::nullopt;
    }

    return HDPathComponent{index, hardened};
}

// ============================================================================
// HDPath Implementation
// ============================================================================

std::optional<HDPath> HDPath::Parse(const std::string& pathStr) {
    HDPath result;

    if (pathStr.empty()) {
        return result;  // Empty path is valid (master)
    }

    std::istringstream ss(pathStr);
    std::string token;

    // First token should be 'm' (master)
    if (!std::getline(ss, token, '/') || token != "m") {
        return std::nullopt;
    }

    // Parse remaining components
    while (std::getline(ss, token, '/')) {
        if (token.empty()) continue;

        auto component = HDPathComponent::Parse(token);
        if (!component) {
            return std::nullopt;
        }

        result.Push(*component);
    }

    return result;
}

HDPath HDPath::BIP44(uint32_t account, uint32_t change, uint32_t index) {
    HDPath path;
    path.Push(BIP44_PURPOSE, true);     // 44'
    path.Push(COIN_TYPE, true);         // 2210'
    path.Push(account, true);           // account'
    path.Push(change, false);           // change (not hardened)
    path.Push(index, false);            // index (not hardened)
    return path;
}

HDPath HDPath::BIP48Multisig(uint32_t account, uint32_t scriptType, uint32_t change, uint32_t index) {
    HDPath path;
    path.Push(48, true);                // 48'
    path.Push(COIN_TYPE, true);         // 2210'
    path.Push(account, true);           // account'
    path.Push(scriptType, true);        // scriptType'
    path.Push(change, false);           // change
    path.Push(index, false);            // index
    return path;
}

void HDPath::Push(uint32_t index, bool hardened) {
    m_components.emplace_back(index, hardened);
}

void HDPath::Push(const HDPathComponent& component) {
    m_components.push_back(component);
}

HDPath HDPath::Parent() const {
    HDPath result;
    if (m_components.size() > 0) {
        result.m_components.assign(m_components.begin(), m_components.end() - 1);
    }
    return result;
}

HDPath HDPath::Child(uint32_t index, bool hardened) const {
    HDPath result = *this;
    result.Push(index, hardened);
    return result;
}

HDPath& HDPath::Append(uint32_t index, bool hardened) {
    Push(index, hardened);
    return *this;
}

std::string HDPath::ToString() const {
    std::ostringstream ss;
    ss << "m";
    for (const auto& component : m_components) {
        ss << "/" << component.ToString();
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
    if (seed.size() < SEED_MIN_LENGTH || seed.size() > SEED_MAX_LENGTH) {
        return false;
    }

    // Store the seed (zero-pad if needed)
    std::memset(m_seed.data(), 0, MASTER_SEED_SIZE);
    std::memcpy(m_seed.data(), seed.data(), std::min(seed.size(), size_t(MASTER_SEED_SIZE)));

    // Derive master entropy and chain code using SHAKE256
    // Domain separator: "INTcoin HD seed"
    // Output: 64 bytes (32 bytes entropy + 32 bytes chain code)
    static const uint8_t domain_separator[] = "INTcoin HD seed";

    // First pass: derive master entropy
    crypto::SHA3_256 hasher1;
    hasher1.Init();
    hasher1.Update(crypto::ByteSpan{domain_separator, sizeof(domain_separator) - 1});
    hasher1.Update(seed);
    auto hash1 = hasher1.Finalize();
    std::memcpy(m_masterEntropy.data(), hash1.data(), MASTER_SEED_SIZE);

    // Second pass: derive chain code
    crypto::SHA3_256 hasher2;
    hasher2.Init();
    hasher2.Update(crypto::ByteSpan{hash1.data(), hash1.size()});
    hasher2.Update(crypto::ByteSpan{domain_separator, sizeof(domain_separator) - 1});
    auto hash2 = hasher2.Finalize();
    std::memcpy(m_chainCode.begin(), hash2.data(), CHAINCODE_LENGTH);

    m_valid = true;
    return true;
}

bool HDMasterKey::DeriveChild(uint32_t index, const uint8_t* parentEntropy,
                               const uint256& parentChainCode,
                               uint8_t* childEntropy, uint256& childChainCode) const {
    // Derive child entropy and chain code using SHA3-256
    // For hardened derivation: Hash(chain_code || 0x00 || parent_entropy || index)
    // For normal derivation: Hash(chain_code || 0x01 || parent_pubkey || index)
    //
    // Since Dilithium5 keys are large, we always use hardened-style derivation
    // with the parent entropy, not the public key.

    crypto::SHA3_256 hasher;
    hasher.Init();

    // Include chain code
    hasher.Update(crypto::ByteSpan{parentChainCode.begin(), CHAINCODE_LENGTH});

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
    chainHasher.Update(crypto::ByteSpan{parentChainCode.begin(), CHAINCODE_LENGTH});
    auto chainHash = chainHasher.Finalize();
    std::memcpy(childChainCode.begin(), chainHash.data(), CHAINCODE_LENGTH);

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
    for (const auto& component : path.Components()) {
        crypto::SecureArray<MASTER_SEED_SIZE> childEntropy;
        uint256 childChainCode;

        if (!DeriveChild(component.ToIndex(), currentEntropy.data(), currentChainCode,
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

std::array<uint8_t, 4> CalculateFingerprint(const CPubKey& pubKey) {
    std::array<uint8_t, 4> fingerprint{};
    if (!pubKey.IsValid()) {
        return fingerprint;
    }

    uint160 id = pubKey.GetID();
    std::memcpy(fingerprint.data(), id.begin(), 4);
    return fingerprint;
}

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
// Bech32 Encoding/Decoding for Extended Keys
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

    // Use new interface if available, fall back to legacy
    uint8_t depth = m_depth != 0 ? m_depth : nDepth;
    data.push_back(depth);

    // Parent fingerprint (4 bytes)
    if (m_fingerprint[0] != 0 || m_fingerprint[1] != 0 ||
        m_fingerprint[2] != 0 || m_fingerprint[3] != 0) {
        data.insert(data.end(), m_fingerprint.begin(), m_fingerprint.end());
    } else {
        data.push_back((nFingerprint >> 24) & 0xff);
        data.push_back((nFingerprint >> 16) & 0xff);
        data.push_back((nFingerprint >> 8) & 0xff);
        data.push_back(nFingerprint & 0xff);
    }

    // Child index (4 bytes)
    uint32_t childIdx = m_childNum != 0 ? m_childNum : nChild;
    data.push_back((childIdx >> 24) & 0xff);
    data.push_back((childIdx >> 16) & 0xff);
    data.push_back((childIdx >> 8) & 0xff);
    data.push_back(childIdx & 0xff);

    // Chain code (32 bytes)
    bool useNewChaincode = false;
    for (size_t i = 0; i < CHAINCODE_LENGTH; i++) {
        if (m_chainCode[i] != 0) {
            useNewChaincode = true;
            break;
        }
    }
    if (useNewChaincode) {
        data.insert(data.end(), m_chainCode.begin(), m_chainCode.end());
    } else {
        data.insert(data.end(), chaincode.begin(), chaincode.end());
    }

    // Public key (2592 bytes)
    const CPubKey& pk = m_pubKey.IsValid() ? m_pubKey : pubkey;
    if (pk.IsValid()) {
        data.insert(data.end(), pk.begin(), pk.end());
    } else {
        data.resize(data.size() + KEY_SIZE, 0);
    }

    return data;
}

bool CExtPubKey::Deserialize(const std::vector<uint8_t>& data) {
    bool isMainnet;
    return Unserialize(std::span<const uint8_t>(data.data(), data.size()), isMainnet);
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
    m_depth = data[4];
    nDepth = m_depth;

    // Parent fingerprint
    m_fingerprint[0] = data[5];
    m_fingerprint[1] = data[6];
    m_fingerprint[2] = data[7];
    m_fingerprint[3] = data[8];
    nFingerprint = (uint32_t(data[5]) << 24) | (uint32_t(data[6]) << 16) |
                   (uint32_t(data[7]) << 8) | uint32_t(data[8]);

    // Child index
    m_childNum = (uint32_t(data[9]) << 24) | (uint32_t(data[10]) << 16) |
                 (uint32_t(data[11]) << 8) | uint32_t(data[12]);
    nChild = m_childNum;

    // Chain code
    std::copy(data.begin() + 13, data.begin() + 13 + CHAINCODE_LENGTH, m_chainCode.begin());
    std::copy(data.begin() + 13, data.begin() + 13 + CHAINCODE_LENGTH, chaincode.begin());

    // Public key
    m_pubKey = CPubKey(data.data() + 13 + CHAINCODE_LENGTH, KEY_SIZE);
    pubkey = m_pubKey;

    return m_pubKey.IsValid();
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

    // For Dilithium5, we cannot derive child public keys from parent public key.
    // This is a fundamental limitation - all derivation must use private key.
    //
    // In practice, extended public keys in Dilithium-based systems are
    // used primarily for verification and address generation, not for
    // deriving new child public keys.

    (void)out;
    return false;
}

bool CExtPubKey::operator==(const CExtPubKey& other) const {
    return m_depth == other.m_depth &&
           m_fingerprint == other.m_fingerprint &&
           m_childNum == other.m_childNum &&
           m_chainCode == other.m_chainCode &&
           m_pubKey == other.m_pubKey;
}

// ============================================================================
// CExtKey Implementation
// ============================================================================

crypto::SecureVector CExtKey::SerializeSecure(bool mainnet) const {
    crypto::SecureVector data(SERIALIZED_SIZE);
    size_t offset = 0;

    // Version (4 bytes, big-endian)
    uint32_t version = mainnet ? MAINNET_VERSION : TESTNET_VERSION;
    data[offset++] = (version >> 24) & 0xff;
    data[offset++] = (version >> 16) & 0xff;
    data[offset++] = (version >> 8) & 0xff;
    data[offset++] = version & 0xff;

    // Use new interface if available, fall back to legacy
    uint8_t depth = m_depth != 0 ? m_depth : nDepth;
    data[offset++] = depth;

    // Parent fingerprint (4 bytes)
    if (m_fingerprint[0] != 0 || m_fingerprint[1] != 0 ||
        m_fingerprint[2] != 0 || m_fingerprint[3] != 0) {
        std::memcpy(data.data() + offset, m_fingerprint.data(), 4);
    } else {
        data[offset] = (nFingerprint >> 24) & 0xff;
        data[offset + 1] = (nFingerprint >> 16) & 0xff;
        data[offset + 2] = (nFingerprint >> 8) & 0xff;
        data[offset + 3] = nFingerprint & 0xff;
    }
    offset += 4;

    // Child index (4 bytes)
    uint32_t childIdx = m_childNum != 0 ? m_childNum : nChild;
    data[offset++] = (childIdx >> 24) & 0xff;
    data[offset++] = (childIdx >> 16) & 0xff;
    data[offset++] = (childIdx >> 8) & 0xff;
    data[offset++] = childIdx & 0xff;

    // Chain code (32 bytes)
    bool useNewChaincode = false;
    for (size_t i = 0; i < CHAINCODE_LENGTH; i++) {
        if (m_chainCode[i] != 0) {
            useNewChaincode = true;
            break;
        }
    }
    if (useNewChaincode) {
        std::memcpy(data.data() + offset, m_chainCode.data(), CHAINCODE_LENGTH);
    } else {
        std::memcpy(data.data() + offset, chaincode.data(), CHAINCODE_LENGTH);
    }
    offset += CHAINCODE_LENGTH;

    // Private key (4896 bytes)
    const CKey& k = m_key.IsValid() ? m_key : key;
    if (k.IsValid()) {
        std::memcpy(data.data() + offset, k.begin(), KEY_SIZE);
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

bool CExtKey::Deserialize(const std::vector<uint8_t>& data) {
    bool isMainnet;
    return Unserialize(std::span<const uint8_t>(data.data(), data.size()), isMainnet);
}

bool CExtKey::Unserialize(std::span<const uint8_t> data, bool& isMainnet) {
    if (data.size() < SERIALIZED_SIZE) {
        return false;
    }

    // Copy data to SecureVector for safe handling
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
    m_depth = secureData[4];
    nDepth = m_depth;

    // Parent fingerprint
    m_fingerprint[0] = secureData[5];
    m_fingerprint[1] = secureData[6];
    m_fingerprint[2] = secureData[7];
    m_fingerprint[3] = secureData[8];
    nFingerprint = (uint32_t(secureData[5]) << 24) | (uint32_t(secureData[6]) << 16) |
                   (uint32_t(secureData[7]) << 8) | uint32_t(secureData[8]);

    // Child index
    m_childNum = (uint32_t(secureData[9]) << 24) | (uint32_t(secureData[10]) << 16) |
                 (uint32_t(secureData[11]) << 8) | uint32_t(secureData[12]);
    nChild = m_childNum;

    // Chain code
    std::copy(secureData.begin() + 13, secureData.begin() + 13 + CHAINCODE_LENGTH, m_chainCode.begin());
    std::copy(secureData.begin() + 13, secureData.begin() + 13 + CHAINCODE_LENGTH, chaincode.begin());

    // Private key
    size_t keyOffset = 13 + CHAINCODE_LENGTH;
    size_t pubOffset = keyOffset + KEY_SIZE;

    // Copy pubkey data
    std::copy(secureData.begin() + pubOffset, secureData.begin() + pubOffset + crypto::DILITHIUM5_PUBKEY_SIZE, pubkeyData.begin());

    // Set both legacy and new key interfaces
    bool result = key.Set(secureData.data() + keyOffset, KEY_SIZE, pubkeyData.data(), crypto::DILITHIUM5_PUBKEY_SIZE);
    if (result) {
        // Also set m_key via move since CKey is non-copyable
        m_key.Set(secureData.data() + keyOffset, KEY_SIZE, pubkeyData.data(), crypto::DILITHIUM5_PUBKEY_SIZE);
    }
    return result;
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

CExtPubKey CExtKey::GetExtPubKey() const {
    CExtPubKey result;

    // Set new interface members
    result.m_depth = m_depth != 0 ? m_depth : nDepth;
    result.m_fingerprint = m_fingerprint;
    result.m_childNum = m_childNum != 0 ? m_childNum : nChild;
    result.m_chainCode = m_chainCode;

    // Also set legacy members
    result.nDepth = result.m_depth;
    result.nFingerprint = nFingerprint;
    result.nChild = result.m_childNum;
    result.chaincode = chaincode;

    // Set pubkey
    result.m_pubKey = CPubKey(pubkeyData.data(), pubkeyData.size());
    result.pubkey = result.m_pubKey;

    return result;
}

bool CExtKey::Derive(CExtKey& out, uint32_t nChildIn) const {
    const CKey& k = m_key.IsValid() ? m_key : key;
    if (!k.IsValid()) {
        return false;
    }

    // Derive child chain code using SHA3-256
    crypto::SHA3_256 hasher;
    hasher.Init();

    // Use appropriate chaincode
    bool useNewChaincode = false;
    for (size_t i = 0; i < CHAINCODE_LENGTH; i++) {
        if (m_chainCode[i] != 0) {
            useNewChaincode = true;
            break;
        }
    }
    const auto& cc = useNewChaincode ? m_chainCode : chaincode;
    hasher.Update(crypto::ByteSpan{cc.data(), cc.size()});

    if (IsHardened(nChildIn)) {
        // Hardened derivation: use private key
        hasher.Update(crypto::ByteSpan{k.data(), k.size()});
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

    // Set depth and fingerprint
    uint8_t currentDepth = m_depth != 0 ? m_depth : nDepth;
    out.m_depth = currentDepth + 1;
    out.nDepth = out.m_depth;

    auto fp = CalculateFingerprint(CPubKey(pubkeyData.data(), pubkeyData.size()));
    out.m_fingerprint = fp;
    out.nFingerprint = GetKeyFingerprint(CPubKey(pubkeyData.data(), pubkeyData.size()));

    out.m_childNum = nChildIn;
    out.nChild = nChildIn;

    // Derive child chain code
    crypto::SHA3_256 chainHasher;
    chainHasher.Init();
    chainHasher.Update(crypto::ByteSpan{derivedHash.data(), derivedHash.size()});
    chainHasher.Update(crypto::ByteSpan{cc.data(), cc.size()});
    auto childChain = chainHasher.Finalize();
    std::copy(childChain.begin(), childChain.end(), out.m_chainCode.begin());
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
    out.m_key.Set(sk.data(), sk.size(), pk.data(), pk.size());
    std::copy(pk.begin(), pk.end(), out.pubkeyData.begin());

    return true;
}

bool CExtKey::DerivePath(CExtKey& out, const HDPath& path) const {
    if (path.IsEmpty()) {
        // Copy manually since CExtKey contains non-copyable CKey
        out.m_depth = m_depth;
        out.nDepth = nDepth;
        out.m_fingerprint = m_fingerprint;
        out.nFingerprint = nFingerprint;
        out.m_childNum = m_childNum;
        out.nChild = nChild;
        out.m_chainCode = m_chainCode;
        out.chaincode = chaincode;
        out.pubkeyData = pubkeyData;
        // Copy key data manually
        const CKey& srcKey = m_key.IsValid() ? m_key : key;
        out.key.Set(srcKey.begin(), srcKey.size(), pubkeyData.data(), pubkeyData.size());
        out.m_key.Set(srcKey.begin(), srcKey.size(), pubkeyData.data(), pubkeyData.size());
        return true;
    }

    // Start deriving from this key
    const auto& components = path.Components();

    // First derivation from this
    CExtKey child;
    if (!Derive(child, components[0].ToIndex())) {
        return false;
    }

    // Continue derivation for remaining path components
    for (size_t i = 1; i < components.size(); ++i) {
        CExtKey nextChild;
        if (!child.Derive(nextChild, components[i].ToIndex())) {
            return false;
        }
        child = std::move(nextChild);
    }

    out = std::move(child);
    return true;
}

bool CExtKey::SetMaster(const std::vector<uint8_t>& seed) {
    return SetMaster(std::span<const uint8_t>(seed.data(), seed.size()));
}

bool CExtKey::SetMaster(std::span<const uint8_t> seed) {
    if (seed.size() < SEED_MIN_LENGTH || seed.size() > SEED_MAX_LENGTH) {
        return false;
    }

    // Reset to master state
    m_depth = 0;
    nDepth = 0;
    m_fingerprint = {};
    nFingerprint = 0;
    m_childNum = 0;
    nChild = 0;

    // Derive master entropy and chain code using SHAKE256-style construction
    static const uint8_t domain_separator[] = "INTcoin HD seed";

    crypto::SHA3_256 hasher;
    hasher.Init();
    hasher.Update(crypto::ByteSpan{domain_separator, sizeof(domain_separator) - 1});
    hasher.Update(seed);
    auto masterEntropy = hasher.Finalize();

    hasher.Init();
    hasher.Update(crypto::ByteSpan{masterEntropy.data(), masterEntropy.size()});
    hasher.Update(crypto::ByteSpan{domain_separator, sizeof(domain_separator) - 1});
    auto chainHash = hasher.Finalize();
    std::copy(chainHash.begin(), chainHash.end(), m_chainCode.begin());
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
    m_key.Set(sk.data(), sk.size(), pk.data(), pk.size());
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
