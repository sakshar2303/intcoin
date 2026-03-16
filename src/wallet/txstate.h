// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_WALLET_TXSTATE_H
#define INTCOIN_WALLET_TXSTATE_H

#include <primitives/transaction.h>
#include <primitives/uint256.h>

#include <chrono>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <vector>

namespace wallet {

/**
 * Transaction state in the wallet/mempool/chain lifecycle.
 */
enum class TxState {
    CREATED,        // Created locally, not yet broadcast
    UNCONFIRMED,    // In mempool, awaiting confirmation
    CONFIRMED,      // In a block, < FINALITY_DEPTH confirmations
    FINAL,          // Deeply confirmed (>= FINALITY_DEPTH confirmations)
    CONFLICTED,     // Double-spent by another transaction
    ABANDONED,      // Manually abandoned by user
    REPLACED,       // Replaced via RBF
};

/**
 * Reason for state transition.
 */
enum class TxStateReason {
    NONE,
    BROADCAST,          // Transaction was broadcast to network
    MEMPOOL_ACCEPT,     // Accepted into mempool
    MEMPOOL_REJECT,     // Rejected from mempool
    BLOCK_CONFIRMED,    // Included in a block
    BLOCK_DISCONNECTED, // Block was disconnected (reorg)
    DEPTH_REACHED,      // Reached finality depth
    CONFLICT_DETECTED,  // Conflicting tx confirmed
    USER_ABANDONED,     // User marked as abandoned
    RBF_REPLACED,       // Replaced by higher-fee tx
    EXPIRY,             // Expired from mempool
};

/**
 * State transition event.
 */
struct TxStateTransition {
    TxState from_state;
    TxState to_state;
    TxStateReason reason;
    int64_t timestamp;           // Unix timestamp
    std::optional<int> height;   // Block height (if applicable)
    std::optional<uint256> block_hash;  // Block hash (if confirmed)
    std::optional<uint256> replacing_txid;  // If replaced, the replacement tx
};

/**
 * Complete transaction state record.
 */
struct TxStateInfo {
    uint256 txid;
    TxState state{TxState::CREATED};
    int64_t created_time{0};     // When transaction was created
    int64_t broadcast_time{0};   // When first broadcast
    int64_t confirm_time{0};     // When first confirmed
    int confirmations{0};        // Current confirmation count
    int block_height{-1};        // Block height (-1 if unconfirmed)
    uint256 block_hash;          // Block hash (null if unconfirmed)

    // RBF tracking
    std::vector<uint256> replaced_by;  // Txids that replaced this one
    std::vector<uint256> replaces;     // Txids this transaction replaced

    // State history
    std::vector<TxStateTransition> history;

    bool IsConfirmed() const { return state == TxState::CONFIRMED || state == TxState::FINAL; }
    bool IsFinal() const { return state == TxState::FINAL; }
    bool IsInMempool() const { return state == TxState::UNCONFIRMED; }
    bool IsAbandoned() const { return state == TxState::ABANDONED; }
    bool WasReplaced() const { return state == TxState::REPLACED || !replaced_by.empty(); }
};

/**
 * Callback types for state change notifications.
 */
using TxStateCallback = std::function<void(const uint256& txid, TxState oldState, TxState newState, TxStateReason reason)>;
using TxFinalityCallback = std::function<void(const uint256& txid, int confirmations)>;
using TxConflictCallback = std::function<void(const uint256& txid, const uint256& conflicting_txid)>;

/**
 * Default finality depth (number of confirmations for "final" status).
 * 6 is the traditional Bitcoin standard for large transactions.
 */
static constexpr int DEFAULT_FINALITY_DEPTH = 6;

/**
 * Transaction State Manager
 *
 * Tracks the complete lifecycle of transactions from creation to finality.
 * Provides notifications for state changes, RBF replacements, and finality.
 */
class TxStateManager {
public:
    explicit TxStateManager(int finality_depth = DEFAULT_FINALITY_DEPTH)
        : m_finality_depth(finality_depth) {}

    // ==========================================================================
    // State Management
    // ==========================================================================

    /**
     * Register a new transaction in CREATED state.
     */
    void RegisterTransaction(const uint256& txid);

    /**
     * Update transaction state with reason.
     */
    bool UpdateState(const uint256& txid, TxState new_state, TxStateReason reason);

