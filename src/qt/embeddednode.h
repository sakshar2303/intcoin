// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_EMBEDDEDNODE_H
#define INTCOIN_QT_EMBEDDEDNODE_H

#include <qt/nodeinterface.h>

#include <QPointer>
#include <QThread>
#include <QTimer>

#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

// Forward declarations
namespace node {
class Node;
struct NodeConfig;
}

namespace net {
enum class ChainType;
}

namespace wallet {
class WalletManager;
}

namespace rpc {
struct WalletContext;
}

namespace gui {

/**
 * Embedded node configuration.
 */
struct EmbeddedNodeConfig {
    NetworkType network{NetworkType::MAINNET};
    QString dataDir;
    uint16_t port{2210};
    uint16_t rpcPort{2211};
    bool listen{true};
    bool upnp{true};
    int maxConnections{125};
    int dbCache{450};  // MB
    bool prune{false};
    int64_t pruneTarget{0};  // bytes
    bool walletEnabled{true};
    QString walletFile;

    // Proxy settings (for Tor)
    QString proxy;            // SOCKS5 proxy (e.g., "127.0.0.1:9050")
    QString onionProxy;       // Separate proxy for .onion addresses
    bool useTor{false};       // Auto-detect and use Tor if available
    bool randomizeCredentials{true}; // Use random user/pass per connection (Tor stream isolation)
};

/**
 * Node interface implementation using an embedded full node.
 *
 * Runs a complete INTcoin node within the Qt application, providing
 * full node capabilities including P2P networking, blockchain validation,
 * wallet, and mining.
 *
 * Thread Safety:
 *   The embedded node runs in a separate thread. All public methods are
 *   thread-safe and can be called from the Qt GUI thread.
 */
class EmbeddedNode : public INodeInterface {
    Q_OBJECT

public:
    explicit EmbeddedNode(QObject* parent = nullptr);
    ~EmbeddedNode() override;

    // =========================================================================
    // Initialization
    // =========================================================================

    /**
     * Initialize and start the embedded node.
     *
     * This is a non-blocking call. The node starts in a background thread
     * and emits connectionStateChanged(true) when ready.
     *
     * @param config Node configuration
     * @return true if initialization started successfully
     */
    bool Start(const EmbeddedNodeConfig& config);

    /**
     * Check if initialization is complete.
     */
    bool IsInitialized() const { return m_initialized.load(); }

    /**
     * Get initialization progress (0.0 to 1.0).
     */
    double GetInitProgress() const;

    /**
     * Get the current configuration.
     */
    const EmbeddedNodeConfig& GetConfig() const { return m_config; }

    // =========================================================================
    // INodeInterface Implementation
    // =========================================================================

    NodeMode GetMode() const override { return NodeMode::EMBEDDED; }
    bool IsConnected() const override { return m_initialized.load(); }
    NetworkType GetNetwork() const override { return m_config.network; }
    QString GetStatusString() const override;
    bool IsInIBD() const override;
    void Shutdown() override;

    // Blockchain
    util::Result<BlockchainInfo> GetBlockchainInfo() override;
    util::Result<QString> GetBestBlockHash() override;
    util::Result<int> GetBlockCount() override;
    util::Result<QString> GetBlockHash(int height) override;
    util::Result<QJsonObject> GetBlock(const QString& hash, int verbosity = 1) override;
    util::Result<QJsonObject> GetBlockHeader(const QString& hash) override;

    // Network
    util::Result<NetworkInfo> GetNetworkInfo() override;
    util::Result<std::vector<PeerInfo>> GetPeerInfo() override;
    util::Result<int> GetConnectionCount() override;
    util::Result<void> AddNode(const QString& address) override;
    util::Result<void> DisconnectNode(const QString& address) override;
    util::Result<void> SetBan(const QString& subnet, bool add, int banTime = 86400) override;
    std::vector<BanInfo> GetBanList() override;

    // Mempool
    util::Result<MempoolInfo> GetMempoolInfo() override;
    util::Result<QStringList> GetRawMempool() override;
    util::Result<int64_t> EstimateSmartFee(int confTarget = 6, bool conservative = true) override;

    // Wallet
    bool HasWallet() const override;
    util::Result<WalletBalance> GetBalance() override;
    util::Result<QString> GetNewAddress(const QString& label = "") override;
    util::Result<QJsonArray> ListAddresses() override;
    bool SetAddressLabel(const QString& address, const QString& label) override;
    util::Result<std::vector<UnspentOutput>> ListUnspent(int minConf = 1, int maxConf = 9999999) override;
    util::Result<std::vector<WalletTransaction>> ListTransactions(int count = 10, int skip = 0) override;
    util::Result<QString> SendToAddress(const QString& address, int64_t amount,
                                         const QString& comment = "") override;
    util::Result<QString> SignMessage(const QString& address, const QString& message) override;
    util::Result<bool> VerifyMessage(const QString& address, const QString& signature,
                                      const QString& message) override;
    util::Result<bool> AbandonTransaction(const QString& txid) override;
    util::Result<std::vector<ExportedKeyInfo>> DumpPrivateKeys() override;
    util::Result<QString> ExportLabels() override;

    // Mining
    util::Result<MiningInfo> GetMiningInfo() override;
    util::Result<double> GetNetworkHashPS(int nblocks = 120) override;
    util::Result<BlockTemplate> GetBlockTemplate() override;
    util::Result<void> SubmitBlock(const QString& hexData) override;
    util::Result<void> StartMining(const QString& address, int threads) override;
    util::Result<void> StopMining() override;

    // Raw transactions
    util::Result<QJsonObject> GetRawTransaction(const QString& txid, bool verbose = true) override;
    util::Result<QJsonObject> DecodeRawTransaction(const QString& hexTx) override;
    util::Result<QString> SendRawTransaction(const QString& hexTx) override;

