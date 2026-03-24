// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <lightning/node.h>
#include <lightning/onion.h>
#include <crypto/crypto.h>
#include <crypto/interface/hash.h>
#include <crypto/interface/random.h>

#include <algorithm>
#include <ctime>
#include <filesystem>
#include <iomanip>
#include <sstream>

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

    // Set up peer manager callbacks
    PeerCallbacks callbacks;
    callbacks.on_channel_announcement = [](const ChannelInfo& /*info*/) {
        // Network graph is managed by peer manager, router references it
    };
    callbacks.on_node_announcement = [](const NodeInfo& /*info*/) {
        // Network graph is managed by peer manager, router references it
    };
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
                // TODO: Convert address to script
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
        // Short channel ID is set when funding is confirmed
        if (auto scid = channel->GetFundingInfo().funding_outpoint; !scid.IsNull()) {
            // Encode as short channel ID (block:tx:output)
            info.short_channel_id = ShortChannelId{};  // Will be set by actual funding confirmation
        }
        info.capacity_mint = channel->GetCapacity();
        info.node1 = m_node_pubkey;
        // TODO: Fill in other fields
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
    info.short_channel_id = ShortChannelId{};  // Set when funding confirmed
    info.capacity_mint = channel->GetCapacity();
    info.node1 = m_node_pubkey;
    // TODO: Fill in other fields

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
                                          std::optional<CAmount> amount_mint)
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
    if (!ExecutePayment(result, payment_route, result.payment_hash, payment_secret)) {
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
                                          std::optional<uint256> payment_hash)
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
                        payment_secret, preimage)) {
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
        InvoiceNetwork::MAINNET,  // TODO: Use actual network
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

FetchBolt12InvoiceResult LightningNode::FetchBolt12Invoice(
    const InvoiceRequest& request,
    const std::vector<BlindedPath>& paths)
{
    FetchBolt12InvoiceResult result;

    if (!m_running) {
        result.error = "Lightning node not running";
        return result;
    }

    if (paths.empty()) {
        result.error = "No blinded paths provided in offer";
        return result;
    }

    // Select a blinded path to use
    const BlindedPath& path = paths[0];

    if (!path.IsValid()) {
        result.error = "Invalid blinded path";
        return result;
    }

    // Encode the invoice request for sending
    std::string encoded_request = request.Encode();

    // Send onion message to the offer's node via the blinded path
    // The introduction node will forward the message through the blinded hops
    if (m_peer_manager) {
        // Find route to introduction node
        auto route_result = m_router->FindRoute(
            m_node_pubkey,
            path.introduction_node_id,
            0,  // No payment amount for onion message
            0); // No CLTV requirement

        if (!route_result.success) {
            result.error = "Cannot find route to offer's introduction node";
            return result;
        }

        // Send onion message with invoice request
        // The response will come back via onion message
        bool sent = m_peer_manager->SendOnionMessage(
            path,
            reinterpret_cast<const uint8_t*>(encoded_request.data()),
            encoded_request.size());

        if (!sent) {
            result.error = "Failed to send invoice request";
            return result;
        }

        // Wait for response (with timeout)
        // In production, this would be async with a callback
        // For now, we poll for the response
        constexpr int timeout_ms = 30000;
        constexpr int poll_interval_ms = 100;
        int elapsed = 0;

        while (elapsed < timeout_ms) {
            // Check if we received a response
            auto response = m_peer_manager->GetPendingBolt12Invoice(request.GetOfferId());
            if (response) {
                result.invoice = *response;
                result.success = true;
                return result;
            }

            std::this_thread::sleep_for(std::chrono::milliseconds(poll_interval_ms));
            elapsed += poll_interval_ms;
        }

        result.error = "Timeout waiting for invoice response";
        return result;
    }

    result.error = "Peer manager not available";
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

    // Check for channel funding confirmations
    // TODO: Match against pending channel funding txs
    (void)transactions;

    // Check for breach attempts (watchtower)
    if (m_watchtower) {
        m_watchtower->ProcessBlock(block_hash, transactions);
    }

    // TODO: Check for channel closing txs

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
    if (height <= m_chain_height) {
        m_chain_height = height - 1;
    }

    // Handle reorg impact on channels
    // TODO: Check if any channel confirmations need to be reverted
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

    std::vector<uint8_t> backup;

    // Add version
    backup.push_back(1);

    // Add each channel's backup data
    auto channels = m_channel_manager->GetAllChannels();
    uint32_t count = channels.size();
    backup.insert(backup.end(), reinterpret_cast<uint8_t*>(&count),
                  reinterpret_cast<uint8_t*>(&count) + 4);

    for (const auto& channel : channels) {
        // Add channel ID
        const auto& id = channel->GetChannelId().id;
        backup.insert(backup.end(), id.begin(), id.end());

        // Add funding outpoint
        const auto& funding = channel->GetFundingInfo();
        backup.insert(backup.end(), funding.funding_outpoint.hash.begin(),
                      funding.funding_outpoint.hash.end());
        uint32_t vout = funding.funding_outpoint.n;
        backup.insert(backup.end(), reinterpret_cast<uint8_t*>(&vout),
                      reinterpret_cast<uint8_t*>(&vout) + 4);

        // Add remote basepoints (needed to construct closing tx)
        // TODO: Serialize basepoints
    }

    // Encrypt backup with wallet key
    // TODO: Encrypt with node key

    return backup;
}

bool LightningNode::RestoreFromBackup(const std::vector<uint8_t>& backup)
{
    if (backup.empty() || backup[0] != 1) {
        return false;  // Invalid version
    }

    // Decrypt backup
    // TODO: Decrypt with node key

    // Parse and force-close each channel
    // This ensures we recover funds even if we've lost channel state

    return true;
}

bool LightningNode::VerifyBackup(const std::vector<uint8_t>& backup) const
{
    if (backup.empty()) return false;
    if (backup[0] != 1) return false;  // Unknown version

    // Basic structure validation
    if (backup.size() < 5) return false;

    return true;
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
        [[maybe_unused]] const auto& funding = channel->GetFundingInfo();
        // TODO: Check confirmation count via wallet/node
        // If confirmed, call channel->OnFundingConfirmed(confirmations)
    }
}

