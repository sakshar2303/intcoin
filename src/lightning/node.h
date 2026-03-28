// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_LIGHTNING_NODE_H
#define INTCOIN_LIGHTNING_NODE_H

#include <lightning/channel.h>
#include <lightning/channel_manager.h>
#include <lightning/channeldb.h>
#include <lightning/invoice.h>
#include <lightning/offers.h>
#include <lightning/onion.h>
#include <lightning/peer.h>
#include <lightning/router.h>
#include <lightning/watchtower.h>
#include <primitives/uint256.h>
#include <wallet/walletmanager.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace lightning {

// Node ID is a Dilithium5 public key
using NodeId = wallet::CPubKey;

/**
 * Lightning node configuration.
 */
struct LightningNodeConfig {
    // Network type (for invoice encoding)
    InvoiceNetwork network{InvoiceNetwork::MAINNET};

    // Network
    std::string listen_address{"0.0.0.0"};
    uint16_t listen_port{2216};
    bool enable_tor{false};
    std::string tor_proxy;

    // Node identity
    std::string alias;  // Max 32 bytes
    std::array<uint8_t, 3> color{{0x00, 0xd4, 0xff}};  // Cyan default

    // Channels
    CAmount min_channel_size{100000};      // 10 INT minimum
    CAmount max_channel_size{10000000000}; // 1M INT maximum
    uint16_t min_confirmations{3};
    uint16_t to_self_delay{144};           // ~1 day at 10 min blocks
    uint32_t max_htlc_value_in_flight_mint{0};  // 0 = unlimited
    uint16_t max_accepted_htlcs{483};

    // Fees (for forwarding)
    uint32_t base_fee_mint{1000};          // 1 INT base fee
    uint32_t fee_rate_millionths{1};       // 0.0001% proportional fee

    // HTLC
    uint32_t min_final_cltv_expiry{40};
    CAmount min_htlc_mint{1000};           // 0.1 INT minimum HTLC

    // Database
    std::string data_dir;

    // Watchtower
    bool enable_watchtower{true};
    std::string watchtower_address;        // External watchtower

    // Auto-pilot (automatic channel opening)
    bool enable_autopilot{false};
    double autopilot_allocation{0.6};      // 60% of wallet for channels
    size_t autopilot_max_channels{5};
};

/**
 * Lightning node statistics.
 */
struct LightningNodeStats {
    // Node
    uint64_t uptime_seconds{0};
    bool synced_to_chain{false};
    int32_t chain_height{0};

    // Peers
    size_t num_peers{0};
    size_t num_active_channels{0};
    size_t num_inactive_channels{0};
    size_t num_pending_channels{0};

    // Capacity
    CAmount total_capacity{0};
    CAmount local_balance{0};
    CAmount remote_balance{0};

    // Payments
    uint64_t num_payments_sent{0};
    uint64_t num_payments_received{0};
    uint64_t num_payments_forwarded{0};
    CAmount total_amount_sent{0};
    CAmount total_amount_received{0};
    CAmount total_fees_earned{0};

    // Network graph
    size_t num_nodes{0};
    size_t num_channels{0};
};

/**
 * Payment status.
 */
enum class PaymentStatus {
    PENDING,
    SUCCEEDED,
    FAILED
};

/**
 * Payment result.
 */
struct PaymentResult {
    PaymentStatus status{PaymentStatus::PENDING};
    uint256 payment_hash;
    uint256 preimage;
    CAmount amount_mint{0};
    CAmount fee_mint{0};
    std::string failure_reason;
    std::vector<NodeId> path;
    int64_t creation_time{0};
    int64_t completion_time{0};
};

/**
 * Pending payment tracking for async completion.
 *
 * Tracks the state of an outgoing payment while waiting for
 * HTLC fulfillment or failure.
 */
