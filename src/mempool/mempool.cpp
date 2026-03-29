// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <mempool/mempool.h>

#include <consensus/amount.h>
#include <policy/rbf.h>
#include <util/logging.h>
#include <util/serialize.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <numeric>

namespace mempool {

// ============================================================================
// MempoolEntry implementation
// ============================================================================

MempoolEntry::MempoolEntry(CTransactionRef tx, CAmount fee, int64_t time, uint32_t height)
    : m_tx(std::move(tx))
    , m_fee(fee)
    , m_modified_fee(fee)
    , m_time(time)
    , m_height(height)
{
    // Cache transaction size once (expensive serialization operation)
    m_txSize = ::GetSerializeSize(*m_tx);

    // Cache fee rate for fast comparisons
    m_feeRate = (m_txSize > 0) ?
        static_cast<double>(m_modified_fee) / static_cast<double>(m_txSize) : 0;

    // Initialize self in ancestor/descendant counts
    m_ancestor_size = m_txSize;
    m_ancestor_fee = fee;
    m_descendant_size = m_txSize;
    m_descendant_fee = fee;
}

// Note: GetTxSize(), GetTxWeight(), and GetFeeRate() are now inlined in the header
// for performance - they return cached values computed at construction time.

void MempoolEntry::UpdateFee(CAmount delta)
{
    m_modified_fee += delta;
    // Recalculate cached fee rate
    m_feeRate = (m_txSize > 0) ?
        static_cast<double>(m_modified_fee) / static_cast<double>(m_txSize) : 0;
}

void MempoolEntry::AddParent(const MempoolEntry* parent)
{
    m_parents.insert(parent);
}

void MempoolEntry::AddChild(const MempoolEntry* child)
{
    m_children.insert(child);
}

void MempoolEntry::RemoveParent(const MempoolEntry* parent)
{
    m_parents.erase(parent);
}

void MempoolEntry::RemoveChild(const MempoolEntry* child)
{
    m_children.erase(child);
}

void MempoolEntry::UpdateAncestorState(int64_t count_delta, int64_t size_delta, CAmount fee_delta)
{
    m_ancestor_count = static_cast<size_t>(static_cast<int64_t>(m_ancestor_count) + count_delta);
    m_ancestor_size = static_cast<size_t>(static_cast<int64_t>(m_ancestor_size) + size_delta);
    m_ancestor_fee += fee_delta;
}

void MempoolEntry::UpdateDescendantState(int64_t count_delta, int64_t size_delta, CAmount fee_delta)
{
    m_descendant_count = static_cast<size_t>(static_cast<int64_t>(m_descendant_count) + count_delta);
    m_descendant_size = static_cast<size_t>(static_cast<int64_t>(m_descendant_size) + size_delta);
    m_descendant_fee += fee_delta;
}

// ============================================================================
// Comparators
// ============================================================================

bool CompareFeeRate::operator()(const MempoolEntry* a, const MempoolEntry* b) const
{
    // Higher fee rate first, tie-break by txid
    double rate_a = a->GetFeeRate();
    double rate_b = b->GetFeeRate();
    // Use relative epsilon comparison for floating point equality
    constexpr double epsilon = 1e-9;
    double diff = rate_a - rate_b;
    if (diff > epsilon) {
        return true;   // rate_a > rate_b
    } else if (diff < -epsilon) {
        return false;  // rate_a < rate_b
    }
    // Rates are approximately equal, tie-break by txid
    return a->GetTxId() < b->GetTxId();
}

bool CompareAncestorFeeRate::operator()(const MempoolEntry* a, const MempoolEntry* b) const
{
    // Compare by ancestor package fee rate (fee/size considering ancestors)
    double rate_a = a->GetAncestorSize() > 0 ?
        static_cast<double>(a->GetAncestorFee()) / static_cast<double>(a->GetAncestorSize()) : 0;
    double rate_b = b->GetAncestorSize() > 0 ?
        static_cast<double>(b->GetAncestorFee()) / static_cast<double>(b->GetAncestorSize()) : 0;

    // Use relative epsilon comparison for floating point equality
    constexpr double epsilon = 1e-9;
    double diff = rate_a - rate_b;
    if (diff > epsilon) {
        return true;   // rate_a > rate_b
    } else if (diff < -epsilon) {
        return false;  // rate_a < rate_b
    }
    // Rates are approximately equal, tie-break by txid
    return a->GetTxId() < b->GetTxId();
}

// ============================================================================
// Mempool implementation
// ============================================================================

Mempool::Mempool(const MempoolLimits& limits)
    : m_limits(limits)
{
}

Mempool::~Mempool()
{
    Clear();
}

bool Mempool::AddTx(const CTransactionRef& tx, CAmount fee, uint32_t height, bool bypass_limits)
{
    // NOTE: The 'fee' parameter is provided by the caller (typically from UTXO lookup).
    // Caller is responsible for ensuring fee accuracy by computing:
    //   fee = sum(input_values) - sum(output_values)
    // This function trusts the caller's fee calculation.

    std::lock_guard<std::mutex> lock(m_mutex);

    const uint256& txid = tx->GetHash();
    const std::string txid_short = txid.ToString().substr(0, 16);

    size_t tx_size = ::GetSerializeSize(*tx);
    double fee_rate = (tx_size > 0) ? static_cast<double>(fee) / static_cast<double>(tx_size) : 0;

    logging::GetLogger().Debug(logging::Category::MEMPOOL, "mempool.cpp:AddTx",
        "Attempting to add tx: txid=" + txid_short + "... fee=" + std::to_string(fee) +
        " size=" + std::to_string(tx_size) + " feerate=" + std::to_string(fee_rate) +
        " inputs=" + std::to_string(tx->vin.size()) + " outputs=" + std::to_string(tx->vout.size()));

    // Check if already exists
    if (m_entries.count(txid)) {
        logging::GetLogger().Debug(logging::Category::MEMPOOL, "mempool.cpp:AddTx",
            "REJECTED txid=" + txid_short + "... reason=already-in-mempool");
        return false;
    }

    // Check for conflicts (inputs already spent by mempool txs)
    std::vector<uint256> conflicts;
    for (const auto& txin : tx->vin) {
        auto it = m_outpoint_to_tx.find(txin.prevout);
        if (it != m_outpoint_to_tx.end()) {
            conflicts.push_back(it->second);
        }
    }

    // RBF replacement logic (IIP-125, based on BIP-125)
    if (!conflicts.empty()) {
        logging::GetLogger().Debug(logging::Category::MEMPOOL, "mempool.cpp:AddTx",
            "RBF attempt: txid=" + txid_short + "... conflicts=" + std::to_string(conflicts.size()));

        // Deduplicate conflicts
        std::set<uint256> conflict_set(conflicts.begin(), conflicts.end());

        // Rule 1: All conflicting transactions must signal RBF
        for (const uint256& conflict_txid : conflict_set) {
            auto it = m_entries.find(conflict_txid);
            if (it == m_entries.end()) {
                continue;  // Already removed (shouldn't happen)
            }
            const CTransaction& conflict_tx = *it->second->GetTx();

            // Check if conflict signals RBF (directly or inherited)
            // Use the empty mempool check for direct signal, then check ancestors
            if (!SignalsOptInRBF(conflict_tx)) {
                // Check inherited RBF from parents
                bool inherited_rbf = false;
                for (const MempoolEntry* parent : it->second->GetParents()) {
                    if (SignalsOptInRBF(*parent->GetTx())) {
                        inherited_rbf = true;
                        break;
                    }
                }
                if (!inherited_rbf) {
                    // Original transaction doesn't signal RBF - cannot replace
                    logging::GetLogger().Debug(logging::Category::MEMPOOL, "mempool.cpp:AddTx",
                        "REJECTED txid=" + txid_short + "... reason=rbf-not-signaled conflict=" +
                        conflict_txid.ToString().substr(0, 16) + "...");
                    return false;
                }
            }
        }

        // Collect all entries to be evicted (conflicts + their descendants)
        std::set<uint256> all_to_evict;
        CAmount total_conflict_fees = 0;

        for (const uint256& conflict_txid : conflict_set) {
            // Add the conflict itself
            all_to_evict.insert(conflict_txid);

            auto entry_it = m_entries.find(conflict_txid);
            if (entry_it != m_entries.end()) {
                total_conflict_fees += entry_it->second->GetFee();

                // BFS to find all descendants
                std::vector<const MempoolEntry*> queue;
                for (const MempoolEntry* child : entry_it->second->GetChildren()) {
                    queue.push_back(child);
                }

                while (!queue.empty()) {
                    const MempoolEntry* current = queue.back();
                    queue.pop_back();

                    if (all_to_evict.insert(current->GetTxId()).second) {
                        // New descendant - add its fee and continue BFS
                        total_conflict_fees += current->GetFee();
                        for (const MempoolEntry* child : current->GetChildren()) {
                            queue.push_back(child);
                        }
                    }
                }
            }
        }

        // Rule 5: Cannot evict more than 100 transactions
        if (all_to_evict.size() > policy::MAX_REPLACEMENT_CANDIDATES) {
            logging::GetLogger().Debug(logging::Category::MEMPOOL, "mempool.cpp:AddTx",
                "REJECTED txid=" + txid_short + "... reason=rbf-too-many-to-evict count=" +
                std::to_string(all_to_evict.size()) + " max=" + std::to_string(policy::MAX_REPLACEMENT_CANDIDATES));
            return false;
        }

        // Rule 2: Replacement cannot spend new unconfirmed outputs
        // (can only spend outputs from transactions being replaced)
        for (const auto& txin : tx->vin) {
            auto parent_it = m_entries.find(txin.prevout.hash);
            if (parent_it != m_entries.end()) {
                // Input is from an unconfirmed transaction
                // It must be in the set being evicted (or it's a new unconfirmed dependency)
                if (all_to_evict.find(txin.prevout.hash) == all_to_evict.end()) {
                    // New unconfirmed dependency - not allowed for RBF
                    logging::GetLogger().Debug(logging::Category::MEMPOOL, "mempool.cpp:AddTx",
                        "REJECTED txid=" + txid_short + "... reason=rbf-new-unconfirmed-input prevout=" +
                        txin.prevout.hash.ToString().substr(0, 16) + ":" + std::to_string(txin.prevout.n));
                    return false;
                }
            }
        }

        // Rule 3 & 4: Validate fees using policy functions
        size_t replacement_vsize = policy::GetVirtualTransactionSize(*tx);
        auto fee_result = policy::PaysForRBF(
            fee, replacement_vsize, total_conflict_fees, MIN_RELAY_FEE_PER_KB);

        if (!fee_result.sufficient) {
            logging::GetLogger().Debug(logging::Category::MEMPOOL, "mempool.cpp:AddTx",
                "REJECTED txid=" + txid_short + "... reason=rbf-insufficient-fee new_fee=" +
                std::to_string(fee) + " conflict_fees=" + std::to_string(total_conflict_fees));
            return false;
        }

        logging::GetLogger().Debug(logging::Category::MEMPOOL, "mempool.cpp:AddTx",
            "RBF accepted: txid=" + txid_short + "... evicting=" + std::to_string(all_to_evict.size()) +
            " conflict_fees=" + std::to_string(total_conflict_fees));

        // All checks passed - remove conflicting transactions
        // Note: RemoveFromMaps handles descendant stats but we need to call it
        // for each entry. Remove in reverse order (descendants first).
        for (const uint256& evict_txid : all_to_evict) {
            RemoveFromMaps(evict_txid, MempoolRemovalReason::REPLACED);
        }
    }

    // Check ancestor limits
    if (!bypass_limits) {
        std::string error;
        if (!CheckAncestorLimits(*tx, error)) {
            logging::GetLogger().Debug(logging::Category::MEMPOOL, "mempool.cpp:AddTx",
                "REJECTED txid=" + txid_short + "... reason=ancestor-limit-exceeded error=" + error);
            return false;
        }
        // Also check descendant limits for parent transactions
        if (!CheckDescendantLimits(*tx, error)) {
            logging::GetLogger().Debug(logging::Category::MEMPOOL, "mempool.cpp:AddTx",
                "REJECTED txid=" + txid_short + "... reason=descendant-limit-exceeded error=" + error);
            return false;
        }
    }

    // Create entry (use duration_cast for portable time calculation)
    int64_t now_seconds = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()
    ).count();
    auto entry = std::make_unique<MempoolEntry>(tx, fee, now_seconds, height);

