// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <lightning/channel.h>
#include <crypto/interface/random.h>
#include <crypto/impl/sha3/sha3.h>

namespace lightning {

// ============================================================================
// Helper Functions
// ============================================================================

const char* ChannelResultToString(ChannelResult result)
{
    switch (result) {
        case ChannelResult::OK: return "OK";
        case ChannelResult::INVALID_STATE: return "Invalid state";
        case ChannelResult::INVALID_SIGNATURE: return "Invalid signature";
        case ChannelResult::INVALID_COMMITMENT: return "Invalid commitment";
        case ChannelResult::INVALID_HTLC: return "Invalid HTLC";
        case ChannelResult::INSUFFICIENT_FUNDS: return "Insufficient funds";
        case ChannelResult::CHANNEL_FULL: return "Channel full";
        case ChannelResult::HTLC_EXPIRED: return "HTLC expired";
        case ChannelResult::DUPLICATE_HTLC: return "Duplicate HTLC";
        case ChannelResult::UNKNOWN_HTLC: return "Unknown HTLC";
        case ChannelResult::INVALID_PREIMAGE: return "Invalid preimage";
        case ChannelResult::FEE_TOO_HIGH: return "Fee too high";
        case ChannelResult::FEE_TOO_LOW: return "Fee too low";
        case ChannelResult::RESERVE_VIOLATION: return "Reserve violation";
        case ChannelResult::DUST_HTLC: return "HTLC below dust limit";
        case ChannelResult::MAX_HTLC_VALUE_EXCEEDED: return "Max HTLC value exceeded";
        case ChannelResult::FUNDING_NOT_CONFIRMED: return "Funding not confirmed";
        case ChannelResult::SHUTDOWN_IN_PROGRESS: return "Shutdown in progress";
        case ChannelResult::INTERNAL_ERROR: return "Internal error";
        default: return "Unknown error";
    }
}

// ============================================================================
// Signature Verification Helper
// ============================================================================

namespace {

// Verify a commitment signature from the remote party
bool VerifyCommitmentSignature(
    const CommitmentTx& commitment,
    const std::vector<uint8_t>& signature,
    const wallet::CPubKey& remote_funding_pubkey)
{
    if (signature.empty()) {
        return false;
    }

    // Verify the signature against the sighash
    return remote_funding_pubkey.Verify(commitment.sighash, signature);
}

}  // namespace

// ============================================================================
// ChannelId
// ============================================================================

ChannelId ChannelId::FromFundingOutpoint(const COutPoint& outpoint)
{
    // channel_id = funding_txid XOR (funding_output_index as 32-byte)
    uint256 result = outpoint.hash;

    // XOR the output index into the first 4 bytes
    uint32_t n = outpoint.n;
    result.data()[0] ^= (n >> 0) & 0xFF;
    result.data()[1] ^= (n >> 8) & 0xFF;
    result.data()[2] ^= (n >> 16) & 0xFF;
    result.data()[3] ^= (n >> 24) & 0xFF;

    return ChannelId(result);
}

ChannelId ChannelId::GenerateTemporary()
{
    uint256 temp;
    crypto::GetStrongRandomBytes(crypto::MutableByteSpan{temp.data(), 32});
    return ChannelId(temp);
}

// ============================================================================
// Channel
// ============================================================================

Channel::Channel() = default;
Channel::~Channel() = default;

ChannelResult Channel::InitializeAsOpener(
    const std::vector<uint8_t>& master_seed,
    uint64_t channel_index,
    const ChannelConfig& config,
    CAmount funding_mint,
    CAmount push_mint)
{
    if (m_state != ChannelState::NONE) {
        return ChannelResult::INVALID_STATE;
    }

    if (!m_key_manager.Initialize(master_seed, channel_index)) {
        return ChannelResult::INTERNAL_ERROR;
    }

    m_is_opener = true;
    m_local_config = config;
    m_funding_mint = funding_mint;
    m_push_mint = push_mint;

    // Initial balances
    m_local_balance_mint = (funding_mint * 1000) - push_mint;
    m_remote_balance_mint = push_mint;

    // Generate temporary channel ID
    m_temp_channel_id = ChannelId::GenerateTemporary();

    // Initialize HTLC manager
    m_htlc_manager.Initialize(
        config.max_htlc_value_in_flight_mint,
        config.max_accepted_htlcs,
        config.htlc_minimum_mint);

    m_state = ChannelState::INIT_SENT;
    EmitEvent(ChannelEvent::Type::STATE_CHANGED, "Channel opening initiated");

    return ChannelResult::OK;
}

ChannelResult Channel::InitializeAsAcceptor(
    const std::vector<uint8_t>& master_seed,
    uint64_t channel_index,
    const ChannelConfig& config)
{
    if (m_state != ChannelState::NONE) {
        return ChannelResult::INVALID_STATE;
    }

    if (!m_key_manager.Initialize(master_seed, channel_index)) {
        return ChannelResult::INTERNAL_ERROR;
    }

    m_is_opener = false;
    m_local_config = config;

    // Initialize HTLC manager
    m_htlc_manager.Initialize(
        config.max_htlc_value_in_flight_mint,
        config.max_accepted_htlcs,
        config.htlc_minimum_mint);

    return ChannelResult::OK;
}

ChannelResult Channel::ReceiveOpenChannel(
    const ChannelConfig& remote_config,
    const ChannelBasepoints& remote_basepoints,
    CAmount funding_mint,
    CAmount push_mint,
    const ChannelId& temp_channel_id)
{
    if (m_state != ChannelState::NONE) {
        return ChannelResult::INVALID_STATE;
    }

    m_remote_config = remote_config;
    m_key_manager.SetRemoteBasepoints(remote_basepoints);
    m_funding_mint = funding_mint;
    m_push_mint = push_mint;
    m_temp_channel_id = temp_channel_id;

    // Initial balances (we receive the push)
    m_local_balance_mint = push_mint;
    m_remote_balance_mint = (funding_mint * 1000) - push_mint;

    m_state = ChannelState::INIT_RECEIVED;
    EmitEvent(ChannelEvent::Type::STATE_CHANGED, "Received open_channel");

    return ChannelResult::OK;
}

ChannelResult Channel::ReceiveAcceptChannel(
    const ChannelConfig& remote_config,
    const ChannelBasepoints& remote_basepoints,
    const uint256& first_per_commitment_point)
{
    if (m_state != ChannelState::INIT_SENT) {
        return ChannelResult::INVALID_STATE;
    }

    m_remote_config = remote_config;
    m_key_manager.SetRemoteBasepoints(remote_basepoints);
    m_remote_current_per_commitment_point = first_per_commitment_point;

    m_state = ChannelState::ACCEPT_RECEIVED;
    EmitEvent(ChannelEvent::Type::STATE_CHANGED, "Received accept_channel");

    return ChannelResult::OK;
}

ChannelResult Channel::SetFundingOutpoint(
    const COutPoint& outpoint,
    const CTransaction& funding_tx)
{
    if (m_state != ChannelState::ACCEPT_RECEIVED &&
        m_state != ChannelState::ACCEPT_SENT) {
        return ChannelResult::INVALID_STATE;
    }

    m_funding.funding_outpoint = outpoint;
    m_funding.funding_mint = m_funding_mint;
    m_funding.local_funding_pubkey = m_key_manager.GetBasepoints().funding;
    m_funding.remote_funding_pubkey = m_key_manager.GetRemoteBasepoints().funding;
    m_funding.funding_script = m_key_manager.GetFundingScript();

    // Compute the actual channel ID
    m_channel_id = ChannelId::FromFundingOutpoint(outpoint);

    m_state = ChannelState::FUNDING_CREATED;
    return ChannelResult::OK;
}

ChannelResult Channel::ReceiveFundingCreated(
    const COutPoint& funding_outpoint,
    const std::vector<uint8_t>& signature)
{
    if (m_state != ChannelState::ACCEPT_SENT) {
        return ChannelResult::INVALID_STATE;
    }

    // Set funding info
    m_funding.funding_outpoint = funding_outpoint;
    m_funding.funding_mint = m_funding_mint;
    m_funding.local_funding_pubkey = m_key_manager.GetBasepoints().funding;
    m_funding.remote_funding_pubkey = m_key_manager.GetRemoteBasepoints().funding;
    m_funding.funding_script = m_key_manager.GetFundingScript();

    m_channel_id = ChannelId::FromFundingOutpoint(funding_outpoint);

    // Build and verify our first commitment
    m_current_local_commitment = BuildLocalCommitment();

    // Verify the signature on our commitment
    if (!VerifyCommitmentSignature(m_current_local_commitment, signature,
                                    m_funding.remote_funding_pubkey)) {
        return ChannelResult::INVALID_SIGNATURE;
    }

    m_current_local_commitment.remote_sig = signature;
    m_state = ChannelState::FUNDING_CREATED;

    return ChannelResult::OK;
}

ChannelResult Channel::ReceiveFundingSigned(const std::vector<uint8_t>& signature)
{
    if (m_state != ChannelState::FUNDING_CREATED) {
        return ChannelResult::INVALID_STATE;
    }

    // Build and verify our first commitment
    m_current_local_commitment = BuildLocalCommitment();

    // Verify the signature on our commitment
    if (!VerifyCommitmentSignature(m_current_local_commitment, signature,
                                    m_funding.remote_funding_pubkey)) {
        return ChannelResult::INVALID_SIGNATURE;
    }

    m_current_local_commitment.remote_sig = signature;
    m_state = ChannelState::AWAITING_FUNDING_DEPTH;

    EmitEvent(ChannelEvent::Type::STATE_CHANGED, "Awaiting funding confirmation");

    return ChannelResult::OK;
}

ChannelResult Channel::OnFundingConfirmed(int confirmations)
{
    if (m_state != ChannelState::AWAITING_FUNDING_DEPTH) {
        // Already confirmed or wrong state
        return ChannelResult::OK;
    }

    if (confirmations < m_local_config.minimum_depth) {
        return ChannelResult::FUNDING_NOT_CONFIRMED;
    }

    EmitEvent(ChannelEvent::Type::FUNDING_CONFIRMED,
              "Funding confirmed with " + std::to_string(confirmations) + " confirmations");

    return ChannelResult::OK;
}

ChannelResult Channel::OnFundingUnconfirmed()
{
    // Only revert from NORMAL state or similar active states
    if (m_state == ChannelState::NONE || m_state == ChannelState::CLOSED) {
        return ChannelResult::INVALID_STATE;
    }

    // Revert to awaiting funding depth
    m_state = ChannelState::AWAITING_FUNDING_DEPTH;

    EmitEvent(ChannelEvent::Type::ERROR,
              "Funding unconfirmed due to blockchain reorganization");

    return ChannelResult::OK;
}

ChannelResult Channel::ReceiveChannelReady(const uint256& second_per_commitment_point)
{
    if (m_state != ChannelState::AWAITING_FUNDING_DEPTH) {
        return ChannelResult::INVALID_STATE;
    }

    m_remote_next_per_commitment_point = second_per_commitment_point;
    m_state = ChannelState::NORMAL;

    EmitEvent(ChannelEvent::Type::CHANNEL_READY, "Channel is now operational");

    return ChannelResult::OK;
}

std::pair<ChannelResult, std::optional<uint64_t>> Channel::AddHtlc(
    CAmount amount_mint,
    const uint256& payment_hash,
    uint32_t cltv_expiry,
    const std::vector<uint8_t>& onion_blob)
{
    if (m_state != ChannelState::NORMAL) {
        return {ChannelResult::INVALID_STATE, std::nullopt};
    }

    if (IsShuttingDown()) {
        return {ChannelResult::SHUTDOWN_IN_PROGRESS, std::nullopt};
    }

    // Validate HTLC (min value, max in flight, max count, dust)
    auto validation = ValidateHtlc(amount_mint, cltv_expiry);
    if (validation != ChannelResult::OK) {
        return {validation, std::nullopt};
    }

    // Check if we have enough balance
    CAmount fee_for_htlc = CommitmentTxBuilder::CalculateCommitmentFee(
        m_feerate_per_kw, m_htlc_manager.GetPendingCount() + 1, true, true);

    if (m_local_balance_mint < amount_mint + (fee_for_htlc * 1000)) {
        return {ChannelResult::INSUFFICIENT_FUNDS, std::nullopt};
    }

    // Check channel reserve requirements
    // Adding this outgoing HTLC must not push us below the counterparty's required reserve
    if (!ValidateReserve(amount_mint, true /* outgoing */)) {
        return {ChannelResult::RESERVE_VIOLATION, std::nullopt};
    }

    // Add the HTLC
    auto htlc_id = m_htlc_manager.AddOutgoingHtlc(
        amount_mint, payment_hash, cltv_expiry, onion_blob);

    if (!htlc_id) {
        return {ChannelResult::CHANNEL_FULL, std::nullopt};
    }

    EmitHtlcEvent(ChannelEvent::Type::HTLC_ADDED, *htlc_id, payment_hash);

    return {ChannelResult::OK, htlc_id};
}

ChannelResult Channel::ReceiveHtlc(
    uint64_t htlc_id,
    CAmount amount_mint,
    const uint256& payment_hash,
    uint32_t cltv_expiry,
    const std::vector<uint8_t>& onion_blob)
{
    if (m_state != ChannelState::NORMAL) {
        return ChannelResult::INVALID_STATE;
    }

    // Validate HTLC (min value, max in flight, max count, dust)
    auto validation = ValidateHtlc(amount_mint, cltv_expiry);
    if (validation != ChannelResult::OK) {
        return validation;
    }

    // Check channel reserve requirements
    // Receiving this incoming HTLC must not push the remote party below our required reserve
    if (!ValidateReserve(amount_mint, false /* incoming */)) {
        return ChannelResult::RESERVE_VIOLATION;
    }

    if (!m_htlc_manager.AddIncomingHtlc(htlc_id, amount_mint, payment_hash, cltv_expiry, onion_blob)) {
        return ChannelResult::CHANNEL_FULL;
    }

    EmitHtlcEvent(ChannelEvent::Type::HTLC_ADDED, htlc_id, payment_hash);

    return ChannelResult::OK;
}

ChannelResult Channel::FulfillHtlc(uint64_t htlc_id, const uint256& preimage)
{
    const HTLC* htlc = m_htlc_manager.GetHtlc(htlc_id);
    if (!htlc) {
        return ChannelResult::UNKNOWN_HTLC;
    }

    if (!HtlcScriptBuilder::VerifyPreimage(preimage, htlc->payment_hash)) {
        return ChannelResult::INVALID_PREIMAGE;
    }

    if (!m_htlc_manager.FulfillHtlc(htlc_id, preimage)) {
        return ChannelResult::INTERNAL_ERROR;
    }

    EmitHtlcEvent(ChannelEvent::Type::HTLC_FULFILLED, htlc_id, htlc->payment_hash, preimage);

    return ChannelResult::OK;
}

ChannelResult Channel::ReceiveFulfillHtlc(uint64_t htlc_id, const uint256& preimage)
{
    return FulfillHtlc(htlc_id, preimage);
}

ChannelResult Channel::FailHtlc(uint64_t htlc_id, const std::vector<uint8_t>& reason)
{
    const HTLC* htlc = m_htlc_manager.GetHtlc(htlc_id);
    if (!htlc) {
        return ChannelResult::UNKNOWN_HTLC;
    }

    uint256 payment_hash = htlc->payment_hash;

    if (!m_htlc_manager.FailHtlc(htlc_id, reason)) {
        return ChannelResult::INTERNAL_ERROR;
    }

    EmitHtlcEvent(ChannelEvent::Type::HTLC_FAILED, htlc_id, payment_hash);

    return ChannelResult::OK;
}

ChannelResult Channel::ReceiveFailHtlc(uint64_t htlc_id, const std::vector<uint8_t>& reason)
{
    return FailHtlc(htlc_id, reason);
}

std::pair<ChannelResult, std::vector<uint8_t>> Channel::SignCommitment()
{
    if (m_state != ChannelState::NORMAL && m_state != ChannelState::SHUTDOWN_SENT &&
        m_state != ChannelState::SHUTDOWN_RECEIVED) {
        return {ChannelResult::INVALID_STATE, {}};
    }

    // Build the remote's commitment transaction
    m_current_remote_commitment = BuildRemoteCommitment();

    // Sign it with our funding key
    std::vector<uint8_t> signature;
    const wallet::CKey& funding_key = m_key_manager.GetSecrets().funding;
    if (!funding_key.Sign(m_current_remote_commitment.sighash, signature)) {
        return {ChannelResult::INTERNAL_ERROR, {}};
    }

    // Update HTLC states
    m_htlc_manager.OnCommitmentSigned(m_remote_commitment_number, false);

    EmitEvent(ChannelEvent::Type::COMMITMENT_SIGNED);

    return {ChannelResult::OK, signature};
}

ChannelResult Channel::ReceiveCommitmentSigned(
    const std::vector<uint8_t>& signature,
    const std::vector<std::vector<uint8_t>>& htlc_signatures)
{
    if (m_state != ChannelState::NORMAL && m_state != ChannelState::SHUTDOWN_SENT &&
        m_state != ChannelState::SHUTDOWN_RECEIVED) {
        return ChannelResult::INVALID_STATE;
    }

    // Build our commitment transaction
    auto new_commitment = BuildLocalCommitment();

    // Verify the signature from remote party
    if (!VerifyCommitmentSignature(new_commitment, signature,
                                    m_funding.remote_funding_pubkey)) {
        return ChannelResult::INVALID_SIGNATURE;
    }

    // Update state
    m_current_local_commitment = std::move(new_commitment);
    m_current_local_commitment.remote_sig = signature;
    m_htlc_manager.OnCommitmentSigned(m_local_commitment_number, true);

    // Apply pending fee update
    ApplyPendingFeeUpdate();

    return ChannelResult::OK;
}

std::tuple<ChannelResult, uint256, uint256> Channel::RevokeAndAck()
{
    // Get the secret for the current commitment (about to be revoked)
    uint256 per_commitment_secret = m_key_manager.GetPerCommitmentSecret(m_local_commitment_number);

    // Advance to next commitment
    ++m_local_commitment_number;

    // Get the next per-commitment point
    uint256 next_per_commitment_point = m_key_manager.GetPerCommitmentPoint(m_local_commitment_number);

    return {ChannelResult::OK, per_commitment_secret, next_per_commitment_point};
}

ChannelResult Channel::ReceiveRevokeAndAck(
    const uint256& per_commitment_secret,
    const uint256& next_per_commitment_point)
{
    // Verify the secret matches the expected per-commitment point
    // The revealed secret should derive to the current remote per-commitment point
    uint256 derived_point = CommitmentSecretGenerator::DerivePoint(per_commitment_secret);

    if (derived_point != m_remote_current_per_commitment_point) {
        // The revealed secret is invalid - it doesn't match what we expected
        // This could be an attack or protocol violation
        return ChannelResult::INVALID_COMMITMENT;
    }

    // Verify the next per-commitment point is not null
    if (next_per_commitment_point.IsNull()) {
        return ChannelResult::INVALID_COMMITMENT;
    }

    // Verify the next per-commitment point is different from the current one
    // (each commitment should have a unique point)
    if (next_per_commitment_point == m_remote_current_per_commitment_point) {
        return ChannelResult::INVALID_COMMITMENT;
    }

    // Store the revealed secret
    if (!m_key_manager.StoreRemoteSecret(m_remote_commitment_number, per_commitment_secret)) {
        return ChannelResult::INVALID_COMMITMENT;
    }

    // Update remote commitment number
    ++m_remote_commitment_number;

    // Store next per-commitment point
    m_remote_current_per_commitment_point = m_remote_next_per_commitment_point;
    m_remote_next_per_commitment_point = next_per_commitment_point;

    // Update HTLC states
    m_htlc_manager.OnRevocationReceived(m_remote_commitment_number - 1);

    EmitEvent(ChannelEvent::Type::REVOCATION_RECEIVED);

    return ChannelResult::OK;
}

ChannelResult Channel::UpdateFee(uint32_t feerate_per_kw)
{
    if (m_state != ChannelState::NORMAL) {
        return ChannelResult::INVALID_STATE;
    }

    if (!m_is_opener) {
        // Only the funder can update fees
        return ChannelResult::INVALID_STATE;
    }

    // Validate fee rate bounds
    if (!ValidateFeeRate(feerate_per_kw)) {
        return ChannelResult::FEE_TOO_LOW;  // or FEE_TOO_HIGH
    }

    m_pending_feerate_per_kw = feerate_per_kw;
    return ChannelResult::OK;
}

ChannelResult Channel::ReceiveUpdateFee(uint32_t feerate_per_kw)
{
    if (m_state != ChannelState::NORMAL) {
        return ChannelResult::INVALID_STATE;
    }

    if (m_is_opener) {
        // We should be receiving this, not sending
        return ChannelResult::INVALID_STATE;
    }

    // Validate fee rate bounds
    if (!ValidateFeeRate(feerate_per_kw)) {
        if (feerate_per_kw < ChannelConfig::MIN_FEERATE_PER_KW) {
            return ChannelResult::FEE_TOO_LOW;
        }
        return ChannelResult::FEE_TOO_HIGH;
    }

    // Check that the new fee doesn't put us below reserve
    CAmount new_fee = CommitmentTxBuilder::CalculateCommitmentFee(
        feerate_per_kw, m_htlc_manager.GetPendingCount(), true, true);

    // Fee increase comes from the opener's balance
    // We need to verify they can still cover the reserve after paying the fee
    CAmount opener_balance_mint = m_is_opener ? m_local_balance_mint : m_remote_balance_mint;
    CAmount new_fee_mint = new_fee * 1000;

    if (opener_balance_mint - new_fee_mint < m_local_config.channel_reserve_mint * 1000) {
        return ChannelResult::INSUFFICIENT_FUNDS;
    }

    m_pending_feerate_per_kw = feerate_per_kw;
    return ChannelResult::OK;
}

ChannelResult Channel::InitiateShutdown(const CScript& script_pubkey)
{
    if (m_state != ChannelState::NORMAL) {
        return ChannelResult::INVALID_STATE;
    }

    m_local_shutdown_script = script_pubkey;
    m_state = ChannelState::SHUTDOWN_SENT;

    EmitEvent(ChannelEvent::Type::STATE_CHANGED, "Shutdown initiated");

    return ChannelResult::OK;
}

ChannelResult Channel::ReceiveShutdown(const CScript& script_pubkey)
{
    if (m_state != ChannelState::NORMAL && m_state != ChannelState::SHUTDOWN_SENT) {
        return ChannelResult::INVALID_STATE;
    }

    m_remote_shutdown_script = script_pubkey;

    if (m_state == ChannelState::NORMAL) {
        m_state = ChannelState::SHUTDOWN_RECEIVED;
    } else {
        m_state = ChannelState::CLOSING_NEGOTIATION;
    }

    EmitEvent(ChannelEvent::Type::SHUTDOWN_RECEIVED);

    return ChannelResult::OK;
}

std::pair<ChannelResult, std::vector<uint8_t>> Channel::SignClosing(CAmount fee_mint)
{
    if (m_state != ChannelState::CLOSING_NEGOTIATION &&
        m_state != ChannelState::SHUTDOWN_SENT &&
        m_state != ChannelState::SHUTDOWN_RECEIVED) {
        return {ChannelResult::INVALID_STATE, {}};
    }

    // Build closing transaction
    CAmount local_amount = m_local_balance_mint / 1000;
    CAmount remote_amount = m_remote_balance_mint / 1000;

    // Fee is paid by the funder
    if (m_is_opener) {
        local_amount -= fee_mint;
    } else {
        remote_amount -= fee_mint;
    }

    CTransaction closing_tx = ClosingTxBuilder::Build(
        m_funding,
        m_local_shutdown_script,
        m_remote_shutdown_script,
        local_amount,
        remote_amount,
        fee_mint);

    // Sign with our funding key
    uint256 sighash = ClosingTxBuilder::ComputeClosingSighash(
        closing_tx, m_funding.funding_script, m_funding.funding_mint);

    std::vector<uint8_t> signature;
    const wallet::CKey& funding_key = m_key_manager.GetSecrets().funding;
    if (!funding_key.Sign(sighash, signature)) {
        return {ChannelResult::INTERNAL_ERROR, {}};
    }

    m_last_closing_fee = fee_mint;
    m_state = ChannelState::CLOSING_NEGOTIATION;

    return {ChannelResult::OK, signature};
}

std::pair<ChannelResult, std::optional<CTransaction>> Channel::ReceiveClosingSigned(
    CAmount fee_mint,
    const std::vector<uint8_t>& signature)
{
    if (m_state != ChannelState::CLOSING_NEGOTIATION) {
        return {ChannelResult::INVALID_STATE, std::nullopt};
    }

    // Check if we agree on the fee
    if (fee_mint == m_last_closing_fee || m_last_closing_fee == 0) {
        // Build final closing transaction
        CAmount local_amount = m_local_balance_mint / 1000;
        CAmount remote_amount = m_remote_balance_mint / 1000;

        if (m_is_opener) {
            local_amount -= fee_mint;
        } else {
            remote_amount -= fee_mint;
        }

        CTransaction closing_tx = ClosingTxBuilder::Build(
            m_funding,
            m_local_shutdown_script,
            m_remote_shutdown_script,
            local_amount,
            remote_amount,
            fee_mint);

        m_state = ChannelState::CLOSED;
        m_close_type = CloseType::COOPERATIVE;

        EmitEvent(ChannelEvent::Type::CLOSED, "Channel closed cooperatively");

        return {ChannelResult::OK, closing_tx};
    }

    // Continue negotiation
    m_last_closing_fee = fee_mint;
    return {ChannelResult::OK, std::nullopt};
}

std::pair<ChannelResult, CTransaction> Channel::ForceClose()
{
    if (m_state == ChannelState::CLOSED || m_state == ChannelState::FORCE_CLOSED) {
        return {ChannelResult::INVALID_STATE, CTransaction()};
    }

    // Broadcast our latest commitment transaction
    m_state = ChannelState::FORCE_CLOSED;
    m_close_type = CloseType::LOCAL_FORCE;

    EmitEvent(ChannelEvent::Type::CLOSED, "Channel force-closed");

    return {ChannelResult::OK, m_current_local_commitment.tx};
}

std::pair<ChannelResult, std::vector<CTransaction>> Channel::HandleBreach(
    const CTransaction& revoked_commitment,
    uint64_t commitment_number)
{
    std::vector<CTransaction> penalty_txs;

    // Verify we have the secret for this commitment
    if (!m_key_manager.CanRevoke(commitment_number)) {
        return {ChannelResult::INVALID_COMMITMENT, penalty_txs};
    }

    // Get the revocation secret from stored secrets
    auto revocation_secret_opt = m_key_manager.GetRemoteSecret(commitment_number);
    if (!revocation_secret_opt) {
        return {ChannelResult::INVALID_COMMITMENT, penalty_txs};
    }
    uint256 revocation_secret = *revocation_secret_opt;

    // Get our revocation basepoint secret for signing
    const wallet::CKey& revocation_basepoint_secret = m_key_manager.GetSecrets().revocation;

    // Determine destination script for penalty funds
    // Use shutdown script if set, otherwise derive from payment key
    CScript destination;
    if (!m_local_shutdown_script.empty()) {
        destination = m_local_shutdown_script;
    } else {
        // Create P2PKH script to our payment pubkey
        const wallet::CPubKey& payment_pubkey = m_key_manager.GetBasepoints().payment;
        destination = CScript() << OP_DUP << OP_HASH160
                                << std::vector<uint8_t>(payment_pubkey.begin(), payment_pubkey.end())
                                << OP_EQUALVERIFY << OP_CHECKSIG;
    }

    // Parse the revoked commitment to identify outputs
    // The to_local output is typically the first non-dust output with a CSV-locked script
    std::vector<CommitmentOutput> htlc_outputs;
    std::optional<CommitmentOutput> to_local_output;

    for (size_t i = 0; i < revoked_commitment.vout.size(); ++i) {
        const CTxOut& out = revoked_commitment.vout[i];

        // Skip dust outputs
        if (out.nValue < m_local_config.dust_limit_mint) {
            continue;
        }

        // Create a CommitmentOutput for each output
        // In a revoked commitment from the remote party, the "to_local" output
        // (from their perspective) is what we can claim with the revocation key
        CommitmentOutput co;
        co.output_index = static_cast<uint32_t>(i);
        co.amount_base = out.nValue;
        co.script_pubkey = CScript(out.scriptPubKey.begin(), out.scriptPubKey.end());

        // For simplicity, treat the largest output as to_local (their balance)
        // and other non-standard outputs as potential HTLCs
        // A full implementation would parse the script to identify output types
        if (!to_local_output || out.nValue > to_local_output->amount_base) {
            if (to_local_output) {
                // Previous candidate becomes an HTLC candidate
                htlc_outputs.push_back(*to_local_output);
            }
            co.type = CommitmentOutputType::TO_LOCAL;
            to_local_output = co;
        } else {
            // Treat as potential HTLC
            co.type = CommitmentOutputType::OFFERED_HTLC;
            htlc_outputs.push_back(co);
        }
    }

    // Build penalty transaction for to_local output
    if (to_local_output) {
        CTransaction penalty = PenaltyTxBuilder::BuildToLocalPenalty(
            revoked_commitment,
            *to_local_output,
            revocation_secret,
            revocation_basepoint_secret,
            destination,
            m_feerate_per_kw);

        if (!penalty.vin.empty()) {
            penalty_txs.push_back(std::move(penalty));
        }
    }

    // Build penalty transactions for HTLC outputs
    auto htlc_penalties = PenaltyTxBuilder::BuildHtlcPenalties(
        revoked_commitment,
        htlc_outputs,
        revocation_secret,
        revocation_basepoint_secret,
        destination,
        m_feerate_per_kw);

    for (auto& tx : htlc_penalties) {
        penalty_txs.push_back(std::move(tx));
    }

    m_state = ChannelState::BREACHED;
    m_close_type = CloseType::BREACH_REMEDY;

    EmitEvent(ChannelEvent::Type::BREACH_DETECTED,
              "Revoked commitment detected, " + std::to_string(penalty_txs.size()) + " penalty tx(s) created");

    return {ChannelResult::OK, penalty_txs};
}

bool Channel::IsShuttingDown() const
{
    return m_state == ChannelState::SHUTDOWN_SENT ||
           m_state == ChannelState::SHUTDOWN_RECEIVED ||
           m_state == ChannelState::CLOSING_NEGOTIATION ||
           m_state == ChannelState::CLOSING_SIGNED;
}

bool Channel::IsClosed() const
{
    return m_state == ChannelState::CLOSED ||
           m_state == ChannelState::FORCE_CLOSED ||
           m_state == ChannelState::BREACHED ||
           m_state == ChannelState::ABANDONED;
}

const ChannelBasepoints& Channel::GetLocalBasepoints() const
{
    return m_key_manager.GetBasepoints();
}

const ChannelBasepoints& Channel::GetRemoteBasepoints() const
{
    return m_key_manager.GetRemoteBasepoints();
}

size_t Channel::GetPendingHtlcCount() const
{
    return m_htlc_manager.GetPendingCount();
}

CAmount Channel::GetPendingHtlcValueMint() const
{
    return m_htlc_manager.GetTotalPendingMint();
}

uint256 Channel::GetNextPerCommitmentPoint() const
{
    return m_key_manager.GetPerCommitmentPoint(m_local_commitment_number);
}

wallet::CKey Channel::DeriveRevocationKey(const uint256& per_commitment_secret) const
{
    // Get our revocation basepoint secret
    const wallet::CKey& revocation_basepoint_secret = m_key_manager.GetSecrets().revocation;

    // Derive the full revocation keypair using our basepoint secret
    // and the counterparty's revealed per-commitment secret
    return LightningKeyDerivation::DeriveRevocationPrivKey(
        revocation_basepoint_secret, per_commitment_secret);
}

void Channel::EmitEvent(ChannelEvent::Type type, const std::string& message)
{
    if (m_event_callback) {
        ChannelEvent event;
        event.type = type;
        event.channel_id = m_channel_id;
        event.message = message;
        m_event_callback(event);
    }
}

void Channel::EmitHtlcEvent(ChannelEvent::Type type, uint64_t htlc_id,
                            const uint256& payment_hash, const uint256& preimage)
{
    if (m_event_callback) {
        ChannelEvent event;
        event.type = type;
        event.channel_id = m_channel_id;
        event.htlc_id = htlc_id;
        event.payment_hash = payment_hash;
        if (!preimage.IsNull()) {
            event.preimage = preimage;
        }
        m_event_callback(event);
    }
}

ChannelResult Channel::ValidateHtlc(CAmount amount_mint, uint32_t cltv_expiry) const
{
    // Check minimum HTLC value
    if (amount_mint < m_remote_config.htlc_minimum_mint) {
        return ChannelResult::DUST_HTLC;
    }

    // Check max HTLC value in flight
    if (m_htlc_manager.GetTotalPendingMint() + amount_mint > m_remote_config.max_htlc_value_in_flight_mint) {
        return ChannelResult::MAX_HTLC_VALUE_EXCEEDED;
    }

    // Check max number of HTLCs
    if (m_htlc_manager.GetPendingCount() >= m_remote_config.max_accepted_htlcs) {
        return ChannelResult::CHANNEL_FULL;
    }

    // Check if HTLC would be dust on commitment transaction
    // HTLC outputs must be above the dust limit to appear on chain
    CAmount htlc_value_base = amount_mint / 1000;  // Convert milli-satoshis to base units
    if (htlc_value_base < m_remote_config.dust_limit_mint) {
        return ChannelResult::DUST_HTLC;
    }

    // Calculate fee impact of adding this HTLC
    CAmount fee_per_htlc = CommitmentTxBuilder::CalculateHtlcFee(m_feerate_per_kw, true);
    CAmount trimmed_htlc_threshold = m_remote_config.dust_limit_mint + fee_per_htlc;

    // HTLC would be trimmed if value < dust_limit + htlc_fee
    if (htlc_value_base < trimmed_htlc_threshold) {
        // HTLC is "trim to dust" - the value minus fees would be below dust
        // This is still valid but the HTLC won't appear on the commitment tx
        // Log for informational purposes but allow it
    }

    return ChannelResult::OK;
}

bool Channel::ValidateReserve(CAmount amount_mint, bool is_outgoing) const
{
    // Calculate new balance after HTLC
    CAmount new_local_balance = m_local_balance_mint;
    CAmount new_remote_balance = m_remote_balance_mint;

    if (is_outgoing) {
        // Outgoing HTLC: deducted from our balance
        new_local_balance -= amount_mint;
    } else {
        // Incoming HTLC: deducted from their balance
        new_remote_balance -= amount_mint;
    }

    // Calculate fee impact (fees come from channel opener's balance)
    CAmount fee_for_htlc = CommitmentTxBuilder::CalculateCommitmentFee(
        m_feerate_per_kw, m_htlc_manager.GetPendingCount() + 1, true, true);
    CAmount total_fees_mint = fee_for_htlc * 1000;  // Convert to milli-satoshis

    // The opener pays fees
    if (m_is_opener) {
        new_local_balance -= total_fees_mint;
    } else {
        new_remote_balance -= total_fees_mint;
    }

    // Convert to base units for comparison with reserve
    CAmount local_balance_base = new_local_balance / 1000;
    CAmount remote_balance_base = new_remote_balance / 1000;

    // Check channel reserves
    // We must maintain our counterparty's required reserve
    if (local_balance_base < m_remote_config.channel_reserve_mint) {
        return false;  // Our balance would go below what they require
    }

    // They must maintain our required reserve
    if (remote_balance_base < m_local_config.channel_reserve_mint) {
        return false;  // Their balance would go below what we require
    }

    return true;
}

CAmount Channel::CalculateAvailableBalance() const
{
    // Calculate how much we can send, accounting for:
    // 1. Current pending HTLCs
    // 2. Reserve requirements
    // 3. Fee requirements

    CAmount pending_outgoing = 0;
    for (const auto* htlc : m_htlc_manager.GetPendingHtlcs()) {
        if (htlc->direction == HtlcDirection::OFFERED) {
            pending_outgoing += htlc->amount_mint;
        }
    }

    // Base available = our balance - pending outgoing
    CAmount available = m_local_balance_mint - pending_outgoing;

    // Deduct fees if we're the opener
    if (m_is_opener) {
        CAmount fee_for_current = CommitmentTxBuilder::CalculateCommitmentFee(
            m_feerate_per_kw, m_htlc_manager.GetPendingCount() + 1, true, true);
        available -= fee_for_current * 1000;
    }

    // Deduct reserve (counterparty's required reserve for us)
    available -= m_remote_config.channel_reserve_mint * 1000;

    return available > 0 ? available : 0;
}

CAmount Channel::GetHtlcDustThreshold() const
{
    // Calculate the threshold below which HTLCs are considered dust
    // This includes the dust limit plus the fee to claim the HTLC
    CAmount fee_per_htlc = CommitmentTxBuilder::CalculateHtlcFee(m_feerate_per_kw, true);
    return m_remote_config.dust_limit_mint + fee_per_htlc;
}

bool Channel::ValidateFeeRate(uint32_t feerate_per_kw) const
{
    // Check minimum fee rate (prevents channel becoming uneconomical)
    if (feerate_per_kw < ChannelConfig::MIN_FEERATE_PER_KW) {
        return false;
    }

    // Check maximum fee rate (prevents fee griefing attacks)
    if (feerate_per_kw > ChannelConfig::MAX_FEERATE_PER_KW) {
        return false;
    }

    // Additional check: fee rate shouldn't be > 10x or < 0.1x current rate
    // This prevents sudden dramatic fee changes that could be exploitative
    if (m_feerate_per_kw > 0) {
        if (feerate_per_kw > m_feerate_per_kw * 10) {
            return false;  // More than 10x increase
        }
        if (feerate_per_kw * 10 < m_feerate_per_kw) {
            return false;  // More than 10x decrease
        }
    }

    return true;
}

ChannelResult Channel::ValidateFeeRateChange(uint32_t new_feerate, std::string& error) const
{
    // Minimum fee rate
    if (new_feerate < ChannelConfig::MIN_FEERATE_PER_KW) {
        error = "Fee rate below minimum (" + std::to_string(ChannelConfig::MIN_FEERATE_PER_KW) + ")";
        return ChannelResult::FEE_TOO_LOW;
    }

    // Maximum fee rate
    if (new_feerate > ChannelConfig::MAX_FEERATE_PER_KW) {
        error = "Fee rate above maximum (" + std::to_string(ChannelConfig::MAX_FEERATE_PER_KW) + ")";
        return ChannelResult::FEE_TOO_HIGH;
    }

    // Calculate new commitment fee
    CAmount new_fee = CommitmentTxBuilder::CalculateCommitmentFee(
        new_feerate, m_htlc_manager.GetPendingCount(), true, true);
    CAmount new_fee_mint = new_fee * 1000;

    // Get opener's balance (they pay fees)
    CAmount opener_balance_mint = m_is_opener ? m_local_balance_mint : m_remote_balance_mint;
    CAmount opener_reserve_mint = m_is_opener ?
        m_remote_config.channel_reserve_mint * 1000 :
        m_local_config.channel_reserve_mint * 1000;

    // Check opener can still cover reserve after paying new fee
    if (opener_balance_mint - new_fee_mint < opener_reserve_mint) {
        error = "Fee increase would push opener below channel reserve";
        return ChannelResult::RESERVE_VIOLATION;
    }

    return ChannelResult::OK;
}

ChannelResult Channel::ValidateCommitment(const CommitmentTx& commitment) const
{
    // Basic validation
    if (commitment.tx.vin.empty() || commitment.tx.vout.empty()) {
        return ChannelResult::INVALID_COMMITMENT;
    }

    return ChannelResult::OK;
}

CommitmentTx Channel::BuildLocalCommitment() const
{
    auto htlcs = m_htlc_manager.GetHtlcsForCommitment(m_local_commitment_number, true);
    auto keys = m_key_manager.DeriveLocalCommitmentKeys(m_local_commitment_number);

    return CommitmentTxBuilder::Build(
        m_funding,
        m_local_config,
        keys,
        m_local_commitment_number,
        m_local_balance_mint,
        m_remote_balance_mint,
        htlcs,
        m_feerate_per_kw,
        true,
        m_key_manager.GetObscuringFactor());
}

CommitmentTx Channel::BuildRemoteCommitment() const
{
    auto htlcs = m_htlc_manager.GetHtlcsForCommitment(m_remote_commitment_number, false);
    auto keys = m_key_manager.DeriveRemoteCommitmentKeys(
        m_remote_commitment_number, m_remote_current_per_commitment_point);

    return CommitmentTxBuilder::Build(
        m_funding,
        m_remote_config,
        keys,
        m_remote_commitment_number,
        m_remote_balance_mint,  // Swapped for remote perspective
        m_local_balance_mint,
        htlcs,
        m_feerate_per_kw,
        false,
        m_key_manager.GetObscuringFactor());
}

void Channel::UpdateBalancesForHtlc(const HTLC& htlc, bool adding)
{
    CAmount amount = htlc.amount_mint;

    if (adding) {
        if (htlc.direction == HtlcDirection::OFFERED) {
            m_local_balance_mint -= amount;
        } else {
            m_remote_balance_mint -= amount;
        }
    } else {
        if (htlc.direction == HtlcDirection::OFFERED) {
            // Fulfilled: amount goes to remote
            m_remote_balance_mint += amount;
        } else {
            // Fulfilled: amount goes to local
            m_local_balance_mint += amount;
        }
    }
}

void Channel::ApplyPendingFeeUpdate()
{
    if (m_pending_feerate_per_kw > 0) {
        m_feerate_per_kw = m_pending_feerate_per_kw;
        m_pending_feerate_per_kw = 0;
    }
}

// ============================================================================
// ChannelManager
// ============================================================================

std::shared_ptr<Channel> ChannelManager::CreateChannel(
    const std::vector<uint8_t>& master_seed,
    const ChannelConfig& config,
    CAmount funding_mint,
    CAmount push_mint)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto channel = std::make_shared<Channel>();
    auto result = channel->InitializeAsOpener(
        master_seed, m_next_channel_index++, config, funding_mint, push_mint);

