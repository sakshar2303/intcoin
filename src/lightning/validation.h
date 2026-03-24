// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_LIGHTNING_VALIDATION_H
#define INTCOIN_LIGHTNING_VALIDATION_H

#include <lightning/channel.h>
#include <lightning/commitment.h>
#include <lightning/htlc.h>
#include <lightning/messages.h>
#include <consensus/amount.h>
#include <primitives/uint256.h>
#include <wallet/wallet.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace lightning {

// ============================================================================
// Error Message Validation
// ============================================================================

/**
 * Error message validation result.
 */
enum class ErrorValidationResult {
    VALID,
    TOO_LONG,               // Error message exceeds maximum length
    INVALID_CHANNEL_ID,     // Channel ID is malformed
    INVALID_DATA,           // Data field is malformed
    EMPTY_MESSAGE           // No error message provided
};

/**
 * Error message limits per BOLT #1.
 */
namespace ErrorLimits {
    constexpr size_t MAX_ERROR_LENGTH = 256;    // Maximum error message length
    constexpr size_t MAX_DATA_LENGTH = 32768;   // Maximum data field length
}

/**
 * Validated error message.
 */
struct ValidatedError {
    ChannelId channel_id;   // All zeros means connection-level error
    uint16_t error_code{0}; // Optional error code
    std::string message;
    std::vector<uint8_t> data;
    bool is_fatal{false};   // Whether this requires closing
};

/**
 * Validate an error message per BOLT #1.
 *
 * @param payload Raw error message bytes
 * @param error Output validated error
 * @param reason Output validation failure reason
 * @return Validation result
 */
ErrorValidationResult ValidateErrorMessage(
    const std::vector<uint8_t>& payload,
    ValidatedError& error,
    std::string& reason);

// ============================================================================
// Payment Secret Validation
// ============================================================================

/**
 * Payment secret validation result.
 */
enum class PaymentSecretResult {
    VALID,
    MISSING,                // Payment secret required but not provided
    MISMATCH,               // Payment secret doesn't match invoice
    INVALID_LENGTH,         // Payment secret wrong length
    EXPIRED                 // Payment has expired
};

/**
 * Validate payment secret for an incoming HTLC.
 *
 * Per BOLT #4, payment secrets are required for payments with
 * the payment_secret feature bit set.
 *
 * @param expected_secret Expected payment secret from invoice
 * @param received_secret Payment secret from HTLC
 * @param payment_hash Payment hash for correlation
 * @param error Output error message
 * @return Validation result
 */
PaymentSecretResult ValidatePaymentSecret(
    const uint256& expected_secret,
    const uint256& received_secret,
    const uint256& payment_hash,
    std::string& error);

/**
 * Validate multipath payment (MPP) secrets.
 *
 * All parts of an MPP must have the same payment secret.
 *
 * @param payment_hash Payment hash
 * @param secrets All received payment secrets for this payment
 * @param error Output error message
 * @return True if all secrets match
 */
bool ValidateMppSecrets(
    const uint256& payment_hash,
    const std::vector<uint256>& secrets,
    std::string& error);

// ============================================================================
// Commitment Fee Validation
// ============================================================================

/**
 * Max commitment fee validation.
 *
 * Per BOLT #2, channel openers can set max_commitment_tx_fee
 * to limit fees on their commitment transactions.
 */
struct CommitmentFeeConfig {
    CAmount max_commitment_tx_fee{0};  // Maximum fee (0 = no limit)
    uint32_t feerate_per_kw{0};        // Current fee rate
    uint32_t dust_limit{354};          // Dust limit in satoshis
};

/**
 * Validate a commitment transaction fee.
 *
 * @param config Fee configuration
 * @param proposed_fee Proposed commitment fee
 * @param num_htlcs Number of HTLCs in commitment
 * @param error Output error message
 * @return True if fee is acceptable
 */
bool ValidateCommitmentFee(
    const CommitmentFeeConfig& config,
    CAmount proposed_fee,
    size_t num_htlcs,
    std::string& error);

/**
 * Validate a fee update proposal.
 *
 * Checks:
 * 1. Fee rate is within bounds (MIN/MAX_FEERATE_PER_KW)
 * 2. Change is not too dramatic (10x limit)
 * 3. Resulting fee won't exceed max_commitment_tx_fee
 *
 * @param config Current fee configuration
 * @param new_feerate Proposed new fee rate
 * @param opener_balance Opener's current balance
 * @param num_htlcs Current HTLC count
 * @param error Output error message
 * @return True if fee update is acceptable
 */
bool ValidateFeeUpdate(
    const CommitmentFeeConfig& config,
    uint32_t new_feerate,
    CAmount opener_balance,
    size_t num_htlcs,
    std::string& error);

// ============================================================================
// HTLC Signature Validation
// ============================================================================

/**
 * HTLC signature validation result.
 */
enum class HtlcSigResult {
    VALID,
    INVALID_SIGNATURE,      // Cryptographic verification failed
    WRONG_SIGHASH_TYPE,     // Not SIGHASH_ALL
    SIGNATURE_COUNT_MISMATCH, // Wrong number of signatures
    PUBKEY_MISMATCH,        // Signed with wrong key
    INVALID_HTLC_INDEX      // HTLC index out of range
};

/**
 * HTLC signature context.
 */
struct HtlcSignatureContext {
    uint64_t htlc_id;
    bool is_offered;            // True if we offered this HTLC
    CAmount amount;             // HTLC amount
    uint256 payment_hash;
    uint32_t cltv_expiry;
    CScript htlc_script;        // The witness script
    uint256 sighash;            // Computed sighash
};