    // Add to maps
    AddToMaps(std::move(entry));

    // Apply any pending priority delta (from prioritisetransaction before tx was in mempool)
    auto deltaIt = m_fee_deltas.find(txid);
    if (deltaIt != m_fee_deltas.end() && deltaIt->second != 0) {
        auto entryIt = m_entries.find(txid);
        if (entryIt != m_entries.end()) {
            // Apply the delta
            CAmount delta = deltaIt->second;
            entryIt->second->UpdateFee(delta);
            // Update total fee tracking
            m_total_fee += delta;
            logging::GetLogger().Debug(logging::Category::MEMPOOL, "mempool.cpp:AddTx",
                "Applied pending priority delta=" + std::to_string(delta) +
                " to txid=" + txid_short + "...");
        }
        // Remove from pending deltas (it's now applied)
        m_fee_deltas.erase(deltaIt);
    }

    // Trigger callback
    if (m_on_tx_added) {
        m_on_tx_added(tx);
    }

    // Check size limits
    if (!bypass_limits) {
        LimitSize();
    }

    logging::GetLogger().Debug(logging::Category::MEMPOOL, "mempool.cpp:AddTx",
        "ACCEPTED txid=" + txid_short + "... fee=" + std::to_string(fee) + " feerate=" +
        std::to_string(fee_rate) + " mempool_size=" + std::to_string(m_entries.size()) +
        " mempool_bytes=" + std::to_string(m_total_bytes));
    return true;
}

