// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_LIGHTNING_CHANNEL_H
#define INTCOIN_LIGHTNING_CHANNEL_H

// Windows headers define InitiateShutdown as a macro
#ifdef InitiateShutdown
#undef InitiateShutdown
#endif

#include <lightning/channel_id.h>
#include <lightning/commitment.h>
#include <lightning/htlc.h>
#include <lightning/interactive_tx.h>
#include <lightning/keys.h>
#include <lightning/onion.h>
#include <consensus/amount.h>
#include <primitives/uint256.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace lightning {

/**
 * Channel states per BOLT #2.
 */
enum class ChannelState {
    // Opening
    NONE,                    // Initial state
    INIT_SENT,              // We sent open_channel
    INIT_RECEIVED,          // We received open_channel
    ACCEPT_SENT,            // We sent accept_channel
    ACCEPT_RECEIVED,        // We received accept_channel
    FUNDING_CREATED,        // Funding tx created
    FUNDING_SIGNED,         // Both parties signed funding
    AWAITING_FUNDING_DEPTH, // Waiting for confirmations

    // Normal operation
    NORMAL,                 // Channel is operational

    // Closing
    SHUTDOWN_SENT,          // We initiated shutdown
    SHUTDOWN_RECEIVED,      // They initiated shutdown
    CLOSING_NEGOTIATION,    // Negotiating closing tx
    CLOSING_SIGNED,         // Closing tx signed

    // Terminal states
    CLOSED,                 // Cooperative close complete
    FORCE_CLOSED,           // Unilateral close
    BREACHED,               // Counterparty broadcast revoked state
    ABANDONED               // Channel abandoned (funding never confirmed)
};

/**
 * Channel close type.
 */
enum class CloseType {
    NONE,
    COOPERATIVE,            // Mutual close
    LOCAL_FORCE,            // We force-closed
    REMOTE_FORCE,           // They force-closed
    BREACH_REMEDY           // Penalty transaction
};

/**
 * Result of a channel operation.
 */
enum class ChannelResult {
    OK,
    INVALID_STATE,
    INVALID_SIGNATURE,
    INVALID_COMMITMENT,
    INVALID_HTLC,
    INSUFFICIENT_FUNDS,
    CHANNEL_FULL,
    HTLC_EXPIRED,
    DUPLICATE_HTLC,
    UNKNOWN_HTLC,
    INVALID_PREIMAGE,
    FEE_TOO_HIGH,
    FEE_TOO_LOW,
    RESERVE_VIOLATION,
    DUST_HTLC,
    MAX_HTLC_VALUE_EXCEEDED,
    FUNDING_NOT_CONFIRMED,
    SHUTDOWN_IN_PROGRESS,
    INTERNAL_ERROR
};

/**
 * Convert ChannelResult to string.
 */
const char* ChannelResultToString(ChannelResult result);

/**
 * Channel event for state change notifications.
 */
struct ChannelEvent {
    enum class Type {
        STATE_CHANGED,
        HTLC_ADDED,
        HTLC_FULFILLED,
        HTLC_FAILED,
        COMMITMENT_SIGNED,
        REVOCATION_RECEIVED,
        FUNDING_CONFIRMED,
        CHANNEL_READY,
        SHUTDOWN_RECEIVED,
        CLOSED,
        BREACH_DETECTED,
        CHANNEL_ERROR  // Renamed to avoid Windows ERROR macro
    };

    Type type;
    ChannelId channel_id;
    std::optional<uint64_t> htlc_id;
    std::optional<uint256> payment_hash;
    std::optional<uint256> preimage;
    std::string message;
};

/**
 * Channel update flags.
 */
struct ChannelUpdateFlags {
    bool is_disabled{false};
    bool direction{false};  // 0 = node1 -> node2, 1 = node2 -> node1
};

/**
 * Lightning payment channel.
 *
 * Represents a single payment channel between two nodes.
 * Manages the channel state machine, commitment transactions,
 * and HTLC lifecycle.
 */
class Channel {
public:
    using EventCallback = std::function<void(const ChannelEvent&)>;

    Channel();
    ~Channel();

    // ========================================================================
    // Initialization
    // ========================================================================

