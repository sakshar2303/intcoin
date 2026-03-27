// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_LIGHTNING_CHANNEL_MANAGER_H
#define INTCOIN_LIGHTNING_CHANNEL_MANAGER_H

#include <lightning/breach_detection.h>
#include <lightning/channel.h>
#include <lightning/channel_reestablish.h>
#include <lightning/peer.h>
#include <lightning/state_machine.h>
#include <lightning/tlv_validation.h>
#include <lightning/validation.h>
#include <lightning/watchtower.h>

#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace lightning {

/**
 * Channel manager configuration.
 */
struct ChannelManagerConfig {
    // Master seed for key derivation
    std::vector<uint8_t> master_seed;

    // Default channel configuration
    ChannelConfig default_config;

    // Watchtower configuration
    WatchtowerClientConfig watchtower_config;

    // Whether to auto-accept channels
    bool auto_accept_channels{false};

    // Maximum channels to manage
    size_t max_channels{100};

    // Chain parameters
    uint256 chain_hash;
};

/**
 * Integrated channel manager.
 *
 * Orchestrates all Lightning channel operations with full validation:
 * - State machine enforcement
 * - Signature verification
 * - TLV validation
 * - Breach detection
 * - Data loss protection
 *
 * This class integrates all the validation modules with the peer
 * message handlers and channel state.
 */
class IntegratedChannelManager {
public:
    using BroadcastCallback = std::function<bool(const CTransaction&)>;
    using SendMessageCallback = std::function<void(uint64_t, MessageType, const std::vector<uint8_t>&)>;

    IntegratedChannelManager();
    ~IntegratedChannelManager();

    /**
     * Initialize the channel manager.
     */
    bool Initialize(const ChannelManagerConfig& config);

    /**
     * Shutdown and cleanup.
     */
    void Shutdown();

    // ========================================================================
    // Peer Callback Handlers (with validation)
    // ========================================================================

    /**
     * Handle open_channel message with full validation.
     */
    ChannelResult HandleOpenChannel(
        uint64_t peer_id,
        const OpenChannelMessage& msg,
        std::string& error);

    /**
     * Handle accept_channel message.
     */
    ChannelResult HandleAcceptChannel(
        uint64_t peer_id,
        const ChannelId& temp_channel_id,
        const AcceptChannelMessage& msg,
        std::string& error);

    /**
     * Handle funding_created message.
     */
    ChannelResult HandleFundingCreated(
        uint64_t peer_id,
        const ChannelId& temp_channel_id,
        const COutPoint& funding_outpoint,
        const std::vector<uint8_t>& signature,
        std::string& error);

    /**
     * Handle funding_signed message.
     */
    ChannelResult HandleFundingSigned(
        uint64_t peer_id,
        const ChannelId& channel_id,
        const std::vector<uint8_t>& signature,
        std::string& error);

    /**
     * Handle channel_ready message.
     */
    ChannelResult HandleChannelReady(
        uint64_t peer_id,
        const ChannelId& channel_id,
        const uint256& second_per_commitment_point,
        std::string& error);

    /**
     * Handle update_add_htlc with payment secret validation.
     */
    ChannelResult HandleUpdateAddHtlc(
        uint64_t peer_id,
        const ChannelId& channel_id,
        uint64_t htlc_id,
        CAmount amount_mint,
        const uint256& payment_hash,
        uint32_t cltv_expiry,
        const std::vector<uint8_t>& onion_routing_packet,
        std::string& error);

    /**
     * Handle update_fulfill_htlc.
     */
    ChannelResult HandleUpdateFulfillHtlc(
        uint64_t peer_id,
        const ChannelId& channel_id,
        uint64_t htlc_id,
        const uint256& preimage,
        std::string& error);

    /**
     * Handle update_fail_htlc.
     */
    ChannelResult HandleUpdateFailHtlc(
        uint64_t peer_id,
        const ChannelId& channel_id,
        uint64_t htlc_id,
        const std::vector<uint8_t>& reason,
        std::string& error);

    /**
     * Handle commitment_signed with signature verification.
     */
    ChannelResult HandleCommitmentSigned(
        uint64_t peer_id,
        const ChannelId& channel_id,
        const std::vector<uint8_t>& signature,
        const std::vector<std::vector<uint8_t>>& htlc_signatures,
        std::string& error);

    /**
     * Handle revoke_and_ack with secret validation.
     */
    ChannelResult HandleRevokeAndAck(
        uint64_t peer_id,
        const ChannelId& channel_id,
        const uint256& per_commitment_secret,
        const uint256& next_per_commitment_point,
        std::string& error);

    /**
     * Handle update_fee with bounds validation.
     */
    ChannelResult HandleUpdateFee(
        uint64_t peer_id,
        const ChannelId& channel_id,
        uint32_t feerate_per_kw,
        std::string& error);

    /**
     * Handle shutdown message.
     */
    ChannelResult HandleShutdown(
        uint64_t peer_id,
        const ChannelId& channel_id,
        const CScript& scriptpubkey,
        std::string& error);

    /**
     * Handle closing_signed with fee range validation.
     */
    ChannelResult HandleClosingSigned(
        uint64_t peer_id,
        const ChannelId& channel_id,
        CAmount fee_mint,
        const std::vector<uint8_t>& signature,
        const std::optional<FeeRange>& fee_range,
        std::string& error);

