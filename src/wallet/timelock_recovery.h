// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_WALLET_TIMELOCK_RECOVERY_H
#define INTCOIN_WALLET_TIMELOCK_RECOVERY_H

#include <consensus/amount.h>
#include <primitives/transaction.h>
#include <script/script.h>
#include <wallet/wallet.h>
#include <wallet/walletmanager.h>

#include <chrono>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace wallet {
namespace timelock {

// BIP-128: Timelock Recovery Storage Format version
static constexpr const char* TLR_VERSION = "TLR 1.0";
static constexpr const char* TLR_FILE_EXTENSION = ".tlr";

// Default timelock period (90 days in seconds)
static constexpr uint32_t DEFAULT_TIMELOCK_DAYS = 90;
static constexpr uint32_t SECONDS_PER_DAY = 86400;

// Recovery plan status
enum class RecoveryStatus {
    INACTIVE,       // Plan exists but not triggered
    ALERT_PENDING,  // Alert tx created, not broadcast
    ALERT_SENT,     // Alert tx broadcast, waiting for confirmation
    ALERT_CONFIRMED,// Alert tx confirmed, timelock counting
    RECOVERY_READY, // Timelock expired, recovery can be broadcast
    CANCELLED,      // Owner moved funds, plan cancelled
    COMPLETED       // Recovery tx confirmed
};

/**
 * Get human-readable name for RecoveryStatus.
 */
const char* GetRecoveryStatusName(RecoveryStatus status);

/**
 * Pre-signed alert transaction.
 *
 * Consolidates all UTXOs to a single output (same wallet).
 * This transaction is broadcast when the owner becomes incapacitated,
 * signaling the start of the recovery countdown.
 */
struct AlertTransaction {
    CTransactionRef tx;              // Shared pointer to transaction
    std::vector<uint8_t> signature;  // Dilithium5 signature
    uint256 txid;
    CAmount totalValue{0};           // Total value consolidated
    CAmount fee{0};                  // Transaction fee paid
    size_t inputCount{0};            // Number of UTXOs consolidated

    /**
     * Create alert tx from wallet UTXOs.
     *
     * Consolidates all spendable UTXOs to a single output controlled by
     * the consolidation script. This is the first step of BIP-128 recovery.
     *
     * @param wallet              Wallet to consolidate UTXOs from
     * @param consolidationScript Script to consolidate to (typically same wallet)
     * @param currentHeight       Current blockchain height for spendability checks
     * @return Alert transaction, or nullopt on failure
     */
    static std::optional<AlertTransaction> Create(
        WalletManager* wallet,
        const CScript& consolidationScript,
        int currentHeight);

    /**
     * Estimate fee for alert transaction.
     *
     * @param numInputs     Number of UTXOs to consolidate
     * @param feeRatePerKb  Fee rate per kilobyte
     * @return Estimated fee in base units
     */
    static CAmount EstimateFee(size_t numInputs, CAmount feeRatePerKb = DEFAULT_FEE_PER_KB);

    /**
     * Serialize for storage.
     */
    std::vector<uint8_t> Serialize() const;

    /**
     * Deserialize from storage.
     */
    static std::optional<AlertTransaction> Deserialize(const std::vector<uint8_t>& data);

    /**
     * Validate the transaction structure.
     */
    bool IsValid() const;
};

/**
 * Pre-signed recovery transaction.
 *
 * Sends consolidated funds to recovery address after timelock expires.
 * Uses nLockTime to enforce the delay per BIP-128.
 */
struct RecoveryTransaction {
    CTransactionRef tx;              // Shared pointer to transaction
    std::vector<uint8_t> signature;  // Dilithium5 signature
    uint256 txid;
    uint32_t locktime{0};            // Absolute locktime (Unix timestamp)
    CAmount value{0};                // Value being recovered
    CAmount fee{0};                  // Transaction fee paid

    /**
     * Create recovery tx spending alert tx output.
     *
     * Creates a pre-signed transaction that spends the alert transaction's
     * output to the recovery address after the timelock expires.
     *
     * @param alertTx         The alert transaction this spends
     * @param recoveryAddress Destination address for recovered funds
     * @param timelockDays    Days until recovery is possible
     * @param signingKey      Key to sign with (must match consolidation address)
     * @return Recovery transaction, or nullopt on failure
     */
    static std::optional<RecoveryTransaction> Create(
        const AlertTransaction& alertTx,
        const std::string& recoveryAddress,
        uint32_t timelockDays,
        const CKey& signingKey);

