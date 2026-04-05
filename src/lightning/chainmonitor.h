// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_LIGHTNING_CHAINMONITOR_H
#define INTCOIN_LIGHTNING_CHAINMONITOR_H

#include <lightning/channel.h>
#include <lightning/commitment.h>
#include <consensus/amount.h>
#include <primitives/block.h>
#include <primitives/transaction.h>
#include <primitives/uint256.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <thread>
#include <vector>

namespace lightning {

/**
 * BOLT #5: On-chain transaction handling.
 *
 * This module implements:
 * - Monitoring blockchain for channel-related transactions
 * - HTLC timeout/success transaction building
 * - Fee bumping via CPFP (anchor outputs) and RBF
 * - Deadline tracking for time-sensitive operations
 */

// ============================================================================
// Deadline Types
// ============================================================================

/**
 * Types of on-chain deadlines.
 */
enum class DeadlineType {
    HTLC_TIMEOUT,           // Must claim before CLTV expires (outgoing HTLC)
    HTLC_SUCCESS,           // Should claim ASAP (incoming HTLC with preimage)
    COMMITMENT_BROADCAST,   // Force-close commitment must be broadcast
    PENALTY_CLAIM,          // Penalty transaction for breach
    ANCHOR_SPEND,           // CPFP anchor output
    DELAYED_OUTPUT,         // CSV-locked output from commitment
    REVOKED_OUTPUT          // Output from revoked commitment
};

/**
 * Urgency level for deadline handling.
 */
enum class DeadlineUrgency {
    LOW,        // >144 blocks remaining (24+ hours)
    MEDIUM,     // 36-144 blocks (6-24 hours)
    HIGH,       // 6-36 blocks (1-6 hours)
    CRITICAL    // <6 blocks (<1 hour)
};

/**
 * On-chain deadline to track.
 */
struct ChainDeadline {
    DeadlineType type;
    ChannelId channel_id;
    uint256 txid;               // Transaction containing the output
    uint32_t vout;              // Output index
    uint32_t deadline_height;   // Block height deadline
    CAmount amount;             // Output amount

    // For HTLCs
    std::optional<uint256> payment_hash;
    std::optional<uint256> preimage;
    std::optional<uint64_t> htlc_id;

    // For delayed outputs
    uint16_t csv_delay{0};

    // Tracking
    int64_t created_time{0};
    bool resolved{false};
    std::optional<uint256> resolution_txid;

    /**
     * Get blocks remaining until deadline.
     */
    int32_t GetBlocksRemaining(uint32_t current_height) const {
        if (current_height >= deadline_height) return 0;
        return static_cast<int32_t>(deadline_height - current_height);
    }

    /**
     * Get urgency level.
     */
    DeadlineUrgency GetUrgency(uint32_t current_height) const {
        int32_t blocks = GetBlocksRemaining(current_height);
        if (blocks < 6) return DeadlineUrgency::CRITICAL;
        if (blocks < 36) return DeadlineUrgency::HIGH;
        if (blocks < 144) return DeadlineUrgency::MEDIUM;
        return DeadlineUrgency::LOW;
    }
};

// ============================================================================
// Fee Bumping
// ============================================================================

/**
 * Fee bumping strategy.
 */
enum class FeeBumpStrategy {
    NONE,           // No fee bumping needed
    CPFP_ANCHOR,    // Child-pays-for-parent via anchor output
    RBF,            // Replace-by-fee (if original supports it)
    CPFP_OUTPUT     // CPFP via any spendable output
};

/**
 * Fee estimation target.
 */
enum class FeeTarget {
    BACKGROUND,     // Low priority (1008 blocks)
    NORMAL,         // Normal priority (6 blocks)
    HIGH_PRIORITY,  // High priority (2 blocks)
    URGENT          // Urgent (next block)
};

/**
 * Fee bump request.
 */
struct FeeBumpRequest {
    uint256 txid;                   // Transaction to bump
    ChannelId channel_id;           // Channel owning the transaction
    FeeBumpStrategy strategy;
    FeeTarget target;
    CAmount current_fee;
    CAmount target_fee;

    // For CPFP
    std::optional<COutPoint> anchor_outpoint;
    std::optional<CScript> anchor_script;
    std::optional<CScript> change_script;  // Destination for change