    /**
     * Initialize as channel opener (funder).
     *
     * @param master_seed HD master seed for key derivation
     * @param channel_index Unique channel index
     * @param config Channel configuration
     * @param funding_mint Total channel capacity
     * @param push_mint Initial balance to push to remote
     * @return Result code
     */
    ChannelResult InitializeAsOpener(
        const std::vector<uint8_t>& master_seed,
        uint64_t channel_index,
        const ChannelConfig& config,
        CAmount funding_mint,
        CAmount push_mint = 0);

    /**
     * Initialize as channel acceptor (fundee).
     *
     * @param master_seed HD master seed
     * @param channel_index Channel index
     * @param config Channel configuration
     * @return Result code
     */
    ChannelResult InitializeAsAcceptor(
        const std::vector<uint8_t>& master_seed,
        uint64_t channel_index,
        const ChannelConfig& config);

    // ========================================================================
    // Channel Setup (Opening)
    // ========================================================================

    /**
     * Handle received open_channel message.
     *
     * @param remote_config Their channel configuration
     * @param remote_basepoints Their basepoints
     * @param funding_mint Proposed funding amount
     * @param push_mint Amount pushed to us
     * @param temp_channel_id Temporary channel ID
     * @return Result code
     */
    ChannelResult ReceiveOpenChannel(
        const ChannelConfig& remote_config,
        const ChannelBasepoints& remote_basepoints,
        CAmount funding_mint,
        CAmount push_mint,
        const ChannelId& temp_channel_id);

    /**
     * Handle received accept_channel message.
     *
     * @param remote_config Their channel configuration
     * @param remote_basepoints Their basepoints
     * @param first_per_commitment_point Their first per-commitment point
     * @return Result code
     */
    ChannelResult ReceiveAcceptChannel(
        const ChannelConfig& remote_config,
        const ChannelBasepoints& remote_basepoints,
        const uint256& first_per_commitment_point);

    /**
     * Set the funding transaction outpoint.
     *
     * Called after creating the funding transaction.
     *
     * @param outpoint The funding outpoint
     * @param funding_tx The funding transaction
     * @return Result code
     */
    ChannelResult SetFundingOutpoint(
        const COutPoint& outpoint,
        const CTransaction& funding_tx);

    /**
     * Handle received funding_created message.
     *
     * @param funding_outpoint The funding outpoint
     * @param signature Their signature on our commitment
     * @return Result code
     */
    ChannelResult ReceiveFundingCreated(
        const COutPoint& funding_outpoint,
        const std::vector<uint8_t>& signature);

    /**
     * Handle received funding_signed message.
     *
     * @param signature Their signature on our commitment
     * @return Result code
     */
    ChannelResult ReceiveFundingSigned(const std::vector<uint8_t>& signature);

    /**
     * Notify that funding transaction has been confirmed.
     *
     * @param confirmations Number of confirmations
     * @return Result code
     */
    ChannelResult OnFundingConfirmed(int confirmations);

    /**
     * Handle funding transaction becoming unconfirmed (due to reorg).
     *
     * Transitions the channel back to AWAITING_FUNDING_DEPTH state.
     *
     * @return Result code
     */
    ChannelResult OnFundingUnconfirmed();

    /**
     * Handle received channel_ready message.
     *
     * @param second_per_commitment_point Their second per-commitment point
     * @return Result code
     */
    ChannelResult ReceiveChannelReady(const uint256& second_per_commitment_point);

    // ========================================================================
    // Normal Operation
    // ========================================================================

    /**
     * Add an outgoing HTLC.
     *
     * @param amount_mint Payment amount
     * @param payment_hash Payment hash
     * @param cltv_expiry Absolute timeout
     * @param onion_blob Onion routing data
     * @return HTLC ID or error
     */
    std::pair<ChannelResult, std::optional<uint64_t>> AddHtlc(
        CAmount amount_mint,
        const uint256& payment_hash,
        uint32_t cltv_expiry,
        const std::vector<uint8_t>& onion_blob = {});

    /**
     * Handle received update_add_htlc message.
     *
     * @param htlc_id Their HTLC ID
     * @param amount_mint Payment amount
     * @param payment_hash Payment hash
     * @param cltv_expiry Timeout
     * @param onion_blob Onion data
     * @return Result code
     */
    ChannelResult ReceiveHtlc(
        uint64_t htlc_id,
        CAmount amount_mint,
        const uint256& payment_hash,
        uint32_t cltv_expiry,
        const std::vector<uint8_t>& onion_blob = {});

