// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <rpc/wallet_bsms.h>

#include <crypto/interface/random.h>
#include <primitives/address.h>
#include <rpc/wallet.h>
#include <storage/chainstate.h>
#include <util/config.h>
#include <util/logging.h>
#include <util/serialize.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <mutex>
#include <sstream>

namespace rpc {

// Defined in blockchain.cpp
extern storage::ChainStateManager* g_chainman;

// ============================================================================
// Session and Plan Management (Global State)
// ============================================================================

static std::mutex g_bsms_mutex;
static std::map<std::string, wallet::bsms::CoordinatorSession> g_coordinator_sessions;
static std::map<std::string, wallet::bsms::SignerSession> g_signer_sessions;

static std::mutex g_recovery_mutex;
static std::unique_ptr<wallet::timelock::RecoveryPlanManager> g_recovery_manager;

// Helper to ensure wallet context
static WalletContext& EnsureWalletContext()
{
    auto* ctx = GetWalletContext();
    if (!ctx || !ctx->IsValid()) {
        throw JSONRPCError(RPCErrorCode::WALLET_NOT_FOUND, "Wallet not loaded");
    }
    return *ctx;
}

// Helper to generate unique session ID
static std::string GenerateSessionId()
{
    uint8_t bytes[16];
    crypto::GetStrongRandomBytes(crypto::MutableByteSpan(bytes, sizeof(bytes)));

    std::ostringstream ss;
    for (size_t i = 0; i < sizeof(bytes); ++i) {
        ss << std::hex << std::setw(2) << std::setfill('0') << static_cast<int>(bytes[i]);
    }
    return ss.str();
}

// Helper to get current time as timestamp
static int64_t GetCurrentTime()
{
    return std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

// ============================================================================
// BIP-129 BSMS Commands Implementation
// ============================================================================

JSONValue bsms_coordinator_init(const JSONRPCRequest& request)
{
    if (request.fHelp || request.paramCount() < 2 || request.paramCount() > 3) {
        throw std::runtime_error(
            "bsms_coordinator_init threshold total_signers ( \"multisig_type\" )\n"
            "\nCreate a new BIP-129 BSMS coordinator session.\n"
            "\nArguments:\n"
            "1. threshold      (numeric, required) Required signatures (k in k-of-n)\n"
            "2. total_signers  (numeric, required) Total signers (n in k-of-n)\n"
            "3. multisig_type  (string, optional, default=\"sortedmulti\") Type of multisig:\n"
            "                  \"sortedmulti\" - sorted multisig\n"
            "                  \"multi\" - standard multisig\n"
            "                  \"wsh\" - witness script hash wrapped\n"
            "\nResult:\n"
            "{\n"
            "  \"session_id\": \"xxx\",    (string) Unique session identifier\n"
            "  \"token\": \"xxx\",         (string) TOKEN for signers (64 hex chars)\n"
            "  \"threshold\": n,           (numeric) Required signatures\n"
            "  \"total_signers\": n,       (numeric) Total signers\n"
            "  \"multisig_type\": \"xxx\", (string) Multisig type\n"
            "  \"status\": \"initialized\" (string) Session status\n"
            "}\n"
            "\nExamples:\n"
            "> intcoin-cli bsms_coordinator_init 2 3\n"
            "> intcoin-cli bsms_coordinator_init 3 5 \"sortedmulti\"\n"
        );
    }

    if (!request.getParam(0).isInt() || !request.getParam(1).isInt()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "threshold and total_signers must be numeric");
    }

    uint32_t threshold = static_cast<uint32_t>(request.getParam(0).getInt());
    uint32_t totalSigners = static_cast<uint32_t>(request.getParam(1).getInt());

    // Validate k-of-n parameters
    if (threshold < 1) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "threshold must be at least 1");
    }
    if (totalSigners < 1) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "total_signers must be at least 1");
    }
    if (threshold > totalSigners) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "threshold cannot exceed total_signers");
    }
    if (totalSigners > 15) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "total_signers cannot exceed 15");
    }

    // Parse multisig type
    wallet::bsms::MultisigType msType = wallet::bsms::MultisigType::SORTED_MULTI;
    std::string typeStr = "sortedmulti";
    if (request.paramCount() >= 3 && request.getParam(2).isString()) {
        typeStr = request.getParam(2).getString();
        if (typeStr == "sortedmulti") {
            msType = wallet::bsms::MultisigType::SORTED_MULTI;
        } else if (typeStr == "multi") {
            msType = wallet::bsms::MultisigType::MULTI;
        } else if (typeStr == "wsh") {
            msType = wallet::bsms::MultisigType::WSH_SORTED_MULTI;
        } else {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
                "Invalid multisig_type. Must be \"sortedmulti\", \"multi\", or \"wsh\"");
        }
    }

    // Create session
    std::lock_guard<std::mutex> lock(g_bsms_mutex);

    std::string sessionId = GenerateSessionId();
    wallet::bsms::CoordinatorSession session;

    if (!session.Initialize(msType, threshold, totalSigners)) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "Failed to initialize coordinator session");
    }

    // Store session
    g_coordinator_sessions[sessionId] = std::move(session);
    const auto& storedSession = g_coordinator_sessions[sessionId];

    // Build result
    JSONObject result;
    result.emplace_back("session_id", JSONValue{sessionId});
    result.emplace_back("token", JSONValue{storedSession.GetToken()});
    result.emplace_back("threshold", JSONValue{static_cast<int64_t>(threshold)});
    result.emplace_back("total_signers", JSONValue{static_cast<int64_t>(totalSigners)});
    result.emplace_back("multisig_type", JSONValue{typeStr});
    result.emplace_back("status", JSONValue{"initialized"});

    return JSONValue{std::move(result)};
}

