// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_NODE_NETPROCESSING_H
#define INTCOIN_NODE_NETPROCESSING_H

#include <consensus/params.h>
#include <mempool/mempool.h>
#include <net/bloom.h>
#include <net/connman.h>
#include <net/p2p_features.h>
#include <net/peer.h>
#include <net/protocol.h>
#include <primitives/block.h>
#include <primitives/transaction.h>
#include <storage/chainstate.h>
#include <sync/compactblock.h>
#include <sync/headerspresync.h>
#include <sync/orphanpool.h>
#include <sync/staletip.h>
#include <sync/syncman.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <unordered_map>
#include <vector>

namespace node {

/**
 * Transaction relay rate limiter.
 */
struct TxRateLimiter {
    static constexpr double MAX_TX_PER_SECOND = 7.0;
    static constexpr size_t BUCKET_SIZE = 10;  // Max burst

    std::chrono::steady_clock::time_point lastUpdate;
    double tokens{BUCKET_SIZE};

    /**
     * Try to consume a token for sending a transaction.
     * Returns true if allowed, false if rate limited.
     */
    bool TryConsume() {
        auto now = std::chrono::steady_clock::now();
        double elapsed = std::chrono::duration<double>(now - lastUpdate).count();
        lastUpdate = now;

        // Refill tokens based on elapsed time
        tokens = std::min(static_cast<double>(BUCKET_SIZE),
                          tokens + elapsed * MAX_TX_PER_SECOND);

        if (tokens >= 1.0) {
            tokens -= 1.0;
            return true;
        }
        return false;
    }

    void Reset() {
        lastUpdate = std::chrono::steady_clock::now();
        tokens = BUCKET_SIZE;
    }
};

/**
 * GETADDR rate limiter using token bucket algorithm.
 *
 * Prevents address scraping attacks while allowing legitimate use.
 * More robust than window-based limiting as it prevents burst at window boundaries.
 */
struct AddrRateLimiter {
    // Allow 1 GETADDR per 20 minutes = 3 per hour, with small burst allowance
    static constexpr double REFILL_RATE = 1.0 / 1200.0;  // 1 token per 20 minutes
    static constexpr double MAX_TOKENS = 2.0;  // Allow small burst

    std::chrono::steady_clock::time_point lastUpdate{std::chrono::steady_clock::now()};
    double tokens{MAX_TOKENS};

    /**
     * Try to consume a token for processing GETADDR.
     * Returns true if allowed, false if rate limited.
     */
    bool TryConsume() {
        auto now = std::chrono::steady_clock::now();
        double elapsed = std::chrono::duration<double>(now - lastUpdate).count();
        lastUpdate = now;

        // Refill tokens based on elapsed time
        tokens = std::min(MAX_TOKENS, tokens + elapsed * REFILL_RATE);

        if (tokens >= 1.0) {
            tokens -= 1.0;
            return true;
        }
        return false;
    }

    void Reset() {
        lastUpdate = std::chrono::steady_clock::now();
        tokens = MAX_TOKENS;
    }
};

/**
 * Per-peer header rate limiter using token bucket algorithm.
 *
 * SECURITY: Prevents CPU exhaustion from header spam attacks.
 * Even valid headers trigger eviction processing (O(n)) when the chain
 * exceeds MAX_HEADER_CHAIN_SIZE, so we limit headers per peer per second.
 *
 * Legitimate sync: ~2000 headers/message, several messages during IBD
 * Attack scenario: Continuous valid headers causing eviction overhead
 *
 * Allow ~10000 headers/second burst (5 getheaders responses), then
 * refill at 2000 headers/second (one getheaders response per second).
 */
struct HeaderRateLimiter {
    static constexpr double MAX_HEADERS_PER_SECOND = 2000.0;
    static constexpr double BUCKET_SIZE = 10000.0;  // Allow burst during IBD

    std::chrono::steady_clock::time_point lastUpdate{std::chrono::steady_clock::now()};
    double tokens{BUCKET_SIZE};

