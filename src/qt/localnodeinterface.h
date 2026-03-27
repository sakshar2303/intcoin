// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_LOCALNODEINTERFACE_H
#define INTCOIN_QT_LOCALNODEINTERFACE_H

#include <qt/nodeinterface.h>

namespace node {
class Node;
}

namespace gui {

/**
 * Local node interface wrapping an embedded node::Node.
 *
 * This interface provides direct access to the embedded node
 * for the Qt wallet running in standalone mode.
 */
class LocalNodeInterface : public INodeInterface {
public:
    explicit LocalNodeInterface(node::Node* node);
    ~LocalNodeInterface() override;

    // === Connection Management ===
    ConnectionState GetConnectionState() const override;
    std::string GetConnectionError() const override;
    bool IsLocal() const override { return true; }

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
    wallet::WalletManager* GetWalletManager() override;

    // === RPC ===
    std::string ExecuteRpc(const std::string& method,
                            const std::vector<std::string>& params = {}) override;

    // === Callbacks ===
    void SetBlockCallback(BlockCallback callback) override;
    void SetTxCallback(TxCallback callback) override;
    void SetConnectionCallback(ConnectionCallback callback) override;

    /**
     * Get the underlying node pointer (for legacy code).
     */
    node::Node* GetNode() const { return m_node; }

private:
    node::Node* m_node;
    BlockCallback m_blockCallback;
    TxCallback m_txCallback;
    ConnectionCallback m_connectionCallback;
};

} // namespace gui

#endif // INTCOIN_QT_LOCALNODEINTERFACE_H
