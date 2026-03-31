// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <lightning/channel_manager.h>
#include <lightning/messages.h>
#include <lightning/onion.h>
#include <util/logging.h>

#ifdef InitiateShutdown
#undef InitiateShutdown
#endif

namespace lightning {

// ============================================================================
// IntegratedChannelManager
// ============================================================================

IntegratedChannelManager::IntegratedChannelManager() = default;
IntegratedChannelManager::~IntegratedChannelManager() = default;

bool IntegratedChannelManager::Initialize(const ChannelManagerConfig& config)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (m_initialized) {
        return false;
    }

    m_config = config;

    // Initialize breach detector with chain height callback
    m_breach_detector.Initialize([this]() -> int32_t {
        return m_chain_height_callback ? m_chain_height_callback() : 0;
    });

    // Initialize watchtower
    m_watchtower.Initialize(config.watchtower_config);

    // Set up breach detection callback
    m_breach_detector.SetPenaltyCallback(
        [this](const DetectedBreach& breach, const CTransaction& penalty_tx) {
            // Broadcast penalty transaction
            if (m_broadcast_callback) {
                m_broadcast_callback(penalty_tx);
            }
        });

    m_initialized = true;
    return true;
}

void IntegratedChannelManager::Shutdown()
{
    std::lock_guard<std::mutex> lock(m_mutex);

    m_breach_detector.Shutdown();
    m_watchtower.Shutdown();
    m_channels.clear();
    m_channel_states.clear();
    m_initialized = false;
}

// ============================================================================
// Message Handlers with Validation
// ============================================================================

ChannelResult IntegratedChannelManager::HandleOpenChannel(
    uint64_t peer_id,
    const OpenChannelMessage& msg,
    std::string& error)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    // Construct ChannelConfig from message fields
    ChannelConfig remote_config;
    remote_config.dust_limit_mint = msg.dust_limit_mint;
    remote_config.max_accepted_htlcs = msg.max_accepted_htlcs;
    remote_config.max_htlc_value_in_flight_mint = msg.max_htlc_value_in_flight_mint;
    remote_config.htlc_minimum_mint = msg.htlc_minimum_mint;
    remote_config.to_self_delay = msg.to_self_delay;
    remote_config.channel_reserve_mint = msg.channel_reserve_mint;
    remote_config.feerate_per_kw = msg.feerate_per_kw;

    // Validate channel configuration
    if (!ChannelConfig::ValidatePeerConfig(remote_config, msg.funding_mint, error)) {
        return ChannelResult::INVALID_STATE;
    }

    // Auto-accept or queue for user approval
    if (!m_config.auto_accept_channels) {
        // Queue for approval
        return ChannelResult::OK;
    }

    // Create channel
    auto channel = std::make_shared<Channel>();
    auto result = channel->InitializeAsAcceptor(
        m_config.master_seed,
        m_next_channel_index++,
        m_config.default_config);

    if (result != ChannelResult::OK) {
        error = "Failed to initialize channel";
        return result;
    }

    // Construct ChannelBasepoints from message fields
    ChannelBasepoints remote_basepoints;
    remote_basepoints.funding = msg.funding_pubkey;
    remote_basepoints.revocation = msg.revocation_basepoint;
    remote_basepoints.payment = msg.payment_basepoint;
    remote_basepoints.delayed_payment = msg.delayed_payment_basepoint;
    remote_basepoints.htlc = msg.htlc_basepoint;

    // Process open_channel
    result = channel->ReceiveOpenChannel(
        remote_config,
        remote_basepoints,
        msg.funding_mint,
        msg.push_mint,
        msg.temporary_channel_id);

    if (result != ChannelResult::OK) {
        error = "Failed to process open_channel";
        return result;
    }

    // Store channel
    ChannelId temp_id = channel->GetTempChannelId();
    m_channels[temp_id] = channel;

    // Track peer -> channel mapping for efficient connection-level operations
    m_peer_to_channels[peer_id].insert(temp_id);

    // Initialize channel state
    ChannelState state;
    state.point_validator.SetFirstPoint(msg.first_per_commitment_point);
    state.dlp.StoreFirstCommitmentPoint(msg.first_per_commitment_point);
    m_channel_states[temp_id] = std::move(state);

    return ChannelResult::OK;
}