    // Result
    bool success{false};
    std::optional<uint256> bumped_txid;
    std::string error;

    // For RBF: replacement transaction (needs signing)
    std::optional<CTransaction> replacement_tx;
    CAmount new_fee{0};
};

/**
 * Tracked transaction for fee bumping.
 */
struct TrackedTransaction {
    CTransactionRef tx;
    ChannelId channel_id;
    CAmount fee;
    int64_t timestamp;
    bool confirmed{false};
    uint32_t confirmed_height{0};  // Block height where tx was confirmed
};

/**
 * Fee estimator interface.
 */
class FeeEstimator {
public:
    virtual ~FeeEstimator() = default;

    /**
     * Get fee rate for target.
     * @return Fee rate in int/vB
     */
    virtual CAmount GetFeeRate(FeeTarget target) const = 0;

    /**
     * Get minimum relay fee.
     */
    virtual CAmount GetMinRelayFee() const = 0;

    /**
     * Get current mempool minimum fee.
     */
    virtual CAmount GetMempoolMinFee() const = 0;
};

/**
 * Simple fee estimator with hardcoded rates.
 */
class SimpleFeeEstimator : public FeeEstimator {
public:
    CAmount GetFeeRate(FeeTarget target) const override {
        switch (target) {
            case FeeTarget::BACKGROUND: return 1;    // 1 int/vB
            case FeeTarget::NORMAL:     return 5;    // 5 int/vB
            case FeeTarget::HIGH_PRIORITY: return 20; // 20 int/vB
            case FeeTarget::URGENT:     return 50;   // 50 int/vB
        }
        return 5;
    }

    CAmount GetMinRelayFee() const override { return 1; }
    CAmount GetMempoolMinFee() const override { return 1; }
};

// ============================================================================
// Transaction Builders
// ============================================================================

/**
 * HTLC timeout transaction builder.
 *
 * Builds transactions to claim timed-out outgoing HTLCs.
 */
class HtlcTimeoutBuilder {
public:
    /**
     * Build HTLC timeout transaction.
     *
     * @param htlc_output The HTLC output to spend
     * @param local_key Local HTLC key
     * @param revocation_pubkey Revocation public key
     * @param cltv_expiry CLTV timeout value
     * @param to_self_delay CSV delay for output
     * @param fee Fee amount
     * @param destination Output script for claimed funds
     * @return Signed timeout transaction
     */
    static std::optional<CTransaction> Build(
        const COutPoint& htlc_output,
        const wallet::CKey& local_key,
        const wallet::CPubKey& revocation_pubkey,
        uint32_t cltv_expiry,
        uint16_t to_self_delay,
        CAmount amount,
        CAmount fee,
        const CScript& destination);

    /**
     * Build second-stage transaction to sweep delayed output.
     */
    static std::optional<CTransaction> BuildSecondStage(
        const COutPoint& delayed_output,
        const wallet::CKey& delayed_key,
        uint16_t csv_delay,
        CAmount amount,
        CAmount fee,
        const CScript& destination);
};

/**
 * HTLC success transaction builder.
 *
 * Builds transactions to claim incoming HTLCs with preimage.
 */
class HtlcSuccessBuilder {
public:
    /**
     * Build HTLC success transaction.
     *
     * @param htlc_output The HTLC output to spend
     * @param local_key Local HTLC key
     * @param revocation_pubkey Revocation public key
     * @param preimage Payment preimage
     * @param to_self_delay CSV delay for output
     * @param fee Fee amount
     * @param destination Output script for claimed funds
     * @return Signed success transaction
     */
    static std::optional<CTransaction> Build(
        const COutPoint& htlc_output,
        const wallet::CKey& local_key,
        const wallet::CPubKey& revocation_pubkey,
        const uint256& preimage,
        uint16_t to_self_delay,
        CAmount amount,
        CAmount fee,
        const CScript& destination);
};

/**
 * Anchor output CPFP builder.
 *
 * Builds child transactions to bump parent fee via anchor outputs.
 */
class AnchorCpfpBuilder {
public:
    /**
     * Build CPFP transaction using anchor output.
     *
     * @param anchor_output The anchor output to spend
     * @param anchor_key Key to spend anchor
     * @param parent_txid Parent transaction to bump
     * @param parent_fee Current parent fee
     * @param target_package_fee Target total package fee
     * @param change_script Script for any change
     * @return CPFP transaction
     */
    static std::optional<CTransaction> Build(
        const COutPoint& anchor_output,
        const wallet::CKey& anchor_key,
        const uint256& parent_txid,
        CAmount parent_fee,
        CAmount target_package_fee,
        const CScript& change_script);

