// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <institutional/externalsigner.h>
#include <institutional/audit.h>

#include <crypto/impl/sha3/sha3.h>
#include <util/logging.h>

#include <fstream>
#include <random>
#include <sstream>

namespace institutional {

// ========== HSMSigner Implementation ==========

HSMSigner::HSMSigner(const SignerConfig& config) : m_config(config) {}

HSMSigner::~HSMSigner() {
    Disconnect();
}

SignerStatus HSMSigner::GetStatus() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_status;
}

bool HSMSigner::Connect() {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (m_status == SignerStatus::CONNECTED) {
        return true;
    }

    m_status = SignerStatus::CONNECTING;

    // In production, this would:
    // 1. Load PKCS#11 library from m_config.connectionUri
    // 2. Call C_Initialize()
    // 3. Open session with C_OpenSession()

    // Placeholder implementation
    LOG_INFO(logging::Category::WALLET, "Connecting to HSM");

    // Simulate connection
    m_status = SignerStatus::LOCKED;  // Requires PIN

    AuditLog::GetInstance().LogSuccess(
        AuditCategory::SYSTEM_STARTUP, "hsm_connected", "system",
        {{"name", m_config.name}, {"slot", m_config.slotId}});

    return true;
}

void HSMSigner::Disconnect() {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (m_status == SignerStatus::DISCONNECTED) {
        return;
    }

    // In production: C_CloseSession(), C_Finalize()

    m_loggedIn = false;
    m_keyCache.clear();
    m_status = SignerStatus::DISCONNECTED;

    AuditLog::GetInstance().LogSuccess(
        AuditCategory::SYSTEM_SHUTDOWN, "hsm_disconnected", "system",
        {{"name", m_config.name}});
}

bool HSMSigner::Unlock(const std::string& pin) {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (m_status != SignerStatus::LOCKED) {
        return false;
    }

    // In production: C_Login(session, CKU_USER, pin)

    // Placeholder - accept any PIN
    m_loggedIn = true;
    m_status = SignerStatus::CONNECTED;

    AuditLog::GetInstance().LogSuccess(
        AuditCategory::AUTH_WALLET_UNLOCK, "hsm_unlocked", "system",
        {{"name", m_config.name}});

    return true;
}

void HSMSigner::Lock() {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_loggedIn) {
        return;
    }

    // In production: C_Logout(session)

    m_loggedIn = false;
    m_status = SignerStatus::LOCKED;

    AuditLog::GetInstance().LogSuccess(
        AuditCategory::AUTH_WALLET_LOCK, "hsm_locked", "system",
        {{"name", m_config.name}});
}

std::vector<SignerKeyInfo> HSMSigner::EnumerateKeys() {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (m_status != SignerStatus::CONNECTED) {
        return {};
    }

    // In production: C_FindObjectsInit/C_FindObjects for CKO_PRIVATE_KEY

    std::vector<SignerKeyInfo> keys;
    for (const auto& [id, info] : m_keyCache) {
        keys.push_back(info);
    }

    return keys;
}

std::optional<SignerKeyInfo> HSMSigner::GetKeyInfo(const std::string& keyId) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_keyCache.find(keyId);
    if (it == m_keyCache.end()) {
        return std::nullopt;
    }
    return it->second;
}

std::optional<SignerKeyInfo> HSMSigner::GenerateKey(
    const std::string& label, const std::string& derivationPath) {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (m_status != SignerStatus::CONNECTED) {
        return std::nullopt;
    }

    // In production: C_GenerateKeyPair with CKM_DILITHIUM mechanism

    // Placeholder: generate random key ID
    std::random_device rd;
    std::mt19937_64 gen(rd());
    std::ostringstream oss;
    oss << "hsm_key_" << std::hex << gen();

    SignerKeyInfo info;
    info.keyId = oss.str();
    info.label = label;
    info.derivationPath = derivationPath;
    info.createdAt = std::chrono::system_clock::now();
    info.canSign = true;
    info.canExport = false;  // HSM keys can't be exported

    // Generate actual key would happen in HSM
    wallet::CKey key;
    key.MakeNewKey();
    info.pubKey = key.GetPubKey();

    m_keyCache[info.keyId] = info;

    AuditLog::GetInstance().LogSuccess(
        AuditCategory::KEY_GENERATED, "hsm_key_generated", "system",
        {{"key_id", info.keyId}, {"label", label}, {"hsm", m_config.name}});

    return info;
}