void Mempool::AddToMaps(std::unique_ptr<MempoolEntry> entry)
{
    const uint256& txid = entry->GetTxId();
    MempoolEntry* ptr = entry.get();

    // Track total size
    m_total_bytes += ptr->GetTxSize();
    m_total_fee += ptr->GetFee();

    // Index inputs
    for (const auto& txin : ptr->GetTx()->vin) {
        m_outpoint_to_tx[txin.prevout] = txid;
    }

    // Add to sorted sets
    m_by_fee_rate.insert(ptr);
    m_by_ancestor_fee.insert(ptr);

    // Track for fee estimation
    UpdatePendingConfirmation(ptr);

    // Store entry
    m_entries[txid] = std::move(entry);

    // Update parent/child relationships
    UpdateParentsOf(ptr);

    // Increment sequence for change detection (longpolling)
    m_sequence.fetch_add(1, std::memory_order_relaxed);
    m_sequence_cv.notify_all();
}

void Mempool::UpdateParentsOf(MempoolEntry* entry)
{
    // SECURITY: Limit BFS iterations to prevent DoS from malicious chain structures
    // This limit is generous enough for legitimate use (max_ancestors * max_descendants)
    // but prevents pathological cases from consuming excessive CPU
    static constexpr size_t MAX_BFS_ITERATIONS = 10000;

    // Find parent transactions (those whose outputs we spend)
    for (const auto& txin : entry->GetTx()->vin) {
        auto it = m_entries.find(txin.prevout.hash);
        if (it != m_entries.end()) {
            MempoolEntry* parent = it->second.get();

            // Update links
            entry->AddParent(parent);
            parent->AddChild(entry);

            // Update ancestor state of this entry
            entry->UpdateAncestorState(
                parent->GetAncestorCount(),
                parent->GetAncestorSize(),
                parent->GetAncestorFee()
            );

            // Update descendant state of parent and its ancestors
            std::unordered_set<const MempoolEntry*> visited;  // O(1) lookups
            std::vector<MempoolEntry*> to_update;

            // BFS to find all ancestors (bounded)
            std::vector<const MempoolEntry*> queue = {parent};
            size_t iterations = 0;
            while (!queue.empty() && iterations < MAX_BFS_ITERATIONS) {
                ++iterations;
                const MempoolEntry* curr = queue.back();
                queue.pop_back();

                if (visited.count(curr)) continue;
                visited.insert(curr);

                // Update descendant state (need mutable access)
                auto mut_it = m_entries.find(curr->GetTxId());
                if (mut_it != m_entries.end()) {
                    mut_it->second->UpdateDescendantState(1, entry->GetTxSize(), entry->GetFee());
                }

                for (const auto* p : curr->GetParents()) {
                    queue.push_back(p);
                }
            }
        }
    }
}

void Mempool::UpdateChildrenOf(MempoolEntry* entry)
{
    // Update descendants when ancestor changes
    std::unordered_set<const MempoolEntry*> visited;  // O(1) lookups
    std::vector<const MempoolEntry*> queue(entry->GetChildren().begin(), entry->GetChildren().end());

    while (!queue.empty()) {
        const MempoolEntry* curr = queue.back();
        queue.pop_back();

        if (visited.count(curr)) continue;
        visited.insert(curr);

        // Add children to queue
        for (const auto* c : curr->GetChildren()) {
            queue.push_back(c);
        }
    }
}

void Mempool::RemoveTx(const uint256& txid, MempoolRemovalReason reason, bool remove_descendants)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_entries.find(txid);
    if (it == m_entries.end()) {
        return;
    }

    // Get descendants if needed
    std::set<uint256> to_remove;
    if (remove_descendants) {
        to_remove = GetDescendants(txid);
    } else {
        to_remove.insert(txid);
    }

    // Remove in reverse topological order (descendants first)
    for (const auto& id : to_remove) {
        RemoveFromMaps(id, reason);
    }
}

void Mempool::RemoveFromMaps(const uint256& txid, MempoolRemovalReason reason)
{
    auto it = m_entries.find(txid);
    if (it == m_entries.end()) {
        return;
    }

    MempoolEntry* entry = it->second.get();
    CTransactionRef tx = entry->GetTx();
    const std::string txid_short = txid.ToString().substr(0, 16);

    // Convert reason to string for logging
    const char* reason_str = "unknown";
    switch (reason) {
        case MempoolRemovalReason::UNKNOWN: reason_str = "unknown"; break;
        case MempoolRemovalReason::EXPIRY: reason_str = "expiry"; break;
        case MempoolRemovalReason::SIZELIMIT: reason_str = "sizelimit"; break;
        case MempoolRemovalReason::REORG: reason_str = "reorg"; break;
        case MempoolRemovalReason::BLOCK: reason_str = "block"; break;
        case MempoolRemovalReason::CONFLICT: reason_str = "conflict"; break;
        case MempoolRemovalReason::REPLACED: reason_str = "replaced"; break;
    }

    logging::GetLogger().Debug(logging::Category::MEMPOOL, "mempool.cpp:RemoveFromMaps",
        "Removing tx: txid=" + txid_short + "... reason=" + reason_str + " fee=" +
        std::to_string(entry->GetFee()) + " size=" + std::to_string(entry->GetTxSize()));

    // Remove from sorted sets
    m_by_fee_rate.erase(entry);
    m_by_ancestor_fee.erase(entry);

    // Remove input index entries
    for (const auto& txin : tx->vin) {
        m_outpoint_to_tx.erase(txin.prevout);
    }

    // Update parent/child links
    RemoveParentLinksOf(entry);
    RemoveChildLinksOf(entry);

    // Update stats
    m_total_bytes -= entry->GetTxSize();
    m_total_fee -= entry->GetFee();

    // Remove from pending confirmations
    RemovePendingConfirmation(txid);

    // Remove entry
    m_entries.erase(it);

    // Increment sequence for change detection (longpolling)
    m_sequence.fetch_add(1, std::memory_order_relaxed);
    m_sequence_cv.notify_all();

    // Trigger callback
    if (m_on_tx_removed) {
        m_on_tx_removed(tx, reason);
    }
}

void Mempool::RemoveParentLinksOf(MempoolEntry* entry)
{
    for (const MempoolEntry* parent : entry->GetParents()) {
        // Need to cast away const to modify
        auto it = m_entries.find(parent->GetTxId());
        if (it != m_entries.end()) {
            it->second->RemoveChild(entry);
            // Update descendant stats
            it->second->UpdateDescendantState(-1, -static_cast<int64_t>(entry->GetTxSize()), -entry->GetFee());
        }
    }
}

void Mempool::RemoveChildLinksOf(MempoolEntry* entry)
{
    for (const MempoolEntry* child : entry->GetChildren()) {
        auto it = m_entries.find(child->GetTxId());
        if (it != m_entries.end()) {
            it->second->RemoveParent(entry);
            // Update ancestor stats
            it->second->UpdateAncestorState(-1, -static_cast<int64_t>(entry->GetTxSize()), -entry->GetFee());
        }
    }
}

std::set<uint256> Mempool::GetDescendants(const uint256& txid) const
{
    std::set<uint256> result;

    auto it = m_entries.find(txid);
    if (it == m_entries.end()) {
        return result;
    }

    std::vector<const MempoolEntry*> queue = {it->second.get()};

    while (!queue.empty()) {
        const MempoolEntry* curr = queue.back();
        queue.pop_back();

        if (result.count(curr->GetTxId())) continue;
        result.insert(curr->GetTxId());

        for (const auto* child : curr->GetChildren()) {
            queue.push_back(child);
        }
    }

    return result;
}