    /**
     * Fulfill an HTLC with preimage.
     *
     * @param htlc_id HTLC ID
     * @param preimage Payment preimage
     * @return Result code
     */
    ChannelResult FulfillHtlc(uint64_t htlc_id, const uint256& preimage);

    /**
     * Handle received update_fulfill_htlc message.
     *
     * @param htlc_id HTLC ID
     * @param preimage Payment preimage
     * @return Result code
     */
    ChannelResult ReceiveFulfillHtlc(uint64_t htlc_id, const uint256& preimage);

    /**
     * Fail an HTLC.
     *
     * @param htlc_id HTLC ID
     * @param reason Failure reason
     * @return Result code
     */
    ChannelResult FailHtlc(uint64_t htlc_id, const std::vector<uint8_t>& reason = {});

    /**
     * Handle received update_fail_htlc message.
     *
     * @param htlc_id HTLC ID
     * @param reason Failure reason
     * @return Result code
     */
    ChannelResult ReceiveFailHtlc(uint64_t htlc_id, const std::vector<uint8_t>& reason);

    /**
     * Sign the current commitment and send commitment_signed.
     *
     * @return Commitment signature and HTLC signatures
     */
    std::pair<ChannelResult, std::vector<uint8_t>> SignCommitment();

    /**
     * Handle received commitment_signed message.
     *
     * @param signature Their signature on our commitment
     * @param htlc_signatures Signatures for HTLC outputs
     * @return Result code
     */
    ChannelResult ReceiveCommitmentSigned(
        const std::vector<uint8_t>& signature,
        const std::vector<std::vector<uint8_t>>& htlc_signatures);

    /**
     * Send revoke_and_ack message.
     *
     * @return Per-commitment secret and next per-commitment point
     */
    std::tuple<ChannelResult, uint256, uint256> RevokeAndAck();

    /**
     * Handle received revoke_and_ack message.
     *
     * @param per_commitment_secret Their revealed secret
     * @param next_per_commitment_point Their next point
     * @return Result code
     */
    ChannelResult ReceiveRevokeAndAck(
        const uint256& per_commitment_secret,
        const uint256& next_per_commitment_point);

    /**
     * Update the fee rate.
     *
     * @param feerate_per_kw New fee rate
     * @return Result code
     */
    ChannelResult UpdateFee(uint32_t feerate_per_kw);

    /**
     * Handle received update_fee message.
     *
     * @param feerate_per_kw New fee rate
     * @return Result code
     */
    ChannelResult ReceiveUpdateFee(uint32_t feerate_per_kw);

    // ========================================================================
    // Channel Closing
    // ========================================================================

#ifdef InitiateShutdown
#undef InitiateShutdown
#endif
    /**
     * Initiate cooperative close.
     *
     * @param script_pubkey Closing script for our funds
     * @return Result code
     */
    ChannelResult InitiateShutdown(const CScript& script_pubkey);

    /**
     * Handle received shutdown message.
     *
     * @param script_pubkey Their closing script
     * @return Result code
     */
    ChannelResult ReceiveShutdown(const CScript& script_pubkey);

    /**
     * Send closing_signed with proposed fee.
     *
     * @param fee_mint Proposed fee
     * @return Signature on closing tx
     */
    std::pair<ChannelResult, std::vector<uint8_t>> SignClosing(CAmount fee_mint);

    /**
     * Handle received closing_signed message.
     *
     * @param fee_mint Their proposed fee
     * @param signature Their signature
     * @return Result code and final closing tx if agreed
     */
    std::pair<ChannelResult, std::optional<CTransaction>> ReceiveClosingSigned(
        CAmount fee_mint,
        const std::vector<uint8_t>& signature);

    /**
     * Force close the channel (broadcast commitment tx).
     *
     * @return The commitment transaction to broadcast
     */
    std::pair<ChannelResult, CTransaction> ForceClose();

    // ========================================================================
    // Breach Handling
    // ========================================================================

    /**
     * Handle detection of revoked commitment broadcast.
     *
     * @param revoked_commitment The revoked commitment tx
     * @param commitment_number The revoked commitment number
     * @return Penalty transactions to broadcast
     */
    std::pair<ChannelResult, std::vector<CTransaction>> HandleBreach(
        const CTransaction& revoked_commitment,
        uint64_t commitment_number);

