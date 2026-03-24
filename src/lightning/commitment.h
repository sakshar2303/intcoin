// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_LIGHTNING_COMMITMENT_H
#define INTCOIN_LIGHTNING_COMMITMENT_H

#include <lightning/htlc.h>
#include <lightning/keys.h>
#include <consensus/amount.h>
#include <primitives/transaction.h>
#include <primitives/uint256.h>
#include <script/script.h>
#include <wallet/wallet.h>

#include <cstdint>
#include <optional>
#include <vector>

namespace lightning {

/**
 * Channel funding parameters.
 */
struct FundingInfo {
    COutPoint funding_outpoint;      // The funding transaction output
    CAmount funding_mint{0};     // Total channel capacity
    wallet::CPubKey local_funding_pubkey;
    wallet::CPubKey remote_funding_pubkey;
    CScript funding_script;          // 2-of-2 multisig script

    bool IsValid() const {
        return !funding_outpoint.IsNull() && funding_mint > 0 &&
               local_funding_pubkey.IsValid() && remote_funding_pubkey.IsValid();
    }
};

/**
 * Channel configuration parameters (per BOLT #2).
 */
struct ChannelConfig {
    // Dust limit for outputs (below this, output is trimmed)
    CAmount dust_limit_mint{546};

    // Maximum HTLCs we accept
    uint16_t max_accepted_htlcs{483};

    // Maximum total value of outstanding HTLCs
    CAmount max_htlc_value_in_flight_mint{100000000000};  // 1000 INT

    // Minimum HTLC value we accept
    CAmount htlc_minimum_mint{1};

    // CSV delay for our outputs in their commitment
    uint16_t to_self_delay{144};  // ~1 day

    // Reserve we must maintain
    CAmount channel_reserve_mint{10000};

    // Fee rate for commitment transactions (satoshi per 1000 weight units)
    uint32_t feerate_per_kw{1000};

    // Fee rate bounds for validation
    static constexpr uint32_t MIN_FEERATE_PER_KW = 253;      // Minimum reasonable feerate (~1 sat/vB)
    static constexpr uint32_t MAX_FEERATE_PER_KW = 500000;   // Maximum reasonable feerate (~2000 sat/vB)

    // Minimum depth for funding confirmation (0 = zero-conf)
    uint16_t minimum_depth{3};

    // ========================================================================
    // Zero-Conf Channel Support
    // ========================================================================

    // Accept zero-conf channels from trusted peers
    bool accept_zero_conf{false};

    // Require confirmed inputs for funding tx (prevents dust griefing)
    bool require_confirmed_inputs{true};

    // ========================================================================
    // SCID Alias Support (Private Channels)
    // ========================================================================

    // Use SCID alias instead of real short_channel_id
    bool use_scid_alias{false};

    // Locally assigned alias for this channel (set by us)
    uint64_t local_scid_alias{0};

    // Alias assigned by remote for this channel (set by them)
    uint64_t remote_scid_alias{0};

    // ========================================================================
    // Anchor Output Support
    // ========================================================================

    // Use anchor outputs for CPFP fee bumping
    bool use_anchor_outputs{false};

    // Use zero-fee HTLC transactions (requires anchor outputs)
    bool use_zero_fee_htlc_tx{false};

    // ========================================================================
    // Large Channel Support
    // ========================================================================

    // Allow channels larger than the original 2^24 satoshi limit
    bool support_large_channels{true};

    // Maximum channel value (0 = no limit beyond consensus)
    CAmount max_channel_value_mint{0};

    // ========================================================================
    // Validation Constants
    // ========================================================================

    // Minimum dust limit we accept from peers
    static constexpr CAmount MIN_DUST_LIMIT = 354;  // P2WSH dust limit

    // Maximum dust limit we accept from peers
    static constexpr CAmount MAX_DUST_LIMIT = 100000;

    // Minimum to_self_delay we accept
    static constexpr uint16_t MIN_TO_SELF_DELAY = 1;

