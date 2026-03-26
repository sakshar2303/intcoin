// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_NODEINTERFACE_H
#define INTCOIN_QT_NODEINTERFACE_H

#include <primitives/uint256.h>
#include <util/result.h>

#include <QObject>
#include <QString>
#include <QJsonObject>
#include <QJsonArray>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace gui {

/**
 * Node connection mode.
 */
enum class NodeMode {
    DISCONNECTED,   // Not connected to any node
    RPC_CLIENT      // Connected to external node via RPC
};

/**
 * Network type for the node.
 */
enum class NetworkType {
    MAINNET,
    TESTNET,
    SIGNET,
    REGTEST
};

/**
 * Blockchain information.
 */
struct BlockchainInfo {
    QString chain;
    int blocks{0};
    int headers{0};
    QString bestBlockHash;
    double difficulty{0.0};
    double verificationProgress{0.0};
    bool initialBlockDownload{true};
    int64_t sizeOnDisk{0};
    bool pruned{false};
};

/**
 * Network information.
 */
struct NetworkInfo {
    int version{0};
    QString subversion;
    int protocolVersion{0};
    int connections{0};
    int connectionsIn{0};
    int connectionsOut{0};
    bool networkActive{true};
    QStringList networks;
};

/**
 * Mempool information.
 */
struct MempoolInfo {
    size_t size{0};
    size_t bytes{0};
    size_t usage{0};
    int64_t maxMempool{0};
    double minFeeRate{0.0};
};

/**
 * Peer information.
 */
struct PeerInfo {
    int64_t nodeId{0};
    std::string address;
    std::string addrLocal;
    std::string network;
    int version{0};
    std::string subVersion;
    bool isInbound{false};
    int64_t connTime{0};
    int64_t lastSend{0};
    int64_t lastRecv{0};
    int64_t bytesSent{0};
    int64_t bytesRecv{0};
    double pingTime{0.0};
    double pingWait{0.0};
    int startingHeight{0};
    int currentHeight{0};
    int banScore{0};
    bool bip152HbMode{false};
};

/**
 * Ban entry information.
 */
struct BanInfo {
    std::string address;
    int64_t banTime{0};
    int64_t banUntil{0};
};

/**
 * Address information for wallet.
 */
struct AddressInfo {
    std::string address;
    std::string label;
    bool isMine{false};
    bool isChange{false};
};

/**
 * Send result.
 */
struct SendResult {
    bool success{false};
    std::string txid;
    std::string error;
};

/**
 * Mining information.
 */
struct MiningInfo {
    int blocks{0};
    double difficulty{0.0};
    double networkHashRate{0.0};
    bool mining{false};
    int threads{0};
    QString currentAddress;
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
 * Transaction record from wallet.
 */
struct WalletTransaction {
    QString txid;
    int64_t time{0};
    int64_t amount{0};
    int64_t fee{0};
    int confirmations{0};
    QString address;
    QString label;
    QString category;  // send, receive, generate, immature
};

/**
 * UTXO information.
 */
struct UnspentOutput {
    std::string txid;
    uint32_t vout{0};
    std::string address;
    std::string label;
    int64_t amount{0};
    int confirmations{0};
    int64_t timestamp{0};
    bool spendable{true};
    bool solvable{true};
};

/**
 * Block template for mining.
 */
struct BlockTemplate {
    QString previousBlockHash;
    int height{0};
    int64_t coinbaseValue{0};
    uint32_t bits{0};
    int64_t curTime{0};
    QString target;
    std::vector<QString> transactions;
    bool valid{false};
};

/**
 * Options for creating a wallet.
 */
struct CreateWalletOptions {
    bool encrypt{false};
    bool disablePrivateKeys{false};
    bool makeBlank{false};
    bool externalSigner{false};
};

/**
 * Abstract interface for node operations.
 *
 * Provides a unified API for RPC client operations.
 * The GUI code uses this interface to communicate with intcoind.
 */
class INodeInterface : public QObject {
    Q_OBJECT

public:
    virtual ~INodeInterface() = default;

    // =========================================================================
    // Connection Management
    // =========================================================================

    /**
     * Get the current connection mode.
     */
    virtual NodeMode GetMode() const = 0;

    /**
     * Check if connected/running.
     */
    virtual bool IsConnected() const = 0;

    /**
     * Get the network type.
     */
    virtual NetworkType GetNetwork() const = 0;

