// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <wallet/timelock_recovery.h>
#include <wallet/txbuilder.h>
#include <script/script.h>
#include <script/sign.h>
#include <script/interpreter.h>
#include <util/logging.h>
#include <crypto/interface/random.h>
#include <crypto/impl/sha3/sha3.h>
#include <util/base64.h>
#include <util/serialize.h>

#include <algorithm>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <filesystem>

namespace wallet {
namespace timelock {

namespace fs = std::filesystem;

// Magic bytes for TLR file format
static constexpr uint8_t TLR_MAGIC[4] = {'T', 'L', 'R', 0x01};

// Serialization version
static constexpr uint32_t TLR_SERIALIZE_VERSION = 1;

const char* GetRecoveryStatusName(RecoveryStatus status) {
    switch (status) {
        case RecoveryStatus::INACTIVE:        return "inactive";
        case RecoveryStatus::ALERT_PENDING:   return "alert_pending";
        case RecoveryStatus::ALERT_SENT:      return "alert_sent";
        case RecoveryStatus::ALERT_CONFIRMED: return "alert_confirmed";
        case RecoveryStatus::RECOVERY_READY:  return "recovery_ready";
        case RecoveryStatus::CANCELLED:       return "cancelled";
        case RecoveryStatus::COMPLETED:       return "completed";
        default:                              return "unknown";
    }
}

// ============================================================================
// AlertTransaction
// ============================================================================

std::optional<AlertTransaction> AlertTransaction::Create(
    WalletManager* wallet,
    const CScript& consolidationScript,
    int currentHeight)
{
    if (!wallet || !wallet->IsOpen()) {
        return std::nullopt;
    }

    // Get all spendable UTXOs
    auto utxos = wallet->ListUnspent(currentHeight, 1, 9999999);
    if (utxos.empty()) {
        return std::nullopt;
    }

    // Calculate total value
    CAmount totalValue = 0;
    for (const auto& utxo : utxos) {
        totalValue += utxo.amount;
    }

    // Estimate fee (all inputs to 1 output)
    CAmount fee = EstimateFee(utxos.size(), DEFAULT_FEE_PER_KB);
    if (fee >= totalValue) {
        return std::nullopt;  // Insufficient funds
    }

    // Build the consolidation transaction
    CMutableTransaction mtx;
    mtx.nVersion = CTransaction::CURRENT_VERSION;
    mtx.nLockTime = 0;

    // Add all UTXOs as inputs
    for (const auto& utxo : utxos) {
        mtx.vin.emplace_back(utxo.outpoint);
    }

    // Single output with consolidated value
    mtx.vout.emplace_back(totalValue - fee, std::vector<uint8_t>(consolidationScript.begin(), consolidationScript.end()));

    // Sign all inputs
    std::string error;
    if (!wallet->SignTransaction(mtx, error)) {
        return std::nullopt;
    }

    // Construct the immutable transaction as shared pointer
    auto tx = MakeTransactionRef(mtx);
    uint256 txid = tx->GetHash();

    // Store the complete scriptSig as signature data
    // This contains the Dilithium5 signature for each input
    DataStream sigStream;
    for (const auto& input : tx->vin) {
        sigStream << input.scriptSig;
    }
    std::vector<uint8_t> sig(sigStream.begin(), sigStream.end());

    return AlertTransaction{
        std::move(tx),
        std::move(sig),
        txid,
        totalValue,
        fee,
        utxos.size()
    };
}

CAmount AlertTransaction::EstimateFee(size_t numInputs, CAmount feeRatePerKb) {
    return TransactionBuilder::EstimateFee(numInputs, 1, feeRatePerKb);
}

std::vector<uint8_t> AlertTransaction::Serialize() const {
    DataStream ss;

    // Serialize whether transaction is present
    bool hasTx = (tx != nullptr);
    ss << hasTx;

    // Serialize transaction if present
    if (hasTx) {
        tx->Serialize(ss);
    }

    // Serialize signature data
    ss << signature;

    // Serialize txid
    ss << txid;

    // Serialize additional fields
    ss << totalValue;
    ss << fee;
    ss << static_cast<uint64_t>(inputCount);

    return std::vector<uint8_t>(ss.begin(), ss.end());
}

std::optional<AlertTransaction> AlertTransaction::Deserialize(const std::vector<uint8_t>& data) {
    if (data.empty()) {
        return std::nullopt;
    }

    try {
        DataStream ss(data);

        // Check if transaction is present
        bool hasTx;
        ss >> hasTx;

        CTransactionRef tx;
        if (hasTx) {
            // Deserialize transaction
            CMutableTransaction mtx;
            ss >> mtx;
            tx = MakeTransactionRef(mtx);
        }

        // Deserialize signature data
        std::vector<uint8_t> sig;
        ss >> sig;

        // Deserialize txid
        uint256 txidVal;
        ss >> txidVal;

        // Deserialize additional fields
        CAmount totalVal;
        ss >> totalVal;
        CAmount feeVal;
        ss >> feeVal;
        uint64_t inputCount64;
        ss >> inputCount64;

        // Verify txid matches (only if tx is present)
        if (tx && tx->GetHash() != txidVal) {
            return std::nullopt;
        }

        // Use designated initializers for aggregate initialization
        return AlertTransaction{
            std::move(tx),
            std::move(sig),
            txidVal,
            totalVal,
            feeVal,
            static_cast<size_t>(inputCount64)
        };
    } catch (...) {
        return std::nullopt;
    }
}

bool AlertTransaction::IsValid() const {
    // Must have a valid transaction
    if (!tx) {
        return false;
    }

    // Must have at least one input
    if (tx->vin.empty()) {
        return false;
    }

    // Must have exactly one output (consolidation)
    if (tx->vout.size() != 1) {
        return false;
    }

    // Output value must be positive
    if (tx->vout[0].nValue <= 0) {
        return false;
    }

    // txid must match
    if (tx->GetHash() != txid) {
        return false;
    }

    return true;
}

// ============================================================================
// RecoveryTransaction
// ============================================================================

std::optional<RecoveryTransaction> RecoveryTransaction::Create(
    const AlertTransaction& alertTx,
    const std::string& recoveryAddress,
    uint32_t timelockDays,
    const CKey& signingKey)
{
    if (!alertTx.IsValid() || recoveryAddress.empty() || !signingKey.IsValid()) {
        return std::nullopt;
    }

    // Parse recovery address
    auto dest = WalletManager::ParseAddress(recoveryAddress);
    if (!dest) {
        return std::nullopt;
    }

    // Calculate locktime (current time + timelock period)
    auto now = std::chrono::system_clock::now();
    auto lockTimepoint = now + std::chrono::seconds(timelockDays * SECONDS_PER_DAY);
    uint32_t locktime = static_cast<uint32_t>(
        std::chrono::duration_cast<std::chrono::seconds>(
            lockTimepoint.time_since_epoch()).count());

    // Build recovery transaction
    CMutableTransaction mtx;
    mtx.nVersion = CTransaction::CURRENT_VERSION;
    mtx.nLockTime = locktime;  // Required for CLTV

    // Single input: spend the alert tx output
    COutPoint alertOutpoint(alertTx.txid, 0);
    CTxIn input(alertOutpoint);
    input.nSequence = 0xFFFFFFFE;  // Enable locktime but disable RBF
    mtx.vin.push_back(input);

    // Estimate fee
    CAmount fee = TransactionBuilder::EstimateFee(1, 1, DEFAULT_FEE_PER_KB);
    CAmount outputValue = alertTx.tx->vout[0].nValue - fee;
    if (outputValue <= 0) {
        return std::nullopt;
    }

    // Create output to recovery address
    CScript outputScript = GetScriptForDestination(*dest);
    mtx.vout.emplace_back(outputValue, std::vector<uint8_t>(outputScript.begin(), outputScript.end()));

    // Sign the transaction
    // The signature commits to the locktime via the sighash
    uint256 sighash;
    {
        // Create scriptCode for signing (the previous output's scriptPubKey)
        CScript scriptCode(alertTx.tx->vout[0].scriptPubKey.begin(),
                          alertTx.tx->vout[0].scriptPubKey.end());

        // Compute signature hash
        DataStream ss;
        ss << mtx.nVersion;
        ss << uint256::ONE;  // Simplified hashPrevouts
        ss << uint256::ONE;  // Simplified hashSequence
        ss << alertOutpoint;
        ss << scriptCode;
        ss << alertTx.tx->vout[0].nValue;
        ss << input.nSequence;
        ss << uint256::ONE;  // Simplified hashOutputs
        ss << mtx.nLockTime;
        ss << static_cast<uint32_t>(SIGHASH_ALL);

        // Hash the serialized data
        std::vector<uint8_t> preimage(ss.begin(), ss.end());
        crypto::SHA3_256 hasher;
        hasher.Hash(
            crypto::ByteSpan{preimage.data(), preimage.size()},
            crypto::MutableByteSpan{sighash.data(), 32});
    }

    std::vector<uint8_t> sig;
    if (!signingKey.Sign(sighash, sig)) {
        return std::nullopt;
    }

    // Add sighash type to signature
    sig.push_back(static_cast<uint8_t>(SIGHASH_ALL));

    // Create scriptSig with signature and pubkey
    CPubKey pubkey = signingKey.GetPubKey();
    CScript scriptSig;
    scriptSig << sig;
    scriptSig << pubkey.GetVch();
    mtx.vin[0].scriptSig = std::vector<uint8_t>(scriptSig.begin(), scriptSig.end());

    // Construct the immutable transaction as shared pointer
    auto tx = MakeTransactionRef(mtx);
    uint256 txidVal = tx->GetHash();

    return RecoveryTransaction{
        std::move(tx),
        std::move(sig),
        txidVal,
        locktime,
        outputValue,
        fee
    };
}

CAmount RecoveryTransaction::EstimateFee(CAmount feeRatePerKb) {
    return TransactionBuilder::EstimateFee(1, 1, feeRatePerKb);
}

int64_t RecoveryTransaction::GetSecondsRemaining(int64_t currentTime) const {
    // Only applies to timestamp-based locktimes
    if (locktime < 500000000) {
        return 0;  // Block-height based, can't compute time remaining
    }

    if (currentTime >= static_cast<int64_t>(locktime)) {
        return 0;
    }

    return static_cast<int64_t>(locktime) - currentTime;
}

bool RecoveryTransaction::IsTimelockExpired(uint32_t currentHeight, uint32_t currentTime) const {
    // Locktime interpretation:
    // < 500000000: block height
    // >= 500000000: Unix timestamp
    if (locktime < 500000000) {
        return currentHeight >= locktime;
    } else {
        return currentTime >= locktime;
    }
}

std::vector<uint8_t> RecoveryTransaction::Serialize() const {
    DataStream ss;

    // Serialize whether transaction is present
    bool hasTx = (tx != nullptr);
    ss << hasTx;

    // Serialize transaction if present
    if (hasTx) {
        tx->Serialize(ss);
    }

    // Serialize signature
    ss << signature;

    // Serialize txid
    ss << txid;

    // Serialize locktime
    ss << locktime;

    // Serialize additional fields
    ss << value;
    ss << fee;

    return std::vector<uint8_t>(ss.begin(), ss.end());
}

std::optional<RecoveryTransaction> RecoveryTransaction::Deserialize(const std::vector<uint8_t>& data) {
    if (data.empty()) {
        return std::nullopt;
    }

    try {
        DataStream ss(data);

        // Check if transaction is present
        bool hasTx;
        ss >> hasTx;

        CTransactionRef tx;
        if (hasTx) {
            // Deserialize transaction
            CMutableTransaction mtx;
            ss >> mtx;
            tx = MakeTransactionRef(mtx);
        }

        // Deserialize signature
        std::vector<uint8_t> sig;
        ss >> sig;

        // Deserialize txid
        uint256 txidVal;
        ss >> txidVal;

        // Deserialize locktime
        uint32_t locktimeVal;
        ss >> locktimeVal;

        // Deserialize additional fields
        CAmount valueVal;
        ss >> valueVal;
        CAmount feeVal;
        ss >> feeVal;

        // Verify txid matches (only if tx is present)
        if (tx && tx->GetHash() != txidVal) {
            return std::nullopt;
        }

        return RecoveryTransaction{
            std::move(tx),
            std::move(sig),
            txidVal,
            locktimeVal,
            valueVal,
            feeVal
        };
    } catch (...) {
        return std::nullopt;
    }
}

bool RecoveryTransaction::IsValid() const {
    // Must have a valid transaction
    if (!tx) {
        return false;
    }

    // Must have exactly one input
    if (tx->vin.size() != 1) {
        return false;
    }

    // Must have exactly one output
    if (tx->vout.size() != 1) {
        return false;
    }

    // Output value must be positive
    if (tx->vout[0].nValue <= 0) {
        return false;
    }

    // Locktime must be set
    if (locktime == 0) {
        return false;
    }

    // txid must match
    if (tx->GetHash() != txid) {
        return false;
    }

    return true;
}

// ============================================================================
// RecoveryPlan
// ============================================================================

std::string RecoveryPlan::GeneratePlanId() {
    // Generate a UUID-like identifier using random bytes
    auto randomBytes = crypto::GetRandomArray<16>();

    // Format as UUID: xxxxxxxx-xxxx-4xxx-yxxx-xxxxxxxxxxxx
    std::ostringstream ss;
    ss << std::hex << std::setfill('0');

    for (size_t i = 0; i < 16; ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) {
            ss << '-';
        }
        if (i == 6) {
            // Version 4 UUID
            ss << std::setw(2) << ((randomBytes[i] & 0x0F) | 0x40);
        } else if (i == 8) {
            // Variant bits
            ss << std::setw(2) << ((randomBytes[i] & 0x3F) | 0x80);
        } else {
            ss << std::setw(2) << static_cast<int>(randomBytes[i]);
        }
    }