    /**
     * Estimate fee for recovery transaction.
     *
     * @param feeRatePerKb Fee rate per kilobyte
     * @return Estimated fee in base units
     */
    static CAmount EstimateFee(CAmount feeRatePerKb = DEFAULT_FEE_PER_KB);

    /**
     * Check if timelock has expired.
     *
     * @param currentHeight Current blockchain height
     * @param currentTime   Current Unix timestamp
     * @return true if the timelock has passed
     */
    bool IsTimelockExpired(uint32_t currentHeight, uint32_t currentTime) const;

    /**
     * Get seconds remaining until timelock expires.
     *
     * @param currentTime Current Unix timestamp
     * @return Seconds remaining, or 0 if already expired
     */
    int64_t GetSecondsRemaining(int64_t currentTime) const;

    /**
     * Serialize for storage.
     */
    std::vector<uint8_t> Serialize() const;

    /**
     * Deserialize from storage.
     */
    static std::optional<RecoveryTransaction> Deserialize(const std::vector<uint8_t>& data);

    /**
     * Validate the transaction structure.
     */
    bool IsValid() const;
};

/**
 * Complete recovery plan per BIP-128.
 *
 * A recovery plan contains:
 * - Pre-signed alert transaction (consolidates UTXOs)
 * - Pre-signed recovery transaction (sends to recovery address after timelock)
 * - Metadata for tracking plan status
 *
 * Workflow:
 * 1. Owner creates plan with recovery address and timelock period
 * 2. Plan is stored securely (offline, with trusted party, etc.)
 * 3. If owner becomes incapacitated:
 *    a. Trusted party broadcasts alert transaction
 *    b. Wait for timelock to expire
 *    c. Broadcast recovery transaction
 * 4. If owner is still active, they can move funds to cancel the plan
 */
struct RecoveryPlan {
    std::string version;             // "TLR 1.0"
    std::string planId;              // Unique identifier (UUID)
    std::string walletFingerprint;   // Source wallet fingerprint
    std::string recoveryAddress;     // Destination address
    uint32_t timelockDays;           // Timelock period in days
    std::chrono::system_clock::time_point createdAt;

    AlertTransaction alertTx;
    RecoveryTransaction recoveryTx;
    RecoveryStatus status;

    /**
     * Create new recovery plan.
     *
     * Creates a complete BIP-128 recovery plan with:
     * - Alert transaction that consolidates all wallet UTXOs
     * - Recovery transaction that spends to the recovery address after timelock
     *
     * @param wallet          Source wallet
     * @param recoveryAddress Where to send funds after recovery
     * @param timelockDays    Days until recovery is possible (default 90)
     * @param currentHeight   Current blockchain height for spendability checks
     * @return New recovery plan, or nullopt on failure
     */
    static std::optional<RecoveryPlan> Create(
        WalletManager* wallet,
        const std::string& recoveryAddress,
        uint32_t timelockDays,
        int currentHeight);

    /**
     * Update status based on chain state.
     *
     * @param currentHeight Current blockchain height
     * @param currentTime   Current Unix timestamp
     */
    void UpdateStatus(uint32_t currentHeight, uint32_t currentTime);

    /**
     * Check if plan can be cancelled (funds still in wallet).
     */
    bool CanCancel() const;

    /**
     * Get time remaining until recovery is possible.
     *
     * @param currentTime Current Unix timestamp
     * @return Seconds remaining (0 if recovery is ready)
     */
    std::chrono::seconds GetTimeRemaining(uint32_t currentTime) const;

    /**
     * Serialize to BIP-128 format string.
     */
    std::string ToString() const;

    /**
     * Parse from BIP-128 format string.
     */
    static std::optional<RecoveryPlan> FromString(const std::string& str);

    /**
     * Serialize to binary format.
     */
    std::vector<uint8_t> Serialize() const;

    /**
     * Deserialize from binary format.
     */
    static std::optional<RecoveryPlan> Deserialize(const std::vector<uint8_t>& data);

    /**
     * Validate plan integrity.
     */
    bool IsValid() const;