struct PendingPayment {
    uint256 payment_hash;
    uint256 payment_secret;
    ChannelId channel_id;          // First hop channel
    uint64_t htlc_id{0};           // HTLC ID on first hop
    CAmount amount_mint{0};        // Payment amount
    CAmount fee_mint{0};           // Routing fees
    std::vector<uint256> shared_secrets;  // For error decryption
    std::vector<RouteHop> route_hops;     // Route for mission control updates
    int64_t creation_time{0};
    uint32_t timeout_height{0};    // CLTV timeout
    int timeout_seconds{0};        // Soft timeout in seconds (0 = no timeout)
    int retry_count{0};            // Number of retries
};

/**
 * Payment completion callback.
 *
 * Called when a payment succeeds or fails.
 */
using PaymentCallback = std::function<void(const PaymentResult& result)>;

/**
 * Open channel request.
 */
struct OpenChannelRequest {
    NodeId node_id;
    CAmount funding_amount;
    CAmount push_amount{0};
    bool private_channel{false};
    uint16_t min_confirmations{3};
    uint32_t target_conf{6};  // Target confirmation for funding tx
};

/**
 * Open channel result.
 */
struct OpenChannelResult {
    bool success{false};
    ChannelId channel_id;
    uint256 funding_txid;
    uint32_t funding_output_index{0};
    std::string error;
};

/**
 * Close channel request.
 */
struct CloseChannelRequest {
    ChannelId channel_id;
    bool force{false};
    CScript delivery_script;  // Optional, uses wallet if empty
    uint32_t target_conf{6};
};

/**
 * Close channel result.
 */
struct CloseChannelResult {
    bool success{false};
    uint256 closing_txid;
    CloseType close_type{CloseType::NONE};
    std::string error;
};

/**
 * BOLT 12 invoice fetch result.
 */
struct FetchBolt12InvoiceResult {
    bool success{false};
    Bolt12Invoice invoice;
    std::string error;
};

/**
 * Callback for async BOLT 12 invoice fetch.
 */
using Bolt12InvoiceCallback = std::function<void(const FetchBolt12InvoiceResult& result)>;

/**
 * Lightning node event types.
 */
enum class NodeEventType {
    STARTED,
    STOPPED,
    PEER_CONNECTED,
    PEER_DISCONNECTED,
    CHANNEL_OPENED,
    CHANNEL_CLOSED,
    CHANNEL_ACTIVE,
    CHANNEL_INACTIVE,
    PAYMENT_SENT,
    PAYMENT_FAILED,
    PAYMENT_RECEIVED,
    PAYMENT_FORWARDED,
    INVOICE_CREATED,
    INVOICE_SETTLED,
    CHAIN_SYNCED,
    CHAIN_UNSYNCED
};

/**
 * Lightning node event.
 */
struct NodeEvent {
    NodeEventType type;
    int64_t timestamp;

    // Optional data
    std::optional<NodeId> node_id;
    std::optional<ChannelId> channel_id;
    std::optional<uint256> payment_hash;
    std::optional<CAmount> amount;
    std::string message;
};

using NodeEventCallback = std::function<void(const NodeEvent&)>;

/**
 * Lightning Network node.
 *
 * Integrates all Lightning components into a single node that can:
 * - Connect to peers and manage channels
 * - Send and receive payments
 * - Forward payments (routing)
 * - Generate and pay invoices
 * - Monitor the blockchain for channel events
 */
class LightningNode {
public:
    LightningNode();
    ~LightningNode();

    // Non-copyable
    LightningNode(const LightningNode&) = delete;
    LightningNode& operator=(const LightningNode&) = delete;

    // ========================================================================
    // Lifecycle
    // ========================================================================

    /**
     * Initialize the Lightning node.
     *
     * @param config Node configuration
     * @param wallet Wallet manager for funding/signing
     * @return true on success
     */
    bool Initialize(const LightningNodeConfig& config,
                    wallet::WalletManager* wallet);

    /**
     * Start the node (begin network operations).
     *
     * @return true on success
     */
    bool Start();

    /**
     * Stop the node.
     */
    void Stop();

    /**
     * Check if node is running.
     */
    bool IsRunning() const { return m_running; }