/**
 * Verify HTLC signatures in commitment_signed.
 *
 * @param remote_htlc_pubkey Remote party's HTLC pubkey
 * @param htlc_contexts HTLC contexts in order
 * @param signatures Received signatures
 * @param error Output error message
 * @return Validation result
 */
HtlcSigResult VerifyHtlcSignatures(
    const wallet::CPubKey& remote_htlc_pubkey,
    const std::vector<HtlcSignatureContext>& htlc_contexts,
    const std::vector<std::vector<uint8_t>>& signatures,
    std::string& error);

/**
 * Compute HTLC sighash for verification.
 *
 * @param htlc_tx The HTLC transaction
 * @param input_index Input being signed
 * @param htlc_script Witness script
 * @param amount Input amount
 * @return Sighash to verify against
 */
uint256 ComputeHtlcSighash(
    const CTransaction& htlc_tx,
    size_t input_index,
    const CScript& htlc_script,
    CAmount amount);

// ============================================================================
// Channel Type Negotiation
// ============================================================================

/**
 * Channel type negotiation result.
 */
enum class ChannelTypeResult {
    ACCEPTED,               // Type is acceptable
    REJECTED,               // Type is not acceptable
    UNKNOWN_TYPE,           // Don't understand this type
    INCOMPATIBLE_FEATURES,  // Features don't match type
    DOWNGRADE_REQUIRED      // Must use simpler type
};

/**
 * Supported channel type flags.
 */
enum class ChannelTypeFlag : uint64_t {
    STATIC_REMOTEKEY = 1ULL << 12,
    ANCHORS = 1ULL << 20,
    ANCHORS_ZERO_FEE_HTLC = 1ULL << 22,
    SCID_ALIAS = 1ULL << 46,
    ZEROCONF = 1ULL << 50
};

/**
 * Channel type validator.
 */
class ChannelTypeValidator {
public:
    ChannelTypeValidator();

    /**
     * Set our supported channel types.
     */
    void SetSupportedTypes(uint64_t type_flags);

    /**
     * Negotiate channel type with peer.
     *
     * @param our_features Our feature flags
     * @param their_features Their feature flags
     * @param proposed_type Type proposed in open_channel (if any)
     * @param negotiated_type Output negotiated type
     * @param error Output error message
     * @return Negotiation result
     */
    ChannelTypeResult NegotiateType(
        uint64_t our_features,
        uint64_t their_features,
        const std::optional<std::vector<uint8_t>>& proposed_type,
        std::vector<uint8_t>& negotiated_type,
        std::string& error);

    /**
     * Validate that a channel type matches negotiated features.
     *
     * @param channel_type Proposed channel type
     * @param negotiated_features Features negotiated in INIT
     * @param error Output error message
     * @return True if type is consistent with features
     */
    bool ValidateTypeConsistency(
        const std::vector<uint8_t>& channel_type,
        uint64_t negotiated_features,
        std::string& error);

    /**
     * Get the default channel type for given features.
     */
    std::vector<uint8_t> GetDefaultType(uint64_t features);

private:
    uint64_t m_supported_types{0};

    bool HasFlag(uint64_t features, ChannelTypeFlag flag);
    std::vector<uint8_t> FeaturesToType(uint64_t features);
    uint64_t TypeToFeatures(const std::vector<uint8_t>& type);
};

// ============================================================================
// Closing Fee Validation
// ============================================================================

/**
 * Closing fee range for fee negotiation.
 */
struct ClosingFeeRange {
    CAmount min_fee{0};
    CAmount max_fee{0};

    bool IsValid() const { return min_fee <= max_fee && min_fee >= 0; }
    bool Contains(CAmount fee) const { return fee >= min_fee && fee <= max_fee; }

    /**
     * Find overlap with another range.
     */
    std::optional<ClosingFeeRange> Overlap(const ClosingFeeRange& other) const;
};

/**
 * Validate closing fee negotiation.
 *
 * @param our_range Our acceptable fee range
 * @param their_fee Their proposed fee
 * @param our_balance Our channel balance
 * @param their_balance Their channel balance
 * @param error Output error message
 * @return True if fee is acceptable
 */
bool ValidateClosingFee(
    const ClosingFeeRange& our_range,
    CAmount their_fee,
    CAmount our_balance,
    CAmount their_balance,
    std::string& error);

/**
 * Calculate closing fee range based on channel state.
 *
 * @param capacity Channel capacity
 * @param min_feerate Minimum acceptable fee rate
 * @param max_feerate Maximum acceptable fee rate
 * @param dust_limit Dust limit
 * @return Calculated fee range
 */
ClosingFeeRange CalculateClosingFeeRange(
    CAmount capacity,
    uint32_t min_feerate,
    uint32_t max_feerate,
    CAmount dust_limit);

// ============================================================================
// Sighash Type Validation
// ============================================================================

/**
 * Validate sighash type for Lightning signatures.
 *
 * All Lightning signatures must use SIGHASH_ALL per BOLT #3.
 *
 * @param signature Signature bytes (last byte is sighash type)
 * @param error Output error message
 * @return True if sighash type is valid
 */
bool ValidateSighashType(
    const std::vector<uint8_t>& signature,
    std::string& error);

/**
 * Sighash types per BOLT #3.
 */
enum SighashType : uint8_t {
    SIGHASH_ALL = 0x01,
    SIGHASH_NONE = 0x02,
    SIGHASH_SINGLE = 0x03,
    SIGHASH_ANYONECANPAY = 0x80
};

} // namespace lightning

#endif // INTCOIN_LIGHTNING_VALIDATION_H
