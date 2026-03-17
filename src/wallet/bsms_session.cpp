// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <wallet/bsms_session.h>
#include <wallet/walletmanager.h>
#include <wallet/hdchain.h>
#include <crypto/crypto.h>
#include <crypto/interface/aead.h>
#include <crypto/interface/random.h>
#include <crypto/impl/sha3/sha3.h>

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

    // Derive the first receiving address (m/0/0)
    // For now, create a placeholder - proper derivation requires descriptor parsing
    // In a full implementation, this would use the descriptor to derive addresses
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
    // Build a deterministic address from all participant keys
    // This is a simplified implementation - a full one would properly
    // implement multisig script construction and address derivation

    crypto::SHA3_256 hasher;
    hasher.Init();

    // Include multisig type
    const char* typeStr = "multi";
    if (m_config.type == MultisigType::SORTED_MULTI) {
        typeStr = "sortedmulti";
    } else if (m_config.type == MultisigType::WSH_SORTED_MULTI) {
        typeStr = "wsh_sortedmulti";
    }
    hasher.Update(crypto::ByteSpan{
        reinterpret_cast<const uint8_t*>(typeStr),
        std::strlen(typeStr)
    });

    // Include threshold
    uint8_t thresholdBytes[4];
    thresholdBytes[0] = (m_config.threshold >> 24) & 0xFF;
    thresholdBytes[1] = (m_config.threshold >> 16) & 0xFF;
    thresholdBytes[2] = (m_config.threshold >> 8) & 0xFF;
    thresholdBytes[3] = m_config.threshold & 0xFF;
    hasher.Update(crypto::ByteSpan{thresholdBytes, 4});

    // Include all keys (sorted if using sortedmulti)
    std::vector<std::string> keyData;
    for (const auto& key : m_config.keys) {
        keyData.push_back(key.ixpub);
    }

    if (m_config.type == MultisigType::SORTED_MULTI ||
        m_config.type == MultisigType::WSH_SORTED_MULTI) {
        std::sort(keyData.begin(), keyData.end());
    }

    for (const auto& ixpub : keyData) {
        hasher.Update(crypto::ByteSpan{
            reinterpret_cast<const uint8_t*>(ixpub.data()),
            ixpub.size()
        });
    }

    auto hash = hasher.Finalize();

    // Format as Bech32-style address (int1q...)
    // This is simplified - a real implementation would use proper Bech32 encoding
    std::string address = "int1q";
    for (size_t i = 0; i < 20; i++) {
        char buf[3];
        std::snprintf(buf, sizeof(buf), "%02x", hash[i]);
        address += buf;
    }

    return address;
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

    // Generate a new address to derive the key
    // In a full implementation, we would derive the key at the specified path
    // and create an extended public key from it.

    // For this implementation, we get the wallet's HD master and derive
    // the key at the multisig path
    WalletDB* db = m_wallet->GetDatabase();
    if (!db) {
        return std::nullopt;
    }

    // Create key record
    m_keyRecord.derivationPath = derivationPath;
    m_keyRecord.keyName = keyName.empty() ? "Signer" : keyName;

    // Get the master fingerprint from the wallet
    // The fingerprint is the first 4 bytes of the hash of the master public key
    auto addresses = m_wallet->ListAddresses("receive");
    if (addresses.empty()) {
        // Generate a new address if none exist
        std::string addr = m_wallet->GetNewAddress();
        if (addr.empty()) {
            return std::nullopt;
        }
    }

    // Get address info to extract fingerprint
    addresses = m_wallet->ListAddresses("receive");
    if (addresses.empty()) {
        return std::nullopt;
    }

    // Use the first address's key ID to derive fingerprint
    auto keyOpt = m_wallet->GetKey(CKeyID(addresses[0].hdPath.GetPath().empty() ?
                                          uint160() :
                                          uint160()));

    // Derive extended public key from the wallet
    // In a real implementation, we'd use the HD derivation path
    // For now, generate a placeholder ixpub

    // Get a key from the wallet for the fingerprint
    auto addressInfo = m_wallet->GetAddressInfo(addresses[0].address);
    if (!addressInfo) {
        return std::nullopt;
    }

    // Create a derived extended public key
    // This would normally come from HD derivation at the specified path
    CExtPubKey extPub;
    extPub.nDepth = static_cast<uint8_t>(parsedPath->GetPath().size());
    extPub.nChild = parsedPath->GetPath().empty() ? 0 :
                    parsedPath->GetPath().back().GetIndex();

    // Get pubkey from wallet for this address
    auto pubkeyOpt = m_wallet->GetPubKey(CKeyID(addressInfo->hdPath.GetPath().empty() ?
                                                 uint160() : uint160()));
    if (pubkeyOpt) {
        extPub.pubkey = *pubkeyOpt;
        extPub.nFingerprint = GetKeyFingerprint(*pubkeyOpt);
    }

    // Encode the extended public key
    m_keyRecord.ixpub = extPub.Encode(true);  // mainnet

    // Format fingerprint as 8 hex characters
    char fpBuf[9];
    std::snprintf(fpBuf, sizeof(fpBuf), "%08x", extPub.nFingerprint);
    m_keyRecord.fingerprint = fpBuf;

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

    // In a full implementation, this would:
    // 1. Parse the descriptor
    // 2. Import the watch-only multisig configuration
    // 3. Generate and track multisig addresses

    // For now, return true as a placeholder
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