JSONValue bsms_coordinator_addkey(const JSONRPCRequest& request)
{
    if (request.fHelp || request.paramCount() < 2) {
        throw std::runtime_error(
            "bsms_coordinator_addkey \"session_id\" \"key_record_file\"\n"
            "\nAdd a signer's key record to coordinator session.\n"
            "\nArguments:\n"
            "1. session_id      (string, required) Session identifier\n"
            "2. key_record_file (string, required) Path to key record file\n"
            "\nResult:\n"
            "{\n"
            "  \"session_id\": \"xxx\",     (string) Session identifier\n"
            "  \"keys_received\": n,        (numeric) Number of keys received\n"
            "  \"keys_needed\": n,          (numeric) Keys still needed\n"
            "  \"all_keys_received\": bool, (boolean) True if all keys collected\n"
            "  \"status\": \"xxx\"          (string) Session status\n"
            "}\n"
            "\nExamples:\n"
            "> intcoin-cli bsms_coordinator_addkey \"abc123...\" \"/path/to/signer1.bsms\"\n"
        );
    }

    std::string sessionId = request.getParam(0).getString();
    std::string filePath = request.getParam(1).getString();

    std::lock_guard<std::mutex> lock(g_bsms_mutex);

    // Find session
    auto it = g_coordinator_sessions.find(sessionId);
    if (it == g_coordinator_sessions.end()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Session not found");
    }

    auto& session = it->second;

    // Read key record file
    std::ifstream file(filePath);
    if (!file.is_open()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Cannot open key record file: " + filePath);
    }

    std::stringstream buffer;
    buffer << file.rdbuf();
    std::string content = buffer.str();
    file.close();

    // Check if encrypted (binary .dat file)
    bool encrypted = (filePath.size() >= 4 && filePath.substr(filePath.size() - 4) == ".dat");

    // Try to parse as KeyRecord
    if (encrypted) {
        // For encrypted files, read as binary
        std::ifstream binFile(filePath, std::ios::binary);
        if (!binFile.is_open()) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Cannot open encrypted file");
        }
        std::vector<uint8_t> encryptedData((std::istreambuf_iterator<char>(binFile)),
                                            std::istreambuf_iterator<char>());
        binFile.close();

        if (!session.AddKeyRecord(encryptedData)) {
            throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "Failed to add encrypted key record");
        }
    } else {
        // Parse plaintext key record
        auto keyRecord = wallet::bsms::KeyRecord::FromString(content);
        if (!keyRecord) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid key record format");
        }

        if (!session.AddKeyRecord(*keyRecord)) {
            throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "Failed to add key record");
        }
    }

    // Build result
    const auto& config = session.GetConfig();
    size_t keysReceived = config.keys.size();
    size_t keysNeeded = config.totalSigners - keysReceived;

    JSONObject result;
    result.emplace_back("session_id", JSONValue{sessionId});
    result.emplace_back("keys_received", JSONValue{static_cast<int64_t>(keysReceived)});
    result.emplace_back("keys_needed", JSONValue{static_cast<int64_t>(keysNeeded)});
    result.emplace_back("all_keys_received", JSONValue{session.IsRound1Complete()});

    std::string status = session.IsRound1Complete() ? "keys_collected" : "collecting_keys";
    result.emplace_back("status", JSONValue{status});

    return JSONValue{std::move(result)};
}

JSONValue bsms_coordinator_generate(const JSONRPCRequest& request)
{
    if (request.fHelp || request.paramCount() < 1 || request.paramCount() > 2) {
        throw std::runtime_error(
            "bsms_coordinator_generate \"session_id\" ( \"output_file\" )\n"
            "\nGenerate descriptor record after all keys are collected.\n"
            "\nArguments:\n"
            "1. session_id  (string, required) Session identifier\n"
            "2. output_file (string, optional) Output path for descriptor file\n"
            "\nResult:\n"
            "{\n"
            "  \"session_id\": \"xxx\",    (string) Session identifier\n"
            "  \"descriptor\": \"xxx\",    (string) Output descriptor\n"
            "  \"first_address\": \"xxx\", (string) First receiving address for verification\n"
            "  \"output_file\": \"xxx\",   (string) Path to saved descriptor file (if specified)\n"
            "  \"status\": \"xxx\"         (string) Session status\n"
            "}\n"
            "\nExamples:\n"
            "> intcoin-cli bsms_coordinator_generate \"abc123...\"\n"
            "> intcoin-cli bsms_coordinator_generate \"abc123...\" \"/path/to/output.bsms\"\n"
        );
    }

    std::string sessionId = request.getParam(0).getString();

    std::lock_guard<std::mutex> lock(g_bsms_mutex);

    // Find session
    auto it = g_coordinator_sessions.find(sessionId);
    if (it == g_coordinator_sessions.end()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Session not found");
    }

    auto& session = it->second;

    // Check if all keys are collected
    if (!session.IsRound1Complete()) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR,
            "Not all keys collected. Need " +
            std::to_string(session.GetConfig().totalSigners - session.GetConfig().keys.size()) +
            " more key(s).");
    }

    // Generate descriptor
    auto descRecord = session.GenerateDescriptorRecord();
    if (!descRecord) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "Failed to generate descriptor record");
    }

    // Save to file if specified
    std::string outputFile;
    if (request.paramCount() >= 2 && request.getParam(1).isString()) {
        outputFile = request.getParam(1).getString();

        std::ofstream file(outputFile);
        if (!file.is_open()) {
            throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "Cannot open output file: " + outputFile);
        }
        file << descRecord->ToString();
        file.close();
    }

    // Build result
    JSONObject result;
    result.emplace_back("session_id", JSONValue{sessionId});
    result.emplace_back("descriptor", JSONValue{descRecord->descriptor});
    result.emplace_back("first_address", JSONValue{descRecord->firstAddress});
    if (!outputFile.empty()) {
        result.emplace_back("output_file", JSONValue{outputFile});
    }
    result.emplace_back("status", JSONValue{"descriptor_generated"});

    return JSONValue{std::move(result)};
}