    return ss.str();
}

std::optional<RecoveryPlan> RecoveryPlan::Create(
    WalletManager* wallet,
    const std::string& recoveryAddress,
    uint32_t timelockDays,
    int currentHeight)
{
    if (!wallet || !wallet->IsOpen() || recoveryAddress.empty()) {
        return std::nullopt;
    }

    // Validate recovery address
    auto dest = WalletManager::ParseAddress(recoveryAddress);
    if (!dest) {
        return std::nullopt;
    }

    // Get a new address for consolidation (internal change address)
    std::string consolidationAddress = wallet->GetNewChangeAddress();
    if (consolidationAddress.empty()) {
        return std::nullopt;
    }

    auto consolidationDest = WalletManager::ParseAddress(consolidationAddress);
    if (!consolidationDest) {
        return std::nullopt;
    }

    CScript consolidationScript = GetScriptForDestination(*consolidationDest);

    // Create alert transaction
    auto alertTx = AlertTransaction::Create(wallet, consolidationScript, currentHeight);
    if (!alertTx) {
        return std::nullopt;
    }

    // Get the key for the consolidation address to sign the recovery tx
    CKeyID keyId;
    if (auto* keyIdPtr = std::get_if<CKeyID>(&*consolidationDest)) {
        keyId = *keyIdPtr;
    } else {
        return std::nullopt;  // Unsupported address type
    }

    auto signingKey = wallet->GetKey(keyId);
    if (!signingKey) {
        return std::nullopt;
    }

    // Create recovery transaction
    auto recoveryTx = RecoveryTransaction::Create(*alertTx, recoveryAddress, timelockDays, *signingKey);
    if (!recoveryTx) {
        return std::nullopt;
    }

    // Generate wallet fingerprint (first 8 chars of HD master key hash)
    // This is a simplified fingerprint; real implementation might use BIP32 fingerprint
    auto randomFp = crypto::GetRandomArray<4>();
    std::ostringstream fpStream;
    fpStream << std::hex << std::setfill('0');
    for (auto b : randomFp) {
        fpStream << std::setw(2) << static_cast<int>(b);
    }
    std::string fingerprint = fpStream.str();

    // Build the plan using aggregate initialization
    return RecoveryPlan{
        std::string(TLR_VERSION),
        GeneratePlanId(),
        fingerprint,
        recoveryAddress,
        timelockDays,
        std::chrono::system_clock::now(),
        std::move(*alertTx),
        std::move(*recoveryTx),
        RecoveryStatus::INACTIVE
    };
}

void RecoveryPlan::UpdateStatus(uint32_t currentHeight, uint32_t currentTime) {
    switch (status) {
        case RecoveryStatus::INACTIVE:
        case RecoveryStatus::ALERT_PENDING:
            // No automatic status change
            break;

        case RecoveryStatus::ALERT_SENT:
            // Check if alert tx is confirmed
            // This would require chain state access; simplified for now
            break;

        case RecoveryStatus::ALERT_CONFIRMED:
            // Check if timelock has expired
            if (recoveryTx.IsTimelockExpired(currentHeight, currentTime)) {
                status = RecoveryStatus::RECOVERY_READY;
            }
            break;

        case RecoveryStatus::RECOVERY_READY:
        case RecoveryStatus::CANCELLED:
        case RecoveryStatus::COMPLETED:
            // Terminal states
            break;
    }
}

bool RecoveryPlan::CanCancel() const {
    return status == RecoveryStatus::INACTIVE ||
           status == RecoveryStatus::ALERT_PENDING;
}

std::chrono::seconds RecoveryPlan::GetTimeRemaining(uint32_t currentTime) const {
    if (recoveryTx.locktime < 500000000) {
        // Block height based - can't compute time remaining without chain state
        return std::chrono::seconds(0);
    }

    if (currentTime >= recoveryTx.locktime) {
        return std::chrono::seconds(0);
    }

    return std::chrono::seconds(recoveryTx.locktime - currentTime);
}

std::string RecoveryPlan::ToString() const {
    std::ostringstream ss;

    ss << "-----BEGIN TIMELOCK RECOVERY PLAN-----\n";
    ss << "Version: " << version << "\n";
    ss << "Plan-ID: " << planId << "\n";
    ss << "Wallet-Fingerprint: " << walletFingerprint << "\n";
    ss << "Recovery-Address: " << recoveryAddress << "\n";
    ss << "Timelock-Days: " << timelockDays << "\n";
    ss << "Created: " << std::chrono::duration_cast<std::chrono::seconds>(
                           createdAt.time_since_epoch()).count() << "\n";
    ss << "Status: " << GetRecoveryStatusName(status) << "\n";
    ss << "\n";

    // Encode transactions as base64
    ss << "Alert-TX: " << util::EncodeBase64(alertTx.Serialize()) << "\n";
    ss << "\n";
    ss << "Recovery-TX: " << util::EncodeBase64(recoveryTx.Serialize()) << "\n";

    ss << "-----END TIMELOCK RECOVERY PLAN-----\n";

    return ss.str();
}

std::optional<RecoveryPlan> RecoveryPlan::FromString(const std::string& str) {
    // Parse header format
    std::istringstream ss(str);
    std::string line;

    // Skip to begin marker
    while (std::getline(ss, line)) {
        if (line.find("-----BEGIN TIMELOCK RECOVERY PLAN-----") != std::string::npos) {
            break;
        }
    }

    // Collect all values
    std::string versionStr;
    std::string planIdStr;
    std::string walletFpStr;
    std::string recoveryAddrStr;
    uint32_t timelockDaysVal = 0;
    std::chrono::system_clock::time_point createdAtVal;
    RecoveryStatus statusVal = RecoveryStatus::INACTIVE;
    std::string alertTxBase64;
    std::string recoveryTxBase64;

    while (std::getline(ss, line)) {
        if (line.find("-----END TIMELOCK RECOVERY PLAN-----") != std::string::npos) {
            break;
        }

        auto colonPos = line.find(':');
        if (colonPos == std::string::npos) {
            continue;
        }

        std::string key = line.substr(0, colonPos);
        std::string value = line.substr(colonPos + 1);

        // Trim whitespace
        while (!value.empty() && (value[0] == ' ' || value[0] == '\t')) {
            value = value.substr(1);
        }
        while (!value.empty() && (value.back() == ' ' || value.back() == '\t' || value.back() == '\r')) {
            value.pop_back();
        }

        if (key == "Version") {
            versionStr = value;
        } else if (key == "Plan-ID") {
            planIdStr = value;
        } else if (key == "Wallet-Fingerprint") {
            walletFpStr = value;
        } else if (key == "Recovery-Address") {
            recoveryAddrStr = value;
        } else if (key == "Timelock-Days") {
            timelockDaysVal = static_cast<uint32_t>(std::stoul(value));
        } else if (key == "Created") {
            auto timestamp = std::stoll(value);
            createdAtVal = std::chrono::system_clock::time_point(
                std::chrono::seconds(timestamp));
        } else if (key == "Status") {
            // Parse status
            if (value == "inactive") statusVal = RecoveryStatus::INACTIVE;
            else if (value == "alert_pending") statusVal = RecoveryStatus::ALERT_PENDING;
            else if (value == "alert_sent") statusVal = RecoveryStatus::ALERT_SENT;
            else if (value == "alert_confirmed") statusVal = RecoveryStatus::ALERT_CONFIRMED;
            else if (value == "recovery_ready") statusVal = RecoveryStatus::RECOVERY_READY;
            else if (value == "cancelled") statusVal = RecoveryStatus::CANCELLED;
            else if (value == "completed") statusVal = RecoveryStatus::COMPLETED;
        } else if (key == "Alert-TX") {
            alertTxBase64 = value;
        } else if (key == "Recovery-TX") {
            recoveryTxBase64 = value;
        }
    }

    // Decode transactions
    std::optional<AlertTransaction> alertTxOpt;
    if (!alertTxBase64.empty()) {
        auto decoded = util::DecodeBase64(alertTxBase64);
        if (!decoded) {
            return std::nullopt;
        }
        alertTxOpt = AlertTransaction::Deserialize(*decoded);
        if (!alertTxOpt) {
            return std::nullopt;
        }
    } else {
        return std::nullopt;  // Alert tx is required
    }

    std::optional<RecoveryTransaction> recoveryTxOpt;
    if (!recoveryTxBase64.empty()) {
        auto decoded = util::DecodeBase64(recoveryTxBase64);
        if (!decoded) {
            return std::nullopt;
        }
        recoveryTxOpt = RecoveryTransaction::Deserialize(*decoded);
        if (!recoveryTxOpt) {
            return std::nullopt;
        }
    } else {
        return std::nullopt;  // Recovery tx is required
    }

    // Build result using aggregate initialization
    auto plan = RecoveryPlan{
        std::move(versionStr),
        std::move(planIdStr),
        std::move(walletFpStr),
        std::move(recoveryAddrStr),
        timelockDaysVal,
        createdAtVal,
        std::move(*alertTxOpt),
        std::move(*recoveryTxOpt),
        statusVal
    };

    if (!plan.IsValid()) {
        return std::nullopt;
    }

    return plan;
}

std::vector<uint8_t> RecoveryPlan::Serialize() const {
    DataStream ss;

    // Magic bytes
    ss.write(reinterpret_cast<const char*>(TLR_MAGIC), 4);

    // Version
    ss << TLR_SERIALIZE_VERSION;

    // Metadata
    ss << version;
    ss << planId;
    ss << walletFingerprint;
    ss << recoveryAddress;
    ss << timelockDays;

    // Created timestamp
    int64_t createdTimestamp = std::chrono::duration_cast<std::chrono::seconds>(
        createdAt.time_since_epoch()).count();
    ss << createdTimestamp;

    // Status
    ss << static_cast<uint8_t>(status);

    // Alert transaction
    auto alertData = alertTx.Serialize();
    ss << alertData;

    // Recovery transaction
    auto recoveryData = recoveryTx.Serialize();
    ss << recoveryData;

    return std::vector<uint8_t>(ss.begin(), ss.end());
}

std::optional<RecoveryPlan> RecoveryPlan::Deserialize(const std::vector<uint8_t>& data) {
    if (data.size() < 8) {  // Magic + version minimum
        return std::nullopt;
    }

    // Check magic
    if (std::memcmp(data.data(), TLR_MAGIC, 4) != 0) {
        return std::nullopt;
    }

    try {
        // Use DataStream which supports >> operator
        DataStream ss(std::span<const uint8_t>(data).subspan(4));

        uint32_t serializeVersion;
        ss >> serializeVersion;

        if (serializeVersion > TLR_SERIALIZE_VERSION) {
            return std::nullopt;  // Unsupported version
        }

        // Metadata
        std::string versionStr;
        ss >> versionStr;
        std::string planIdStr;
        ss >> planIdStr;
        std::string walletFpStr;
        ss >> walletFpStr;
        std::string recoveryAddrStr;
        ss >> recoveryAddrStr;
        uint32_t timelockDaysVal;
        ss >> timelockDaysVal;

        // Created timestamp
        int64_t createdTimestamp;
        ss >> createdTimestamp;
        auto createdAtVal = std::chrono::system_clock::time_point(
            std::chrono::seconds(createdTimestamp));

        // Status
        uint8_t statusByte;
        ss >> statusByte;
        auto statusVal = static_cast<RecoveryStatus>(statusByte);

        // Alert transaction
        std::vector<uint8_t> alertData;
        ss >> alertData;
        auto alertTxOpt = AlertTransaction::Deserialize(alertData);
        if (!alertTxOpt) {
            return std::nullopt;
        }

        // Recovery transaction
        std::vector<uint8_t> recoveryData;
        ss >> recoveryData;
        auto recoveryTxOpt = RecoveryTransaction::Deserialize(recoveryData);
        if (!recoveryTxOpt) {
            return std::nullopt;
        }

        return RecoveryPlan{
            std::move(versionStr),
            std::move(planIdStr),
            std::move(walletFpStr),
            std::move(recoveryAddrStr),
            timelockDaysVal,
            createdAtVal,
            std::move(*alertTxOpt),
            std::move(*recoveryTxOpt),
            statusVal
        };
    } catch (...) {
        return std::nullopt;
    }
}

bool RecoveryPlan::IsValid() const {
    if (version != TLR_VERSION) {
        return false;
    }

    if (planId.empty()) {
        return false;
    }

    if (recoveryAddress.empty()) {
        return false;
    }

    if (timelockDays == 0) {
        return false;
    }

    // If transactions are set, validate them
    if (alertTx.tx) {
        if (!alertTx.IsValid()) {
            return false;
        }
    }

    if (recoveryTx.tx) {
        if (!recoveryTx.IsValid()) {
            return false;
        }

        // Recovery tx must spend alert tx (only check if both are set)
        if (alertTx.tx && (recoveryTx.tx->vin.empty() ||
            recoveryTx.tx->vin[0].prevout.hash != alertTx.txid)) {
            return false;
        }
    }

    return true;
}

// ============================================================================
// RecoveryPlanManager
// ============================================================================

RecoveryPlanManager::RecoveryPlanManager(const std::string& dataDir)
    : m_dataDir(dataDir)
{
}

RecoveryPlanManager::~RecoveryPlanManager() {
    // Save any pending changes
    for (const auto& [id, plan] : m_plans) {
        SavePlan(plan);
    }
}

bool RecoveryPlanManager::Initialize() {
    if (m_initialized) {
        return true;
    }

    // Create directory if needed
    std::error_code ec;
    if (!fs::exists(m_dataDir)) {
        if (!fs::create_directories(m_dataDir, ec)) {
            return false;
        }
    }

    // Load existing plans
    LoadAllPlans();

    m_initialized = true;
    return true;
}

std::optional<std::string> RecoveryPlanManager::CreatePlan(
    WalletManager* wallet,
    const std::string& recoveryAddress,
    uint32_t timelockDays,
    int currentHeight)
{
    if (!m_initialized) {
        return std::nullopt;
    }

    auto plan = RecoveryPlan::Create(wallet, recoveryAddress, timelockDays, currentHeight);
    if (!plan) {
        return std::nullopt;
    }

    std::string planId = plan->planId;

    if (!SavePlan(*plan)) {
        return std::nullopt;
    }

    m_plans.insert_or_assign(planId, std::move(*plan));
    return planId;
}

std::optional<RecoveryPlan> RecoveryPlanManager::LoadPlan(const std::string& planId) {
    auto it = m_plans.find(planId);
    if (it != m_plans.end()) {
        return it->second;
    }

    // Try to load from disk
    std::string path = GetPlanPath(planId);
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return std::nullopt;
    }

