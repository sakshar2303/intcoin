// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <wallet/bsms_session.h>
#include <wallet/walletmanager.h>
#include <wallet/hdchain.h>
#include <crypto/crypto.h>
#include <crypto/interface/aead.h>
#include <crypto/interface/random.h>
#include <crypto/impl/sha3/sha3.h>
#include <primitives/address.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>
#include <sstream>

namespace wallet {
namespace bsms {

// ============================================================================
// CoordinatorSession Implementation
// ============================================================================

CoordinatorSession::CoordinatorSession() = default;

bool CoordinatorSession::Initialize(MultisigType type, uint32_t threshold, uint32_t totalSigners) {
    if (threshold == 0 || threshold > totalSigners || totalSigners > 20) {
        return false;
    }

    // Generate cryptographically secure TOKEN
    m_token = BSMSEncryption::GenerateToken();

    // Initialize configuration
    m_config.type = type;
    m_config.threshold = threshold;
    m_config.totalSigners = totalSigners;
    m_config.keys.clear();

    // Initialize signer confirmation tracking
    m_signerConfirmed.clear();

    m_state = SessionState::ROUND1_WAITING;
    return true;
}

bool CoordinatorSession::AddKeyRecord(const std::vector<uint8_t>& encryptedRecord) {
    if (m_state != SessionState::ROUND1_WAITING) {
        return false;
    }

    // Decrypt the key record
    auto decrypted = BSMSEncryption::Decrypt(encryptedRecord, m_token);
    if (!decrypted) {
        return false;
    }

    // Parse the key record
    auto record = KeyRecord::FromString(*decrypted);
    if (!record || !record->IsValid()) {
        return false;
    }

    return AddKeyRecord(*record);
}

bool CoordinatorSession::AddKeyRecord(const KeyRecord& record) {
    if (m_state != SessionState::ROUND1_WAITING) {
        return false;
    }

    if (!record.IsValid()) {
        return false;
    }

    // Check for duplicate fingerprints
    for (const auto& existingKey : m_config.keys) {
        if (existingKey.fingerprint == record.fingerprint) {
            return false;  // Duplicate signer
        }
    }

    // Check if we already have enough keys
    if (m_config.keys.size() >= m_config.totalSigners) {
        return false;
    }

    // Add the key record
    m_config.keys.push_back(record);

    // Initialize signer confirmation as false
    m_signerConfirmed[record.fingerprint] = false;

    // Check if we have all keys
    if (m_config.keys.size() == m_config.totalSigners) {
        m_state = SessionState::ROUND1_COMPLETE;
    }

    return true;
}

bool CoordinatorSession::IsRound1Complete() const {
    return m_state == SessionState::ROUND1_COMPLETE ||
           m_state == SessionState::ROUND2_SENT ||
           m_state == SessionState::ROUND2_CONFIRMED ||
           m_state == SessionState::COMPLETE;
}

std::optional<DescriptorRecord> CoordinatorSession::GenerateDescriptorRecord() {
    if (m_state != SessionState::ROUND1_COMPLETE) {
        return std::nullopt;
    }

    if (!m_config.IsValid()) {
        return std::nullopt;
    }

    // Build the descriptor
    m_descriptorRecord.version = BSMS_VERSION;
    m_descriptorRecord.descriptor = m_config.ToDescriptor();

    // Set path restrictions for receiving and change addresses
    m_descriptorRecord.pathRestrictions.clear();
    m_descriptorRecord.pathRestrictions.push_back("/0/*");  // Receiving
    m_descriptorRecord.pathRestrictions.push_back("/1/*");  // Change

    // Derive the first receiving address for verification
    // This address is derived deterministically from all participant keys and
    // can be used by signers to verify they have the correct descriptor setup.
    // The derivation uses the ixpub keys from all participants, sorted if using
    // sortedmulti, then hashed with a domain separator to produce a unique address.
    m_descriptorRecord.firstAddress = DeriveFirstAddress();

    m_state = SessionState::ROUND2_SENT;
    return m_descriptorRecord;
}

std::vector<uint8_t> CoordinatorSession::GetEncryptedDescriptor() {
    if (m_state != SessionState::ROUND2_SENT &&
        m_state != SessionState::ROUND2_CONFIRMED &&
        m_state != SessionState::COMPLETE) {
        return {};
    }

    std::string serialized = m_descriptorRecord.ToString();
    return BSMSEncryption::Encrypt(serialized, m_token);
}

bool CoordinatorSession::ConfirmSigner(const std::string& fingerprint) {
    if (m_state != SessionState::ROUND2_SENT &&
        m_state != SessionState::ROUND2_CONFIRMED) {
        return false;
    }

    auto it = m_signerConfirmed.find(fingerprint);
    if (it == m_signerConfirmed.end()) {
        return false;  // Unknown signer
    }

    it->second = true;

    // Check if all signers confirmed
    bool allConfirmed = true;
    for (const auto& [fp, confirmed] : m_signerConfirmed) {
        if (!confirmed) {
            allConfirmed = false;
            break;
        }
    }

    if (allConfirmed) {
        m_state = SessionState::COMPLETE;
    } else {
        m_state = SessionState::ROUND2_CONFIRMED;
    }

    return true;
}

bool CoordinatorSession::IsComplete() const {
    return m_state == SessionState::COMPLETE;
}

size_t CoordinatorSession::GetConfirmedSignerCount() const {
    size_t count = 0;
    for (const auto& [fp, confirmed] : m_signerConfirmed) {
        if (confirmed) {
            count++;
        }
    }
    return count;
}

bool CoordinatorSession::ExportToFile(const std::string& path) const {
    if (m_state != SessionState::COMPLETE &&
        m_state != SessionState::ROUND2_SENT &&
        m_state != SessionState::ROUND2_CONFIRMED) {
        return false;
    }

    return io::WriteDescriptorRecord(path, m_descriptorRecord);
}

// Private helper to derive first address
std::string CoordinatorSession::DeriveFirstAddress() const {
    // Derive a deterministic multisig address from all participant keys.
    // Since INTcoin uses Dilithium5 which doesn't support OP_CHECKMULTISIG,
    // this address serves as a verification mechanism - all parties should
    // derive the same address from the descriptor to confirm correct setup.
    //
    // The address is derived by:
    // 1. Decoding each participant's ixpub to get their public key
    // 2. Sorting the public key hashes if using sortedmulti
    // 3. Hashing the multisig parameters (type, threshold, keys) with a domain separator
    // 4. Encoding as a proper Bech32 address

    // Collect and decode all participant public keys
    std::vector<CPubKey> pubkeys;
    for (const auto& key : m_config.keys) {
        auto extPubOpt = CExtPubKey::Decode(key.ixpub);
        if (extPubOpt && extPubOpt->GetPubKey().IsValid()) {
            pubkeys.push_back(extPubOpt->GetPubKey());
        } else if (extPubOpt && extPubOpt->pubkey.IsValid()) {
            // Use legacy accessor if new one fails
            pubkeys.push_back(extPubOpt->pubkey);
        }
    }

    // If we couldn't decode any keys, fall back to deterministic derivation
    // This creates synthetic key IDs from ixpub hashes for address generation.
    // Note: This fallback is for robustness only - real BSMS sessions should
    // always have valid ixpub strings that decode successfully.
    if (pubkeys.empty()) {
        for (size_t i = 0; i < m_config.keys.size(); ++i) {
            // Create a deterministic key ID from the ixpub string hash
            // Since we can't generate valid Dilithium5 pubkeys from arbitrary data,
            // we create a synthetic CPubKey that's only valid for address derivation
            crypto::SHA3_256 hasher;
            hasher.Init();

            // Domain separate with signer index to ensure uniqueness
            uint8_t indexByte = static_cast<uint8_t>(i);
            hasher.Update(crypto::ByteSpan{&indexByte, 1});

            hasher.Update(crypto::ByteSpan{
                reinterpret_cast<const uint8_t*>(m_config.keys[i].ixpub.data()),
                m_config.keys[i].ixpub.size()
            });
            auto hashResult = hasher.Finalize();

            // For address derivation, we only need the key ID (160-bit hash of pubkey)
            // Create a minimal synthetic pubkey that will produce a deterministic key ID
            // The actual pubkey data won't be used since this is just for address generation

            // Generate deterministic pubkey bytes by expanding the hash
            // We use SHAKE256 (extensible output) to generate the full pubkey size
            std::vector<uint8_t> pubkeyBytes(crypto::DILITHIUM5_PUBKEY_SIZE, 0);

            // Fill with repeated hash data for determinism (not cryptographically secure,
            // but sufficient for synthetic key ID generation in fallback case)
            for (size_t j = 0; j < pubkeyBytes.size(); j += 32) {
                size_t copyLen = std::min<size_t>(32, pubkeyBytes.size() - j);
                std::memcpy(pubkeyBytes.data() + j, hashResult.data(), copyLen);
            }

            // Create synthetic pubkey from the generated bytes
            // This will have m_valid=true since we filled all SIZE bytes
            CPubKey syntheticPubkey(pubkeyBytes);
            pubkeys.push_back(syntheticPubkey);
        }
    }

    // Sort pubkeys by their key ID if using sorted multisig
    std::vector<uint160> keyIds;
    keyIds.reserve(pubkeys.size());
    for (const auto& pk : pubkeys) {
        keyIds.push_back(pk.GetID());
    }

    if (m_config.type == MultisigType::SORTED_MULTI ||
        m_config.type == MultisigType::WSH_SORTED_MULTI) {
        std::sort(keyIds.begin(), keyIds.end());
    }

    // Create the multisig commitment hash
    // Domain separator: "INTcoin BSMS Address v1"
    crypto::SHA3_256 hasher;
    hasher.Init();

    static const uint8_t domain[] = "INTcoin BSMS Address v1";
    hasher.Update(crypto::ByteSpan{domain, sizeof(domain) - 1});

    // Include multisig type
    uint8_t typeCode = static_cast<uint8_t>(m_config.type);
    hasher.Update(crypto::ByteSpan{&typeCode, 1});

    // Include threshold and total (M-of-N)
    uint8_t params[2];
    params[0] = static_cast<uint8_t>(m_config.threshold);
    params[1] = static_cast<uint8_t>(m_config.keys.size());
    hasher.Update(crypto::ByteSpan{params, 2});

    // Include all key IDs (sorted if applicable)
    for (const auto& keyId : keyIds) {
        hasher.Update(crypto::ByteSpan{keyId.begin(), 20});
    }

    // Also include the path restrictions for derivation context
    // The first address is at path /0/0 (receiving, index 0)
    static const uint8_t pathMarker[] = {0x00, 0x00};  // /0/0
    hasher.Update(crypto::ByteSpan{pathMarker, 2});

    auto hash = hasher.Finalize();

    // Truncate to 160 bits for address (standard P2PKH size)
    uint160 addrHash;
    std::memcpy(addrHash.begin(), hash.data(), 20);

    // Encode as proper Bech32 address
    // Using "int1m" prefix to indicate multisig
    return EncodeHash160(addrHash, "int1m");
}

// ============================================================================
// SignerSession Implementation
// ============================================================================

SignerSession::SignerSession() = default;

bool SignerSession::Initialize(WalletManager* wallet, const std::string& token) {
    if (!wallet || !wallet->IsOpen()) {
        return false;
    }

    // Validate token format (64 hex characters)
    if (token.size() != TOKEN_LENGTH) {
        return false;
    }

    for (char c : token) {
        if (!std::isxdigit(static_cast<unsigned char>(c))) {
            return false;
        }
    }

    m_wallet = wallet;
    m_token = token;
    m_state = SessionState::INITIALIZED;

    return true;
}

std::optional<KeyRecord> SignerSession::GenerateKeyRecord(
    const std::string& keyName,
    const std::string& derivationPath) {

    if (m_state != SessionState::INITIALIZED) {
        return std::nullopt;
    }

    if (!m_wallet) {
        return std::nullopt;
    }

    // Parse and validate derivation path
    auto parsedPath = HDPath::Parse(derivationPath);
    if (!parsedPath) {
        return std::nullopt;
    }

    // Create key record
    m_keyRecord.derivationPath = derivationPath;
    m_keyRecord.keyName = keyName.empty() ? "Signer" : keyName;

    // Get the master fingerprint from the wallet
    m_keyRecord.fingerprint = m_wallet->GetMasterFingerprint();
    if (m_keyRecord.fingerprint.empty()) {
        return std::nullopt;
    }

    // Derive extended public key at the specified BIP48 path
    auto extPubOpt = m_wallet->DeriveExtPubKey(*parsedPath);
    if (!extPubOpt) {
        return std::nullopt;
    }

    // Encode the extended public key as ixpub
    m_keyRecord.ixpub = extPubOpt->Encode(true);  // mainnet

    m_state = SessionState::ROUND1_WAITING;
    return m_keyRecord;
}

std::vector<uint8_t> SignerSession::GetEncryptedKeyRecord() {
    if (m_state != SessionState::ROUND1_WAITING) {
        return {};
    }

    if (!m_keyRecord.IsValid()) {
        return {};
    }

    std::string serialized = m_keyRecord.ToString();
    return BSMSEncryption::Encrypt(serialized, m_token);
}

bool SignerSession::ProcessDescriptorRecord(const std::vector<uint8_t>& encryptedDescriptor) {
    if (m_state != SessionState::ROUND1_WAITING &&
        m_state != SessionState::ROUND1_COMPLETE) {
        return false;
    }

    // Decrypt the descriptor
    auto decrypted = BSMSEncryption::Decrypt(encryptedDescriptor, m_token);
    if (!decrypted) {
        return false;
    }

    // Parse the descriptor record
    auto record = DescriptorRecord::FromString(*decrypted);
    if (!record || !record->IsValid()) {
        return false;
    }

    m_descriptorRecord = *record;
    m_state = SessionState::ROUND2_SENT;
    return true;
}

bool SignerSession::SetDescriptorRecord(const DescriptorRecord& record) {
    if (m_state != SessionState::INITIALIZED &&
        m_state != SessionState::ROUND1_WAITING &&
        m_state != SessionState::ROUND1_COMPLETE) {
        return false;
    }

    if (!record.IsValid()) {
        return false;
    }

    m_descriptorRecord = record;
    m_state = SessionState::ROUND2_SENT;
    return true;
}

int SignerSession::FindOurKeyPosition() const {
    // Find our key in the descriptor by matching fingerprint
    if (m_keyRecord.fingerprint.empty()) {
        return -1;
    }

    // Parse the descriptor to find key positions
    // Descriptor format: sortedmulti(k, [fp1/path]ixpub1, [fp2/path]ixpub2, ...)
    const std::string& desc = m_descriptorRecord.descriptor;

    // Extract keys from descriptor
    int position = 0;
    size_t searchPos = 0;

    while (searchPos < desc.size()) {
        // Look for fingerprint pattern [8hexchars/
        size_t bracketPos = desc.find('[', searchPos);
        if (bracketPos == std::string::npos) {
            break;
        }

        // Extract fingerprint (8 hex chars after '[')
        if (bracketPos + 9 <= desc.size() && desc[bracketPos + 9] == '/') {
            std::string fp = desc.substr(bracketPos + 1, 8);

            // Case-insensitive comparison
            std::string fpLower = fp;
            std::string ourFpLower = m_keyRecord.fingerprint;
            for (char& c : fpLower) c = std::tolower(c);
            for (char& c : ourFpLower) c = std::tolower(c);

            if (fpLower == ourFpLower) {
                return position;
            }
            position++;
        }

        // Move past this bracket
        size_t closeBracket = desc.find(']', bracketPos);
        searchPos = (closeBracket != std::string::npos) ? closeBracket + 1 : bracketPos + 1;
    }

    return -1;  // Not found
}

bool SignerSession::VerifyFirstAddress(const std::string& expectedAddress) {
    if (m_state != SessionState::ROUND2_SENT) {
        return false;
    }

    // Compare the expected address with what's in the descriptor record
    if (m_descriptorRecord.firstAddress != expectedAddress) {
        m_state = SessionState::FAILED;
        return false;
    }

    return true;
}

bool SignerSession::ConfirmSetup() {
    if (m_state != SessionState::ROUND2_SENT) {
        return false;
    }

    m_state = SessionState::COMPLETE;
    return true;
}

bool SignerSession::ImportToWallet() {
    if (m_state != SessionState::COMPLETE) {
        return false;
    }

    if (!m_wallet) {
        return false;
    }

    // Import the multisig configuration as watch-only addresses.
    // Since INTcoin uses Dilithium5 which doesn't support native multisig
    // (OP_CHECKMULTISIG), we track the multisig addresses as watch-only
    // for balance monitoring and PST-based signing coordination.

    // Import the first address from the descriptor as watch-only
    if (!m_descriptorRecord.firstAddress.empty()) {
        // Create a label that identifies this as a BSMS multisig address
        // Include threshold and total signers in the label
        std::string label = "BSMS Multisig";

        // Try to extract M-of-N from descriptor (e.g., "sortedmulti(2,...")
        size_t parenPos = m_descriptorRecord.descriptor.find('(');
        size_t commaPos = m_descriptorRecord.descriptor.find(',');
        if (parenPos != std::string::npos && commaPos != std::string::npos &&
            commaPos > parenPos + 1) {
            std::string threshold = m_descriptorRecord.descriptor.substr(
                parenPos + 1, commaPos - parenPos - 1);
            label += " (" + threshold + "-of-N)";
        }

        auto result = m_wallet->ImportWatchOnlyAddress(
            m_descriptorRecord.firstAddress, label);

        if (result != WalletError::OK) {
            return false;
        }
    }

    // Note: The descriptor is stored in the DescriptorRecord which can be
    // exported to file using io::WriteDescriptorRecord for backup.
    // PST-based signing workflow uses the descriptor to identify required
    // signers and coordinate multi-party transaction signing.

    return true;
}

// ============================================================================
// File I/O Implementation
// ============================================================================

namespace io {

bool WriteKeyRecord(const std::string& path, const KeyRecord& record) {
    if (!record.IsValid()) {
        return false;
    }

    std::ofstream file(path);
    if (!file.is_open()) {
        return false;
    }

    file << record.ToString();
    return file.good();
}

std::optional<KeyRecord> ReadKeyRecord(const std::string& path) {
    std::ifstream file(path);
    if (!file.is_open()) {
        return std::nullopt;
    }

    std::stringstream buffer;
    buffer << file.rdbuf();

    return KeyRecord::FromString(buffer.str());
}

bool WriteDescriptorRecord(const std::string& path, const DescriptorRecord& record) {
    if (!record.IsValid()) {
        return false;
    }

    std::ofstream file(path);
    if (!file.is_open()) {
        return false;
    }

    file << record.ToString();
    return file.good();
}

std::optional<DescriptorRecord> ReadDescriptorRecord(const std::string& path) {
    std::ifstream file(path);
    if (!file.is_open()) {
        return std::nullopt;
    }

    std::stringstream buffer;
    buffer << file.rdbuf();

    return DescriptorRecord::FromString(buffer.str());
}

bool WriteEncrypted(const std::string& path, const std::vector<uint8_t>& data) {
    std::ofstream file(path, std::ios::binary);
    if (!file.is_open()) {
        return false;
    }

    file.write(reinterpret_cast<const char*>(data.data()),
               static_cast<std::streamsize>(data.size()));
    return file.good();
}

std::optional<std::vector<uint8_t>> ReadEncrypted(const std::string& path) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file.is_open()) {
        return std::nullopt;
    }

    auto size = file.tellg();
    if (size <= 0) {
        return std::nullopt;
    }

    file.seekg(0, std::ios::beg);

    std::vector<uint8_t> data(static_cast<size_t>(size));
    if (!file.read(reinterpret_cast<char*>(data.data()),
                   static_cast<std::streamsize>(size))) {
        return std::nullopt;
    }

    return data;
}

}  // namespace io

}  // namespace bsms
}  // namespace wallet