std::optional<SignerKeyInfo> HSMSigner::ImportKey(
    const wallet::CKey& key, const std::string& label) {
    // Most HSMs don't support key import for security reasons
    return std::nullopt;
}

SignResponse HSMSigner::Sign(const SignRequest& request) {
    auto start = std::chrono::steady_clock::now();
    SignResponse response;

    {
        std::lock_guard<std::mutex> lock(m_mutex);

        if (m_status != SignerStatus::CONNECTED) {
            response.error = "HSM not connected";
            m_stats.failedSignatures++;
            return response;
        }

        // Check rate limiting
        // In production, track signatures per minute

        m_status = SignerStatus::BUSY;
    }

    // In production: C_SignInit + C_Sign with Dilithium mechanism

    // Placeholder: simulate signing
    std::vector<uint8_t> hashBytes(request.hash.begin(), request.hash.end());

    // Look up key
    auto keyIt = m_keyCache.find(request.keyId);
    if (keyIt == m_keyCache.end()) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_status = SignerStatus::CONNECTED;
        response.error = "Key not found in HSM";
        m_stats.failedSignatures++;
        return response;
    }

    // Simulate signature (in production, HSM does the signing)
    response.signature.resize(4627);  // Dilithium5 signature size
    std::fill(response.signature.begin(), response.signature.end(), 0);

    auto end = std::chrono::steady_clock::now();
    response.latency = std::chrono::duration_cast<std::chrono::milliseconds>(end - start);
    response.success = true;

    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_status = SignerStatus::CONNECTED;
        m_stats.totalSignatures++;
        m_stats.lastSignature = std::chrono::system_clock::now();

        // Update latency stats
        if (m_stats.totalSignatures == 1) {
            m_stats.avgLatency = response.latency;
        } else {
            auto total = m_stats.avgLatency.count() * (m_stats.totalSignatures - 1);
            m_stats.avgLatency = std::chrono::milliseconds(
                (total + response.latency.count()) / m_stats.totalSignatures);
        }
        if (response.latency > m_stats.maxLatency) {
            m_stats.maxLatency = response.latency;
        }
    }

    AuditLog::GetInstance().LogSuccess(
        AuditCategory::TX_SIGNED, "hsm_signed", "system",
        {{"key_id", request.keyId}, {"hsm", m_config.name},
         {"latency_ms", std::to_string(response.latency.count())}});

    return response;
}

SignerStats HSMSigner::GetStats() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_stats;
}

IExternalSigner::Capabilities HSMSigner::GetCapabilities() const {
    Capabilities caps;
    caps.canGenerateKeys = true;
    caps.canImportKeys = false;  // Typically not supported
    caps.canExportKeys = false;  // Never for HSM
    caps.canDeleteKeys = true;
    caps.supportsBatchSigning = true;
    caps.supportsMultiSig = true;
    caps.maxKeyCount = 1000;
    return caps;
}

// ========== HardwareWalletSigner Implementation ==========

HardwareWalletSigner::HardwareWalletSigner(const SignerConfig& config)
    : m_config(config) {}

HardwareWalletSigner::~HardwareWalletSigner() {
    Disconnect();
}

SignerStatus HardwareWalletSigner::GetStatus() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_status;
}

bool HardwareWalletSigner::Connect() {
    std::lock_guard<std::mutex> lock(m_mutex);

    // In production: enumerate USB HID devices, find matching device

    m_status = SignerStatus::CONNECTED;

    AuditLog::GetInstance().LogSuccess(
        AuditCategory::SYSTEM_STARTUP, "hwwallet_connected", "system",
        {{"name", m_config.name}});

    return true;
}