JSONValue bsms_coordinator_status(const JSONRPCRequest& request)
{
    if (request.fHelp || request.paramCount() < 1) {
        throw std::runtime_error(
            "bsms_coordinator_status \"session_id\"\n"
            "\nGet coordinator session status.\n"
            "\nArguments:\n"
            "1. session_id (string, required) Session identifier\n"
            "\nResult:\n"
            "{\n"
            "  \"session_id\": \"xxx\",     (string) Session identifier\n"
            "  \"status\": \"xxx\",         (string) Session status\n"
            "  \"threshold\": n,            (numeric) Required signatures\n"
            "  \"total_signers\": n,        (numeric) Total signers\n"
            "  \"keys_received\": n,        (numeric) Number of keys received\n"
            "  \"signers_confirmed\": n,    (numeric) Number of signers confirmed\n"
            "  \"is_complete\": bool        (boolean) True if setup complete\n"
            "}\n"
            "\nExamples:\n"
            "> intcoin-cli bsms_coordinator_status \"abc123...\"\n"
        );
    }

    std::string sessionId = request.getParam(0).getString();

    std::lock_guard<std::mutex> lock(g_bsms_mutex);

    // Find session
    auto it = g_coordinator_sessions.find(sessionId);
    if (it == g_coordinator_sessions.end()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Session not found");
    }

    const auto& session = it->second;
    const auto& config = session.GetConfig();

    // Get status string
    std::string statusStr;
    switch (session.GetState()) {
        case wallet::bsms::SessionState::INITIALIZED:
            statusStr = "initialized";
            break;
        case wallet::bsms::SessionState::ROUND1_WAITING:
            statusStr = "collecting_keys";
            break;
        case wallet::bsms::SessionState::ROUND1_COMPLETE:
            statusStr = "keys_collected";
            break;
        case wallet::bsms::SessionState::ROUND2_SENT:
            statusStr = "descriptor_sent";
            break;
        case wallet::bsms::SessionState::ROUND2_CONFIRMED:
            statusStr = "confirmed";
            break;
        case wallet::bsms::SessionState::COMPLETE:
            statusStr = "complete";
            break;
        case wallet::bsms::SessionState::FAILED:
            statusStr = "failed";
            break;
        default:
            statusStr = "unknown";
    }

    JSONObject result;
    result.emplace_back("session_id", JSONValue{sessionId});
    result.emplace_back("status", JSONValue{statusStr});
    result.emplace_back("threshold", JSONValue{static_cast<int64_t>(config.threshold)});
    result.emplace_back("total_signers", JSONValue{static_cast<int64_t>(config.totalSigners)});
    result.emplace_back("keys_received", JSONValue{static_cast<int64_t>(config.keys.size())});
    result.emplace_back("signers_confirmed", JSONValue{static_cast<int64_t>(session.GetConfirmedSignerCount())});
    result.emplace_back("is_complete", JSONValue{session.IsComplete()});

    return JSONValue{std::move(result)};
}

JSONValue bsms_signer_init(const JSONRPCRequest& request)
{
    if (request.fHelp || request.paramCount() < 1 || request.paramCount() > 2) {
        throw std::runtime_error(
            "bsms_signer_init \"token\" ( \"key_name\" )\n"
            "\nInitialize signer session with TOKEN from coordinator.\n"
            "\nArguments:\n"
            "1. token    (string, required) TOKEN from coordinator (64 hex chars)\n"
            "2. key_name (string, optional) Human-readable name for this signer's key\n"
            "\nResult:\n"
            "{\n"
            "  \"session_id\": \"xxx\", (string) Session identifier\n"
            "  \"key_name\": \"xxx\",   (string) Signer key name\n"
            "  \"status\": \"xxx\"      (string) Session status\n"
            "}\n"
            "\nExamples:\n"
            "> intcoin-cli bsms_signer_init \"a1b2c3...\" \"Hardware Wallet 1\"\n"
        );
    }

    EnsureWalletContext();

    std::string token = request.getParam(0).getString();
    std::string keyName = "Signer";
    if (request.paramCount() >= 2 && request.getParam(1).isString()) {
        keyName = request.getParam(1).getString();
    }

    // Validate token format (64 hex chars)
    if (token.size() != 64) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "TOKEN must be 64 hex characters");
    }
    for (char c : token) {
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "TOKEN must be hexadecimal");
        }
    }

    std::lock_guard<std::mutex> lock(g_bsms_mutex);

    std::string sessionId = GenerateSessionId();
    wallet::bsms::SignerSession session;

    // Get wallet manager from context for key derivation
    auto& ctx = EnsureWalletContext();
    wallet::WalletManager* walletMgr = ctx.HasManager() ? ctx.manager : nullptr;

    if (!session.Initialize(walletMgr, token)) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "Failed to initialize signer session");
    }

    g_signer_sessions[sessionId] = std::move(session);

    JSONObject result;
    result.emplace_back("session_id", JSONValue{sessionId});
    result.emplace_back("key_name", JSONValue{keyName});
    result.emplace_back("status", JSONValue{"initialized"});

    return JSONValue{std::move(result)};
}

JSONValue bsms_signer_export(const JSONRPCRequest& request)
{
    if (request.fHelp || request.paramCount() < 2 || request.paramCount() > 3) {
        throw std::runtime_error(
            "bsms_signer_export \"session_id\" \"output_file\" ( encrypt )\n"
            "\nExport signer key record to file.\n"
            "\nArguments:\n"
            "1. session_id  (string, required) Session identifier\n"
            "2. output_file (string, required) Output file path\n"
            "3. encrypt     (boolean, optional, default=true) Encrypt with TOKEN\n"
            "\nResult:\n"
            "{\n"
            "  \"session_id\": \"xxx\",  (string) Session identifier\n"
            "  \"output_file\": \"xxx\", (string) Path to exported file\n"
            "  \"encrypted\": bool,      (boolean) Whether file is encrypted\n"
            "  \"fingerprint\": \"xxx\", (string) Key fingerprint\n"
            "  \"status\": \"xxx\"       (string) Session status\n"
            "}\n"
            "\nExamples:\n"
            "> intcoin-cli bsms_signer_export \"abc123...\" \"/path/to/key.bsms\" true\n"
        );
    }

    std::string sessionId = request.getParam(0).getString();
    std::string outputFile = request.getParam(1).getString();
    bool encrypt = true;
    if (request.paramCount() >= 3 && request.getParam(2).isBool()) {
        encrypt = request.getParam(2).getBool();
    }

    std::lock_guard<std::mutex> lock(g_bsms_mutex);

    auto it = g_signer_sessions.find(sessionId);
    if (it == g_signer_sessions.end()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Session not found");
    }

    auto& session = it->second;

    // Generate key record
    auto keyRecord = session.GenerateKeyRecord("Signer", "m/48'/2210'/0'/2'");
    if (!keyRecord) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "Failed to generate key record");
    }

    // Write to file
    if (encrypt) {
        auto encryptedData = session.GetEncryptedKeyRecord();
        std::ofstream file(outputFile, std::ios::binary);
        if (!file.is_open()) {
            throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "Cannot open output file");
        }
        file.write(reinterpret_cast<const char*>(encryptedData.data()), encryptedData.size());
        file.close();
    } else {
        std::ofstream file(outputFile);
        if (!file.is_open()) {
            throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "Cannot open output file");
        }
        file << keyRecord->ToString();
        file.close();
    }

    JSONObject result;
    result.emplace_back("session_id", JSONValue{sessionId});
    result.emplace_back("output_file", JSONValue{outputFile});
    result.emplace_back("encrypted", JSONValue{encrypt});
    result.emplace_back("fingerprint", JSONValue{keyRecord->fingerprint});
    result.emplace_back("status", JSONValue{"key_exported"});

    return JSONValue{std::move(result)};
}