    /**
     * Generate a new unique plan ID.
     */
    static std::string GeneratePlanId();
};

/**
 * Recovery plan storage manager.
 *
 * Handles storage, retrieval, and lifecycle of recovery plans.
 * Plans are stored as individual .tlr files in the data directory.
 */
class RecoveryPlanManager {
public:
    /**
     * Create a recovery plan manager.
     *
     * @param dataDir Directory to store recovery plans
     */
    explicit RecoveryPlanManager(const std::string& dataDir);

    ~RecoveryPlanManager();

    // Non-copyable
    RecoveryPlanManager(const RecoveryPlanManager&) = delete;
    RecoveryPlanManager& operator=(const RecoveryPlanManager&) = delete;

    /**
     * Initialize the manager.
     *
     * Creates the data directory if needed and loads existing plans.
     *
     * @return true on success
     */
    bool Initialize();

    /**
     * Create and store new recovery plan.
     *
     * @param wallet          Source wallet
     * @param recoveryAddress Where to send funds after recovery
     * @param timelockDays    Days until recovery is possible
     * @param currentHeight   Current blockchain height for spendability checks
     * @return Plan ID on success, or nullopt on failure
     */
    std::optional<std::string> CreatePlan(
        WalletManager* wallet,
        const std::string& recoveryAddress,
        uint32_t timelockDays,
        int currentHeight);

    /**
     * Load existing plan by ID.
     *
     * @param planId The plan identifier
     * @return Plan if found, nullopt otherwise
     */
    std::optional<RecoveryPlan> LoadPlan(const std::string& planId);

    /**
     * List all plan IDs.
     *
     * @return Vector of plan identifiers
     */
    std::vector<std::string> ListPlans();

    /**
     * Delete a plan.
     *
     * @param planId Plan to delete
     * @return true if deleted successfully
     */
    bool DeletePlan(const std::string& planId);

    /**
     * Trigger alert (returns alert tx for broadcast).
     *
     * @param planId Plan to trigger
     * @return Alert transaction for broadcast, or nullopt on failure
     */
    std::optional<CTransactionRef> TriggerAlert(const std::string& planId);

    /**
     * Execute recovery (returns recovery tx for broadcast).
     *
     * Only succeeds if timelock has expired.
     *
     * @param planId Plan to execute
     * @return Recovery transaction for broadcast, or nullopt on failure
     */
    std::optional<CTransactionRef> ExecuteRecovery(const std::string& planId);

    /**
     * Get plan status.
     *
     * @param planId Plan to check
     * @return Status, or INACTIVE if plan not found
     */
    RecoveryStatus GetPlanStatus(const std::string& planId);

    /**
     * Update all plan statuses based on current chain state.
     *
     * @param currentHeight Current blockchain height
     * @param currentTime   Current Unix timestamp
     */
    void UpdateAllStatuses(uint32_t currentHeight, uint32_t currentTime);

    /**
     * Export plan to portable format.
     *
     * @param planId Plan to export
     * @return Base64-encoded plan data, or empty on failure
     */
    std::string ExportPlan(const std::string& planId);

    /**
     * Import plan from portable format.
     *
     * @param data Base64-encoded plan data
     * @return Plan ID on success, or nullopt on failure
     */
    std::optional<std::string> ImportPlan(const std::string& data);

private:
    std::string m_dataDir;
    std::map<std::string, RecoveryPlan> m_plans;
    bool m_initialized{false};

    /**
     * Save plan to disk.
     */
    bool SavePlan(const RecoveryPlan& plan);

    /**
     * Get filesystem path for a plan.
     */
    std::string GetPlanPath(const std::string& planId) const;

    /**
     * Load all plans from disk.
     */
    void LoadAllPlans();
};

/**
 * Create a CLTV script for timelock recovery.
 *
 * Script format:
 *   <locktime> OP_CHECKLOCKTIMEVERIFY OP_DROP
 *   <pubkey> OP_CHECKSIG_DILITHIUM
 *
 * @param locktime   Unix timestamp or block height
 * @param pubkey     Recovery address public key
 * @return Script for the recovery output
 */
CScript CreateCLTVScript(uint32_t locktime, const CPubKey& pubkey);

/**
 * Create a standard recovery output script.
 *
 * This is a P2PKH script that pays to the recovery address.
 *
 * @param dest Recovery destination
 * @return Script for the output
 */
CScript CreateRecoveryOutputScript(const CTxDestination& dest);

}  // namespace timelock
}  // namespace wallet

#endif  // INTCOIN_WALLET_TIMELOCK_RECOVERY_H