void Mempool::RemoveForBlock(const std::vector<CTransactionRef>& txs)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    size_t removed_confirmed = 0;
    size_t removed_conflict = 0;

    logging::GetLogger().Debug(logging::Category::MEMPOOL, "mempool.cpp:RemoveForBlock",
        "Processing block with " + std::to_string(txs.size()) + " transactions");

    for (const auto& tx : txs) {
        // Remove transaction and descendants
        const uint256& txid = tx->GetHash();
        auto it = m_entries.find(txid);
        if (it != m_entries.end()) {
            RemoveFromMaps(txid, MempoolRemovalReason::BLOCK);
            removed_confirmed++;
        }

        // Also remove any transactions that conflict (spend same inputs)
        for (const auto& txin : tx->vin) {
            auto outpoint_it = m_outpoint_to_tx.find(txin.prevout);
            if (outpoint_it != m_outpoint_to_tx.end()) {
                logging::GetLogger().Debug(logging::Category::MEMPOOL, "mempool.cpp:RemoveForBlock",
                    "Removing conflicting tx: conflict_txid=" + outpoint_it->second.ToString().substr(0, 16) +
                    "... spent_by_block_tx=" + txid.ToString().substr(0, 16) + "...");
                RemoveFromMaps(outpoint_it->second, MempoolRemovalReason::CONFLICT);
                removed_conflict++;
            }
        }
    }

    logging::GetLogger().Debug(logging::Category::MEMPOOL, "mempool.cpp:RemoveForBlock",
        "Block processing complete: removed_confirmed=" + std::to_string(removed_confirmed) +
        " removed_conflict=" + std::to_string(removed_conflict) + " mempool_size=" +
        std::to_string(m_entries.size()) + " mempool_bytes=" + std::to_string(m_total_bytes));
}

bool Mempool::Exists(const uint256& txid) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_entries.count(txid) > 0;
}

CTransactionRef Mempool::Get(const uint256& txid) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    auto it = m_entries.find(txid);
    if (it != m_entries.end()) {
        return it->second->GetTx();
    }
    return nullptr;
}

const MempoolEntry* Mempool::GetEntry(const uint256& txid) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    auto it = m_entries.find(txid);
    if (it != m_entries.end()) {
        return it->second.get();
    }
    return nullptr;
}

bool Mempool::HasConflict(const CTransaction& tx) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    for (const auto& txin : tx.vin) {
        if (m_outpoint_to_tx.count(txin.prevout)) {
            return true;
        }
    }
    return false;
}

std::vector<CTransactionRef> Mempool::GetSortedTxs(size_t max_count, size_t max_size) const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    std::vector<CTransactionRef> result;
    size_t total_size = 0;

    for (const auto* entry : m_by_fee_rate) {
        if (max_count > 0 && result.size() >= max_count) break;
        if (max_size > 0 && total_size + entry->GetTxSize() > max_size) continue;

        result.push_back(entry->GetTx());
        total_size += entry->GetTxSize();
    }

    return result;
}

std::vector<CTransactionRef> Mempool::GetBlockTemplate(size_t max_size) const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    std::vector<CTransactionRef> result;
    std::unordered_set<uint256, Uint256Hasher> included;  // O(1) lookups
    size_t total_size = 0;

    // Use ancestor fee rate sorting for better package selection
    for (const auto* entry : m_by_ancestor_fee) {
        const uint256& txid = entry->GetTxId();

        // Skip if already included
        if (included.count(txid)) continue;

        // Check if all ancestors are included
        bool ancestors_ok = true;
        std::vector<const MempoolEntry*> ancestors_to_add;

        std::vector<const MempoolEntry*> queue(entry->GetParents().begin(), entry->GetParents().end());
        std::unordered_set<const MempoolEntry*> visited;  // O(1) lookups

        while (!queue.empty() && ancestors_ok) {
            const MempoolEntry* curr = queue.back();
            queue.pop_back();

            if (visited.count(curr)) continue;
            visited.insert(curr);

            if (!included.count(curr->GetTxId())) {
                ancestors_to_add.push_back(curr);
            }

            for (const auto* p : curr->GetParents()) {
                queue.push_back(p);
            }
        }

        // Calculate total size including ancestors
        size_t package_size = entry->GetTxSize();
        for (const auto* anc : ancestors_to_add) {
            package_size += anc->GetTxSize();
        }

        if (total_size + package_size > max_size) continue;

        // Add ancestors first (in topological order)
        for (const auto* anc : ancestors_to_add) {
            result.push_back(anc->GetTx());
            included.insert(anc->GetTxId());
            total_size += anc->GetTxSize();
        }

        // Add this transaction
        result.push_back(entry->GetTx());
        included.insert(txid);
        total_size += entry->GetTxSize();
    }

    return result;
}

std::vector<uint256> Mempool::GetAllTxIds(size_t max_count) const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    std::vector<uint256> result;

    // Collect all txids with their entry times for sorting
    std::vector<std::pair<int64_t, uint256>> timed_txids;
    timed_txids.reserve(m_entries.size());

    for (const auto& [txid, entry] : m_entries) {
        timed_txids.emplace_back(entry->GetTime(), txid);
    }

    // Sort by entry time (oldest first)
    std::sort(timed_txids.begin(), timed_txids.end(),
              [](const auto& a, const auto& b) { return a.first < b.first; });

    // Apply limit and extract txids
    size_t count = (max_count > 0 && max_count < timed_txids.size())
                   ? max_count : timed_txids.size();

    result.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        result.push_back(timed_txids[i].second);
    }

    return result;
}

size_t Mempool::Size() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_entries.size();
}

size_t Mempool::Bytes() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_total_bytes;
}

size_t Mempool::Usage() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    // Rough estimate of memory usage
    return m_entries.size() * sizeof(MempoolEntry) + m_total_bytes;
}

MempoolStats Mempool::GetStats() const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    MempoolStats stats;
    stats.tx_count = m_entries.size();
    stats.bytes = m_total_bytes;
    stats.usage = m_entries.size() * sizeof(MempoolEntry) + m_total_bytes;
    stats.total_fee = m_total_fee;

    if (!m_by_fee_rate.empty()) {
        auto last = std::prev(m_by_fee_rate.end());
        stats.min_fee_rate = (*last)->GetFeeRate();
    }

    int64_t oldest = std::numeric_limits<int64_t>::max();
    for (const auto& [id, entry] : m_entries) {
        oldest = std::min(oldest, entry->GetTime());
    }
    if (oldest != std::numeric_limits<int64_t>::max()) {
        stats.oldest_time = oldest;
    }

    // Compute fee rate statistics
    if (!m_entries.empty()) {
        std::vector<double> rates = GetSortedFeeRates();
        if (!rates.empty()) {
            // Average
            double sum = std::accumulate(rates.begin(), rates.end(), 0.0);
            stats.avg_fee_rate = sum / rates.size();

            // Median
            size_t mid = rates.size() / 2;
            if (rates.size() % 2 == 0 && rates.size() >= 2) {
                stats.median_fee_rate = (rates[mid - 1] + rates[mid]) / 2.0;
            } else {
                stats.median_fee_rate = rates[mid];
            }

            // Percentiles (10th and 90th) - clamp indices to valid range
            size_t idx10 = static_cast<size_t>(rates.size() * 0.1);
            size_t idx90 = static_cast<size_t>(rates.size() * 0.9);
            idx10 = std::min(idx10, rates.size() - 1);
            idx90 = std::min(idx90, rates.size() - 1);

            stats.percentile_10_fee_rate = rates[idx10];
            stats.percentile_90_fee_rate = rates[idx90];
        }
    }

    return stats;
}