JSONValue bsms_signer_import(const JSONRPCRequest& request)
{
    if (request.fHelp || request.paramCount() < 2 || request.paramCount() > 3) {
        throw std::runtime_error(
            "bsms_signer_import \"session_id\" \"descriptor_file\" ( encrypted )\n"
            "\nImport descriptor from coordinator.\n"
            "\nArguments:\n"
            "1. session_id      (string, required) Session identifier\n"
            "2. descriptor_file (string, required) Path to descriptor file\n"
            "3. encrypted       (boolean, optional, default=true) File is encrypted\n"
            "\nResult:\n"
            "{\n"
            "  \"session_id\": \"xxx\",      (string) Session identifier\n"
            "  \"descriptor\": \"xxx\",      (string) Output descriptor\n"
            "  \"first_address\": \"xxx\",   (string) First address for verification\n"
            "  \"our_key_position\": n,      (numeric) Position of our key (0-indexed)\n"
            "  \"status\": \"xxx\"           (string) Session status\n"
            "}\n"
            "\nExamples:\n"
            "> intcoin-cli bsms_signer_import \"abc123...\" \"/path/to/descriptor.bsms\"\n"
        );
    }

    std::string sessionId = request.getParam(0).getString();
    std::string filePath = request.getParam(1).getString();
    bool encrypted = true;
    if (request.paramCount() >= 3 && request.getParam(2).isBool()) {
        encrypted = request.getParam(2).getBool();
    }

    std::lock_guard<std::mutex> lock(g_bsms_mutex);

    auto it = g_signer_sessions.find(sessionId);
    if (it == g_signer_sessions.end()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Session not found");
    }

    auto& session = it->second;

    // Read file
    if (encrypted) {
        std::ifstream file(filePath, std::ios::binary);
        if (!file.is_open()) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Cannot open descriptor file");
        }
        std::vector<uint8_t> encryptedData((std::istreambuf_iterator<char>(file)),
                                            std::istreambuf_iterator<char>());
        file.close();

        if (!session.ProcessDescriptorRecord(encryptedData)) {
            throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "Failed to process encrypted descriptor");
        }
    } else {
        std::ifstream file(filePath);
        if (!file.is_open()) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Cannot open descriptor file");
        }
        std::stringstream buffer;
        buffer << file.rdbuf();
        file.close();

        auto descRecord = wallet::bsms::DescriptorRecord::FromString(buffer.str());
        if (!descRecord) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid descriptor format");
        }
        // Set descriptor record directly on the session
        if (!session.SetDescriptorRecord(*descRecord)) {
            throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "Failed to set descriptor record");
        }
    }

    const auto& descRecord = session.GetDescriptorRecord();

    // Find our key position in the descriptor
    int keyPosition = session.FindOurKeyPosition();

    JSONObject result;
    result.emplace_back("session_id", JSONValue{sessionId});
    result.emplace_back("descriptor", JSONValue{descRecord.descriptor});
    result.emplace_back("first_address", JSONValue{descRecord.firstAddress});
    result.emplace_back("our_key_position", JSONValue{static_cast<int64_t>(keyPosition)});
    result.emplace_back("status", JSONValue{"descriptor_received"});

    return JSONValue{std::move(result)};
}

JSONValue bsms_signer_confirm(const JSONRPCRequest& request)
{
    if (request.fHelp || request.paramCount() < 1) {
        throw std::runtime_error(
            "bsms_signer_confirm \"session_id\"\n"
            "\nVerify and confirm multisig setup.\n"
            "\nArguments:\n"
            "1. session_id (string, required) Session identifier\n"
            "\nResult:\n"
            "{\n"
            "  \"session_id\": \"xxx\",    (string) Session identifier\n"
            "  \"confirmed\": bool,        (boolean) Whether confirmation succeeded\n"
            "  \"first_address\": \"xxx\", (string) Verified first address\n"
            "  \"status\": \"xxx\"         (string) Session status\n"
            "}\n"
            "\nExamples:\n"
            "> intcoin-cli bsms_signer_confirm \"abc123...\"\n"
        );
    }

    std::string sessionId = request.getParam(0).getString();

    std::lock_guard<std::mutex> lock(g_bsms_mutex);

    auto it = g_signer_sessions.find(sessionId);
    if (it == g_signer_sessions.end()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Session not found");
    }

    auto& session = it->second;

    // Verify and confirm
    if (!session.ConfirmSetup()) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "Failed to confirm setup");
    }

    const auto& descRecord = session.GetDescriptorRecord();

    JSONObject result;
    result.emplace_back("session_id", JSONValue{sessionId});
    result.emplace_back("confirmed", JSONValue{true});
    result.emplace_back("first_address", JSONValue{descRecord.firstAddress});
    result.emplace_back("status", JSONValue{"confirmed"});

    return JSONValue{std::move(result)};
}

// ============================================================================
// BIP-128 Timelock Recovery Commands Implementation
// ============================================================================

// Helper to get or initialize recovery manager
static wallet::timelock::RecoveryPlanManager& EnsureRecoveryManager()
{
    std::lock_guard<std::mutex> lock(g_recovery_mutex);
    if (!g_recovery_manager) {
        // Get data directory from config and create recovery_plans subdirectory
        auto dataDir = util::GetConfig().GetDataDir();
        auto recoveryDir = dataDir / "recovery_plans";

        // Create directory if it doesn't exist
        std::filesystem::create_directories(recoveryDir);

        g_recovery_manager = std::make_unique<wallet::timelock::RecoveryPlanManager>(recoveryDir.string());
        g_recovery_manager->Initialize();
    }
    return *g_recovery_manager;
}