    /**
     * Get connection/node status string.
     */
    virtual QString GetStatusString() const = 0;

    /**
     * Check if node is in Initial Block Download (syncing).
     *
     * During IBD:
     * - Mining is disabled (would mine on outdated chain)
     * - Fee estimation is unreliable
     * - Transaction relay is limited
     */
    virtual bool IsInIBD() const = 0;

    /**
     * Shutdown the node/disconnect.
     */
    virtual void Shutdown() = 0;

    // =========================================================================
    // Blockchain Information
    // =========================================================================

    /**
     * Get blockchain info.
     */
    virtual util::Result<BlockchainInfo> GetBlockchainInfo() = 0;

    /**
     * Get best block hash.
     */
    virtual util::Result<QString> GetBestBlockHash() = 0;

    /**
     * Get block count.
     */
    virtual util::Result<int> GetBlockCount() = 0;

    /**
     * Get block hash at height.
     */
    virtual util::Result<QString> GetBlockHash(int height) = 0;

    /**
     * Get block data.
     * @param verbosity 0=hex, 1=json, 2=json with tx details
     */
    virtual util::Result<QJsonObject> GetBlock(const QString& hash, int verbosity = 1) = 0;

    /**
     * Get block header.
     */
    virtual util::Result<QJsonObject> GetBlockHeader(const QString& hash) = 0;

    // =========================================================================
    // Network Information
    // =========================================================================

    /**
     * Get network info.
     */
    virtual util::Result<NetworkInfo> GetNetworkInfo() = 0;

    /**
     * Get peer info.
     */
    virtual util::Result<std::vector<PeerInfo>> GetPeerInfo() = 0;

    /**
     * Get connection count.
     */
    virtual util::Result<int> GetConnectionCount() = 0;

    /**
     * Add a node.
     */
    virtual util::Result<void> AddNode(const QString& address) = 0;

    /**
     * Disconnect a node.
     */
    virtual util::Result<void> DisconnectNode(const QString& address) = 0;

    /**
     * Ban a node.
     */
    virtual util::Result<void> SetBan(const QString& subnet, bool add, int banTime = 86400) = 0;

    /**
     * Get ban list.
     */
    virtual std::vector<BanInfo> GetBanList() = 0;

    // =========================================================================
    // Mempool
    // =========================================================================

    /**
     * Get mempool info.
     */
    virtual util::Result<MempoolInfo> GetMempoolInfo() = 0;

    /**
     * Get raw mempool (transaction IDs).
     */
    virtual util::Result<QStringList> GetRawMempool() = 0;

    /**
     * Estimate smart fee for confirmation target.
     *
     * @param confTarget Confirmation target in blocks (1-1008)
     * @param conservative Use conservative estimate mode
     * @return Fee rate in base units per KB, or error
     */
    virtual util::Result<int64_t> EstimateSmartFee(int confTarget = 6, bool conservative = true) = 0;

    // =========================================================================
    // Wallet Management
    // =========================================================================

    /**
     * List currently loaded wallets.
     */
    virtual std::vector<std::string> listWallets() = 0;

    /**
     * List wallets available on disk (not necessarily loaded).
     */
    virtual std::vector<std::string> listWalletDir() = 0;

    /**
     * Create a new wallet.
     *
     * @param name Wallet name (ignored - INTcoin uses single "default" wallet)
     * @param passphrase Encryption passphrase (optional)
     * @param options Creation options
     * @param mnemonic Output: 24-word recovery phrase (only returned at creation)
     * @param error Output: Error message if failed
     * @return true on success
     */
    virtual bool createWallet(const std::string& name, const std::string& passphrase,
                               const CreateWalletOptions& options,
                               std::string& mnemonic, std::string& error) = 0;

    /**
     * Load a wallet.
     */
    virtual bool loadWallet(const std::string& name, std::string& error) = 0;

    /**
     * Unload a wallet.
     */
    virtual bool unloadWallet(const std::string& name, std::string& error) = 0;

    /**
     * Backup the wallet to a file.
     */
    virtual bool backupWallet(const std::string& destination) = 0;

    // =========================================================================
    // Wallet Encryption
    // =========================================================================

    /**
     * Encrypt the wallet with a passphrase.
     * This is a one-way operation - wallet cannot be unencrypted.
     */
    virtual bool EncryptWallet(const std::string& passphrase) = 0;

