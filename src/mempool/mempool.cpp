// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <mempool/mempool.h>

#include <algorithm>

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
    // Initialize self in ancestor/descendant counts
    m_ancestor_size = GetTxSize();
    m_ancestor_fee = fee;
    m_descendant_size = GetTxSize();
    m_descendant_fee = fee;
}

size_t MempoolEntry::GetTxSize() const
{
    // Serialize and return size
    return ::GetSerializeSize(*m_tx);
}

size_t MempoolEntry::GetTxWeight() const
{
    // For now, weight = size * 4 (no witness discount in post-quantum)
    return GetTxSize() * 4;
}

double MempoolEntry::GetFeeRate() const
{
    size_t size = GetTxSize();
    if (size == 0) return 0;
    return static_cast<double>(m_modified_fee) / static_cast<double>(size);
}

void MempoolEntry::UpdateFee(CAmount delta)
{
    m_modified_fee += delta;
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
    if (rate_a != rate_b) {
        return rate_a > rate_b;  // Higher first
    }
    return a->GetTxId() < b->GetTxId();
}

bool CompareAncestorFeeRate::operator()(const MempoolEntry* a, const MempoolEntry* b) const
{
    // Compare by ancestor package fee rate (fee/size considering ancestors)
    double rate_a = a->GetAncestorSize() > 0 ?
        static_cast<double>(a->GetAncestorFee()) / static_cast<double>(a->GetAncestorSize()) : 0;
    double rate_b = b->GetAncestorSize() > 0 ?
        static_cast<double>(b->GetAncestorFee()) / static_cast<double>(b->GetAncestorSize()) : 0;

    if (rate_a != rate_b) {
        return rate_a > rate_b;  // Higher first
    }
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
    std::lock_guard<std::mutex> lock(m_mutex);

    const uint256& txid = tx->GetHash();

    // Check if already exists
    if (m_entries.count(txid)) {
        return false;
    }

    // Check ancestor limits
    if (!bypass_limits) {
        std::string error;
        if (!CheckAncestorLimits(*tx, error)) {
            return false;
        }
    }

    // Create entry
    auto entry = std::make_unique<MempoolEntry>(tx, fee, std::chrono::system_clock::now().time_since_epoch().count() / 1000000000, height);

    // Add to maps
    AddToMaps(std::move(entry));

    // Trigger callback
    if (m_on_tx_added) {
        m_on_tx_added(tx);
    }

    // Check size limits
    if (!bypass_limits) {
        LimitSize();
    }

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

    // Store entry
    m_entries[txid] = std::move(entry);

    // Update parent/child relationships
    UpdateParentsOf(ptr);
}

void Mempool::UpdateParentsOf(MempoolEntry* entry)
{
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
            std::set<const MempoolEntry*> visited;
            std::vector<MempoolEntry*> to_update;

            // BFS to find all ancestors
            std::vector<const MempoolEntry*> queue = {parent};
            while (!queue.empty()) {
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
    std::set<const MempoolEntry*> visited;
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

    // Remove entry
    m_entries.erase(it);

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

    for (const auto& tx : txs) {
        // Remove transaction and descendants
        const uint256& txid = tx->GetHash();
        auto it = m_entries.find(txid);
        if (it != m_entries.end()) {
            RemoveFromMaps(txid, MempoolRemovalReason::BLOCK);
        }

        // Also remove any transactions that conflict (spend same inputs)
        for (const auto& txin : tx->vin) {
            auto outpoint_it = m_outpoint_to_tx.find(txin.prevout);
            if (outpoint_it != m_outpoint_to_tx.end()) {
                RemoveFromMaps(outpoint_it->second, MempoolRemovalReason::CONFLICT);
            }
        }
    }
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
    std::set<uint256> included;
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
        std::set<const MempoolEntry*> visited;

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

    while (m_total_bytes > m_limits.max_size && !m_entries.empty()) {
        // Remove lowest fee rate transaction
        auto last = std::prev(m_by_fee_rate.end());
        const uint256& txid = (*last)->GetTxId();
        RemoveFromMaps(txid, MempoolRemovalReason::SIZELIMIT);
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
    m_total_bytes = 0;
    m_total_fee = 0;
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

bool Mempool::CheckAncestorLimits(const CTransaction& tx, std::string& error) const
{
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
        return false;
    }

    if (ancestor_size > m_limits.max_ancestor_size) {
        error = "ancestor package too large";
        return false;
    }

    return true;
}

bool Mempool::CheckDescendantLimits(const CTransaction& tx, std::string& error) const
{
    // For a new transaction, descendant limits don't apply to it directly,
    // but we need to check that existing transactions won't exceed limits
    // when this transaction is added as a parent.
    // This is checked when processing child transactions.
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

} // namespace mempool
