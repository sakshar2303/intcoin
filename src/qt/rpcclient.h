// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_RPCCLIENT_H
#define INTCOIN_QT_RPCCLIENT_H

#include <qt/nodeinterface.h>
#include <qt/nodedetector.h>

#include <QNetworkAccessManager>
#include <QTimer>

#include <chrono>
#include <memory>
#include <optional>

namespace gui {

/**
 * RPC client configuration.
 */
struct RpcClientConfig {
    QString host{"127.0.0.1"};
    uint16_t port{2211};
    QString user;
    QString password;
    NetworkType network{NetworkType::MAINNET};
    std::chrono::milliseconds timeout{30000};
    std::chrono::milliseconds pollInterval{1000};
    bool useSsl{false};
};

/**
 * Node interface implementation using JSON-RPC.
 *
 * Connects to an external intcoind instance via its RPC interface.
 * Periodically polls for updates (new blocks, balance changes, etc.)
 */
class RpcClient : public INodeInterface {
    Q_OBJECT

public:
    explicit RpcClient(QObject* parent = nullptr);
    ~RpcClient() override;

    // =========================================================================
    // Connection Management
    // =========================================================================

    /**
     * Connect to a node using the given configuration.
     */
    bool Connect(const RpcClientConfig& config);

    /**
     * Connect to a detected node.
     */
    bool Connect(const DetectedNode& node);

    /**
     * Disconnect from the node.
     */
    void Disconnect();

    /**
     * Get the current configuration.
     */
    const RpcClientConfig& GetConfig() const { return m_config; }

    // =========================================================================
    // INodeInterface Implementation
    // =========================================================================

    NodeMode GetMode() const override { return NodeMode::RPC_CLIENT; }
    bool IsConnected() const override { return m_connected; }
    NetworkType GetNetwork() const override { return m_config.network; }
    QString GetStatusString() const override;
    bool IsInIBD() const override { return m_inIBD; }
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
    bool HasWallet() const override { return m_hasWallet; }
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
                      const CreateWalletOptions& options,
                      std::string& mnemonic, std::string& error) override;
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

private Q_SLOTS:
    void OnPollTimer();

private:
    /**
     * Execute an RPC call synchronously.
     */
    util::Result<QJsonValue> DoRpcCall(const QString& method, const QJsonArray& params);

    /**
     * Check connection and update state.
     */
    bool CheckConnection();

    /**
     * Poll for updates (blocks, balance, peers).
     */
    void PollUpdates();

    /**
     * Parse blockchain info from JSON.
     */
    BlockchainInfo ParseBlockchainInfo(const QJsonObject& json);

    /**
     * Parse network info from JSON.
     */
    NetworkInfo ParseNetworkInfo(const QJsonObject& json);

    /**
     * Parse peer info from JSON.
     */
    PeerInfo ParsePeerInfo(const QJsonObject& json);

    /**
     * Parse wallet transaction from JSON.
     */
    WalletTransaction ParseWalletTransaction(const QJsonObject& json);

    RpcClientConfig m_config;
    std::unique_ptr<QNetworkAccessManager> m_networkManager;
    QTimer* m_pollTimer{nullptr};

    bool m_connected{false};
    bool m_hasWallet{false};
    bool m_inIBD{true};  // Assume IBD until proven otherwise

    // Cached state for change detection
    int m_lastBlockHeight{-1};
    QString m_lastBlockHash;
    int64_t m_lastBalance{-1};
    int m_lastPeerCount{-1};
};

} // namespace gui

#endif // INTCOIN_QT_RPCCLIENT_H