    // Maximum to_self_delay we accept (4 weeks of blocks)
    static constexpr uint16_t MAX_TO_SELF_DELAY = 2016 * 4;

    // Maximum number of HTLCs (BOLT spec limit)
    static constexpr uint16_t MAX_HTLCS_LIMIT = 483;

    // Minimum channel capacity
    static constexpr CAmount MIN_CHANNEL_CAPACITY = 1000;

    // ========================================================================
    // Validation Methods
    // ========================================================================

    /**
     * Validate this configuration.
     *
     * @param error Output error message
     * @return True if configuration is valid
     */
    bool IsValid(std::string& error) const;

    /**
     * Validate a peer's configuration against our requirements.
     *
     * @param peer_config Configuration received from peer
     * @param channel_capacity Total channel capacity
     * @param error Output error message
     * @return True if peer's config is acceptable
     */
    static bool ValidatePeerConfig(const ChannelConfig& peer_config,
                                    CAmount channel_capacity,
                                    std::string& error);

    /**
     * Validate channel capacity.
     *
     * @param capacity Proposed channel capacity
     * @param error Output error message
     * @return True if capacity is acceptable
     */
    static bool ValidateChannelCapacity(CAmount capacity, std::string& error);
};

/**
 * Commitment transaction output types.
 */
enum class CommitmentOutputType {
    TO_LOCAL,           // Our balance (CSV-delayed)
    TO_REMOTE,          // Their balance (immediately spendable by them)
    TO_LOCAL_ANCHOR,    // Our anchor output (for CPFP)
    TO_REMOTE_ANCHOR,   // Their anchor output
    OFFERED_HTLC,       // HTLC we offered
    RECEIVED_HTLC       // HTLC we received
};

/**
 * A single output in a commitment transaction.
 */
struct CommitmentOutput {
    CommitmentOutputType type;
    CAmount amount_base{0};
    CScript script_pubkey;      // The output script (P2WSH)
    CScript witness_script;     // The witness script
    uint32_t output_index{0};   // Index in the transaction

    // For HTLC outputs
    std::optional<uint64_t> htlc_id;
    std::optional<uint32_t> cltv_expiry;

    bool IsDust(CAmount dust_limit) const {
        return amount_base < dust_limit;
    }
};

/**
 * Complete commitment transaction with metadata.
 */
struct CommitmentTx {
    CTransaction tx;
    uint64_t commitment_number{0};
    bool is_local{true};  // Is this our commitment or theirs?

    // Output information
    std::vector<CommitmentOutput> outputs;

    // Fees
    CAmount fee_mint{0};

    // Balances after this commitment
    CAmount local_balance_mint{0};
    CAmount remote_balance_mint{0};

    // Signing
    uint256 sighash;
    std::vector<uint8_t> local_sig;
    std::vector<uint8_t> remote_sig;

    // Default constructor
    CommitmentTx() = default;

    // Move constructor
    CommitmentTx(CommitmentTx&& other) noexcept
        : tx(std::move(other.tx)),
          commitment_number(other.commitment_number),
          is_local(other.is_local),
          outputs(std::move(other.outputs)),
          fee_mint(other.fee_mint),
          local_balance_mint(other.local_balance_mint),
          remote_balance_mint(other.remote_balance_mint),
          sighash(other.sighash),
          local_sig(std::move(other.local_sig)),
          remote_sig(std::move(other.remote_sig)) {}

    // Move assignment via destruction + placement new
    CommitmentTx& operator=(CommitmentTx&& other) noexcept {
        if (this != &other) {
            // Destroy current object and reconstruct in place
            this->~CommitmentTx();
            new (this) CommitmentTx(std::move(other));
        }
        return *this;
    }

    // Delete copy operations (CTransaction is not copyable)
    CommitmentTx(const CommitmentTx&) = delete;
    CommitmentTx& operator=(const CommitmentTx&) = delete;

    /**
     * Get the output index for to_local.
     */
    std::optional<uint32_t> GetToLocalIndex() const;

