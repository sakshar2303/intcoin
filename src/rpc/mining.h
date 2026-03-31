// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_RPC_MINING_H
#define INTCOIN_RPC_MINING_H

#include <rpc/server.h>
#include <storage/chainstate.h>
#include <mempool/mempool.h>
#include <consensus/params.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <mutex>

namespace rpc {

// Forward declarations
class RPCServer;

/**
 * Mining context for RPC commands.
 */
struct MiningContext {
    storage::ChainStateManager* chainman{nullptr};
    mempool::Mempool* mempool{nullptr};
    Consensus::Params consensusParams;

    // Callback to relay a newly accepted block to peers
    std::function<void(const uint256&)> relayBlockCallback;

    // Callback to notify node of block connection (for wallet, fee estimator, etc.)
    std::function<void(const CBlock&, int)> blockConnectedCallback;

    bool IsValid() const { return chainman != nullptr; }

    /**
     * Notify that the chain tip has changed (new block connected).
     *
     * Called by the node when a new block is accepted. Wakes up any
     * getblocktemplate longpoll waiters.
     */
    void NotifyTipChanged() {
        m_tip_sequence.fetch_add(1, std::memory_order_relaxed);
        m_tip_cv.notify_all();
    }

    /**
     * Wait for a tip change or timeout.
     *
     * @param current_seq Tip sequence at time of last response
     * @param timeout Maximum wait time
     * @return true if tip changed, false on timeout
     */
    bool WaitForTipChange(uint64_t current_seq, std::chrono::milliseconds timeout) const {
        std::unique_lock<std::mutex> lock(m_tip_mutex);
        return m_tip_cv.wait_for(lock, timeout, [&]() {
            return m_tip_sequence.load(std::memory_order_relaxed) > current_seq;
        });
    }

    /** Get current tip sequence number. */
    uint64_t GetTipSequence() const { return m_tip_sequence.load(std::memory_order_relaxed); }

private:
    std::atomic<uint64_t> m_tip_sequence{0};
    mutable std::mutex m_tip_mutex;
    mutable std::condition_variable m_tip_cv;
};

/**
 * Set the mining context for RPC commands.
 */
void SetMiningContext(MiningContext* ctx);

/**
 * Get the mining context.
 */
MiningContext* GetMiningContext();

/**
 * getmininginfo - Get mining-related information.
 *
 * Returns: (object) Mining statistics
 */
JSONValue getmininginfo(const JSONRPCRequest& request);

/**
 * getnetworkhashps - Get estimated network hash rate.
 *
 * Arguments:
 *   1. nblocks     (number, optional) Number of blocks to average (default: 120)
 *   2. height      (number, optional) Height to estimate at (default: -1 = current)
 *
 * Returns: (number) Hashes per second
 */
JSONValue getnetworkhashps(const JSONRPCRequest& request);

/**
 * getblocktemplate - Get block template for mining.
 *
 * Arguments:
 *   1. template_request (object, optional) Template request parameters
 *
 * Returns: (object) Block template
 */
JSONValue getblocktemplate(const JSONRPCRequest& request);

/**
 * submitblock - Submit a mined block.
 *
 * Arguments:
 *   1. hexdata     (string, required) Block data in hex
 *   2. dummy       (string, optional) Unused
 *
 * Returns: (null|string) null if accepted, error string otherwise
 */
JSONValue submitblock(const JSONRPCRequest& request);

/**
 * submitheader - Submit a block header.
 *
 * Arguments:
 *   1. hexdata     (string, required) Block header in hex
 *
 * Returns: (null|string) null if accepted, error string otherwise
 */
JSONValue submitheader(const JSONRPCRequest& request);

/**
 * generatetoaddress - Generate blocks to an address (regtest only).
 *
 * Arguments:
 *   1. nblocks     (number, required) Number of blocks to generate
 *   2. address     (string, required) Address to send rewards to
 *   3. maxtries    (number, optional) Maximum nonces to try (default: 1000000)
 *
 * Returns: (array) Array of block hashes
 */
JSONValue generatetoaddress(const JSONRPCRequest& request);

/**
 * generateblock - Generate a block with specific transactions.
 *
 * Arguments:
 *   1. output      (object, required) {address: amount} or {data: hex}
 *   2. transactions (array, required) Array of hex-encoded transactions
 *
 * Returns: (object) Block hash and hex
 */
JSONValue generateblock(const JSONRPCRequest& request);

/**
 * prioritisetransaction - Accept a mining priority change.
 *
 * Arguments:
 *   1. txid        (string, required) Transaction ID
 *   2. dummy       (number, optional) Unused (for RPC compatibility)
 *   3. fee_delta   (number, required) Fee delta in base units
 *
 * Returns: (bool) true
 */
JSONValue prioritisetransaction(const JSONRPCRequest& request);

/**
 * Register mining RPC commands with the server.
 */
void RegisterMiningRPCCommands(RPCServer& server);

} // namespace rpc

#endif // INTCOIN_RPC_MINING_H
