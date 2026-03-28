// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_INSTITUTIONAL_EXTERNALSIGNER_H
#define INTCOIN_INSTITUTIONAL_EXTERNALSIGNER_H

#include <primitives/uint256.h>
#include <wallet/wallet.h>

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace institutional {

/**
 * External signer types supported.
 */
enum class SignerType {
    HSM,            // Hardware Security Module (PKCS#11)
    HARDWARE_WALLET, // Consumer hardware wallet (USB HID)
    REMOTE_SIGNER,  // Remote signing service (gRPC/REST)
    AIR_GAPPED,     // Air-gapped signing via QR/files
};

/**
 * Signer connection status.
 */
enum class SignerStatus {
    DISCONNECTED,
    CONNECTING,
    CONNECTED,
    BUSY,
    ERROR,
    LOCKED,  // PIN/passphrase required
};

/**
 * Key information from external signer.
 */
struct SignerKeyInfo {
    std::string keyId;           // Unique key identifier
    std::string label;           // Human-readable label
    wallet::CPubKey pubKey;      // Public key
    std::string derivationPath;  // BIP44-style path if applicable
    bool canSign{true};          // Key can perform signatures
    bool canExport{false};       // Key can be exported (usually false for HSM)

    // Metadata
    std::chrono::system_clock::time_point createdAt;
    std::string algorithm{"ML-DSA-87"};  // Dilithium5
};

/**
 * Signature request.
 */
struct SignRequest {
    std::string keyId;           // Key to use
    uint256 hash;                // Hash to sign
    std::string context;         // Optional context (e.g., "transaction")

    // Optional PST for hardware wallets that need full tx context
    std::optional<std::string> pstBase64;
};

/**
 * Signature response.
 */
struct SignResponse {
    bool success{false};
    std::vector<uint8_t> signature;
    std::string error;
    std::chrono::milliseconds latency;
};

/**
 * External signer configuration.
 */
struct SignerConfig {
    SignerType type{SignerType::HSM};
    std::string name;            // User-assigned name
    std::string connectionUri;   // URI for connection (PKCS#11 path, USB path, URL)
    std::string slotId;          // HSM slot ID
    bool autoConnect{true};      // Connect on startup

    // Authentication
    std::string pin;             // HSM PIN (encrypted storage recommended)
    std::string apiKey;          // For remote signers
    std::string tlsCertPath;     // Client certificate for mutual TLS

    // Timeouts
    std::chrono::milliseconds connectTimeout{5000};
    std::chrono::milliseconds signTimeout{30000};

    // Rate limiting
    int maxSignaturesPerMinute{60};
    int maxConcurrentSigns{1};
};

/**
 * Signer statistics.
 */
struct SignerStats {
    uint64_t totalSignatures{0};
    uint64_t failedSignatures{0};
    std::chrono::milliseconds avgLatency{0};
    std::chrono::milliseconds maxLatency{0};
    std::chrono::system_clock::time_point lastSignature;
    std::chrono::system_clock::time_point lastError;
    std::string lastErrorMessage;
};

/**
 * External signer interface.
 *
 * Abstract base class for different signer implementations.
 */
class IExternalSigner {
public:
    virtual ~IExternalSigner() = default;

    /**
     * Get signer type.
     */
    virtual SignerType GetType() const = 0;

    /**
     * Get signer name.
     */
    virtual std::string GetName() const = 0;

    /**
     * Get connection status.
     */
    virtual SignerStatus GetStatus() const = 0;

    /**
     * Connect to signer.
     */
    virtual bool Connect() = 0;

    /**
     * Disconnect from signer.
     */
    virtual void Disconnect() = 0;

    /**
     * Unlock signer with PIN/passphrase.
     */
    virtual bool Unlock(const std::string& pin) = 0;

    /**
     * Lock signer.
     */
    virtual void Lock() = 0;

    /**
     * Enumerate available keys.
     */
    virtual std::vector<SignerKeyInfo> EnumerateKeys() = 0;

    /**
     * Get specific key info.
     */
    virtual std::optional<SignerKeyInfo> GetKeyInfo(const std::string& keyId) = 0;

    /**
     * Generate new key (if supported).
     */
    virtual std::optional<SignerKeyInfo> GenerateKey(
        const std::string& label,
        const std::string& derivationPath = "") = 0;

    /**
     * Import key (if supported).
     */
    virtual std::optional<SignerKeyInfo> ImportKey(
        const wallet::CKey& key,
        const std::string& label) = 0;

    /**
     * Sign hash with specified key.
     */
    virtual SignResponse Sign(const SignRequest& request) = 0;

    /**
     * Get signer statistics.
     */
    virtual SignerStats GetStats() const = 0;

    /**
     * Get signer capabilities.
     */
    struct Capabilities {
        bool canGenerateKeys{false};
        bool canImportKeys{false};
        bool canExportKeys{false};
        bool canDeleteKeys{false};
        bool supportsBatchSigning{false};
        bool supportsMultiSig{false};
        int maxKeyCount{0};
    };
    virtual Capabilities GetCapabilities() const = 0;
};

/**
 * HSM signer implementation (PKCS#11).
 */
class HSMSigner : public IExternalSigner {
public:
    explicit HSMSigner(const SignerConfig& config);
    ~HSMSigner() override;

    SignerType GetType() const override { return SignerType::HSM; }
    std::string GetName() const override { return m_config.name; }
    SignerStatus GetStatus() const override;

    bool Connect() override;
    void Disconnect() override;
    bool Unlock(const std::string& pin) override;
    void Lock() override;

    std::vector<SignerKeyInfo> EnumerateKeys() override;
    std::optional<SignerKeyInfo> GetKeyInfo(const std::string& keyId) override;
    std::optional<SignerKeyInfo> GenerateKey(
        const std::string& label, const std::string& derivationPath) override;
    std::optional<SignerKeyInfo> ImportKey(
        const wallet::CKey& key, const std::string& label) override;

    SignResponse Sign(const SignRequest& request) override;
    SignerStats GetStats() const override;
    Capabilities GetCapabilities() const override;

private:
    SignerConfig m_config;
    SignerStatus m_status{SignerStatus::DISCONNECTED};
    mutable std::mutex m_mutex;
    SignerStats m_stats;

    // PKCS#11 handles
    void* m_pkcs11Module{nullptr};
    unsigned long m_session{0};
    bool m_loggedIn{false};

    std::map<std::string, SignerKeyInfo> m_keyCache;
};

/**
 * Hardware wallet signer (USB HID).
 */
class HardwareWalletSigner : public IExternalSigner {
public:
    explicit HardwareWalletSigner(const SignerConfig& config);
    ~HardwareWalletSigner() override;

    SignerType GetType() const override { return SignerType::HARDWARE_WALLET; }
    std::string GetName() const override { return m_config.name; }
    SignerStatus GetStatus() const override;

    bool Connect() override;
    void Disconnect() override;
    bool Unlock(const std::string& pin) override;
    void Lock() override;

    std::vector<SignerKeyInfo> EnumerateKeys() override;
    std::optional<SignerKeyInfo> GetKeyInfo(const std::string& keyId) override;
    std::optional<SignerKeyInfo> GenerateKey(
        const std::string& label, const std::string& derivationPath) override;
    std::optional<SignerKeyInfo> ImportKey(
        const wallet::CKey& key, const std::string& label) override;

    SignResponse Sign(const SignRequest& request) override;
    SignerStats GetStats() const override;
    Capabilities GetCapabilities() const override;

private:
    SignerConfig m_config;
    SignerStatus m_status{SignerStatus::DISCONNECTED};
    mutable std::mutex m_mutex;
    SignerStats m_stats;

    void* m_hidDevice{nullptr};
    std::map<std::string, SignerKeyInfo> m_keyCache;
};

/**
 * Remote signer (gRPC/REST API).
 */
class RemoteSigner : public IExternalSigner {
public:
    explicit RemoteSigner(const SignerConfig& config);
    ~RemoteSigner() override;

    SignerType GetType() const override { return SignerType::REMOTE_SIGNER; }
    std::string GetName() const override { return m_config.name; }
    SignerStatus GetStatus() const override;

    bool Connect() override;
    void Disconnect() override;
    bool Unlock(const std::string& pin) override;
    void Lock() override;

    std::vector<SignerKeyInfo> EnumerateKeys() override;
    std::optional<SignerKeyInfo> GetKeyInfo(const std::string& keyId) override;
    std::optional<SignerKeyInfo> GenerateKey(
        const std::string& label, const std::string& derivationPath) override;
    std::optional<SignerKeyInfo> ImportKey(
        const wallet::CKey& key, const std::string& label) override;

    SignResponse Sign(const SignRequest& request) override;
    SignerStats GetStats() const override;
    Capabilities GetCapabilities() const override;

private:
    SignerConfig m_config;
    SignerStatus m_status{SignerStatus::DISCONNECTED};
    mutable std::mutex m_mutex;
    SignerStats m_stats;

    std::string m_authToken;
    std::map<std::string, SignerKeyInfo> m_keyCache;

    std::string HttpRequest(const std::string& method,
                            const std::string& path,
                            const std::string& body = "");
};

/**
 * Air-gapped signer (QR codes / files).
 */
class AirGappedSigner : public IExternalSigner {
public:
    explicit AirGappedSigner(const SignerConfig& config);
    ~AirGappedSigner() override;

    SignerType GetType() const override { return SignerType::AIR_GAPPED; }
    std::string GetName() const override { return m_config.name; }
    SignerStatus GetStatus() const override { return SignerStatus::CONNECTED; }

    bool Connect() override { return true; }
    void Disconnect() override {}
    bool Unlock(const std::string& pin) override { return true; }
    void Lock() override {}

    std::vector<SignerKeyInfo> EnumerateKeys() override;
    std::optional<SignerKeyInfo> GetKeyInfo(const std::string& keyId) override;
    std::optional<SignerKeyInfo> GenerateKey(
        const std::string& label, const std::string& derivationPath) override;
    std::optional<SignerKeyInfo> ImportKey(
        const wallet::CKey& key, const std::string& label) override;

    SignResponse Sign(const SignRequest& request) override;
    SignerStats GetStats() const override;
    Capabilities GetCapabilities() const override;

    /**
     * Generate QR code for signing request.
     */
    std::string GenerateSignRequestQR(const SignRequest& request);

    /**
     * Parse signed response from QR code data.
     */
    std::optional<SignResponse> ParseSignResponseQR(const std::string& qrData);

    /**
     * Export signing request to file.
     */
    bool ExportSignRequest(const SignRequest& request, const std::string& path);

    /**
     * Import signed response from file.
     */
    std::optional<SignResponse> ImportSignResponse(const std::string& path);

private:
    SignerConfig m_config;
    mutable std::mutex m_mutex;
    SignerStats m_stats;

    std::map<std::string, SignerKeyInfo> m_keyCache;
    std::map<std::string, SignRequest> m_pendingRequests;
};

/**
 * External signer manager.
 *
 * Thread-safe singleton for managing multiple external signers.
 *
 * Usage:
 *   auto& esm = ExternalSignerManager::GetInstance();
 *   esm.Initialize(dataDir);
 *
 *   // Add HSM
 *   SignerConfig config;
 *   config.type = SignerType::HSM;
 *   config.connectionUri = "/usr/lib/softhsm2.so";
 *   esm.AddSigner(config);
 *
 *   // Sign transaction
 *   SignRequest req{keyId, txHash};
 *   auto response = esm.Sign("hsm-main", req);
 */
class ExternalSignerManager {
public:
    /**
     * Get singleton instance.
     */
    static ExternalSignerManager& GetInstance();

    /**
     * Initialize with data directory.
     */
    void Initialize(const std::string& dataDir);

    /**
     * Shutdown all signers.
     */
    void Shutdown();

    /**
     * Add a signer.
     */
    std::string AddSigner(const SignerConfig& config);

    /**
     * Remove a signer.
     */
    bool RemoveSigner(const std::string& signerId);

    /**
     * Get signer by ID.
     */
    std::shared_ptr<IExternalSigner> GetSigner(const std::string& signerId) const;

    /**
     * List all signers.
     */
    std::vector<std::pair<std::string, std::shared_ptr<IExternalSigner>>> ListSigners() const;

    /**
     * Connect all signers.
     */
    void ConnectAll();

    /**
     * Disconnect all signers.
     */
    void DisconnectAll();

    /**
     * Sign with specific signer.
     */
    SignResponse Sign(const std::string& signerId, const SignRequest& request);

    /**
     * Get all available keys from all signers.
     */
    std::vector<std::pair<std::string, SignerKeyInfo>> GetAllKeys() const;

    /**
     * Find signer containing specific key.
     */
    std::string FindSignerForKey(const std::string& keyId) const;

    /**
     * Sign with auto-detected signer.
     */
    SignResponse SignAuto(const SignRequest& request);

    // ========== Callbacks ==========

    using SignCallback = std::function<void(const std::string&, const SignResponse&)>;
    using StatusCallback = std::function<void(const std::string&, SignerStatus)>;

    void SetSignCallback(SignCallback callback);
    void SetStatusCallback(StatusCallback callback);

private:
    ExternalSignerManager() = default;
    ~ExternalSignerManager();

    ExternalSignerManager(const ExternalSignerManager&) = delete;
    ExternalSignerManager& operator=(const ExternalSignerManager&) = delete;

    std::shared_ptr<IExternalSigner> CreateSigner(const SignerConfig& config);
    void LoadConfigs();
    void SaveConfigs();

    mutable std::mutex m_mutex;
    std::string m_dataDir;
    bool m_initialized{false};

    std::map<std::string, std::shared_ptr<IExternalSigner>> m_signers;
    std::map<std::string, SignerConfig> m_configs;

    SignCallback m_signCallback;
    StatusCallback m_statusCallback;

    uint64_t m_nextSignerId{1};
};

} // namespace institutional

#endif // INTCOIN_INSTITUTIONAL_EXTERNALSIGNER_H
