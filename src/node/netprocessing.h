// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_NODE_NETPROCESSING_H
#define INTCOIN_NODE_NETPROCESSING_H

#include <consensus/params.h>
#include <mempool/mempool.h>
#include <net/connman.h>
#include <net/peer.h>
#include <net/protocol.h>
#include <primitives/block.h>
#include <primitives/transaction.h>
#include <storage/chainstate.h>
#include <sync/syncman.h>

#include <atomic>
#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <vector>

namespace node {

/**
 * Peer state for net processing.
 */
struct PeerState {
    uint64_t peerId{0};
    int startingHeight{0};
    uint256 bestKnownBlock;

    // What we know they have
    std::set<uint256> knownTxs;
    std::set<uint256> knownBlocks;

    // What we've requested
    std::set<uint256> requestedTxs;
    std::set<uint256> requestedBlocks;

    // Timing
    std::chrono::steady_clock::time_point lastSend;
    std::chrono::steady_clock::time_point lastRecv;
    std::chrono::steady_clock::time_point lastPing;

    // State flags
    bool fClient{false};           // Only wants headers
    bool fPreferHeaders{false};    // Prefers headers over inv
    bool fSyncHeaders{false};      // Currently syncing headers from this peer

    // Performance
    int64_t nPingUsecTime{0};
    int nMisbehavior{0};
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
     * Remove a peer.
     */
    void FinalizeNode(uint64_t peerId);

    /**
     * Relay a transaction to peers.
     */
    void RelayTransaction(const uint256& txid);

    /**
     * Relay a block to peers.
     */
    void RelayBlock(const uint256& blockHash);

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
    bool ProcessAddrMessage(uint64_t peerId, const std::vector<uint8_t>& payload);
    bool ProcessMemPoolMessage(uint64_t peerId);
    bool ProcessSendHeadersMessage(uint64_t peerId);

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

    // Helper functions
    PeerState* GetPeerState(uint64_t peerId);
    const PeerState* GetPeerState(uint64_t peerId) const;
    void MarkBlockAsReceived(uint64_t peerId, const uint256& hash);
    void MarkTxAsReceived(uint64_t peerId, const uint256& hash);
    bool AlreadyHaveBlock(const uint256& hash) const;
    bool AlreadyHaveTx(const uint256& hash) const;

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
    std::mutex m_relayMutex;
    std::set<uint256> m_txsToRelay;
    std::set<uint256> m_blocksToRelay;

    // Configuration
    static constexpr int MISBEHAVIOR_THRESHOLD = 100;
    static constexpr size_t MAX_INV_ITEMS = 50000;
    static constexpr size_t MAX_HEADERS_RESULTS = 2000;

    bool m_initialized{false};
};

} // namespace node

#endif // INTCOIN_NODE_NETPROCESSING_H