    // ========================================================================
    // Getters
    // ========================================================================

    ChannelState GetState() const { return m_state; }
    const ChannelId& GetChannelId() const { return m_channel_id; }
    const ChannelId& GetTempChannelId() const { return m_temp_channel_id; }
    bool IsOpener() const { return m_is_opener; }
    bool IsReady() const { return m_state == ChannelState::NORMAL; }
    bool IsShuttingDown() const;
    bool IsClosed() const;

    CAmount GetCapacity() const { return m_funding_mint; }
    CAmount GetLocalBalance() const { return m_local_balance_mint / 1000; }
    CAmount GetRemoteBalance() const { return m_remote_balance_mint / 1000; }
    CAmount GetLocalBalanceMint() const { return m_local_balance_mint; }
    CAmount GetRemoteBalanceMint() const { return m_remote_balance_mint; }

    uint64_t GetLocalCommitmentNumber() const { return m_local_commitment_number; }
    uint64_t GetRemoteCommitmentNumber() const { return m_remote_commitment_number; }

    const ChannelConfig& GetLocalConfig() const { return m_local_config; }
    const ChannelConfig& GetRemoteConfig() const { return m_remote_config; }
    const ChannelBasepoints& GetLocalBasepoints() const;
    const ChannelBasepoints& GetRemoteBasepoints() const;

    const FundingInfo& GetFundingInfo() const { return m_funding; }
    const CommitmentTx& GetCurrentLocalCommitment() const { return m_current_local_commitment; }

    size_t GetPendingHtlcCount() const;
    CAmount GetPendingHtlcValueMint() const;

    /**
     * Validate that adding an HTLC won't violate channel reserves.
     *
     * @param amount_mint HTLC amount in milli-INT
     * @param is_outgoing True if this is an outgoing HTLC
     * @return True if reserve requirements are met
     */
    bool ValidateReserve(CAmount amount_mint, bool is_outgoing) const;

    /**
     * Calculate available balance for sending.
     *
     * Accounts for pending HTLCs, reserve requirements, and fees.
     *
     * @return Available balance in milli-INT
     */
    CAmount CalculateAvailableBalance() const;

    /**
     * Get the dust threshold for HTLCs.
     *
     * HTLCs below this threshold will be trimmed from commitment transactions.
     *
     * @return Dust threshold in base units
     */
    CAmount GetHtlcDustThreshold() const;

    /**
     * Validate a proposed fee rate.
     *
     * Checks that the fee rate is within acceptable bounds and not
     * a dramatic change from the current rate.
     *
     * @param feerate_per_kw Proposed fee rate
     * @return True if fee rate is acceptable
     */
    bool ValidateFeeRate(uint32_t feerate_per_kw) const;

    /**
     * Validate a fee rate change with detailed error reporting.
     *
     * @param new_feerate Proposed new fee rate
     * @param error Output error message
     * @return Validation result
     */
    ChannelResult ValidateFeeRateChange(uint32_t new_feerate, std::string& error) const;

    /**
     * Set event callback.
     */
    void SetEventCallback(EventCallback callback) { m_event_callback = callback; }

    /**
     * Get the per-commitment point for our next commitment.
     */
    uint256 GetNextPerCommitmentPoint() const;

    /**
     * Get the last per-commitment secret received from the remote party.
     *
     * This is used in channel_reestablish to prove we have stored
     * their revealed secrets. Returns std::nullopt if no secrets have
     * been received yet (commitment number 0).
     *
     * @return The last received secret, or std::nullopt if none
     */
    std::optional<uint256> GetLastReceivedSecret() const;

    /**
     * Get a stored per-commitment point for a specific commitment index.
     *
     * Per-commitment points are stored as they're received during channel
     * operation for verification during reestablishment.
     *
     * @param index The commitment index
     * @return The per-commitment point, or std::nullopt if not stored
     */
    std::optional<uint256> GetStoredPerCommitmentPoint(uint64_t index) const;

    /**
     * Get a stored commitment secret for a specific commitment index.
     *
     * Commitment secrets are stored when received via revoke_and_ack.
     *
     * @param index The commitment index
     * @return The commitment secret, or std::nullopt if not stored
     */
    std::optional<uint256> GetStoredCommitmentSecret(uint64_t index) const;