    /**
     * Handle channel_reestablish with data loss protection.
     */
    ChannelResult HandleChannelReestablish(
        uint64_t peer_id,
        const ChannelId& channel_id,
        uint64_t next_commitment_number,
        uint64_t next_revocation_number,
        const uint256& your_last_per_commitment_secret,
        const uint256& my_current_per_commitment_point,
        std::string& error);

    /**
     * Handle error message with validation.
     */
    void HandleError(
        uint64_t peer_id,
        const ChannelId& channel_id,
        const std::vector<uint8_t>& data);

    // ========================================================================
    // Chain Monitoring (for breach detection)
    // ========================================================================

    /**
     * Process a new block for breach detection.
     */
    void ProcessBlock(
        int32_t height,
        const uint256& block_hash,
        const std::vector<CTransaction>& transactions);

    /**
     * Process a mempool transaction.
     */
    void ProcessMempoolTx(const CTransaction& tx);

    /**
     * Handle funding confirmation.
     */
    void OnFundingConfirmed(
        const ChannelId& channel_id,
        int32_t confirmation_height);

    // ========================================================================
    // Outbound Operations
    // ========================================================================

    /**
     * Open a new channel.
     */
    std::pair<ChannelResult, ChannelId> OpenChannel(
        uint64_t peer_id,
        CAmount funding_amount,
        CAmount push_amount,
        const ChannelConfig& config);

    /**
     * Add an HTLC to a channel.
     */
    std::pair<ChannelResult, uint64_t> AddHtlc(
        const ChannelId& channel_id,
        CAmount amount_mint,
        const uint256& payment_hash,
        uint32_t cltv_expiry,
        const std::vector<uint8_t>& onion);

    /**
     * Fulfill an HTLC.
     */
    ChannelResult FulfillHtlc(
        const ChannelId& channel_id,
        uint64_t htlc_id,
        const uint256& preimage);

    /**
     * Fail an HTLC.
     */
    ChannelResult FailHtlc(
        const ChannelId& channel_id,
        uint64_t htlc_id,
        const std::vector<uint8_t>& reason);

    /**
     * Initiate channel close.
     */
    ChannelResult CloseChannel(
        const ChannelId& channel_id,
        const CScript& shutdown_script);

    /**
     * Force close a channel.
     */
    std::pair<ChannelResult, CTransaction> ForceCloseChannel(
        const ChannelId& channel_id);

    // ========================================================================
    // Callbacks
    // ========================================================================

    using ChainHeightCallback = std::function<int32_t()>;

    void SetBroadcastCallback(BroadcastCallback cb) { m_broadcast_callback = std::move(cb); }
    void SetSendMessageCallback(SendMessageCallback cb) { m_send_message = std::move(cb); }
    void SetChainHeightCallback(ChainHeightCallback cb) { m_chain_height_callback = std::move(cb); }

    /**
     * Get current chain height via callback.
     */
    int32_t GetChainHeight() const {
        return m_chain_height_callback ? m_chain_height_callback() : 0;
    }

    // ========================================================================
    // Accessors
    // ========================================================================

    std::shared_ptr<Channel> GetChannel(const ChannelId& channel_id);
    std::vector<std::shared_ptr<Channel>> GetAllChannels();
    size_t GetChannelCount() const;

    const BreachDetector& GetBreachDetector() const { return m_breach_detector; }
    const WatchtowerClient& GetWatchtower() const { return m_watchtower; }

private:
    mutable std::mutex m_mutex;

    // Configuration
    ChannelManagerConfig m_config;
    bool m_initialized{false};

    // Channels
    std::map<ChannelId, std::shared_ptr<Channel>> m_channels;
    std::map<ChannelId, ChannelId> m_temp_to_real;  // temp_channel_id -> channel_id
    std::map<uint64_t, std::set<ChannelId>> m_peer_to_channels;  // peer_id -> channel_ids
    uint64_t m_next_channel_index{0};

    // Validation components
    ChannelStateMachine m_state_machine;
    ChannelTypeValidator m_type_validator;

    // Security components
    BreachDetector m_breach_detector;
    WatchtowerClient m_watchtower;

    // Per-channel state
    struct ChannelState {
        PerCommitmentPointValidator point_validator;
        CommitmentSecretStorage secret_store;
        DataLossProtection dlp;
        CommitmentFeeConfig fee_config;
        std::map<uint256, uint256> expected_payment_secrets;  // payment_hash -> secret
    };
    std::map<ChannelId, ChannelState> m_channel_states;

    // Callbacks
    BroadcastCallback m_broadcast_callback;
    SendMessageCallback m_send_message;
    ChainHeightCallback m_chain_height_callback;

    // Helpers
    ChannelResult ValidateStateTransition(
        const Channel& channel,
        StateEvent event,
        std::string& error);

    void RegisterChannelForBreachDetection(const Channel& channel);
    void OnRevokedCommitmentReceived(
        const ChannelId& channel_id,
        uint64_t commitment_number,
        const uint256& secret);

    void SendError(uint64_t peer_id, const ChannelId& channel_id, const std::string& message);
    void SendWarning(uint64_t peer_id, const ChannelId& channel_id, const std::string& message);
};

/**
 * Create peer callbacks that integrate with channel manager.
 */
PeerCallbacks CreateIntegratedCallbacks(IntegratedChannelManager& manager);

} // namespace lightning

#endif // INTCOIN_LIGHTNING_CHANNEL_MANAGER_H