void HardwareWalletSigner::Disconnect() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_status = SignerStatus::DISCONNECTED;
    m_keyCache.clear();
}

bool HardwareWalletSigner::Unlock(const std::string& pin) {
    // Hardware wallets typically handle PIN on-device
    return true;
}

void HardwareWalletSigner::Lock() {
    // Hardware wallets auto-lock
}

std::vector<SignerKeyInfo> HardwareWalletSigner::EnumerateKeys() {
    std::lock_guard<std::mutex> lock(m_mutex);

    std::vector<SignerKeyInfo> keys;
    for (const auto& [id, info] : m_keyCache) {
        keys.push_back(info);
    }
    return keys;
}

std::optional<SignerKeyInfo> HardwareWalletSigner::GetKeyInfo(const std::string& keyId) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_keyCache.find(keyId);
    if (it == m_keyCache.end()) {
        return std::nullopt;
    }
    return it->second;
}

std::optional<SignerKeyInfo> HardwareWalletSigner::GenerateKey(
    const std::string& label, const std::string& derivationPath) {
    // Hardware wallets derive keys from seed, don't generate independently
    return std::nullopt;
}

std::optional<SignerKeyInfo> HardwareWalletSigner::ImportKey(
    const wallet::CKey& key, const std::string& label) {
    // Hardware wallets don't support key import
    return std::nullopt;
}

SignResponse HardwareWalletSigner::Sign(const SignRequest& request) {
    auto start = std::chrono::steady_clock::now();
    SignResponse response;

    // In production: send sign request via HID, wait for user confirmation

    // Placeholder implementation
    response.success = true;
    response.signature.resize(4627);

    auto end = std::chrono::steady_clock::now();
    response.latency = std::chrono::duration_cast<std::chrono::milliseconds>(end - start);

    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_stats.totalSignatures++;
        m_stats.lastSignature = std::chrono::system_clock::now();
    }

    return response;
}

SignerStats HardwareWalletSigner::GetStats() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_stats;
}

IExternalSigner::Capabilities HardwareWalletSigner::GetCapabilities() const {
    Capabilities caps;
    caps.canGenerateKeys = false;
    caps.canImportKeys = false;
    caps.canExportKeys = false;
    caps.canDeleteKeys = false;
    caps.supportsBatchSigning = false;
    caps.supportsMultiSig = true;
    caps.maxKeyCount = 100;  // Typical hardware wallet limit
    return caps;
}

// ========== RemoteSigner Implementation ==========

RemoteSigner::RemoteSigner(const SignerConfig& config) : m_config(config) {}

RemoteSigner::~RemoteSigner() {
    Disconnect();
}

SignerStatus RemoteSigner::GetStatus() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_status;
}

bool RemoteSigner::Connect() {
    std::lock_guard<std::mutex> lock(m_mutex);

    m_status = SignerStatus::CONNECTING;

    // In production: establish connection, authenticate

    m_authToken = m_config.apiKey;
    m_status = SignerStatus::CONNECTED;

    AuditLog::GetInstance().LogSuccess(
        AuditCategory::SYSTEM_STARTUP, "remote_signer_connected", "system",
        {{"name", m_config.name}, {"uri", m_config.connectionUri}});

    return true;
}

void RemoteSigner::Disconnect() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_status = SignerStatus::DISCONNECTED;
    m_authToken.clear();
    m_keyCache.clear();
}

bool RemoteSigner::Unlock(const std::string& pin) {
    // Remote signers typically don't have PIN
    return true;
}

void RemoteSigner::Lock() {
    // No-op for remote signers
}

std::vector<SignerKeyInfo> RemoteSigner::EnumerateKeys() {
    std::lock_guard<std::mutex> lock(m_mutex);

    // In production: GET /keys endpoint

    std::vector<SignerKeyInfo> keys;
    for (const auto& [id, info] : m_keyCache) {
        keys.push_back(info);
    }
    return keys;
}

