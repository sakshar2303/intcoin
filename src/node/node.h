// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_NODE_NODE_H
#define INTCOIN_NODE_NODE_H

#include <consensus/fork.h>
#include <consensus/params.h>
#include <explorer/explorer.h>
#include <lightning/node.h>
#include <metrics/metrics.h>
#include <mempool/mempool.h>
#include <policy/fees.h>
#include <net/addrdb.h>
#include <net/addrman.h>
#include <net/banman.h>
#include <net/connman.h>
#include <net/params.h>
#include <node/netprocessing.h>
#include <rest.h>
#include <rpc/httpserver.h>
#include <rpc/mining.h>
#include <rpc/server.h>
#include <rpc/wallet.h>
#include <storage/chainstate.h>
#include <sync/syncman.h>
#include <wallet/walletmanager.h>

#ifdef USE_ZMQ
#include <zmq/zmqnotificationinterface.h>
#endif

#include <atomic>
#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <set>
#include <shared_mutex>
#include <string>
#include <thread>
#include <vector>

namespace node {

/**
 * Node initialization state.
 */
enum class NodeState {
    UNINITIALIZED,
    INITIALIZING,
    RUNNING,
    SHUTTING_DOWN,
    SHUTDOWN,
};

/**
 * Node configuration.
 */
struct NodeConfig {
    // Data directory
    std::filesystem::path datadir;

    // Network
    net::ChainType network{net::ChainType::MAINNET};
    std::string bindAddress{"0.0.0.0"};
    uint16_t port{2210};
    int maxConnections{125};
    int maxOutbound{8};
    std::vector<std::string> externalIP;  // External IPs for self-connection detection (NAT)

    // Mempool
    size_t maxMempoolSize{300'000'000};  // 300 MB
    CAmount minRelayTxFee{MIN_RELAY_FEE_PER_KB};

    // Mining
    bool enableMining{false};
    int miningThreads{0};
    std::string minerAddress;

    // RPC
    bool enableRpc{true};
    std::string rpcBindAddress{"127.0.0.1"};
    uint16_t rpcPort{2211};
    std::string rpcUser;
    std::string rpcPassword;

    // Proxy (for Tor/I2P/SOCKS5)
    std::string proxy;             // SOCKS5 proxy (e.g., "127.0.0.1:9050")
    std::string onionProxy;        // Separate proxy for .onion addresses
    bool randomizeCredentials{true}; // Use random user/pass per connection (Tor stream isolation)

    // Debug
    bool debug{false};
    std::string debugCategories;

    // Block Explorer
    bool enableExplorer{false};
    std::string explorerBindAddress{"127.0.0.1"};
    uint16_t explorerPort{2280};

    // REST Interface
    bool enableRest{false};
    std::string restBindAddress{"0.0.0.0"};
    uint16_t restPort{2212};  // Default: RPC port + 1

    // Lightning Network
    bool enableLightning{false};
    std::string lightningAlias;
    uint16_t lightningPort{2216};  // INTcoin-specific to prevent cross-chain contamination
    bool lightningAutopilot{false};

    // Wallet
    bool disableWallet{false};
    std::string walletDir;  // Empty = default (datadir/wallets)

    // Prometheus Metrics
    bool enableMetrics{false};
    std::string metricsBindAddress{"127.0.0.1"};
    uint16_t metricsPort{9090};

    // Signet
    std::string signetChallenge;  // Custom signet challenge script (hex), overrides default
};

/**
 * Node statistics.
 */
struct NodeStats {
    // Chain
    int chainHeight{-1};
    uint256 bestBlockHash;
    int64_t bestBlockTime{0};

    // Network
    size_t connectionCount{0};
    size_t inboundCount{0};
    size_t outboundCount{0};

    // Mempool
    size_t mempoolSize{0};
    size_t mempoolBytes{0};

    // Sync
    bool isSyncing{false};
    double syncProgress{0.0};
};

/**
 * Callback types for node events.
 */
using BlockConnectedCallback = std::function<void(const CBlock& block, int height)>;
using BlockDisconnectedCallback = std::function<void(const CBlock& block, int height)>;
using TransactionAddedCallback = std::function<void(const CTransactionRef& tx)>;

/**
 * Full node - coordinates all node components.
 *
 * This is the main entry point for running a full INTcoin node.
 * It manages:
 * - Chain state and validation
 * - P2P networking
 * - Transaction mempool
 * - Block synchronization
 * - RPC server
 */
class Node {
public:
    Node();
    ~Node();