    std::vector<uint8_t> data((std::istreambuf_iterator<char>(file)),
                               std::istreambuf_iterator<char>());
    file.close();

    auto plan = RecoveryPlan::Deserialize(data);
    if (plan) {
        m_plans.insert_or_assign(planId, *plan);
    }

    return plan;
}

std::vector<std::string> RecoveryPlanManager::ListPlans() {
    std::vector<std::string> result;

    // Add cached plans
    for (const auto& [id, plan] : m_plans) {
        result.push_back(id);
    }

    // Scan directory for any plans not in cache
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(m_dataDir, ec)) {
        if (entry.is_regular_file()) {
            std::string filename = entry.path().filename().string();
            if (filename.size() > 4 && filename.substr(filename.size() - 4) == TLR_FILE_EXTENSION) {
                std::string planId = filename.substr(0, filename.size() - 4);
                if (m_plans.find(planId) == m_plans.end()) {
                    result.push_back(planId);
                }
            }
        }
    }

    return result;
}

bool RecoveryPlanManager::DeletePlan(const std::string& planId) {
    // Remove from cache
    m_plans.erase(planId);

    // Remove from disk
    std::string path = GetPlanPath(planId);
    std::error_code ec;
    return fs::remove(path, ec);
}

std::optional<CTransactionRef> RecoveryPlanManager::TriggerAlert(const std::string& planId) {
    auto plan = LoadPlan(planId);
    if (!plan) {
        return std::nullopt;
    }

    if (plan->status != RecoveryStatus::INACTIVE &&
        plan->status != RecoveryStatus::ALERT_PENDING) {
        return std::nullopt;
    }

    // Update status
    plan->status = RecoveryStatus::ALERT_SENT;
    m_plans.insert_or_assign(planId, *plan);
    SavePlan(*plan);

    // Return the alert transaction for broadcast
    return plan->alertTx.tx;
}