std::optional<SignerKeyInfo> RemoteSigner::GetKeyInfo(const std::string& keyId) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_keyCache.find(keyId);
    if (it == m_keyCache.end()) {
        return std::nullopt;
    }
    return it->second;
}

std::optional<SignerKeyInfo> RemoteSigner::GenerateKey(
    const std::string& label, const std::string& derivationPath) {
    // In production: POST /keys endpoint
    return std::nullopt;
}

std::optional<SignerKeyInfo> RemoteSigner::ImportKey(
    const wallet::CKey& key, const std::string& label) {
    // Remote signers may support key import
    return std::nullopt;
}

SignResponse RemoteSigner::Sign(const SignRequest& request) {
    auto start = std::chrono::steady_clock::now();
    SignResponse response;

    // In production: POST /sign endpoint with request

    // Placeholder
    response.success = true;
    response.signature.resize(4627);

    auto end = std::chrono::steady_clock::now();
    response.latency = std::chrono::duration_cast<std::chrono::milliseconds>(end - start);

    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_stats.totalSignatures++;
        m_stats.lastSignature = std::chrono::system_clock::now();
    }

    return response;
}

SignerStats RemoteSigner::GetStats() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_stats;
}

IExternalSigner::Capabilities RemoteSigner::GetCapabilities() const {
    Capabilities caps;
    caps.canGenerateKeys = true;
    caps.canImportKeys = true;
    caps.canExportKeys = false;
    caps.canDeleteKeys = true;
    caps.supportsBatchSigning = true;
    caps.supportsMultiSig = true;
    caps.maxKeyCount = 10000;
    return caps;
}

std::string RemoteSigner::HttpRequest(const std::string& method,
                                       const std::string& path,
                                       const std::string& body) {
    // In production: use curl or similar HTTP library
    return "";
}

// ========== AirGappedSigner Implementation ==========

AirGappedSigner::AirGappedSigner(const SignerConfig& config) : m_config(config) {}

AirGappedSigner::~AirGappedSigner() = default;

std::vector<SignerKeyInfo> AirGappedSigner::EnumerateKeys() {
    std::lock_guard<std::mutex> lock(m_mutex);

    std::vector<SignerKeyInfo> keys;
    for (const auto& [id, info] : m_keyCache) {
        keys.push_back(info);
    }
    return keys;
}

std::optional<SignerKeyInfo> AirGappedSigner::GetKeyInfo(const std::string& keyId) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_keyCache.find(keyId);
    if (it == m_keyCache.end()) {
        return std::nullopt;
    }
    return it->second;
}

std::optional<SignerKeyInfo> AirGappedSigner::GenerateKey(
    const std::string& label, const std::string& derivationPath) {
    // Air-gapped device generates keys offline
    return std::nullopt;
}

std::optional<SignerKeyInfo> AirGappedSigner::ImportKey(
    const wallet::CKey& key, const std::string& label) {
    // Can import public key from air-gapped device
    std::lock_guard<std::mutex> lock(m_mutex);

    std::random_device rd;
    std::mt19937_64 gen(rd());
    std::ostringstream oss;
    oss << "airgap_" << std::hex << gen();

    SignerKeyInfo info;
    info.keyId = oss.str();
    info.label = label;
    info.pubKey = key.GetPubKey();
    info.createdAt = std::chrono::system_clock::now();
    info.canSign = true;
    info.canExport = false;

    m_keyCache[info.keyId] = info;
    return info;
}

SignResponse AirGappedSigner::Sign(const SignRequest& request) {
    // Air-gapped signing is asynchronous
    SignResponse response;
    response.success = false;
    response.error = "Air-gapped signing requires manual QR/file exchange";

    // Store pending request
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_pendingRequests[request.keyId] = request;
    }

    return response;
}

SignerStats AirGappedSigner::GetStats() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_stats;
}

