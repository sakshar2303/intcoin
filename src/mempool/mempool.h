// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_MEMPOOL_MEMPOOL_H
#define INTCOIN_MEMPOOL_MEMPOOL_H

#include <consensus/amount.h>
#include <primitives/transaction.h>
#include <primitives/uint256.h>

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace mempool {

/**
 * Hash function for uint256 to use with unordered containers.
 */
struct Uint256Hasher {
    size_t operator()(const uint256& hash) const {
        // Use first 8 bytes as the hash (good enough distribution)
        return *reinterpret_cast<const size_t*>(hash.begin());
    }
};

/**
 * Memory pool entry - wraps a transaction with metadata.
 */
class MempoolEntry {
public:
    MempoolEntry(CTransactionRef tx, CAmount fee, int64_t time, uint32_t height);

    // Transaction
    const CTransactionRef& GetTx() const { return m_tx; }
    const uint256& GetTxId() const { return m_tx->GetHash(); }
    size_t GetTxSize() const { return m_txSize; }  // Cached for performance
    size_t GetTxWeight() const { return m_txSize * 4; }  // No witness discount in post-quantum

    // Fee information
    CAmount GetFee() const { return m_fee; }
    CAmount GetModifiedFee() const { return m_modified_fee; }
    double GetFeeRate() const { return m_feeRate; }  // Cached for performance

    // For fee bumping (RBF)
    void UpdateFee(CAmount delta);

    // Timing
    int64_t GetTime() const { return m_time; }
    uint32_t GetHeight() const { return m_height; }

    // Ancestor/descendant tracking
    void AddParent(const MempoolEntry* parent);
    void AddChild(const MempoolEntry* child);
    void RemoveParent(const MempoolEntry* parent);
    void RemoveChild(const MempoolEntry* child);

    const std::set<const MempoolEntry*>& GetParents() const { return m_parents; }
    const std::set<const MempoolEntry*>& GetChildren() const { return m_children; }

    // Ancestor stats (includes self)
    size_t GetAncestorCount() const { return m_ancestor_count; }
    size_t GetAncestorSize() const { return m_ancestor_size; }
    CAmount GetAncestorFee() const { return m_ancestor_fee; }

    // Descendant stats (includes self)
    size_t GetDescendantCount() const { return m_descendant_count; }
    size_t GetDescendantSize() const { return m_descendant_size; }
    CAmount GetDescendantFee() const { return m_descendant_fee; }

    void UpdateAncestorState(int64_t count_delta, int64_t size_delta, CAmount fee_delta);
    void UpdateDescendantState(int64_t count_delta, int64_t size_delta, CAmount fee_delta);

private:
    CTransactionRef m_tx;
    CAmount m_fee;
    CAmount m_modified_fee;  // For fee bumping
    int64_t m_time;          // Entry time (seconds since epoch)
    uint32_t m_height;       // Height when added

    // Cached values for performance (computed once at construction)
    size_t m_txSize{0};      // Serialized transaction size
    double m_feeRate{0};     // Fee per byte (updated when fee changes)

    // Ancestor/descendant links
    std::set<const MempoolEntry*> m_parents;
    std::set<const MempoolEntry*> m_children;

    // Cached stats
    size_t m_ancestor_count{1};
    size_t m_ancestor_size{0};
    CAmount m_ancestor_fee{0};
    size_t m_descendant_count{1};
    size_t m_descendant_size{0};
    CAmount m_descendant_fee{0};
};

/**
 * Compare entries by fee rate (descending).
 */
struct CompareFeeRate {
    bool operator()(const MempoolEntry* a, const MempoolEntry* b) const;
};

/**
 * Compare entries by ancestor fee rate (for mining).
 */
struct CompareAncestorFeeRate {
    bool operator()(const MempoolEntry* a, const MempoolEntry* b) const;
};

/**
 * Mempool removal reasons.
 */
enum class MempoolRemovalReason {
    UNKNOWN,      // Unknown reason
    EXPIRY,       // Expired due to time limit
    SIZELIMIT,    // Removed for size limit
    REORG,        // Removed for reorg
    BLOCK,        // Included in a block
    CONFLICT,     // Conflicts with another tx
    REPLACED,     // Replaced by RBF
};

/**
 * Mempool limits.
 */
struct MempoolLimits {
    size_t max_size{300 * 1024 * 1024};  // 300 MB
    int64_t expiry_time{336 * 3600};     // 14 days in seconds
    size_t max_ancestors{25};
    size_t max_descendants{25};
    size_t max_ancestor_size{101 * 1024};   // 101 KB
    size_t max_descendant_size{101 * 1024}; // 101 KB
};

/**
 * Fee rate histogram bucket.
 *
 * Tracks transactions in a fee rate range for fee estimation.
 */
struct FeeHistogramBucket {
    double min_fee_rate{0};   // Lower bound (int/vB)
    double max_fee_rate{0};   // Upper bound (int/vB)
    size_t tx_count{0};       // Number of transactions
    size_t total_bytes{0};    // Total size in bytes
    CAmount total_fees{0};    // Total fees
};

/**
 * Fee rate histogram for mempool analysis.
 *
 * Provides a snapshot of the fee rate distribution in the mempool,
 * useful for fee estimation and analysis.
 */
struct FeeHistogram {
    static constexpr size_t NUM_BUCKETS = 20;

    std::vector<FeeHistogramBucket> buckets;

    // Summary statistics
    double min_fee_rate{0};
    double max_fee_rate{0};
    double median_fee_rate{0};
    double avg_fee_rate{0};
};

/**
 * Fee estimate result.
 */
struct FeeEstimate {
    double fee_rate{0};       // Estimated fee rate (int/vB)
    int conf_target{0};       // Confirmation target in blocks
    bool found{false};        // Whether estimation succeeded
    std::string error;        // Error message if failed
};

/**
 * Confirmed transaction record for fee estimation.
 *
 * Tracks how long transactions took to confirm to improve
 * future fee estimates.
 */
struct ConfirmedTxRecord {
    uint256 txid;
    double fee_rate;           // Fee rate when entered mempool
    int64_t entry_time;        // Time when entered mempool
    int64_t confirm_time;      // Time when confirmed
    uint32_t entry_height;     // Height when entered mempool
    uint32_t confirm_height;   // Height when confirmed
    int blocks_to_confirm;     // Blocks waited
};

/**
 * Mempool statistics.
 */
struct MempoolStats {
    size_t tx_count{0};
    size_t bytes{0};
    size_t usage{0};  // Memory usage
    CAmount total_fee{0};
    double min_fee_rate{0};
    int64_t oldest_time{0};

    // Fee statistics
    double avg_fee_rate{0};
    double median_fee_rate{0};
    double percentile_10_fee_rate{0};
    double percentile_90_fee_rate{0};
};

/**
 * Transaction memory pool.
 *
 * Stores pending transactions waiting to be included in blocks.
 * Features:
 * - Fee rate sorting for mining priority
 * - RBF (Replace-by-Fee) support
 * - Ancestor/descendant tracking for package handling
 * - Size and time limits with eviction
 */
class Mempool {
public:
    using TxAddedCallback = std::function<void(const CTransactionRef&)>;
    using TxRemovedCallback = std::function<void(const CTransactionRef&, MempoolRemovalReason)>;

    explicit Mempool(const MempoolLimits& limits = {});
    ~Mempool();

    // Non-copyable
    Mempool(const Mempool&) = delete;
    Mempool& operator=(const Mempool&) = delete;

    /**
     * Add a transaction to the mempool.
     *
     * @param tx Transaction to add
     * @param fee Transaction fee
     * @param height Current chain height
     * @param bypass_limits Skip size/ancestor limits (for testing)
     * @return true if added successfully
     */
    bool AddTx(const CTransactionRef& tx, CAmount fee, uint32_t height, bool bypass_limits = false);

    /**
     * Remove a transaction from the mempool.
     *
     * @param txid Transaction ID to remove
     * @param reason Removal reason
     * @param remove_descendants Also remove descendants
     */
    void RemoveTx(const uint256& txid, MempoolRemovalReason reason, bool remove_descendants = true);

    /**
     * Remove transactions that conflict with a block.
     */
    void RemoveForBlock(const std::vector<CTransactionRef>& txs);

    /**
     * Check if a transaction is in the mempool.
     */
    bool Exists(const uint256& txid) const;

    /**
     * Get a transaction from the mempool.
     */
    CTransactionRef Get(const uint256& txid) const;

    /**
     * Get mempool entry for a transaction.
     */
    const MempoolEntry* GetEntry(const uint256& txid) const;

    /**
     * Check if any inputs of this transaction are spent in the mempool.
     */
    bool HasConflict(const CTransaction& tx) const;

    /**
     * Get transactions sorted by fee rate for mining.
     *
     * @param max_count Maximum number of transactions
     * @param max_size Maximum total size in bytes
     * @return Sorted transactions
     */
    std::vector<CTransactionRef> GetSortedTxs(size_t max_count = 0, size_t max_size = 0) const;

    /**
     * Get transactions sorted by ancestor fee rate (better for mining).
     */
    std::vector<CTransactionRef> GetBlockTemplate(size_t max_size) const;

    /**
     * Get all transaction IDs in the mempool.
     *
     * Used for MEMPOOL message response to send INV of all known transactions.
     * Sorted by entry time (oldest first).
     *
     * @param max_count Maximum number of txids to return (0 = all)
     * @return Vector of transaction IDs
     */
    std::vector<uint256> GetAllTxIds(size_t max_count = 0) const;

    // Statistics
    size_t Size() const;
    size_t Bytes() const;
    size_t Usage() const;
    MempoolStats GetStats() const;

    // Limits
    const MempoolLimits& GetLimits() const { return m_limits; }
    void SetLimits(const MempoolLimits& limits);

    // Eviction
    void LimitSize();
    void ExpireTxs(int64_t current_time);

    // Callbacks
    void SetTxAddedCallback(TxAddedCallback cb) { m_on_tx_added = std::move(cb); }
    void SetTxRemovedCallback(TxRemovedCallback cb) { m_on_tx_removed = std::move(cb); }

    // Clear all transactions
    void Clear();

    /**
     * Get the mempool sequence number.
     *
     * Incremented each time a transaction is added or removed. Used by
     * getblocktemplate longpolling to detect mempool changes.
     */
    uint64_t GetSequence() const { return m_sequence.load(std::memory_order_relaxed); }

    /**
     * Wait for the mempool sequence to change.
     *
     * Blocks until the sequence number exceeds the given value or the
     * timeout expires.
     *
     * @param current_sequence Sequence to wait past
     * @param timeout Maximum time to wait
     * @return true if sequence changed, false on timeout
     */
    bool WaitForSequenceChange(uint64_t current_sequence, std::chrono::milliseconds timeout) const;

    // RBF support
    bool IsRBFOptIn(const CTransaction& tx) const;
    std::vector<uint256> GetConflictingTxs(const CTransaction& tx) const;

    /**
     * Prioritise a transaction by adjusting its fee delta.
     *
     * This modifies how the transaction is prioritized for inclusion in blocks
     * by adjusting its "effective" fee without actually changing the transaction.
     *
     * Used by miners to:
     * - Boost priority of specific transactions (positive delta)
     * - Deprioritize specific transactions (negative delta)
     * - Accept out-of-band payments for priority
     *
     * If the transaction is not yet in the mempool, the delta is stored and
     * will be applied when the transaction enters.
     *
     * @param txid Transaction ID to prioritise
     * @param fee_delta Fee delta in base units (can be negative)
     * @return true (always succeeds - delta stored for future tx if needed)
     */
    bool PrioritiseTx(const uint256& txid, CAmount fee_delta);

    /**
     * Get the stored fee delta for a transaction.
     *
     * Returns the cumulative fee delta that has been applied via PrioritiseTx.
     *
     * @param txid Transaction ID
     * @return Fee delta, or 0 if no delta stored
     */
    CAmount GetPriorityDelta(const uint256& txid) const;

    /**
     * Clear all stored priority deltas.
     */
    void ClearPriorityDeltas();

    /**
     * Get the mempool entry spending a given outpoint.
     *
     * @param outpoint The output to check
     * @return Pointer to entry if outpoint is spent in mempool, nullptr otherwise
     */
    const MempoolEntry* GetSpender(const COutPoint& outpoint) const;

    // =========================================================================
    // Fee Estimation
    // =========================================================================

    /**
     * Estimate smart fee for a given confirmation target.
     *
     * Uses mempool state and historical confirmation data to estimate
     * the fee rate needed to confirm within the specified number of blocks.
     *
     * @param conf_target Number of blocks to confirm within (1-1008)
     * @param conservative If true, use conservative (higher) estimate
     * @return Fee estimate result
     */
    FeeEstimate EstimateSmartFee(int conf_target, bool conservative = true) const;

    /**
     * Get fee rate histogram of current mempool state.
     *
     * Returns the distribution of transactions by fee rate, useful for
     * visualization and analysis.
     *
     * @return Fee histogram with configured buckets
     */
    FeeHistogram GetFeeHistogram() const;

    /**
     * Record a transaction confirmation for fee estimation.
     *
     * Called when a mempool transaction is confirmed in a block to
     * update historical data for better fee estimates.
     *
     * @param txid Transaction ID
     * @param confirm_height Block height where confirmed
     */
    void RecordConfirmation(const uint256& txid, uint32_t confirm_height);

    /**
     * Get the minimum fee rate to enter the mempool.
     *
     * When mempool is full, this returns the fee rate of the lowest-fee
     * transaction that would be evicted.
     */
    double GetMinMempoolFeeRate() const;

    /**
     * Get estimated fee rate for immediate inclusion in next block.
     */
    double GetEstimatedNextBlockFeeRate() const;

    // =========================================================================
    // Persistence
    // =========================================================================

    /**
     * Save mempool contents to disk.
     *
     * Saves all transactions with their fees, entry times, and heights.
     * Used for graceful shutdown to preserve mempool across restarts.
     *
     * @param path File path to save to
     * @return true on success, false on error
     */
    bool SaveToDisk(const std::filesystem::path& path) const;

    /**
     * Load mempool contents from disk.
     *
     * Loads previously saved transactions. Transactions that are now
     * invalid (e.g., already confirmed, double-spend) are skipped.
     *
     * @param path File path to load from
     * @param current_height Current chain height for validation
     * @return Number of transactions successfully loaded
     */
    size_t LoadFromDisk(const std::filesystem::path& path, uint32_t current_height);

    /**
     * Get the recommended persistence file path.
     *
     * @param datadir Data directory path
     * @return Path to mempool.dat file
     */
    static std::filesystem::path GetDefaultPath(const std::filesystem::path& datadir);

private:
    // Add entry to tracking structures
    void AddToMaps(std::unique_ptr<MempoolEntry> entry);

    // Remove entry from tracking structures
    void RemoveFromMaps(const uint256& txid, MempoolRemovalReason reason);

    // Update ancestor/descendant links
    void UpdateParentsOf(MempoolEntry* entry);
    void UpdateChildrenOf(MempoolEntry* entry);
    void RemoveParentLinksOf(MempoolEntry* entry);
    void RemoveChildLinksOf(MempoolEntry* entry);

    // Check limits
    bool CheckAncestorLimits(const CTransaction& tx, std::string& error) const;
    bool CheckDescendantLimits(const CTransaction& tx, std::string& error) const;

    // Get entries that would be affected by removing tx
    std::set<uint256> GetDescendants(const uint256& txid) const;

    // Main storage: txid -> entry
    std::unordered_map<uint256, std::unique_ptr<MempoolEntry>, Uint256Hasher> m_entries;

    // Index: outpoint -> spending txid
    std::map<COutPoint, uint256> m_outpoint_to_tx;

    // Sorted views
    std::set<const MempoolEntry*, CompareFeeRate> m_by_fee_rate;
    std::set<const MempoolEntry*, CompareAncestorFeeRate> m_by_ancestor_fee;

    // Limits
    MempoolLimits m_limits;

    // Callbacks
    TxAddedCallback m_on_tx_added;
    TxRemovedCallback m_on_tx_removed;

    // Thread safety
    mutable std::mutex m_mutex;

    // Statistics cache
    size_t m_total_bytes{0};
    CAmount m_total_fee{0};

    // Fee estimation data

    // Historical confirmation records (ring buffer, newest at front)
    static constexpr size_t MAX_CONFIRMATION_RECORDS = 1000;
    mutable std::deque<ConfirmedTxRecord> m_confirmation_history;

    // Current block height (updated when blocks are connected)
    uint32_t m_current_height{0};

    // Pending confirmations: txid -> (fee_rate, entry_time, entry_height)
    // Tracks mempool entries that may be confirmed
    struct PendingTxInfo {
        double fee_rate;
        int64_t entry_time;
        uint32_t entry_height;
    };
    std::unordered_map<uint256, PendingTxInfo, Uint256Hasher> m_pending_confirmations;

    // Fee deltas: txid -> cumulative delta
    // Stores priority adjustments for transactions (even if not yet in mempool)
    // Applied when tx enters pool, persisted across restarts
    std::unordered_map<uint256, CAmount, Uint256Hasher> m_fee_deltas;

    // Sequence number: incremented on every add/remove for change detection
    std::atomic<uint64_t> m_sequence{0};
    mutable std::mutex m_sequence_mutex;
    mutable std::condition_variable m_sequence_cv;

    // Fee estimation helpers
    void UpdatePendingConfirmation(const MempoolEntry* entry);
    void RemovePendingConfirmation(const uint256& txid);
    double CalculatePercentileFeeRate(double percentile) const;
    std::vector<double> GetSortedFeeRates() const;
};

/**
 * Check if a transaction signals RBF (BIP 125).
 *
 * A transaction signals RBF if any input has nSequence < 0xfffffffe.
 */
bool SignalsOptInRBF(const CTransaction& tx);

} // namespace mempool

#endif // INTCOIN_MEMPOOL_MEMPOOL_H