    /**
     * Lock an encrypted wallet.
     */
    virtual bool LockWallet() = 0;

    /**
     * Unlock an encrypted wallet for the specified duration.
     * @param passphrase The wallet passphrase
     * @param timeout Seconds to remain unlocked (0 = until locked manually)
     */
    virtual bool UnlockWallet(const std::string& passphrase, int timeout = 0) = 0;

    /**
     * Change the wallet passphrase.
     */
    virtual bool ChangePassphrase(const std::string& oldPassphrase,
                                   const std::string& newPassphrase) = 0;

    /**
     * Check if wallet is encrypted.
     */
    virtual bool IsWalletEncrypted() const = 0;

    /**
     * Check if wallet is locked.
     */
    virtual bool IsWalletLocked() const = 0;

    // =========================================================================
    // Wallet Operations
    // =========================================================================

    /**
     * Check if wallet is available.
     */
    virtual bool HasWallet() const = 0;

    /**
     * Get wallet balance.
     */
    virtual util::Result<WalletBalance> GetBalance() = 0;

    /**
     * Validate an address.
     */
    virtual bool ValidateAddress(const std::string& address) = 0;

    /**
     * Get new address.
     */
    virtual util::Result<QString> GetNewAddress(const QString& label = "") = 0;

    /**
     * List addresses.
     */
    virtual util::Result<QJsonArray> ListAddresses() = 0;

    /**
     * Set label for an address.
     *
     * @param address The address to label
     * @param label The label to set (empty to remove)
     * @return true on success
     */
    virtual bool SetAddressLabel(const QString& address, const QString& label) = 0;

    /**
     * List unspent outputs.
     */
    virtual util::Result<std::vector<UnspentOutput>> ListUnspent(int minConf = 1, int maxConf = 9999999) = 0;

    /**
     * List transactions.
     */
    virtual util::Result<std::vector<WalletTransaction>> ListTransactions(int count = 10, int skip = 0) = 0;

    /**
     * Send to address.
     */
    virtual util::Result<QString> SendToAddress(const QString& address, int64_t amount,
                                                  const QString& comment = "") = 0;

    /**
     * Sign a message with an address.
     */
    virtual util::Result<QString> SignMessage(const QString& address, const QString& message) = 0;

    /**
     * Verify a signed message.
     */
    virtual util::Result<bool> VerifyMessage(const QString& address, const QString& signature,
                                              const QString& message) = 0;

    /**
     * Abandon an unconfirmed transaction.
     *
     * Allows the inputs to be respent by marking the transaction as abandoned.
     *
     * @param txid Transaction ID to abandon
     * @return true if transaction was abandoned
     */
    virtual util::Result<bool> AbandonTransaction(const QString& txid) = 0;

    /**
     * Exported key information.
     */
    struct ExportedKeyInfo {
        QString address;
        QString privateKeyHex;
        QString label;
    };

    /**
     * Export all private keys from the wallet.
     *
     * Returns all addresses with their private keys for backup purposes.
     *
     * @return Vector of key-address pairs
     */
    virtual util::Result<std::vector<ExportedKeyInfo>> DumpPrivateKeys() = 0;

    /**
     * Export all wallet labels in IIP-329 format.
     *
     * Returns labels for addresses and transactions as JSON Lines string.
     *
     * @return JSON Lines formatted string of labels
     */
    virtual util::Result<QString> ExportLabels() = 0;

    // =========================================================================
    // Mining Operations
    // =========================================================================

    /**
     * Get mining info.
     */
    virtual util::Result<MiningInfo> GetMiningInfo() = 0;

    /**
     * Get network hash rate.
     */
    virtual util::Result<double> GetNetworkHashPS(int nblocks = 120) = 0;

    /**
     * Get block template for mining.
     */
    virtual util::Result<BlockTemplate> GetBlockTemplate() = 0;

    /**
     * Submit a mined block.
     */
    virtual util::Result<void> SubmitBlock(const QString& hexData) = 0;

    /**
     * Start mining via RPC.
     */
    virtual util::Result<void> StartMining(const QString& address, int threads) = 0;

    /**
     * Stop mining via RPC.
     */
    virtual util::Result<void> StopMining() = 0;

    // =========================================================================
    // Raw Transaction Operations
    // =========================================================================