IExternalSigner::Capabilities AirGappedSigner::GetCapabilities() const {
    Capabilities caps;
    caps.canGenerateKeys = false;
    caps.canImportKeys = true;  // Import public key
    caps.canExportKeys = false;
    caps.canDeleteKeys = true;
    caps.supportsBatchSigning = false;
    caps.supportsMultiSig = true;
    caps.maxKeyCount = 100;
    return caps;
}

std::string AirGappedSigner::GenerateSignRequestQR(const SignRequest& request) {
    // In production: encode to UR format for animated QR
    std::ostringstream oss;
    oss << "SIGNREQ:" << request.keyId << ":" << request.hash.GetHex();
    return oss.str();
}

std::optional<SignResponse> AirGappedSigner::ParseSignResponseQR(
    const std::string& qrData) {
    // In production: decode UR format
    if (qrData.substr(0, 8) != "SIGNRES:") {
        return std::nullopt;
    }

    SignResponse response;
    response.success = true;
    // Parse signature from QR data
    return response;
}

bool AirGappedSigner::ExportSignRequest(const SignRequest& request,
                                         const std::string& path) {
    std::ofstream file(path);
    if (!file.is_open()) {
        return false;
    }

    file << "{\n";
    file << "  \"type\": \"sign_request\",\n";
    file << "  \"key_id\": \"" << request.keyId << "\",\n";
    file << "  \"hash\": \"" << request.hash.GetHex() << "\"\n";
    file << "}\n";

    return true;
}

std::optional<SignResponse> AirGappedSigner::ImportSignResponse(
    const std::string& path) {
    std::ifstream file(path);
    if (!file.is_open()) {
        return std::nullopt;
    }

    // In production: parse JSON response
    SignResponse response;
    response.success = true;
    return response;
}

// ========== ExternalSignerManager Implementation ==========

ExternalSignerManager& ExternalSignerManager::GetInstance() {
    static ExternalSignerManager instance;
    return instance;
}

ExternalSignerManager::~ExternalSignerManager() {
    Shutdown();
}

void ExternalSignerManager::Initialize(const std::string& dataDir) {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (m_initialized) {
        return;
    }

    m_dataDir = dataDir;
    LoadConfigs();
    m_initialized = true;

    // Auto-connect configured signers
    for (auto& [id, signer] : m_signers) {
        auto configIt = m_configs.find(id);
        if (configIt != m_configs.end() && configIt->second.autoConnect) {
            signer->Connect();
        }
    }

    LOG_INFO(logging::Category::WALLET, "External signer manager initialized");
}

void ExternalSignerManager::Shutdown() {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_initialized) {
        return;
    }

    // Inline disconnect logic to avoid deadlock (DisconnectAll() also acquires m_mutex)
    for (auto& [id, signer] : m_signers) {
        signer->Disconnect();
    }
    SaveConfigs();
    m_signers.clear();
    m_initialized = false;
}

std::shared_ptr<IExternalSigner> ExternalSignerManager::CreateSigner(
    const SignerConfig& config) {
    switch (config.type) {
        case SignerType::HSM:
            return std::make_shared<HSMSigner>(config);
        case SignerType::HARDWARE_WALLET:
            return std::make_shared<HardwareWalletSigner>(config);
        case SignerType::REMOTE_SIGNER:
            return std::make_shared<RemoteSigner>(config);
        case SignerType::AIR_GAPPED:
            return std::make_shared<AirGappedSigner>(config);
    }
    return nullptr;
}

std::string ExternalSignerManager::AddSigner(const SignerConfig& config) {
    std::lock_guard<std::mutex> lock(m_mutex);

    std::ostringstream oss;
    oss << "signer_" << m_nextSignerId++;
    std::string signerId = oss.str();

    auto signer = CreateSigner(config);
    if (!signer) {
        return "";
    }

    m_signers[signerId] = signer;
    m_configs[signerId] = config;

    if (config.autoConnect) {
        signer->Connect();
    }

    AuditLog::GetInstance().LogSuccess(
        AuditCategory::CONFIG_CHANGED, "signer_added", "system",
        {{"signer_id", signerId}, {"name", config.name},
         {"type", std::to_string(static_cast<int>(config.type))}});

    SaveConfigs();
    return signerId;
}