    /**
     * Callback for checking transaction confirmations.
     * Returns the number of confirmations, or -1 if transaction not found.
     */
    using ConfirmationCallback = std::function<int32_t(const uint256& txid)>;

    /**
     * Set callback for checking transaction confirmations.
     */
    void SetConfirmationCallback(ConfirmationCallback callback) {
        m_confirmation_callback = std::move(callback);
    }

    // ========================================================================
    // Node Identity
    // ========================================================================

    /**
     * Get our node public key.
     */
    const wallet::CPubKey& GetNodePubKey() const { return m_node_pubkey; }

    /**
     * Get our node ID.
     */
    NodeId GetNodeId() const;

    /**
     * Get node alias.
     */
    const std::string& GetAlias() const { return m_config.alias; }

    // ========================================================================
    // Peer Management
    // ========================================================================

    /**
     * Connect to a peer.
     *
     * @param node_id Peer's node ID
     * @param address Peer's network address
     * @return true if connection initiated
     */
    bool ConnectPeer(const NodeId& node_id, const std::string& address);

    /**
     * Disconnect from a peer.
     *
     * @param node_id Peer's node ID
     */
    void DisconnectPeer(const NodeId& node_id);

    /**
     * List connected peers.
     */
    std::vector<PeerInfo> ListPeers() const;

    /**
     * Get peer info.
     */
    std::optional<PeerInfo> GetPeer(const NodeId& node_id) const;

    // ========================================================================
    // Channel Management
    // ========================================================================

    /**
     * Open a channel with a peer.
     *
     * @param request Channel open parameters
     * @return Result with channel ID or error
     */
    OpenChannelResult OpenChannel(const OpenChannelRequest& request);

    /**
     * Close a channel.
     *
     * @param request Channel close parameters
     * @return Result with closing tx or error
     */
    CloseChannelResult CloseChannel(const CloseChannelRequest& request);

    /**
     * List all channels.
     */
    std::vector<ChannelInfo> ListChannels() const;

    /**
     * Get channel info.
     */
    std::optional<ChannelInfo> GetChannel(const ChannelId& channel_id) const;

    /**
     * Get pending channels (opening/closing).
     */
    std::vector<ChannelInfo> ListPendingChannels() const;

    /**
     * Get channel balance.
     */
    std::pair<CAmount, CAmount> GetChannelBalance(const ChannelId& channel_id) const;

    // ========================================================================
    // Payments
    // ========================================================================

    /**
     * Send a payment using an invoice.
     *
     * @param invoice BOLT 11 invoice string
     * @param amount_mint Override amount (for "any amount" invoices)
     * @param timeout_seconds Soft timeout in seconds (0 = no timeout, default 60)
     * @return Payment result
     */
    PaymentResult SendPayment(const std::string& invoice,
                              std::optional<CAmount> amount_mint = std::nullopt,
                              int timeout_seconds = 60);

    /**
     * Send a keysend payment (no invoice).
     *
     * @param dest Destination node ID
     * @param amount_mint Amount to send
     * @param payment_hash Optional payment hash (generated if not provided)
     * @param timeout_seconds Soft timeout in seconds (0 = no timeout, default 60)
     * @return Payment result
     */
    PaymentResult SendKeysend(const NodeId& dest,
                              CAmount amount_mint,
                              std::optional<uint256> payment_hash = std::nullopt,
                              int timeout_seconds = 60);

    /**
     * Track an in-flight payment.
     *
     * @param payment_hash Payment hash to track
     * @return Current payment status
     */
    std::optional<PaymentResult> TrackPayment(const uint256& payment_hash) const;

    /**
     * List all payments.
     */
    std::vector<PaymentResult> ListPayments() const;