    if (result != ChannelResult::OK) {
        return nullptr;
    }

    m_channels[channel->GetTempChannelId()] = channel;
    return channel;
}

std::shared_ptr<Channel> ChannelManager::AcceptChannel(
    const std::vector<uint8_t>& master_seed,
    const ChannelConfig& config)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto channel = std::make_shared<Channel>();
    auto result = channel->InitializeAsAcceptor(
        master_seed, m_next_channel_index++, config);

    if (result != ChannelResult::OK) {
        return nullptr;
    }

    return channel;
}

std::shared_ptr<Channel> ChannelManager::GetChannel(const ChannelId& channel_id)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_channels.find(channel_id);
    if (it != m_channels.end()) {
        return it->second;
    }
    return nullptr;
}

std::vector<std::shared_ptr<Channel>> ChannelManager::GetAllChannels()
{
    std::lock_guard<std::mutex> lock(m_mutex);

    std::vector<std::shared_ptr<Channel>> result;
    for (const auto& [id, channel] : m_channels) {
        result.push_back(channel);
    }
    return result;
}

std::vector<std::shared_ptr<Channel>> ChannelManager::GetChannelsByState(ChannelState state)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    std::vector<std::shared_ptr<Channel>> result;
    for (const auto& [id, channel] : m_channels) {
        if (channel->GetState() == state) {
            result.push_back(channel);
        }
    }
    return result;
}