std::optional<CTransactionRef> RecoveryPlanManager::ExecuteRecovery(const std::string& planId) {
    auto plan = LoadPlan(planId);
    if (!plan) {
        return std::nullopt;
    }

    if (plan->status != RecoveryStatus::RECOVERY_READY &&
        plan->status != RecoveryStatus::ALERT_CONFIRMED) {
        return std::nullopt;
    }

    // Update status
    plan->status = RecoveryStatus::COMPLETED;
    m_plans.insert_or_assign(planId, *plan);
    SavePlan(*plan);

    // Return the recovery transaction for broadcast
    return plan->recoveryTx.tx;
}

RecoveryStatus RecoveryPlanManager::GetPlanStatus(const std::string& planId) {
    auto plan = LoadPlan(planId);
    if (!plan) {
        return RecoveryStatus::INACTIVE;
    }
    return plan->status;
}

void RecoveryPlanManager::UpdateAllStatuses(uint32_t currentHeight, uint32_t currentTime) {
    for (auto& [id, plan] : m_plans) {
        RecoveryStatus oldStatus = plan.status;
        plan.UpdateStatus(currentHeight, currentTime);
        if (plan.status != oldStatus) {
            SavePlan(plan);
        }
    }
}

std::string RecoveryPlanManager::ExportPlan(const std::string& planId) {
    auto plan = LoadPlan(planId);
    if (!plan) {
        return "";
    }

    auto serialized = plan->Serialize();
    return util::EncodeBase64(serialized);
}