    /**
     * Calculate required child fee for target package feerate.
     *
     * @param parent_size Parent transaction size in vbytes
     * @param parent_fee Current parent fee
     * @param child_size Estimated child size in vbytes
     * @param target_feerate Target package feerate in int/vB
     * @return Required child fee
     */
    static CAmount CalculateChildFee(
        size_t parent_size,
        CAmount parent_fee,
        size_t child_size,
        CAmount target_feerate);
};

/**
 * Penalty transaction builder.
 *
 * Builds transactions to claim all outputs from a revoked commitment.
 */
class PenaltyBuilder {
public:
    /**
     * Build penalty transaction to sweep all revoked outputs.
     *
     * @param revoked_tx The revoked commitment transaction
     * @param revocation_key Key derived from revocation secret
     * @param local_delayed_key Their delayed payment key
     * @param fee Fee amount
     * @param destination Output script for swept funds
     * @return Penalty transaction
     */
    static std::optional<CTransaction> Build(
        const CTransaction& revoked_tx,
        const wallet::CKey& revocation_key,
        const wallet::CPubKey& local_delayed_key,
        CAmount fee,
        const CScript& destination);

    /**
     * Build penalty for a single HTLC output.
     */
    static std::optional<CTransaction> BuildHtlcPenalty(
        const COutPoint& htlc_output,
        const wallet::CKey& revocation_key,
        CAmount amount,
        CAmount fee,
        const CScript& destination);
};

// ============================================================================
// Chain Monitor
// ============================================================================

/**
 * Chain event types.
 */
enum class ChainEventType {
    FUNDING_CONFIRMED,      // Funding transaction confirmed
    FUNDING_SPENT,          // Funding output spent (channel closed)
    COMMITMENT_CONFIRMED,   // Commitment transaction confirmed
    HTLC_TIMEOUT_CONFIRMED, // HTLC timeout transaction confirmed
    HTLC_SUCCESS_CONFIRMED, // HTLC success transaction confirmed
    REVOKED_BROADCAST,      // Revoked commitment broadcast detected
    PENALTY_CONFIRMED,      // Penalty transaction confirmed
    REORG_DETECTED          // Block reorganization detected
};

/**
 * Chain event notification.
 */
struct ChainEvent {
    ChainEventType type;
    ChannelId channel_id;
    uint256 txid;
    uint32_t block_height;
    uint32_t confirmations;
    std::optional<uint256> related_txid;  // e.g., spending tx
    std::string message;
};

using ChainEventCallback = std::function<void(const ChainEvent&)>;

/**
 * Output to monitor on-chain.
 */
struct MonitoredOutput {
    COutPoint outpoint;
    ChannelId channel_id;
    CScript script;
    CAmount amount;

    enum class Type {
        FUNDING,            // 2-of-2 funding output
        TO_LOCAL,           // Our balance in commitment
        TO_REMOTE,          // Their balance in commitment
        HTLC_OFFERED,       // Outgoing HTLC
        HTLC_RECEIVED,      // Incoming HTLC
        ANCHOR_LOCAL,       // Our anchor output
        ANCHOR_REMOTE       // Their anchor output
    } type;

    // Additional data for HTLCs
    std::optional<uint256> payment_hash;
    std::optional<uint32_t> cltv_expiry;

    // Tracking
    bool spent{false};
    std::optional<uint256> spending_txid;
    std::optional<uint32_t> spent_height;
};

/**
 * Chain monitor for Lightning channels.
 *
 * Monitors the blockchain for:
 * - Funding transaction confirmations
 * - Channel close transactions
 * - HTLC resolutions
 * - Revoked commitment broadcasts
 */
class SweepManager;  // Forward declaration

class ChainMonitor {
public:
    ChainMonitor();
    ~ChainMonitor();