    /**
     * Try to consume tokens for receiving headers.
     * @param count Number of headers received
     * @return true if allowed, false if rate limited
     */
    bool TryConsume(size_t count) {
        auto now = std::chrono::steady_clock::now();
        double elapsed = std::chrono::duration<double>(now - lastUpdate).count();
        lastUpdate = now;

        // Refill tokens based on elapsed time
        tokens = std::min(BUCKET_SIZE, tokens + elapsed * MAX_HEADERS_PER_SECOND);

        double needed = static_cast<double>(count);
        if (tokens >= needed) {
            tokens -= needed;
            return true;
        }
        return false;
    }

    /**
     * Check if peer has exceeded rate limit without consuming tokens.
     */
    bool WouldExceed(size_t count) const {
        return static_cast<double>(count) > tokens;
    }

    void Reset() {
        lastUpdate = std::chrono::steady_clock::now();
        tokens = BUCKET_SIZE;
    }
};

/**
 * Constants for peer state tracking limits.
 */
constexpr size_t MAX_KNOWN_TXS_PER_PEER = 10000;
constexpr size_t MAX_KNOWN_BLOCKS_PER_PEER = 1000;
constexpr size_t MAX_REQUESTED_TXS_PER_PEER = 1000;
constexpr size_t MAX_REQUESTED_BLOCKS_PER_PEER = 128;

/**
 * Bounded set that evicts oldest entries when full.
 * Uses insertion order for eviction (FIFO).
 *
 * SECURITY: Uses lazy cleanup for O(log n) erase operations.
 * The order deque may contain stale entries (not in set), which
 * are cleaned up during eviction to prevent memory leaks.
 */
template<typename T>
class BoundedSet {
public:
    explicit BoundedSet(size_t maxSize) : m_maxSize(maxSize) {}

    bool insert(const T& value) {
        auto inserted = m_set.insert(value).second;
        if (inserted) {
            m_order.push_back(value);
            // Evict oldest entries, skipping stale ones
            while (m_set.size() > m_maxSize) {
                EvictOldest();
            }
            // Periodic cleanup: if deque grows much larger than set,
            // clean up stale entries to bound memory usage
            if (m_order.size() > m_set.size() * 2 + 100) {
                CleanupStaleEntries();
            }
        }
        return inserted;
    }

    bool contains(const T& value) const {
        return m_set.count(value) > 0;
    }

    size_t count(const T& value) const {
        return m_set.count(value);
    }

    void erase(const T& value) {
        // SECURITY: O(log n) erase - just remove from set
        // Stale entry in m_order will be cleaned up during eviction
        m_set.erase(value);
    }

    size_t size() const { return m_set.size(); }
    bool empty() const { return m_set.empty(); }
    void clear() { m_set.clear(); m_order.clear(); }

    // For range-based for loops
    auto begin() const { return m_set.begin(); }
    auto end() const { return m_set.end(); }

private:
    /**
     * Evict oldest entry, skipping stale entries in deque.
     */
    void EvictOldest() {
        while (!m_order.empty()) {
            T oldest = m_order.front();
            m_order.pop_front();
            // Check if this entry is still in the set (not stale)
            if (m_set.erase(oldest)) {
                return;  // Successfully evicted one entry
            }
            // Entry was stale (already erased), continue to next
        }
    }

    /**
     * Remove all stale entries from order deque.
     * Called periodically when deque grows too large relative to set.
     */
    void CleanupStaleEntries() {
        std::deque<T> newOrder;
        for (const auto& value : m_order) {
            if (m_set.count(value) > 0) {
                newOrder.push_back(value);
            }
        }
        m_order = std::move(newOrder);
    }

    std::set<T> m_set;
    std::deque<T> m_order;
    size_t m_maxSize;
};

/**
 * Peer state for net processing.
 */
struct PeerState {
    uint64_t peerId{0};
    int startingHeight{0};
    uint256 bestKnownBlock;
    storage::CBlockIndex* pindexBestKnownBlock{nullptr};  // Best block peer is known to have

    // What we know they have (bounded to prevent memory exhaustion)
    BoundedSet<uint256> knownTxs{MAX_KNOWN_TXS_PER_PEER};
    BoundedSet<uint256> knownBlocks{MAX_KNOWN_BLOCKS_PER_PEER};

    // What we've requested (bounded)
    BoundedSet<uint256> requestedTxs{MAX_REQUESTED_TXS_PER_PEER};
    BoundedSet<uint256> requestedBlocks{MAX_REQUESTED_BLOCKS_PER_PEER};