void Mempool::SetLimits(const MempoolLimits& limits)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_limits = limits;
}

void Mempool::LimitSize()
{
    // Already holding lock from caller

    size_t evicted_count = 0;
    while (m_total_bytes > m_limits.max_size && !m_entries.empty()) {
        // Remove lowest fee rate transaction
        auto last = std::prev(m_by_fee_rate.end());
        const uint256& txid = (*last)->GetTxId();
        double evicted_feerate = (*last)->GetFeeRate();

        if (evicted_count == 0) {
            logging::GetLogger().Debug(logging::Category::MEMPOOL, "mempool.cpp:LimitSize",
                "Mempool size limit exceeded: current=" + std::to_string(m_total_bytes) +
                " max=" + std::to_string(m_limits.max_size) + " evicting low-fee txs");
        }

        logging::GetLogger().Debug(logging::Category::MEMPOOL, "mempool.cpp:LimitSize",
            "Evicting tx: txid=" + txid.ToString().substr(0, 16) + "... feerate=" +
            std::to_string(evicted_feerate));

        RemoveFromMaps(txid, MempoolRemovalReason::SIZELIMIT);
        evicted_count++;
    }

    if (evicted_count > 0) {
        logging::GetLogger().Debug(logging::Category::MEMPOOL, "mempool.cpp:LimitSize",
            "Eviction complete: evicted=" + std::to_string(evicted_count) +
            " new_size=" + std::to_string(m_total_bytes));
    }
}

void Mempool::ExpireTxs(int64_t current_time)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    std::vector<uint256> expired;
    int64_t cutoff = current_time - m_limits.expiry_time;

    for (const auto& [txid, entry] : m_entries) {
        if (entry->GetTime() < cutoff) {
            expired.push_back(txid);
        }
    }

    for (const auto& txid : expired) {
        RemoveFromMaps(txid, MempoolRemovalReason::EXPIRY);
    }
}

void Mempool::Clear()
{
    std::lock_guard<std::mutex> lock(m_mutex);

    m_entries.clear();
    m_outpoint_to_tx.clear();
    m_by_fee_rate.clear();
    m_by_ancestor_fee.clear();
    m_pending_confirmations.clear();
    m_total_bytes = 0;
    m_total_fee = 0;

    m_sequence.fetch_add(1, std::memory_order_relaxed);
    m_sequence_cv.notify_all();
}

bool Mempool::IsRBFOptIn(const CTransaction& tx) const
{
    return SignalsOptInRBF(tx);
}

std::vector<uint256> Mempool::GetConflictingTxs(const CTransaction& tx) const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    std::vector<uint256> conflicts;
    for (const auto& txin : tx.vin) {
        auto it = m_outpoint_to_tx.find(txin.prevout);
        if (it != m_outpoint_to_tx.end()) {
            conflicts.push_back(it->second);
        }
    }
    return conflicts;
}

bool Mempool::PrioritiseTx(const uint256& txid, CAmount fee_delta)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    // Always store the delta (cumulative)
    m_fee_deltas[txid] += fee_delta;

    // If delta is now zero, remove from map to save memory
    if (m_fee_deltas[txid] == 0) {
        m_fee_deltas.erase(txid);
    }

    // If transaction is in mempool, apply the delta immediately
    auto it = m_entries.find(txid);
    if (it == m_entries.end()) {
        // Transaction not in mempool yet - delta will be applied when it enters
        return true;
    }

    MempoolEntry* entry = it->second.get();

    // Remove from sorted sets (they use raw pointers, so position depends on fee)
    m_by_fee_rate.erase(entry);
    m_by_ancestor_fee.erase(entry);

    // Update the fee
    CAmount old_fee = entry->GetModifiedFee();
    entry->UpdateFee(fee_delta);
    CAmount new_fee = entry->GetModifiedFee();
    CAmount actual_delta = new_fee - old_fee;

    // Update total fee tracking
    m_total_fee += actual_delta;

    // Update ancestor/descendant fee stats for this entry and its relatives
    // The entry's own ancestor fee needs to be updated
    entry->UpdateAncestorState(0, 0, actual_delta);

    // Update descendant fees for all ancestors
    std::unordered_set<const MempoolEntry*> visited;
    std::vector<const MempoolEntry*> queue;

    for (const auto* parent : entry->GetParents()) {
        queue.push_back(parent);
    }

    while (!queue.empty()) {
        const MempoolEntry* curr = queue.back();
        queue.pop_back();

        if (visited.count(curr)) continue;
        visited.insert(curr);

        // Update descendant fee for this ancestor
        auto anc_it = m_entries.find(curr->GetTxId());
        if (anc_it != m_entries.end()) {
            anc_it->second->UpdateDescendantState(0, 0, actual_delta);
        }

        for (const auto* p : curr->GetParents()) {
            queue.push_back(p);
        }
    }

    // Update ancestor fees for all descendants
    visited.clear();
    queue.clear();

    for (const auto* child : entry->GetChildren()) {
        queue.push_back(child);
    }

    while (!queue.empty()) {
        const MempoolEntry* curr = queue.back();
        queue.pop_back();

        if (visited.count(curr)) continue;
        visited.insert(curr);

        // Update ancestor fee for this descendant
        auto desc_it = m_entries.find(curr->GetTxId());
        if (desc_it != m_entries.end()) {
            desc_it->second->UpdateAncestorState(0, 0, actual_delta);
        }

        for (const auto* c : curr->GetChildren()) {
            queue.push_back(c);
        }
    }

    // Re-insert into sorted sets with new position
    m_by_fee_rate.insert(entry);
    m_by_ancestor_fee.insert(entry);

    // Update pending confirmation tracking with new fee rate
    UpdatePendingConfirmation(entry);

    return true;
}

CAmount Mempool::GetPriorityDelta(const uint256& txid) const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_fee_deltas.find(txid);
    if (it != m_fee_deltas.end()) {
        return it->second;
    }
    return 0;
}

void Mempool::ClearPriorityDeltas()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_fee_deltas.clear();
}

const MempoolEntry* Mempool::GetSpender(const COutPoint& outpoint) const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_outpoint_to_tx.find(outpoint);
    if (it == m_outpoint_to_tx.end()) {
        return nullptr;
    }

    auto entry_it = m_entries.find(it->second);
    if (entry_it == m_entries.end()) {
        return nullptr;
    }

    return entry_it->second.get();
}

