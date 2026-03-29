// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://www.opensource.org/licenses/mit-license.php.

#ifndef INTCOIN_EXPLORER_EXPLORER_H
#define INTCOIN_EXPLORER_EXPLORER_H

#include <storage/chainstate.h>
#include <storage/utxo.h>
#include <storage/txindex.h>
#include <storage/addrindex.h>
#include <mempool/mempool.h>
#include <primitives/block.h>
#include <primitives/transaction.h>
#include <consensus/amount.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <queue>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace wallet {
class WalletManager;
}

namespace net {
enum class ChainType;
}

namespace explorer {

// Forward declarations
class WebSocketServer;

/**
 * Address statistics
 */
struct AddressStats {
    std::string address;
    CAmount balance{0};
    CAmount total_received{0};
    CAmount total_sent{0};
    uint64_t tx_count{0};
    uint64_t utxo_count{0};
    std::vector<uint256> recent_txids;
};

/**
 * Block summary for listing
 */
struct BlockSummary {
    uint256 hash;
    int32_t height{0};
    int64_t timestamp{0};
    uint32_t tx_count{0};
    uint64_t size{0};
    uint32_t weight{0};
    CAmount total_fees{0};
    CAmount reward{0};
    std::string miner_address;
};

/**
 * Transaction summary for listing
 */
struct TransactionSummary {
    uint256 txid;
    uint256 block_hash;
    int32_t block_height{-1};  // -1 for mempool
    int64_t timestamp{0};
    CAmount value{0};
    CAmount fee{0};
    uint32_t size{0};
    uint32_t vin_count{0};
    uint32_t vout_count{0};
    bool is_coinbase{false};
    int32_t confirmations{0};
};

/**
 * Rich list entry
 */
struct RichListEntry {
    std::string address;
    CAmount balance{0};
    double percentage{0.0};
    uint64_t tx_count{0};
};

/**
 * Network statistics
 */
struct NetworkStats {
    int32_t block_height{0};
    uint256 best_block_hash;
    double difficulty{0.0};
    double network_hashrate{0.0};
    uint64_t total_transactions{0};
    CAmount total_supply{0};
    CAmount circulating_supply{0};
    uint32_t mempool_size{0};
    CAmount mempool_fees{0};
    uint64_t mempool_bytes{0};
    int64_t median_time{0};
    double avg_block_time{0.0};  // seconds
    double avg_tx_per_block{0.0};
};

/**
 * Search result types
 */
enum class SearchResultType {
    NONE,
    BLOCK_HASH,
    BLOCK_HEIGHT,
    TRANSACTION,
    ADDRESS
};

struct SearchResult {
    SearchResultType type{SearchResultType::NONE};
    std::string value;
    std::string display_name;
};

/**
 * Explorer configuration
 */
struct ExplorerConfig {
    uint16_t http_port{2280};
    uint16_t ws_port{2281};
    std::string bind_address{"0.0.0.0"};
    std::string static_dir{"explorer/static"};
    bool enable_websocket{true};
    bool enable_api{true};
    bool enable_rich_list{true};
    uint32_t rich_list_size{100};
    uint32_t cache_ttl_seconds{10};
    uint32_t max_tx_per_address{1000};
    uint32_t rate_limit_requests{100};  // per minute

    // Faucet settings (testnet/signet only)
    bool faucet_enabled{false};
    CAmount faucet_amount{10000 * 100};       // 100 INT per request (COIN=10000)
    int faucet_cooldown_hours{24};            // 24 hour cooldown per IP/address
    net::ChainType chain_type{};              // Set by node to determine network
};

/**
 * WebSocket event types
 */
enum class WsEventType {
    NEW_BLOCK,
    NEW_TRANSACTION,
    PRICE_UPDATE,
    NETWORK_STATS
};

/**
 * WebSocket message
 */
struct WsMessage {
    WsEventType type;
    std::string payload;  // JSON
};

/**
 * Block Explorer Server
 *
 * Provides web interface and REST API for exploring the blockchain.
 * Features:
 * - Block browsing with pagination
 * - Transaction details and history
 * - Address balance and transaction history
 * - Network statistics
 * - Rich list
 * - Real-time updates via WebSocket
 * - Search functionality
 */
class Explorer {
public:
    Explorer();
    ~Explorer();

    // Non-copyable
    Explorer(const Explorer&) = delete;
    Explorer& operator=(const Explorer&) = delete;

    /**
     * Initialize the explorer
     */
    bool Initialize(const ExplorerConfig& config,
                    std::shared_ptr<storage::ChainStateManager> chainstate,
                    std::shared_ptr<storage::UTXOSet> utxo_set,
                    std::shared_ptr<mempool::Mempool> mempool = nullptr,
                    std::shared_ptr<storage::TxIndex> txindex = nullptr,
                    std::shared_ptr<storage::AddressIndex> addrindex = nullptr);

    /**
     * Set wallet manager for faucet functionality.
     * Must be called after Initialize() and before Start() if faucet is enabled.
     */
    void SetWalletManager(wallet::WalletManager* walletManager) {
        m_walletManager = walletManager;
    }

    /**
     * Start the explorer server
     */
    bool Start();

    /**
     * Stop the explorer server
     */
    void Stop();

    /**
     * Check if explorer is running
     */
    bool IsRunning() const { return m_running.load(); }

    // Network statistics
    NetworkStats GetNetworkStats() const;

    // Address validation
    bool IsValidAddress(const std::string& address) const;

    // Notifications for real-time updates
    void NotifyNewBlock(const CBlock& block);
    void NotifyNewTransaction(const CTransaction& tx);

    // API handlers
    std::string HandleApiRequest(const std::string& method,
                                  const std::string& path,
                                  const std::string& body);

private:
    // HTTP request handling
    void HttpServerLoop();
    std::string RenderHomePage() const;