void ChannelManager::RemoveChannel(const ChannelId& channel_id)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_channels.erase(channel_id);
}

CAmount ChannelManager::GetTotalLocalBalance() const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    CAmount total = 0;
    for (const auto& [id, channel] : m_channels) {
        if (channel->IsReady()) {
            total += channel->GetLocalBalance();
        }
    }
    return total;
}

CAmount ChannelManager::GetTotalCapacity() const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    CAmount total = 0;
    for (const auto& [id, channel] : m_channels) {
        if (!channel->IsClosed()) {
            total += channel->GetCapacity();
        }
    }
    return total;
}

// ============================================================================
// Zero-Conf Channel Support (IIP-417)
// ============================================================================

ChannelResult Channel::HandleFundingReorg() {
    // If funding becomes unconfirmed due to reorg, we must handle it carefully
    if (m_funding_confirmed) {
        m_funding_confirmed = false;

        // For zero-conf channels, a reorg is dangerous - the opener could double-spend
        if (IsZeroConf() && !IsZeroConfSafe()) {
            // Force close to protect our funds
            EmitEvent(ChannelEvent::Type::ERROR,
                "Funding reorg detected on untrusted zero-conf channel, force closing");
            m_state = ChannelState::FORCE_CLOSED;
            return ChannelResult::FUNDING_NOT_CONFIRMED;
        }

        // For regular channels, just go back to awaiting confirmation
        if (m_state == ChannelState::NORMAL) {
            m_state = ChannelState::AWAITING_FUNDING_DEPTH;
            EmitEvent(ChannelEvent::Type::STATE_CHANGED,
                "Funding reorg detected, awaiting reconfirmation");
        }
    }
    return ChannelResult::OK;
}