    /**
     * Get raw transaction.
     */
    virtual util::Result<QJsonObject> GetRawTransaction(const QString& txid, bool verbose = true) = 0;

    /**
     * Decode raw transaction.
     */
    virtual util::Result<QJsonObject> DecodeRawTransaction(const QString& hexTx) = 0;

    /**
     * Send raw transaction.
     */
    virtual util::Result<QString> SendRawTransaction(const QString& hexTx) = 0;

    // =========================================================================
    // PST (Partially Signed Transaction) Operations
    // =========================================================================

    /**
     * PST analysis result.
     */
    struct PSTAnalysis {
        size_t inputsTotal{0};
        size_t inputsSigned{0};
        size_t inputsFinalized{0};
        bool isComplete{false};
        bool isSignable{false};
        std::optional<int64_t> fee;
        std::vector<size_t> missingUtxo;
        std::vector<size_t> missingSigs;
    };

    /**
     * Create a funded PST from wallet UTXOs.
     *
     * @param outputs Array of {address: amount} pairs
     * @param feeRate Fee rate in base units per KB
     * @return Base64-encoded PST
     */
    virtual util::Result<QString> CreateFundedPST(const QJsonArray& outputs, int64_t feeRate = 10000) = 0;

    /**
     * Decode a PST and return its details.
     *
     * @param pstBase64 Base64-encoded PST
     * @return JSON object with PST details
     */
    virtual util::Result<QJsonObject> DecodePST(const QString& pstBase64) = 0;

    /**
     * Analyze a PST to determine signing status.
     *
     * @param pstBase64 Base64-encoded PST
     * @return Analysis result
     */
    virtual util::Result<PSTAnalysis> AnalyzePST(const QString& pstBase64) = 0;

    /**
     * Sign a PST with wallet keys.
     *
     * @param pstBase64 Base64-encoded PST to sign
     * @return Base64-encoded signed PST
     */
    virtual util::Result<QString> SignPST(const QString& pstBase64) = 0;

    /**
     * Combine multiple PSTs for the same transaction.
     *
     * @param psts Array of Base64-encoded PSTs
     * @return Base64-encoded combined PST
     */
    virtual util::Result<QString> CombinePSTs(const QStringList& psts) = 0;

    /**
     * Finalize a PST (prepare scriptSigs).
     *
     * @param pstBase64 Base64-encoded PST to finalize
     * @return Base64-encoded finalized PST
     */
    virtual util::Result<QString> FinalizePST(const QString& pstBase64) = 0;

    /**
     * Extract the final transaction from a complete PST.
     *
     * @param pstBase64 Base64-encoded finalized PST
     * @return Hex-encoded signed transaction
     */
    virtual util::Result<QString> ExtractPSTTransaction(const QString& pstBase64) = 0;

    /**
     * Process a PST: sign, finalize, and broadcast.
     *
     * @param pstBase64 Base64-encoded PST
     * @return Transaction ID if broadcast successful
     */
    virtual util::Result<QString> ProcessAndSendPST(const QString& pstBase64) = 0;

    // =========================================================================
    // Lightning Network Operations
    // =========================================================================

    /**
     * Lightning node information.
     */
    struct LightningInfo {
        QString nodeId;
        QString alias;
        int numPeers{0};
        int numActiveChannels{0};
        int numPendingChannels{0};
        int numInactiveChannels{0};
        int64_t totalCapacity{0};
        int64_t localBalance{0};
        int64_t remoteBalance{0};
        bool syncedToChain{false};
        int chainHeight{0};
    };

    /**
     * Lightning peer information.
     */
    struct LightningPeer {
        QString nodeId;
        QString address;
        int64_t bytesSent{0};
        int64_t bytesRecv{0};
        int64_t satsSent{0};
        int64_t satsRecv{0};
        bool inbound{false};
        int numChannels{0};
    };

    /**
     * Lightning channel information.
     */
    struct LightningChannel {
        QString channelId;
        QString remoteNodeId;
        QString fundingTxId;
        int64_t capacity{0};
        int64_t localBalance{0};
        int64_t remoteBalance{0};
        int64_t unsettledBalance{0};
        int64_t totalSatsSent{0};
        int64_t totalSatsReceived{0};
        int numUpdates{0};
        QString state;  // PENDING_OPEN, OPEN, PENDING_CLOSE, etc.
        bool isActive{false};
        bool isPrivate{false};
        bool initiator{false};
    };