    // HTML page renderers
    std::string RenderBlocksPage(int page, int limit) const;
    std::string RenderBlockPage(const std::string& blockId) const;
    std::string RenderTxPage(const std::string& txid) const;
    std::string RenderAddressPage(const std::string& address) const;
    std::string RenderMempoolPage() const;
    std::string RenderRichListPage() const;
    std::string RenderSearchPage(const std::string& query) const;
    std::string RenderFaucetPage() const;

    // API request handlers
    std::string HandleStatusRequest() const;
    std::string HandleStatsRequest() const;
    std::string HandleBlockRequest(const std::string& blockId) const;
    std::string HandleTxRequest(const std::string& txid) const;
    std::string HandleAddressRequest(const std::string& address) const;
    std::string HandleBlocksRequest(int page, int limit) const;
    std::string HandleBlockTxsRequest(const std::string& blockId) const;
    std::string HandleMempoolRequest() const;
    std::string HandleRichListRequest(int limit = 100) const;
    std::string HandleSearchRequest(const std::string& query) const;
    std::string HandleAddressTxsRequest(const std::string& address, int page, int limit) const;
    std::string HandleAddressUtxosRequest(const std::string& address) const;
    std::string HandleSupplyRequest() const;

    // Faucet
    std::string HandleFaucetRequest(const std::string& address, const std::string& clientIP);
    bool IsFaucetAvailable() const;

    // Page header helper (replaces %TITLE% and %NETWORK_BANNER%)
    std::string GetPageHeader(const std::string& title) const;

    // Helper methods
    std::string FormatAmount(CAmount amount) const;
    std::string FormatRelativeTime(int64_t timestamp) const;
    std::string GetAddressFromScript(const std::vector<uint8_t>& script) const;
    CBlock GetBlockByHeight(int height) const;
    std::vector<RichListEntry> ComputeRichList(size_t limit) const;
    SearchResult PerformSearch(const std::string& query) const;

    // Configuration
    ExplorerConfig m_config;

    // Data sources
    std::shared_ptr<storage::ChainStateManager> m_chainstate;
    std::shared_ptr<storage::UTXOSet> m_utxo_set;
    std::shared_ptr<mempool::Mempool> m_mempool;
    std::shared_ptr<storage::TxIndex> m_txindex;
    std::shared_ptr<storage::AddressIndex> m_addrindex;

    // WebSocket server
    std::unique_ptr<WebSocketServer> m_ws_server;

    // Rich list cache
    mutable std::mutex m_richlist_mutex;
    mutable std::vector<RichListEntry> m_richlist_cache;
    mutable int64_t m_richlist_cache_time{0};

    // Server state
    std::atomic<bool> m_running{false};
    std::atomic<bool> m_initialized{false};

    // HTTP server
    int m_http_socket{-1};
    std::thread m_http_thread;

    // Thread pool for request handlers (fixes use-after-free)
    static constexpr size_t MAX_HANDLER_THREADS = 16;
    std::vector<std::thread> m_handler_threads;
    std::queue<int> m_request_queue;
    std::mutex m_queue_mutex;
    std::condition_variable m_queue_cv;
    std::atomic<size_t> m_active_handlers{0};
    std::atomic<bool> m_stop_handlers{false};
    std::condition_variable m_handlers_done_cv;

    // Thread pool worker function
    void HandlerWorker();
    void ProcessRequest(int client_socket);

    // Chainstate lock for TOCTOU protection during block lookups
    mutable std::mutex m_chainstate_lock;

    // UTXO iteration limits for pagination
    static constexpr size_t MAX_UTXOS_PER_REQUEST = 1000;

    // Faucet state
    struct FaucetTransaction {
        std::string address;
        std::string txid;
        CAmount amount{0};
        int64_t timestamp{0};
    };

    wallet::WalletManager* m_walletManager{nullptr};
    std::map<std::string, std::chrono::steady_clock::time_point> m_faucetIPCooldowns;
    std::map<std::string, std::chrono::steady_clock::time_point> m_faucetAddressCooldowns;
    std::vector<FaucetTransaction> m_recentFaucetTxs;
    mutable std::mutex m_faucetMutex;
};

/**
 * Simple WebSocket server for real-time updates.
 *
 * Implements RFC 6455 WebSocket protocol for broadcasting blockchain events
 * to connected clients. Supports new block and transaction notifications.
 */
class WebSocketServer {
public:
    WebSocketServer(uint16_t port, const std::string& bind_address);
    ~WebSocketServer();

    bool Start();
    void Stop();
    bool IsRunning() const { return m_running.load(); }

    void Broadcast(const std::string& message);
    void BroadcastJson(const std::string& event_type, const std::string& data);

    size_t GetConnectionCount() const;

private:
    // Server thread function
    void AcceptLoop();

    // Handle a single client connection
    void HandleClient(int client_socket);

    // Perform WebSocket handshake
    bool PerformHandshake(int client_socket);

    // Create WebSocket frame
    static std::vector<uint8_t> CreateFrame(const std::string& payload, uint8_t opcode = 0x01);

    // Send frame to a single client
    bool SendFrame(int socket, const std::vector<uint8_t>& frame);

    // Remove disconnected client
    void RemoveClient(int socket);

    uint16_t m_port;
    std::string m_bind_address;
    std::atomic<bool> m_running{false};
    int m_server_socket{-1};

    // Connected clients
    mutable std::mutex m_clients_mutex;
    std::vector<int> m_client_sockets;

    // Accept thread
    std::thread m_accept_thread;

    // Client handler threads
    std::vector<std::thread> m_client_threads;
};

} // namespace explorer

#endif // INTCOIN_EXPLORER_EXPLORER_H
