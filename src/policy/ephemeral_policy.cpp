// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

/**
 * Ephemeral dust policy for zero-value outputs.
 *
 * Allows v3 (TRUC) transactions to create zero-value outputs that must be
 * immediately spent by a child transaction. See ephemeral_policy.h for
 * full documentation.
 */

#include <policy/ephemeral_policy.h>

#include <mempool/mempool.h>
#include <policy/truc_policy.h>

#include <set>
#include <sstream>

namespace policy {

bool HasEphemeralDust(const CTransaction& tx)
{
    for (const CTxOut& txout : tx.vout) {
        if (txout.nValue == 0) {
            return true;
        }
    }
    return false;
}

std::vector<size_t> GetEphemeralDustOutputs(const CTransaction& tx)
{
    std::vector<size_t> dust_indices;

    for (size_t i = 0; i < tx.vout.size(); ++i) {
        if (tx.vout[i].nValue == 0) {
            dust_indices.push_back(i);
        }
    }

    return dust_indices;
}

std::string CheckEphemeralDustPolicy(
    const CTransaction& tx,
    const mempool::Mempool& mempool)
{
    // If no ephemeral dust, nothing to check
    if (!HasEphemeralDust(tx)) {
        return {};
    }

    // Only v3 (TRUC) transactions may have ephemeral dust
    if (!IsTruc(tx)) {
        std::ostringstream oss;
        oss << "Transaction has zero-value outputs but is not TRUC (v3). "
            << "Only TRUC transactions may have ephemeral dust outputs.";
        return oss.str();
    }

    // Get all zero-value output indices
    std::vector<size_t> dust_outputs = GetEphemeralDustOutputs(tx);

    // Build set of dust outpoints that need to be spent
    std::set<COutPoint> unspent_dust;
    uint256 txid = tx.GetHash();
    for (size_t idx : dust_outputs) {
        unspent_dust.emplace(txid, static_cast<uint32_t>(idx));
    }

    // Check if any child in the mempool spends these outputs
    const mempool::MempoolEntry* tx_entry = mempool.GetEntry(txid);
    if (tx_entry != nullptr) {
        // Transaction is in the mempool - check its children
        for (const mempool::MempoolEntry* child_entry : tx_entry->GetChildren()) {
            const CTransaction& child_tx = *child_entry->GetTx();
            for (const CTxIn& txin : child_tx.vin) {
                unspent_dust.erase(txin.prevout);
            }
        }
    }

    // If there are still unspent dust outputs, the policy is violated
    if (!unspent_dust.empty()) {
        std::ostringstream oss;
        oss << "TRUC transaction has " << unspent_dust.size()
            << " unspent ephemeral dust output(s). "
            << "All zero-value outputs must be spent by a child transaction.";
        return oss.str();
    }

    return {};
}

std::string CheckEphemeralSpends(
    const CTransaction& parent,
    const CTransaction& child)
{
    // Get all zero-value outputs from parent
    std::vector<size_t> dust_outputs = GetEphemeralDustOutputs(parent);

    if (dust_outputs.empty()) {
        // No ephemeral dust to spend
        return {};
    }

    // Build set of dust outpoints
    std::set<COutPoint> unspent_dust;
    uint256 parent_txid = parent.GetHash();
    for (size_t idx : dust_outputs) {
        unspent_dust.emplace(parent_txid, static_cast<uint32_t>(idx));
    }

    // Remove any that the child spends
    for (const CTxIn& txin : child.vin) {
        unspent_dust.erase(txin.prevout);
    }

    // All dust must be spent
    if (!unspent_dust.empty()) {
        std::ostringstream oss;
        oss << "Child transaction does not spend all ephemeral dust from parent "
            << parent_txid.ToString() << ". "
            << unspent_dust.size() << " zero-value output(s) remain unspent.";
        return oss.str();
    }

    return {};
}

} // namespace policy