    // Non-copyable
    Node(const Node&) = delete;
    Node& operator=(const Node&) = delete;

    /**
     * Initialize the node.
     *
     * @param config Node configuration
     * @return true on success
     */
    bool Initialize(const NodeConfig& config);

    /**
     * Start the node (begins networking and processing).
     *
     * @return true on success
     */
    bool Start();

    /**
     * Stop the node.
     */
    void Stop();

    /**
     * Shutdown and cleanup.
     */
    void Shutdown();

    /**
     * Check if node is running.
     */
    bool IsRunning() const { return m_state == NodeState::RUNNING; }

    /**
     * Get current state.
     */
    NodeState GetState() const { return m_state.load(); }

    /**
     * Get node statistics.
     */
    NodeStats GetStats() const;

    /**
     * Get node configuration.
     */
    const NodeConfig& GetConfig() const { return m_config; }

    /**
     * Get detailed sync progress.
     */
    blocksync::SyncProgress GetSyncProgress() const {
        if (m_syncManager) {
            return m_syncManager->GetProgress();
        }
        return blocksync::SyncProgress{};
    }

    /**
     * Get chain state manager.
     */
    storage::ChainStateManager& GetChainState() { return *m_chainState; }
    const storage::ChainStateManager& GetChainState() const { return *m_chainState; }

    /**
     * Get mempool.
     */
    mempool::Mempool& GetMempool() { return *m_mempool; }
    const mempool::Mempool& GetMempool() const { return *m_mempool; }

    /**
     * Get connection manager.
     */
    net::ConnectionManager& GetConnMan() { return *m_connman; }
    const net::ConnectionManager& GetConnMan() const { return *m_connman; }

    /**
     * Get sync manager.
     */
    blocksync::SyncManager& GetSyncManager() { return *m_syncManager; }
    const blocksync::SyncManager& GetSyncManager() const { return *m_syncManager; }

    /**
     * Get Lightning node (may be null if Lightning not enabled).
     */
    lightning::LightningNode* GetLightningNode() { return m_lightningNode.get(); }
    const lightning::LightningNode* GetLightningNode() const { return m_lightningNode.get(); }

    /**
     * Get wallet manager (may be null if wallet disabled).
     */
    wallet::WalletManager* GetWalletManager() { return m_walletManager.get(); }
    const wallet::WalletManager* GetWalletManager() const { return m_walletManager.get(); }

    /**
     * Check if wallet is available.
     */
    bool HasWallet() const { return m_walletManager != nullptr; }

    /**
     * Create a new wallet.
     *
     * Creates the default wallet and returns the recovery mnemonic.
     * The mnemonic is only returned once at creation time.
     *
     * @param mnemonic Output: the 24-word recovery phrase
     * @param error Output: error message if failed
     * @return true on success
     */
    bool CreateWallet(std::string& mnemonic, std::string& error);

    /**
     * Restore wallet from mnemonic seed phrase.
     *
     * @param mnemonic 24-word BIP39 mnemonic
     * @param error Output: error message if failed
     * @return true on success
     */
    bool RestoreWallet(const std::string& mnemonic, std::string& error);

    /**
     * Get consensus parameters.
     */
    const Consensus::Params& GetConsensusParams() const { return m_params; }

    /**
     * Get a block by height.
     *
     * @param height Block height
     * @param block Output: the block data
     * @return true if block was found and loaded
     */
    bool GetBlockByHeight(int height, CBlock& block) const;

    /**
     * Get a block by hash.
     *
     * @param hash Block hash
     * @param block Output: the block data
     * @return true if block was found and loaded
     */
    bool GetBlock(const uint256& hash, CBlock& block) const;

    /**
     * Get block hash at a specific height.
     *
     * @param height Block height
     * @return Block hash, or null hash if height is invalid
     */
    uint256 GetBlockHash(int height) const;

    /**
     * Get network parameters.
     */
    const net::ChainParams& GetNetworkParams() const { return m_netParams; }

    /**
     * Accept a transaction to mempool.
     *
     * @param tx Transaction to accept
     * @param error Error message if failed
     * @return true if accepted
     */
    bool AcceptTransaction(const CTransactionRef& tx, std::string& error);