JSONValue recovery_create(const JSONRPCRequest& request)
{
    if (request.fHelp || request.paramCount() < 1 || request.paramCount() > 2) {
        throw std::runtime_error(
            "recovery_create \"recovery_address\" ( timelock_days )\n"
            "\nCreate a new BIP-128 timelock recovery plan.\n"
            "\nArguments:\n"
            "1. recovery_address (string, required) Address to receive funds after recovery\n"
            "2. timelock_days    (numeric, optional, default=90) Days until recovery is possible\n"
            "\nResult:\n"
            "{\n"
            "  \"plan_id\": \"xxx\",          (string) Unique plan identifier\n"
            "  \"status\": \"inactive\",      (string) Plan status\n"
            "  \"recovery_address\": \"xxx\", (string) Recovery destination address\n"
            "  \"timelock_days\": n,          (numeric) Days until recovery\n"
            "  \"alert_txid\": \"xxx\",       (string) Pre-signed alert transaction ID\n"
            "  \"recovery_txid\": \"xxx\",    (string) Pre-signed recovery transaction ID\n"
            "  \"created_at\": n              (numeric) Unix timestamp of creation\n"
            "}\n"
            "\nExamples:\n"
            "> intcoin-cli recovery_create \"int1q...\" 90\n"
        );
    }

    auto& ctx = EnsureWalletContext();

    std::string recoveryAddr = request.getParam(0).getString();
    uint32_t timelockDays = wallet::timelock::DEFAULT_TIMELOCK_DAYS;
    if (request.paramCount() >= 2 && request.getParam(1).isInt()) {
        timelockDays = static_cast<uint32_t>(request.getParam(1).getInt());
    }

    // Validate timelock
    if (timelockDays < 1) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "timelock_days must be at least 1");
    }
    if (timelockDays > 365 * 10) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "timelock_days cannot exceed 10 years");
    }

    // Validate address format
    uint160 hash;
    bool isPubkeyHash;
    if (!DecodeHash160(recoveryAddr, hash, isPubkeyHash)) {
        throw JSONRPCError(RPCErrorCode::INVALID_ADDRESS_OR_KEY, "Invalid recovery address");
    }

    auto& manager = EnsureRecoveryManager();

    // Get current height from chain state
    int currentHeight = 0;
    if (g_chainman) {
        currentHeight = g_chainman->ActiveHeight();
    }

    // Pass wallet manager for UTXO access and signing
    wallet::WalletManager* walletMgr = ctx.HasManager() ? ctx.manager : nullptr;
    auto planId = manager.CreatePlan(walletMgr, recoveryAddr, timelockDays, currentHeight);
    if (!planId) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "Failed to create recovery plan");
    }

    auto plan = manager.LoadPlan(*planId);
    if (!plan) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "Failed to load created plan");
    }

    JSONObject result;
    result.emplace_back("plan_id", JSONValue{*planId});
    result.emplace_back("status", JSONValue{wallet::timelock::GetRecoveryStatusName(plan->status)});
    result.emplace_back("recovery_address", JSONValue{recoveryAddr});
    result.emplace_back("timelock_days", JSONValue{static_cast<int64_t>(timelockDays)});
    result.emplace_back("alert_txid", JSONValue{plan->alertTx.txid.ToString()});
    result.emplace_back("recovery_txid", JSONValue{plan->recoveryTx.txid.ToString()});
    result.emplace_back("created_at", JSONValue{GetCurrentTime()});

    return JSONValue{std::move(result)};
}

JSONValue recovery_list(const JSONRPCRequest& request)
{
    if (request.fHelp) {
        throw std::runtime_error(
            "recovery_list\n"
            "\nList all recovery plans.\n"
            "\nResult:\n"
            "[\n"
            "  {\n"
            "    \"plan_id\": \"xxx\",           (string) Plan identifier\n"
            "    \"status\": \"xxx\",            (string) Plan status\n"
            "    \"recovery_address\": \"xxx\",  (string) Recovery destination\n"
            "    \"timelock_days\": n            (numeric) Timelock period\n"
            "  },\n"
            "  ...\n"
            "]\n"
            "\nExamples:\n"
            "> intcoin-cli recovery_list\n"
        );
    }

    auto& manager = EnsureRecoveryManager();
    auto planIds = manager.ListPlans();

    JSONArray result;
    for (const auto& planId : planIds) {
        auto plan = manager.LoadPlan(planId);
        if (!plan) continue;

        JSONObject planObj;
        planObj.emplace_back("plan_id", JSONValue{planId});
        planObj.emplace_back("status", JSONValue{wallet::timelock::GetRecoveryStatusName(plan->status)});
        planObj.emplace_back("recovery_address", JSONValue{plan->recoveryAddress});
        planObj.emplace_back("timelock_days", JSONValue{static_cast<int64_t>(plan->timelockDays)});

        result.push_back(JSONValue{std::move(planObj)});
    }

    return JSONValue{std::move(result)};
}

JSONValue recovery_info(const JSONRPCRequest& request)
{
    if (request.fHelp || request.paramCount() < 1) {
        throw std::runtime_error(
            "recovery_info \"plan_id\"\n"
            "\nGet recovery plan details.\n"
            "\nArguments:\n"
            "1. plan_id (string, required) Plan identifier\n"
            "\nResult:\n"
            "{\n"
            "  \"plan_id\": \"xxx\",          (string) Plan identifier\n"
            "  \"version\": \"xxx\",          (string) Plan format version\n"
            "  \"status\": \"xxx\",           (string) Plan status\n"
            "  \"recovery_address\": \"xxx\", (string) Recovery destination\n"
            "  \"timelock_days\": n,          (numeric) Timelock period\n"
            "  \"wallet_fingerprint\": \"xxx\",(string) Source wallet fingerprint\n"
            "  \"alert_tx\": {\n"
            "    \"txid\": \"xxx\",           (string) Alert transaction ID\n"
            "    \"size\": n                  (numeric) Transaction size\n"
            "  },\n"
            "  \"recovery_tx\": {\n"
            "    \"txid\": \"xxx\",           (string) Recovery transaction ID\n"
            "    \"locktime\": n,             (numeric) CLTV locktime\n"
            "    \"size\": n                  (numeric) Transaction size\n"
            "  },\n"
            "  \"created_at\": n              (numeric) Creation timestamp\n"
            "}\n"
            "\nExamples:\n"
            "> intcoin-cli recovery_info \"abc123...\"\n"
        );
    }

    std::string planId = request.getParam(0).getString();

    auto& manager = EnsureRecoveryManager();
    auto plan = manager.LoadPlan(planId);
    if (!plan) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Plan not found");
    }

    JSONObject alertTxObj;
    alertTxObj.emplace_back("txid", JSONValue{plan->alertTx.txid.ToString()});
    // Calculate serialized size of the transaction
    size_t alertTxSize = plan->alertTx.tx ? GetSerializeSize(*plan->alertTx.tx) : 0;
    alertTxObj.emplace_back("size", JSONValue{static_cast<int64_t>(alertTxSize)});

    JSONObject recoveryTxObj;
    recoveryTxObj.emplace_back("txid", JSONValue{plan->recoveryTx.txid.ToString()});
    recoveryTxObj.emplace_back("locktime", JSONValue{static_cast<int64_t>(plan->recoveryTx.locktime)});
    size_t recoveryTxSize = plan->recoveryTx.tx ? GetSerializeSize(*plan->recoveryTx.tx) : 0;
    recoveryTxObj.emplace_back("size", JSONValue{static_cast<int64_t>(recoveryTxSize)});

    JSONObject result;
    result.emplace_back("plan_id", JSONValue{plan->planId});
    result.emplace_back("version", JSONValue{plan->version});
    result.emplace_back("status", JSONValue{wallet::timelock::GetRecoveryStatusName(plan->status)});
    result.emplace_back("recovery_address", JSONValue{plan->recoveryAddress});
    result.emplace_back("timelock_days", JSONValue{static_cast<int64_t>(plan->timelockDays)});
    result.emplace_back("wallet_fingerprint", JSONValue{plan->walletFingerprint});
    result.emplace_back("alert_tx", JSONValue{std::move(alertTxObj)});
    result.emplace_back("recovery_tx", JSONValue{std::move(recoveryTxObj)});

    auto createdAt = std::chrono::duration_cast<std::chrono::seconds>(
        plan->createdAt.time_since_epoch()).count();
    result.emplace_back("created_at", JSONValue{createdAt});

    return JSONValue{std::move(result)};
}

