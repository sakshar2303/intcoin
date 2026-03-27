// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_NODEINTERFACE_H
#define INTCOIN_QT_NODEINTERFACE_H

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <primitives/uint256.h>

namespace wallet {
class WalletManager;
struct Balance;
struct WalletTransaction;
struct AddressInfo;
enum class WalletState;
}

namespace blocksync {
struct SyncProgress;
}

namespace net {
enum class ChainType;
}

class CBlock;
class CTransaction;

namespace node {
class Node;
}

namespace gui {

/**
 * Connection state for remote node interface.
 */
enum class ConnectionState {
    DISCONNECTED,
    CONNECTING,
    CONNECTED,
    ERROR
};

/**
 * Blockchain information summary.
 */
struct BlockchainInfo {
    std::string chain;
    int32_t blocks{0};
    int32_t headers{0};
    uint256 bestBlockHash;
    int64_t bestBlockTime{0};
    double verificationProgress{0.0};
    bool initialBlockDownload{false};
    uint64_t chainWork{0};
    int64_t sizeOnDisk{0};
    bool pruned{false};
};

/**
 * Network information summary.
 */
struct NetworkInfo {
    int32_t version{0};
    std::string subversion;
    int32_t protocolVersion{0};
    int32_t connections{0};
    int32_t connectionsIn{0};
    int32_t connectionsOut{0};
    bool networkActive{true};
    std::vector<std::string> networks;
    double relayFee{0.0};
};

/**
 * Peer information.
 */
struct PeerInfo {
    int64_t id{0};
    std::string addr;
    std::string addrLocal;
    int32_t version{0};
    std::string subver;
    bool inbound{false};
    int32_t startingHeight{0};
    int32_t syncedHeaders{0};
    int32_t syncedBlocks{0};
    int64_t lastSend{0};
    int64_t lastRecv{0};
    int64_t bytesSent{0};
    int64_t bytesRecv{0};
    int64_t connTime{0};
    double pingTime{0.0};
    std::string network;
};

/**
 * Mempool information.
 */
struct MempoolInfo {
    int64_t size{0};
    int64_t bytes{0};
    int64_t usage{0};
    int64_t maxMempool{0};
    double mempoolMinFee{0.0};
};

/**
 * Mining information.
 */
struct MiningInfo {
    bool mining{false};
    int32_t threads{0};
    double hashrate{0.0};
    int32_t blocksFound{0};
    double networkHashrate{0.0};
    double difficulty{0.0};
};

// ============================================================================
// Lightning Network Structures
// ============================================================================

/**
 * Lightning node status information.
 */
struct LightningInfo {
    bool enabled{false};
    bool synced{false};
    std::string nodeId;
    std::string alias;
    size_t numPeers{0};
    size_t numActiveChannels{0};
    size_t numPendingChannels{0};
    int64_t localBalance{0};     // Total local balance in mINT
    int64_t remoteBalance{0};    // Total remote balance in mINT
    int64_t totalCapacity{0};    // Total channel capacity in mINT
};

/**
 * Lightning peer information.
 */
struct LightningPeer {
    std::string nodeId;
    std::string alias;
    std::string address;
    bool connected{false};
    size_t numChannels{0};
    int64_t bytesSent{0};
    int64_t bytesRecv{0};
};

/**
 * Lightning channel state.
 */
enum class ChannelState {
    PENDING_OPEN,
    OPEN,
    PENDING_CLOSE,
    FORCE_CLOSING,
    CLOSED,
    WAITING_CLOSE
};

/**
 * Lightning channel information.
 */
struct LightningChannel {
    std::string channelId;
    std::string shortChannelId;
    std::string remotePubKey;
    std::string remoteAlias;
    int64_t capacity{0};         // Channel capacity in mINT
    int64_t localBalance{0};     // Our balance in mINT
    int64_t remoteBalance{0};    // Their balance in mINT
    ChannelState state{ChannelState::PENDING_OPEN};
    bool isPublic{true};
    bool isActive{false};
    int confirmations{0};
    uint32_t localCsvDelay{0};
    uint32_t remoteCsvDelay{0};
    int64_t totalSent{0};
    int64_t totalReceived{0};
};

/**
 * Invoice state.
 */
enum class InvoiceState {
    UNPAID,
    PAID,
    EXPIRED,
    CANCELLED
};

/**
 * Lightning invoice information.
 */
struct LightningInvoice {
    std::string paymentHash;
    std::string paymentRequest;  // BOLT 11 encoded invoice
    int64_t amount{0};           // Amount in mINT (0 = any amount)
    std::string description;
    int64_t createdAt{0};        // Unix timestamp
    int64_t expiresAt{0};        // Unix timestamp
    InvoiceState state{InvoiceState::UNPAID};
    std::string preimage;        // Revealed when paid
    int64_t amountPaid{0};       // Actual amount paid
};

/**
 * Payment state.
 */
enum class PaymentState {
    PENDING,
    SUCCEEDED,
    FAILED
};

/**
 * Lightning payment information.
 */
struct LightningPayment {
    std::string paymentHash;
    std::string paymentPreimage;
    int64_t amount{0};           // Amount in mINT
    int64_t fee{0};              // Fee paid in mINT
    PaymentState state{PaymentState::PENDING};
    std::string destination;     // Destination node ID
    std::string description;
    int64_t createdAt{0};        // Unix timestamp
    int64_t settledAt{0};        // Unix timestamp (if settled)
    std::string failureReason;
};

/**
 * Wallet balance information.
 */
struct WalletBalance {
    int64_t confirmed{0};
    int64_t unconfirmed{0};
    int64_t immature{0};
    int64_t total{0};
};

/**
 * Abstract interface for node operations.
 *
 * This interface allows the Qt wallet to work with either an embedded
 * node (LocalNodeInterface) or a remote intcoind via RPC (RemoteNodeInterface).
 */
class INodeInterface {
public:
    virtual ~INodeInterface() = default;