// ============================================================================
// Splicing Support (IIP-415)
// ============================================================================

ChannelResult Channel::InitiateSpliceIn(CAmount additional_mint, uint32_t feerate) {
    if (m_state != ChannelState::NORMAL) {
        return ChannelResult::INVALID_STATE;
    }

    if (m_splice_in_progress) {
        return ChannelResult::INVALID_STATE;  // Already splicing
    }

    if (additional_mint <= 0) {
        return ChannelResult::INSUFFICIENT_FUNDS;
    }

    m_splice_in_progress = true;
    m_splice_contribution = additional_mint;

    EmitEvent(ChannelEvent::Type::STATE_CHANGED,
        "Initiating splice-in for " + std::to_string(additional_mint) + " mint");

    return ChannelResult::OK;
}

ChannelResult Channel::InitiateSpliceOut(CAmount withdrawal_mint,
                                          const CScript& withdrawal_script,
                                          uint32_t feerate) {
    if (m_state != ChannelState::NORMAL) {
        return ChannelResult::INVALID_STATE;
    }

    if (m_splice_in_progress) {
        return ChannelResult::INVALID_STATE;
    }

    // Check we have enough balance to withdraw
    if (withdrawal_mint > m_local_balance_mint) {
        return ChannelResult::INSUFFICIENT_FUNDS;
    }

    // Check channel reserve is maintained
    if (m_local_balance_mint - withdrawal_mint < m_remote_config.channel_reserve_mint * 1000) {
        return ChannelResult::RESERVE_VIOLATION;
    }

    m_splice_in_progress = true;
    m_splice_contribution = -withdrawal_mint;  // Negative = out

    EmitEvent(ChannelEvent::Type::STATE_CHANGED,
        "Initiating splice-out for " + std::to_string(withdrawal_mint) + " mint");

    return ChannelResult::OK;
}