    /**
     * Get the output index for to_remote.
     */
    std::optional<uint32_t> GetToRemoteIndex() const;

    /**
     * Get HTLC outputs.
     */
    std::vector<const CommitmentOutput*> GetHtlcOutputs() const;

    /**
     * Check if commitment has any HTLC outputs.
     */
    bool HasHtlcs() const;

    /**
     * Get total HTLC value.
     */
    CAmount GetTotalHtlcValue() const;
};

/**
 * Commitment transaction builder.
 *
 * Builds commitment transactions per BOLT #3.
 */
class CommitmentTxBuilder {
public:
    /**
     * Build a commitment transaction.
     *
     * @param funding Funding information
     * @param config Channel configuration
     * @param local_keys Our keys for this commitment
     * @param commitment_number The commitment number
     * @param local_balance_mint Our balance in milli-INT (mint)
     * @param remote_balance_mint Their balance in milli-INT (mint)
     * @param htlcs HTLCs to include
     * @param feerate_per_kw Fee rate (mint per 1000 weight units)
     * @param is_local_commitment True if building our commitment
     * @param obscuring_factor Commitment number obscuring factor
     * @param use_anchors If true, include anchor outputs (option_anchor_outputs)
     * @return Built commitment transaction
     */
    static CommitmentTx Build(
        const FundingInfo& funding,
        const ChannelConfig& config,
        const PerCommitmentKeys& local_keys,
        uint64_t commitment_number,
        CAmount local_balance_mint,
        CAmount remote_balance_mint,
        const std::vector<const HTLC*>& htlcs,
        uint32_t feerate_per_kw,
        bool is_local_commitment,
        uint64_t obscuring_factor,
        bool use_anchors = false);

    /**
     * Build the to_local output script.
     *
     * Output can be spent:
     * - By us after to_self_delay (CSV)
     * - Immediately by anyone with revocation key
     *
     * @param revocation_pubkey Revocation pubkey
     * @param local_delayed_pubkey Our delayed payment pubkey
     * @param to_self_delay CSV delay in blocks
     * @return to_local witness script
     */
    static CScript BuildToLocalScript(
        const wallet::CPubKey& revocation_pubkey,
        const wallet::CPubKey& local_delayed_pubkey,
        uint16_t to_self_delay);

    /**
     * Build the to_remote output script.
     *
     * Simple P2PKH for immediate spending by remote party.
     *
     * @param remote_payment_pubkey Their payment pubkey
     * @return to_remote script
     */
    static CScript BuildToRemoteScript(
        const wallet::CPubKey& remote_payment_pubkey);

    /**
     * Build an anchor output script.
     *
     * @param funding_pubkey The funding pubkey for this side
     * @return Anchor output script
     */
    static CScript BuildAnchorScript(const wallet::CPubKey& funding_pubkey);

    /**
     * Compute the sighash for signing a commitment transaction.
     *
     * @param tx The commitment transaction
     * @param funding_script The funding output script
     * @param funding_amount The funding output amount
     * @return Sighash to sign
     */
    static uint256 ComputeCommitmentSighash(
        const CTransaction& tx,
        const CScript& funding_script,
        CAmount funding_amount);

    /**
     * Add a signature to a commitment transaction.
     *
     * Creates the witness for spending the funding output.
     *
     * @param tx The commitment transaction (modified in place)
     * @param local_sig Our signature
     * @param remote_sig Their signature
     * @param funding_script The funding output script
     * @param local_pubkey_first True if our pubkey comes first in script
     */
    static void AddCommitmentWitness(
        CMutableTransaction& tx,
        const std::vector<uint8_t>& local_sig,
        const std::vector<uint8_t>& remote_sig,
        const CScript& funding_script,
        bool local_pubkey_first);

