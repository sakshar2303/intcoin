// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

/**
 * Replace-by-Fee (RBF) policy implementation per BIP125.
 *
 * Reference: https://github.com/bitcoin/bips/blob/master/bip-0125.mediawiki
 */

#include <policy/rbf.h>

#include <mempool/mempool.h>
#include <util/serialize.h>

#include <sstream>

namespace policy {

bool IsRBFOptInEmptyMempool(const CTransaction& tx)
{
    // Per BIP125, a transaction signals RBF if any input has
    // nSequence < (0xffffffff - 1), i.e., < 0xfffffffe.
    //
    // Note: 0xfffffffe enables relative locktime but does NOT signal RBF.
    //       0xffffffff is final and does NOT signal RBF.

    for (const CTxIn& txin : tx.vin) {
        if (txin.nSequence < (CTxIn::SEQUENCE_FINAL - 1)) {
            return true;
        }
    }
    return false;
}

RBFTransactionState IsRBFOptIn(const CTransaction& tx, const mempool::Mempool& mempool)
{
    // First check if the transaction itself signals RBF
    if (IsRBFOptInEmptyMempool(tx)) {
        return RBFTransactionState::REPLACEABLE_BIP125;
    }

    // Check inherited RBF: if any unconfirmed parent signals RBF,
    // this transaction is also replaceable.
    //
    // Per BIP125, replaceability is inherited from unconfirmed parents.
    // This means even if a child transaction doesn't signal RBF,
    // it can still be replaced if its parent(s) signal RBF.

    for (const CTxIn& txin : tx.vin) {
        // Look up the parent transaction in the mempool
        const mempool::MempoolEntry* parent_entry = mempool.GetEntry(txin.prevout.hash);

        if (parent_entry != nullptr) {
            // Parent is in mempool (unconfirmed)
            const CTransaction& parent_tx = *parent_entry->GetTx();

            // Check if parent signals RBF
            if (IsRBFOptInEmptyMempool(parent_tx)) {
                return RBFTransactionState::REPLACEABLE_BIP125;
            }

            // Recursively check parent's ancestors
            // Note: This could be expensive for deep chains, but mempool
            // limits ancestor count (default 25) so this is bounded.
            RBFTransactionState parent_state = IsRBFOptIn(parent_tx, mempool);
            if (parent_state == RBFTransactionState::REPLACEABLE_BIP125) {
                return RBFTransactionState::REPLACEABLE_BIP125;
            }
        }
        // If parent is not in mempool, it's confirmed - no inherited RBF
    }

    return RBFTransactionState::FINAL;
}

std::optional<ConflictingEntries> GetEntriesForConflicts(
    const CTransaction& replacement,
    const mempool::Mempool& mempool,
    std::string& error)
{
    ConflictingEntries result;

    // Find all transactions that the replacement conflicts with
    // (i.e., spend the same inputs)
    std::vector<uint256> direct_conflicts = mempool.GetConflictingTxs(replacement);

    if (direct_conflicts.empty()) {
        // No conflicts - this isn't a replacement
        error = "Transaction does not conflict with any mempool transactions";
        return std::nullopt;
    }

    result.direct_conflict_count = direct_conflicts.size();

    // For each direct conflict, we need to also remove all its descendants.
    // Use a set to avoid duplicates.
    std::set<uint256> all_conflict_txids;

    for (const uint256& conflict_txid : direct_conflicts) {
        // Add the conflict itself
        all_conflict_txids.insert(conflict_txid);

        // Get the conflict entry
        const mempool::MempoolEntry* conflict_entry = mempool.GetEntry(conflict_txid);
        if (!conflict_entry) {
            // Shouldn't happen - conflict was just found
            continue;
        }

        // Add all descendants using BFS
        std::vector<const mempool::MempoolEntry*> to_process;
        to_process.push_back(conflict_entry);

        while (!to_process.empty()) {
            const mempool::MempoolEntry* current = to_process.back();
            to_process.pop_back();

            for (const mempool::MempoolEntry* child : current->GetChildren()) {
                if (all_conflict_txids.insert(child->GetTxId()).second) {
                    // New descendant - add to processing queue
                    to_process.push_back(child);
                }
            }
        }
    }

    // Check BIP125 rule 5: cannot evict more than MAX_REPLACEMENT_CANDIDATES
    if (all_conflict_txids.size() > MAX_REPLACEMENT_CANDIDATES) {
        std::ostringstream oss;
        oss << "Replacement would evict " << all_conflict_txids.size()
            << " transactions, exceeding limit of " << MAX_REPLACEMENT_CANDIDATES;
        error = oss.str();
        return std::nullopt;
    }

    // Collect entries and calculate totals
    for (const uint256& txid : all_conflict_txids) {
        const mempool::MempoolEntry* entry = mempool.GetEntry(txid);
        if (entry) {
            result.all_conflicts.insert(entry);
            result.total_size += entry->GetTxSize();
            result.total_fees += entry->GetFee();
        }
    }

    return result;
}

bool EntriesAndTxidsDisjoint(
    const std::set<uint256>& ancestor_txids,
    const std::set<uint256>& conflict_txids,
    std::string& error)
{
    // Check for any overlap between ancestors and conflicts.
    // A transaction cannot replace one of its own ancestors - that would
    // break the dependency chain.

    for (const uint256& conflict : conflict_txids) {
        if (ancestor_txids.count(conflict) > 0) {
            std::ostringstream oss;
            oss << "Replacement transaction would evict ancestor " << conflict.ToString();
            error = oss.str();
            return false;
        }
    }

    return true;
}

size_t GetVirtualTransactionSize(const CTransaction& tx)
{
    // In INTcoin, there's no witness discount (post-quantum signatures
    // are in scriptSig, not witness). Virtual size equals serialized size.
    SizeComputer s;
    tx.Serialize(s);
    return s.size();
}

CAmount GetIncrementalRelayFee(size_t vsize, CAmount relay_fee_rate)
{
    // relay_fee_rate is in base units per KB (1000 bytes)
    // Calculate fee required for vsize bytes, rounding up
    return (static_cast<CAmount>(vsize) * relay_fee_rate + 999) / 1000;
}

RBFFeeResult PaysForRBF(
    CAmount replacement_fee,
    size_t replacement_vsize,
    CAmount conflict_fees,
    CAmount relay_fee_rate)
{
    RBFFeeResult result;
    result.actual_fee = replacement_fee;

    // BIP125 Rule 3: The replacement must pay an absolute fee higher than
    // the sum of the absolute fees paid by the original transactions.
    //
    // BIP125 Rule 4: The replacement must also pay for its own bandwidth
    // at or above the rate set by the node's minimum relay fee.

    // Calculate minimum fee for relay (rule 4)
    CAmount incremental_relay_fee = GetIncrementalRelayFee(replacement_vsize, relay_fee_rate);

    // Total required: conflict fees + incremental relay fee
    result.required_fee = conflict_fees + incremental_relay_fee;

    if (replacement_fee < conflict_fees) {
        // Rule 3 violation: doesn't pay more than what it replaces
        std::ostringstream oss;
        oss << "Replacement fee " << replacement_fee
            << " is less than original fees " << conflict_fees;
        result.error = oss.str();
        result.sufficient = false;
        return result;
    }

    CAmount additional_fee = replacement_fee - conflict_fees;
    if (additional_fee < incremental_relay_fee) {
        // Rule 4 violation: doesn't pay enough for its own relay
        std::ostringstream oss;
        oss << "Additional fee " << additional_fee
            << " is less than incremental relay fee " << incremental_relay_fee
            << " (vsize=" << replacement_vsize << ", rate=" << relay_fee_rate << "/KB)";
        result.error = oss.str();
        result.sufficient = false;
        return result;
    }

    result.sufficient = true;
    return result;
}

std::optional<DiagramCheckError> ImprovesFeerateDiagram(
    const mempool::Mempool& /*mempool*/,
    const CTransaction& replacement,
    CAmount replacement_fee,
    const std::set<const mempool::MempoolEntry*>& conflicts,
    std::string& error)
{
    // Build feerate diagram for conflicting transactions
    FeeDiagram originalDiagram = BuildFeeDiagram(conflicts);

    // Build feerate diagram for replacement
    std::vector<TxInfo> replacementTxs;
    replacementTxs.emplace_back(replacement.GetHash(),
                                 GetVirtualTransactionSize(replacement),
                                 replacement_fee);
    FeeDiagram replacementDiagram = BuildFeeDiagram(replacementTxs);

    // Check if replacement diagram is strictly better
    if (!IsReplacementBetter(originalDiagram, replacementDiagram)) {
        std::ostringstream oss;
        oss << "Replacement does not improve feerate diagram. "
            << "Original: " << originalDiagram.total_size << " vB, "
            << originalDiagram.total_fee << " fee. "
            << "Replacement: " << replacementDiagram.total_size << " vB, "
            << replacementDiagram.total_fee << " fee.";
        error = oss.str();
        return DiagramCheckError::FAILURE;
    }

    // Diagram check passed
    return std::nullopt;
}

// ============================================================================
// TxInfo Implementation
// ============================================================================

TxInfo::TxInfo(const mempool::MempoolEntry* entry)
{
    if (entry) {
        txid = entry->GetTxId();
        vsize = entry->GetTxSize();
        fee = entry->GetFee();
        feerate = (vsize > 0) ? static_cast<double>(fee) / static_cast<double>(vsize) : 0.0;
    }
}

// ============================================================================
// FeeDiagram Implementation
// ============================================================================

CAmount FeeDiagram::GetFeeAtSize(size_t size) const
{
    if (points.empty()) {
        return 0;
    }

    // Handle size beyond diagram
    if (size >= total_size) {
        return total_fee;
    }

    // Binary search for the segment containing this size
    // Find first point with cumulative_size > size
    auto it = std::upper_bound(points.begin(), points.end(), size,
        [](size_t s, const DiagramPoint& p) {
            return s < p.cumulative_size;
        });

    if (it == points.begin()) {
        // Size is before first point (which should be origin)
        return 0;
    }

    // Get the segment [prev, it)
    auto prev = std::prev(it);

    // If we're exactly on a point, return that fee
    if (prev->cumulative_size == size) {
        return prev->cumulative_fee;
    }

    // Linear interpolation between prev and it
    if (it == points.end()) {
        // Past the last point, return total
        return total_fee;
    }

    // Interpolate: fee = prev_fee + (size - prev_size) * slope
    // slope = (it_fee - prev_fee) / (it_size - prev_size)
    size_t size_delta = it->cumulative_size - prev->cumulative_size;
    if (size_delta == 0) {
        return prev->cumulative_fee;
    }

    CAmount fee_delta = it->cumulative_fee - prev->cumulative_fee;
    size_t size_offset = size - prev->cumulative_size;

    // Use integer math with rounding to avoid precision issues
    // fee = prev_fee + (size_offset * fee_delta) / size_delta
    return prev->cumulative_fee +
           (static_cast<CAmount>(size_offset) * fee_delta) / static_cast<CAmount>(size_delta);
}

// ============================================================================
// Feerate Diagram Functions
// ============================================================================

FeeDiagram BuildFeeDiagram(const std::vector<TxInfo>& txs)
{
    FeeDiagram diagram;

    if (txs.empty()) {
        return diagram;
    }

    // Sort transactions by feerate descending
    std::vector<TxInfo> sorted = txs;
    std::sort(sorted.begin(), sorted.end(),
        [](const TxInfo& a, const TxInfo& b) {
            // Higher feerate comes first
            // For equal feerates, larger transactions first (more fee)
            if (a.feerate != b.feerate) {
                return a.feerate > b.feerate;
            }
            return a.fee > b.fee;
        });

    // Build cumulative points
    size_t cumulative_size = 0;
    CAmount cumulative_fee = 0;

    for (const TxInfo& tx : sorted) {
        cumulative_size += tx.vsize;
        cumulative_fee += tx.fee;
        diagram.points.emplace_back(cumulative_size, cumulative_fee);
    }

    diagram.total_size = cumulative_size;
    diagram.total_fee = cumulative_fee;
    diagram.tx_count = txs.size();

    return diagram;
}

FeeDiagram BuildFeeDiagram(const std::set<const mempool::MempoolEntry*>& entries)
{
    std::vector<TxInfo> txs;
    txs.reserve(entries.size());

    for (const mempool::MempoolEntry* entry : entries) {
        if (entry) {
            txs.emplace_back(entry);
        }
    }

    return BuildFeeDiagram(txs);
}

std::vector<size_t> GetCriticalSizes(const FeeDiagram& a, const FeeDiagram& b)
{
    std::set<size_t> sizes;

    for (const auto& p : a.points) {
        sizes.insert(p.cumulative_size);
    }
    for (const auto& p : b.points) {
        sizes.insert(p.cumulative_size);
    }

    return std::vector<size_t>(sizes.begin(), sizes.end());
}

DiagramCompareResult CompareDiagrams(const FeeDiagram& a, const FeeDiagram& b)
{
    // Get all critical sizes where we need to compare
    std::vector<size_t> sizes = GetCriticalSizes(a, b);

    if (sizes.empty()) {
        // Both empty diagrams
        return DiagramCompareResult::EQUAL;
    }

    bool a_better_somewhere = false;
    bool b_better_somewhere = false;

    for (size_t size : sizes) {
        CAmount fee_a = a.GetFeeAtSize(size);
        CAmount fee_b = b.GetFeeAtSize(size);

        if (fee_a > fee_b) {
            a_better_somewhere = true;
        } else if (fee_b > fee_a) {
            b_better_somewhere = true;
        }

        // Early exit if we've found both better at some point
        if (a_better_somewhere && b_better_somewhere) {
            return DiagramCompareResult::INCOMPARABLE;
        }
    }

    if (a_better_somewhere && !b_better_somewhere) {
        return DiagramCompareResult::A_BETTER;
    }
    if (b_better_somewhere && !a_better_somewhere) {
        return DiagramCompareResult::B_BETTER;
    }
    if (!a_better_somewhere && !b_better_somewhere) {
        return DiagramCompareResult::EQUAL;
    }

    return DiagramCompareResult::INCOMPARABLE;
}

bool IsReplacementBetter(const FeeDiagram& original, const FeeDiagram& replacement)
{
    // A replacement is "strictly better" if:
    // 1. At every critical size point, replacement fee >= original fee
    // 2. Replacement total fee > original total fee (strictly more)
    //
    // This is a slight relaxation of "strictly better everywhere" to handle
    // the common case where replacement is smaller but pays more fee.

    // Empty original is trivially improved
    if (original.IsEmpty()) {
        return replacement.total_fee > 0;
    }

    // Empty replacement cannot be better (unless original was also empty)
    if (replacement.IsEmpty()) {
        return false;
    }

    // Must pay strictly more total fee
    if (replacement.total_fee <= original.total_fee) {
        return false;
    }

    // Get all critical sizes from both diagrams
    std::vector<size_t> sizes = GetCriticalSizes(original, replacement);

    // At each critical point, replacement must be >= original
    // (with the strict inequality at the end ensured above)
    for (size_t size : sizes) {
        CAmount orig_fee = original.GetFeeAtSize(size);
        CAmount repl_fee = replacement.GetFeeAtSize(size);

        // For sizes beyond replacement, we still need replacement >= original
        // This is automatically handled by GetFeeAtSize returning total_fee
        // for sizes beyond the diagram

        // However, for true "strictly better" semantics, we need to be careful:
        // If the replacement is smaller, at sizes beyond replacement but within
        // original, we compare replacement.total_fee vs original fee at that size.
        // Since we already ensured replacement.total_fee > original.total_fee,
        // and original fee at any size <= original.total_fee, this works.

        // The key insight: replacement must dominate at all points UP TO
        // the maximum of both total sizes.
        size_t max_size = std::max(original.total_size, replacement.total_size);
        if (size <= max_size && repl_fee < orig_fee) {
            return false;
        }
    }

    return true;
}

} // namespace policy