    /**
     * Derive the revocation private key from a per-commitment secret.
     *
     * Used by watchtower to sign penalty transactions when a revoked
     * commitment is broadcast. Combines our revocation_basepoint_secret
     * with the revealed per_commitment_secret to derive the full key.
     *
     * @param per_commitment_secret The revealed per-commitment secret
     * @return The revocation keypair, or invalid key on failure
     */
    wallet::CKey DeriveRevocationKey(const uint256& per_commitment_secret) const;

    /**
     * Get the remote node's public key.
     */
    const wallet::CPubKey& GetRemotePubKey() const { return m_remote_pubkey; }

    /**
     * Get the channel reserve (minimum balance that must be maintained).
     */
    CAmount GetChannelReserve() const { return m_remote_config.channel_reserve_mint; }

    /**
     * Get the short channel ID (set after funding confirmed).
     */
    ShortChannelId GetShortChannelId() const { return m_short_channel_id; }

    /**
     * Get an HTLC by ID.
     */
    const HTLC* GetHtlc(uint64_t htlc_id) const { return m_htlc_manager.GetHtlc(htlc_id); }

    /**
     * Get the HTLC signatures from the last sent commitment_signed.
     *
     * Used for retransmission during channel reestablishment.
     *
     * @return Vector of HTLC signatures (one per HTLC in the commitment)
     */
    std::vector<std::vector<uint8_t>> GetLastSentHtlcSignatures() const;

    // ========================================================================
    // Zero-Conf Channel Support (IIP-417)
    // ========================================================================

    /**
     * Minimum channel size required for zero-conf channels.
     *
     * Zero-conf channels have higher risk since the funding can be
     * double-spent. We require a minimum size to discourage griefing.
     */
    static constexpr CAmount MIN_ZERO_CONF_CHANNEL_SIZE = 100000;  // 10 INT

    /**
     * Check if this is a zero-conf channel.
     */
    bool IsZeroConf() const { return m_is_zero_conf; }

    /**
     * Enable/disable zero-conf mode for this channel.
     *
     * When enabled, the channel can enter NORMAL state before funding
     * confirmation, allowing immediate use. This should only be enabled
     * for trusted peers or when we are the acceptor (fundee).
     *
     * @param enabled True to enable zero-conf mode
     */
    void SetZeroConf(bool enabled) { m_is_zero_conf = enabled; }

    /**
     * Check if zero-conf is safe (we are receiver or trust the opener).
     *
     * Zero-conf is safe when:
     * - We are the acceptor (fundee) - the opener has funds at risk, not us
     * - We trust the opener (configured via SetTrustZeroConf)
     */
    bool IsZeroConfSafe() const { return !m_is_opener || m_trust_zero_conf; }

    /**
     * Mark that we trust zero-conf for this channel.
     *
     * This should only be set for peers that have been explicitly configured
     * as trusted (e.g., via config file or whitelisting).
     */
    void SetTrustZeroConf(bool trust) { m_trust_zero_conf = trust; }

    /**
     * Check if channel can operate before funding confirmation.
     *
     * A channel can operate before confirmation if:
     * 1. Zero-conf is enabled AND
     * 2. Either we are the acceptor (fundee) OR we trust the opener
     *
     * @return True if the channel can send/receive payments without confirmation
     */
    bool CanOperateBeforeConfirmation() const {
        return m_is_zero_conf && IsZeroConfSafe();
    }

    /**
     * Validate if this channel can be opened as zero-conf.
     *
     * Checks:
     * - Channel size meets minimum requirement
     * - Trust relationship is appropriate
     *
     * @param error Output error message if validation fails
     * @return True if channel meets zero-conf requirements
     */
    bool ValidateZeroConfEligibility(std::string& error) const;

    /**
     * Get the SCID alias for this channel.
     *
     * The SCID alias is a randomly generated identifier used in place of
     * the real short_channel_id for privacy and to enable routing before
     * funding confirmation.
     */
    std::optional<ShortChannelId> GetScidAlias() const {
        if (m_scid_alias == 0) return std::nullopt;
        return ShortChannelId(m_scid_alias);
    }