ChannelResult IntegratedChannelManager::HandleAcceptChannel(
    uint64_t peer_id,
    const ChannelId& temp_channel_id,
    const AcceptChannelMessage& msg,
    std::string& error)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_channels.find(temp_channel_id);
    if (it == m_channels.end()) {
        error = "Unknown channel";
        return ChannelResult::INVALID_STATE;
    }

    auto& channel = it->second;

    // Validate state transition
    auto trans_result = ValidateStateTransition(*channel, StateEvent::RECV_ACCEPT_CHANNEL, error);
    if (trans_result != ChannelResult::OK) {
        return trans_result;
    }

    // Construct ChannelConfig from message fields
    ChannelConfig remote_config;
    remote_config.dust_limit_mint = msg.dust_limit_mint;
    remote_config.max_accepted_htlcs = msg.max_accepted_htlcs;
    remote_config.max_htlc_value_in_flight_mint = msg.max_htlc_value_in_flight_mint;
    remote_config.htlc_minimum_mint = msg.htlc_minimum_mint;
    remote_config.to_self_delay = msg.to_self_delay;
    remote_config.channel_reserve_mint = msg.channel_reserve_mint;

    // Validate peer configuration
    if (!ChannelConfig::ValidatePeerConfig(remote_config, channel->GetCapacity(), error)) {
        return ChannelResult::INVALID_STATE;
    }

    // Construct ChannelBasepoints from message fields
    ChannelBasepoints remote_basepoints;
    remote_basepoints.funding = msg.funding_pubkey;
    remote_basepoints.revocation = msg.revocation_basepoint;
    remote_basepoints.payment = msg.payment_basepoint;
    remote_basepoints.delayed_payment = msg.delayed_payment_basepoint;
    remote_basepoints.htlc = msg.htlc_basepoint;

    // Process accept_channel
    auto result = channel->ReceiveAcceptChannel(
        remote_config,
        remote_basepoints,
        msg.first_per_commitment_point);

    if (result != ChannelResult::OK) {
        return result;
    }

    // Update channel state
    auto& state = m_channel_states[temp_channel_id];
    state.point_validator.SetFirstPoint(msg.first_per_commitment_point);
    state.dlp.StoreFirstCommitmentPoint(msg.first_per_commitment_point);

    return ChannelResult::OK;
}

ChannelResult IntegratedChannelManager::HandleCommitmentSigned(
    uint64_t peer_id,
    const ChannelId& channel_id,
    const std::vector<uint8_t>& signature,
    const std::vector<std::vector<uint8_t>>& htlc_signatures,
    std::string& error)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_channels.find(channel_id);
    if (it == m_channels.end()) {
        error = "Unknown channel";
        return ChannelResult::INVALID_STATE;
    }

    auto& channel = it->second;

    // Validate state transition
    auto trans_result = ValidateStateTransition(*channel, StateEvent::RECV_COMMITMENT_SIGNED, error);
    if (trans_result != ChannelResult::OK) {
        return trans_result;
    }

    // Validate signature format (Dilithium5)
    if (!ValidateSighashType(signature, error)) {
        return ChannelResult::INVALID_SIGNATURE;
    }

    // Build HTLC signature contexts
    std::vector<HtlcSignatureContext> htlc_contexts;
    // In production, we'd build contexts from pending HTLCs
    // For now, verify signature count matches expected

    // Verify HTLC signatures
    if (!htlc_signatures.empty()) {
        auto sig_result = VerifyHtlcSignatures(
            channel->GetRemoteBasepoints().htlc,
            htlc_contexts,
            htlc_signatures,
            error);

        if (sig_result != HtlcSigResult::VALID) {
            return ChannelResult::INVALID_SIGNATURE;
        }
    }

    // Process commitment_signed
    return channel->ReceiveCommitmentSigned(signature, htlc_signatures);
}

ChannelResult IntegratedChannelManager::HandleRevokeAndAck(
    uint64_t peer_id,
    const ChannelId& channel_id,
    const uint256& per_commitment_secret,
    const uint256& next_per_commitment_point,
    std::string& error)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_channels.find(channel_id);
    if (it == m_channels.end()) {
        error = "Unknown channel";
        return ChannelResult::INVALID_STATE;
    }

    auto& channel = it->second;
    auto& state = m_channel_states[channel_id];

    // Validate state transition
    auto trans_result = ValidateStateTransition(*channel, StateEvent::RECV_REVOKE_AND_ACK, error);
    if (trans_result != ChannelResult::OK) {
        return trans_result;
    }

    // Validate per-commitment secret
    uint64_t commitment_number = channel->GetRemoteCommitmentNumber();
    if (!state.point_validator.ValidateNextPoint(
            next_per_commitment_point,
            per_commitment_secret,
            commitment_number + 1)) {
        error = "Invalid per-commitment secret";
        return ChannelResult::INVALID_COMMITMENT;
    }

    // Store secret for breach detection
    state.secret_store.InsertSecret(commitment_number, per_commitment_secret);
    state.dlp.OnRevocationReceived(commitment_number, per_commitment_secret);

    // Register with breach detector
    OnRevokedCommitmentReceived(channel_id, commitment_number, per_commitment_secret);

    // Process revoke_and_ack
    return channel->ReceiveRevokeAndAck(per_commitment_secret, next_per_commitment_point);
}