bool Mempool::CheckAncestorLimits(const CTransaction& tx, std::string& error) const
{
    const std::string txid_short = tx.GetHash().ToString().substr(0, 16);
    size_t ancestor_count = 1;  // Self
    size_t ancestor_size = GetSerializeSize(tx);

    std::set<uint256> ancestors;
    std::vector<uint256> queue;

    // Find direct parents
    for (const auto& txin : tx.vin) {
        auto it = m_entries.find(txin.prevout.hash);
        if (it != m_entries.end()) {
            queue.push_back(txin.prevout.hash);
        }
    }

    // BFS to find all ancestors
    while (!queue.empty()) {
        uint256 txid = queue.back();
        queue.pop_back();

        if (ancestors.count(txid)) continue;
        ancestors.insert(txid);

        auto it = m_entries.find(txid);
        if (it != m_entries.end()) {
            ancestor_count++;
            ancestor_size += it->second->GetTxSize();

            for (const auto* parent : it->second->GetParents()) {
                queue.push_back(parent->GetTxId());
            }
        }
    }

    if (ancestor_count > m_limits.max_ancestors) {
        error = "too many ancestors";
        logging::GetLogger().Debug(logging::Category::MEMPOOL, "mempool.cpp:CheckAncestorLimits",
            "Ancestor limit exceeded: txid=" + txid_short + "... ancestor_count=" +
            std::to_string(ancestor_count) + " max=" + std::to_string(m_limits.max_ancestors));
        return false;
    }

    if (ancestor_size > m_limits.max_ancestor_size) {
        error = "ancestor package too large";
        logging::GetLogger().Debug(logging::Category::MEMPOOL, "mempool.cpp:CheckAncestorLimits",
            "Ancestor size limit exceeded: txid=" + txid_short + "... ancestor_size=" +
            std::to_string(ancestor_size) + " max=" + std::to_string(m_limits.max_ancestor_size));
        return false;
    }

    return true;
}

bool Mempool::CheckDescendantLimits(const CTransaction& tx, std::string& error) const
{
    const std::string txid_short = tx.GetHash().ToString().substr(0, 16);

    // For a new transaction being added, we need to verify that adding it
    // won't cause any of its parent transactions to exceed descendant limits.
    // This ensures that when this transaction is added as a child of existing
    // mempool entries, those parents don't violate max_descendants or max_descendant_size.

    // Collect all unique parent entries that would gain this tx as a descendant
    std::unordered_set<const MempoolEntry*> affected_parents;
    size_t new_tx_size = GetSerializeSize(tx);

    for (const auto& txin : tx.vin) {
        auto it = m_entries.find(txin.prevout.hash);
        if (it != m_entries.end()) {
            // This parent (and all its ancestors) will gain a new descendant
            affected_parents.insert(it->second.get());
        }
    }

    // For each affected parent, check if adding this tx would exceed limits
    // We need to traverse up through ancestors as well
    std::unordered_set<const MempoolEntry*> checked;
    std::vector<const MempoolEntry*> to_check(affected_parents.begin(), affected_parents.end());

    while (!to_check.empty()) {
        const MempoolEntry* entry = to_check.back();
        to_check.pop_back();

        if (checked.count(entry)) continue;
        checked.insert(entry);

        // Check if adding one more descendant would exceed the limit
        // +1 for the new transaction being added
        if (entry->GetDescendantCount() + 1 > m_limits.max_descendants) {
            error = "too many descendants";
            logging::GetLogger().Debug(logging::Category::MEMPOOL, "mempool.cpp:CheckDescendantLimits",
                "Descendant count limit exceeded: txid=" + txid_short + "... parent=" +
                entry->GetTxId().ToString().substr(0, 16) + " descendant_count=" +
                std::to_string(entry->GetDescendantCount()) + " max=" + std::to_string(m_limits.max_descendants));
            return false;
        }

        // Check if adding the new tx's size would exceed descendant size limit
        if (entry->GetDescendantSize() + new_tx_size > m_limits.max_descendant_size) {
            error = "descendant package too large";
            logging::GetLogger().Debug(logging::Category::MEMPOOL, "mempool.cpp:CheckDescendantLimits",
                "Descendant size limit exceeded: txid=" + txid_short + "... parent=" +
                entry->GetTxId().ToString().substr(0, 16) + " descendant_size=" +
                std::to_string(entry->GetDescendantSize()) + " new_tx_size=" + std::to_string(new_tx_size) +
                " max=" + std::to_string(m_limits.max_descendant_size));
            return false;
        }

        // Add this entry's parents to check (they also gain the descendant)
        for (const auto* parent : entry->GetParents()) {
            to_check.push_back(parent);
        }
    }

    return true;
}

bool SignalsOptInRBF(const CTransaction& tx)
{
    // BIP 125: A transaction signals RBF if any input has nSequence < 0xfffffffe
    for (const auto& txin : tx.vin) {
        if (txin.nSequence < 0xfffffffe) {
            return true;
        }
    }
    return false;
}

// ============================================================================
// Fee Estimation Implementation
// ============================================================================

FeeEstimate Mempool::EstimateSmartFee(int conf_target, bool conservative) const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    FeeEstimate result;
    result.conf_target = conf_target;

    // Validate confirmation target
    if (conf_target < 1 || conf_target > 1008) {
        result.error = "Invalid confirmation target (must be 1-1008)";
        return result;
    }

    // If mempool is empty, return minimum fee rate
    if (m_entries.empty()) {
        result.fee_rate = static_cast<double>(MIN_RELAY_FEE_PER_KB) / 1000.0;  // Convert to int/byte
        result.found = true;
        return result;
    }

    // Get sorted fee rates (ascending order)
    std::vector<double> rates = GetSortedFeeRates();
    if (rates.empty()) {
        result.fee_rate = static_cast<double>(MIN_RELAY_FEE_PER_KB) / 1000.0;
        result.found = true;
        return result;
    }

    // Strategy: For low conf_target, need higher fee rate to get into next blocks
    // For higher conf_target, can use lower fee rate

    // Calculate what percentile we should target based on conf_target
    // conf_target 1: aim for top 10% (90th percentile)
    // conf_target 6: aim for top 50% (50th percentile)
    // conf_target 144: aim for bottom 10% (10th percentile)
    // Linear interpolation between these points

    double targetPercentile;
    if (conf_target == 1) {
        targetPercentile = 0.90;
    } else if (conf_target <= 6) {
        // Linear from 0.90 at 1 to 0.50 at 6
        targetPercentile = 0.90 - (conf_target - 1) * (0.40 / 5.0);
    } else if (conf_target <= 144) {
        // Linear from 0.50 at 6 to 0.10 at 144
        targetPercentile = 0.50 - (conf_target - 6) * (0.40 / 138.0);
    } else {
        // Beyond 144, use 10th percentile
        targetPercentile = 0.10;
    }

    // Apply conservative mode (shift percentile up by 10%)
    if (conservative) {
        targetPercentile = std::min(0.95, targetPercentile + 0.10);
    }

    // Get the fee rate at the target percentile
    // rates are in ascending order, so percentile 0.9 means 90% are below
    size_t idx = static_cast<size_t>(rates.size() * targetPercentile);
    idx = std::min(idx, rates.size() - 1);

    result.fee_rate = rates[idx];

    // Adjust based on historical confirmation data
    if (!m_confirmation_history.empty()) {
        // Find average fee rate that confirmed within conf_target blocks
        double historicalSum = 0;
        size_t historicalCount = 0;

        for (const auto& record : m_confirmation_history) {
            if (record.blocks_to_confirm <= conf_target) {
                historicalSum += record.fee_rate;
                historicalCount++;
            }
        }

        if (historicalCount >= 10) {
            double historicalAvg = historicalSum / historicalCount;
            // Blend current mempool estimate with historical data
            result.fee_rate = (result.fee_rate + historicalAvg) / 2.0;
        }
    }

    // Apply mempool congestion factor
    // If mempool is congested (over 50% of limit), increase estimate
    // SECURITY: Check for zero max_size to prevent division by zero
    if (m_limits.max_size == 0) {
        result.fee_rate = static_cast<double>(MIN_RELAY_FEE_PER_KB) / 1000.0;
        result.found = true;
        return result;
    }
    double usageRatio = static_cast<double>(m_total_bytes) / m_limits.max_size;
    if (usageRatio > 0.5) {
        double congestionFactor = 1.0 + (usageRatio - 0.5) * 2.0;  // Up to 2x at 100%
        result.fee_rate *= congestionFactor;
    }

    // Ensure we don't go below minimum relay fee
    double minFeeRate = static_cast<double>(MIN_RELAY_FEE_PER_KB) / 1000.0;
    result.fee_rate = std::max(result.fee_rate, minFeeRate);

    result.found = true;
    return result;
}

