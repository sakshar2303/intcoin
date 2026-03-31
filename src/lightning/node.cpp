// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <lightning/node.h>
#include <lightning/commitment.h>
#include <lightning/keys.h>
#include <lightning/onion.h>
#include <crypto/crypto.h>
#include <crypto/interface/aead.h>
#include <crypto/interface/hash.h>
#include <crypto/interface/random.h>
#include <script/address.h>
#include <script/interpreter.h>
#include <wallet/wallet.h>

#include <algorithm>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <iomanip>
#include <sstream>

// Windows defines InitiateShutdown as a macro (via reason.h/winreg.h)
#ifdef InitiateShutdown
#undef InitiateShutdown
#endif

namespace lightning {

// ============================================================================
// Helper Functions
// ============================================================================

std::string GetLightningDataDir(const std::string& base_datadir)
{
    std::filesystem::path path(base_datadir);
    path /= "lightning";
    return path.string();
}

std::string GenerateNodeAlias(const wallet::CPubKey& pubkey)
{
    // Generate a memorable alias from pubkey
    // Format: "int-XXXX" where XXXX is first 4 hex chars of pubkey hash
    auto hasher = crypto::CreateSHA3_256();
    uint256 hash;
    hasher->Hash(crypto::ByteSpan{pubkey.begin(), pubkey.size()},
                 crypto::MutableByteSpan{hash.begin(), hash.size()});

    std::stringstream ss;
    ss << "int-";
    ss << std::hex << std::setfill('0') << std::setw(2) << (int)hash.begin()[0];
    ss << std::hex << std::setfill('0') << std::setw(2) << (int)hash.begin()[1];
    return ss.str();
}

// ============================================================================
// LightningNode
// ============================================================================

LightningNode::LightningNode() = default;

LightningNode::~LightningNode()
{
    Stop();
}

bool LightningNode::Initialize(const LightningNodeConfig& config,
                                wallet::WalletManager* wallet)
{
    if (m_initialized) {
        return false;
    }

    m_config = config;
    m_wallet = wallet;

    // Derive node key for Lightning identity
    // Generate a new key - in production this should be derived from wallet HD seed
    m_node_key.MakeNewKey();
    m_node_pubkey = m_node_key.GetPubKey();

    // Set default alias if not provided
    if (m_config.alias.empty()) {
        m_config.alias = GenerateNodeAlias(m_node_pubkey);
    }

    // Ensure data directory exists
    std::string ln_datadir = GetLightningDataDir(m_config.data_dir);
    std::filesystem::create_directories(ln_datadir);

    // Initialize channel database
    m_channel_db = std::make_unique<ChannelDB>();
    if (!m_channel_db->Initialize(std::filesystem::path(ln_datadir) / "channels")) {
        return false;
    }

    // Initialize channel manager
    m_channel_manager = std::make_unique<ChannelManager>();

    // Initialize integrated channel manager with validation layer
    m_integrated_manager = std::make_unique<IntegratedChannelManager>();
    ChannelManagerConfig icm_config;
    // Derive master seed from node key for channel key derivation
    auto node_key_data = std::vector<uint8_t>(m_node_key.begin(), m_node_key.end());
    icm_config.master_seed = node_key_data;
    icm_config.default_config.to_self_delay = m_config.to_self_delay;
    icm_config.default_config.htlc_minimum_mint = m_config.min_htlc_mint;
    icm_config.default_config.max_htlc_value_in_flight_mint = m_config.max_htlc_value_in_flight_mint;
    icm_config.default_config.max_accepted_htlcs = m_config.max_accepted_htlcs;
    icm_config.auto_accept_channels = false;
    icm_config.max_channels = 100;
    // Chain hash is derived from network type
    icm_config.chain_hash = uint256();  // Will be set based on network
    if (!m_integrated_manager->Initialize(icm_config)) {
        return false;
    }

    // Set broadcast callback for integrated manager
    m_integrated_manager->SetBroadcastCallback([this](const CTransaction& tx) {
        return BroadcastTransaction(tx);
    });

    // Set chain height callback for integrated manager
    m_integrated_manager->SetChainHeightCallback([this]() -> int32_t {
        return m_chain_height.load();
    });

    // Initialize mission control for payment routing
    m_mission_control = std::make_unique<MissionControl>();

    // Initialize peer manager
    PeerManager::Config pm_config;
    pm_config.max_peers = 125;
    pm_config.target_outbound = 8;
    pm_config.ping_interval_ms = 30000;
    pm_config.connection_timeout_ms = 10000;
    pm_config.idle_timeout_ms = 120000;
    pm_config.enable_gossip = true;
    m_peer_manager = std::make_unique<PeerManager>(m_node_key, pm_config);

    // Initialize payment router with peer manager's network graph
    m_router = std::make_unique<PaymentRouter>(
        m_peer_manager->GetNetworkGraph(),
        *m_mission_control);

    // Set up peer manager callbacks with integrated validation
    PeerCallbacks callbacks;
    callbacks.on_connected = [this](uint64_t peer_id, const wallet::CPubKey& node_id) {
        // Check if this peer has pending recovery
        CheckPendingRecoveries(node_id, peer_id);
    };
    callbacks.on_channel_announcement = [](const ChannelInfo& /*info*/) {
        // Network graph is managed by peer manager, router references it
    };
    callbacks.on_node_announcement = [](const NodeInfo& /*info*/) {
        // Network graph is managed by peer manager, router references it
    };

    // Channel protocol callbacks - delegate to IntegratedChannelManager for validation
    callbacks.on_commitment_signed = [this](uint64_t peer_id, const ChannelId& channel_id,
                                             const std::vector<uint8_t>& signature,
                                             const std::vector<std::vector<uint8_t>>& htlc_signatures) {
        std::string error;
        auto result = m_integrated_manager->HandleCommitmentSigned(
            peer_id, channel_id, signature, htlc_signatures, error);
        if (result != ChannelResult::OK) {
            EmitEvent(NodeEventType::CHANNEL_CLOSED,
                      "Commitment signature validation failed: " + error);
        }
    };

    callbacks.on_revoke_and_ack = [this](uint64_t peer_id, const ChannelId& channel_id,
                                          const uint256& per_commitment_secret,
                                          const uint256& next_per_commitment_point) {
        std::string error;
        auto result = m_integrated_manager->HandleRevokeAndAck(
            peer_id, channel_id, per_commitment_secret, next_per_commitment_point, error);
        if (result != ChannelResult::OK) {
            EmitEvent(NodeEventType::CHANNEL_CLOSED,
                      "Revoke and ack validation failed: " + error);
        }
    };

    callbacks.on_channel_reestablish = [this](uint64_t peer_id, const ChannelId& channel_id,
                                               uint64_t next_commitment_number,
                                               uint64_t next_revocation_number,
                                               const uint256& your_last_per_commitment_secret,
                                               const uint256& my_current_per_commitment_point) {
        std::string error;
        auto result = m_integrated_manager->HandleChannelReestablish(
            peer_id, channel_id, next_commitment_number, next_revocation_number,
            your_last_per_commitment_secret, my_current_per_commitment_point, error);
        if (result != ChannelResult::OK) {
            EmitEvent(NodeEventType::CHANNEL_CLOSED,
                      "Channel reestablishment failed: " + error);
        }
    };

    callbacks.on_update_fee = [this](uint64_t peer_id, const ChannelId& channel_id,
                                      uint32_t feerate_per_kw) {
        std::string error;
        auto result = m_integrated_manager->HandleUpdateFee(
            peer_id, channel_id, feerate_per_kw, error);
        if (result != ChannelResult::OK) {
            EmitEvent(NodeEventType::CHANNEL_INACTIVE,
                      "Fee update rejected: " + error);
        }
    };

    callbacks.on_shutdown = [this](uint64_t peer_id, const ChannelId& channel_id,
                                    const CScript& scriptpubkey) {
        std::string error;
        auto result = m_integrated_manager->HandleShutdown(
            peer_id, channel_id, scriptpubkey, error);
        if (result == ChannelResult::OK) {
            EmitEvent(NodeEventType::CHANNEL_INACTIVE,
                      "Channel shutdown initiated: " + channel_id.id.ToString().substr(0, 16));
        }
    };

    // Set message send callback for IntegratedChannelManager
    m_integrated_manager->SetSendMessageCallback(
        [this](uint64_t peer_id, MessageType type, const std::vector<uint8_t>& payload) {
            if (m_peer_manager) {
                auto peer = m_peer_manager->GetPeer(peer_id);
                if (peer) {
                    peer->QueueMessage(type, payload);
                }
            }
        });

    m_peer_manager->SetCallbacks(callbacks);

    // Initialize watchtower
    if (m_config.enable_watchtower) {
        m_watchtower = std::make_unique<WatchtowerClient>();
        WatchtowerClientConfig wt_config;
        m_watchtower->Initialize(wt_config, ln_datadir + "/watchtower");

        // Set up watchtower callbacks - broadcast justice transactions
        m_watchtower->SetBroadcastCallback([this](const CTransaction& tx) {
            EmitEvent(NodeEventType::CHANNEL_CLOSED,
                      "Watchtower broadcasting justice transaction: " +
                      tx.GetHash().ToString().substr(0, 16));
            return BroadcastTransaction(tx);
        });

        // Set up signing callback for penalty transactions
        m_watchtower->SetSigningCallback(
            [this](const PenaltySigningContext& context,
                   const CMutableTransaction& mtx) -> std::optional<CTransactionRef> {

            // Get the channel
            auto channel = m_channel_manager->GetChannel(context.channel_id);
            if (!channel) {
                return std::nullopt;
            }

            // Derive the revocation key using the per-commitment secret
            wallet::CKey revocation_key = channel->DeriveRevocationKey(context.per_commitment_secret);
            if (!revocation_key.IsValid()) {
                return std::nullopt;
            }

            // Create a mutable copy of the transaction
            CMutableTransaction signed_mtx = mtx;

            // Get the amount from the signing context
            CAmount amount = context.input_amount;

            // Build the witness script for sighash computation if not provided
            CScript scriptCode = context.witness_script;

            if (scriptCode.empty()) {
                // Derive the per-commitment point from the secret
                uint256 per_commitment_point = CommitmentSecretGenerator::DerivePoint(
                    context.per_commitment_secret);

                // Derive the revocation public key
                const ChannelBasepoints& remote_basepoints = channel->GetRemoteBasepoints();
                wallet::CPubKey revocation_pubkey = LightningKeyDerivation::DeriveRevocationPubKey(
                    remote_basepoints.revocation, per_commitment_point);

                if (context.is_htlc) {
                    // For HTLC outputs, the revocation path is:
                    // OP_IF <revocation_pubkey> OP_ENDIF OP_CHECKSIG_DILITHIUM
                    // Build a simple revocation script
                    scriptCode << OP_IF;
                    scriptCode << std::vector<uint8_t>(revocation_pubkey.begin(), revocation_pubkey.end());
                    scriptCode << OP_ENDIF;
                    scriptCode << OP_CHECKSIG_DILITHIUM;
                } else {
                    // For to_local output, use the standard to_local script structure
                    // Get the remote's delayed payment pubkey (their to_local is what we claim)
                    wallet::CPubKey local_delayed_pubkey = LightningKeyDerivation::DerivePublicKey(
                        remote_basepoints.delayed_payment, per_commitment_point);

                    uint16_t to_self_delay = channel->GetRemoteConfig().to_self_delay;

                    scriptCode = CommitmentTxBuilder::BuildToLocalScript(
                        revocation_pubkey,
                        local_delayed_pubkey,
                        to_self_delay);
                }
            }

            // Compute the sighash
            CTransaction tx_to_sign(
                std::vector<CTxIn>(signed_mtx.vin),
                std::vector<CTxOut>(signed_mtx.vout),
                signed_mtx.nVersion,
                signed_mtx.nLockTime);
            uint256 sighash = SignatureHash(scriptCode, tx_to_sign, context.input_index,
                                            SIGHASH_ALL, amount);

            // Sign with the revocation key
            std::vector<uint8_t> signature;
            if (!revocation_key.Sign(sighash, signature)) {
                return std::nullopt;
            }

            // Append SIGHASH_ALL byte
            signature.push_back(static_cast<uint8_t>(SIGHASH_ALL));

            // Build scriptSig: <sig> <1> (OP_TRUE for revocation path)
            // INTcoin uses scriptSig, not SegWit witness
            CScript scriptSig;
            scriptSig << signature;
            scriptSig << std::vector<uint8_t>{0x01};  // OP_TRUE for revocation path
            signed_mtx.vin[context.input_index].scriptSig = scriptSig;

            return MakeTransactionRef(signed_mtx);
        });
    }

    // Load existing invoices from database
    auto invoices = m_channel_db->ListInvoices();
    {
        std::lock_guard<std::mutex> lock(m_invoice_mutex);
        for (const auto& inv : invoices) {
            m_invoices[inv.payment_hash] = inv;
        }
    }

    m_initialized = true;
    return true;
}

bool LightningNode::Start()
{
    if (!m_initialized || m_running) {
        return false;
    }

    // Start peer manager
    m_peer_manager->Start();

    // Start maintenance thread
    m_stop_maintenance = false;
    m_maintenance_thread = std::thread(&LightningNode::MaintenanceLoop, this);

    m_start_time = static_cast<int64_t>(std::time(nullptr));
    m_running = true;

    EmitEvent(NodeEventType::STARTED, "Lightning node started");

    return true;
}

void LightningNode::Stop()
{
    if (!m_running) {
        return;
    }

    m_running = false;

    // Stop maintenance thread
    m_stop_maintenance = true;
    if (m_maintenance_thread.joinable()) {
        m_maintenance_thread.join();
    }

    // Stop peer manager
    if (m_peer_manager) {
        m_peer_manager->Stop();
    }

    // Close watchtower
    if (m_watchtower) {
        m_watchtower->Shutdown();
    }

    // Shutdown integrated channel manager
    if (m_integrated_manager) {
        m_integrated_manager->Shutdown();
    }

    // Close database
    if (m_channel_db) {
        m_channel_db->Close();
    }

    EmitEvent(NodeEventType::STOPPED, "Lightning node stopped");
}

bool LightningNode::BroadcastTransaction(const CTransaction& tx)
{
    if (m_broadcast_callback) {
        return m_broadcast_callback(tx);
    }
    // No broadcast callback configured - log and return false
    EmitEvent(NodeEventType::CHANNEL_CLOSED,
              "No broadcast callback - transaction not relayed: " +
              tx.GetHash().ToString().substr(0, 16));
    return false;
}

NodeId LightningNode::GetNodeId() const
{
    // NodeId is just the node's public key
    return m_node_pubkey;
}

// ============================================================================
// Peer Management
// ============================================================================

bool LightningNode::ConnectPeer(const NodeId& node_id, const std::string& address)
{
    if (!m_running) return false;

    // ConnectPeer returns a peer ID (0 on failure)
    uint64_t peer_id = m_peer_manager->ConnectPeer(address, node_id);
    return peer_id != 0;
}

void LightningNode::DisconnectPeer(const NodeId& node_id)
{
    if (!m_running) return;

    auto peer = m_peer_manager->GetPeerByNodeId(node_id);
    if (peer) {
        m_peer_manager->DisconnectPeer(peer->GetId(), "User requested disconnect");
    }
}

std::vector<PeerInfo> LightningNode::ListPeers() const
{
    if (!m_running) return {};
    return m_peer_manager->GetPeerInfos();
}

std::optional<PeerInfo> LightningNode::GetPeer(const NodeId& node_id) const
{
    if (!m_running) return std::nullopt;

    auto peer = m_peer_manager->GetPeerByNodeId(node_id);
    if (!peer) return std::nullopt;
    return peer->GetInfo();
}

// ============================================================================
// Channel Management
// ============================================================================

OpenChannelResult LightningNode::OpenChannel(const OpenChannelRequest& request)
{
    OpenChannelResult result;

    if (!m_running) {
        result.error = "Node not running";
        return result;
    }

    // Validate parameters
    if (request.funding_amount < m_config.min_channel_size) {
        result.error = "Funding amount below minimum";
        return result;
    }

    if (request.funding_amount > m_config.max_channel_size) {
        result.error = "Funding amount exceeds maximum";
        return result;
    }

    // Check wallet balance
    if (m_wallet) {
        auto balance = m_wallet->GetTotalBalance(m_chain_height);
        if (balance < request.funding_amount) {
            result.error = "Insufficient wallet balance";
            return result;
        }
    }

    // Get or connect to peer
    auto peer = m_peer_manager->GetPeerByNodeId(request.node_id);
    if (!peer || !peer->IsConnected()) {
        result.error = "Peer not connected";
        return result;
    }

    // Create channel
    ChannelConfig config;
    config.dust_limit_mint = 546;
    config.channel_reserve_mint = request.funding_amount / 100;  // 1% reserve
    config.to_self_delay = m_config.to_self_delay;
    config.max_htlc_value_in_flight_mint = m_config.max_htlc_value_in_flight_mint;
    config.max_accepted_htlcs = m_config.max_accepted_htlcs;
    config.htlc_minimum_mint = m_config.min_htlc_mint;

    // Generate random seed for channel key derivation
    // In production, this should be derived from wallet's HD master key
    std::vector<uint8_t> channelSeed(32);
    crypto::GetRandomBytes(crypto::MutableByteSpan{channelSeed.data(), 32});

    auto channel = m_channel_manager->CreateChannel(
        channelSeed,
        config,
        request.funding_amount,
        request.push_amount);

    if (!channel) {
        result.error = "Failed to create channel";
        return result;
    }

    // Send open_channel message via peer manager
    // The peer manager will handle the rest of the channel opening protocol

    result.success = true;
    result.channel_id = channel->GetTempChannelId();

    return result;
}

CloseChannelResult LightningNode::CloseChannel(const CloseChannelRequest& request)
{
    CloseChannelResult result;

    if (!m_running) {
        result.error = "Node not running";
        return result;
    }

    auto channel = m_channel_manager->GetChannel(request.channel_id);
    if (!channel) {
        result.error = "Channel not found";
        return result;
    }

    if (request.force) {
        // Force close
        auto [res, tx] = channel->ForceClose();
        if (res != ChannelResult::OK) {
            result.error = ChannelResultToString(res);
            return result;
        }

        // Broadcast the commitment transaction
        EmitEvent(NodeEventType::CHANNEL_CLOSED,
                  "Force closing channel, txid: " + tx.GetHash().ToString().substr(0, 16));
        BroadcastTransaction(tx);

        result.success = true;
        result.closing_txid = tx.GetHash();
        result.close_type = CloseType::LOCAL_FORCE;
    } else {
        // Cooperative close
        CScript delivery_script = request.delivery_script;
        if (delivery_script.empty() && m_wallet) {
            // Use wallet address
            std::string addr = m_wallet->GetNewAddress("lightning-close");
            if (!addr.empty()) {
                auto script_dest = script::DecodeAddress(addr);
                if (script_dest) {
                    // Convert script::CTxDestination to wallet::CTxDestination
                    if (std::holds_alternative<script::KeyIDWrapper>(*script_dest)) {
                        const auto& key_id = std::get<script::KeyIDWrapper>(*script_dest);
                        delivery_script = wallet::GetScriptForDestination(wallet::CKeyID(key_id.hash));
                    } else if (std::holds_alternative<script::ScriptIDWrapper>(*script_dest)) {
                        const auto& script_id = std::get<script::ScriptIDWrapper>(*script_dest);
                        delivery_script = wallet::GetScriptForDestination(wallet::CScriptID(script_id.hash));
                    }
                }
            }
        }

        auto res = channel->InitiateShutdown(delivery_script);
        if (res != ChannelResult::OK) {
            result.error = ChannelResultToString(res);
            return result;
        }

        result.success = true;
        result.close_type = CloseType::COOPERATIVE;
    }

    return result;
}

std::vector<ChannelInfo> LightningNode::ListChannels() const
{
    std::vector<ChannelInfo> infos;

    if (!m_running) return infos;

    auto channels = m_channel_manager->GetChannelsByState(ChannelState::NORMAL);
    for (const auto& channel : channels) {
        ChannelInfo info;
        info.short_channel_id = channel->GetShortChannelId();
        info.capacity_mint = channel->GetCapacity();

        // Node1 is lexicographically smaller pubkey
        const auto& remote_pubkey = channel->GetRemotePubKey();
        if (m_node_pubkey < remote_pubkey) {
            info.node1 = m_node_pubkey;
            info.node2 = remote_pubkey;
        } else {
            info.node1 = remote_pubkey;
            info.node2 = m_node_pubkey;
        }

        // Set routing policies
        ChannelPolicy our_policy;
        our_policy.base_fee_mint = 1000;  // 1 sat base fee
        our_policy.fee_rate_ppm = 1;  // 0.0001% rate
        our_policy.cltv_expiry_delta = 40;
        our_policy.htlc_minimum_mint = 1000;  // 1 sat minimum
        our_policy.htlc_maximum_mint = channel->GetLocalBalance();

        if (info.node1 == m_node_pubkey) {
            info.policy1_to_2 = our_policy;
        } else {
            info.policy2_to_1 = our_policy;
        }

        infos.push_back(info);
    }

    return infos;
}

std::optional<ChannelInfo> LightningNode::GetChannel(const ChannelId& channel_id) const
{
    if (!m_running) return std::nullopt;

    auto channel = m_channel_manager->GetChannel(channel_id);
    if (!channel) return std::nullopt;

    ChannelInfo info;
    info.short_channel_id = channel->GetShortChannelId();
    info.capacity_mint = channel->GetCapacity();

    // Node1 is lexicographically smaller pubkey
    const auto& remote_pubkey = channel->GetRemotePubKey();
    if (m_node_pubkey < remote_pubkey) {
        info.node1 = m_node_pubkey;
        info.node2 = remote_pubkey;
    } else {
        info.node1 = remote_pubkey;
        info.node2 = m_node_pubkey;
    }

    // Set routing policies
    ChannelPolicy our_policy;
    our_policy.base_fee_mint = 1000;
    our_policy.fee_rate_ppm = 1;
    our_policy.cltv_expiry_delta = 40;
    our_policy.htlc_minimum_mint = 1000;
    our_policy.htlc_maximum_mint = channel->GetLocalBalance();

    if (info.node1 == m_node_pubkey) {
        info.policy1_to_2 = our_policy;
    } else {
        info.policy2_to_1 = our_policy;
    }

    return info;
}

std::vector<ChannelInfo> LightningNode::ListPendingChannels() const
{
    std::vector<ChannelInfo> infos;

    if (!m_running) return infos;

    // Get channels in various pending states
    auto awaiting = m_channel_manager->GetChannelsByState(ChannelState::AWAITING_FUNDING_DEPTH);
    auto closing = m_channel_manager->GetChannelsByState(ChannelState::CLOSING_NEGOTIATION);

    for (const auto& channel : awaiting) {
        ChannelInfo info;
        info.short_channel_id = ShortChannelId{};
        info.capacity_mint = channel->GetCapacity();
        info.node1 = m_node_pubkey;
        infos.push_back(info);
    }

    for (const auto& channel : closing) {
        ChannelInfo info;
        info.short_channel_id = ShortChannelId{};
        info.capacity_mint = channel->GetCapacity();
        info.node1 = m_node_pubkey;
        infos.push_back(info);
    }

    return infos;
}

std::pair<CAmount, CAmount> LightningNode::GetChannelBalance(const ChannelId& channel_id) const
{
    if (!m_running) return {0, 0};

    auto channel = m_channel_manager->GetChannel(channel_id);
    if (!channel) return {0, 0};

    return {channel->GetLocalBalance(), channel->GetRemoteBalance()};
}

// ============================================================================
// Payments
// ============================================================================

PaymentResult LightningNode::SendPayment(const std::string& invoice,
                                          std::optional<CAmount> amount_mint,
                                          int timeout_seconds)
{
    PaymentResult result;
    result.creation_time = static_cast<int64_t>(std::time(nullptr));

    if (!m_running) {
        result.status = PaymentStatus::FAILED;
        result.failure_reason = "Node not running";
        return result;
    }

    // Decode invoice
    auto decoded = DecodeInvoice(invoice);
    if (!decoded) {
        result.status = PaymentStatus::FAILED;
        result.failure_reason = "Invalid invoice";
        return result;
    }

    result.payment_hash = decoded->GetPaymentHash();
    auto inv_amount = decoded->GetAmountMint();
    result.amount_mint = amount_mint.value_or(inv_amount.value_or(0));

    // Check if amount is required
    if (result.amount_mint == 0) {
        result.status = PaymentStatus::FAILED;
        result.failure_reason = "Amount required for zero-amount invoice";
        return result;
    }

    // Get destination node ID from payee pubkey
    const NodeId& dest = decoded->GetPayeePubKey();

    // Find route
    auto route = FindRoute(dest, result.amount_mint);
    if (!route) {
        result.status = PaymentStatus::FAILED;
        result.failure_reason = "No route found";
        return result;
    }

    // Convert route hops to node IDs for result
    for (const auto& hop : route->hops) {
        result.path.push_back(hop.pubkey);
    }
    result.fee_mint = route->total_fees_mint;

    // Build payment route structure
    PaymentRoute payment_route;
    payment_route.hops = route->hops;
    payment_route.total_amount_mint = result.amount_mint;
    payment_route.total_fees_mint = route->total_fees_mint;

    // Get payment secret from invoice (for MPP)
    uint256 payment_secret = decoded->GetPaymentSecret();

    // Execute payment - build onion and send HTLC
    if (!ExecutePayment(result, payment_route, result.payment_hash, payment_secret, timeout_seconds)) {
        // ExecutePayment sets failure_reason
        return result;
    }

    // Track payment
    {
        std::lock_guard<std::mutex> lock(m_payment_mutex);
        m_payments[result.payment_hash] = result;
    }

    return result;
}

PaymentResult LightningNode::SendKeysend(const NodeId& dest,
                                          CAmount amount_mint,
                                          std::optional<uint256> payment_hash,
                                          int timeout_seconds)
{
    PaymentResult result;
    result.creation_time = static_cast<int64_t>(std::time(nullptr));
    result.amount_mint = amount_mint;

    if (!m_running) {
        result.status = PaymentStatus::FAILED;
        result.failure_reason = "Node not running";
        return result;
    }

    // Generate preimage and payment hash
    uint256 preimage;
    if (payment_hash) {
        result.payment_hash = *payment_hash;
        // Preimage would need to be provided for keysend
    } else {
        // Generate random preimage
        crypto::GetRandomBytes(crypto::MutableByteSpan{preimage.begin(), 32});
        auto hasher = crypto::CreateSHA3_256();
        hasher->Hash(crypto::ByteSpan{preimage.begin(), 32},
                     crypto::MutableByteSpan{result.payment_hash.begin(), result.payment_hash.size()});
        result.preimage = preimage;
    }

    // Find route
    auto route = FindRoute(dest, amount_mint);
    if (!route) {
        result.status = PaymentStatus::FAILED;
        result.failure_reason = "No route found";
        return result;
    }

    // Convert route hops to node IDs for result
    for (const auto& hop : route->hops) {
        result.path.push_back(hop.pubkey);
    }
    result.fee_mint = route->total_fees_mint;

    // Build payment route structure
    PaymentRoute payment_route;
    payment_route.hops = route->hops;
    payment_route.total_amount_mint = amount_mint;
    payment_route.total_fees_mint = route->total_fees_mint;

    // Empty payment secret for keysend (we use the preimage TLV instead)
    uint256 payment_secret;

    // Execute payment with keysend preimage in TLV
    if (!ExecutePayment(result, payment_route, result.payment_hash,
                        payment_secret, timeout_seconds, preimage)) {
        // ExecutePayment sets failure_reason
        return result;
    }

    // Track payment
    {
        std::lock_guard<std::mutex> lock(m_payment_mutex);
        m_payments[result.payment_hash] = result;
    }

    return result;
}

std::optional<PaymentResult> LightningNode::TrackPayment(const uint256& payment_hash) const
{
    std::lock_guard<std::mutex> lock(m_payment_mutex);
    auto it = m_payments.find(payment_hash);
    if (it == m_payments.end()) return std::nullopt;
    return it->second;
}

std::vector<PaymentResult> LightningNode::ListPayments() const
{
    std::lock_guard<std::mutex> lock(m_payment_mutex);
    std::vector<PaymentResult> results;
    results.reserve(m_payments.size());
    for (const auto& [hash, payment] : m_payments) {
        results.push_back(payment);
    }
    return results;
}

// ============================================================================
// Invoices
// ============================================================================

std::pair<std::string, uint256> LightningNode::CreateInvoice(
    CAmount amount_mint,
    const std::string& description,
    uint32_t expiry_seconds)
{
    // Generate random preimage
    uint256 preimage;
    crypto::GetRandomBytes(crypto::MutableByteSpan{preimage.begin(), 32});

    // Compute payment hash
    auto hasher = crypto::CreateSHA3_256();
    uint256 payment_hash;
    hasher->Hash(crypto::ByteSpan{preimage.begin(), 32},
                 crypto::MutableByteSpan{payment_hash.begin(), payment_hash.size()});

    // Build invoice for encoding (using Invoice class from invoice.h)
    Invoice bolt11_inv = Invoice::Create(
        m_config.network,
        payment_hash,
        description,
        amount_mint,
        InvoiceExpiry{expiry_seconds});
    bolt11_inv.SetPayeePubKey(m_node_pubkey);

    // Encode to BOLT 11
    std::string encoded = bolt11_inv.Encode(m_node_key);

    // Build invoice data for storage (using InvoiceData from channeldb.h)
    InvoiceData inv_data;
    inv_data.payment_hash = payment_hash;
    inv_data.amount_mint = amount_mint;
    inv_data.description = description;
    inv_data.created_time = static_cast<int64_t>(std::time(nullptr));
    inv_data.expiry = expiry_seconds;
    inv_data.status = InvoiceData::Status::UNPAID;
    inv_data.preimage = preimage;

    // Store invoice
    {
        std::lock_guard<std::mutex> lock(m_invoice_mutex);
        m_invoices[payment_hash] = inv_data;
    }

    // Persist to database
    if (m_channel_db) {
        m_channel_db->SaveInvoice(inv_data);
    }

    return {encoded, payment_hash};
}

std::optional<Invoice> LightningNode::DecodeInvoice(const std::string& invoice) const
{
    return Invoice::Decode(invoice);
}

std::vector<InvoiceData> LightningNode::ListInvoices(bool pending_only) const
{
    std::lock_guard<std::mutex> lock(m_invoice_mutex);
    std::vector<InvoiceData> results;
    results.reserve(m_invoices.size());

    for (const auto& [hash, inv] : m_invoices) {
        if (pending_only && inv.status == InvoiceData::Status::PAID) continue;
        results.push_back(inv);
    }

    return results;
}

std::optional<InvoiceData> LightningNode::LookupInvoice(const uint256& payment_hash) const
{
    std::lock_guard<std::mutex> lock(m_invoice_mutex);
    auto it = m_invoices.find(payment_hash);
    if (it == m_invoices.end()) return std::nullopt;
    return it->second;
}

bool LightningNode::CancelInvoice(const uint256& payment_hash)
{
    std::lock_guard<std::mutex> lock(m_invoice_mutex);
    auto it = m_invoices.find(payment_hash);
    if (it == m_invoices.end()) return false;
    if (it->second.status == InvoiceData::Status::PAID) return false;  // Can't cancel paid invoice

    m_invoices.erase(it);

    // Remove from database
    if (m_channel_db) {
        m_channel_db->DeleteInvoice(payment_hash);
    }

    return true;
}

// ============================================================================
// BOLT 12 Offers
// ============================================================================

bool LightningNode::FetchBolt12InvoiceAsync(
    const InvoiceRequest& request,
    const std::vector<BlindedPath>& paths,
    Bolt12InvoiceCallback callback,
    uint32_t timeout_ms)
{
    if (!m_running) {
        FetchBolt12InvoiceResult result;
        result.error = "Lightning node not running";
        callback(result);
        return false;
    }

    if (paths.empty()) {
        FetchBolt12InvoiceResult result;
        result.error = "No blinded paths provided in offer";
        callback(result);
        return false;
    }

    // Select a blinded path to use
    const BlindedPath& path = paths[0];

    if (!path.IsValid()) {
        FetchBolt12InvoiceResult result;
        result.error = "Invalid blinded path";
        callback(result);
        return false;
    }

    if (!m_peer_manager || !m_router) {
        FetchBolt12InvoiceResult result;
        result.error = "Peer manager or router not available";
        callback(result);
        return false;
    }

    // Encode the invoice request for sending
    std::string encoded_request = request.Encode();

    // Find route to introduction node
    auto route_result = m_router->FindRoute(
        m_node_pubkey,
        path.introduction_node_id,
        0,  // No payment amount for onion message
        0); // No CLTV requirement

    if (!route_result.success) {
        FetchBolt12InvoiceResult result;
        result.error = "Cannot find route to offer's introduction node";
        callback(result);
        return false;
    }

    // Register pending request before sending
    uint256 offer_id = request.GetOfferId();
    {
        std::lock_guard<std::mutex> lock(m_bolt12_mutex);
        int64_t timeout_time = std::time(nullptr) + (timeout_ms / 1000);
        m_pending_bolt12_requests[offer_id] = {std::move(callback), timeout_time};
    }

    // Send onion message with invoice request
    bool sent = m_peer_manager->SendOnionMessage(
        path,
        reinterpret_cast<const uint8_t*>(encoded_request.data()),
        encoded_request.size());

    if (!sent) {
        // Remove pending request and call callback with error
        std::lock_guard<std::mutex> lock(m_bolt12_mutex);
        auto it = m_pending_bolt12_requests.find(offer_id);
        if (it != m_pending_bolt12_requests.end()) {
            FetchBolt12InvoiceResult result;
            result.error = "Failed to send invoice request";
            it->second.callback(result);
            m_pending_bolt12_requests.erase(it);
        }
        return false;
    }

    return true;
}

void LightningNode::OnBolt12InvoiceReceived(const uint256& offer_id, const Bolt12Invoice& invoice)
{
    std::lock_guard<std::mutex> lock(m_bolt12_mutex);
    auto it = m_pending_bolt12_requests.find(offer_id);
    if (it != m_pending_bolt12_requests.end()) {
        FetchBolt12InvoiceResult result;
        result.success = true;
        result.invoice = invoice;
        it->second.callback(result);
        m_pending_bolt12_requests.erase(it);
    }
}

FetchBolt12InvoiceResult LightningNode::FetchBolt12Invoice(
    const InvoiceRequest& request,
    const std::vector<BlindedPath>& paths)
{
    // Use async version with synchronization primitives
    std::mutex result_mutex;
    std::condition_variable result_cv;
    FetchBolt12InvoiceResult result;
    bool completed = false;

    auto callback = [&](const FetchBolt12InvoiceResult& r) {
        std::lock_guard<std::mutex> lock(result_mutex);
        result = r;
        completed = true;
        result_cv.notify_one();
    };

    if (!FetchBolt12InvoiceAsync(request, paths, callback, 30000)) {
        // Async call failed immediately, result already populated by callback
        return result;
    }

    // Wait for completion with timeout
    std::unique_lock<std::mutex> lock(result_mutex);
    if (!result_cv.wait_for(lock, std::chrono::milliseconds(31000), [&] { return completed; })) {
        result.error = "Timeout waiting for invoice response";
        return result;
    }

    return result;
}

// ============================================================================
// Routing
// ============================================================================

std::optional<PaymentRoute> LightningNode::FindRoute(const NodeId& dest,
                                                      CAmount amount_mint,
                                                      size_t max_hops) const
{
    if (!m_running || !m_router) return std::nullopt;

    // NodeId is already wallet::CPubKey
    auto result = m_router->FindRoute(
        m_node_pubkey,
        dest,
        amount_mint,
        m_config.min_final_cltv_expiry);

    if (!result.success) return std::nullopt;

    return result.route;
}

NetworkGraph LightningNode::GetNetworkGraph() const
{
    if (!m_peer_manager) return {};
    return m_peer_manager->GetNetworkGraph();
}

std::string LightningNode::DescribeGraph() const
{
    if (!m_peer_manager) return "";

    const auto& graph = m_peer_manager->GetNetworkGraph();
    std::stringstream ss;
    ss << "Network Graph:\n";
    ss << "  Nodes: " << graph.GetNodeCount() << "\n";
    ss << "  Channels: " << graph.GetChannelCount() << "\n";
    return ss.str();
}

// ============================================================================
// Chain Sync
// ============================================================================

void LightningNode::OnNewBlock(const uint256& block_hash,
                                int32_t height,
                                const std::vector<CTransaction>& transactions)
{
    m_chain_height = height;

    // Get pending channels to check for funding confirmations
    auto pending = m_channel_manager->GetChannelsByState(
        ChannelState::AWAITING_FUNDING_DEPTH);

    // Check each transaction in the block
    for (const auto& tx : transactions) {
        uint256 txid = tx.GetHash();

        // Check if this is a funding transaction for any pending channel
        for (auto& channel : pending) {
            const auto& funding = channel->GetFundingInfo();
            if (funding.funding_outpoint.hash == txid) {
                // Funding tx confirmed in this block
                // Confirmations will be checked in ProcessPendingChannels
                EmitEvent(NodeEventType::CHANNEL_OPENED,
                          "Funding tx confirmed: " + txid.ToString().substr(0, 16));
            }
        }

        // Check if this tx spends any channel's funding output (closing tx)
        auto active = m_channel_manager->GetChannelsByState(ChannelState::NORMAL);
        for (auto& channel : active) {
            const auto& funding = channel->GetFundingInfo();
            for (const auto& vin : tx.vin) {
                if (vin.prevout.hash == funding.funding_outpoint.hash &&
                    vin.prevout.n == funding.funding_outpoint.n) {
                    // This tx spends the funding output - channel is closing
                    EmitEvent(NodeEventType::CHANNEL_CLOSED,
                              "Channel closed on-chain: " +
                              channel->GetChannelId().id.ToString().substr(0, 16));
                    OnChannelClosed(channel->GetChannelId(), CloseType::REMOTE_FORCE);
                    break;
                }
            }
        }
    }

    // Check for breach attempts (watchtower)
    if (m_watchtower) {
        m_watchtower->ProcessBlock(block_hash, transactions);
    }

    // Process block for integrated breach detection
    if (m_integrated_manager) {
        m_integrated_manager->ProcessBlock(height, block_hash, transactions);
    }

    // Update sync state
    // (Consider synced if we're within 6 blocks of expected time)
    m_synced_to_chain = true;

    if (!m_synced_to_chain) {
        m_synced_to_chain = true;
        EmitEvent(NodeEventType::CHAIN_SYNCED, "Synced to chain tip");
    }
}

void LightningNode::OnBlockDisconnected(const uint256& block_hash, int32_t height)
{
    (void)block_hash;

    if (height <= m_chain_height) {
        m_chain_height = height - 1;
    }

    // Handle reorg impact on channels
    // Check if any recently confirmed channels need to be reverted to pending
    auto active = m_channel_manager->GetChannelsByState(ChannelState::NORMAL);
    for (auto& channel : active) {
        const auto& funding = channel->GetFundingInfo();

        // If channel was confirmed at or after the disconnected height,
        // we need to recheck its confirmation status
        if (m_confirmation_callback) {
            int32_t confirmations = m_confirmation_callback(funding.funding_outpoint.hash);
            if (confirmations < 0) {
                // Transaction no longer confirmed (reorg removed it)
                // Transition channel back to pending state
                EmitEvent(NodeEventType::CHANNEL_CLOSED,
                          "Channel funding unconfirmed due to reorg: " +
                          channel->GetChannelId().id.ToString().substr(0, 16));

                // Mark channel as needing reconfirmation
                // The channel manager should handle state transitions
                channel->OnFundingUnconfirmed();
            } else if (confirmations < static_cast<int32_t>(m_config.min_confirmations)) {
                // Still confirmed but below threshold
                EmitEvent(NodeEventType::CHANNEL_OPENED,
                          "Channel confirmations reduced to " +
                          std::to_string(confirmations) + " due to reorg");
            }
        }
    }
}

// ============================================================================
// Statistics
// ============================================================================

LightningNodeStats LightningNode::GetStats() const
{
    std::lock_guard<std::mutex> lock(m_stats_mutex);

    LightningNodeStats stats = m_stats;

    if (m_running) {
        stats.uptime_seconds = static_cast<int64_t>(std::time(nullptr)) - m_start_time;
    }

    stats.synced_to_chain = m_synced_to_chain;
    stats.chain_height = m_chain_height;

    if (m_peer_manager) {
        stats.num_peers = m_peer_manager->GetPeerCount();
    }

    if (m_channel_manager) {
        auto active = m_channel_manager->GetChannelsByState(ChannelState::NORMAL);
        stats.num_active_channels = active.size();

        stats.total_capacity = m_channel_manager->GetTotalCapacity();
        stats.local_balance = m_channel_manager->GetTotalLocalBalance();
        stats.remote_balance = stats.total_capacity - stats.local_balance;
    }

    if (m_peer_manager) {
        const auto& graph = m_peer_manager->GetNetworkGraph();
        stats.num_nodes = graph.GetNodeCount();
        stats.num_channels = graph.GetChannelCount();
    }

    return stats;
}

LightningNode::FeeReport LightningNode::GetFeeReport() const
{
    std::lock_guard<std::mutex> lock(m_stats_mutex);

    FeeReport report;
    report.total_fees_earned = m_stats.total_fees_earned;

    // Calculate fees paid from payments
    {
        std::lock_guard<std::mutex> plock(m_payment_mutex);
        for (const auto& [hash, payment] : m_payments) {
            if (payment.status == PaymentStatus::SUCCEEDED) {
                report.total_fees_paid += payment.fee_mint;
                ++report.num_payments;
            }
        }
    }

    report.num_forwards = m_stats.num_payments_forwarded;

    return report;
}

// ============================================================================
// Events
// ============================================================================

void LightningNode::SubscribeEvents(NodeEventCallback callback)
{
    std::lock_guard<std::mutex> lock(m_event_mutex);
    m_event_callback = std::move(callback);
}

void LightningNode::UnsubscribeEvents()
{
    std::lock_guard<std::mutex> lock(m_event_mutex);
    m_event_callback = nullptr;
}

void LightningNode::EmitEvent(NodeEventType type, const std::string& message)
{
    std::lock_guard<std::mutex> lock(m_event_mutex);
    if (m_event_callback) {
        NodeEvent event;
        event.type = type;
        event.timestamp = static_cast<int64_t>(std::time(nullptr));
        event.message = message;
        m_event_callback(event);
    }
}

// ============================================================================
// Backup & Recovery
// ============================================================================

std::vector<uint8_t> LightningNode::ExportChannelBackup() const
{
    // Static Channel Backup (SCB) format
    // Contains minimal data needed to initiate force close with peer

    std::vector<uint8_t> plaintext;

    // Add version
    plaintext.push_back(1);

    // Add each channel's backup data
    auto channels = m_channel_manager->GetAllChannels();
    uint32_t count = channels.size();
    plaintext.insert(plaintext.end(), reinterpret_cast<uint8_t*>(&count),
                  reinterpret_cast<uint8_t*>(&count) + 4);

    for (const auto& channel : channels) {
        // Add channel ID
        const auto& id = channel->GetChannelId().id;
        plaintext.insert(plaintext.end(), id.begin(), id.end());

        // Add funding outpoint
        const auto& funding = channel->GetFundingInfo();
        plaintext.insert(plaintext.end(), funding.funding_outpoint.hash.begin(),
                      funding.funding_outpoint.hash.end());
        uint32_t vout = funding.funding_outpoint.n;
        plaintext.insert(plaintext.end(), reinterpret_cast<uint8_t*>(&vout),
                      reinterpret_cast<uint8_t*>(&vout) + 4);

        // Add remote node pubkey
        const auto& remote_pubkey = channel->GetRemotePubKey();
        uint32_t pk_len = remote_pubkey.size();
        plaintext.insert(plaintext.end(), reinterpret_cast<uint8_t*>(&pk_len),
                      reinterpret_cast<uint8_t*>(&pk_len) + 4);
        plaintext.insert(plaintext.end(), remote_pubkey.begin(), remote_pubkey.end());

        // Add remote basepoints
        const auto& basepoints = channel->GetRemoteBasepoints();
        // Funding key
        plaintext.insert(plaintext.end(), basepoints.funding.begin(), basepoints.funding.end());
        // Revocation basepoint
        plaintext.insert(plaintext.end(), basepoints.revocation.begin(), basepoints.revocation.end());
        // Payment basepoint
        plaintext.insert(plaintext.end(), basepoints.payment.begin(), basepoints.payment.end());
        // Delayed payment basepoint
        plaintext.insert(plaintext.end(), basepoints.delayed_payment.begin(), basepoints.delayed_payment.end());
        // HTLC basepoint
        plaintext.insert(plaintext.end(), basepoints.htlc.begin(), basepoints.htlc.end());
    }

    // Derive encryption key from node key using tagged hash
    auto hasher = crypto::CreateSHA3_256();
    hasher->Init();
    const std::string tag = "LightningBackupKey";
    hasher->Update(crypto::ByteSpan{reinterpret_cast<const uint8_t*>(tag.data()), tag.size()});
    hasher->Update(crypto::ByteSpan{m_node_key.begin(), m_node_key.size()});
    uint256 enc_key;
    hasher->Finalize(crypto::MutableByteSpan{enc_key.begin(), enc_key.size()});

    // Generate random nonce
    std::array<uint8_t, 12> nonce;
    crypto::GetRandomBytes(crypto::MutableByteSpan{nonce.data(), nonce.size()});

    // Encrypt using ChaCha20-Poly1305
    auto aead = crypto::CreateChaCha20Poly1305();
    std::vector<uint8_t> ciphertext = aead->Encrypt(
        crypto::ByteSpan{enc_key.begin(), 32},
        crypto::ByteSpan{nonce.data(), nonce.size()},
        crypto::ByteSpan{},  // No AAD
        crypto::ByteSpan{plaintext.data(), plaintext.size()});

    // Build final backup: version(1) + nonce(12) + ciphertext
    std::vector<uint8_t> backup;
    backup.push_back(2);  // Encrypted backup version
    backup.insert(backup.end(), nonce.begin(), nonce.end());
    backup.insert(backup.end(), ciphertext.begin(), ciphertext.end());

    return backup;
}

bool LightningNode::RestoreFromBackup(const std::vector<uint8_t>& backup)
{
    if (backup.empty()) {
        return false;
    }

    std::vector<uint8_t> plaintext;

    if (backup[0] == 1) {
        // Unencrypted legacy format
        plaintext.assign(backup.begin(), backup.end());
    } else if (backup[0] == 2) {
        // Encrypted format: version(1) + nonce(12) + ciphertext
        if (backup.size() < 1 + 12 + 16) {  // min: version + nonce + tag
            return false;
        }

        // Extract nonce
        std::array<uint8_t, 12> nonce;
        std::copy(backup.begin() + 1, backup.begin() + 13, nonce.begin());

        // Extract ciphertext
        std::vector<uint8_t> ciphertext(backup.begin() + 13, backup.end());

        // Derive decryption key from node key
        auto hasher = crypto::CreateSHA3_256();
        hasher->Init();
        const std::string tag = "LightningBackupKey";
        hasher->Update(crypto::ByteSpan{reinterpret_cast<const uint8_t*>(tag.data()), tag.size()});
        hasher->Update(crypto::ByteSpan{m_node_key.begin(), m_node_key.size()});
        uint256 dec_key;
        hasher->Finalize(crypto::MutableByteSpan{dec_key.begin(), dec_key.size()});

        // Decrypt using ChaCha20-Poly1305
        auto aead = crypto::CreateChaCha20Poly1305();
        plaintext = aead->Decrypt(
            crypto::ByteSpan{dec_key.begin(), 32},
            crypto::ByteSpan{nonce.data(), nonce.size()},
            crypto::ByteSpan{},  // No AAD
            crypto::ByteSpan{ciphertext.data(), ciphertext.size()});

        if (plaintext.empty()) {
            return false;  // Decryption failed (authentication error)
        }
    } else {
        return false;  // Unknown version
    }

    // Parse decrypted backup
    if (plaintext.empty() || plaintext[0] != 1) {
        return false;  // Invalid inner version
    }

    size_t pos = 1;
    if (pos + 4 > plaintext.size()) return false;

    uint32_t count;
    std::memcpy(&count, plaintext.data() + pos, 4);
    pos += 4;

    // Process each channel backup
    for (uint32_t i = 0; i < count; i++) {
        // Read channel ID
        if (pos + 32 > plaintext.size()) return false;
        ChannelId channel_id;
        channel_id.id = uint256(std::span<const uint8_t>(plaintext.data() + pos, 32));
        pos += 32;

        // Read funding outpoint
        if (pos + 36 > plaintext.size()) return false;
        COutPoint funding_outpoint;
        funding_outpoint.hash = uint256(std::span<const uint8_t>(plaintext.data() + pos, 32));
        pos += 32;
        std::memcpy(&funding_outpoint.n, plaintext.data() + pos, 4);
        pos += 4;

        // Read remote pubkey
        if (pos + 4 > plaintext.size()) return false;
        uint32_t pk_len;
        std::memcpy(&pk_len, plaintext.data() + pos, 4);
        pos += 4;
        if (pos + pk_len > plaintext.size()) return false;
        wallet::CPubKey remote_pubkey(plaintext.data() + pos, pk_len);
        pos += pk_len;

        // Read remote basepoints (5 keys, each 2592 bytes for Dilithium5)
        constexpr size_t PUBKEY_SIZE = 2592;
        if (pos + 5 * PUBKEY_SIZE > plaintext.size()) return false;

        ChannelBasepoints remote_basepoints;
        remote_basepoints.funding = wallet::CPubKey(plaintext.data() + pos, PUBKEY_SIZE);
        pos += PUBKEY_SIZE;
        remote_basepoints.revocation = wallet::CPubKey(plaintext.data() + pos, PUBKEY_SIZE);
        pos += PUBKEY_SIZE;
        remote_basepoints.payment = wallet::CPubKey(plaintext.data() + pos, PUBKEY_SIZE);
        pos += PUBKEY_SIZE;
        remote_basepoints.delayed_payment = wallet::CPubKey(plaintext.data() + pos, PUBKEY_SIZE);
        pos += PUBKEY_SIZE;
        remote_basepoints.htlc = wallet::CPubKey(plaintext.data() + pos, PUBKEY_SIZE);
        pos += PUBKEY_SIZE;

        // For recovery, initiate force close with the peer
        // The peer will broadcast their commitment, which we can claim via watchtower
        EmitEvent(NodeEventType::CHANNEL_CLOSED,
                  "Restoring channel " + channel_id.id.ToString().substr(0, 16) +
                  " - initiating recovery with peer");

        // Try to connect to the peer using their node ID
        // We'll look up their address from the network graph or DNS
        NodeId remote_node_id = remote_pubkey;  // NodeId is a CPubKey

        // Check if we're already connected
        auto peer = m_peer_manager->GetPeerByNodeId(remote_pubkey);

        if (peer) {
            // Already connected - initiate data loss recovery
            InitiateDataLossRecovery(channel_id, peer->GetId());
        } else {
            // Try to find the peer's address from the network graph
            const auto& graph = m_peer_manager->GetNetworkGraph();
            const auto* node_info = graph.GetNode(remote_pubkey);

            if (node_info && !node_info->addresses.empty()) {
                // Use the first address to connect
                const std::string& address = node_info->addresses[0];

                EmitEvent(NodeEventType::CHANNEL_CLOSED,
                          "Connecting to peer at " + address + " for recovery");

                // Connect and schedule recovery
                if (ConnectPeer(remote_node_id, address)) {
                    // Queue the recovery for when connection completes
                    std::lock_guard<std::mutex> lock(m_pending_mutex);
                    m_pending_recoveries[remote_pubkey] = channel_id;
                }
            } else {
                // Cannot find peer - log and wait for them to connect to us
                EmitEvent(NodeEventType::CHANNEL_CLOSED,
                          "Cannot find peer address for recovery. "
                          "Channel will be recovered when peer connects.");

                // Store for recovery when peer connects
                std::lock_guard<std::mutex> lock(m_pending_mutex);
                m_pending_recoveries[remote_pubkey] = channel_id;
            }
        }
    }

    return true;
}

bool LightningNode::VerifyBackup(const std::vector<uint8_t>& backup) const
{
    if (backup.empty()) return false;

    uint8_t version = backup[0];

    if (version == 1) {
        // Unencrypted legacy format
        if (backup.size() < 5) return false;
        return true;
    } else if (version == 2) {
        // Encrypted format: version(1) + nonce(12) + ciphertext(min 16 for tag)
        if (backup.size() < 1 + 12 + 16) return false;

        // Try to decrypt to verify
        std::array<uint8_t, 12> nonce;
        std::copy(backup.begin() + 1, backup.begin() + 13, nonce.begin());
        std::vector<uint8_t> ciphertext(backup.begin() + 13, backup.end());

        // Derive decryption key
        auto hasher = crypto::CreateSHA3_256();
        hasher->Init();
        const std::string tag = "LightningBackupKey";
        hasher->Update(crypto::ByteSpan{reinterpret_cast<const uint8_t*>(tag.data()), tag.size()});
        hasher->Update(crypto::ByteSpan{m_node_key.begin(), m_node_key.size()});
        uint256 dec_key;
        hasher->Finalize(crypto::MutableByteSpan{dec_key.begin(), dec_key.size()});

        // Verify decryption succeeds (authentication check)
        auto aead = crypto::CreateChaCha20Poly1305();
        auto plaintext = aead->Decrypt(
            crypto::ByteSpan{dec_key.begin(), 32},
            crypto::ByteSpan{nonce.data(), nonce.size()},
            crypto::ByteSpan{},
            crypto::ByteSpan{ciphertext.data(), ciphertext.size()});

        if (plaintext.empty()) return false;
        if (plaintext[0] != 1) return false;  // Invalid inner version
        if (plaintext.size() < 5) return false;

        return true;
    }

    return false;  // Unknown version
}

// ============================================================================
// Recovery Helpers
// ============================================================================

void LightningNode::InitiateDataLossRecovery(const ChannelId& channel_id, uint64_t peer_id)
{
    // Per BOLT #2, when we've lost data, we send channel_reestablish
    // with a special value to indicate data loss:
    // - next_commitment_number = 0
    // - next_revocation_number = 0
    // This tells the peer we've lost state and they should force-close

    auto peer = m_peer_manager->GetPeer(peer_id);
    if (!peer) {
        return;
    }

    EmitEvent(NodeEventType::CHANNEL_CLOSED,
              "Initiating data loss recovery for channel " +
              channel_id.id.ToString().substr(0, 16));

    // Build channel_reestablish message with data_loss_protect
    // Message format (BOLT #2):
    // - channel_id: 32 bytes
    // - next_commitment_number: 8 bytes
    // - next_revocation_number: 8 bytes
    // - your_last_per_commitment_secret: 32 bytes (zeros = data loss)
    // - my_current_per_commitment_point: 32 bytes (can be zeros for recovery)

    std::vector<uint8_t> payload;
    payload.reserve(32 + 8 + 8 + 32 + 32);

    // channel_id
    payload.insert(payload.end(), channel_id.id.begin(), channel_id.id.end());

    // next_commitment_number = 0 (indicates data loss)
    for (int i = 0; i < 8; ++i) payload.push_back(0);

    // next_revocation_number = 0 (indicates data loss)
    for (int i = 0; i < 8; ++i) payload.push_back(0);

    // your_last_per_commitment_secret = all zeros (we don't have it)
    for (int i = 0; i < 32; ++i) payload.push_back(0);

    // my_current_per_commitment_point = all zeros (intentional for data loss)
    // Per BOLT #2, sending zeros signals we're in data loss recovery mode.
    // The remote peer should respond by force-closing the channel, allowing
    // us to recover funds via watchtower backup if we had one configured.
    for (int i = 0; i < 32; ++i) payload.push_back(0);

    // Queue the channel_reestablish message
    peer->QueueMessage(MessageType::CHANNEL_REESTABLISH, payload);

    // The peer should respond by force-closing the channel
    // Our watchtower will then handle the recovery
}

void LightningNode::CheckPendingRecoveries(const wallet::CPubKey& peer_pubkey, uint64_t peer_id)
{
    ChannelId channel_id;
    bool found = false;

    {
        std::lock_guard<std::mutex> lock(m_pending_mutex);
        auto it = m_pending_recoveries.find(peer_pubkey);
        if (it != m_pending_recoveries.end()) {
            channel_id = it->second;
            found = true;
            m_pending_recoveries.erase(it);
        }
    }

    if (found) {
        InitiateDataLossRecovery(channel_id, peer_id);
    }
}

// ============================================================================
// Internal Methods
// ============================================================================

void LightningNode::MaintenanceLoop()
{
    while (!m_stop_maintenance) {
        // Run maintenance tasks every 10 seconds
        std::this_thread::sleep_for(std::chrono::seconds(10));

        if (m_stop_maintenance) break;

        ProcessPendingChannels();
        ProcessPendingPayments();
        PruneStaleData();
        UpdateStats();
    }
}

void LightningNode::ProcessPendingChannels()
{
    // Check for channels awaiting funding confirmations
    auto pending = m_channel_manager->GetChannelsByState(
        ChannelState::AWAITING_FUNDING_DEPTH);

    for (auto& channel : pending) {
        const auto& funding = channel->GetFundingInfo();

        // Check confirmation count via callback
        if (m_confirmation_callback) {
            int32_t confirmations = m_confirmation_callback(funding.funding_outpoint.hash);
            if (confirmations >= m_config.min_confirmations) {
                // Funding is confirmed, transition channel state
                auto result = channel->OnFundingConfirmed(static_cast<uint32_t>(confirmations));
                if (result == ChannelResult::OK) {
                    OnChannelOpened(channel->GetChannelId());
                }
            }
        }
    }
}

void LightningNode::ProcessPendingPayments()
{
    std::vector<std::pair<uint256, std::string>> timed_out;
    int32_t current_height = m_chain_height.load();
    int64_t now = static_cast<int64_t>(std::time(nullptr));

    {
        std::lock_guard<std::mutex> lock(m_payment_mutex);

        for (const auto& [hash, pending] : m_pending_payments) {
            // Check for soft timeout (timeout_seconds)
            if (pending.timeout_seconds > 0 && pending.creation_time > 0) {
                int64_t elapsed = now - pending.creation_time;
                if (elapsed >= pending.timeout_seconds) {
                    timed_out.emplace_back(hash, "Payment timed out after " +
                                           std::to_string(pending.timeout_seconds) + " seconds");
                    continue;
                }
            }

            // Check for CLTV timeout (block-based)
            if (current_height > 0 && pending.timeout_height > 0 &&
                static_cast<uint32_t>(current_height) >= pending.timeout_height) {
                timed_out.emplace_back(hash, "Payment timed out (CLTV expiry)");
                continue;
            }

            // Also check the channel to see if HTLC was resolved
            auto channel = m_channel_manager->GetChannel(pending.channel_id);
            if (channel) {
                auto htlc = channel->GetHtlc(pending.htlc_id);
                if (!htlc) {
                    // HTLC no longer exists - either fulfilled or failed
                    // This will be handled by OnHtlcFulfilled/OnHtlcFailed callbacks
                    (void)channel;  // Acknowledged - callback handles resolution
                }
            }
        }
    }

    // Process timeouts outside the lock
    for (const auto& [hash, reason] : timed_out) {
        CompletePayment(hash, PaymentStatus::FAILED, uint256(), reason);
    }
}

void LightningNode::PruneStaleData()
{
    int64_t now = static_cast<int64_t>(std::time(nullptr));

    // Remove expired invoices
    {
        std::lock_guard<std::mutex> lock(m_invoice_mutex);

        for (auto it = m_invoices.begin(); it != m_invoices.end(); ) {
            if (it->second.status == InvoiceData::Status::UNPAID &&
                now > it->second.created_time + it->second.expiry) {
                it->second.status = InvoiceData::Status::EXPIRED;
                ++it;
            } else {
                ++it;
            }
        }
    }

    // Timeout expired BOLT 12 invoice requests
    {
        std::vector<std::pair<uint256, Bolt12InvoiceCallback>> timed_out;

        {
            std::lock_guard<std::mutex> lock(m_bolt12_mutex);
            for (auto it = m_pending_bolt12_requests.begin();
                 it != m_pending_bolt12_requests.end(); ) {
                if (now > it->second.timeout_time) {
                    timed_out.emplace_back(it->first, std::move(it->second.callback));
                    it = m_pending_bolt12_requests.erase(it);
                } else {
                    ++it;
                }
            }
        }

        // Call callbacks outside the lock
        for (auto& [offer_id, callback] : timed_out) {
            FetchBolt12InvoiceResult result;
            result.error = "Timeout waiting for invoice response";
            callback(result);
        }
    }
}

void LightningNode::UpdateStats()
{
    std::lock_guard<std::mutex> lock(m_stats_mutex);

    // Stats are updated in GetStats() on-demand
    // This is for any periodic stat updates
}

bool LightningNode::ForwardPayment(const ChannelId& incoming_channel,
                                    const ChannelId& outgoing_channel,
                                    uint64_t htlc_id,
                                    CAmount amount_mint,
                                    const uint256& payment_hash,
                                    uint32_t outgoing_cltv)
{
    auto in_chan = m_channel_manager->GetChannel(incoming_channel);
    auto out_chan = m_channel_manager->GetChannel(outgoing_channel);

    if (!in_chan || !out_chan) return false;

    // Calculate forwarding fee
    CAmount fee = m_config.base_fee_mint +
                  (amount_mint * m_config.fee_rate_millionths) / 1000000;

    // Add HTLC on outgoing channel
    auto [result, new_htlc_id] = out_chan->AddHtlc(
        amount_mint - fee,
        payment_hash,
        outgoing_cltv);
    (void)new_htlc_id;  // Will be used for HTLC tracking

    if (result != ChannelResult::OK) {
        return false;
    }

    // Track forwarding for stats
    {
        std::lock_guard<std::mutex> lock(m_stats_mutex);
        ++m_stats.num_payments_forwarded;
        m_stats.total_fees_earned += fee;
    }

    return true;
}

void LightningNode::OnChannelOpened(const ChannelId& channel_id)
{
    EmitEvent(NodeEventType::CHANNEL_OPENED);

    // Register with watchtower
    if (m_watchtower) {
        auto channel = m_channel_manager->GetChannel(channel_id);
        if (channel) {
            // Get delivery script from wallet
            CScript penalty_script;
            if (m_wallet) {
                std::string addr = m_wallet->GetNewAddress("lightning-penalty");
                if (!addr.empty()) {
                    auto script_dest = script::DecodeAddress(addr);
                    if (script_dest) {
                        // Convert script::CTxDestination to wallet::CTxDestination
                        if (std::holds_alternative<script::KeyIDWrapper>(*script_dest)) {
                            const auto& key_id = std::get<script::KeyIDWrapper>(*script_dest);
                            penalty_script = wallet::GetScriptForDestination(wallet::CKeyID(key_id.hash));
                        } else if (std::holds_alternative<script::ScriptIDWrapper>(*script_dest)) {
                            const auto& script_id = std::get<script::ScriptIDWrapper>(*script_dest);
                            penalty_script = wallet::GetScriptForDestination(wallet::CScriptID(script_id.hash));
                        }
                    }
                }
            }

            m_watchtower->RegisterChannel(
                channel_id,
                channel->GetLocalBasepoints(),
                channel->GetRemoteBasepoints(),
                penalty_script);
        }
    }
}

void LightningNode::OnChannelClosed(const ChannelId& channel_id, CloseType close_type)
{
    EmitEvent(NodeEventType::CHANNEL_CLOSED);

    // Unregister from watchtower
    if (m_watchtower) {
        m_watchtower->UnregisterChannel(channel_id);
    }

    // Remove from channel manager
    m_channel_manager->RemoveChannel(channel_id);

    // Channel state is managed by ChannelManager, database stores HTLCs/invoices
    // No need to update channel status in ChannelDB
}

// ============================================================================
// Payment State Machine
// ============================================================================

void LightningNode::OnHtlcFulfilled(const ChannelId& channel_id, uint64_t htlc_id,
                                     const uint256& payment_hash, const uint256& preimage)
{
    // Payment completed successfully - we received the preimage
    CompletePayment(payment_hash, PaymentStatus::SUCCEEDED, preimage);

    // Update stats
    {
        std::lock_guard<std::mutex> lock(m_stats_mutex);
        ++m_stats.num_payments_sent;
    }

    EmitEvent(NodeEventType::PAYMENT_SENT, "Payment succeeded: " +
              payment_hash.ToString().substr(0, 16));
}

void LightningNode::OnHtlcFailed(const ChannelId& channel_id, uint64_t htlc_id,
                                  const uint256& payment_hash, const std::vector<uint8_t>& error)
{
    std::string failure_reason = "Payment failed";

    // Try to decode error using shared secrets
    {
        std::lock_guard<std::mutex> lock(m_payment_mutex);
        auto it = m_pending_payments.find(payment_hash);
        if (it != m_pending_payments.end()) {
            // Attempt to decrypt error to find failing hop
            if (!error.empty() && !it->second.shared_secrets.empty()) {
                auto decoded = OnionError::Decrypt(error, it->second.shared_secrets);
                if (decoded) {
                    auto [onionError, failingHop] = *decoded;
                    failure_reason = "Failed at hop " + std::to_string(failingHop) +
                                     ": code " + std::to_string(static_cast<uint16_t>(onionError.code));

                    // Update mission control with failure
                    if (m_mission_control && failingHop < it->second.route_hops.size()) {
                        // Record the failure for the failing hop
                        const auto& hop = it->second.route_hops[failingHop];
                        PaymentAttempt attempt;
                        attempt.channel = hop.short_channel_id;
                        attempt.node = hop.pubkey;
                        attempt.success = false;
                        attempt.error_code = onionError.code;
                        attempt.timestamp = static_cast<int64_t>(std::time(nullptr));
                        m_mission_control->RecordAttempt(attempt);
                    }
                }
            }
        }
    }

    CompletePayment(payment_hash, PaymentStatus::FAILED, uint256(), failure_reason);

    EmitEvent(NodeEventType::PAYMENT_FAILED, "Payment failed: " +
              payment_hash.ToString().substr(0, 16) + " - " + failure_reason);
}

void LightningNode::CompletePayment(const uint256& payment_hash, PaymentStatus status,
                                     const uint256& preimage, const std::string& failure_reason)
{
    PaymentCallback callback;

    {
        std::lock_guard<std::mutex> lock(m_payment_mutex);

        // Update the payment result
        auto it = m_payments.find(payment_hash);
        if (it != m_payments.end()) {
            it->second.status = status;
            it->second.preimage = preimage;
            it->second.failure_reason = failure_reason;
            it->second.completion_time = static_cast<int64_t>(std::time(nullptr));
        }

        // Remove from pending
        m_pending_payments.erase(payment_hash);

        // Get and remove callback
        auto cb_it = m_payment_callbacks.find(payment_hash);
        if (cb_it != m_payment_callbacks.end()) {
            callback = std::move(cb_it->second);
            m_payment_callbacks.erase(cb_it);
        }
    }

    // Invoke callback outside lock
    if (callback) {
        std::lock_guard<std::mutex> lock(m_payment_mutex);
        auto it = m_payments.find(payment_hash);
        if (it != m_payments.end()) {
            callback(it->second);
        }
    }
}

bool LightningNode::SendPaymentAsync(const std::string& invoice,
                                      PaymentCallback callback,
                                      std::optional<CAmount> amount_mint,
                                      int timeout_seconds)
{
    // Parse and send the payment
    PaymentResult result = SendPayment(invoice, amount_mint, timeout_seconds);

    if (result.status == PaymentStatus::FAILED) {
        // Immediate failure - invoke callback directly
        if (callback) {
            callback(result);
        }
        return false;
    }

    // Register callback for async completion
    {
        std::lock_guard<std::mutex> lock(m_payment_mutex);
        m_payment_callbacks[result.payment_hash] = std::move(callback);
    }

    return true;
}

bool LightningNode::SendKeysendAsync(const NodeId& dest,
                                      CAmount amount_mint,
                                      PaymentCallback callback,
                                      std::optional<uint256> payment_hash,
                                      int timeout_seconds)
{
    // Send keysend payment
    PaymentResult result = SendKeysend(dest, amount_mint, payment_hash, timeout_seconds);

    if (result.status == PaymentStatus::FAILED) {
        // Immediate failure - invoke callback directly
        if (callback) {
            callback(result);
        }
        return false;
    }

    // Register callback for async completion
    {
        std::lock_guard<std::mutex> lock(m_payment_mutex);
        m_payment_callbacks[result.payment_hash] = std::move(callback);
    }

    return true;
}

bool LightningNode::CancelPayment(const uint256& payment_hash)
{
    std::lock_guard<std::mutex> lock(m_payment_mutex);

    auto it = m_pending_payments.find(payment_hash);
    if (it == m_pending_payments.end()) {
        return false;  // Not a pending payment
    }

    // Get the channel and try to fail the HTLC
    auto channel = m_channel_manager->GetChannel(it->second.channel_id);
    if (channel) {
        channel->FailHtlc(it->second.htlc_id);
    }

    // Mark as failed
    auto payment_it = m_payments.find(payment_hash);
    if (payment_it != m_payments.end()) {
        payment_it->second.status = PaymentStatus::FAILED;
        payment_it->second.failure_reason = "Cancelled by user";
        payment_it->second.completion_time = static_cast<int64_t>(std::time(nullptr));
    }

    m_pending_payments.erase(it);

    // Invoke callback if present
    auto cb_it = m_payment_callbacks.find(payment_hash);
    if (cb_it != m_payment_callbacks.end()) {
        if (payment_it != m_payments.end()) {
            cb_it->second(payment_it->second);
        }
        m_payment_callbacks.erase(cb_it);
    }

    return true;
}

// ============================================================================
// Payment Execution Helpers
// ============================================================================

std::shared_ptr<Channel> LightningNode::FindChannelForPeer(
    const NodeId& peer_id,
    CAmount required_amount_mint) const
{
    // Get all channels in NORMAL state
    auto channels = m_channel_manager->GetChannelsByState(ChannelState::NORMAL);

    for (const auto& channel : channels) {
        // Check if this channel is with the target peer
        if (channel->GetRemotePubKey() == peer_id) {
            // Check if channel has sufficient local balance
            CAmount available = channel->GetLocalBalance();
            CAmount reserve = channel->GetChannelReserve();

            // Must have enough balance minus reserve
            if (available > reserve && (available - reserve) >= required_amount_mint) {
                return channel;
            }
        }
    }

    return nullptr;
}

bool LightningNode::ExecutePayment(
    PaymentResult& result,
    const PaymentRoute& route,
    const uint256& payment_hash,
    const uint256& payment_secret,
    int timeout_seconds,
    const std::optional<uint256>& keysend_preimage)
{
    if (route.hops.empty()) {
        result.status = PaymentStatus::FAILED;
        result.failure_reason = "Empty route";
        return false;
    }

    // Find channel with first hop peer
    const NodeId& first_hop = route.hops[0].pubkey;
    CAmount first_hop_amount = route.total_amount_mint + route.total_fees_mint;

    auto channel = FindChannelForPeer(first_hop, first_hop_amount);
    if (!channel) {
        result.status = PaymentStatus::FAILED;
        result.failure_reason = "No channel with first hop or insufficient balance";
        return false;
    }

    // Build payment path with onion packet
    PaymentPath payment_path;
    uint32_t final_cltv = m_chain_height + m_config.min_final_cltv_expiry;

    if (!payment_path.Build(route.hops, payment_hash, final_cltv,
                            payment_secret, route.total_amount_mint, keysend_preimage)) {
        result.status = PaymentStatus::FAILED;
        result.failure_reason = "Failed to build onion packet";
        return false;
    }

    // Serialize onion packet
    std::vector<uint8_t> onion_blob = payment_path.GetOnionPacket().Serialize();

    // Calculate first hop CLTV (total with all deltas)
    uint32_t first_hop_cltv = payment_path.GetFirstHopCLTV();

    // Add HTLC to the channel
    auto [add_result, htlc_id_opt] = channel->AddHtlc(
        first_hop_amount,
        payment_hash,
        first_hop_cltv,
        onion_blob);

    if (add_result != ChannelResult::OK || !htlc_id_opt) {
        result.status = PaymentStatus::FAILED;
        result.failure_reason = std::string("Failed to add HTLC: ") +
                                ChannelResultToString(add_result);
        return false;
    }

    // Get peer for the first hop
    auto peer = m_peer_manager->GetPeerByNodeId(first_hop);
    if (!peer || !peer->IsConnected()) {
        // Fail the HTLC since we can't send the message
        channel->FailHtlc(*htlc_id_opt, {});
        result.status = PaymentStatus::FAILED;
        result.failure_reason = "First hop peer not connected";
        return false;
    }

    // Create and send UPDATE_ADD_HTLC message
    UpdateAddHtlcMessage msg;
    msg.channel_id = channel->GetChannelId();
    msg.htlc_id = *htlc_id_opt;
    msg.amount_mint = first_hop_amount;
    msg.payment_hash = payment_hash;
    msg.cltv_expiry = first_hop_cltv;
    msg.onion_routing_packet = onion_blob;

    peer->QueueMessage(MessageType::UPDATE_ADD_HTLC, msg.Serialize());

    // Store pending payment for tracking and error decryption
    {
        std::lock_guard<std::mutex> lock(m_payment_mutex);
        PendingPayment pending;
        pending.payment_hash = payment_hash;
        pending.payment_secret = payment_secret;
        pending.channel_id = channel->GetChannelId();
        pending.htlc_id = *htlc_id_opt;
        pending.amount_mint = route.total_amount_mint;
        pending.fee_mint = route.total_fees_mint;
        pending.shared_secrets = payment_path.GetSharedSecrets();
        pending.route_hops = route.hops;
        pending.creation_time = static_cast<int64_t>(std::time(nullptr));
        pending.timeout_height = first_hop_cltv;
        pending.timeout_seconds = timeout_seconds;
        pending.retry_count = 0;
        m_pending_payments[payment_hash] = std::move(pending);
    }

    result.status = PaymentStatus::PENDING;
    return true;
}

void LightningNode::OnHtlcReceived(const ChannelId& channel_id, uint64_t htlc_id,
                                    const uint256& payment_hash, CAmount amount_mint)
{
    // Check if this is for one of our invoices
    {
        std::lock_guard<std::mutex> lock(m_invoice_mutex);
        auto it = m_invoices.find(payment_hash);
        if (it != m_invoices.end() && it->second.status == InvoiceData::Status::UNPAID) {
            // This is our invoice - fulfill the HTLC with preimage
            auto channel = m_channel_manager->GetChannel(channel_id);
            if (channel && it->second.preimage) {
                channel->FulfillHtlc(htlc_id, *it->second.preimage);
                it->second.status = InvoiceData::Status::PAID;
                it->second.settled_time = static_cast<int64_t>(std::time(nullptr));

                // Update stats
                {
                    std::lock_guard<std::mutex> slock(m_stats_mutex);
                    ++m_stats.num_payments_received;
                    m_stats.total_amount_received += amount_mint;
                }

                EmitEvent(NodeEventType::INVOICE_SETTLED);
            }
            return;
        }
    }

    // Not our invoice - this might be a forward
    // Get the HTLC to access its onion blob
    auto channel = m_channel_manager->GetChannel(channel_id);
    if (!channel) {
        return;  // Channel not found
    }

    const HTLC* htlc = channel->GetHtlc(htlc_id);
    if (!htlc || htlc->onion_blob.empty()) {
        // No onion data - fail the HTLC
        channel->FailHtlc(htlc_id, {});
        return;
    }

    // Parse onion packet
    auto onion_opt = OnionPacket::Deserialize(htlc->onion_blob);
    if (!onion_opt) {
        // Invalid onion - fail with INVALID_ONION_VERSION
        channel->FailHtlc(htlc_id, {});
        return;
    }

    // Process the onion to get forwarding info
    OnionProcessor processor(m_node_key);
    auto process_result = processor.Process(*onion_opt, payment_hash);

    if (process_result.type == OnionProcessResult::Type::PROCESS_ERROR) {
        // Onion processing failed - fail the HTLC
        channel->FailHtlc(htlc_id, {});
        return;
    }

    if (process_result.type == OnionProcessResult::Type::FINAL) {
        // We are the final hop but don't have an invoice
        // Check if this is a keysend (has preimage in TLV)
        // For now, just fail it - keysend handling would extract the preimage
        // from the TLV records and verify it matches the payment_hash
        channel->FailHtlc(htlc_id, {});
        return;
    }

    // This is a forward - find the outgoing channel
    if (!process_result.payload.short_channel_id.has_value()) {
        // Missing next channel ID
        channel->FailHtlc(htlc_id, {});
        return;
    }

    ShortChannelId next_scid = *process_result.payload.short_channel_id;
    CAmount forward_amount = process_result.payload.amt_to_forward;
    uint32_t forward_cltv = process_result.payload.outgoing_cltv_value;

    // Find the outgoing channel by short channel ID
    std::shared_ptr<Channel> outgoing_channel;
    auto all_channels = m_channel_manager->GetChannelsByState(ChannelState::NORMAL);
    for (const auto& ch : all_channels) {
        if (ch->GetShortChannelId() == next_scid) {
            outgoing_channel = ch;
            break;
        }
    }

    if (!outgoing_channel) {
        // Unknown next channel
        channel->FailHtlc(htlc_id, {});
        return;
    }

    // Verify we have sufficient balance in the outgoing channel
    CAmount available = outgoing_channel->GetLocalBalance() - outgoing_channel->GetChannelReserve();
    if (available < forward_amount) {
        // Insufficient balance for forward
        channel->FailHtlc(htlc_id, {});
        return;
    }

    // Calculate fee we're collecting
    CAmount fee = amount_mint - forward_amount;
    if (fee < 0) {
        // Invalid forward amount
        channel->FailHtlc(htlc_id, {});
        return;
    }

    // Serialize the next onion packet
    std::vector<uint8_t> next_onion = process_result.next_packet.Serialize();

    // Add HTLC to outgoing channel
    auto [add_result, new_htlc_id] = outgoing_channel->AddHtlc(
        forward_amount, payment_hash, forward_cltv, next_onion);

    if (add_result != ChannelResult::OK || !new_htlc_id) {
        // Failed to add to outgoing channel
        channel->FailHtlc(htlc_id, {});
        return;
    }

    // Get peer for the outgoing channel
    NodeId next_peer = outgoing_channel->GetRemotePubKey();
    auto peer = m_peer_manager->GetPeerByNodeId(next_peer);
    if (!peer || !peer->IsConnected()) {
        // Peer not connected - fail both HTLCs
        outgoing_channel->FailHtlc(*new_htlc_id, {});
        channel->FailHtlc(htlc_id, {});
        return;
    }

    // Send UPDATE_ADD_HTLC message to next hop
    UpdateAddHtlcMessage msg;
    msg.channel_id = outgoing_channel->GetChannelId();
    msg.htlc_id = *new_htlc_id;
    msg.amount_mint = forward_amount;
    msg.payment_hash = payment_hash;
    msg.cltv_expiry = forward_cltv;
    msg.onion_routing_packet = next_onion;

    peer->QueueMessage(MessageType::UPDATE_ADD_HTLC, msg.Serialize());

    // Update forwarding stats
    {
        std::lock_guard<std::mutex> lock(m_stats_mutex);
        ++m_stats.num_payments_forwarded;
        m_stats.total_fees_earned += fee;
    }

    EmitEvent(NodeEventType::PAYMENT_FORWARDED);
}

} // namespace lightning
