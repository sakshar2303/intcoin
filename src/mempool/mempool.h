// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_MEMPOOL_MEMPOOL_H
#define INTCOIN_MEMPOOL_MEMPOOL_H

#include <consensus/amount.h>
#include <primitives/transaction.h>
#include <primitives/uint256.h>

#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <unordered_map>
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
    size_t GetTxSize() const;
    size_t GetTxWeight() const;

    // Fee information
    CAmount GetFee() const { return m_fee; }
    CAmount GetModifiedFee() const { return m_modified_fee; }
    double GetFeeRate() const;  // Fee per byte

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
 * Mempool statistics.
 */
struct MempoolStats {
    size_t tx_count{0};
    size_t bytes{0};
    size_t usage{0};  // Memory usage
    CAmount total_fee{0};
    double min_fee_rate{0};
    int64_t oldest_time{0};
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

    // RBF support
    bool IsRBFOptIn(const CTransaction& tx) const;
    std::vector<uint256> GetConflictingTxs(const CTransaction& tx) const;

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
};

/**
 * Check if a transaction signals RBF (BIP 125).
 *
 * A transaction signals RBF if any input has nSequence < 0xfffffffe.
 */
bool SignalsOptInRBF(const CTransaction& tx);

} // namespace mempool

#endif // INTCOIN_MEMPOOL_MEMPOOL_H