    /**
     * Accept a transaction to mempool and relay to peers.
     *
     * This is the primary method for wallet-originated transactions.
     *
     * @param tx Transaction to accept and relay
     * @param error Error message if failed
     * @return true if accepted and queued for relay
     */
    bool AcceptAndRelayTransaction(const CTransactionRef& tx, std::string& error);

    /**
     * Relay a transaction to peers.
     *
     * The transaction must already be in the mempool.
     *
     * @param txid Transaction hash to relay
     */
    void RelayTransaction(const uint256& txid);

    /**
     * Resend wallet transactions to the network.
     *
     * Rebroadcasts unconfirmed transactions that originated from the wallet.
     * This helps ensure wallet transactions propagate even if they were
     * initially broadcast to unresponsive peers.
     *
     * Per BIP guidance, this is automatically disabled during Initial Block
     * Download (IBD) to prevent spamming the network with potentially stale
     * transactions from an outdated chain state.
     *
     * @param txs Vector of transactions to rebroadcast
     * @return Number of transactions successfully rebroadcast
     */
    size_t ResendWalletTransactions(const std::vector<CTransactionRef>& txs);

    /**
     * Submit a block to the node.
     *
     * @param block Block to submit
     * @param error Error message if failed
     * @return true if accepted
     */
    bool SubmitBlock(const std::shared_ptr<const CBlock>& block, std::string& error);

    // =========================================================================
    // Reorg Handling
    // =========================================================================

    /**
     * Disconnect a block from the tip of the active chain.
     *
     * This undoes a block's effects on the UTXO set and returns its
     * transactions (except coinbase) to the mempool.
     *
     * @param block The block to disconnect (must be current tip)
     * @param error Error message if failed
     * @return true if disconnected successfully
     */
    bool DisconnectBlock(const CBlock& block, std::string& error);

    /**
     * Reconnect a block during a reorg.
     *
     * This reapplies a block's effects to the UTXO set and removes
     * its transactions from the mempool.
     *
     * @param block The block to reconnect
     * @param pindex The block index
     * @param error Error message if failed
     * @return true if reconnected successfully
     */
    bool ReconnectBlock(const CBlock& block, storage::CBlockIndex* pindex, std::string& error);

    /**
     * Activate the best valid chain.
     *
     * If a better chain is available, this will:
     * 1. Disconnect blocks from current chain back to fork point
     * 2. Connect blocks from fork point to new tip
     * 3. Update mempool accordingly
     * 4. Notify callbacks
     *
     * @param pindexNewTip Optional: the new tip to activate (if nullptr, finds best)
     * @return true if chain was activated (may be no-op if already best)
     */
    bool ActivateBestChain(storage::CBlockIndex* pindexNewTip = nullptr);

    /**
     * Mark a block and all its descendants as invalid.
     *
     * @param hash Hash of block to invalidate
     * @param error Error message if failed
     * @return true if invalidated
     */
    bool InvalidateBlock(const uint256& hash, std::string& error);

    /**
     * Reconsider a previously invalidated block.
     *
     * @param hash Hash of block to reconsider
     * @param error Error message if failed
     * @return true if reconsidered
     */
    bool ReconsiderBlock(const uint256& hash, std::string& error);

    /**
     * Get fork protection manager.
     */
    consensus::ForkProtection& GetForkProtection() { return m_forkProtection; }
    const consensus::ForkProtection& GetForkProtection() const { return m_forkProtection; }

    /**
     * Register block connected callback.
     */
    void RegisterBlockConnected(BlockConnectedCallback cb) {
        m_blockConnectedCallbacks.push_back(std::move(cb));
    }

    /**
     * Register block disconnected callback.
     */
    void RegisterBlockDisconnected(BlockDisconnectedCallback cb) {
        m_blockDisconnectedCallbacks.push_back(std::move(cb));
    }

    /**
     * Register transaction added callback.
     */
    void RegisterTransactionAdded(TransactionAddedCallback cb) {
        m_txAddedCallbacks.push_back(std::move(cb));
    }

    /**
     * Execute an RPC command.
     *
     * @param method RPC method name
     * @param params Parameters as strings
     * @return JSON result string
     * @throws std::runtime_error on error
     */
    std::string ExecuteRPC(const std::string& method, const std::vector<std::string>& params = {});

private:
    // Initialization helpers
    bool InitChainState();
    bool InitMempool();
    bool InitNetwork();
    bool InitSync();
    bool InitForkProtection();
    bool InitRPC();
    bool InitWallet();
    void ShutdownWallet();
    bool InitInstitutional();
    void ShutdownInstitutional();
    bool InitLightning();
    void ShutdownRPC();
    bool InitREST();
    void ShutdownREST();
    bool InitZMQ();
    void ShutdownZMQ();
    bool InitMetrics();
    void ShutdownMetrics();
    bool InitExplorer();
    void ShutdownExplorer();
    void ShutdownLightning();
    bool WriteCookieFile();
    void DeleteCookieFile();

