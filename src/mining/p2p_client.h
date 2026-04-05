// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_MINING_P2P_CLIENT_H
#define INTCOIN_MINING_P2P_CLIENT_H

#include <net/netaddress.h>
#include <net/netmessage.h>
#include <net/protocol.h>
#include <net/transport.h>
#include <primitives/block.h>
#include <primitives/uint256.h>
#include <script/script.h>

#include <atomic>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace mining {

/**
 * P2P connection state.
 */
enum class P2PState {
    DISCONNECTED,
    CONNECTING,
    VERSION_SENT,
    VERACK_RECEIVED,
    CONNECTED,
    SYNCING_HEADERS,
    READY,
    FAILED  // Note: Can't use ERROR - conflicts with Windows macro
};

/**
 * Convert state to string.
 */
std::string P2PStateToString(P2PState state);

/**
 * P2P client configuration.
 */
struct P2PClientConfig {
    std::string host;
    uint16_t port{2210};
    bool testnet{false};
    // Note: V2 (post-quantum encrypted) transport is always used
    int32_t startingHeight{0};
    std::string userAgent{"/INTcoin-Miner:1.0.0/"};
};

/**
 * Callback for new tip notification.
 */
using NewTipCallback = std::function<void(const CBlockHeader& header, int32_t height)>;

/**
 * Callback for block accepted notification.
 */
using BlockAcceptedCallback = std::function<void(const uint256& hash, bool accepted)>;

/**
 * P2P client for standalone miner.
 *
 * Provides minimal P2P functionality needed for mining:
 * - Connect to a single peer
 * - Sync block headers
 * - Receive new block announcements
 * - Submit mined blocks
 *
 * This is a lightweight alternative to running a full node.
 */
class P2PClient {
public:
    /**
     * Create a P2P client.
     *
     * @param config  Client configuration
     */
    explicit P2PClient(const P2PClientConfig& config);

    ~P2PClient();

    // Non-copyable
    P2PClient(const P2PClient&) = delete;
    P2PClient& operator=(const P2PClient&) = delete;

    /**
     * Connect to peer.
     *
     * @return true if connection initiated successfully
     */
    bool Connect();

    /**
     * Disconnect from peer.
     */
    void Disconnect();

    /**
     * Check if connected.
     */
    bool IsConnected() const;

    /**
     * Check if ready for mining (headers synced).
     */
    bool IsReady() const;

    /**
     * Get current connection state.
     */
    P2PState GetState() const;

    /**
     * Get the best known block header.
     */
    std::optional<CBlockHeader> GetBestHeader() const;

    /**
     * Get the best known block height.
     */
    int32_t GetBestHeight() const;

    /**
     * Get the best known block hash.
     */
    uint256 GetBestBlockHash() const;

    /**
     * Get the current tip's difficulty bits.
     * Note: This returns the tip's nBits, not the next block's required difficulty.
     * Use GetNextWorkRequired() for mining.
     */
    uint32_t GetCurrentBits() const;

    /**
     * Get the required difficulty for the next block.
     * Uses Digishield difficulty adjustment algorithm.
     */
    uint32_t GetNextWorkRequired() const;

    /**
     * Get header at a specific height.
     * Returns nullopt if the header is not available (evicted or out of range).
     */
    std::optional<CBlockHeader> GetHeaderByHeight(int32_t height) const;

    /**
     * Submit a mined block.
     *
     * @param block  The block to submit
     * @return true if block was sent successfully
     */
    bool SubmitBlock(const CBlock& block);

    /**
     * Set callback for new tip notifications.
     */
    void SetNewTipCallback(NewTipCallback callback);

    /**
     * Set callback for block accepted notifications.
     */
    void SetBlockAcceptedCallback(BlockAcceptedCallback callback);

    /**
     * Request header sync from genesis.
     */
    void RequestHeaders();

    /**
     * Get peer info string.
     */
    std::string GetPeerInfo() const;

    /**
     * Get last error message.
     */
    std::string GetLastError() const;

    /**
     * Check if client is configured for testnet.
     */
    bool IsTestnet() const { return m_config.testnet; }

    /**
     * Process pending I/O (call regularly).
     */
    void ProcessIO();

private:
    P2PClientConfig m_config;

    // Socket
    int m_socket{-1};

    // Transport (V1 or V2)
    std::unique_ptr<net::ITransport> m_transport;

    // State
    std::atomic<P2PState> m_state{P2PState::DISCONNECTED};
    mutable std::mutex m_mutex;

    // Chain state
    std::vector<CBlockHeader> m_headers;
    int32_t m_bestHeight{0};
    uint256 m_bestBlockHash;

    // Pending blocks we submitted
    std::vector<uint256> m_pendingBlocks;

    // Callbacks
    NewTipCallback m_newTipCallback;
    BlockAcceptedCallback m_blockAcceptedCallback;

    // Error handling
    std::string m_lastError;

    // Network parameters
    std::array<uint8_t, 4> m_magic;
    uint64_t m_localNonce{0};

    // Receive buffer
    std::vector<uint8_t> m_recvBuffer;
    static constexpr size_t RECV_BUFFER_SIZE = 64 * 1024;

    // SECURITY: Maximum headers to store to prevent memory exhaustion attacks.
    // A malicious peer could send unlimited headers to consume memory.
    // 50,000 headers at ~80 bytes each = ~4MB, reasonable for a lightweight client.
    static constexpr size_t MAX_STORED_HEADERS = 50000;

    // Internal methods
    bool CreateSocket();
    void CloseSocket();
    bool SendRaw(const std::vector<uint8_t>& data);
    bool RecvRaw(std::vector<uint8_t>& data);

    bool SendNetMessage(const net::CNetMessage& msg);
    std::optional<net::CNetMessage> RecvMessage();

    void SendVersion();
    void SendVerack();
    void SendGetHeaders(const std::vector<uint256>& locator, const uint256& hashStop);
    void SendInv(const std::vector<net::CInv>& inv);
    void SendBlock(const CBlock& block);
    void SendPong(uint64_t nonce);

    void HandleMessage(const net::CNetMessage& msg);
    void HandleVersion(const std::vector<uint8_t>& payload);
    void HandleVerack();
    void HandleHeaders(const std::vector<uint8_t>& payload);
    void HandleInv(const std::vector<uint8_t>& payload);
    void HandlePing(const std::vector<uint8_t>& payload);
    void HandleReject(const std::vector<uint8_t>& payload);

    std::vector<uint256> GetBlockLocator() const;
    void SetError(const std::string& error);
};

/**
 * P2P-based block template for mining.
 *
 * Constructs a minimal block template from header chain.
 */
struct P2PBlockTemplate {
    CBlockHeader header;
    CTransactionRef coinbaseTx;
    int32_t height{0};
    uint32_t nBits{0};

    /**
     * Check if template is valid for mining.
     */
    bool IsValid() const {
        return height > 0 && nBits != 0;
    }
};

/**
 * Create a block template from P2P client state.
 *
 * @param client         P2P client with synced headers
 * @param coinbaseScript Script for coinbase output
 * @param coinbaseMsg    Optional coinbase message
 * @return Block template, or nullopt on error
 */
std::optional<P2PBlockTemplate> CreateP2PBlockTemplate(
    const P2PClient& client,
    const CScript& coinbaseScript,
    const std::string& coinbaseMsg = "");

} // namespace mining

#endif // INTCOIN_MINING_P2P_CLIENT_H