void LightningNode::ProcessPendingPayments()
{
    std::vector<uint256> timed_out;
    int32_t current_height = m_chain_height.load();

    {
        std::lock_guard<std::mutex> lock(m_payment_mutex);

        for (const auto& [hash, pending] : m_pending_payments) {
            // Check for CLTV timeout
            if (current_height > 0 && pending.timeout_height > 0 &&
                static_cast<uint32_t>(current_height) >= pending.timeout_height) {
                timed_out.push_back(hash);
            }

            // Also check the channel to see if HTLC was resolved
            auto channel = m_channel_manager->GetChannel(pending.channel_id);
            if (channel) {
                auto htlc = channel->GetHtlc(pending.htlc_id);
                if (!htlc) {
                    // HTLC no longer exists - either fulfilled or failed
                    // This will be handled by OnHtlcFulfilled/OnHtlcFailed callbacks
                }
            }
        }
    }

    // Process timeouts outside the lock
    for (const auto& hash : timed_out) {
        CompletePayment(hash, PaymentStatus::FAILED, uint256(),
                        "Payment timed out (CLTV expiry)");
    }
}

void LightningNode::PruneStaleData()
{
    // Remove expired invoices
    {
        std::lock_guard<std::mutex> lock(m_invoice_mutex);
        int64_t now = static_cast<int64_t>(std::time(nullptr));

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
                    // TODO: Convert to script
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
                    if (m_mission_control && failingHop < it->second.shared_secrets.size()) {
                        // Mark the failing channel/node as problematic
                        // Mission control will deprioritize it for future routing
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
                                      std::optional<CAmount> amount_mint)
{
    // Parse and send the payment
    PaymentResult result = SendPayment(invoice, amount_mint);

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
                                      std::optional<uint256> payment_hash)
{
    // Send keysend payment
    PaymentResult result = SendKeysend(dest, amount_mint, payment_hash);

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

    // Store shared secrets for error decryption
    // (In a full implementation, we'd store these with the payment for later use)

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

    if (process_result.type == OnionProcessResult::Type::ERROR) {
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