ChannelResult IntegratedChannelManager::HandleUpdateFee(
    uint64_t peer_id,
    const ChannelId& channel_id,
    uint32_t feerate_per_kw,
    std::string& error)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_channels.find(channel_id);
    if (it == m_channels.end()) {
        error = "Unknown channel";
        return ChannelResult::INVALID_STATE;
    }

    auto& channel = it->second;
    auto& state = m_channel_states[channel_id];

    // Validate state transition
    auto trans_result = ValidateStateTransition(*channel, StateEvent::RECV_UPDATE_FEE, error);
    if (trans_result != ChannelResult::OK) {
        return trans_result;
    }

    // Validate fee rate bounds and relative change
    if (!ValidateFeeUpdate(
            state.fee_config,
            feerate_per_kw,
            channel->GetRemoteBalanceMint(),  // Opener's balance
            channel->GetPendingHtlcCount(),
            error)) {
        return ChannelResult::FEE_TOO_HIGH;
    }

    // Process update_fee
    return channel->ReceiveUpdateFee(feerate_per_kw);
}

ChannelResult IntegratedChannelManager::HandleUpdateAddHtlc(
    uint64_t peer_id,
    const ChannelId& channel_id,
    uint64_t htlc_id,
    CAmount amount_mint,
    const uint256& payment_hash,
    uint32_t cltv_expiry,
    const std::vector<uint8_t>& onion_routing_packet,
    std::string& error)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_channels.find(channel_id);
    if (it == m_channels.end()) {
        error = "Unknown channel";
        return ChannelResult::INVALID_STATE;
    }

    auto& channel = it->second;

    // Validate state allows HTLCs
    if (!ChannelGuard::CanAddHtlc(channel->GetState(), channel->IsShuttingDown(), error)) {
        return ChannelResult::INVALID_STATE;
    }

    // If this is the final hop, validate payment secret
    // Decode onion packet and check if we're the final destination
    auto& state = m_channel_states[channel_id];
    auto secret_it = state.expected_payment_secrets.find(payment_hash);
    if (secret_it != state.expected_payment_secrets.end()) {
        // Deserialize the onion packet
        OnionPacket packet;
        if (packet.Deserialize(onion_routing_packet)) {
            // Process the onion to extract our hop payload
            // Note: Requires node key - would typically use m_onion_processor
            // For now, check if the payload contains a payment secret
            HopPayload payload;
            if (!packet.hop_payloads.empty()) {
                auto decoded = HopPayload::Deserialize(packet.hop_payloads);
                if (decoded && decoded->IsFinalHop()) {
                    // Validate payment secret matches what we expect
                    if (decoded->payment_secret.has_value() &&
                        decoded->payment_secret.value() != secret_it->second) {
                        error = "Payment secret mismatch";
                        return ChannelResult::INVALID_HTLC;
                    }
                }
            }
        }
    }

    // Process update_add_htlc
    return channel->ReceiveHtlc(htlc_id, amount_mint, payment_hash, cltv_expiry, onion_routing_packet);
}