    /**
     * Start monitoring.
     */
    void Start();

    /**
     * Stop monitoring.
     */
    void Stop();

    /**
     * Set fee estimator.
     */
    void SetFeeEstimator(std::shared_ptr<FeeEstimator> estimator) {
        m_fee_estimator = std::move(estimator);
    }

    /**
     * Get fee estimator.
     */
    const FeeEstimator& GetFeeEstimator() const {
        static SimpleFeeEstimator default_estimator;
        if (m_fee_estimator) {
            return *m_fee_estimator;
        }
        return default_estimator;
    }

    /**
     * Get current chain height.
     */
    uint32_t GetCurrentHeight() const { return m_current_height; }

    /**
     * Callback for signing anchor transactions.
     * Takes: channel_id, anchor_outpoint, transaction to sign
     * Returns: signed transaction or nullopt on failure
     */
    using AnchorSignCallback = std::function<std::optional<CTransactionRef>(
        const ChannelId& channel_id,
        const COutPoint& anchor_outpoint,
        const CMutableTransaction& mtx)>;

    /**
     * Callback for broadcasting transactions.
     */
    using BroadcastCallback = std::function<bool(const CTransaction& tx)>;

    /**
     * Set anchor signing callback.
     */
    void SetAnchorSignCallback(AnchorSignCallback callback) {
        m_anchor_sign_callback = std::move(callback);
    }

    /**
     * Set broadcast callback.
     */
    void SetBroadcastCallback(BroadcastCallback callback) {
        m_broadcast_callback = std::move(callback);
    }

    /**
     * Set sweep manager for automatic sweep broadcasting.
     */
    void SetSweepManager(SweepManager* mgr) {
        m_sweep_manager = mgr;
    }

    /**
     * Set destination script for automatic sweeps.
     */
    void SetSweepDestination(const CScript& script) {
        m_sweep_destination = script;
    }

    /**
     * Subscribe to chain events.
     */
    void Subscribe(ChainEventCallback callback);

    // ========================================================================
    // Output Monitoring
    // ========================================================================

    /**
     * Start monitoring a channel's funding output.
     */
    void WatchFundingOutput(
        const ChannelId& channel_id,
        const COutPoint& funding_outpoint,
        const CScript& funding_script,
        CAmount amount);

    /**
     * Watch commitment transaction outputs.
     */
    void WatchCommitmentOutputs(
        const ChannelId& channel_id,
        const CTransaction& commitment_tx,
        const std::vector<MonitoredOutput>& outputs);

    /**
     * Stop watching a channel.
     */
    void UnwatchChannel(const ChannelId& channel_id);

    /**
     * Get all monitored outputs for a channel.
     */
    std::vector<MonitoredOutput> GetChannelOutputs(const ChannelId& channel_id) const;

    // ========================================================================
    // Deadline Management
    // ========================================================================

    /**
     * Add a deadline to track.
     */
    void AddDeadline(const ChainDeadline& deadline);

    /**
     * Remove a deadline (resolved or cancelled).
     */
    void RemoveDeadline(const ChannelId& channel_id, const uint256& txid, uint32_t vout);

    /**
     * Get all pending deadlines.
     */
    std::vector<ChainDeadline> GetPendingDeadlines() const;

    /**
     * Get deadlines by urgency.
     */
    std::vector<ChainDeadline> GetDeadlinesByUrgency(
        DeadlineUrgency min_urgency,
        uint32_t current_height) const;

    /**
     * Get the most urgent deadline.
     */
    std::optional<ChainDeadline> GetMostUrgentDeadline(uint32_t current_height) const;

    // ========================================================================
    // Block Processing
    // ========================================================================

    /**
     * Process a new block.
     */
    void ProcessBlock(const CBlock& block, uint32_t height);

    /**
     * Handle block disconnection (reorg).
     */
    void DisconnectBlock(const CBlock& block, uint32_t height);

    /**
     * Update current chain tip.
     */
    void UpdateTip(uint32_t height, const uint256& block_hash);

