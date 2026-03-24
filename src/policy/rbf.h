// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_POLICY_RBF_H
#define INTCOIN_POLICY_RBF_H

/**
 * Replace-by-Fee (RBF) policy implementation per BIP125.
 *
 * BIP125 defines opt-in Replace-by-Fee semantics:
 * 1. Original transaction signals replaceability via nSequence < 0xfffffffe
 * 2. Replacement spends at least one of the same inputs
 * 3. Replacement pays higher absolute fee than original + descendants
 * 4. Replacement pays for its own bandwidth at relay fee rate
 * 5. Replacement does not evict more than 100 transactions
 *
 * Reference: https://github.com/bitcoin/bips/blob/master/bip-0125.mediawiki
 *
 * Additionally, this module implements feerate diagram analysis for more
 * accurate RBF evaluation of transaction packages. A feerate diagram plots
 * cumulative size vs cumulative fee for a set of transactions sorted by
 * feerate descending. A replacement is valid if its diagram is strictly
 * better (higher fee at every size point) than the original.
 */

#include <consensus/amount.h>
#include <primitives/transaction.h>
#include <primitives/uint256.h>

#include <algorithm>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace mempool {
class Mempool;
class MempoolEntry;
}

namespace policy {

/**
 * Maximum number of transactions that can be replaced by a single
 * replacement transaction. This limits the computational cost of
 * evaluating replacements and prevents DoS attacks.
 *
 * Per BIP125 rule 5.
 */
static constexpr size_t MAX_REPLACEMENT_CANDIDATES = 100;

/**
 * RBF transaction state.
 *
 * Indicates whether a transaction signals replaceability and its
 * current state in the mempool.
 */
enum class RBFTransactionState {
    /**
     * Unable to determine RBF state.
     * Transaction not found in mempool or other error.
     */
    UNKNOWN,

    /**
     * Transaction signals BIP125 replaceability.
     * Either directly (sequence < 0xfffffffe) or inherited from
     * an unconfirmed parent that signals replaceability.
     */
    REPLACEABLE_BIP125,

    /**
     * Transaction does not signal replaceability.
     * All inputs have sequence >= 0xfffffffe and no unconfirmed
     * parent signals replaceability.
     */
    FINAL
};

/**
 * Error types for feerate diagram checks.
 *
 * When comparing the feerate diagram of mempool states before and
 * after a replacement, these errors indicate why the check failed.
 */
enum class DiagramCheckError {
    /**
     * Unable to calculate the feerate diagram.
     * This can happen when transaction packages are too complex
     * or cluster linearization fails.
     */
    UNCALCULABLE,

    /**
     * Feerate diagram check failed.
     * The replacement does not improve the mempool feerate at all
     * points in the diagram.
     */
    FAILURE
};

/**
 * Check if a transaction signals RBF opt-in per BIP125.
 *
 * A transaction signals RBF if:
 * 1. Any input has nSequence < 0xfffffffe (direct signal), OR
 * 2. Any unconfirmed parent in the mempool signals RBF (inherited)
 *
 * Note: This checks both direct and inherited RBF status. For checking
 * only the transaction's own signals, use IsRBFOptInEmptyMempool().
 *
 * @param tx Transaction to check
 * @param mempool Mempool to check for unconfirmed parents
 * @return RBFTransactionState indicating replaceability
 */
RBFTransactionState IsRBFOptIn(const CTransaction& tx, const mempool::Mempool& mempool);

/**
 * Check if a transaction signals RBF based only on its sequence numbers.
 *
 * This does not check inherited RBF status from parents. Use this when
 * the mempool is not available or for checking the transaction in isolation.
 *
 * Per BIP125, a transaction signals RBF if any input has nSequence < 0xfffffffe.
 * Note: 0xfffffffe (MAX - 1) enables relative time locks but does NOT signal RBF.
 *       0xffffffff (MAX) is final and does NOT signal RBF.
 *
 * @param tx Transaction to check
 * @return true if any input has sequence < 0xfffffffe
 */
bool IsRBFOptInEmptyMempool(const CTransaction& tx);

/**
 * Result of GetEntriesForConflicts.
 */
struct ConflictingEntries {
    /** All descendant entries of conflicting transactions (including the conflicts themselves) */
    std::set<const mempool::MempoolEntry*> all_conflicts;

    /** Total size of all conflicting entries */
    size_t total_size{0};

    /** Total fees of all conflicting entries */
    CAmount total_fees{0};