ChannelResult Channel::ReceiveSpliceInit(CAmount their_contribution, uint32_t feerate,
                                          uint32_t locktime, const wallet::CPubKey& funding_pubkey) {
    if (m_state != ChannelState::NORMAL) {
        return ChannelResult::INVALID_STATE;
    }

    if (m_splice_in_progress) {
        return ChannelResult::INVALID_STATE;
    }

    // Validate their contribution makes sense
    if (their_contribution < 0) {
        // Splice-out: check they have enough balance
        if (-their_contribution > m_remote_balance_mint) {
            return ChannelResult::INSUFFICIENT_FUNDS;
        }
    }

    m_splice_in_progress = true;
    m_splice_funding_pubkey = funding_pubkey;

    EmitEvent(ChannelEvent::Type::STATE_CHANGED,
        "Received splice_init, contribution=" + std::to_string(their_contribution));

    return ChannelResult::OK;
}

ChannelResult Channel::ReceiveSpliceAck(CAmount their_contribution,
                                         const wallet::CPubKey& funding_pubkey) {
    if (!m_splice_in_progress) {
        return ChannelResult::INVALID_STATE;
    }

    m_splice_funding_pubkey = funding_pubkey;

    EmitEvent(ChannelEvent::Type::STATE_CHANGED,
        "Received splice_ack, their contribution=" + std::to_string(their_contribution));

    // Now proceed to interactive transaction construction
    return ChannelResult::OK;
}

ChannelResult Channel::ReceiveSpliceLocked(const uint256& splice_txid) {
    if (!m_splice_in_progress) {
        return ChannelResult::INVALID_STATE;
    }

    // Verify this is the splice tx we're expecting
    if (m_pending_splice_txid != splice_txid && !m_pending_splice_txid.IsNull()) {
        return ChannelResult::INVALID_COMMITMENT;
    }

    // Update channel capacity
    m_funding_mint += m_splice_contribution;

    // Update balances based on contribution
    if (m_splice_contribution > 0) {
        m_local_balance_mint += m_splice_contribution * 1000;
    } else {
        m_local_balance_mint += m_splice_contribution * 1000;  // Negative, reduces balance
    }

    m_splice_in_progress = false;
    m_splice_contribution = 0;
    m_pending_splice_txid = uint256();

    EmitEvent(ChannelEvent::Type::STATE_CHANGED,
        "Splice completed, new capacity=" + std::to_string(m_funding_mint));

    return ChannelResult::OK;
}

} // namespace lightning