    /**
     * Lightning invoice information.
     */
    struct LightningInvoice {
        QString paymentRequest;
        QString paymentHash;
        QString preimage;
        int64_t amount{0};
        int64_t amountPaid{0};
        QString description;
        int64_t creationTime{0};
        int64_t expiryTime{0};
        int64_t settleTime{0};
        QString state;  // OPEN, SETTLED, CANCELLED, ACCEPTED
        bool isKeysend{false};
    };

    /**
     * Lightning payment information.
     */
    struct LightningPayment {
        QString paymentHash;
        QString preimage;
        int64_t amount{0};
        int64_t fee{0};
        QString status;  // PENDING, SUCCEEDED, FAILED
        QString failureReason;
        int64_t creationTime{0};
        int64_t completionTime{0};
        QString destination;
        QString paymentRequest;
    };

    /**
     * Check if Lightning is available.
     */
    virtual bool HasLightning() const = 0;

    /**
     * Get Lightning node information.
     */
    virtual util::Result<LightningInfo> GetLightningInfo() = 0;

    /**
     * Connect to a Lightning peer.
     *
     * @param nodeId The peer's node public key (hex)
     * @param address The peer's network address (host:port)
     * @return Success or error
     */
    virtual util::Result<void> ConnectLightningPeer(const QString& nodeId, const QString& address) = 0;

    /**
     * Disconnect from a Lightning peer.
     *
     * @param nodeId The peer's node public key
     */
    virtual util::Result<void> DisconnectLightningPeer(const QString& nodeId) = 0;

    /**
     * List connected Lightning peers.
     */
    virtual util::Result<std::vector<LightningPeer>> ListLightningPeers() = 0;

    /**
     * Open a Lightning channel.
     *
     * @param nodeId Remote node public key
     * @param localFunding Local funding amount in base units
     * @param pushAmount Amount to push to remote (optional)
     * @param isPrivate Create private channel
     * @return Channel ID on success
     */
    virtual util::Result<QString> OpenLightningChannel(const QString& nodeId,
                                                        int64_t localFunding,
                                                        int64_t pushAmount = 0,
                                                        bool isPrivate = false) = 0;

    /**
     * Close a Lightning channel.
     *
     * @param channelId Channel to close
     * @param force Force close (unilateral)
     * @return Closing transaction ID
     */
    virtual util::Result<QString> CloseLightningChannel(const QString& channelId, bool force = false) = 0;

    /**
     * List Lightning channels.
     *
     * @param activeOnly Only return active channels
     */
    virtual util::Result<std::vector<LightningChannel>> ListLightningChannels(bool activeOnly = false) = 0;

    /**
     * Create a Lightning invoice.
     *
     * @param amount Amount in base units (0 for "any amount")
     * @param description Invoice description
     * @param expirySecs Expiry time in seconds (default 3600)
     * @return The invoice (BOLT 11 encoded) and payment hash
     */
    virtual util::Result<std::pair<QString, QString>> CreateLightningInvoice(
        int64_t amount,
        const QString& description,
        int expirySecs = 3600) = 0;

    /**
     * Decode a Lightning invoice.
     *
     * @param paymentRequest BOLT 11 invoice string
     * @return Decoded invoice details
     */
    virtual util::Result<LightningInvoice> DecodeLightningInvoice(const QString& paymentRequest) = 0;

    /**
     * Pay a Lightning invoice.
     *
     * @param paymentRequest BOLT 11 invoice string
     * @param amount Optional amount override for "any amount" invoices
     * @return Payment result
     */
    virtual util::Result<LightningPayment> PayLightningInvoice(const QString& paymentRequest,
                                                                std::optional<int64_t> amount = std::nullopt) = 0;

    /**
     * Send a keysend payment (no invoice required).
     *
     * @param nodeId Destination node public key
     * @param amount Amount in base units
     * @return Payment result
     */
    virtual util::Result<LightningPayment> SendLightningKeysend(const QString& nodeId, int64_t amount) = 0;

    /**
     * List Lightning invoices.
     *
     * @param pendingOnly Only show unpaid invoices
     */
    virtual util::Result<std::vector<LightningInvoice>> ListLightningInvoices(bool pendingOnly = false) = 0;

    /**
     * List Lightning payments.
     */
    virtual util::Result<std::vector<LightningPayment>> ListLightningPayments() = 0;