    // === Connection Management ===

    /**
     * Get connection state (for remote mode).
     */
    virtual ConnectionState GetConnectionState() const = 0;

    /**
     * Get connection error message (if any).
     */
    virtual std::string GetConnectionError() const = 0;

    /**
     * Check if this is a local (embedded) node.
     */
    virtual bool IsLocal() const = 0;

    // === Blockchain Information ===

    /**
     * Get blockchain information.
     */
    virtual BlockchainInfo GetBlockchainInfo() = 0;

    /**
     * Get current block height.
     */
    virtual int32_t GetBlockCount() = 0;

    /**
     * Get best block hash.
     */
    virtual uint256 GetBestBlockHash() = 0;

    /**
     * Get block hash at height.
     */
    virtual uint256 GetBlockHash(int32_t height) = 0;

    /**
     * Get block by hash.
     */
    virtual bool GetBlock(const uint256& hash, CBlock& block) = 0;

    /**
     * Get block by height.
     */
    virtual bool GetBlockByHeight(int32_t height, CBlock& block) = 0;

    /**
     * Get sync progress.
     */
    virtual blocksync::SyncProgress GetSyncProgress() = 0;

    // === Network Information ===

    /**
     * Get network information.
     */
    virtual NetworkInfo GetNetworkInfo() = 0;

    /**
     * Get connected peers.
     */
    virtual std::vector<PeerInfo> GetPeerInfo() = 0;

    /**
     * Disconnect a peer by ID.
     */
    virtual bool DisconnectPeer(int64_t peerId) = 0;

    /**
     * Ban a peer address.
     */
    virtual bool BanPeer(const std::string& address, int64_t banTimeSeconds) = 0;

    /**
     * Unban a peer address.
     */
    virtual bool UnbanPeer(const std::string& address) = 0;

    /**
     * Get list of banned addresses.
     */
    virtual std::vector<std::pair<std::string, int64_t>> GetBannedPeers() = 0;

    // === Mempool ===

    /**
     * Get mempool information.
     */
    virtual MempoolInfo GetMempoolInfo() = 0;

