// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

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
#include <string>
#include <vector>

namespace gui {

/**
 * Node connection mode.
 */
enum class NodeMode {
    DISCONNECTED,   // Not connected to any node
    RPC_CLIENT,     // Connected to external node via RPC
    EMBEDDED        // Running embedded full node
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
    int id{0};
    QString addr;
    QString addrLocal;
    QString network;
    int version{0};
    QString subver;
    bool inbound{false};
    int64_t connTime{0};
    int64_t lastSend{0};
    int64_t lastRecv{0};
    int64_t bytesSent{0};
    int64_t bytesRecv{0};
    double pingTime{0.0};
    int startingHeight{0};
    int banScore{0};
    bool bip152HbMode{false};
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
    QString txid;
    int vout{0};
    QString address;
    QString label;
    int64_t amount{0};
    int confirmations{0};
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
 * Abstract interface for node operations.
 *
 * Provides a unified API for both RPC client mode and embedded node mode.
 * The GUI code uses this interface without knowing the underlying implementation.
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
     * Get new address.
     */
    virtual util::Result<QString> GetNewAddress(const QString& label = "") = 0;

    /**
     * List addresses.
     */
    virtual util::Result<QJsonArray> ListAddresses() = 0;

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
     * Start mining (embedded mode only).
     */
    virtual util::Result<void> StartMining(const QString& address, int threads) = 0;

    /**
     * Stop mining (embedded mode only).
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
};

} // namespace gui

#endif // INTCOIN_QT_NODEINTERFACE_H