bool ExternalSignerManager::RemoveSigner(const std::string& signerId) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_signers.find(signerId);
    if (it == m_signers.end()) {
        return false;
    }

    it->second->Disconnect();
    m_signers.erase(it);
    m_configs.erase(signerId);

    AuditLog::GetInstance().LogSuccess(
        AuditCategory::CONFIG_CHANGED, "signer_removed", "system",
        {{"signer_id", signerId}});

    SaveConfigs();
    return true;
}

std::shared_ptr<IExternalSigner> ExternalSignerManager::GetSigner(
    const std::string& signerId) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_signers.find(signerId);
    if (it == m_signers.end()) {
        return nullptr;
    }
    return it->second;
}

std::vector<std::pair<std::string, std::shared_ptr<IExternalSigner>>>
ExternalSignerManager::ListSigners() const {
    std::lock_guard<std::mutex> lock(m_mutex);

    std::vector<std::pair<std::string, std::shared_ptr<IExternalSigner>>> result;
    for (const auto& [id, signer] : m_signers) {
        result.emplace_back(id, signer);
    }
    return result;
}

void ExternalSignerManager::ConnectAll() {
    std::lock_guard<std::mutex> lock(m_mutex);

    for (auto& [id, signer] : m_signers) {
        if (signer->GetStatus() == SignerStatus::DISCONNECTED) {
            signer->Connect();
        }
    }
}

void ExternalSignerManager::DisconnectAll() {
    std::lock_guard<std::mutex> lock(m_mutex);

    for (auto& [id, signer] : m_signers) {
        signer->Disconnect();
    }
}

SignResponse ExternalSignerManager::Sign(const std::string& signerId,
                                         const SignRequest& request) {
    std::shared_ptr<IExternalSigner> signer;

    {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto it = m_signers.find(signerId);
        if (it == m_signers.end()) {
            SignResponse response;
            response.error = "Signer not found";
            return response;
        }
        signer = it->second;
    }

    auto response = signer->Sign(request);

    if (m_signCallback) {
        m_signCallback(signerId, response);
    }

    return response;
}

std::vector<std::pair<std::string, SignerKeyInfo>>
ExternalSignerManager::GetAllKeys() const {
    std::lock_guard<std::mutex> lock(m_mutex);

    std::vector<std::pair<std::string, SignerKeyInfo>> allKeys;

    for (const auto& [signerId, signer] : m_signers) {
        auto keys = signer->EnumerateKeys();
        for (const auto& key : keys) {
            allKeys.emplace_back(signerId, key);
        }
    }

    return allKeys;
}

std::string ExternalSignerManager::FindSignerForKey(
    const std::string& keyId) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    for (const auto& [signerId, signer] : m_signers) {
        auto keyInfo = signer->GetKeyInfo(keyId);
        if (keyInfo) {
            return signerId;
        }
    }

    return "";
}

SignResponse ExternalSignerManager::SignAuto(const SignRequest& request) {
    std::string signerId = FindSignerForKey(request.keyId);
    if (signerId.empty()) {
        SignResponse response;
        response.error = "Key not found in any signer";
        return response;
    }

    return Sign(signerId, request);
}

void ExternalSignerManager::SetSignCallback(SignCallback callback) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_signCallback = std::move(callback);
}

void ExternalSignerManager::SetStatusCallback(StatusCallback callback) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_statusCallback = std::move(callback);
}

void ExternalSignerManager::LoadConfigs() {
    std::ifstream file(m_dataDir + "/signers.json");
    if (!file.is_open()) {
        return;
    }
    // Parse JSON and create signers
}

void ExternalSignerManager::SaveConfigs() {
    std::ofstream file(m_dataDir + "/signers.json");
    if (!file.is_open()) {
        return;
    }
    // Serialize configs to JSON
}

} // namespace institutional
