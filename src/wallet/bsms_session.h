// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_WALLET_BSMS_SESSION_H
#define INTCOIN_WALLET_BSMS_SESSION_H

#include <wallet/bsms.h>
#include <wallet/wallet.h>

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace wallet {

// Forward declaration
class WalletManager;

namespace bsms {

// Session state for BSMS setup
enum class SessionState {
    INITIALIZED,      // Session created
    ROUND1_WAITING,   // Coordinator waiting for key records
    ROUND1_COMPLETE,  // All key records received
    ROUND2_SENT,      // Descriptor record sent to signers
    ROUND2_CONFIRMED, // All signers confirmed first address
    COMPLETE,         // Setup complete
    FAILED            // Setup failed
};

// Coordinator session - manages multisig setup
class CoordinatorSession {
public:
    CoordinatorSession();

    // Initialize session with multisig parameters
    bool Initialize(MultisigType type, uint32_t threshold, uint32_t totalSigners);

    // Generate TOKEN for this session
    std::string GetToken() const { return m_token; }

    // Round 1: Process encrypted key record from signer
    bool AddKeyRecord(const std::vector<uint8_t>& encryptedRecord);

    // Round 1: Process plaintext key record (for testing/local signers)
    bool AddKeyRecord(const KeyRecord& record);

    // Check if all key records received
    bool IsRound1Complete() const;

    // Round 2: Generate descriptor record
    std::optional<DescriptorRecord> GenerateDescriptorRecord();

    // Round 2: Get encrypted descriptor for distribution
    std::vector<uint8_t> GetEncryptedDescriptor();

    // Round 2: Confirm signer verified first address
    bool ConfirmSigner(const std::string& fingerprint);

    // Check if all signers confirmed
    bool IsComplete() const;

    // Get count of confirmed signers
    size_t GetConfirmedSignerCount() const;

    // Get session state
    SessionState GetState() const { return m_state; }

    // Get resulting multisig config
    const MultisigConfig& GetConfig() const { return m_config; }

    // Export session to file
    bool ExportToFile(const std::string& path) const;

private:
    // Derive first address from multisig configuration
    std::string DeriveFirstAddress() const;

    std::string m_token;
    MultisigConfig m_config;
    SessionState m_state{SessionState::INITIALIZED};
    std::map<std::string, bool> m_signerConfirmed;  // fingerprint -> confirmed
    DescriptorRecord m_descriptorRecord;
};

// Signer session - participates in multisig setup
class SignerSession {
public:
    SignerSession();

    // Initialize with wallet and TOKEN from coordinator
    bool Initialize(WalletManager* wallet, const std::string& token);

    // Round 1: Generate key record for coordinator
    std::optional<KeyRecord> GenerateKeyRecord(
        const std::string& keyName,
        const std::string& derivationPath = "m/48'/2210'/0'/2'");

    // Round 1: Get encrypted key record
    std::vector<uint8_t> GetEncryptedKeyRecord();

    // Round 2: Process encrypted descriptor from coordinator
    bool ProcessDescriptorRecord(const std::vector<uint8_t>& encryptedDescriptor);

    // Round 2: Set descriptor record directly (for plaintext imports)
    bool SetDescriptorRecord(const DescriptorRecord& record);

    // Find our key position in the descriptor (0-based, -1 if not found)
    int FindOurKeyPosition() const;

    // Round 2: Verify first address matches
    bool VerifyFirstAddress(const std::string& expectedAddress);

    // Round 2: Confirm to coordinator
    bool ConfirmSetup();

    // Get session state
    SessionState GetState() const { return m_state; }

    // Get descriptor record (after Round 2)
    const DescriptorRecord& GetDescriptorRecord() const { return m_descriptorRecord; }

    // Import descriptor into wallet
    bool ImportToWallet();

private:
    std::string m_token;
    WalletManager* m_wallet{nullptr};
    KeyRecord m_keyRecord;
    DescriptorRecord m_descriptorRecord;
    SessionState m_state{SessionState::INITIALIZED};
};

// File I/O for BSMS records
namespace io {
    // Write key record to .bsms file
    bool WriteKeyRecord(const std::string& path, const KeyRecord& record);

    // Read key record from .bsms file
    std::optional<KeyRecord> ReadKeyRecord(const std::string& path);

    // Write descriptor record to .bsms file
    bool WriteDescriptorRecord(const std::string& path, const DescriptorRecord& record);

    // Read descriptor record from .bsms file
    std::optional<DescriptorRecord> ReadDescriptorRecord(const std::string& path);

    // Write encrypted data to .dat file
    bool WriteEncrypted(const std::string& path, const std::vector<uint8_t>& data);

    // Read encrypted data from .dat file
    std::optional<std::vector<uint8_t>> ReadEncrypted(const std::string& path);
}

}  // namespace bsms
}  // namespace wallet

#endif  // INTCOIN_WALLET_BSMS_SESSION_H
