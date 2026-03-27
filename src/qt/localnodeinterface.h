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