    /**
     * Set the SCID alias.
     *
     * @param alias The short channel ID alias
     */
    void SetScidAlias(ShortChannelId alias) { m_scid_alias = alias.id; }

    /**
     * Get the raw SCID alias value.
     */
    uint64_t GetScidAliasRaw() const { return m_scid_alias; }

    /**
     * Set the raw SCID alias value.
     */
    void SetScidAliasRaw(uint64_t alias) { m_scid_alias = alias; }

    /**
     * Get the remote's SCID alias for this channel.
     */
    std::optional<ShortChannelId> GetRemoteScidAlias() const {
        if (m_remote_scid_alias == 0) return std::nullopt;
        return ShortChannelId(m_remote_scid_alias);
    }

    /**
     * Set the remote's SCID alias.
     */
    void SetRemoteScidAlias(ShortChannelId alias) { m_remote_scid_alias = alias.id; }

    /**
     * Get the raw remote SCID alias value.
     */
    uint64_t GetRemoteScidAliasRaw() const { return m_remote_scid_alias; }

    /**
     * Set the raw remote SCID alias value.
     */
    void SetRemoteScidAliasRaw(uint64_t alias) { m_remote_scid_alias = alias; }

    /**
     * Generate a random SCID alias.
     *
     * Called during channel creation to generate a local alias that can
     * be used before funding confirmation and for private channel routing.
     * The alias is stored in m_scid_alias.
     *
     * @return The generated SCID alias
     */
    ShortChannelId GenerateScidAlias();

    /**
     * Check if an SCID matches this channel.
     *
     * Matches against the real short_channel_id, our local alias, and
     * the remote's alias. Used for HTLC routing.
     *
     * @param scid The short channel ID to check
     * @return True if the SCID matches this channel
     */
    bool MatchesScid(ShortChannelId scid) const;

    /**
     * Get the effective SCID for routing.
     *
     * Returns the SCID alias if set, otherwise the real short_channel_id.
     * For unconfirmed zero-conf channels, only the alias is valid.
     *
     * @return The effective SCID for routing purposes
     */
    ShortChannelId GetEffectiveScid() const;

    /**
     * Check if funding has been confirmed.
     */
    bool IsFundingConfirmed() const { return m_funding_confirmed; }

    /**
     * Handle reorg that unconfirms the funding transaction.
     * For zero-conf channels, this requires immediate force-close.
     */
    ChannelResult HandleFundingReorg();

    // ========================================================================
    // Splicing Support (IIP-415)
    // ========================================================================

    /**
     * Check if a splice is in progress.
     */
    bool IsSpliceInProgress() const { return m_splice_in_progress; }

    /**
     * Initiate a splice-in (add capacity).
     *
     * @param additional_mint Amount to add
     * @param feerate Fee rate for splice tx
     * @return Result code
     */
    ChannelResult InitiateSpliceIn(CAmount additional_mint, uint32_t feerate);

    /**
     * Initiate a splice-out (remove capacity).
     *
     * @param withdrawal_mint Amount to remove
     * @param withdrawal_script Script for withdrawal output
     * @param feerate Fee rate for splice tx
     * @return Result code
     */
    ChannelResult InitiateSpliceOut(CAmount withdrawal_mint,
                                     const CScript& withdrawal_script,
                                     uint32_t feerate);

    /**
     * Handle received splice_init message.
     */
    ChannelResult ReceiveSpliceInit(CAmount their_contribution, uint32_t feerate,
                                     uint32_t locktime, const wallet::CPubKey& funding_pubkey);

    /**
     * Handle received splice_ack message.
     */
    ChannelResult ReceiveSpliceAck(CAmount their_contribution,
                                    const wallet::CPubKey& funding_pubkey);

    /**
     * Handle received splice_locked message.
     */
    ChannelResult ReceiveSpliceLocked(const uint256& splice_txid);

    /**
     * Get the current splice contribution (positive = in, negative = out).
     */
    CAmount GetSpliceContribution() const { return m_splice_contribution; }

    /**
     * Get the splice state (for interactive tx handling).
     */
    SpliceState* GetSpliceState() { return m_splice_state.get(); }
    const SpliceState* GetSpliceState() const { return m_splice_state.get(); }

    /**
     * Handle tx_add_input message during splice.
     */
    ChannelResult HandleSpliceAddInput(uint64_t serial_id, const COutPoint& prevout,
                                        uint32_t sequence, CAmount value);