    // PST (Partially Signed Transaction)
    util::Result<QString> CreateFundedPST(const QJsonArray& outputs, int64_t feeRate = 10000) override;
    util::Result<QJsonObject> DecodePST(const QString& pstBase64) override;
    util::Result<PSTAnalysis> AnalyzePST(const QString& pstBase64) override;
    util::Result<QString> SignPST(const QString& pstBase64) override;
    util::Result<QString> CombinePSTs(const QStringList& psts) override;
    util::Result<QString> FinalizePST(const QString& pstBase64) override;
    util::Result<QString> ExtractPSTTransaction(const QString& pstBase64) override;
    util::Result<QString> ProcessAndSendPST(const QString& pstBase64) override;

    // Payment Codes (IIP-47)
    util::Result<PaymentCodeResult> GetPaymentCode() override;
    util::Result<PaymentCodeResult> CreatePaymentCode() override;
    util::Result<DecodedPaymentCode> DecodePaymentCode(const std::string& paymentCode) override;
    util::Result<std::vector<PaymentCodeNotification>> ListPaymentCodeNotifications() override;
    util::Result<QString> SendPaymentCodeNotification(const QString& recipientCode,
                                                       const QString& label = QString()) override;

    // Lightning Network
    bool HasLightning() const override;
    util::Result<LightningInfo> GetLightningInfo() override;
    util::Result<void> ConnectLightningPeer(const QString& nodeId, const QString& address) override;
    util::Result<void> DisconnectLightningPeer(const QString& nodeId) override;
    util::Result<std::vector<LightningPeer>> ListLightningPeers() override;
    util::Result<QString> OpenLightningChannel(const QString& nodeId,
                                                int64_t localFunding,
                                                int64_t pushAmount = 0,
                                                bool isPrivate = false) override;
    util::Result<QString> CloseLightningChannel(const QString& channelId, bool force = false) override;
    util::Result<std::vector<LightningChannel>> ListLightningChannels(bool activeOnly = false) override;
    util::Result<std::pair<QString, QString>> CreateLightningInvoice(
        int64_t amount,
        const QString& description,
        int expirySecs = 3600) override;
    util::Result<LightningInvoice> DecodeLightningInvoice(const QString& paymentRequest) override;
    util::Result<LightningPayment> PayLightningInvoice(const QString& paymentRequest,
                                                        std::optional<int64_t> amount = std::nullopt) override;
    util::Result<LightningPayment> SendLightningKeysend(const QString& nodeId, int64_t amount) override;
    util::Result<std::vector<LightningInvoice>> ListLightningInvoices(bool pendingOnly = false) override;
    util::Result<std::vector<LightningPayment>> ListLightningPayments() override;
    util::Result<std::pair<int64_t, int64_t>> GetLightningBalance() override;

    // Address validation
    bool ValidateAddress(const std::string& address) override;

    // Wallet management
    std::vector<std::string> listWallets() override;
    std::vector<std::string> listWalletDir() override;
    bool createWallet(const std::string& name, const std::string& passphrase,
                      const CreateWalletOptions& options, std::string& error) override;
    bool loadWallet(const std::string& name, std::string& error) override;
    bool unloadWallet(const std::string& name, std::string& error) override;
    bool backupWallet(const std::string& destination) override;

    // Wallet encryption
    bool EncryptWallet(const std::string& passphrase) override;
    bool LockWallet() override;
    bool UnlockWallet(const std::string& passphrase, int timeout = 0) override;
    bool ChangePassphrase(const std::string& oldPassphrase,
                           const std::string& newPassphrase) override;
    bool IsWalletEncrypted() const override;
    bool IsWalletLocked() const override;

    // Utility
    util::Result<QJsonValue> ExecuteRpc(const QString& method,
                                         const QJsonArray& params = QJsonArray()) override;

Q_SIGNALS:
    /**
     * Emitted during initialization with progress updates.
     */
    void initProgress(double progress, const QString& message);

    /**
     * Emitted if initialization fails.
     */
    void initFailed(const QString& error);

private Q_SLOTS:
    void OnUpdateTimer();

private:
    /**
     * Node thread entry point.
     */
    void NodeThread();

    /**
     * Initialize the node (called from node thread).
     */
    bool InitializeNode();

    /**
     * Poll for state changes.
     */
    void PollUpdates();

    /**
     * Convert network type to chain type.
     */
    static net::ChainType ToChainType(NetworkType network);

    EmbeddedNodeConfig m_config;
    std::unique_ptr<node::Node> m_node;

    // Multi-wallet support
    std::map<std::string, std::unique_ptr<wallet::WalletManager>> m_wallets;
    wallet::WalletManager* m_wallet{nullptr};  // Active wallet (points into m_wallets)
    std::string m_activeWalletName;
    std::unique_ptr<rpc::WalletContext> m_walletContext;
    mutable std::mutex m_walletMutex;  // Protects m_wallet and m_wallets access

    std::thread m_nodeThread;
    std::atomic<bool> m_initialized{false};
    std::atomic<bool> m_shutdownRequested{false};
    std::atomic<double> m_initProgress{0.0};

    QTimer* m_updateTimer{nullptr};

    // Cached state for change detection
    int m_lastBlockHeight{-1};
    QString m_lastBlockHash;
    int64_t m_lastBalance{-1};
    int m_lastPeerCount{-1};
    bool m_lastInIBD{true};

    // Mining state
    std::atomic<bool> m_mining{false};
    std::atomic<double> m_hashRate{0.0};
    std::atomic<int> m_blocksFound{0};
    QString m_miningAddress;
    int m_miningThreads{0};
};

} // namespace gui

#endif // INTCOIN_QT_EMBEDDEDNODE_H