    /** Number of original conflicting transactions (not counting descendants) */
    size_t direct_conflict_count{0};
};

/**
 * Get all mempool entries that would be evicted by a replacement.
 *
 * For each transaction that the replacement conflicts with, this
 * collects all descendants (which must also be removed).
 *
 * Per BIP125 rule 5, fails if total count exceeds MAX_REPLACEMENT_CANDIDATES.
 *
 * @param replacement The replacement transaction
 * @param mempool The mempool to search
 * @param[out] error Error message if function fails
 * @return ConflictingEntries if successful, std::nullopt on error
 */
std::optional<ConflictingEntries> GetEntriesForConflicts(
    const CTransaction& replacement,
    const mempool::Mempool& mempool,
    std::string& error);

/**
 * Verify that ancestors and conflict sets are disjoint.
 *
 * A replacement transaction cannot evict a transaction that is also
 * an ancestor. This would create an inconsistent mempool state.
 *
 * @param ancestor_txids Set of ancestor transaction IDs
 * @param conflict_txids Set of conflicting transaction IDs
 * @param[out] error Error message if sets overlap
 * @return true if sets are disjoint, false if they overlap
 */
bool EntriesAndTxidsDisjoint(
    const std::set<uint256>& ancestor_txids,
    const std::set<uint256>& conflict_txids,
    std::string& error);

/**
 * RBF fee requirements result.
 */
struct RBFFeeResult {
    /** Whether the replacement pays sufficient fees */
    bool sufficient{false};

    /** Required fee for the replacement */
    CAmount required_fee{0};

    /** Actual fee paid by the replacement */
    CAmount actual_fee{0};

    /** Error message if insufficient */
    std::string error;
};

/**
 * Verify that replacement pays sufficient fees per BIP125.
 *
 * The replacement must:
 * 1. Pay an absolute fee higher than the sum of fees paid by all
 *    transactions being replaced (rule 3)
 * 2. Pay for its own bandwidth at or above the relay fee rate (rule 4)
 *
 * @param replacement_fee Fee paid by replacement transaction
 * @param replacement_vsize Virtual size of replacement transaction
 * @param conflict_fees Total fees of all conflicting transactions + descendants
 * @param relay_fee_rate Minimum relay fee rate (base units per KB)
 * @return RBFFeeResult with sufficiency check and details
 */
RBFFeeResult PaysForRBF(
    CAmount replacement_fee,
    size_t replacement_vsize,
    CAmount conflict_fees,
    CAmount relay_fee_rate);

/**
 * Check if replacement improves the mempool feerate diagram.
 *
 * This is a more sophisticated check than simple fee comparison. It
 * compares the feerate diagram of the mempool before and after the
 * replacement to ensure the overall quality of the mempool improves.
 *
 * The feerate diagram shows cumulative fees vs cumulative size when
 * transactions are sorted by feerate. A replacement improves the
 * diagram if the new curve is strictly better at all points.
 *
 * @param mempool The mempool
 * @param replacement The replacement transaction
 * @param replacement_fee Fee paid by replacement
 * @param conflicts Set of conflicting entries to be removed
 * @param[out] error Error details if check fails
 * @return std::nullopt if diagram improves, DiagramCheckError otherwise
 */
std::optional<DiagramCheckError> ImprovesFeerateDiagram(
    const mempool::Mempool& mempool,
    const CTransaction& replacement,
    CAmount replacement_fee,
    const std::set<const mempool::MempoolEntry*>& conflicts,
    std::string& error);

/**
 * Helper: Get transaction virtual size.
 *
 * For INTcoin, vsize equals serialized size (no witness discount).
 *
 * @param tx Transaction to measure
 * @return Virtual size in virtual bytes
 */
size_t GetVirtualTransactionSize(const CTransaction& tx);

/**
 * Helper: Calculate incremental relay fee.
 *
 * Returns the minimum additional fee a replacement must pay to cover
 * its own relay bandwidth cost.
 *
 * @param vsize Virtual size of replacement transaction
 * @param relay_fee_rate Relay fee rate in base units per KB
 * @return Minimum incremental fee required
 */
CAmount GetIncrementalRelayFee(size_t vsize, CAmount relay_fee_rate);

// ============================================================================
// Feerate Diagram Analysis
// ============================================================================

/**
 * Transaction information for feerate diagram construction.
 *
 * Contains the minimal information needed to build and compare
 * feerate diagrams: size and fee.
 */
struct TxInfo {
    /** Transaction ID (for debugging/logging) */
    uint256 txid;

    /** Virtual size in bytes */
    size_t vsize{0};

    /** Fee in base units */
    CAmount fee{0};

    /** Computed feerate (fee / vsize), cached for sorting */
    double feerate{0.0};

    /** Default constructor */
    TxInfo() = default;