    // Timing
    std::chrono::steady_clock::time_point lastSend;
    std::chrono::steady_clock::time_point lastRecv;
    std::chrono::steady_clock::time_point lastPing;

    // Ping/pong nonce tracking (SECURITY: validates pong responses)
    uint64_t nPingNonceSent{0};      // Nonce of last ping we sent (0 = none pending)
    bool fPingQueued{false};         // Do we have a ping waiting for pong?

    // State flags
    bool fClient{false};           // Only wants headers
    bool fPreferHeaders{false};    // Prefers headers over inv
    bool fSyncHeaders{false};      // Currently syncing headers from this peer
    bool fSentSendHeaders{false};  // BIP-130: Whether we've sent SENDHEADERS to this peer
    bool fGetAddrSent{false};      // Have we sent GETADDR to this peer?
    bool fAddrReceived{false};     // Have we received ADDR from this peer?
    bool fSupportsPostQuantum{false};  // Peer supports post-quantum protocols (NODE_PQ)
    bool fSupportsAddrV2{false};       // Peer supports BIP155 addrv2 format
    bool fSupportsWtxidRelay{false};   // Peer supports BIP339 wtxid-based tx relay
    bool fSentWtxidRelay{false};       // Have we sent WTXIDRELAY to this peer?
    bool fSupportsTxReconciliation{false};  // Peer supports BIP330 Erlay
    bool fSentSendTxRcncl{false};      // Have we sent SENDTXRCNCL to this peer?

    // GETADDR rate limiting using token bucket (prevent address scraping attacks)
    AddrRateLimiter addrRateLimiter;

    // SECURITY: Per-peer header rate limiting (prevent header spam DoS)
    HeaderRateLimiter headerRateLimiter;

    // SECURITY: Inbound ADDR rate limiting (prevent address spam)
    // Track addresses received per minute to limit memory growth
    std::chrono::steady_clock::time_point lastAddrReset{std::chrono::steady_clock::now()};
    size_t nAddrsReceivedThisMinute{0};
    static constexpr size_t MAX_ADDRS_PER_MINUTE = 1000;

    // Compact blocks (BIP152)
    bool fSupportsCompactBlocks{false};  // Peer announced sendcmpct
    bool fHighBandwidthMode{false};      // High-bandwidth mode (send cmpctblock directly)
    bool fWantsCmpctWitness{false};      // Wants witness data in compact blocks
    uint64_t nCmpctBlockVersion{1};      // Compact block version

    // Performance
    int64_t nPingUsecTime{0};
    int nMisbehavior{0};

    // Transaction relay rate limiter
    TxRateLimiter txRateLimiter;

    // Bloom filter (BIP37) - for SPV clients
    std::unique_ptr<net::CBloomFilter> bloomFilter;
    bool fRelayTxes{true};  // Whether to relay transactions to this peer

    // Fee filter (BIP133)
    int64_t minFeeFilter{0};  // Minimum fee rate (sat/KB) peer wants

    // SECURITY: Per-peer compact block reconstruction limit
    size_t nPendingCmpctBlocks{0};
    static constexpr size_t MAX_CMPCT_PER_PEER = 2;

    // BIP-130: Block announcement queue
    std::vector<uint256> vBlocksToAnnounce;  // Blocks queued for announcement
    storage::CBlockIndex* pindexBestHeaderSent{nullptr};  // Last header we sent to this peer
};

/**
 * Orphan transaction entry.
 */
struct OrphanTxEntry {
    CTransactionRef tx;
    uint64_t fromPeer;
    std::chrono::steady_clock::time_point timeReceived;
    std::set<uint256> missingInputs;  // txids of missing parent transactions
};

/**
 * Transaction standardness rejection reasons.
 */
enum class TxStandardnessResult {
    STANDARD,
    VERSION_INVALID,
    TX_SIZE_TOO_SMALL,    // IIP-53: <= 64 bytes (merkle-tx confusion)
    TX_SIZE_TOO_LARGE,
    SCRIPTSIG_SIZE,
    SCRIPTSIG_NOT_PUSHONLY,
    SCRIPTPUBKEY_SIZE,
    OUTPUT_DUST,
    MULTI_OP_RETURN,
    BARE_MULTISIG,
    TOO_MANY_SIGOPS,
};

/**
 * Net processing - handles P2P protocol messages.
 *
 * Responsible for:
 * - Processing incoming messages (inv, getdata, tx, block, headers, etc.)
 * - Sending outgoing messages
 * - Managing peer state
 * - Coordinating with sync manager
 */
class NetProcessing {
public:
    /**
     * Dependencies
     */
    struct Dependencies {
        storage::ChainStateManager* chainState{nullptr};
        mempool::Mempool* mempool{nullptr};
        net::ConnectionManager* connman{nullptr};
        blocksync::SyncManager* syncManager{nullptr};
        const Consensus::Params* params{nullptr};
    };