FeeHistogram Mempool::GetFeeHistogram() const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    FeeHistogram histogram;

    if (m_entries.empty()) {
        // Return empty histogram with default buckets
        histogram.buckets.resize(FeeHistogram::NUM_BUCKETS);
        for (size_t i = 0; i < FeeHistogram::NUM_BUCKETS; ++i) {
            double bucketSize = 10.0;  // 10 int/vB per bucket
            histogram.buckets[i].min_fee_rate = i * bucketSize;
            histogram.buckets[i].max_fee_rate = (i + 1) * bucketSize;
        }
        return histogram;
    }

    // Get sorted fee rates
    std::vector<double> rates = GetSortedFeeRates();

    // Determine bucket boundaries
    double minRate = rates.front();
    double maxRate = rates.back();
    histogram.min_fee_rate = minRate;
    histogram.max_fee_rate = maxRate;

    // Use logarithmic buckets for better distribution
    // Buckets: [min, min*r), [min*r, min*r^2), ... where r = (max/min)^(1/N)
    double range = maxRate - minRate;
    if (range < 1.0) range = 1.0;  // Minimum range

    double bucketSize = range / FeeHistogram::NUM_BUCKETS;
    histogram.buckets.resize(FeeHistogram::NUM_BUCKETS);

    // Initialize buckets
    for (size_t i = 0; i < FeeHistogram::NUM_BUCKETS; ++i) {
        histogram.buckets[i].min_fee_rate = minRate + i * bucketSize;
        histogram.buckets[i].max_fee_rate = minRate + (i + 1) * bucketSize;
        histogram.buckets[i].tx_count = 0;
        histogram.buckets[i].total_bytes = 0;
        histogram.buckets[i].total_fees = 0;
    }

    // Make sure the last bucket includes the max
    histogram.buckets.back().max_fee_rate = maxRate + 0.001;

    // Populate buckets
    for (const auto& [txid, entry] : m_entries) {
        double rate = entry->GetFeeRate();
        size_t bucketIdx = 0;

        // Find the appropriate bucket
        if (rate > minRate && bucketSize > 0) {
            bucketIdx = static_cast<size_t>((rate - minRate) / bucketSize);
            bucketIdx = std::min(bucketIdx, FeeHistogram::NUM_BUCKETS - 1);
        }

        histogram.buckets[bucketIdx].tx_count++;
        histogram.buckets[bucketIdx].total_bytes += entry->GetTxSize();
        histogram.buckets[bucketIdx].total_fees += entry->GetFee();
    }

    // Calculate summary statistics
    if (!rates.empty()) {
        double sum = std::accumulate(rates.begin(), rates.end(), 0.0);
        histogram.avg_fee_rate = sum / rates.size();

        size_t mid = rates.size() / 2;
        if (rates.size() % 2 == 0 && rates.size() >= 2) {
            histogram.median_fee_rate = (rates[mid - 1] + rates[mid]) / 2.0;
        } else {
            histogram.median_fee_rate = rates[mid];
        }
    }

    return histogram;
}

void Mempool::RecordConfirmation(const uint256& txid, uint32_t confirm_height)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    // Look up pending confirmation info
    auto it = m_pending_confirmations.find(txid);
    if (it == m_pending_confirmations.end()) {
        return;  // Transaction was not tracked (might have been evicted)
    }

    const PendingTxInfo& info = it->second;

    // Create confirmation record
    ConfirmedTxRecord record;
    record.txid = txid;
    record.fee_rate = info.fee_rate;
    record.entry_time = info.entry_time;
    record.confirm_time = std::chrono::system_clock::now().time_since_epoch().count() / 1000000000;
    record.entry_height = info.entry_height;
    record.confirm_height = confirm_height;
    record.blocks_to_confirm = static_cast<int>(confirm_height - info.entry_height);

    // Add to history (front of deque = most recent)
    m_confirmation_history.push_front(record);

    // Trim history if needed
    while (m_confirmation_history.size() > MAX_CONFIRMATION_RECORDS) {
        m_confirmation_history.pop_back();
    }

    // Remove from pending
    m_pending_confirmations.erase(it);

    // Update current height
    m_current_height = confirm_height;
}

double Mempool::GetMinMempoolFeeRate() const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (m_by_fee_rate.empty()) {
        return static_cast<double>(MIN_RELAY_FEE_PER_KB) / 1000.0;
    }

    // If mempool is not full, return minimum relay fee
    if (m_total_bytes < m_limits.max_size) {
        return static_cast<double>(MIN_RELAY_FEE_PER_KB) / 1000.0;
    }

    // Return the lowest fee rate in the mempool (would be evicted next)
    auto last = std::prev(m_by_fee_rate.end());
    return (*last)->GetFeeRate();
}

double Mempool::GetEstimatedNextBlockFeeRate() const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (m_entries.empty()) {
        return static_cast<double>(MIN_RELAY_FEE_PER_KB) / 1000.0;
    }

    // Estimate based on top transactions that would fit in a block
    // Assume ~1MB block, estimate fee rate at that boundary
    size_t blockSize = 1000000;  // 1 MB
    size_t accumulated = 0;
    double cutoffRate = 0;

    for (const auto* entry : m_by_fee_rate) {
        accumulated += entry->GetTxSize();
        if (accumulated >= blockSize) {
            cutoffRate = entry->GetFeeRate();
            break;
        }
    }

    // If all transactions fit, return the minimum fee rate
    if (cutoffRate == 0 && !m_by_fee_rate.empty()) {
        auto last = std::prev(m_by_fee_rate.end());
        cutoffRate = (*last)->GetFeeRate();
    }

    return std::max(cutoffRate, static_cast<double>(MIN_RELAY_FEE_PER_KB) / 1000.0);
}

