// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <lightning/node.h>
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

        // Set up watchtower callbacks
        m_watchtower->SetBroadcastCallback([](const CTransaction& tx) {
            // TODO: Broadcast via wallet/node
            return true;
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
        // TODO: via wallet/node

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

    // Execute payment
    // TODO: Build onion and send along route

    result.status = PaymentStatus::PENDING;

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

    // Execute payment (include preimage in onion for keysend)
    // TODO: Build onion with TLV payload including preimage

    result.status = PaymentStatus::PENDING;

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
    std::lock_guard<std::mutex> lock(m_payment_mutex);

    for (auto& [hash, payment] : m_payments) {
        if (payment.status == PaymentStatus::PENDING) {
            // TODO: Check HTLC status
        }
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
    // TODO: Decode onion and forward to next hop
}

} // namespace lightning