    explicit NetProcessing(const Dependencies& deps);
    ~NetProcessing();

    // Non-copyable
    NetProcessing(const NetProcessing&) = delete;
    NetProcessing& operator=(const NetProcessing&) = delete;

    /**
     * Initialize net processing.
     */
    bool Initialize();

    /**
     * Set sync manager after construction.
     * Required because sync manager is initialized after network.
     */
    void SetSyncManager(blocksync::SyncManager* syncManager) { m_syncManager = syncManager; }

    /**
     * Shutdown net processing.
     */
    void Shutdown();

    /**
     * Process messages from a peer.
     *
     * @param peerId Peer to process messages for
     * @return true if messages were processed
     */
    bool ProcessMessages(uint64_t peerId);

    /**
     * Process a single message from a peer.
     *
     * @param peerId Source peer
     * @param command Message command
     * @param payload Message payload
     * @return true if message was processed successfully
     */
    bool ProcessMessage(uint64_t peerId, const std::string& command,
                        const std::vector<uint8_t>& payload);

    /**
     * Send messages to peers.
     *
     * Called periodically to send queued messages.
     */
    void SendMessages();

    /**
     * Register a new peer.
     */
    void InitializePeer(uint64_t peerId, int height, const uint256& bestBlock);

    /**
     * Start outbound handshake by sending VERSION message.
     * Called when an outbound connection is established.
     */
    void StartOutboundHandshake(uint64_t peerId);

    /**
     * Remove a peer.
     */
    void FinalizeNode(uint64_t peerId);

    /**
     * Relay a transaction to peers who don't have it.
     *
     * @param txid Transaction ID to relay
     * @param excludePeer Optional peer to exclude (e.g., the sender)
     */
    void RelayTransaction(const uint256& txid, uint64_t excludePeer = 0);

    // ========================================================================
    // Transaction Relay Tracking (for graceful shutdown)
    // ========================================================================

    /**
     * Minimum peers a transaction must be relayed to before graceful shutdown.
     */
    static constexpr size_t MIN_TX_RELAY_PEERS = 2;

    /**
     * Get number of peers a transaction has been relayed to.
     *
     * @param txid Transaction ID
     * @return Number of peers that have been sent this transaction
     */
    size_t GetTxRelayCount(const uint256& txid) const;

    /**
     * Check if a transaction has been sufficiently relayed.
     *
     * @param txid Transaction ID
     * @return true if relayed to MIN_TX_RELAY_PEERS or more
     */
    bool IsTxSufficientlyRelayed(const uint256& txid) const;

    /**
     * Get all mempool transactions that haven't been relayed to enough peers.
     *
     * @return Vector of txids that need more relay
     */
    std::vector<uint256> GetUnderRelayedTxs() const;

    /**
     * Ensure all mempool transactions are relayed to at least MIN_TX_RELAY_PEERS.
     * Used during graceful shutdown to prevent transactions from being "stuck".
     *
     * @param timeout Maximum time to wait for relay completion
     * @return Number of transactions that couldn't be fully relayed
     */
    size_t EnsureMempoolRelayed(std::chrono::milliseconds timeout = std::chrono::seconds(30));

    /**
     * Clear relay tracking for a transaction (called when tx confirmed/removed).
     *
     * @param txid Transaction ID to clear
     */
    void ClearTxRelayTracking(const uint256& txid);

    /**
     * Relay a block to peers.
     */
    void RelayBlock(const uint256& blockHash);