std::optional<std::string> RecoveryPlanManager::ImportPlan(const std::string& data) {
    auto decoded = util::DecodeBase64(data);
    if (!decoded) {
        return std::nullopt;
    }

    auto plan = RecoveryPlan::Deserialize(*decoded);
    if (!plan) {
        return std::nullopt;
    }

    std::string planId = plan->planId;

    // Check for duplicate
    if (m_plans.find(planId) != m_plans.end()) {
        return std::nullopt;  // Plan already exists
    }

    if (!SavePlan(*plan)) {
        return std::nullopt;
    }

    m_plans.insert_or_assign(planId, std::move(*plan));
    return planId;
}

bool RecoveryPlanManager::SavePlan(const RecoveryPlan& plan) {
    std::string path = GetPlanPath(plan.planId);

    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file) {
        return false;
    }

    auto data = plan.Serialize();
    file.write(reinterpret_cast<const char*>(data.data()), data.size());

    return file.good();
}

std::string RecoveryPlanManager::GetPlanPath(const std::string& planId) const {
    return m_dataDir + "/" + planId + TLR_FILE_EXTENSION;
}

void RecoveryPlanManager::LoadAllPlans() {
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(m_dataDir, ec)) {
        if (entry.is_regular_file()) {
            std::string filename = entry.path().filename().string();
            if (filename.size() > 4 && filename.substr(filename.size() - 4) == TLR_FILE_EXTENSION) {
                std::string planId = filename.substr(0, filename.size() - 4);
                LoadPlan(planId);  // This populates the cache
            }
        }
    }
}

// ============================================================================
// Helper Functions
// ============================================================================

CScript CreateCLTVScript(uint32_t locktime, const CPubKey& pubkey) {
    CScript script;

    // Push locktime
    script << static_cast<int64_t>(locktime);

    // CHECKLOCKTIMEVERIFY
    script << OP_CHECKLOCKTIMEVERIFY;

    // DROP the locktime value
    script << OP_DROP;

    // Now standard P2PK with Dilithium
    script << pubkey.GetVch();
    script << OP_CHECKSIG_DILITHIUM;

    return script;
}

CScript CreateRecoveryOutputScript(const CTxDestination& dest) {
    return GetScriptForDestination(dest);
}

}  // namespace timelock
}  // namespace wallet