    /**
     * Send a payment asynchronously.
     *
     * Initiates the payment and returns immediately. The callback is invoked
     * when the payment succeeds or fails.
     *
     * @param invoice BOLT 11 invoice string
     * @param callback Callback for completion notification
     * @param amount_mint Override amount (for "any amount" invoices)
     * @param timeout_seconds Soft timeout in seconds (0 = no timeout, default 60)
     * @return true if payment was initiated
     */
    bool SendPaymentAsync(const std::string& invoice,
                          PaymentCallback callback,
                          std::optional<CAmount> amount_mint = std::nullopt,
                          int timeout_seconds = 60);

    /**
     * Send a keysend payment asynchronously.
     *
     * @param dest Destination node ID
     * @param amount_mint Amount to send
     * @param callback Callback for completion notification
     * @param payment_hash Optional payment hash
     * @param timeout_seconds Soft timeout in seconds (0 = no timeout, default 60)
     * @return true if payment was initiated
     */
    bool SendKeysendAsync(const NodeId& dest,
                          CAmount amount_mint,
                          PaymentCallback callback,
                          std::optional<uint256> payment_hash = std::nullopt,
                          int timeout_seconds = 60);

    /**
     * Cancel a pending payment.
     *
     * @param payment_hash Payment to cancel
     * @return true if cancelled
     */
    bool CancelPayment(const uint256& payment_hash);

    // ========================================================================
    // Invoices
    // ========================================================================

    /**
     * Create an invoice.
     *
     * @param amount_mint Amount (0 for "any amount")
     * @param description Description or description hash
     * @param expiry_seconds Expiry time (default 3600 = 1 hour)
     * @return Invoice string and payment hash
     */
    std::pair<std::string, uint256> CreateInvoice(
        CAmount amount_mint,
        const std::string& description,
        uint32_t expiry_seconds = 3600);

    /**
     * Decode an invoice.
     *
     * @param invoice BOLT 11 invoice string
     * @return Decoded invoice or error
     */
    std::optional<Invoice> DecodeInvoice(const std::string& invoice) const;

    /**
     * List invoices.
     *
     * @param pending_only Only show unpaid invoices
     */
    std::vector<InvoiceData> ListInvoices(bool pending_only = false) const;

    /**
     * Lookup invoice by payment hash.
     */
    std::optional<InvoiceData> LookupInvoice(const uint256& payment_hash) const;

    /**
     * Cancel an invoice.
     *
     * @param payment_hash Payment hash of invoice to cancel
     * @return true if cancelled
     */
    bool CancelInvoice(const uint256& payment_hash);

    // ========================================================================
    // BOLT 12 Offers
    // ========================================================================

    /**
     * Fetch a BOLT 12 invoice for an offer.
     *
     * Sends an invoice request via onion message to the offer's node
     * and waits for a BOLT 12 invoice response.
     *
     * @param request The invoice request to send
     * @param paths Blinded paths from the offer for reaching the merchant
     * @return Result containing the invoice or error
     */
    FetchBolt12InvoiceResult FetchBolt12Invoice(
        const InvoiceRequest& request,
        const std::vector<BlindedPath>& paths);

    /**
     * Fetch a BOLT 12 invoice asynchronously.
     *
     * Sends an invoice request via onion message and returns immediately.
     * The callback is invoked when the invoice is received or on timeout.
     *
     * @param request The invoice request to send
     * @param paths Blinded paths from the offer
     * @param callback Callback invoked with result
     * @param timeout_ms Timeout in milliseconds (default 30 seconds)
     * @return true if request was sent successfully
     */
    bool FetchBolt12InvoiceAsync(
        const InvoiceRequest& request,
        const std::vector<BlindedPath>& paths,
        Bolt12InvoiceCallback callback,
        uint32_t timeout_ms = 30000);

    /**
     * Handle incoming BOLT 12 invoice response.
     *
     * Called by peer manager when an invoice response arrives via onion message.
     *
     * @param offer_id The offer ID this invoice responds to
     * @param invoice The received invoice
     */
    void OnBolt12InvoiceReceived(const uint256& offer_id, const Bolt12Invoice& invoice);

    // ========================================================================
    // Routing
    // ========================================================================