    /**
     * Check if a transaction is standard (meets relay policy).
     *
     * Standard transactions:
     * - Version 1 or 2
     * - Size >= 65 bytes (IIP-53: merkle-tx confusion prevention)
     * - Size <= MAX_STANDARD_TX_SIZE (400KB for Dilithium5)
     * - scriptSig is push-only
     * - scriptPubKey is recognized type or OP_RETURN
     * - Outputs above dust threshold
     * - At most one OP_RETURN output
     *
     * @param tx Transaction to check
     * @param reason Output: rejection reason if not standard
     * @param maxOpReturnSize Maximum allowed OP_RETURN data size (default: MAX_OP_RETURN_SIZE)
     * @return true if transaction is standard
     */
    static bool IsStandardTx(const CTransaction& tx, TxStandardnessResult& reason,
                             size_t maxOpReturnSize = MAX_OP_RETURN_SIZE);
    static bool IsStandardTx(const CTransaction& tx);

    /**
     * Get the effective OP_RETURN size limit based on deployment state.
     *
     * @param extendedOpReturnActive Whether DEPLOYMENT_EXTENDED_OPRETURN is active
     * @return Maximum OP_RETURN data size
     */
    static size_t GetMaxOpReturnSize(bool extendedOpReturnActive) {
        return extendedOpReturnActive ? MAX_OP_RETURN_SIZE_EXTENDED : MAX_OP_RETURN_SIZE;
    }

    /**
     * Process orphan transactions after receiving a new transaction.
     *
     * When a transaction arrives that might be a parent of orphans,
     * this tries to validate and accept those orphans.
     *
     * @param parentTxid The txid of the newly received transaction
     */
    void ProcessOrphanTx(const uint256& parentTxid);

    /**
     * Add a transaction to the orphan pool.
     *
     * @param tx Orphan transaction
     * @param fromPeer Peer that sent the transaction
     * @param missingInputs Set of missing parent txids
     * @return true if added, false if already exists or pool full
     */
    bool AddOrphanTx(const CTransactionRef& tx, uint64_t fromPeer,
                     const std::set<uint256>& missingInputs);

    /**
     * Remove a transaction from the orphan pool.
     */
    void EraseOrphanTx(const uint256& txid);

    /**
     * Check if a transaction is in the orphan pool.
     */
    bool IsOrphan(const uint256& txid) const;

    /**
     * Get orphan pool size.
     */
    size_t OrphanPoolSize() const;

    /**
     * Expire old orphan transactions.
     */
    void ExpireOrphans();

    /**
     * Periodic maintenance.
     *
     * Call this periodically (e.g., every 5 seconds) to:
     * - Expire old orphan transactions and blocks
     * - Check for stale tip
     * - Clean up compact block state
     */
    void PeriodicMaintenance();

    /**
     * Mark a transaction as known to a peer (for inventory tracking).
     */
    void MarkTxKnown(uint64_t peerId, const uint256& txid);

    /**
     * Check if a peer knows about a transaction.
     */
    bool PeerKnowsTx(uint64_t peerId, const uint256& txid) const;

    /**
     * Check if we should request more headers from a peer.
     */
    bool ShouldRequestHeaders(uint64_t peerId) const;

    /**
     * Misbehaving peer - increase misbehavior score.
     *
     * @param peerId Peer
     * @param howmuch Score to add
     * @return true if peer was banned
     */
    bool Misbehaving(uint64_t peerId, int howmuch);

    /**
     * Request blocks from a peer.
     * Used by SyncManager to request specific blocks for download.
     *
     * @param peerId Peer to request from
     * @param blockHashes Block hashes to request
     */
    void RequestBlocks(uint64_t peerId, const std::vector<uint256>& blockHashes);