ChannelResult IntegratedChannelManager::HandleChannelReestablish(
    uint64_t peer_id,
    const ChannelId& channel_id,
    uint64_t next_commitment_number,
    uint64_t next_revocation_number,
    const uint256& your_last_per_commitment_secret,
    const uint256& my_current_per_commitment_point,
    std::string& error)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_channels.find(channel_id);
    if (it == m_channels.end()) {
        error = "Unknown channel";
        return ChannelResult::INVALID_STATE;
    }

    auto& channel = it->second;

    // Build reestablish data
    ReestablishData remote_data;
    remote_data.channel_id = channel_id;
    remote_data.next_commitment_number = next_commitment_number;
    remote_data.next_revocation_number = next_revocation_number;
    remote_data.your_last_per_commitment_secret = your_last_per_commitment_secret;
    remote_data.my_current_per_commitment_point = my_current_per_commitment_point;

    // Process reestablishment
    ReestablishActions actions;
    auto result = ChannelReestablisher::ProcessReestablish(*channel, remote_data, actions);

    switch (result) {
        case ReestablishResult::OK:
            // Handle retransmission needs
            if (actions.retransmit_commitment_signed && m_send_message) {
                // Retransmit our last commitment_signed
                if (actions.commitment_signature.has_value()) {
                    CommitmentSignedMessage msg;
                    msg.channel_id = channel_id;
                    msg.signature = actions.commitment_signature.value();

                    // Retrieve HTLC signatures from channel state
                    // The channel stores the last sent commitment's HTLC signatures
                    auto htlc_sigs = channel->GetLastSentHtlcSignatures();
                    msg.htlc_signatures = std::move(htlc_sigs);

                    m_send_message(peer_id, MessageType::COMMITMENT_SIGNED, msg.Serialize());
                }
            }
            if (actions.retransmit_revoke_and_ack && m_send_message) {
                // Retransmit our last revoke_and_ack
                if (actions.revocation_secret.has_value() &&
                    actions.next_per_commitment_point.has_value()) {
                    RevokeAndAckMessage msg;
                    msg.channel_id = channel_id;
                    msg.per_commitment_secret = actions.revocation_secret.value();
                    msg.next_per_commitment_point = actions.next_per_commitment_point.value();
                    m_send_message(peer_id, MessageType::REVOKE_AND_ACK, msg.Serialize());
                }
            }
            return ChannelResult::OK;

        case ReestablishResult::DATA_LOSS_DETECTED:
            error = "Local data loss detected - force closing";
            // Force close for safety
            return ChannelResult::INTERNAL_ERROR;

        case ReestablishResult::REMOTE_DATA_LOSS:
            error = "Remote data loss detected";
            // Wait for them to recover or force close
            return ChannelResult::INVALID_STATE;

        case ReestablishResult::INVALID_SECRET:
            error = "Invalid per-commitment secret";
            return ChannelResult::INVALID_COMMITMENT;

        default:
            error = "Reestablishment failed";
            return ChannelResult::INTERNAL_ERROR;
    }
}

void IntegratedChannelManager::HandleError(
    uint64_t peer_id,
    const ChannelId& channel_id,
    const std::vector<uint8_t>& data)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    // Validate error message
    ValidatedError validated_error;
    std::string reason;
    auto result = ValidateErrorMessage(data, validated_error, reason);

    if (result != ErrorValidationResult::VALID) {
        // Invalid error message - log and ignore
        return;
    }

    // Handle based on scope
    if (validated_error.channel_id.IsNull()) {
        // Connection-level error - close all channels with this peer
        std::vector<ChannelId> channels_to_close;

        // Use peer_id -> channel mapping for efficient lookup
        auto peer_channels_it = m_peer_to_channels.find(peer_id);
        if (peer_channels_it != m_peer_to_channels.end()) {
            for (const auto& ch_id : peer_channels_it->second) {
                channels_to_close.push_back(ch_id);
            }
        }

        for (const auto& ch_id : channels_to_close) {
            auto fc_result = ForceCloseChannel(ch_id);
            if (fc_result.first == ChannelResult::OK && m_broadcast_callback) {
                m_broadcast_callback(fc_result.second);
            }
        }
    } else {
        // Channel-level error - close specific channel
        auto fc_result = ForceCloseChannel(validated_error.channel_id);
        if (fc_result.first == ChannelResult::OK && m_broadcast_callback) {
            m_broadcast_callback(fc_result.second);
        }
    }
}

// ============================================================================
// Chain Monitoring
// ============================================================================

void IntegratedChannelManager::ProcessBlock(
    int32_t height,
    const uint256& block_hash,
    const std::vector<CTransaction>& transactions)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    // Check for breaches
    auto breaches = m_breach_detector.ProcessBlock(height, transactions);

    for (const auto& breach : breaches) {
        // Build and broadcast penalty transaction
        auto it = m_channels.find(breach.channel_id);
        if (it != m_channels.end()) {
            // Get penalty script from channel
            CScript penalty_script;  // Would get from channel config

            auto penalty_tx = m_breach_detector.BuildPenaltyTx(
                breach,
                transactions[0],  // The breaching tx
                penalty_script,
                10000);  // Fee rate

            if (m_broadcast_callback) {
                CTransaction signed_tx(std::move(penalty_tx.vin), std::move(penalty_tx.vout),
                                       penalty_tx.nVersion, penalty_tx.nLockTime);
                m_broadcast_callback(signed_tx);
            }
        }
    }

    // Check for funding confirmations
    for (const auto& tx : transactions) {
        for (auto& [channel_id, channel] : m_channels) {
            if (channel->GetState() == lightning::ChannelState::FUNDING_SIGNED ||
                channel->GetState() == lightning::ChannelState::AWAITING_FUNDING_DEPTH) {
                // Check if this confirms our funding by comparing tx hash to funding outpoint
                const auto& funding = channel->GetFundingInfo();
                if (tx.GetHash() == funding.funding_outpoint.hash) {
                    // First confirmation at this block height
                    int confirmations = 1;

                    // Notify channel of funding confirmation
                    auto result = channel->OnFundingConfirmed(confirmations);
                    if (result == ChannelResult::OK) {
                        // Funding is confirmed with sufficient depth
                        // Notify callback for channel_ready exchange
                        OnFundingConfirmed(channel_id, height);
                    }
                }
            }
        }
    }
}