    /**
     * Find a route to a destination.
     *
     * @param dest Destination node ID
     * @param amount_mint Amount to route
     * @param max_hops Maximum path length
     * @return Route or empty if not found
     */
    std::optional<PaymentRoute> FindRoute(const NodeId& dest,
                                           CAmount amount_mint,
                                           size_t max_hops = 20) const;

    /**
     * Get network graph info.
     */
    NetworkGraph GetNetworkGraph() const;

    /**
     * Describe network graph (for debugging).
     */
    std::string DescribeGraph() const;

    // ========================================================================
    // Chain Sync
    // ========================================================================

    /**
     * Notify of new block.
     *
     * @param block_hash Block hash
     * @param height Block height
     * @param transactions Transactions in the block
     */
    void OnNewBlock(const uint256& block_hash,
                    int32_t height,
                    const std::vector<CTransaction>& transactions);

    /**
     * Notify of block disconnection (reorg).
     *
     * @param block_hash Block hash being disconnected
     * @param height Block height
     */
    void OnBlockDisconnected(const uint256& block_hash, int32_t height);

    /**
     * Check if synced to chain tip.
     */
    bool IsSyncedToChain() const { return m_synced_to_chain; }

    // ========================================================================
    // Statistics
    // ========================================================================

    /**
     * Get node statistics.
     */
    LightningNodeStats GetStats() const;

    /**
     * Get fee report.
     */
    struct FeeReport {
        CAmount total_fees_earned{0};
        CAmount total_fees_paid{0};
        size_t num_forwards{0};
        size_t num_payments{0};
    };
    FeeReport GetFeeReport() const;

    // ========================================================================
    // Events
    // ========================================================================

    /**
     * Subscribe to node events.
     */
    void SubscribeEvents(NodeEventCallback callback);

    /**
     * Unsubscribe from events.
     */
    void UnsubscribeEvents();

    // ========================================================================
    // Backup & Recovery
    // ========================================================================

    /**
     * Export channel backup (SCB - Static Channel Backup).
     *
     * @return Encrypted backup data
     */
    std::vector<uint8_t> ExportChannelBackup() const;

    /**
     * Restore from channel backup.
     *
     * This triggers force-close of all backed up channels.
     *
     * @param backup Backup data from ExportChannelBackup
     * @return true if restoration initiated
     */
    bool RestoreFromBackup(const std::vector<uint8_t>& backup);

    /**
     * Verify channel backup is valid.
     */
    bool VerifyBackup(const std::vector<uint8_t>& backup) const;

    // ========================================================================
    // Transaction Broadcast Integration
    // ========================================================================

    /**
     * Callback type for broadcasting transactions.
     * Returns true if the transaction was accepted.
     */
    using BroadcastCallback = std::function<bool(const CTransaction& tx)>;

    /**
     * Set the broadcast callback for relaying transactions to the network.
     * Must be called before Start().
     *
     * @param callback Function to broadcast transactions
     */
    void SetBroadcastCallback(BroadcastCallback callback) {
        m_broadcast_callback = std::move(callback);
    }

    /**
     * Broadcast a transaction to the network.
     *
     * @param tx Transaction to broadcast
     * @return true if broadcast was successful
     */
    bool BroadcastTransaction(const CTransaction& tx);

private:
    LightningNodeConfig m_config;
    wallet::WalletManager* m_wallet{nullptr};

    // Node identity
    wallet::CKey m_node_key;
    wallet::CPubKey m_node_pubkey;

    // Core components
    std::unique_ptr<PeerManager> m_peer_manager;
    std::unique_ptr<ChannelManager> m_channel_manager;
    std::unique_ptr<IntegratedChannelManager> m_integrated_manager;  // Validation layer
    std::unique_ptr<MissionControl> m_mission_control;
    std::unique_ptr<PaymentRouter> m_router;
    std::unique_ptr<ChannelDB> m_channel_db;
    std::unique_ptr<WatchtowerClient> m_watchtower;

    // Invoice tracking (using InvoiceData from channeldb.h)
    std::map<uint256, InvoiceData> m_invoices;
    mutable std::mutex m_invoice_mutex;