    /**
     * Request headers from a peer.
     * Used by SyncManager to request headers for syncing.
     *
     * @param peerId Peer to request from
     * @param locator Block locator hashes
     * @param stop Stop at this hash (empty = no limit)
     */
    void RequestHeaders(uint64_t peerId, const std::vector<uint256>& locator, const uint256& stop);

private:
    // Message handlers
    bool ProcessVersionMessage(uint64_t peerId, const std::vector<uint8_t>& payload);
    bool ProcessVerackMessage(uint64_t peerId);
    bool ProcessInvMessage(uint64_t peerId, const std::vector<uint8_t>& payload);
    bool ProcessGetDataMessage(uint64_t peerId, const std::vector<uint8_t>& payload);
    bool ProcessGetBlocksMessage(uint64_t peerId, const std::vector<uint8_t>& payload);
    bool ProcessGetHeadersMessage(uint64_t peerId, const std::vector<uint8_t>& payload);
    bool ProcessTxMessage(uint64_t peerId, const std::vector<uint8_t>& payload);
    bool ProcessBlockMessage(uint64_t peerId, const std::vector<uint8_t>& payload);
    bool ProcessHeadersMessage(uint64_t peerId, const std::vector<uint8_t>& payload);
    bool ProcessPingMessage(uint64_t peerId, const std::vector<uint8_t>& payload);
    bool ProcessPongMessage(uint64_t peerId, const std::vector<uint8_t>& payload);
    bool ProcessGetAddrMessage(uint64_t peerId);
    bool ProcessAddrMessage(uint64_t peerId, const std::vector<uint8_t>& payload, bool isAddrV2);
    bool ProcessMemPoolMessage(uint64_t peerId);
    bool ProcessSendHeadersMessage(uint64_t peerId);
    bool ProcessSendAddrV2Message(uint64_t peerId);  // BIP155
    bool ProcessWtxidRelayMessage(uint64_t peerId);  // BIP339
    bool ProcessSendTxRcnclMessage(uint64_t peerId, const std::vector<uint8_t>& payload);  // BIP330
    bool ProcessReqTxRcnclMessage(uint64_t peerId, const std::vector<uint8_t>& payload);   // BIP330
    bool ProcessTxRcnclMessage(uint64_t peerId, const std::vector<uint8_t>& payload);      // BIP330
    bool ProcessSketchMessage(uint64_t peerId, const std::vector<uint8_t>& payload);       // BIP330
    bool ProcessReqSketchExtMessage(uint64_t peerId, const std::vector<uint8_t>& payload); // BIP330

    // Compact block message handlers (BIP152)
    bool ProcessSendCmpctMessage(uint64_t peerId, const std::vector<uint8_t>& payload);
    bool ProcessCmpctBlockMessage(uint64_t peerId, const std::vector<uint8_t>& payload);
    bool ProcessGetBlockTxnMessage(uint64_t peerId, const std::vector<uint8_t>& payload);
    bool ProcessBlockTxnMessage(uint64_t peerId, const std::vector<uint8_t>& payload);

    // Bloom filter message handlers (BIP37)
    bool ProcessFilterLoadMessage(uint64_t peerId, const std::vector<uint8_t>& payload);
    bool ProcessFilterAddMessage(uint64_t peerId, const std::vector<uint8_t>& payload);
    bool ProcessFilterClearMessage(uint64_t peerId);
    bool ProcessMerkleBlockMessage(uint64_t peerId, const std::vector<uint8_t>& payload);

    // Fee filter message handler (BIP133)
    bool ProcessFeeFilterMessage(uint64_t peerId, const std::vector<uint8_t>& payload);

    // Compact filter message handlers (BIP157/158)
    bool ProcessGetCFiltersMessage(uint64_t peerId, const std::vector<uint8_t>& payload);
    bool ProcessCFilterMessage(uint64_t peerId, const std::vector<uint8_t>& payload);
    bool ProcessGetCFHeadersMessage(uint64_t peerId, const std::vector<uint8_t>& payload);
    bool ProcessCFHeadersMessage(uint64_t peerId, const std::vector<uint8_t>& payload);
    bool ProcessGetCFCheckptMessage(uint64_t peerId, const std::vector<uint8_t>& payload);
    bool ProcessCFCheckptMessage(uint64_t peerId, const std::vector<uint8_t>& payload);

    // Other message handlers
    bool ProcessNotFoundMessage(uint64_t peerId, const std::vector<uint8_t>& payload);
    bool ProcessRejectMessage(uint64_t peerId, const std::vector<uint8_t>& payload);