    /**
     * Calculate the weight of a commitment transaction.
     *
     * @param num_htlcs Number of HTLC outputs
     * @param has_to_local Whether to_local output exists
     * @param has_to_remote Whether to_remote output exists
     * @param use_anchors Whether anchor outputs are included
     * @return Transaction weight in weight units
     */
    static size_t CalculateCommitmentWeight(
        size_t num_htlcs,
        bool has_to_local,
        bool has_to_remote,
        bool use_anchors = false);

    /**
     * Calculate the fee for a commitment transaction.
     *
     * @param feerate_per_kw Fee rate (mint per 1000 weight units)
     * @param num_htlcs Number of HTLC outputs
     * @param has_to_local Whether to_local output exists
     * @param has_to_remote Whether to_remote output exists
     * @param use_anchors Whether anchor outputs are included
     * @return Fee in mint
     */
    static CAmount CalculateCommitmentFee(
        uint32_t feerate_per_kw,
        size_t num_htlcs,
        bool has_to_local,
        bool has_to_remote,
        bool use_anchors = false);

    /**
     * Calculate the fee for a single HTLC on the commitment transaction.
     *
     * This is used to determine the "trim to dust" threshold for HTLCs.
     * An HTLC is trimmed if its value minus this fee would be below dust.
     *
     * @param feerate_per_kw Fee rate (mint per 1000 weight units)
     * @param is_offered True for offered HTLCs (timeout), false for received (success)
     * @return Fee for one HTLC output in base units
     */
    static CAmount CalculateHtlcFee(uint32_t feerate_per_kw, bool is_offered);

    /**
     * Sort outputs for commitment transaction (BIP69-like).
     */
    static void SortOutputs(std::vector<CTxOut>& outputs,
                           std::vector<CommitmentOutput>& output_info);

private:
    // Weight constants per BOLT #3
    static constexpr size_t COMMITMENT_TX_BASE_WEIGHT = 724;
    static constexpr size_t COMMITMENT_TX_WEIGHT_PER_HTLC = 172;
    static constexpr size_t TO_LOCAL_OUTPUT_WEIGHT = 43;
    static constexpr size_t TO_REMOTE_OUTPUT_WEIGHT = 31;
    static constexpr size_t ANCHOR_OUTPUT_WEIGHT = 43;  // P2WSH anchor output weight

    // Anchor output constants
    static constexpr CAmount ANCHOR_OUTPUT_VALUE = 330;  // mint (330 base units)
    static constexpr uint16_t ANCHOR_CSV_DELAY = 16;     // CSV delay for anchor outputs
};

/**
 * Second-stage transaction builder.
 *
 * Builds HTLC-success and HTLC-timeout transactions.
 */
class SecondStageTxBuilder {
public:
    /**
     * Build an HTLC-success transaction.
     *
     * Spends a received HTLC output with preimage.
     *
     * @param htlc_output The HTLC output to spend
     * @param commitment_txid The commitment transaction ID
     * @param preimage The payment preimage
     * @param local_delayed_pubkey Our delayed payment pubkey
     * @param revocation_pubkey Revocation pubkey
     * @param to_self_delay CSV delay
     * @param feerate_per_kw Fee rate
     * @return HTLC-success transaction
     */
    static CTransaction BuildHtlcSuccess(
        const CommitmentOutput& htlc_output,
        const uint256& commitment_txid,
        const uint256& preimage,
        const wallet::CPubKey& local_delayed_pubkey,
        const wallet::CPubKey& revocation_pubkey,
        uint16_t to_self_delay,
        uint32_t feerate_per_kw);

    /**
     * Build an HTLC-timeout transaction.
     *
     * Spends an offered HTLC output after CLTV timeout.
     *
     * @param htlc_output The HTLC output to spend
     * @param commitment_txid The commitment transaction ID
     * @param local_delayed_pubkey Our delayed payment pubkey
     * @param revocation_pubkey Revocation pubkey
     * @param to_self_delay CSV delay
     * @param cltv_expiry HTLC timeout
     * @param feerate_per_kw Fee rate
     * @return HTLC-timeout transaction
     */
    static CTransaction BuildHtlcTimeout(
        const CommitmentOutput& htlc_output,
        const uint256& commitment_txid,
        const wallet::CPubKey& local_delayed_pubkey,
        const wallet::CPubKey& revocation_pubkey,
        uint16_t to_self_delay,
        uint32_t cltv_expiry,
        uint32_t feerate_per_kw);

