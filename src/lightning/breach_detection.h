// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_LIGHTNING_BREACH_DETECTION_H
#define INTCOIN_LIGHTNING_BREACH_DETECTION_H

#include <lightning/channel.h>
#include <lightning/commitment.h>
#include <lightning/watchtower.h>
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
#include <vector>

namespace lightning {

/**
 * Breach detection result.
 */
enum class BreachDetectionResult {
    NO_BREACH,              // Transaction is not a breach
    REVOKED_COMMITMENT,     // Transaction is a revoked commitment
    REVOKED_HTLC,          // Transaction spends a revoked HTLC output
    INVALID_SEQUENCE,       // Invalid sequence for timelock
    UNKNOWN_CHANNEL         // Transaction is for unknown channel
};

/**
 * Detected breach information.
 */
struct DetectedBreach {
    ChannelId channel_id;
    uint64_t commitment_number{0};
    uint256 breaching_txid;
    CAmount recoverable_amount{0};
    BreachDetectionResult type{BreachDetectionResult::NO_BREACH};

    // Outputs that can be claimed
    std::vector<uint32_t> claimable_outputs;

    // Timing information
    uint32_t csv_delay{0};          // Relative timelock delay
    uint32_t cltv_expiry{0};        // Absolute timelock
    int64_t detection_time{0};      // When we detected the breach
    int64_t deadline{0};            // When we must broadcast penalty

    // State for building penalty tx
    uint256 per_commitment_secret;
    WatchtowerState watchtower_state;
};

/**
 * Breach detector for monitoring blockchain transactions.
 *
 * Watches for revoked commitment transactions and generates
 * penalty transactions to recover funds.
 */
class BreachDetector {
public:
    using PenaltyCallback = std::function<void(const DetectedBreach&, const CTransaction&)>;
    using BlockHeightCallback = std::function<int32_t()>;

    BreachDetector();
    ~BreachDetector();

    /**
     * Initialize the breach detector.
     *
     * @param get_height Callback to get current block height
     */
    void Initialize(BlockHeightCallback get_height);

    /**
     * Shutdown the detector.
     */
    void Shutdown();

    // ========================================================================
    // Channel Registration
    // ========================================================================

    /**
     * Register a channel for breach monitoring.
     *
     * @param channel_id Channel identifier
     * @param local_basepoints Our basepoints
     * @param remote_basepoints Their basepoints
     * @param csv_delay to_self_delay for penalty outputs
     */
    void RegisterChannel(
        const ChannelId& channel_id,
        const ChannelBasepoints& local_basepoints,
        const ChannelBasepoints& remote_basepoints,
        uint16_t csv_delay);

    /**
     * Unregister a channel.
     */
    void UnregisterChannel(const ChannelId& channel_id);

    /**
     * Register a revoked commitment state.
     *
     * Called when receiving revoke_and_ack with the per-commitment secret.
     */
    void RegisterRevokedCommitment(
        const ChannelId& channel_id,
        uint64_t commitment_number,
        const uint256& per_commitment_secret,
        const uint256& per_commitment_point,
        CAmount to_local_amount,
        CAmount to_remote_amount,
        const std::vector<HTLC>& htlcs);

    // ========================================================================
    // Breach Detection
    // ========================================================================

    /**
     * Check a single transaction for breach.
     *
     * @param tx Transaction to check
     * @return Detection result
     */
    std::optional<DetectedBreach> CheckTransaction(const CTransaction& tx);

    /**
     * Process a block for breaches.
     *
     * @param block_height Block height
     * @param transactions Transactions in block
     * @return Detected breaches
     */
    std::vector<DetectedBreach> ProcessBlock(
        int32_t block_height,
        const std::vector<CTransaction>& transactions);

    /**
     * Process mempool transaction.
     *
     * This allows early detection before confirmation.
     */
    std::optional<DetectedBreach> ProcessMempoolTx(const CTransaction& tx);

    // ========================================================================
    // Penalty Transaction Building
    // ========================================================================