JSONValue recovery_trigger(const JSONRPCRequest& request)
{
    if (request.fHelp || request.paramCount() < 1) {
        throw std::runtime_error(
            "recovery_trigger \"plan_id\"\n"
            "\nTrigger alert transaction (start recovery countdown).\n"
            "\nArguments:\n"
            "1. plan_id (string, required) Plan identifier\n"
            "\nResult:\n"
            "{\n"
            "  \"plan_id\": \"xxx\",     (string) Plan identifier\n"
            "  \"alert_txid\": \"xxx\",  (string) Alert transaction ID\n"
            "  \"alert_hex\": \"xxx\",   (string) Raw alert transaction hex\n"
            "  \"status\": \"xxx\",      (string) New plan status\n"
            "  \"message\": \"xxx\"      (string) Instructions\n"
            "}\n"
            "\nExamples:\n"
            "> intcoin-cli recovery_trigger \"abc123...\"\n"
        );
    }

    std::string planId = request.getParam(0).getString();

    auto& manager = EnsureRecoveryManager();

    auto alertTx = manager.TriggerAlert(planId);
    if (!alertTx) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "Failed to trigger alert");
    }

    // Serialize transaction
    DataStream ss;
    ss << **alertTx;
    std::ostringstream hexStream;
    for (size_t i = 0; i < ss.size(); ++i) {
        hexStream << std::hex << std::setw(2) << std::setfill('0')
                  << static_cast<int>(static_cast<uint8_t>(ss.data()[i]));
    }

    auto plan = manager.LoadPlan(planId);

    JSONObject result;
    result.emplace_back("plan_id", JSONValue{planId});
    result.emplace_back("alert_txid", JSONValue{(*alertTx)->GetHash().ToString()});
    result.emplace_back("alert_hex", JSONValue{hexStream.str()});
    result.emplace_back("status", JSONValue{wallet::timelock::GetRecoveryStatusName(
        plan ? plan->status : wallet::timelock::RecoveryStatus::ALERT_PENDING)});
    result.emplace_back("message", JSONValue{
        "Broadcast the alert_hex transaction to start the recovery countdown. "
        "After " + std::to_string(plan ? plan->timelockDays : 90) +
        " days, use recovery_execute to broadcast the recovery transaction."});

    return JSONValue{std::move(result)};
}

JSONValue recovery_execute(const JSONRPCRequest& request)
{
    if (request.fHelp || request.paramCount() < 1) {
        throw std::runtime_error(
            "recovery_execute \"plan_id\"\n"
            "\nExecute recovery (after timelock expires).\n"
            "\nArguments:\n"
            "1. plan_id (string, required) Plan identifier\n"
            "\nResult:\n"
            "{\n"
            "  \"plan_id\": \"xxx\",       (string) Plan identifier\n"
            "  \"recovery_txid\": \"xxx\", (string) Recovery transaction ID\n"
            "  \"recovery_hex\": \"xxx\",  (string) Raw recovery transaction hex\n"
            "  \"status\": \"xxx\",        (string) New plan status\n"
            "  \"message\": \"xxx\"        (string) Instructions\n"
            "}\n"
            "\nExamples:\n"
            "> intcoin-cli recovery_execute \"abc123...\"\n"
        );
    }

    std::string planId = request.getParam(0).getString();

    auto& manager = EnsureRecoveryManager();

    auto recoveryTx = manager.ExecuteRecovery(planId);
    if (!recoveryTx) {
        // Check if timelock hasn't expired
        auto plan = manager.LoadPlan(planId);
        if (plan) {
            auto remaining = plan->GetTimeRemaining(static_cast<uint32_t>(GetCurrentTime()));
            if (remaining.count() > 0) {
                throw JSONRPCError(RPCErrorCode::WALLET_ERROR,
                    "Timelock has not expired. " + std::to_string(remaining.count() / 86400) +
                    " days remaining.");
            }
        }
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR, "Failed to execute recovery");
    }

    // Serialize transaction
    DataStream ss;
    ss << **recoveryTx;
    std::ostringstream hexStream;
    for (size_t i = 0; i < ss.size(); ++i) {
        hexStream << std::hex << std::setw(2) << std::setfill('0')
                  << static_cast<int>(static_cast<uint8_t>(ss.data()[i]));
    }

    auto plan = manager.LoadPlan(planId);

    JSONObject result;
    result.emplace_back("plan_id", JSONValue{planId});
    result.emplace_back("recovery_txid", JSONValue{(*recoveryTx)->GetHash().ToString()});
    result.emplace_back("recovery_hex", JSONValue{hexStream.str()});
    result.emplace_back("status", JSONValue{wallet::timelock::GetRecoveryStatusName(
        plan ? plan->status : wallet::timelock::RecoveryStatus::RECOVERY_READY)});
    result.emplace_back("message", JSONValue{
        "Broadcast the recovery_hex transaction to complete the recovery."});

    return JSONValue{std::move(result)};
}

