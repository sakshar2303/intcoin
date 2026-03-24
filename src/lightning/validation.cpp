// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <lightning/validation.h>
#include <crypto/impl/sha3/sha3.h>

#include <algorithm>
#include <cstring>

namespace lightning {

// ============================================================================
// Error Message Validation
// ============================================================================

ErrorValidationResult ValidateErrorMessage(
    const std::vector<uint8_t>& payload,
    ValidatedError& error,
    std::string& reason)
{
    // Error message format per BOLT #1:
    // channel_id (32 bytes) + len (2 bytes) + data (len bytes)

    constexpr size_t MIN_SIZE = 32 + 2;
    if (payload.size() < MIN_SIZE) {
        reason = "Error message too short";
        return ErrorValidationResult::INVALID_DATA;
    }

    size_t pos = 0;

    // channel_id (32 bytes)
    uint256 channel_id_hash;
    std::memcpy(channel_id_hash.begin(), payload.data() + pos, 32);
    error.channel_id = ChannelId(channel_id_hash);
    pos += 32;

    // Check if this is a connection-level error (all zeros)
    error.is_fatal = !error.channel_id.IsNull();

    // len (2 bytes, big-endian)
    uint16_t len = (static_cast<uint16_t>(payload[pos]) << 8) |
                   static_cast<uint16_t>(payload[pos + 1]);
    pos += 2;

    // Validate length
    if (len > ErrorLimits::MAX_DATA_LENGTH) {
        reason = "Error data exceeds maximum length";
        return ErrorValidationResult::TOO_LONG;
    }

    if (pos + len > payload.size()) {
        reason = "Error data truncated";
        return ErrorValidationResult::INVALID_DATA;
    }

    // Extract data
    error.data.assign(payload.begin() + pos, payload.begin() + pos + len);
    pos += len;

    // Try to parse data as ASCII message
    bool is_ascii = true;
    for (uint8_t c : error.data) {
        if (c < 0x20 || c > 0x7E) {
            is_ascii = false;
            break;
        }
    }

    if (is_ascii && !error.data.empty()) {
        error.message = std::string(error.data.begin(), error.data.end());
        if (error.message.length() > ErrorLimits::MAX_ERROR_LENGTH) {
            error.message = error.message.substr(0, ErrorLimits::MAX_ERROR_LENGTH);
        }
    }

    return ErrorValidationResult::VALID;
}

// ============================================================================
// Payment Secret Validation
// ============================================================================

PaymentSecretResult ValidatePaymentSecret(
    const uint256& expected_secret,
    const uint256& received_secret,
    const uint256& payment_hash,
    std::string& error)
{
    // Payment secret is required
    if (received_secret.IsNull()) {
        error = "Payment secret required but not provided";
        return PaymentSecretResult::MISSING;
    }

    // Check length (should be 32 bytes, but check anyway)
    // The uint256 type guarantees 32 bytes

    // Compare secrets
    if (received_secret != expected_secret) {
        error = "Payment secret mismatch";
        return PaymentSecretResult::MISMATCH;
    }

    return PaymentSecretResult::VALID;
}

bool ValidateMppSecrets(
    const uint256& payment_hash,
    const std::vector<uint256>& secrets,
    std::string& error)
{
    if (secrets.empty()) {
        error = "No payment secrets provided";
        return false;
    }

    // All secrets must be identical
    const uint256& first_secret = secrets[0];
    for (size_t i = 1; i < secrets.size(); ++i) {
        if (secrets[i] != first_secret) {
            error = "MPP payment secrets do not match";
            return false;
        }
    }

    return true;
}

// ============================================================================
// Commitment Fee Validation
// ============================================================================

bool ValidateCommitmentFee(
    const CommitmentFeeConfig& config,
    CAmount proposed_fee,
    size_t num_htlcs,
    std::string& error)
{
    // Check against maximum if set
    if (config.max_commitment_tx_fee > 0 && proposed_fee > config.max_commitment_tx_fee) {
        error = "Commitment fee " + std::to_string(proposed_fee) +
                " exceeds maximum " + std::to_string(config.max_commitment_tx_fee);
        return false;
    }

    // Sanity check: fee should be reasonable
    // Minimum: should cover at least dust outputs
    if (proposed_fee < config.dust_limit) {
        error = "Commitment fee below dust limit";
        return false;
    }

    return true;
}

bool ValidateFeeUpdate(
    const CommitmentFeeConfig& config,
    uint32_t new_feerate,
    CAmount opener_balance,
    size_t num_htlcs,
    std::string& error)
{
    // Check absolute bounds
    if (new_feerate < ChannelConfig::MIN_FEERATE_PER_KW) {
        error = "Fee rate " + std::to_string(new_feerate) +
                " below minimum " + std::to_string(ChannelConfig::MIN_FEERATE_PER_KW);
        return false;
    }

    if (new_feerate > ChannelConfig::MAX_FEERATE_PER_KW) {
        error = "Fee rate " + std::to_string(new_feerate) +
                " above maximum " + std::to_string(ChannelConfig::MAX_FEERATE_PER_KW);
        return false;
    }

    // Check relative change (10x limit)
    if (config.feerate_per_kw > 0) {
        if (new_feerate > config.feerate_per_kw * 10) {
            error = "Fee rate increase too large (max 10x)";
            return false;
        }
        if (new_feerate * 10 < config.feerate_per_kw) {
            error = "Fee rate decrease too large (min 1/10)";
            return false;
        }
    }

    // Calculate new commitment fee
    // Base commitment tx size ~154 bytes + 43 bytes per HTLC
    size_t base_weight = 154 * 4;  // Weight units
    size_t htlc_weight = num_htlcs * 43 * 4;
    size_t total_weight = base_weight + htlc_weight;

    CAmount new_fee = (static_cast<CAmount>(new_feerate) * total_weight) / 1000;

    // Check opener can afford the fee
    if (new_fee > opener_balance) {
        error = "Fee update would leave opener with negative balance";
        return false;
    }

    // Check against max_commitment_tx_fee
    if (config.max_commitment_tx_fee > 0 && new_fee > config.max_commitment_tx_fee) {
        error = "Resulting fee would exceed max_commitment_tx_fee";
        return false;
    }

    return true;
}

// ============================================================================
// HTLC Signature Validation
// ============================================================================

HtlcSigResult VerifyHtlcSignatures(
    const wallet::CPubKey& remote_htlc_pubkey,
    const std::vector<HtlcSignatureContext>& htlc_contexts,
    const std::vector<std::vector<uint8_t>>& signatures,
    std::string& error)
{
    // Check signature count matches HTLC count
    if (signatures.size() != htlc_contexts.size()) {
        error = "Signature count " + std::to_string(signatures.size()) +
                " doesn't match HTLC count " + std::to_string(htlc_contexts.size());
        return HtlcSigResult::SIGNATURE_COUNT_MISMATCH;
    }

    // Verify each signature
    for (size_t i = 0; i < signatures.size(); ++i) {
        const auto& sig = signatures[i];
        const auto& ctx = htlc_contexts[i];

        // Check signature isn't empty
        if (sig.empty()) {
            error = "Empty signature for HTLC " + std::to_string(ctx.htlc_id);
            return HtlcSigResult::INVALID_SIGNATURE;
        }

        // Verify signature using the remote's HTLC pubkey
        if (!remote_htlc_pubkey.Verify(ctx.sighash, sig)) {
            error = "Invalid signature for HTLC " + std::to_string(ctx.htlc_id);
            return HtlcSigResult::INVALID_SIGNATURE;
        }
    }

    return HtlcSigResult::VALID;
}

uint256 ComputeHtlcSighash(
    const CTransaction& htlc_tx,
    size_t input_index,
    const CScript& htlc_script,
    CAmount amount)
{
    // Compute BIP143-style sighash for witness transactions
    // For INTcoin, we use SHA3-256 instead of double-SHA256

    crypto::SHA3_256 hasher;
    std::vector<uint8_t> preimage;

    // 1. nVersion (4 bytes)
    uint32_t version = htlc_tx.nVersion;
    preimage.push_back(version & 0xFF);
    preimage.push_back((version >> 8) & 0xFF);
    preimage.push_back((version >> 16) & 0xFF);
    preimage.push_back((version >> 24) & 0xFF);

    // 2. hashPrevouts (32 bytes)
    std::vector<uint8_t> prevouts;
    for (const auto& vin : htlc_tx.vin) {
        prevouts.insert(prevouts.end(), vin.prevout.hash.begin(), vin.prevout.hash.end());
        uint32_t n = vin.prevout.n;
        prevouts.push_back(n & 0xFF);
        prevouts.push_back((n >> 8) & 0xFF);
        prevouts.push_back((n >> 16) & 0xFF);
        prevouts.push_back((n >> 24) & 0xFF);
    }
    uint256 hash_prevouts;
    hasher.Hash({prevouts.data(), prevouts.size()}, {hash_prevouts.data(), 32});
    preimage.insert(preimage.end(), hash_prevouts.begin(), hash_prevouts.end());

    // 3. hashSequence (32 bytes)
    std::vector<uint8_t> sequences;
    for (const auto& vin : htlc_tx.vin) {
        uint32_t seq = vin.nSequence;
        sequences.push_back(seq & 0xFF);
        sequences.push_back((seq >> 8) & 0xFF);
        sequences.push_back((seq >> 16) & 0xFF);
        sequences.push_back((seq >> 24) & 0xFF);
    }
    uint256 hash_sequence;
    hasher.Hash({sequences.data(), sequences.size()}, {hash_sequence.data(), 32});
    preimage.insert(preimage.end(), hash_sequence.begin(), hash_sequence.end());

    // 4. outpoint (36 bytes)
    const auto& outpoint = htlc_tx.vin[input_index].prevout;
    preimage.insert(preimage.end(), outpoint.hash.begin(), outpoint.hash.end());
    uint32_t n = outpoint.n;
    preimage.push_back(n & 0xFF);
    preimage.push_back((n >> 8) & 0xFF);
    preimage.push_back((n >> 16) & 0xFF);
    preimage.push_back((n >> 24) & 0xFF);

    // 5. scriptCode (varlen)
    const auto& script_bytes = htlc_script;  // CScript is already a vector
    // VarInt length
    if (script_bytes.size() < 0xFD) {
        preimage.push_back(static_cast<uint8_t>(script_bytes.size()));
    } else {
        preimage.push_back(0xFD);
        preimage.push_back(script_bytes.size() & 0xFF);
        preimage.push_back((script_bytes.size() >> 8) & 0xFF);
    }
    preimage.insert(preimage.end(), script_bytes.begin(), script_bytes.end());

    // 6. value (8 bytes)
    for (int i = 0; i < 8; ++i) {
        preimage.push_back((amount >> (i * 8)) & 0xFF);
    }

    // 7. nSequence (4 bytes)
    uint32_t seq = htlc_tx.vin[input_index].nSequence;
    preimage.push_back(seq & 0xFF);
    preimage.push_back((seq >> 8) & 0xFF);
    preimage.push_back((seq >> 16) & 0xFF);
    preimage.push_back((seq >> 24) & 0xFF);

    // 8. hashOutputs (32 bytes)
    std::vector<uint8_t> outputs;
    for (const auto& vout : htlc_tx.vout) {
        for (int i = 0; i < 8; ++i) {
            outputs.push_back((vout.nValue >> (i * 8)) & 0xFF);
        }
        const auto& spk = vout.scriptPubKey;  // CScript is already a vector
        if (spk.size() < 0xFD) {
            outputs.push_back(static_cast<uint8_t>(spk.size()));
        } else {
            outputs.push_back(0xFD);
            outputs.push_back(spk.size() & 0xFF);
            outputs.push_back((spk.size() >> 8) & 0xFF);
        }
        outputs.insert(outputs.end(), spk.begin(), spk.end());
    }
    uint256 hash_outputs;
    hasher.Hash({outputs.data(), outputs.size()}, {hash_outputs.data(), 32});
    preimage.insert(preimage.end(), hash_outputs.begin(), hash_outputs.end());

    // 9. nLockTime (4 bytes)
    uint32_t locktime = htlc_tx.nLockTime;
    preimage.push_back(locktime & 0xFF);
    preimage.push_back((locktime >> 8) & 0xFF);
    preimage.push_back((locktime >> 16) & 0xFF);
    preimage.push_back((locktime >> 24) & 0xFF);

    // 10. sighash type (4 bytes)
    uint32_t sighash_type = SIGHASH_ALL;
    preimage.push_back(sighash_type & 0xFF);
    preimage.push_back((sighash_type >> 8) & 0xFF);
    preimage.push_back((sighash_type >> 16) & 0xFF);
    preimage.push_back((sighash_type >> 24) & 0xFF);

    // Final hash
    uint256 sighash;
    hasher.Hash({preimage.data(), preimage.size()}, {sighash.data(), 32});

    return sighash;
}

// ============================================================================
// Channel Type Negotiation
// ============================================================================

ChannelTypeValidator::ChannelTypeValidator()
{
    // Default supported types
    m_supported_types = static_cast<uint64_t>(ChannelTypeFlag::STATIC_REMOTEKEY) |
                        static_cast<uint64_t>(ChannelTypeFlag::ANCHORS_ZERO_FEE_HTLC);
}

void ChannelTypeValidator::SetSupportedTypes(uint64_t type_flags)
{
    m_supported_types = type_flags;
}

ChannelTypeResult ChannelTypeValidator::NegotiateType(
    uint64_t our_features,
    uint64_t their_features,
    const std::optional<std::vector<uint8_t>>& proposed_type,
    std::vector<uint8_t>& negotiated_type,
    std::string& error)
{
    // Find common features
    uint64_t common_features = our_features & their_features;

    // If they proposed a type, validate it
    if (proposed_type) {
        uint64_t proposed_features = TypeToFeatures(*proposed_type);

        // Check if we support all features in the proposed type
        if ((proposed_features & m_supported_types) != proposed_features) {
            error = "Proposed channel type requires unsupported features";
            return ChannelTypeResult::REJECTED;
        }

        // Check consistency with negotiated features
        if (!ValidateTypeConsistency(*proposed_type, common_features, error)) {
            return ChannelTypeResult::INCOMPATIBLE_FEATURES;
        }

        negotiated_type = *proposed_type;
        return ChannelTypeResult::ACCEPTED;
    }

    // No type proposed, use default based on common features
    negotiated_type = GetDefaultType(common_features);
    return ChannelTypeResult::ACCEPTED;
}

bool ChannelTypeValidator::ValidateTypeConsistency(
    const std::vector<uint8_t>& channel_type,
    uint64_t negotiated_features,
    std::string& error)
{
    uint64_t type_features = TypeToFeatures(channel_type);

    // All features in the channel type must be in the negotiated features
    if ((type_features & negotiated_features) != type_features) {
        error = "Channel type requires features not negotiated in INIT";
        return false;
    }

    return true;
}

std::vector<uint8_t> ChannelTypeValidator::GetDefaultType(uint64_t features)
{
    // Choose the most advanced type we both support
    if (HasFlag(features, ChannelTypeFlag::ANCHORS_ZERO_FEE_HTLC)) {
        return FeaturesToType(static_cast<uint64_t>(ChannelTypeFlag::STATIC_REMOTEKEY) |
                              static_cast<uint64_t>(ChannelTypeFlag::ANCHORS_ZERO_FEE_HTLC));
    }
    if (HasFlag(features, ChannelTypeFlag::ANCHORS)) {
        return FeaturesToType(static_cast<uint64_t>(ChannelTypeFlag::STATIC_REMOTEKEY) |
                              static_cast<uint64_t>(ChannelTypeFlag::ANCHORS));
    }
    if (HasFlag(features, ChannelTypeFlag::STATIC_REMOTEKEY)) {
        return FeaturesToType(static_cast<uint64_t>(ChannelTypeFlag::STATIC_REMOTEKEY));
    }

    // Legacy channel (no special features)
    return {};
}

bool ChannelTypeValidator::HasFlag(uint64_t features, ChannelTypeFlag flag)
{
    return (features & static_cast<uint64_t>(flag)) != 0;
}

std::vector<uint8_t> ChannelTypeValidator::FeaturesToType(uint64_t features)
{
    std::vector<uint8_t> type;

    // Find the highest bit set
    int highest_bit = 0;
    for (int i = 63; i >= 0; --i) {
        if ((features >> i) & 1) {
            highest_bit = i;
            break;
        }
    }

    // Allocate bytes needed
    size_t num_bytes = (highest_bit / 8) + 1;
    type.resize(num_bytes, 0);

    // Set bits
    for (int i = 0; i <= highest_bit; ++i) {
        if ((features >> i) & 1) {
            type[i / 8] |= (1 << (i % 8));
        }
    }

    return type;
}

uint64_t ChannelTypeValidator::TypeToFeatures(const std::vector<uint8_t>& type)
{
    uint64_t features = 0;

    for (size_t i = 0; i < type.size() && i < 8; ++i) {
        features |= static_cast<uint64_t>(type[i]) << (i * 8);
    }

    return features;
}

// ============================================================================
// Closing Fee Validation
// ============================================================================

std::optional<ClosingFeeRange> ClosingFeeRange::Overlap(const ClosingFeeRange& other) const
{
    CAmount overlap_min = std::max(min_fee, other.min_fee);
    CAmount overlap_max = std::min(max_fee, other.max_fee);

    if (overlap_min > overlap_max) {
        return std::nullopt;  // No overlap
    }

    return ClosingFeeRange{overlap_min, overlap_max};
}

bool ValidateClosingFee(
    const ClosingFeeRange& our_range,
    CAmount their_fee,
    CAmount our_balance,
    CAmount their_balance,
    std::string& error)
{
    // Check if their fee is in our acceptable range
    if (!our_range.Contains(their_fee)) {
        error = "Proposed closing fee " + std::to_string(their_fee) +
                " not in acceptable range [" + std::to_string(our_range.min_fee) +
                ", " + std::to_string(our_range.max_fee) + "]";
        return false;
    }

    // Check both parties can afford their share
    // Fee is split proportionally to balances
    CAmount total_balance = our_balance + their_balance;
    if (total_balance == 0) {
        error = "Zero total balance";
        return false;
    }

    CAmount our_fee_share = (their_fee * our_balance) / total_balance;
    CAmount their_fee_share = their_fee - our_fee_share;

    if (our_fee_share > our_balance) {
        error = "Our fee share exceeds our balance";
        return false;
    }

    if (their_fee_share > their_balance) {
        error = "Their fee share exceeds their balance";
        return false;
    }

    return true;
}

ClosingFeeRange CalculateClosingFeeRange(
    CAmount capacity,
    uint32_t min_feerate,
    uint32_t max_feerate,
    CAmount dust_limit)
{
    // Closing tx size: ~156 bytes for 2-output P2WSH
    constexpr size_t CLOSING_TX_VSIZE = 156;

    CAmount min_fee = (static_cast<CAmount>(min_feerate) * CLOSING_TX_VSIZE) / 1000;
    CAmount max_fee = (static_cast<CAmount>(max_feerate) * CLOSING_TX_VSIZE) / 1000;

    // Clamp to capacity
    max_fee = std::min(max_fee, capacity - 2 * dust_limit);

    // Ensure minimum is reasonable
    min_fee = std::max(min_fee, dust_limit);

    return ClosingFeeRange{min_fee, max_fee};
}

// ============================================================================
// Sighash Type Validation
// ============================================================================

bool ValidateSighashType(
    const std::vector<uint8_t>& signature,
    std::string& error)
{
    // For Dilithium signatures, we don't append sighash type to the signature
    // The sighash type is implicit (always SIGHASH_ALL for Lightning)

    // If this were ECDSA, we'd check the last byte
    // For Dilithium with fixed 4627-byte signatures, we just verify the size
    constexpr size_t DILITHIUM_SIG_SIZE = 4627;

    if (signature.size() != DILITHIUM_SIG_SIZE) {
        error = "Invalid Dilithium signature size: expected " +
                std::to_string(DILITHIUM_SIG_SIZE) + ", got " +
                std::to_string(signature.size());
        return false;
    }

    return true;
}

} // namespace lightning