    /**
     * Handle tx_add_output message during splice.
     */
    ChannelResult HandleSpliceAddOutput(uint64_t serial_id, CAmount amount,
                                         const CScript& script);

    /**
     * Handle tx_remove_input message during splice.
     */
    ChannelResult HandleSpliceRemoveInput(uint64_t serial_id);

    /**
     * Handle tx_remove_output message during splice.
     */
    ChannelResult HandleSpliceRemoveOutput(uint64_t serial_id);

    /**
     * Handle tx_complete message during splice.
     */
    ChannelResult HandleSpliceComplete();

    /**
     * Handle tx_signatures message during splice.
     */
    ChannelResult HandleSpliceSignatures(const std::vector<std::vector<uint8_t>>& witnesses);

    /**
     * Add our input to the splice transaction.
     */
    std::pair<ChannelResult, uint64_t> AddSpliceInput(const COutPoint& prevout,
                                                       uint32_t sequence, CAmount value);

    /**
     * Add our output to the splice transaction.
     */
    std::pair<ChannelResult, uint64_t> AddSpliceOutput(CAmount amount, const CScript& script);

    /**
     * Mark that we've finished adding inputs/outputs.
     */
    ChannelResult SendSpliceComplete();

    /**
     * Sign the splice transaction and get our witnesses.
     */
    std::pair<ChannelResult, std::vector<std::vector<uint8_t>>> SignSpliceTx();

    /**
     * Get the built splice transaction (after both complete).
     */
    std::optional<CTransaction> GetSpliceTx() const;

    /**
     * Notify that splice transaction has been confirmed.
     */
    ChannelResult OnSpliceConfirmed(int confirmations);

    /**
     * Abort the current splice.
     */
    ChannelResult AbortSplice(const std::string& reason);

    /**
     * Set UTXO lookup callback for splice input validation.
     */
    void SetSpliceUTXOLookup(UTXOLookupCallback callback);

    /**
     * Set input signing callback for splice transaction signing.
     *
     * This callback is invoked to sign non-funding inputs added during
     * the splice operation. The callback should sign the input using the
     * appropriate private key from the wallet.
     */
    void SetSpliceInputSigner(InputSigningCallback callback);

    /**
     * Get minimum channel capacity after splice-out.
     */
    static constexpr CAmount MIN_CHANNEL_CAPACITY_AFTER_SPLICE = 10000;  // 1 INT

private:
    // State
    ChannelState m_state{ChannelState::NONE};
    ChannelId m_channel_id;
    ChannelId m_temp_channel_id;
    ShortChannelId m_short_channel_id;  // Set when funding confirmed
    bool m_is_opener{false};

    // Remote node identity
    wallet::CPubKey m_remote_pubkey;

    // Configuration
    ChannelConfig m_local_config;
    ChannelConfig m_remote_config;

    // Key management
    ChannelKeyManager m_key_manager;

    // Funding
    FundingInfo m_funding;
    CAmount m_funding_mint{0};
    CAmount m_push_mint{0};

    // Balances (in milli-INT (mint)s)
    CAmount m_local_balance_mint{0};
    CAmount m_remote_balance_mint{0};

    // Commitment tracking
    uint64_t m_local_commitment_number{0};
    uint64_t m_remote_commitment_number{0};
    CommitmentTx m_current_local_commitment;
    CommitmentTx m_current_remote_commitment;

    // Remote per-commitment points
    uint256 m_remote_current_per_commitment_point;
    uint256 m_remote_next_per_commitment_point;

    // HTLC management
    HtlcManager m_htlc_manager;

    // Last sent HTLC signatures (for channel reestablishment)
    // These are signatures on the second-stage HTLC transactions
    // (HTLC-success for received HTLCs, HTLC-timeout for offered HTLCs)
    std::vector<std::vector<uint8_t>> m_last_sent_htlc_signatures;

    // Fee rate
    uint32_t m_feerate_per_kw{1000};
    uint32_t m_pending_feerate_per_kw{0};

    // Closing
    CScript m_local_shutdown_script;
    CScript m_remote_shutdown_script;
    CAmount m_last_closing_fee{0};
    CloseType m_close_type{CloseType::NONE};