JSONValue recovery_cancel(const JSONRPCRequest& request)
{
    if (request.fHelp || request.paramCount() < 1) {
        throw std::runtime_error(
            "recovery_cancel \"plan_id\"\n"
            "\nCancel/delete a recovery plan.\n"
            "\nArguments:\n"
            "1. plan_id (string, required) Plan identifier\n"
            "\nResult:\n"
            "{\n"
            "  \"plan_id\": \"xxx\",  (string) Plan identifier\n"
            "  \"deleted\": bool,     (boolean) Whether plan was deleted\n"
            "  \"message\": \"xxx\"   (string) Status message\n"
            "}\n"
            "\nExamples:\n"
            "> intcoin-cli recovery_cancel \"abc123...\"\n"
        );
    }

    std::string planId = request.getParam(0).getString();

    auto& manager = EnsureRecoveryManager();

    // Check plan exists
    auto plan = manager.LoadPlan(planId);
    if (!plan) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Plan not found");
    }

    // Check if plan can be cancelled
    if (!plan->CanCancel()) {
        throw JSONRPCError(RPCErrorCode::WALLET_ERROR,
            "Cannot cancel plan. Alert transaction may have already been broadcast.");
    }

    bool deleted = manager.DeletePlan(planId);

    JSONObject result;
    result.emplace_back("plan_id", JSONValue{planId});
    result.emplace_back("deleted", JSONValue{deleted});
    result.emplace_back("message", JSONValue{
        deleted ? "Plan deleted successfully" : "Failed to delete plan"});

    return JSONValue{std::move(result)};
}

JSONValue recovery_status(const JSONRPCRequest& request)
{
    if (request.fHelp || request.paramCount() < 1) {
        throw std::runtime_error(
            "recovery_status \"plan_id\"\n"
            "\nGet recovery plan status.\n"
            "\nArguments:\n"
            "1. plan_id (string, required) Plan identifier\n"
            "\nResult:\n"
            "{\n"
            "  \"plan_id\": \"xxx\",       (string) Plan identifier\n"
            "  \"status\": \"xxx\",        (string) Current status\n"
            "  \"status_description\": \"xxx\", (string) Status explanation\n"
            "  \"can_trigger\": bool,      (boolean) Whether alert can be triggered\n"
            "  \"can_execute\": bool,      (boolean) Whether recovery can be executed\n"
            "  \"can_cancel\": bool,       (boolean) Whether plan can be cancelled\n"
            "  \"time_remaining\": n,      (numeric) Seconds until recovery possible (-1 if N/A)\n"
            "  \"alert_confirmed\": bool   (boolean) Whether alert tx is confirmed\n"
            "}\n"
            "\nExamples:\n"
            "> intcoin-cli recovery_status \"abc123...\"\n"
        );
    }

    std::string planId = request.getParam(0).getString();

    auto& manager = EnsureRecoveryManager();
    auto plan = manager.LoadPlan(planId);
    if (!plan) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Plan not found");
    }

    // Update status based on current time
    plan->UpdateStatus(0, static_cast<uint32_t>(GetCurrentTime()));

    std::string statusDesc;
    bool canTrigger = false;
    bool canExecute = false;
    bool canCancel = plan->CanCancel();
    bool alertConfirmed = false;
    int64_t timeRemaining = -1;

    switch (plan->status) {
        case wallet::timelock::RecoveryStatus::INACTIVE:
            statusDesc = "Plan created but not triggered. Alert transaction can be broadcast to start countdown.";
            canTrigger = true;
            break;
        case wallet::timelock::RecoveryStatus::ALERT_PENDING:
            statusDesc = "Alert transaction created, waiting for broadcast.";
            canTrigger = true;
            break;
        case wallet::timelock::RecoveryStatus::ALERT_SENT:
            statusDesc = "Alert transaction broadcast, waiting for confirmation.";
            break;
        case wallet::timelock::RecoveryStatus::ALERT_CONFIRMED:
            statusDesc = "Alert confirmed. Timelock countdown in progress.";
            alertConfirmed = true;
            timeRemaining = static_cast<int64_t>(
                plan->GetTimeRemaining(static_cast<uint32_t>(GetCurrentTime())).count());
            break;
        case wallet::timelock::RecoveryStatus::RECOVERY_READY:
            statusDesc = "Timelock expired. Recovery transaction can be broadcast.";
            alertConfirmed = true;
            canExecute = true;
            timeRemaining = 0;
            break;
        case wallet::timelock::RecoveryStatus::CANCELLED:
            statusDesc = "Plan cancelled. Owner moved funds before recovery.";
            canCancel = false;
            break;
        case wallet::timelock::RecoveryStatus::COMPLETED:
            statusDesc = "Recovery completed successfully.";
            canCancel = false;
            break;
    }

    JSONObject result;
    result.emplace_back("plan_id", JSONValue{planId});
    result.emplace_back("status", JSONValue{wallet::timelock::GetRecoveryStatusName(plan->status)});
    result.emplace_back("status_description", JSONValue{statusDesc});
    result.emplace_back("can_trigger", JSONValue{canTrigger});
    result.emplace_back("can_execute", JSONValue{canExecute});
    result.emplace_back("can_cancel", JSONValue{canCancel});
    result.emplace_back("time_remaining", JSONValue{timeRemaining});
    result.emplace_back("alert_confirmed", JSONValue{alertConfirmed});

    return JSONValue{std::move(result)};
}

// ============================================================================
// Registration
// ============================================================================

/**
 * Register BIP-129 BSMS (Bitcoin Secure Multisig Setup) RPC commands.
 * Commands include: bsms_coordinator_init, bsms_coordinator_add_signer,
 * bsms_coordinator_finalize, bsms_signer_init, bsms_signer_get_descriptor,
 * bsms_signer_parse_descriptor, bsms_parse_token.
 */