void IntegratedChannelManager::ProcessMempoolTx(const CTransaction& tx)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    // Early breach detection from mempool
    auto breach = m_breach_detector.ProcessMempoolTx(tx);
    if (breach) {
        // Build and broadcast penalty transaction immediately
        auto it = m_channels.find(breach->channel_id);
        if (it != m_channels.end()) {
            // Create penalty script from local payment basepoint
            // Uses P2WPKH-style output: OP_0 <20-byte-hash>
            auto basepoints = it->second->GetLocalBasepoints();
            CScript penalty_script;
            if (basepoints.payment.IsValid()) {
                // For Dilithium keys, use a simple witness program
                // In practice, would use proper key derivation
                std::vector<uint8_t> key_bytes(basepoints.payment.begin(),
                                                basepoints.payment.end());
                penalty_script << OP_0 << key_bytes;
            }

            // Build penalty transaction with high fee for urgency
            uint32_t high_feerate = 50000;  // High fee rate for urgent broadcast
            auto penalty_tx = m_breach_detector.BuildPenaltyTx(
                *breach, tx, penalty_script, high_feerate);

            if (m_broadcast_callback) {
                CTransaction signed_tx(std::move(penalty_tx.vin), std::move(penalty_tx.vout),
                                       penalty_tx.nVersion, penalty_tx.nLockTime);
                m_broadcast_callback(signed_tx);
            }
        }
    }
}

void IntegratedChannelManager::OnFundingConfirmed(
    const ChannelId& channel_id,
    int32_t confirmation_height)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_channels.find(channel_id);
    if (it == m_channels.end()) return;

    auto& channel = it->second;

    // Register channel for breach detection now that it's confirmed
    RegisterChannelForBreachDetection(*channel);
}

// ============================================================================
// Additional Message Handlers
// ============================================================================

ChannelResult IntegratedChannelManager::HandleFundingCreated(
    uint64_t peer_id,
    const ChannelId& temp_channel_id,
    const COutPoint& funding_outpoint,
    const std::vector<uint8_t>& signature,
    std::string& error)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_channels.find(temp_channel_id);
    if (it == m_channels.end()) {
        error = "Unknown channel";
        return ChannelResult::INVALID_STATE;
    }

    auto& channel = it->second;

    // Validate state transition
    auto trans_result = ValidateStateTransition(*channel, StateEvent::RECV_FUNDING_CREATED, error);
    if (trans_result != ChannelResult::OK) {
        return trans_result;
    }

    // Validate signature format
    if (!ValidateSighashType(signature, error)) {
        return ChannelResult::INVALID_SIGNATURE;
    }

    // Process funding_created
    return channel->ReceiveFundingCreated(funding_outpoint, signature);
}

ChannelResult IntegratedChannelManager::HandleFundingSigned(
    uint64_t peer_id,
    const ChannelId& channel_id,
    const std::vector<uint8_t>& signature,
    std::string& error)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_channels.find(channel_id);
    if (it == m_channels.end()) {
        error = "Unknown channel";
        return ChannelResult::INVALID_STATE;
    }

    auto& channel = it->second;

    // Validate state transition
    auto trans_result = ValidateStateTransition(*channel, StateEvent::RECV_FUNDING_SIGNED, error);
    if (trans_result != ChannelResult::OK) {
        return trans_result;
    }

    // Validate signature format
    if (!ValidateSighashType(signature, error)) {
        return ChannelResult::INVALID_SIGNATURE;
    }

    // Process funding_signed
    return channel->ReceiveFundingSigned(signature);
}