    /**
     * Get the confirmation height of a transaction.
     *
     * @param txid Transaction to check
     * @return Block height where tx was confirmed, or nullopt if unconfirmed
     */
    std::optional<uint32_t> GetTxConfirmationHeight(const uint256& txid) const;

    // ========================================================================
    // Fee Bumping
    // ========================================================================

    /**
     * Request fee bump for a transaction.
     */
    FeeBumpRequest RequestFeeBump(
        const uint256& txid,
        FeeTarget target);

    /**
     * Track a transaction for potential fee bumping.
     */
    void TrackTransaction(const CTransaction& tx, const ChannelId& channel_id, CAmount fee);

    /**
     * Execute a fee bump.
     */
    bool ExecuteFeeBump(FeeBumpRequest& request);

    /**
     * Get recommended fee for deadline.
     */
    CAmount GetRecommendedFee(
        const ChainDeadline& deadline,
        size_t tx_size) const;

    // ========================================================================
    // Revocation Handling
    // ========================================================================

    /**
     * Register revoked commitment for breach detection.
     */
    void RegisterRevokedCommitment(
        const ChannelId& channel_id,
        uint64_t commitment_number,
        const uint256& txid,
        const uint256& revocation_secret);

    /**
     * Check if a transaction is a revoked commitment.
     */
    bool IsRevokedCommitment(const uint256& txid) const;

    /**
     * Get revocation data for breach handling.
     */
    std::optional<std::pair<uint256, uint64_t>> GetRevocationData(
        const uint256& txid) const;

private:
    std::atomic<bool> m_running{false};
    std::atomic<uint32_t> m_current_height{0};
    uint256 m_current_block_hash;

    std::shared_ptr<FeeEstimator> m_fee_estimator;

    // Monitored outputs by channel
    std::map<ChannelId, std::vector<MonitoredOutput>> m_channel_outputs;
    mutable std::mutex m_outputs_mutex;

    // Deadlines
    std::vector<ChainDeadline> m_deadlines;
    mutable std::mutex m_deadlines_mutex;

    // Revoked commitments: txid -> (revocation_secret, commitment_number)
    std::map<uint256, std::pair<uint256, uint64_t>> m_revoked_commitments;
    // Commitment txid to channel mapping for breach detection
    std::map<uint256, ChannelId> m_txid_to_channel;
    mutable std::mutex m_revoked_mutex;

    // Tracked transactions for fee bumping (RBF)
    std::map<uint256, TrackedTransaction> m_tracked_txs;
    mutable std::mutex m_tracked_txs_mutex;

    // Event subscribers
    std::vector<ChainEventCallback> m_callbacks;
    std::mutex m_callbacks_mutex;

    // Fee bumping callbacks
    AnchorSignCallback m_anchor_sign_callback;
    BroadcastCallback m_broadcast_callback;

    // Automatic sweep broadcasting
    SweepManager* m_sweep_manager{nullptr};
    CScript m_sweep_destination;
    std::set<COutPoint> m_auto_swept;  // Outpoints already scheduled for sweep
    std::mutex m_auto_swept_mutex;

    // Background thread for deadline checking
    std::thread m_deadline_thread;
    std::atomic<bool> m_stop_deadline_thread{false};

    /**
     * Emit chain event to subscribers.
     */
    void EmitEvent(const ChainEvent& event);

    /**
     * Check if transaction spends any monitored outputs.
     */
    std::vector<MonitoredOutput*> FindSpentOutputs(const CTransaction& tx);

    /**
     * Process deadline expirations.
     */
    void ProcessDeadlines();

    /**
     * Deadline monitoring loop.
     */
    void DeadlineLoop();

    /**
     * Detect revoked commitment broadcast.
     */
    bool DetectBreach(const CTransaction& tx, ChannelId& channel_id);
};

// ============================================================================
// Sweep Manager
// ============================================================================

/**
 * Pending sweep operation.
 */
struct PendingSweep {
    COutPoint outpoint;
    ChannelId channel_id;
    DeadlineType type;
    CAmount amount;
    uint32_t deadline_height;

    // Transaction building (using CTransactionRef for move-assignability)
    CTransactionRef sweep_tx;
    bool broadcast{false};
    uint32_t broadcast_height{0};