    /**
     * Build a penalty transaction for a detected breach.
     *
     * @param breach The detected breach
     * @param breaching_tx The revoked commitment tx
     * @param penalty_script Script for penalty output
     * @param feerate_per_kw Fee rate for penalty tx
     * @return Unsigned penalty transaction
     */
    CMutableTransaction BuildPenaltyTx(
        const DetectedBreach& breach,
        const CTransaction& breaching_tx,
        const CScript& penalty_script,
        uint32_t feerate_per_kw);

    /**
     * Build penalty transactions for HTLC outputs.
     *
     * HTLC outputs require separate transactions due to different
     * spending conditions.
     */
    std::vector<CMutableTransaction> BuildHtlcPenaltyTxs(
        const DetectedBreach& breach,
        const CTransaction& breaching_tx,
        const CScript& penalty_script,
        uint32_t feerate_per_kw);

    // ========================================================================
    // Callbacks
    // ========================================================================

    /**
     * Set callback for detected breaches.
     */
    void SetPenaltyCallback(PenaltyCallback callback) {
        m_penalty_callback = std::move(callback);
    }

    // ========================================================================
    // Statistics
    // ========================================================================

    size_t GetMonitoredChannelCount() const;
    size_t GetRevokedStateCount() const;
    uint64_t GetTotalBreachesDetected() const { return m_breaches_detected.load(); }
    uint64_t GetTotalPenaltiesCreated() const { return m_penalties_created.load(); }

private:
    struct ChannelState {
        ChannelId channel_id;
        ChannelBasepoints local_basepoints;
        ChannelBasepoints remote_basepoints;
        uint16_t csv_delay{0};

        // Map: per_commitment_point -> (commitment_number, per_commitment_secret)
        std::map<uint256, std::pair<uint64_t, uint256>> revoked_points;

        // Map: commitment_number -> WatchtowerState
        std::map<uint64_t, WatchtowerState> revoked_states;
    };

    mutable std::mutex m_mutex;
    std::map<ChannelId, ChannelState> m_channels;
    BlockHeightCallback m_get_height;
    PenaltyCallback m_penalty_callback;

    std::atomic<uint64_t> m_breaches_detected{0};
    std::atomic<uint64_t> m_penalties_created{0};
    std::atomic<bool> m_running{false};

    /**
     * Try to match a transaction to a revoked commitment.
     */
    std::optional<std::pair<ChannelId, uint64_t>> MatchRevokedCommitment(
        const CTransaction& tx);

    /**
     * Derive the revocation private key from per-commitment secret.
     */
    wallet::CKey DeriveRevocationKey(
        const ChannelState& channel,
        const uint256& per_commitment_secret) const;

    /**
     * Calculate the deadline for broadcasting penalty tx.
     */
    int64_t CalculatePenaltyDeadline(
        const ChannelState& channel,
        int32_t breach_height) const;
};

/**
 * Commitment transaction identifier.
 *
 * Used to quickly identify if a transaction is a potential commitment.
 */
struct CommitmentIdentifier {
    // Obscured commitment number from locktime and sequence
    uint64_t obscured_commitment_number{0};

    // Expected output script patterns
    std::vector<uint256> to_local_script_hash;
    std::vector<uint256> to_remote_script_hash;

    /**
     * Extract obscured commitment number from a transaction.
     *
     * Per BOLT #3:
     * locktime = (0x20000000 | (obscured_commitment_number & 0xFFFFFF))
     * sequence = (0x80000000 | ((obscured_commitment_number >> 24) & 0xFFFFFF))
     */
    static uint64_t ExtractObscuredNumber(const CTransaction& tx);

    /**
     * Compute the expected obscured number for a commitment.
     */
    static uint64_t ComputeObscuredNumber(
        uint64_t commitment_number,
        const uint256& obscuring_factor);

    /**
     * Compute the obscuring factor from basepoints.
     */
    static uint256 ComputeObscuringFactor(
        const wallet::CPubKey& opener_payment_basepoint,
        const wallet::CPubKey& accepter_payment_basepoint);
};

} // namespace lightning

#endif // INTCOIN_LIGHTNING_BREACH_DETECTION_H