    // Message sending
    void SendVersion(uint64_t peerId);
    void SendVerack(uint64_t peerId);
    void SendInv(uint64_t peerId, const std::vector<net::CInv>& inv);
    void SendGetData(uint64_t peerId, const std::vector<net::CInv>& inv);
    void SendGetHeaders(uint64_t peerId, const std::vector<uint256>& locator, const uint256& stop);
    void SendHeaders(uint64_t peerId, const std::vector<CBlockHeader>& headers);
    void SendBlock(uint64_t peerId, const CBlock& block);
    void SendTx(uint64_t peerId, const CTransaction& tx);
    void SendPing(uint64_t peerId);
    void SendPong(uint64_t peerId, uint64_t nonce);
    void SendGetAddr(uint64_t peerId);
    void SendAddr(uint64_t peerId, const std::vector<net::CAddress>& addrs);

    // Compact block message sending
    void SendSendCmpct(uint64_t peerId, bool highBandwidth, uint64_t version);
    void SendCmpctBlock(uint64_t peerId, const CBlock& block);
    void SendGetBlockTxn(uint64_t peerId, const blocksync::BlockTransactionsRequest& req);
    void SendBlockTxn(uint64_t peerId, const blocksync::BlockTransactions& txs);

    // Bloom/SPV message sending
    void SendMerkleBlock(uint64_t peerId, const net::CMerkleBlock& merkleBlock);
    void SendNotFound(uint64_t peerId, const std::vector<net::CInv>& inv);

    // Fee filter message sending
    void SendFeeFilter(uint64_t peerId, int64_t minFeeRate);

    // Reject message sending (deprecated but useful for debugging)
    void SendReject(uint64_t peerId, const std::string& message,
                    net::RejectCode code, const std::string& reason,
                    const uint256& data = uint256());

    // Helper functions
    PeerState* GetPeerState(uint64_t peerId);
    const PeerState* GetPeerState(uint64_t peerId) const;
    void MarkBlockAsReceived(uint64_t peerId, const uint256& hash);
    void MarkTxAsReceived(uint64_t peerId, const uint256& hash);
    bool AlreadyHaveBlock(const uint256& hash) const;
    bool AlreadyHaveTx(const uint256& hash) const;

    // Block orphan handling
    void ProcessOrphanBlocks(const uint256& parentHash);
    void UpdateStaleTipDetector(int height, int64_t timestamp);
    void CheckStaleTip();

    // Relay filtering helpers
    bool PassesBloomFilter(uint64_t peerId, const CTransaction& tx) const;
    bool PassesFeeFilter(uint64_t peerId, const CTransaction& tx) const;

    // Compact block helpers
    bool TryReconstructBlock(const blocksync::CompactBlock& cmpct, uint64_t peerId);
    void CleanupCompactBlockState(const uint256& blockHash);

    // BIP-130: Block announcement helpers
    void QueueBlockAnnouncement(const uint256& hash);
    void SendBlockAnnouncements(uint64_t peerId, PeerState& state);
    void SendBlockInv(uint64_t peerId, const std::vector<uint256>& hashes);
    void MaybeSendSendHeaders(uint64_t peerId);  // Defer SENDHEADERS until headers sync complete
    bool PeerHasHeader(const PeerState& peer, const storage::CBlockIndex* pindex) const;

    /**
     * BIP-130: Verify headers form a connected chain before announcing.
     * Returns true if headers connect properly, false if fallback to INV needed.
     */
    bool HeadersFormConnectedChain(
        const std::vector<uint256>& blockHashes,
        const storage::CBlockIndex* pindexStart) const;

    /**
     * Detect if announcement would require a reorg for the peer.
     * Returns true if the first block's parent is not an ancestor of the
     * peer's best known header, indicating a chain reorganization.
     */
    bool WouldRequireReorg(
        uint64_t peerId,
        const std::vector<uint256>& blockHashes) const;

    // Dependencies
    storage::ChainStateManager* m_chainState;
    mempool::Mempool* m_mempool;
    net::ConnectionManager* m_connman;
    blocksync::SyncManager* m_syncManager;
    const Consensus::Params* m_params;

    // Peer state
    mutable std::mutex m_peersMutex;
    std::map<uint64_t, PeerState> m_peers;

    // Relay sets
    // Note: Block announcements use per-peer vBlocksToAnnounce queues (BIP-130)
    std::mutex m_relayMutex;
    std::set<uint256> m_txsToRelay;