    // Tracking
    bool confirmed{false};
    uint32_t confirmed_height{0};

    // For fee bumping
    CAmount current_fee{0};
    size_t bump_count{0};

    // HTLC-specific data
    std::optional<uint256> preimage;              // For HTLC success claims
    std::optional<uint256> payment_hash;          // Payment hash for this HTLC
    std::optional<CScript> witness_script;        // Script to satisfy
    uint16_t csv_delay{0};                        // CSV delay for delayed outputs
    std::optional<uint256> per_commitment_secret; // For penalty claims
};

/**
 * Sweep manager for on-chain claims.
 *
 * Coordinates building and broadcasting sweep transactions
 * for channel outputs, with automatic fee bumping.
 */
class SweepManager {
public:
    SweepManager(ChainMonitor& monitor);

    /**
     * Schedule a sweep operation.
     */
    void ScheduleSweep(
        const COutPoint& outpoint,
        const ChannelId& channel_id,
        DeadlineType type,
        CAmount amount,
        uint32_t deadline_height);

    /**
     * Build sweep transaction.
     */
    std::optional<CTransaction> BuildSweep(
        const PendingSweep& sweep,
        const wallet::CKey& key,
        const CScript& destination);

    /**
     * Broadcast a sweep.
     */
    bool BroadcastSweep(PendingSweep& sweep);

    /**
     * Get all pending sweeps.
     */
    std::vector<PendingSweep> GetPendingSweeps() const;

    /**
     * Process block for sweep confirmations.
     */
    void ProcessBlock(uint32_t height);

    /**
     * Check if any sweeps need fee bumping.
     */
    std::vector<PendingSweep*> GetSweepsNeedingBump(uint32_t current_height);

    /**
     * Bump fee for a sweep.
     */
    bool BumpSweepFee(PendingSweep& sweep, FeeTarget target);

private:
    ChainMonitor& m_monitor;
    std::vector<PendingSweep> m_sweeps;
    mutable std::mutex m_mutex;

    // Batching configuration
    static constexpr size_t MAX_BATCH_SIZE = 100;
    static constexpr uint32_t BATCH_DELAY_BLOCKS = 6;  // Wait before batching

    /**
     * Key provider callback for signing sweep inputs.
     *
     * Given the channel ID and outpoint, returns the appropriate key
     * for signing that input. Returns an invalid key if not available.
     */
    using KeyProviderCallback = std::function<wallet::CKey(
        const ChannelId& channel_id,
        const COutPoint& outpoint)>;

    /**
     * Try to batch multiple sweeps into one transaction (unsigned).
     *
     * Returns an unsigned transaction. The caller is responsible for signing.
     */
    std::optional<CTransaction> BatchSweeps(
        const std::vector<PendingSweep*>& sweeps,
        const CScript& destination);

    /**
     * Try to batch multiple sweeps into one signed transaction.
     *
     * Uses the provided key provider callback to retrieve signing keys
     * for each input based on the channel and outpoint.
     *
     * @param sweeps Sweeps to batch
     * @param destination Output destination script
     * @param key_provider Callback to retrieve signing keys
     * @return Signed transaction, or nullopt if signing fails
     */
    std::optional<CTransaction> BatchSweepsSigned(
        const std::vector<PendingSweep*>& sweeps,
        const CScript& destination,
        KeyProviderCallback key_provider);
};

// ============================================================================
// Utility Functions
// ============================================================================

/**
 * Calculate dust limit for a script type.
 */
CAmount GetDustLimit(const CScript& script);

/**
 * Estimate virtual size of HTLC timeout transaction.
 */
size_t EstimateHtlcTimeoutVsize();

/**
 * Estimate virtual size of HTLC success transaction.
 */
size_t EstimateHtlcSuccessVsize();

/**
 * Check if output is economically spendable.
 */
bool IsEconomicallySpendable(CAmount amount, CAmount fee_rate);

/**
 * Get deadline type name.
 */
const char* GetDeadlineTypeName(DeadlineType type);

/**
 * Get urgency level name.
 */
const char* GetUrgencyName(DeadlineUrgency urgency);

} // namespace lightning

#endif // INTCOIN_LIGHTNING_CHAINMONITOR_H
