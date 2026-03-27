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
