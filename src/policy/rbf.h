// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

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
 */

#include <consensus/amount.h>
#include <primitives/transaction.h>
#include <primitives/uint256.h>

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
 * @param relay_fee_rate Minimum relay fee rate (satoshis per KB)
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
 * @param relay_fee_rate Relay fee rate in satoshis per KB
 * @return Minimum incremental fee required
 */
CAmount GetIncrementalRelayFee(size_t vsize, CAmount relay_fee_rate);

} // namespace policy

#endif // INTCOIN_POLICY_RBF_H