    /**
     * Get Lightning channel balance totals.
     *
     * @return Pair of (local_balance, remote_balance)
     */
    virtual util::Result<std::pair<int64_t, int64_t>> GetLightningBalance() = 0;

    // =========================================================================
    // Payment Codes (IIP-47)
    // =========================================================================

    /**
     * Payment code result.
     */
    struct PaymentCodeResult {
        std::string paymentCode;
        std::string notificationAddress;
        std::string identifier;
    };

    /**
     * Decoded payment code info.
     */
    struct DecodedPaymentCode {
        bool valid{false};
        int version{0};
        int features{0};
        std::string notificationAddress;
        std::string identifier;
    };

    /**
     * Payment code notification.
     */
    struct PaymentCodeNotification {
        std::string identifier;
        int64_t timestamp{0};
        uint64_t lastIndex{0};
        std::string nextAddress;
    };

    /**
     * Get the wallet's payment code.
     *
     * @return Payment code info or error
     */
    virtual util::Result<PaymentCodeResult> GetPaymentCode() = 0;

    /**
     * Create a new payment code.
     *
     * @return Created payment code info or error
     */
    virtual util::Result<PaymentCodeResult> CreatePaymentCode() = 0;

    /**
     * Decode a payment code string.
     *
     * @param paymentCode Payment code to decode
     * @return Decoded info or error
     */
    virtual util::Result<DecodedPaymentCode> DecodePaymentCode(const std::string& paymentCode) = 0;

    /**
     * List all payment code notifications.
     *
     * @return List of notifications or error
     */
    virtual util::Result<std::vector<PaymentCodeNotification>> ListPaymentCodeNotifications() = 0;

    /**
     * Send a payment code notification transaction.
     *
     * Creates and broadcasts a notification transaction to establish
     * a payment channel with the recipient.
     *
     * @param recipientCode The recipient's payment code
     * @param label Optional label for the contact
     * @return Transaction ID on success, or error
     */
    virtual util::Result<QString> SendPaymentCodeNotification(const QString& recipientCode,
                                                               const QString& label = QString()) = 0;

    // =========================================================================
    // Utility
    // =========================================================================

    /**
     * Execute arbitrary RPC command.
     */
    virtual util::Result<QJsonValue> ExecuteRpc(const QString& method,
                                                 const QJsonArray& params = QJsonArray()) = 0;

Q_SIGNALS:
    /**
     * Emitted when connection state changes.
     */
    void connectionStateChanged(bool connected);

    /**
     * Emitted when a new block is received.
     */
    void blockConnected(int height, const QString& hash);

    /**
     * Emitted when sync progress updates.
     */
    void syncProgressChanged(double progress, int currentHeight, int totalHeight);

    /**
     * Emitted when IBD (Initial Block Download) state changes.
     *
     * @param inIBD true if node is syncing, false when caught up
     */
    void ibdStateChanged(bool inIBD);

    /**
     * Emitted when wallet balance changes.
     */
    void balanceChanged(const WalletBalance& balance);

    /**
     * Emitted when new transaction is received.
     */
    void transactionReceived(const WalletTransaction& tx);

    /**
     * Emitted when peer list changes.
     */
    void peersChanged(int count);

    /**
     * Emitted when mining status changes.
     */
    void miningStatusChanged(bool mining, double hashRate, int blocksFound);

    /**
     * Emitted for log messages.
     */
    void logMessage(int level, const QString& message);

    /**
     * Emitted when a new wallet is created with its mnemonic seed phrase.
     * This should be displayed to the user immediately and they should be
     * prompted to write it down.
     */
    void walletCreated(const QString& mnemonic);

    /**
     * Emitted when Lightning channel state changes.
     */
    void lightningChannelChanged(const QString& channelId, const QString& state);

    /**
     * Emitted when a Lightning payment is received.
     */
    void lightningPaymentReceived(const QString& paymentHash, int64_t amount);

    /**
     * Emitted when a Lightning payment is sent.
     */
    void lightningPaymentSent(const QString& paymentHash, int64_t amount, int64_t fee);

    /**
     * Emitted when Lightning peer connects/disconnects.
     */
    void lightningPeerChanged(const QString& nodeId, bool connected);
};

} // namespace gui

#endif // INTCOIN_QT_NODEINTERFACE_H