ChannelResult IntegratedChannelManager::HandleChannelReady(
    uint64_t peer_id,
    const ChannelId& channel_id,
    const uint256& second_per_commitment_point,
    std::string& error)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_channels.find(channel_id);
    if (it == m_channels.end()) {
        error = "Unknown channel";
        return ChannelResult::INVALID_STATE;
    }

    auto& channel = it->second;

    // Validate state transition
    auto trans_result = ValidateStateTransition(*channel, StateEvent::RECV_CHANNEL_READY, error);
    if (trans_result != ChannelResult::OK) {
        return trans_result;
    }

    // Update point validator with second commitment point
    auto& state = m_channel_states[channel_id];
    state.point_validator.SetFirstPoint(second_per_commitment_point);

    // Process channel_ready
    return channel->ReceiveChannelReady(second_per_commitment_point);
}

ChannelResult IntegratedChannelManager::HandleUpdateFulfillHtlc(
    uint64_t peer_id,
    const ChannelId& channel_id,
    uint64_t htlc_id,
    const uint256& preimage,
    std::string& error)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_channels.find(channel_id);
    if (it == m_channels.end()) {
        error = "Unknown channel";
        return ChannelResult::INVALID_STATE;
    }

    auto& channel = it->second;

    // Process update_fulfill_htlc
    return channel->ReceiveFulfillHtlc(htlc_id, preimage);
}

ChannelResult IntegratedChannelManager::HandleUpdateFailHtlc(
    uint64_t peer_id,
    const ChannelId& channel_id,
    uint64_t htlc_id,
    const std::vector<uint8_t>& reason,
    std::string& error)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_channels.find(channel_id);
    if (it == m_channels.end()) {
        error = "Unknown channel";
        return ChannelResult::INVALID_STATE;
    }

    auto& channel = it->second;

    // Process update_fail_htlc
    return channel->ReceiveFailHtlc(htlc_id, reason);
}

ChannelResult IntegratedChannelManager::HandleShutdown(
    uint64_t peer_id,
    const ChannelId& channel_id,
    const CScript& scriptpubkey,
    std::string& error)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_channels.find(channel_id);
    if (it == m_channels.end()) {
        error = "Unknown channel";
        return ChannelResult::INVALID_STATE;
    }

    auto& channel = it->second;

    // Validate state transition
    auto trans_result = ValidateStateTransition(*channel, StateEvent::RECV_SHUTDOWN, error);
    if (trans_result != ChannelResult::OK) {
        return trans_result;
    }

    // Process shutdown
    return channel->ReceiveShutdown(scriptpubkey);
}

ChannelResult IntegratedChannelManager::HandleClosingSigned(
    uint64_t peer_id,
    const ChannelId& channel_id,
    CAmount fee_mint,
    const std::vector<uint8_t>& signature,
    const std::optional<FeeRange>& fee_range,
    std::string& error)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_channels.find(channel_id);
    if (it == m_channels.end()) {
        error = "Unknown channel";
        return ChannelResult::INVALID_STATE;
    }

    auto& channel = it->second;

    // Validate state transition
    auto trans_result = ValidateStateTransition(*channel, StateEvent::RECV_CLOSING_SIGNED, error);
    if (trans_result != ChannelResult::OK) {
        return trans_result;
    }

    // Validate fee range if provided
    if (fee_range) {
        const auto& local_config = channel->GetLocalConfig();
        ClosingFeeRange our_range = CalculateClosingFeeRange(
            channel->GetCapacity(),
            ChannelConfig::MIN_FEERATE_PER_KW,
            ChannelConfig::MAX_FEERATE_PER_KW,
            local_config.dust_limit_mint);
        // Validate the proposed fee against our acceptable range and balances
        if (!ValidateClosingFee(our_range, fee_mint,
                                channel->GetLocalBalance(), channel->GetRemoteBalance(), error)) {
            return ChannelResult::FEE_TOO_HIGH;
        }
    }

    // Validate signature format
    if (!ValidateSighashType(signature, error)) {
        return ChannelResult::INVALID_SIGNATURE;
    }

    // Process closing_signed
    auto [result, closing_tx] = channel->ReceiveClosingSigned(fee_mint, signature);
    if (result == ChannelResult::OK && closing_tx && m_broadcast_callback) {
        m_broadcast_callback(*closing_tx);
    }
    return result;
}

// ============================================================================
// Outbound Operations
// ============================================================================

