// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

/**
 * TRUC (Topologically Restricted Until Confirmation) transaction policy.
 *
 * Enforces strict topology limits on v3 transactions to enable reliable
 * fee bumping. See truc_policy.h for full documentation.
 */

#include <policy/truc_policy.h>

#include <mempool/mempool.h>
#include <policy/rbf.h>
#include <util/serialize.h>

#include <sstream>

namespace policy {

bool IsTruc(const CTransaction& tx)
{
    return tx.nVersion == TRUC_VERSION;
}

std::string CheckTrucPolicy(
    const CTransaction& tx,
    const mempool::Mempool& mempool,
    bool isChild)
{
    if (!IsTruc(tx)) {
        return {};
    }

    // Get virtual size of this transaction
    size_t vsize = GetVirtualTransactionSize(tx);

    if (isChild) {
        // v3 child size limit
        if (vsize > TRUC_CHILD_MAX_VSIZE) {
            std::ostringstream oss;
            oss << "TRUC child transaction exceeds maximum size: "
                << vsize << " > " << TRUC_CHILD_MAX_VSIZE << " vB";
            return oss.str();
        }

        // v3 child must signal RBF (at least one input with nSequence < 0xfffffffe)
        if (!IsRBFOptInEmptyMempool(tx)) {
            return "TRUC child transaction must signal RBF "
                   "(nSequence < 0xfffffffe on at least one input)";
        }
    } else {
        // v3 parent size limit
        if (vsize > TRUC_MAX_VSIZE) {
            std::ostringstream oss;
            oss << "TRUC parent transaction exceeds maximum size: "
                << vsize << " > " << TRUC_MAX_VSIZE << " vB";
            return oss.str();
        }
    }

    return {};
}

std::string CheckTrucLimits(
    const CTransaction& tx,
    const mempool::Mempool& mempool)
{
    bool tx_is_v3 = IsTruc(tx);

    // Check each input to find unconfirmed parents in the mempool
    size_t unconfirmed_parent_count = 0;

    for (const CTxIn& txin : tx.vin) {
        const mempool::MempoolEntry* parent_entry = mempool.GetEntry(txin.prevout.hash);

        if (parent_entry == nullptr) {
            // Parent is confirmed or not yet seen - no TRUC concern
            continue;
        }

        const CTransaction& parent_tx = *parent_entry->GetTx();
        bool parent_is_v3 = IsTruc(parent_tx);

        // Rule: Non-v3 tx cannot spend unconfirmed v3 outputs
        if (parent_is_v3 && !tx_is_v3) {
            std::ostringstream oss;
            oss << "Non-TRUC (v" << tx.nVersion << ") transaction cannot spend "
                << "unconfirmed output from TRUC (v3) transaction "
                << parent_tx.GetHash().ToString();
            return oss.str();
        }

        // Rule: v3 tx can only have v3 unconfirmed parents
        if (tx_is_v3 && !parent_is_v3) {
            std::ostringstream oss;
            oss << "TRUC (v3) transaction cannot spend unconfirmed output "
                << "from non-TRUC (v" << parent_tx.nVersion << ") transaction "
                << parent_tx.GetHash().ToString();
            return oss.str();
        }

        unconfirmed_parent_count++;

        if (tx_is_v3) {
            // Rule: v3 tx can have at most 1 unconfirmed parent
            // (TRUC_MAX_ANCESTORS is 2, counting self)
            if (unconfirmed_parent_count >= TRUC_MAX_ANCESTORS) {
                std::ostringstream oss;
                oss << "TRUC transaction would exceed ancestor limit: "
                    << (unconfirmed_parent_count + 1) << " > " << TRUC_MAX_ANCESTORS
                    << " (including self)";
                return oss.str();
            }

            // Rule: The parent must not already have an unconfirmed child
            // (v3 parent can have at most 1 child)
            const auto& parent_children = parent_entry->GetChildren();
            if (!parent_children.empty()) {
                // Parent already has a child - this would be a second one
                const mempool::MempoolEntry* existing_child = *parent_children.begin();
                std::ostringstream oss;
                oss << "TRUC parent " << parent_tx.GetHash().ToString()
                    << " already has an unconfirmed child "
                    << existing_child->GetTxId().ToString()
                    << "; would exceed descendant limit of " << TRUC_MAX_DESCENDANTS;
                return oss.str();
            }
        }
    }

    // If this is a v3 transaction already in the mempool context,
    // check that it doesn't already have too many descendants
    if (tx_is_v3) {
        const mempool::MempoolEntry* tx_entry = mempool.GetEntry(tx.GetHash());
        if (tx_entry != nullptr) {
            size_t descendant_count = tx_entry->GetDescendantCount();
            if (descendant_count >= TRUC_MAX_DESCENDANTS) {
                std::ostringstream oss;
                oss << "TRUC transaction already has " << descendant_count
                    << " descendants, exceeding limit of " << TRUC_MAX_DESCENDANTS;
                return oss.str();
            }
        }
    }

    return {};
}

} // namespace policy
