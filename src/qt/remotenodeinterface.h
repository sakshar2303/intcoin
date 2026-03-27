// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_REMOTENODEINTERFACE_H
#define INTCOIN_QT_REMOTENODEINTERFACE_H

#include <qt/nodeinterface.h>
#include <qt/rpcclient.h>
#include <wallet/walletmanager.h>

#include <QObject>
#include <QTimer>

namespace gui {

/**
 * Remote node interface connecting via JSON-RPC.
 *
 * This interface allows the Qt wallet to connect to an external
 * intcoind instance rather than running an embedded node.
 */
class RemoteNodeInterface : public QObject, public INodeInterface {
    Q_OBJECT

public:
    RemoteNodeInterface(const std::string& host, uint16_t port,
                        const std::string& user, const std::string& password,
                        QObject* parent = nullptr);
    ~RemoteNodeInterface() override;

    /**
     * Connect to the remote node.
     */
    void Connect();

    /**
     * Disconnect from the remote node.
     */
    void Disconnect();

    /**
     * Get the RPC client.
     */
    RpcClient* GetRpcClient() { return m_rpcClient; }

    // === Connection Management ===
    ConnectionState GetConnectionState() const override;
    std::string GetConnectionError() const override;
    bool IsLocal() const override { return false; }

    // === Blockchain Information ===
    BlockchainInfo GetBlockchainInfo() override;
    int32_t GetBlockCount() override;
    uint256 GetBestBlockHash() override;
    uint256 GetBlockHash(int32_t height) override;
    bool GetBlock(const uint256& hash, CBlock& block) override;
    bool GetBlockByHeight(int32_t height, CBlock& block) override;
    blocksync::SyncProgress GetSyncProgress() override;

    // === Network Information ===
    NetworkInfo GetNetworkInfo() override;
    std::vector<PeerInfo> GetPeerInfo() override;
    bool DisconnectPeer(int64_t peerId) override;
    bool BanPeer(const std::string& address, int64_t banTimeSeconds) override;
    bool UnbanPeer(const std::string& address) override;
    std::vector<std::pair<std::string, int64_t>> GetBannedPeers() override;

    // === Mempool ===
    MempoolInfo GetMempoolInfo() override;
    std::vector<uint256> GetRawMempool() override;

    // === Mining ===
    MiningInfo GetMiningInfo() override;
    bool StartMining(int threads, const std::string& address) override;
    bool StopMining() override;

    // === Wallet ===
    bool HasWallet() override;
    WalletBalance GetWalletBalance() override;
    wallet::WalletState GetWalletState() override;
    bool EncryptWallet(const std::string& passphrase) override;
    bool UnlockWallet(const std::string& passphrase, int64_t timeoutSeconds = 0) override;
    bool LockWallet() override;
    bool ChangePassphrase(const std::string& oldPass, const std::string& newPass) override;
    std::string GetNewAddress(const std::string& label = "") override;
    std::vector<wallet::AddressInfo> ListAddresses() override;
    std::vector<wallet::WalletTransaction> ListTransactions(int count = 10, int skip = 0) override;
    std::string SendToAddress(const std::string& address, int64_t amount,
                               const std::string& comment = "") override;
    std::string SignMessage(const std::string& address, const std::string& message) override;
    bool VerifyMessage(const std::string& address, const std::string& signature,
                        const std::string& message) override;
    int64_t RescanBlockchain(int32_t startHeight = 0, int32_t stopHeight = -1) override;
    bool BackupWallet(const std::string& destination) override;
    std::string GetRawTransactionHex(const uint256& txid) override;
    wallet::WalletManager* GetWalletManager() override { return nullptr; }

    // === Lightning Network ===
    bool IsLightningEnabled() override;
    LightningInfo GetLightningInfo() override;
    std::vector<LightningPeer> GetLightningPeers() override;
    bool ConnectLightningPeer(const std::string& nodeId, const std::string& address) override;
    bool DisconnectLightningPeer(const std::string& nodeId) override;
    std::vector<LightningChannel> GetLightningChannels() override;
    std::vector<LightningChannel> GetPendingLightningChannels() override;
    std::string OpenLightningChannel(const std::string& nodeId, int64_t amount,
                                      int64_t pushAmount = 0, bool isPrivate = false) override;
    std::string CloseLightningChannel(const std::string& channelId, bool force = false) override;
    LightningInvoice CreateLightningInvoice(int64_t amount, const std::string& description,
                                             uint32_t expirySecs = 3600) override;
    std::optional<LightningInvoice> DecodeLightningInvoice(const std::string& paymentRequest) override;
    LightningPayment PayLightningInvoice(const std::string& paymentRequest,
                                          int64_t amount = 0, uint32_t timeoutSecs = 60) override;
    LightningPayment SendKeysend(const std::string& destination, int64_t amount,
                                  uint32_t timeoutSecs = 60) override;
    std::vector<LightningInvoice> GetLightningInvoices(bool pendingOnly = false) override;
    std::vector<LightningPayment> GetLightningPayments(bool includeIncomplete = false) override;
    bool CancelLightningInvoice(const std::string& paymentHash) override;

    // === RPC ===
    std::string ExecuteRpc(const std::string& method,
                            const std::vector<std::string>& params = {}) override;

    // === Callbacks ===
    void SetBlockCallback(BlockCallback callback) override;
    void SetTxCallback(TxCallback callback) override;
    void SetConnectionCallback(ConnectionCallback callback) override;

Q_SIGNALS:
    void connectionStateChanged(ConnectionState state);
    void connectionError(const QString& error);
    void connected();
    void disconnected();

private Q_SLOTS:
    void onRpcConnectionStateChanged(RpcConnectionState state);
    void onRpcConnectionError(const QString& error);
    void onPollTimer();

private:
    void startPolling();
    void stopPolling();

    RpcClient* m_rpcClient{nullptr};
    QTimer* m_pollTimer{nullptr};

    std::string m_host;
    uint16_t m_port;
    std::string m_user;
    std::string m_password;

    ConnectionState m_state{ConnectionState::DISCONNECTED};
    std::string m_lastError;

    // Cached data
    bool m_hasWallet{false};
    wallet::WalletState m_walletState{wallet::WalletState::UNINITIALIZED};

    BlockCallback m_blockCallback;
    TxCallback m_txCallback;
    ConnectionCallback m_connectionCallback;

    int32_t m_lastBlockHeight{-1};
};

} // namespace gui

#endif // INTCOIN_QT_REMOTENODEINTERFACE_H