    // Message processing
    void ProcessMessages();
    void MessageProcessingLoop();
    void MessageWorkerLoop();  // Worker thread for parallel message processing

    // Callbacks
    void OnBlockConnected(const CBlock& block, int height);
    void OnBlockDisconnected(const CBlock& block, int height);
    void OnTransactionAdded(const CTransactionRef& tx);

    // Reorg helpers
    bool DisconnectTip(std::string& error);
    bool ConnectTip(storage::CBlockIndex* pindexNew, std::string& error);
    storage::CBlockIndex* FindBestTip() const;
    void ReturnTransactionsToMempool(const CBlock& block);
    void RemoveTransactionsFromMempool(const CBlock& block);

    // State
    std::atomic<NodeState> m_state{NodeState::UNINITIALIZED};
    NodeConfig m_config;
    Consensus::Params m_params;
    net::ChainParams m_netParams;

    // Components
    std::unique_ptr<storage::ChainStateManager> m_chainState;
    std::unique_ptr<mempool::Mempool> m_mempool;
    std::unique_ptr<net::ConnectionManager> m_connman;
    std::unique_ptr<net::AddrMan> m_addrman;
    std::unique_ptr<net::BanMan> m_banman;
    std::unique_ptr<net::CBanDB> m_bandb;
    std::unique_ptr<NetProcessing> m_netProcessing;
    std::unique_ptr<blocksync::SyncManager> m_syncManager;
    consensus::ForkProtection m_forkProtection;
    std::unique_ptr<explorer::Explorer> m_explorer;
    std::unique_ptr<metrics::MetricsServer> m_metricsServer;
    std::unique_ptr<rest::RESTServer> m_restServer;
#ifdef USE_ZMQ
    std::unique_ptr<zmq_notify::CZMQNotificationInterface> m_zmqNotifier;
#endif

    // Coin stats index
    bool m_coinstatsindex_enabled{false};

    // Fee estimator
    std::unique_ptr<policy::CBlockPolicyEstimator> m_feeEstimator;

    // Mining RPC context
    rpc::MiningContext m_miningCtx;

    // Lightning Network (optional)
    std::unique_ptr<lightning::LightningNode> m_lightningNode;

    // Wallet (optional)
    std::unique_ptr<wallet::WalletManager> m_walletManager;
    rpc::WalletContext m_walletCtx;

    // Invalidated blocks
    std::set<uint256> m_invalidatedBlocks;
    mutable std::mutex m_invalidatedMutex;

    // SECURITY: Reorg lock to prevent concurrent access during chain tip changes
    mutable std::shared_mutex m_reorg_mutex;

    // SECURITY: Rate limiting for InvalidateBlock (DoS protection)
    std::chrono::steady_clock::time_point m_lastInvalidateTime;
    mutable std::mutex m_invalidateRateMutex;
    static constexpr std::chrono::seconds INVALIDATE_RATE_LIMIT{60};  // 1 per minute

    // Threads
    std::thread m_messageThread;
    std::vector<std::thread> m_messageWorkers;  // Worker threads for parallel message processing
    std::atomic<bool> m_stopRequested{false};

    // RPC
    std::string m_rpcCookieUser;
    std::string m_rpcCookiePassword;
    std::filesystem::path m_cookiePath;

    // Callbacks
    std::vector<BlockConnectedCallback> m_blockConnectedCallbacks;
    std::vector<BlockDisconnectedCallback> m_blockDisconnectedCallbacks;
    std::vector<TransactionAddedCallback> m_txAddedCallbacks;
};

/**
 * Get network parameters for a network type.
 */
const net::ChainParams& GetNetworkParams(net::ChainType type);

/**
 * Get consensus parameters for a network type.
 */
Consensus::Params GetConsensusParams(net::ChainType type);

/**
 * Default data directory for the network.
 */
std::filesystem::path GetDefaultDataDir(net::ChainType type = net::ChainType::MAINNET);

} // namespace node

#endif // INTCOIN_NODE_NODE_H