void RegisterBSMSRPCCommands(RPCServer& server)  // lgtm[cpp/poorly-documented-function]
{
    std::vector<RPCCommand> commands = {
        {
            "bsms_coordinator_init",
            RPCCategory::WALLET,
            "Create new BIP-129 BSMS coordinator session.",
            {
                {"threshold", RPCArg::Type::NUM, RPCArg::Flags::NONE, "Required signatures (k)"},
                {"total_signers", RPCArg::Type::NUM, RPCArg::Flags::NONE, "Total signers (n)"},
                {"multisig_type", RPCArg::Type::STR, RPCArg::Flags::OPT, "Multisig type", "sortedmulti"},
            },
            {RPCResult::Type::OBJ, "session info with TOKEN"},
            {"bsms_coordinator_init 2 3", "bsms_coordinator_init 3 5 \"sortedmulti\""},
            bsms_coordinator_init
        },
        {
            "bsms_coordinator_addkey",
            RPCCategory::WALLET,
            "Add signer key record to coordinator session.",
            {
                {"session_id", RPCArg::Type::STR, RPCArg::Flags::NONE, "Session identifier"},
                {"key_record_file", RPCArg::Type::STR, RPCArg::Flags::NONE, "Path to key record file"},
            },
            {RPCResult::Type::OBJ, "updated session status"},
            {"bsms_coordinator_addkey \"abc123...\" \"/path/to/key.bsms\""},
            bsms_coordinator_addkey
        },
        {
            "bsms_coordinator_generate",
            RPCCategory::WALLET,
            "Generate descriptor record after all keys received.",
            {
                {"session_id", RPCArg::Type::STR, RPCArg::Flags::NONE, "Session identifier"},
                {"output_file", RPCArg::Type::STR, RPCArg::Flags::OPT, "Output file path"},
            },
            {RPCResult::Type::OBJ, "descriptor record info"},
            {"bsms_coordinator_generate \"abc123...\""},
            bsms_coordinator_generate
        },
        {
            "bsms_coordinator_status",
            RPCCategory::WALLET,
            "Get coordinator session status.",
            {
                {"session_id", RPCArg::Type::STR, RPCArg::Flags::NONE, "Session identifier"},
            },
            {RPCResult::Type::OBJ, "session status"},
            {"bsms_coordinator_status \"abc123...\""},
            bsms_coordinator_status
        },
        {
            "bsms_signer_init",
            RPCCategory::WALLET,
            "Initialize signer session with TOKEN.",
            {
                {"token", RPCArg::Type::STR, RPCArg::Flags::NONE, "TOKEN from coordinator (64 hex chars)"},
                {"key_name", RPCArg::Type::STR, RPCArg::Flags::OPT, "Human-readable key name"},
            },
            {RPCResult::Type::OBJ, "session info"},
            {"bsms_signer_init \"a1b2c3...\" \"Hardware Wallet 1\""},
            bsms_signer_init
        },
        {
            "bsms_signer_export",
            RPCCategory::WALLET,
            "Export signer key record to file.",
            {
                {"session_id", RPCArg::Type::STR, RPCArg::Flags::NONE, "Session identifier"},
                {"output_file", RPCArg::Type::STR, RPCArg::Flags::NONE, "Output file path"},
                {"encrypt", RPCArg::Type::BOOL, RPCArg::Flags::OPT, "Encrypt with TOKEN", "true"},
            },
            {RPCResult::Type::OBJ, "export result"},
            {"bsms_signer_export \"abc123...\" \"/path/to/key.bsms\""},
            bsms_signer_export
        },
        {
            "bsms_signer_import",
            RPCCategory::WALLET,
            "Import descriptor from coordinator.",
            {
                {"session_id", RPCArg::Type::STR, RPCArg::Flags::NONE, "Session identifier"},
                {"descriptor_file", RPCArg::Type::STR, RPCArg::Flags::NONE, "Path to descriptor file"},
                {"encrypted", RPCArg::Type::BOOL, RPCArg::Flags::OPT, "File is encrypted", "true"},
            },
            {RPCResult::Type::OBJ, "import result with first address"},
            {"bsms_signer_import \"abc123...\" \"/path/to/desc.bsms\""},
            bsms_signer_import
        },
        {
            "bsms_signer_confirm",
            RPCCategory::WALLET,
            "Verify and confirm multisig setup.",
            {
                {"session_id", RPCArg::Type::STR, RPCArg::Flags::NONE, "Session identifier"},
            },
            {RPCResult::Type::OBJ, "confirmation result"},
            {"bsms_signer_confirm \"abc123...\""},
            bsms_signer_confirm
        },
    };

    server.RegisterCommands(std::move(commands));
}

void RegisterTimelockRecoveryRPCCommands(RPCServer& server)
{
    std::vector<RPCCommand> commands = {
        {
            "recovery_create",
            RPCCategory::WALLET,
            "Create a new BIP-128 timelock recovery plan.",
            {
                {"recovery_address", RPCArg::Type::STR, RPCArg::Flags::NONE, "Recovery destination address"},
                {"timelock_days", RPCArg::Type::NUM, RPCArg::Flags::OPT, "Days until recovery", "90"},
            },
            {RPCResult::Type::OBJ, "plan info"},
            {"recovery_create \"int1q...\" 90"},
            recovery_create
        },
        {
            "recovery_list",
            RPCCategory::WALLET,
            "List all recovery plans.",
            {},
            {RPCResult::Type::ARR, "array of plan summaries"},
            {"recovery_list"},
            recovery_list
        },
        {
            "recovery_info",
            RPCCategory::WALLET,
            "Get recovery plan details.",
            {
                {"plan_id", RPCArg::Type::STR, RPCArg::Flags::NONE, "Plan identifier"},
            },
            {RPCResult::Type::OBJ, "plan details"},
            {"recovery_info \"abc123...\""},
            recovery_info
        },
        {
            "recovery_trigger",
            RPCCategory::WALLET,
            "Trigger alert transaction (start recovery countdown).",
            {
                {"plan_id", RPCArg::Type::STR, RPCArg::Flags::NONE, "Plan identifier"},
            },
            {RPCResult::Type::OBJ, "alert transaction info"},
            {"recovery_trigger \"abc123...\""},
            recovery_trigger
        },
        {
            "recovery_execute",
            RPCCategory::WALLET,
            "Execute recovery (after timelock expires).",
            {
                {"plan_id", RPCArg::Type::STR, RPCArg::Flags::NONE, "Plan identifier"},
            },
            {RPCResult::Type::OBJ, "recovery transaction info"},
            {"recovery_execute \"abc123...\""},
            recovery_execute
        },
        {
            "recovery_cancel",
            RPCCategory::WALLET,
            "Cancel/delete a recovery plan.",
            {
                {"plan_id", RPCArg::Type::STR, RPCArg::Flags::NONE, "Plan identifier"},
            },
            {RPCResult::Type::OBJ, "cancellation result"},
            {"recovery_cancel \"abc123...\""},
            recovery_cancel
        },
        {
            "recovery_status",
            RPCCategory::WALLET,
            "Get recovery plan status.",
            {
                {"plan_id", RPCArg::Type::STR, RPCArg::Flags::NONE, "Plan identifier"},
            },
            {RPCResult::Type::OBJ, "status info"},
            {"recovery_status \"abc123...\""},
            recovery_status
        },
    };

    server.RegisterCommands(std::move(commands));
}

} // namespace rpc