    // Payment tracking
    std::map<uint256, PaymentResult> m_payments;
    mutable std::mutex m_payment_mutex;

    // Pending payment tracking (for async completion)
    std::map<uint256, PendingPayment> m_pending_payments;
    std::map<uint256, PaymentCallback> m_payment_callbacks;

    // Pending BOLT 12 invoice requests (offer_id -> callback + timeout)
    struct PendingBolt12Request {
        Bolt12InvoiceCallback callback;
        int64_t timeout_time;
    };
    std::map<uint256, PendingBolt12Request> m_pending_bolt12_requests;
    mutable std::mutex m_bolt12_mutex;

    // Chain state
    std::atomic<int32_t> m_chain_height{0};
    std::atomic<bool> m_synced_to_chain{false};

    // Statistics
    LightningNodeStats m_stats;
    int64_t m_start_time{0};
    mutable std::mutex m_stats_mutex;

    // Events
    NodeEventCallback m_event_callback;
    std::mutex m_event_mutex;

    // Transaction broadcast callback
    BroadcastCallback m_broadcast_callback;

    // Transaction confirmation callback
    ConfirmationCallback m_confirmation_callback;

    // Pending recoveries (remote_pubkey -> channel_id)
    std::map<wallet::CPubKey, ChannelId> m_pending_recoveries;
    mutable std::mutex m_pending_mutex;

    // State
    std::atomic<bool> m_running{false};
    std::atomic<bool> m_initialized{false};

    // Background threads
    std::thread m_maintenance_thread;
    std::atomic<bool> m_stop_maintenance{false};

    // Internal methods
    void EmitEvent(NodeEventType type, const std::string& message = "");
    void MaintenanceLoop();
    void ProcessPendingChannels();
    void ProcessPendingPayments();
    void PruneStaleData();

    // Recovery helpers
    void InitiateDataLossRecovery(const ChannelId& channel_id, uint64_t peer_id);
    void CheckPendingRecoveries(const wallet::CPubKey& peer_pubkey, uint64_t peer_id);

    // Payment execution helpers
    std::shared_ptr<Channel> FindChannelForPeer(const NodeId& peer_id,
                                                  CAmount required_amount_mint) const;
    bool ExecutePayment(PaymentResult& result,
                        const PaymentRoute& route,
                        const uint256& payment_hash,
                        const uint256& payment_secret,
                        int timeout_seconds = 60,
                        const std::optional<uint256>& keysend_preimage = std::nullopt);

    // Payment forwarding
    bool ForwardPayment(const ChannelId& incoming_channel,
                        const ChannelId& outgoing_channel,
                        uint64_t htlc_id,
                        CAmount amount_mint,
                        const uint256& payment_hash,
                        uint32_t outgoing_cltv);

    // Channel event handlers
    void OnChannelOpened(const ChannelId& channel_id);
    void OnChannelClosed(const ChannelId& channel_id, CloseType close_type);
    void OnHtlcReceived(const ChannelId& channel_id, uint64_t htlc_id,
                        const uint256& payment_hash, CAmount amount_mint);

    // Payment state machine handlers
    void OnHtlcFulfilled(const ChannelId& channel_id, uint64_t htlc_id,
                         const uint256& payment_hash, const uint256& preimage);
    void OnHtlcFailed(const ChannelId& channel_id, uint64_t htlc_id,
                      const uint256& payment_hash, const std::vector<uint8_t>& error);
    void CompletePayment(const uint256& payment_hash, PaymentStatus status,
                         const uint256& preimage = uint256(),
                         const std::string& failure_reason = "");

    // Update stats
    void UpdateStats();
};

/**
 * Get default Lightning node data directory.
 */
std::string GetLightningDataDir(const std::string& base_datadir);

/**
 * Generate node alias from pubkey if not provided.
 */
std::string GenerateNodeAlias(const wallet::CPubKey& pubkey);

} // namespace lightning

#endif // INTCOIN_LIGHTNING_NODE_H