    /**
     * Compute sighash for an HTLC transaction.
     */
    static uint256 ComputeHtlcSighash(
        const CTransaction& tx,
        const CScript& htlc_witness_script,
        CAmount htlc_amount);

    /**
     * Calculate HTLC transaction fee.
     */
    static CAmount CalculateHtlcTxFee(uint32_t feerate_per_kw, bool is_success);

private:
    static constexpr size_t HTLC_SUCCESS_WEIGHT = 703;
    static constexpr size_t HTLC_TIMEOUT_WEIGHT = 663;
};

/**
 * Penalty transaction builder.
 *
 * Builds transactions to claim all funds if counterparty broadcasts
 * a revoked commitment.
 */
class PenaltyTxBuilder {
public:
    /**
     * Build a penalty transaction claiming to_local output.
     *
     * @param revoked_commitment The revoked commitment transaction
     * @param to_local_output The to_local output info
     * @param revocation_secret The revealed per-commitment secret
     * @param revocation_basepoint_secret Our revocation basepoint secret
     * @param destination Script to pay penalty to
     * @param feerate_per_kw Fee rate
     * @return Penalty transaction
     */
    static CTransaction BuildToLocalPenalty(
        const CTransaction& revoked_commitment,
        const CommitmentOutput& to_local_output,
        const uint256& revocation_secret,
        const wallet::CKey& revocation_basepoint_secret,
        const CScript& destination,
        uint32_t feerate_per_kw);

    /**
     * Build penalty transactions for HTLC outputs.
     *
     * @param revoked_commitment The revoked commitment
     * @param htlc_outputs HTLC output info
     * @param revocation_secret The revealed secret
     * @param revocation_basepoint_secret Our revocation secret
     * @param destination Where to send funds
     * @param feerate_per_kw Fee rate
     * @return List of penalty transactions (one per HTLC)
     */
    static std::vector<CTransaction> BuildHtlcPenalties(
        const CTransaction& revoked_commitment,
        const std::vector<CommitmentOutput>& htlc_outputs,
        const uint256& revocation_secret,
        const wallet::CKey& revocation_basepoint_secret,
        const CScript& destination,
        uint32_t feerate_per_kw);
};

/**
 * Closing transaction builder.
 *
 * Builds mutual close transactions.
 */
class ClosingTxBuilder {
public:
    /**
     * Build a closing transaction.
     *
     * @param funding Funding information
     * @param local_script Our closing output script
     * @param remote_script Their closing output script
     * @param local_amount Our amount
     * @param remote_amount Their amount
     * @param fee Total fee (split based on closer)
     * @return Closing transaction
     */
    static CTransaction Build(
        const FundingInfo& funding,
        const CScript& local_script,
        const CScript& remote_script,
        CAmount local_amount,
        CAmount remote_amount,
        CAmount fee);

    /**
     * Compute sighash for closing transaction.
     */
    static uint256 ComputeClosingSighash(
        const CTransaction& tx,
        const CScript& funding_script,
        CAmount funding_amount);

    /**
     * Negotiate fee for closing transaction.
     *
     * Returns a fee that both parties can agree on.
     *
     * @param our_preference Our preferred fee
     * @param their_preference Their preferred fee
     * @param min_fee Minimum acceptable fee
     * @param max_fee Maximum acceptable fee
     * @return Negotiated fee or nullopt if no agreement
     */
    static std::optional<CAmount> NegotiateFee(
        CAmount our_preference,
        CAmount their_preference,
        CAmount min_fee,
        CAmount max_fee);
};

} // namespace lightning

#endif // INTCOIN_LIGHTNING_COMMITMENT_H