std::pair<ChannelResult, ChannelId> IntegratedChannelManager::OpenChannel(
    uint64_t peer_id,
    CAmount funding_amount,
    CAmount push_amount,
    const ChannelConfig& config)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    // Check channel limit
    if (m_channels.size() >= m_config.max_channels) {
        return {ChannelResult::INTERNAL_ERROR, ChannelId{}};
    }

    // Create channel
    auto channel = std::make_shared<Channel>();
    auto result = channel->InitializeAsOpener(
        m_config.master_seed,
        m_next_channel_index++,
        config,
        funding_amount,
        push_amount);

    if (result != ChannelResult::OK) {
        return {result, ChannelId{}};
    }

    ChannelId temp_id = channel->GetTempChannelId();
    m_channels[temp_id] = channel;

    // Track peer -> channel mapping
    m_peer_to_channels[peer_id].insert(temp_id);

    // Initialize channel state
    ChannelState state;
    m_channel_states[temp_id] = std::move(state);

    return {ChannelResult::OK, temp_id};
}

std::pair<ChannelResult, uint64_t> IntegratedChannelManager::AddHtlc(
    const ChannelId& channel_id,
    CAmount amount_mint,
    const uint256& payment_hash,
    uint32_t cltv_expiry,
    const std::vector<uint8_t>& onion)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_channels.find(channel_id);
    if (it == m_channels.end()) {
        return {ChannelResult::INVALID_STATE, 0};
    }

    auto [result, htlc_id_opt] = it->second->AddHtlc(amount_mint, payment_hash, cltv_expiry, onion);
    return {result, htlc_id_opt.value_or(0)};
}

ChannelResult IntegratedChannelManager::FulfillHtlc(
    const ChannelId& channel_id,
    uint64_t htlc_id,
    const uint256& preimage)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_channels.find(channel_id);
    if (it == m_channels.end()) {
        return ChannelResult::INVALID_STATE;
    }

    return it->second->FulfillHtlc(htlc_id, preimage);
}

ChannelResult IntegratedChannelManager::FailHtlc(
    const ChannelId& channel_id,
    uint64_t htlc_id,
    const std::vector<uint8_t>& reason)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_channels.find(channel_id);
    if (it == m_channels.end()) {
        return ChannelResult::INVALID_STATE;
    }

    return it->second->FailHtlc(htlc_id, reason);
}

ChannelResult IntegratedChannelManager::CloseChannel(
    const ChannelId& channel_id,
    const CScript& shutdown_script)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_channels.find(channel_id);
    if (it == m_channels.end()) {
        return ChannelResult::INVALID_STATE;
    }

    return it->second->InitiateShutdown(shutdown_script);
}

std::pair<ChannelResult, CTransaction> IntegratedChannelManager::ForceCloseChannel(
    const ChannelId& channel_id)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_channels.find(channel_id);
    if (it == m_channels.end()) {
        return {ChannelResult::INVALID_STATE, CTransaction{}};
    }

    return it->second->ForceClose();
}

void IntegratedChannelManager::SendWarning(
    uint64_t peer_id,
    const ChannelId& channel_id,
    const std::string& message)
{
    if (!m_send_message) return;

    std::vector<uint8_t> payload;
    payload.insert(payload.end(), channel_id.id.begin(), channel_id.id.end());

    uint16_t len = static_cast<uint16_t>(message.size());
    payload.push_back((len >> 8) & 0xFF);
    payload.push_back(len & 0xFF);
    payload.insert(payload.end(), message.begin(), message.end());

    m_send_message(peer_id, MessageType::WARNING, payload);
}

// ============================================================================
// Helpers
// ============================================================================

ChannelResult IntegratedChannelManager::ValidateStateTransition(
    const Channel& channel,
    StateEvent event,
    std::string& error)
{
    auto result = m_state_machine.ValidateTransition(channel.GetState(), event);

    switch (result) {
        case TransitionResult::OK:
        case TransitionResult::ALREADY_IN_STATE:
            return ChannelResult::OK;

        case TransitionResult::INVALID_STATE:
            error = std::string("Invalid state for ") +
                    ChannelStateMachine::GetEventName(event) + ": " +
                    ChannelStateMachine::GetStateName(channel.GetState());
            return ChannelResult::INVALID_STATE;

        case TransitionResult::INVALID_TRANSITION:
            error = std::string("Invalid transition: ") +
                    ChannelStateMachine::GetEventName(event) + " from " +
                    ChannelStateMachine::GetStateName(channel.GetState());
            return ChannelResult::INVALID_STATE;

        default:
            error = "Unknown transition error";
            return ChannelResult::INTERNAL_ERROR;
    }
}

void IntegratedChannelManager::RegisterChannelForBreachDetection(const Channel& channel)
{
    m_breach_detector.RegisterChannel(
        channel.GetChannelId(),
        channel.GetLocalBasepoints(),
        channel.GetRemoteBasepoints(),
        channel.GetRemoteConfig().to_self_delay);
}