    // Transaction relay tracking (for graceful shutdown)
    // Maps txid -> set of peer IDs that have been sent the transaction
    mutable std::mutex m_txRelayMutex;
    std::unordered_map<uint256, std::set<uint64_t>, mempool::Uint256Hasher> m_txRelayedTo;

public:
    // ========================================================================
    // Public Constants (for testing and external validation)
    // ========================================================================

    // Misbehavior threshold - disconnect peer when cumulative score reaches this
    static constexpr int MISBEHAVIOR_THRESHOLD = 100;

    // Misbehavior penalties (semantic constants for clarity)
    // Penalties are cumulative; peer disconnected at MISBEHAVIOR_THRESHOLD (100)
    static constexpr int PENALTY_MALFORMED_MESSAGE = 20;    // Unparseable message
    static constexpr int PENALTY_INVALID_DATA = 20;         // Invalid block/tx/header
    static constexpr int PENALTY_PROTOCOL_VIOLATION = 10;   // Breaking protocol rules
    static constexpr int PENALTY_RATE_LIMIT = 10;           // Rate limit exceeded
    static constexpr int PENALTY_DUPLICATE_DATA = 10;       // Sending duplicates
    static constexpr int PENALTY_SUSPICIOUS = 5;            // Unusual but not clearly malicious
    static constexpr int PENALTY_UNSOLICITED = 5;           // Unsolicited response
    static constexpr int PENALTY_WRONG_NONCE = 2;           // Ping/pong nonce mismatch
    static constexpr int PENALTY_MINOR = 1;                 // Minor infractions (accumulate)

    // Message size limits
    static constexpr size_t MAX_INV_ITEMS = 50000;       // Max items in INV/GETDATA
    static constexpr size_t MAX_HEADERS_RESULTS = 2000;  // Max headers per message

    // BIP-130: Maximum number of headers to announce at once
    // Fall back to INV for larger reorgs to avoid header chain issues
    static constexpr size_t MAX_BLOCKS_TO_ANNOUNCE = 8;

    // GETADDR rate limiting moved to AddrRateLimiter (token bucket in PeerState)

    // Transaction standardness limits
    // 400KB for Dilithium5 (large signatures: 4627 bytes each)
    static constexpr size_t MAX_STANDARD_TX_SIZE = 400000;
    static constexpr size_t MAX_STANDARD_SCRIPTSIG_SIZE = 6000;  // For Dilithium5 signature
    static constexpr size_t MAX_STANDARD_SCRIPTPUBKEY_SIZE = 3000;  // For Dilithium5 pubkey
    static constexpr size_t MAX_STANDARD_TX_SIGOPS = 4000;
    static constexpr size_t MAX_OP_RETURN_SIZE = 83;  // Standard OP_RETURN data size
    static constexpr size_t MAX_OP_RETURN_SIZE_EXTENDED = 4096;  // Extended OP_RETURN for IIP-47 payment codes

    // Orphan pool limits
    static constexpr size_t MAX_ORPHAN_TXS = 100;
    static constexpr std::chrono::seconds ORPHAN_TX_EXPIRE_TIME{600};  // 10 minutes

private:

    // Orphan transaction pool
    mutable std::mutex m_orphanMutex;
    std::unordered_map<uint256, OrphanTxEntry, mempool::Uint256Hasher> m_orphanTxs;
    // Index: outpoint hash -> orphan txids waiting for that parent
    std::unordered_map<uint256, std::set<uint256>, mempool::Uint256Hasher> m_orphansByParent;

    // Block orphan pool (blocks received before their parent)
    blocksync::OrphanPool m_blockOrphans;

    // Compact block reconstruction state (block hash -> reconstructor)
    mutable std::mutex m_cmpctMutex;
    std::map<uint256, blocksync::CompactBlockReconstructor> m_cmpctReconstruction;

    // Headers presync for DoS protection
    blocksync::HeadersPresync m_headersPresync;
    std::atomic<bool> m_presyncComplete{false};

    // Compact block configuration
    static constexpr uint64_t CMPCTBLOCK_VERSION = 1;
    static constexpr size_t MAX_CMPCT_RECONSTRUCTION = 10;

    std::atomic<bool> m_initialized{false};
};

} // namespace node

#endif // INTCOIN_NODE_NETPROCESSING_H