    // Zero-conf state (IIP-417)
    bool m_is_zero_conf{false};         // Whether this channel operates in zero-conf mode
    bool m_trust_zero_conf{false};      // Whether we trust this zero-conf channel
    bool m_funding_confirmed{false};    // Has funding tx been confirmed
    uint64_t m_scid_alias{0};           // Our SCID alias for this channel
    uint64_t m_remote_scid_alias{0};    // Remote's SCID alias

    // Splicing state (IIP-415)
    bool m_splice_in_progress{false};
    CAmount m_splice_contribution{0};   // Our contribution (positive=in, negative=out)
    CAmount m_their_splice_contribution{0};  // Their contribution
    uint256 m_pending_splice_txid;      // Splice tx awaiting confirmation
    wallet::CPubKey m_splice_funding_pubkey;  // New funding pubkey for splice
    std::unique_ptr<SpliceState> m_splice_state;  // Full splice state with interactive tx
    CScript m_splice_withdrawal_script;  // Script for splice-out withdrawal
    uint32_t m_splice_feerate{0};       // Fee rate for splice tx
    bool m_splice_local_locked{false};  // We sent splice_locked
    bool m_splice_remote_locked{false}; // They sent splice_locked
    FundingInfo m_pending_splice_funding;  // New funding info after splice
    UTXOLookupCallback m_splice_utxo_lookup;  // UTXO validation callback
    InputSigningCallback m_splice_input_signer;  // Input signing callback for splice

    // Callbacks
    EventCallback m_event_callback;

    // Helper methods
    void EmitEvent(ChannelEvent::Type type, const std::string& message = "");
    void EmitHtlcEvent(ChannelEvent::Type type, uint64_t htlc_id,
                       const uint256& payment_hash,
                       const uint256& preimage = uint256());

    ChannelResult ValidateHtlc(CAmount amount_mint, uint32_t cltv_expiry) const;
    ChannelResult ValidateCommitment(const CommitmentTx& commitment) const;

    CommitmentTx BuildLocalCommitment() const;
    CommitmentTx BuildRemoteCommitment() const;

    void UpdateBalancesForHtlc(const HTLC& htlc, bool adding);
    void ApplyPendingFeeUpdate();

    // Splice helper methods
    ChannelResult ValidateSpliceOut(CAmount withdrawal_mint) const;
    CScript BuildSpliceFundingScript() const;
    CommitmentTx BuildSpliceCommitment(bool is_local) const;
    void UpdateFundingForSplice();
};

/**
 * Channel manager for multiple channels.
 */
class ChannelManager {
public:
    ChannelManager() = default;

    /**
     * Create a new channel.
     *
     * @param master_seed HD seed for key derivation
     * @param config Channel configuration
     * @param funding_mint Funding amount
     * @param push_mint Initial push amount
     * @return New channel or nullptr on error
     */
    std::shared_ptr<Channel> CreateChannel(
        const std::vector<uint8_t>& master_seed,
        const ChannelConfig& config,
        CAmount funding_mint,
        CAmount push_mint = 0);

    /**
     * Accept an incoming channel.
     *
     * @param master_seed HD seed
     * @param config Our configuration
     * @return New channel for accepting
     */
    std::shared_ptr<Channel> AcceptChannel(
        const std::vector<uint8_t>& master_seed,
        const ChannelConfig& config);

    /**
     * Get channel by ID.
     */
    std::shared_ptr<Channel> GetChannel(const ChannelId& channel_id);

    /**
     * Get all channels.
     */
    std::vector<std::shared_ptr<Channel>> GetAllChannels();

    /**
     * Get channels in a specific state.
     */
    std::vector<std::shared_ptr<Channel>> GetChannelsByState(ChannelState state);

    /**
     * Remove a closed channel.
     */
    void RemoveChannel(const ChannelId& channel_id);

    /**
     * Get total local balance across all channels.
     */
    CAmount GetTotalLocalBalance() const;

    /**
     * Get total capacity across all channels.
     */
    CAmount GetTotalCapacity() const;

private:
    std::map<ChannelId, std::shared_ptr<Channel>> m_channels;
    uint64_t m_next_channel_index{0};
    mutable std::mutex m_mutex;
};

} // namespace lightning

#endif // INTCOIN_LIGHTNING_CHANNEL_H
