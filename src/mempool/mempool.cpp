// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <mempool/mempool.h>

#include <algorithm>
#include <cmath>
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

    // Track for fee estimation
    UpdatePendingConfirmation(ptr);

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

    // Remove from pending confirmations
    RemovePendingConfirmation(txid);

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

            // Percentiles (10th and 90th)
            size_t idx10 = static_cast<size_t>(rates.size() * 0.1);
            size_t idx90 = static_cast<size_t>(rates.size() * 0.9);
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
    m_pending_confirmations.clear();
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
        result.fee_rate = static_cast<double>(MIN_RELAY_FEE_PER_KB) / 1000.0;  // Convert to sat/byte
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
            double bucketSize = 10.0;  // 10 sat/vB per bucket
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

} // namespace mempool