void Mempool::UpdatePendingConfirmation(const MempoolEntry* entry)
{
    // Track this transaction for fee estimation
    PendingTxInfo info;
    info.fee_rate = entry->GetFeeRate();
    info.entry_time = entry->GetTime();
    info.entry_height = entry->GetHeight();

    m_pending_confirmations[entry->GetTxId()] = info;
}

void Mempool::RemovePendingConfirmation(const uint256& txid)
{
    m_pending_confirmations.erase(txid);
}

double Mempool::CalculatePercentileFeeRate(double percentile) const
{
    // Already holding lock
    if (m_entries.empty()) {
        return 0;
    }

    std::vector<double> rates = GetSortedFeeRates();
    if (rates.empty()) {
        return 0;
    }

    size_t idx = static_cast<size_t>(rates.size() * percentile);
    idx = std::min(idx, rates.size() - 1);
    return rates[idx];
}

std::vector<double> Mempool::GetSortedFeeRates() const
{
    // Already holding lock
    std::vector<double> rates;
    rates.reserve(m_entries.size());

    for (const auto& [txid, entry] : m_entries) {
        rates.push_back(entry->GetFeeRate());
    }

    std::sort(rates.begin(), rates.end());
    return rates;
}

// =============================================================================
// Persistence
// =============================================================================

// Mempool.dat file format:
// - 4 bytes: magic (0x494E5458 "INTX")
// - 4 bytes: version (currently 1)
// - 4 bytes: tx count
// For each tx:
// - 8 bytes: fee (CAmount)
// - 8 bytes: entry time (int64_t)
// - 4 bytes: entry height (uint32_t)
// - 4 bytes: tx size
// - N bytes: serialized transaction

static constexpr uint32_t MEMPOOL_MAGIC = 0x494E5458;  // "INTX"
static constexpr uint32_t MEMPOOL_VERSION = 1;

bool Mempool::SaveToDisk(const std::filesystem::path& path) const
{
    // Security: Path must be provided by the caller after validation.
    // In Node::InitMempool(), path is derived from m_config.datadir which is
    // validated and canonicalized in Node::Initialize() (requires absolute path,
    // canonicalized, fails on error). GetDefaultPath() only appends "mempool.dat".
    if (path.empty() || path.string().find("..") != std::string::npos) {
        return false;
    }

    std::lock_guard lock(m_mutex);

    // Write to temp file first, then rename (atomic)
    std::filesystem::path tmpPath = path;
    tmpPath += ".new";

    std::ofstream file(tmpPath, std::ios::binary);
    if (!file) {
        return false;
    }

    // Write header
    uint32_t magic = MEMPOOL_MAGIC;
    uint32_t version = MEMPOOL_VERSION;
    uint32_t txCount = static_cast<uint32_t>(m_entries.size());

    file.write(reinterpret_cast<const char*>(&magic), sizeof(magic));
    file.write(reinterpret_cast<const char*>(&version), sizeof(version));
    file.write(reinterpret_cast<const char*>(&txCount), sizeof(txCount));

    // Write each transaction
    for (const auto& [txid, entry] : m_entries) {
        // Write metadata
        CAmount fee = entry->GetFee();
        int64_t time = entry->GetTime();
        uint32_t height = entry->GetHeight();

        file.write(reinterpret_cast<const char*>(&fee), sizeof(fee));
        file.write(reinterpret_cast<const char*>(&time), sizeof(time));
        file.write(reinterpret_cast<const char*>(&height), sizeof(height));

        // Serialize transaction
        DataStream ss;
        entry->GetTx()->Serialize(ss);

        uint32_t txSize = static_cast<uint32_t>(ss.size());
        file.write(reinterpret_cast<const char*>(&txSize), sizeof(txSize));
        file.write(reinterpret_cast<const char*>(ss.data()), txSize);
    }

    file.close();
    if (!file.good()) {
        std::filesystem::remove(tmpPath);
        return false;
    }

    // Atomic rename
    std::error_code ec;
    std::filesystem::rename(tmpPath, path, ec);
    if (ec) {
        std::filesystem::remove(tmpPath);
        return false;
    }

    return true;
}

size_t Mempool::LoadFromDisk(const std::filesystem::path& path, uint32_t current_height)
{
    // Security: Path must be provided by the caller after validation.
    // See SaveToDisk() comment for validation details.
    if (path.empty() || path.string().find("..") != std::string::npos) {
        return 0;
    }

    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return 0;
    }

    // Read and validate header
    uint32_t magic = 0;
    uint32_t version = 0;
    uint32_t txCount = 0;

    file.read(reinterpret_cast<char*>(&magic), sizeof(magic));
    file.read(reinterpret_cast<char*>(&version), sizeof(version));
    file.read(reinterpret_cast<char*>(&txCount), sizeof(txCount));

    if (!file || magic != MEMPOOL_MAGIC || version > MEMPOOL_VERSION) {
        return 0;
    }

    // Limit to reasonable count
    if (txCount > 1000000) {
        return 0;
    }

    size_t loaded = 0;
    int64_t currentTime = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()
    ).count();

    for (uint32_t i = 0; i < txCount && file.good(); ++i) {
        // Read metadata
        CAmount fee = 0;
        int64_t time = 0;
        uint32_t height = 0;
        uint32_t txSize = 0;

        file.read(reinterpret_cast<char*>(&fee), sizeof(fee));
        file.read(reinterpret_cast<char*>(&time), sizeof(time));
        file.read(reinterpret_cast<char*>(&height), sizeof(height));
        file.read(reinterpret_cast<char*>(&txSize), sizeof(txSize));

        if (!file || txSize == 0 || txSize > 4000000) {
            break;
        }

        // Read transaction data
        std::vector<uint8_t> txData(txSize);
        file.read(reinterpret_cast<char*>(txData.data()), txSize);
        if (!file) {
            break;
        }

        // Deserialize transaction
        try {
            DataStream ss(txData);
            CMutableTransaction mtx;
            mtx.Unserialize(ss);
            auto tx = MakeTransactionRef(mtx);

            // Check expiry (use current time, not saved time)
            int64_t age = currentTime - time;
            if (age > m_limits.expiry_time) {
                continue;  // Transaction expired
            }

            // Add to mempool (use current height, not saved height)
            if (AddTx(tx, fee, current_height, false)) {
                ++loaded;
            }
        } catch (const std::ios_base::failure&) {
            // Skip malformed transactions
            continue;
        } catch (const std::exception&) {
            // Skip transactions that cause other errors
            continue;
        }
    }

    return loaded;
}

std::filesystem::path Mempool::GetDefaultPath(const std::filesystem::path& datadir)
{
    return datadir / "mempool.dat";
}

bool Mempool::WaitForSequenceChange(uint64_t current_sequence, std::chrono::milliseconds timeout) const
{
    std::unique_lock<std::mutex> lock(m_sequence_mutex);
    return m_sequence_cv.wait_for(lock, timeout, [&]() {
        return m_sequence.load(std::memory_order_relaxed) > current_sequence;
    });
}

} // namespace mempool