    /**
     * Get raw mempool transaction IDs.
     */
    virtual std::vector<uint256> GetRawMempool() = 0;

    // === Mining ===

    /**
     * Get mining information.
     */
    virtual MiningInfo GetMiningInfo() = 0;

    /**
     * Start mining.
     */
    virtual bool StartMining(int threads, const std::string& address) = 0;

    /**
     * Stop mining.
     */
    virtual bool StopMining() = 0;

    // === Wallet ===

    /**
     * Check if wallet is available.
     */
    virtual bool HasWallet() = 0;

    /**
     * Get wallet balance.
     */
    virtual WalletBalance GetWalletBalance() = 0;

    /**
     * Get wallet state (encrypted/locked/unlocked).
     */
    virtual wallet::WalletState GetWalletState() = 0;

    /**
     * Encrypt wallet with passphrase.
     */
    virtual bool EncryptWallet(const std::string& passphrase) = 0;

    /**
     * Unlock wallet.
     */
    virtual bool UnlockWallet(const std::string& passphrase, int64_t timeoutSeconds = 0) = 0;

    /**
     * Lock wallet.
     */
    virtual bool LockWallet() = 0;

    /**
     * Change wallet passphrase.
     */
    virtual bool ChangePassphrase(const std::string& oldPass, const std::string& newPass) = 0;

    /**
     * Generate new address.
     */
    virtual std::string GetNewAddress(const std::string& label = "") = 0;

    /**
     * List wallet addresses.
     */
    virtual std::vector<wallet::AddressInfo> ListAddresses() = 0;

    /**
     * Get wallet transactions.
     */
    virtual std::vector<wallet::WalletTransaction> ListTransactions(int count = 10, int skip = 0) = 0;

    /**
     * Send coins to address.
     */
    virtual std::string SendToAddress(const std::string& address, int64_t amount,
                                       const std::string& comment = "") = 0;

    /**
     * Sign a message with address.
     */
    virtual std::string SignMessage(const std::string& address, const std::string& message) = 0;

    /**
     * Verify a signed message.
     */
    virtual bool VerifyMessage(const std::string& address, const std::string& signature,
                                const std::string& message) = 0;

    /**
     * Rescan blockchain for wallet transactions.
     */
    virtual int64_t RescanBlockchain(int32_t startHeight = 0, int32_t stopHeight = -1) = 0;

    /**
     * Backup wallet to file.
     */
    virtual bool BackupWallet(const std::string& destination) = 0;

    /**
     * Get raw transaction hex.
     *
     * @param txid Transaction ID
     * @return Hex-encoded transaction, or empty string if not found
     */
    virtual std::string GetRawTransactionHex(const uint256& txid) = 0;

    /**
     * Get wallet manager (only available for local node).
     */
    virtual wallet::WalletManager* GetWalletManager() = 0;

    // === Lightning Network ===

    /**
     * Check if Lightning Network is enabled.
     */
    virtual bool IsLightningEnabled() = 0;

    /**
     * Get Lightning node information.
     */
    virtual LightningInfo GetLightningInfo() = 0;

    /**
     * Get Lightning peers.
     */
    virtual std::vector<LightningPeer> GetLightningPeers() = 0;

    /**
     * Connect to a Lightning peer.
     * @param nodeId Peer's node ID (Dilithium5 pubkey hex)
     * @param address Peer's address (host:port)
     * @return true if connection initiated successfully
     */
    virtual bool ConnectLightningPeer(const std::string& nodeId, const std::string& address) = 0;

    /**
     * Disconnect from a Lightning peer.
     */
    virtual bool DisconnectLightningPeer(const std::string& nodeId) = 0;

    /**
     * Get Lightning channels.
     */
    virtual std::vector<LightningChannel> GetLightningChannels() = 0;

    /**
     * Get pending Lightning channels.
     */
    virtual std::vector<LightningChannel> GetPendingLightningChannels() = 0;

