// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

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
    // relay_fee_rate is in satoshis per KB (1000 bytes)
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
    const CTransaction& /*replacement*/,
    CAmount /*replacement_fee*/,
    const std::set<const mempool::MempoolEntry*>& /*conflicts*/,
    std::string& error)
{
    // TODO: Implement feerate diagram comparison.
    //
    // This is a sophisticated check that compares the feerate "diagram"
    // (cumulative fee vs cumulative size when sorted by feerate) of the
    // mempool before and after replacement.
    //
    // For now, we rely on the simpler BIP125 rules (PaysForRBF) which
    // are sufficient for most cases. The diagram check is an enhancement
    // that can be added when cluster mempool is implemented.
    //
    // When implemented, this should:
    // 1. Get the cluster containing the conflicting transactions
    // 2. Linearize the cluster with and without the replacement
    // 3. Compare the feerate diagrams
    // 4. Ensure the new diagram is strictly better at all points

    // CONSERVATIVE DEFAULT: Without cluster mempool, we cannot compute
    // the feerate diagram. Return UNCALCULABLE to indicate this check
    // cannot be performed. Callers should rely on BIP125 rules (PaysForRBF)
    // which are mandatory and sufficient for basic RBF safety.
    //
    // Note: This is conservative - it's better to skip an optimization
    // than to allow potentially harmful replacements through.
    error = "Feerate diagram check requires cluster mempool (not implemented)";
    return DiagramCheckError::UNCALCULABLE;
}

} // namespace policy