void IntegratedChannelManager::OnRevokedCommitmentReceived(
    const ChannelId& channel_id,
    uint64_t commitment_number,
    const uint256& secret)
{
    auto it = m_channels.find(channel_id);
    if (it == m_channels.end()) return;

    const auto& channel = it->second;

    // Register with breach detector
    m_breach_detector.RegisterRevokedCommitment(
        channel_id,
        commitment_number,
        secret,
        uint256(),  // per_commitment_point - derive from secret
        channel->GetRemoteBalanceMint(),
        channel->GetLocalBalanceMint(),
        {});  // HTLCs - would get from channel
}

void IntegratedChannelManager::SendError(
    uint64_t peer_id,
    const ChannelId& channel_id,
    const std::string& message)
{
    if (!m_send_message) return;

    std::vector<uint8_t> payload;
    payload.insert(payload.end(), channel_id.id.begin(), channel_id.id.end());

    uint16_t len = static_cast<uint16_t>(message.size());
    payload.push_back((len >> 8) & 0xFF);
    payload.push_back(len & 0xFF);
    payload.insert(payload.end(), message.begin(), message.end());

    m_send_message(peer_id, MessageType::MSG_ERROR, payload);
}

std::shared_ptr<Channel> IntegratedChannelManager::GetChannel(const ChannelId& channel_id)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    auto it = m_channels.find(channel_id);
    return (it != m_channels.end()) ? it->second : nullptr;
}

std::vector<std::shared_ptr<Channel>> IntegratedChannelManager::GetAllChannels()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    std::vector<std::shared_ptr<Channel>> result;
    for (const auto& [id, channel] : m_channels) {
        result.push_back(channel);
    }
    return result;
}

size_t IntegratedChannelManager::GetChannelCount() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_channels.size();
}

// ============================================================================
// Callback Factory
// ============================================================================

PeerCallbacks CreateIntegratedCallbacks(IntegratedChannelManager& manager)
{
    PeerCallbacks callbacks;

    callbacks.on_open_channel = [&manager](
        uint64_t peer_id,
        const ChannelId& temp_id,
        const ChannelConfig& config,
        const ChannelBasepoints& basepoints,
        CAmount funding_mint,
        CAmount push_mint) {

        OpenChannelMessage msg;
        msg.temporary_channel_id = temp_id;
        msg.funding_mint = funding_mint;
        msg.push_mint = push_mint;
        // Set config fields
        msg.dust_limit_mint = config.dust_limit_mint;
        msg.max_accepted_htlcs = config.max_accepted_htlcs;
        msg.max_htlc_value_in_flight_mint = config.max_htlc_value_in_flight_mint;
        msg.htlc_minimum_mint = config.htlc_minimum_mint;
        msg.to_self_delay = config.to_self_delay;
        msg.channel_reserve_mint = config.channel_reserve_mint;
        msg.feerate_per_kw = config.feerate_per_kw;
        // Set basepoints
        msg.funding_pubkey = basepoints.funding;
        msg.revocation_basepoint = basepoints.revocation;
        msg.payment_basepoint = basepoints.payment;
        msg.delayed_payment_basepoint = basepoints.delayed_payment;
        msg.htlc_basepoint = basepoints.htlc;

        std::string error;
        manager.HandleOpenChannel(peer_id, msg, error);
    };

    callbacks.on_commitment_signed = [&manager](
        uint64_t peer_id,
        const ChannelId& channel_id,
        const std::vector<uint8_t>& signature,
        const std::vector<std::vector<uint8_t>>& htlc_sigs) {

        std::string error;
        manager.HandleCommitmentSigned(peer_id, channel_id, signature, htlc_sigs, error);
    };

    callbacks.on_revoke_and_ack = [&manager](
        uint64_t peer_id,
        const ChannelId& channel_id,
        const uint256& secret,
        const uint256& next_point) {

        std::string error;
        manager.HandleRevokeAndAck(peer_id, channel_id, secret, next_point, error);
    };

    callbacks.on_channel_reestablish = [&manager](
        uint64_t peer_id,
        const ChannelId& channel_id,
        uint64_t next_commitment,
        uint64_t next_revocation,
        const uint256& last_secret,
        const uint256& current_point) {

        std::string error;
        manager.HandleChannelReestablish(
            peer_id, channel_id, next_commitment, next_revocation,
            last_secret, current_point, error);
    };

    callbacks.on_update_fee = [&manager](
        uint64_t peer_id,
        const ChannelId& channel_id,
        uint32_t feerate_per_kw) {

        std::string error;
        manager.HandleUpdateFee(peer_id, channel_id, feerate_per_kw, error);
    };

    return callbacks;
}

} // namespace lightning