    /**
     * Open a Lightning channel.
     * @param nodeId Peer's node ID
     * @param amount Channel funding amount in mINT
     * @param pushAmount Amount to push to peer in mINT
     * @param isPrivate Whether channel should be private
     * @return Channel ID if successful, empty string on failure
     */
    virtual std::string OpenLightningChannel(const std::string& nodeId,
                                              int64_t amount,
                                              int64_t pushAmount = 0,
                                              bool isPrivate = false) = 0;

    /**
     * Close a Lightning channel.
     * @param channelId Channel ID
     * @param force Force close (unilateral)
     * @return Closing transaction ID if successful
     */
    virtual std::string CloseLightningChannel(const std::string& channelId, bool force = false) = 0;

    /**
     * Create a Lightning invoice.
     * @param amount Amount in mINT (0 = any amount)
     * @param description Invoice description
     * @param expirySecs Expiry time in seconds (default 1 hour)
     * @return Invoice data
     */
    virtual LightningInvoice CreateLightningInvoice(int64_t amount,
                                                     const std::string& description,
                                                     uint32_t expirySecs = 3600) = 0;

    /**
     * Decode a Lightning invoice.
     * @param paymentRequest BOLT 11 encoded invoice string
     * @return Decoded invoice or nullopt if invalid
     */
    virtual std::optional<LightningInvoice> DecodeLightningInvoice(const std::string& paymentRequest) = 0;

    /**
     * Pay a Lightning invoice.
     * @param paymentRequest BOLT 11 encoded invoice
     * @param amount Amount to pay in mINT (only for zero-amount invoices)
     * @param timeoutSecs Timeout in seconds
     * @return Payment result
     */
    virtual LightningPayment PayLightningInvoice(const std::string& paymentRequest,
                                                  int64_t amount = 0,
                                                  uint32_t timeoutSecs = 60) = 0;

    /**
     * Send a spontaneous payment (keysend).
     * @param destination Destination node ID
     * @param amount Amount in mINT
     * @param timeoutSecs Timeout in seconds
     * @return Payment result
     */
    virtual LightningPayment SendKeysend(const std::string& destination,
                                          int64_t amount,
                                          uint32_t timeoutSecs = 60) = 0;

    /**
     * Get Lightning invoices.
     * @param pendingOnly Only return unpaid invoices
     */
    virtual std::vector<LightningInvoice> GetLightningInvoices(bool pendingOnly = false) = 0;

    /**
     * Get Lightning payments.
     * @param includeIncomplete Include pending/failed payments
     */
    virtual std::vector<LightningPayment> GetLightningPayments(bool includeIncomplete = false) = 0;

    /**
     * Cancel a Lightning invoice.
     */
    virtual bool CancelLightningInvoice(const std::string& paymentHash) = 0;

    // === RPC ===

    /**
     * Execute raw RPC command.
     */
    virtual std::string ExecuteRpc(const std::string& method,
                                    const std::vector<std::string>& params = {}) = 0;

    // === Callbacks ===

    using BlockCallback = std::function<void(int32_t height, const uint256& hash)>;
    using TxCallback = std::function<void(const uint256& txid)>;
    using ConnectionCallback = std::function<void(ConnectionState state)>;

    /**
     * Register callback for new blocks.
     */
    virtual void SetBlockCallback(BlockCallback callback) = 0;

    /**
     * Register callback for wallet transactions.
     */
    virtual void SetTxCallback(TxCallback callback) = 0;

    /**
     * Register callback for connection state changes.
     */
    virtual void SetConnectionCallback(ConnectionCallback callback) = 0;
};

/**
 * Create local node interface wrapping an embedded node.
 */
std::unique_ptr<INodeInterface> CreateLocalNodeInterface(::node::Node* node);

/**
 * Create remote node interface connecting via RPC.
 */
std::unique_ptr<INodeInterface> CreateRemoteNodeInterface(
    const std::string& host, uint16_t port,
    const std::string& user, const std::string& password);

} // namespace gui

#endif // INTCOIN_QT_NODEINTERFACE_H