    /**
     * Mark transaction as broadcast to network.
     */
    bool MarkBroadcast(const uint256& txid);

    /**
     * Mark transaction as accepted into mempool.
     */
    bool MarkInMempool(const uint256& txid);

    /**
     * Mark transaction as confirmed in a block.
     */
    bool MarkConfirmed(const uint256& txid, int height, const uint256& block_hash);

    /**
     * Update confirmation count (call on new blocks).
     * Returns true if state changed to FINAL.
     */
    bool UpdateConfirmations(const uint256& txid, int new_confirmations);

    /**
     * Mark transaction as conflicted/double-spent.
     */
    bool MarkConflicted(const uint256& txid, const uint256& conflicting_txid);

    /**
     * Mark transaction as replaced via RBF.
     */
    bool MarkReplaced(const uint256& txid, const uint256& replacement_txid);

    /**
     * Mark transaction as abandoned by user.
     */
    bool MarkAbandoned(const uint256& txid);

    /**
     * Handle block disconnection (reorg).
     * Returns transactions that need to be re-evaluated.
     */
    std::vector<uint256> HandleBlockDisconnect(const uint256& block_hash);

    // ==========================================================================
    // Query Interface
    // ==========================================================================

    /**
     * Get state info for a transaction.
     */
    std::optional<TxStateInfo> GetStateInfo(const uint256& txid) const;

    /**
     * Get current state of a transaction.
     */
    std::optional<TxState> GetState(const uint256& txid) const;

    /**
     * Check if transaction is tracked.
     */
    bool IsTracked(const uint256& txid) const;

    /**
     * Get all transactions in a given state.
     */
    std::vector<uint256> GetTransactionsByState(TxState state) const;

    /**
     * Get transactions awaiting finality (CONFIRMED but not FINAL).
     */
    std::vector<uint256> GetPendingFinality() const;

    /**
     * Get unconfirmed transactions.
     */
    std::vector<uint256> GetUnconfirmed() const;

    /**
     * Get the complete RBF replacement chain for a transaction.
     * Returns [original, replacement1, replacement2, ...] including the queried tx.
     */
    std::vector<uint256> GetReplacementChain(const uint256& txid) const;

    // ==========================================================================
    // Callback Registration
    // ==========================================================================

    /**
     * Register callback for any state change.
     */
    void SetStateCallback(TxStateCallback callback);

    /**
     * Register callback for finality reached.
     */
    void SetFinalityCallback(TxFinalityCallback callback);

    /**
     * Register callback for conflict detection.
     */
    void SetConflictCallback(TxConflictCallback callback);

    // ==========================================================================
    // Bulk Operations
    // ==========================================================================

    /**
     * Process all tracked transactions after a new block.
     * Updates confirmation counts and triggers finality callbacks.
     *
     * @param current_height Current chain height
     */
    void ProcessNewBlock(int current_height);

    /**
     * Remove old abandoned/conflicted transactions.
     *
     * @param max_age Maximum age in seconds to keep abandoned/conflicted txs
     * @return Number of transactions pruned
     */
    size_t PruneOldTransactions(int64_t max_age = 86400 * 30); // 30 days default

    /**
     * Get statistics about tracked transactions.
     */
    struct Stats {
        size_t total{0};
        size_t created{0};
        size_t unconfirmed{0};
        size_t confirmed{0};
        size_t final{0};
        size_t conflicted{0};
        size_t abandoned{0};
        size_t replaced{0};
    };
    Stats GetStats() const;

private:
    void RecordTransition(TxStateInfo& info, TxState from, TxState to,
                          TxStateReason reason, std::optional<int> height = std::nullopt,
                          std::optional<uint256> block_hash = std::nullopt);
    void NotifyStateChange(const uint256& txid, TxState oldState, TxState newState, TxStateReason reason);

    mutable std::mutex m_mutex;
    std::map<uint256, TxStateInfo> m_states;
    int m_finality_depth;

    // Callbacks
    TxStateCallback m_state_callback;
    TxFinalityCallback m_finality_callback;
    TxConflictCallback m_conflict_callback;
};

/**
 * Convert TxState to string for display/logging.
 */
const char* TxStateToString(TxState state);

/**
 * Convert TxStateReason to string for display/logging.
 */
const char* TxStateReasonToString(TxStateReason reason);

} // namespace wallet

#endif // INTCOIN_WALLET_TXSTATE_H
