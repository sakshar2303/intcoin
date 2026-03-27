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