    /** Construct from components */
    TxInfo(const uint256& id, size_t size, CAmount f)
        : txid(id), vsize(size), fee(f) {
        feerate = (vsize > 0) ? static_cast<double>(fee) / static_cast<double>(vsize) : 0.0;
    }

    /** Construct from mempool entry */
    explicit TxInfo(const mempool::MempoolEntry* entry);
};

/**
 * A point on the feerate diagram.
 *
 * Represents (cumulative_size, cumulative_fee) when transactions
 * are processed in feerate-descending order.
 */
struct DiagramPoint {
    /** Cumulative size up to this point (x-axis) */
    size_t cumulative_size{0};

    /** Cumulative fee up to this point (y-axis) */
    CAmount cumulative_fee{0};

    DiagramPoint() = default;
    DiagramPoint(size_t size, CAmount fee)
        : cumulative_size(size), cumulative_fee(fee) {}
};

/**
 * Feerate diagram for a set of transactions.
 *
 * A feerate diagram is a piecewise linear curve that plots cumulative
 * fee against cumulative size when transactions are sorted by feerate
 * descending. It provides a complete picture of how fees accumulate
 * as block space is filled.
 *
 * For RBF analysis, a replacement is strictly better if its diagram
 * lies above the original at every point. This ensures that miners
 * would prefer the replacement regardless of how much block space
 * remains.
 *
 * Example:
 *   Transactions: A (100 vB, 500 fee), B (200 vB, 400 fee)
 *   Feerates: A = 5.0, B = 2.0
 *   Sorted: A, B
 *   Points: (0, 0), (100, 500), (300, 900)
 */
struct FeeDiagram {
    /** Points on the diagram, sorted by cumulative_size ascending */
    std::vector<DiagramPoint> points;

    /** Total size of all transactions */
    size_t total_size{0};

    /** Total fee of all transactions */
    CAmount total_fee{0};

    /** Number of transactions in the diagram */
    size_t tx_count{0};

    /** Default constructor creates empty diagram with origin point */
    FeeDiagram() {
        points.emplace_back(0, 0);
    }

    /**
     * Check if diagram is empty (no transactions).
     */
    bool IsEmpty() const { return tx_count == 0; }

    /**
     * Get the fee at a given cumulative size.
     *
     * Linearly interpolates between diagram points if needed.
     *
     * @param size Cumulative size to query
     * @return Interpolated fee at that size
     */
    CAmount GetFeeAtSize(size_t size) const;
};

/**
 * Result of feerate diagram comparison.
 */
enum class DiagramCompareResult {
    /** Diagram A is strictly better than B (A above B at all points) */
    A_BETTER,

    /** Diagram B is strictly better than A */
    B_BETTER,

    /** Diagrams are equivalent (same at all points) */
    EQUAL,

    /** Neither diagram dominates (they cross) */
    INCOMPARABLE
};

/**
 * Build a feerate diagram from a set of transactions.
 *
 * Sorts transactions by feerate descending, then accumulates size
 * and fee to create diagram points.
 *
 * @param txs Vector of transaction info
 * @return Constructed feerate diagram
 */
FeeDiagram BuildFeeDiagram(const std::vector<TxInfo>& txs);

/**
 * Build a feerate diagram from mempool entries.
 *
 * Convenience overload that extracts TxInfo from entries.
 *
 * @param entries Set of mempool entries
 * @return Constructed feerate diagram
 */
FeeDiagram BuildFeeDiagram(const std::set<const mempool::MempoolEntry*>& entries);

/**
 * Compare two feerate diagrams.
 *
 * Determines if one diagram strictly dominates the other by comparing
 * fees at critical points (every point where either diagram changes slope).
 *
 * @param a First diagram
 * @param b Second diagram
 * @return Comparison result
 */
DiagramCompareResult CompareDiagrams(const FeeDiagram& a, const FeeDiagram& b);

/**
 * Check if replacement diagram is strictly better than original.
 *
 * A replacement diagram is "strictly better" if at every size point,
 * it pays at least as much fee, and pays strictly more at the final
 * point (total size).
 *
 * @param original Diagram of transactions being replaced
 * @param replacement Diagram of replacement transaction(s)
 * @return true if replacement is strictly better
 */
bool IsReplacementBetter(const FeeDiagram& original, const FeeDiagram& replacement);

/**
 * Get all critical size points from two diagrams.
 *
 * Returns sorted unique set of all cumulative_size values where
 * either diagram has a point. Used for comparison.
 *
 * @param a First diagram
 * @param b Second diagram
 * @return Sorted vector of critical sizes
 */
std::vector<size_t> GetCriticalSizes(const FeeDiagram& a, const FeeDiagram& b);

} // namespace policy

#endif // INTCOIN_POLICY_RBF_H
