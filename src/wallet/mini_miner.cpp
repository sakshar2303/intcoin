// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <wallet/mini_miner.h>

#include <mempool/mempool.h>
#include <mining/block_template.h>
#include <util/logging.h>

#include <algorithm>
#include <numeric>
#include <queue>

namespace wallet {

// Maximum block weight used to determine the block boundary
static constexpr size_t MINI_MINER_MAX_BLOCK_WEIGHT = mining::DEFAULT_BLOCK_MAX_WEIGHT;

double MiniMiner::MiniMinerEntry::GetAncestorFeeRate() const {
    CAmount ancestor_fee = fee;
    int64_t ancestor_vsize = vsize;

    // Note: ancestors includes self, so iterate to sum all ancestor fees/vsizes.
    // However, we store only txids in the ancestor set - the actual fee/vsize
    // lookup happens in the MiniMiner methods that call this. For the entry
    // itself, we return its own fee rate as a baseline.
    if (vsize > 0) {
        return static_cast<double>(fee) / static_cast<double>(vsize);
    }
    return 0.0;
}

MiniMiner::MiniMiner(const mempool::Mempool& mempool, const std::vector<COutPoint>& outpoints) {
    BuildDependencyGraph(mempool, outpoints);
}

void MiniMiner::BuildDependencyGraph(const mempool::Mempool& mempool,
                                     const std::vector<COutPoint>& outpoints) {
    m_ready = false;
    m_entries.clear();
    m_outpoint_to_tx.clear();

    if (outpoints.empty()) {
        return;
    }

    // Collect all unique txids referenced by the outpoints
    std::set<uint256> target_txids;
    for (const auto& outpoint : outpoints) {
        target_txids.insert(outpoint.hash);
    }

    // For each target txid, check if it's in the mempool and build the cluster
    std::set<uint256> visited;
    std::queue<uint256> to_process;

    for (const auto& txid : target_txids) {
        if (!mempool.Exists(txid)) {
            continue;
        }
        if (visited.insert(txid).second) {
            to_process.push(txid);
        }
    }

    if (to_process.empty()) {
        LOG_DEBUG(logging::Category::WALLET,
            "MiniMiner: no outpoint txids found in mempool");
        return;
    }

    // BFS to find the full cluster (ancestors and descendants)
    while (!to_process.empty()) {
        uint256 txid = to_process.front();
        to_process.pop();

        const mempool::MempoolEntry* entry = mempool.GetEntry(txid);
        if (!entry) {
            continue;
        }

        // Create a MiniMinerEntry for this transaction
        MiniMinerEntry mme;
        mme.txid = txid;
        mme.fee = entry->GetModifiedFee();
        mme.vsize = static_cast<int64_t>(entry->GetTxSize());
        mme.feeRate = (mme.vsize > 0)
            ? static_cast<double>(mme.fee) / static_cast<double>(mme.vsize)
            : 0.0;
        mme.ancestors.insert(txid);   // Self is always an ancestor
        mme.descendants.insert(txid); // Self is always a descendant

        // Walk parents (ancestors)
        for (const auto* parent : entry->GetParents()) {
            const uint256& parent_txid = parent->GetTxId();
            mme.ancestors.insert(parent_txid);
            if (visited.insert(parent_txid).second) {
                to_process.push(parent_txid);
            }
        }

        // Walk children (descendants)
        for (const auto* child : entry->GetChildren()) {
            const uint256& child_txid = child->GetTxId();
            mme.descendants.insert(child_txid);
            if (visited.insert(child_txid).second) {
                to_process.push(child_txid);
            }
        }

        m_entries[txid] = std::move(mme);
    }

    // Compute transitive closures for ancestors and descendants.
    // The BFS above only captured direct parents/children; we need the full
    // transitive closure for accurate ancestor fee rate calculation.
    bool changed = true;
    while (changed) {
        changed = false;
        for (auto& [txid, entry] : m_entries) {
            size_t old_anc_size = entry.ancestors.size();
            size_t old_desc_size = entry.descendants.size();

            // For each ancestor, add their ancestors too
            std::set<uint256> new_ancestors = entry.ancestors;
            for (const auto& anc_txid : entry.ancestors) {
                auto it = m_entries.find(anc_txid);
                if (it != m_entries.end()) {
                    new_ancestors.insert(it->second.ancestors.begin(),
                                        it->second.ancestors.end());
                }
            }
            entry.ancestors = std::move(new_ancestors);

            // For each descendant, add their descendants too
            std::set<uint256> new_descendants = entry.descendants;
            for (const auto& desc_txid : entry.descendants) {
                auto it = m_entries.find(desc_txid);
                if (it != m_entries.end()) {
                    new_descendants.insert(it->second.descendants.begin(),
                                           it->second.descendants.end());
                }
            }
            entry.descendants = std::move(new_descendants);

            if (entry.ancestors.size() != old_anc_size ||
                entry.descendants.size() != old_desc_size) {
                changed = true;
            }
        }
    }

    // Build outpoint-to-tx map for the requested outpoints
    for (const auto& outpoint : outpoints) {
        if (m_entries.count(outpoint.hash)) {
            m_outpoint_to_tx[outpoint] = outpoint.hash;
        }
    }

    if (!m_entries.empty()) {
        m_ready = true;
        LOG_DEBUG(logging::Category::WALLET,
            FormatLogMessage("MiniMiner: built dependency graph with %d entries for %d outpoints",
                             m_entries.size(), outpoints.size()));
    }
}

double MiniMiner::CalcAncestorFeeRate(const uint256& txid,
                                      const std::map<uint256, MiniMinerEntry>& entries) {
    auto it = entries.find(txid);
    if (it == entries.end()) {
        return 0.0;
    }

    CAmount total_fee = 0;
    int64_t total_vsize = 0;
    for (const auto& anc_txid : it->second.ancestors) {
        auto anc_it = entries.find(anc_txid);
        if (anc_it != entries.end()) {
            total_fee += anc_it->second.fee;
            total_vsize += anc_it->second.vsize;
        }
    }

    if (total_vsize <= 0) {
        return 0.0;
    }
    return static_cast<double>(total_fee) / static_cast<double>(total_vsize);
}

std::vector<uint256> MiniMiner::Linearize() {
    std::vector<uint256> result;
    result.reserve(m_entries.size());

    // Work on a copy so we can modify ancestor sets during linearization
    auto entries_copy = m_entries;

    while (!entries_copy.empty()) {
        // Find the entry with the highest ancestor fee rate
        uint256 best_txid;
        double best_rate = -1.0;

        for (const auto& [txid, entry] : entries_copy) {
            double rate = CalcAncestorFeeRate(txid, entries_copy);
            if (rate > best_rate) {
                best_rate = rate;
                best_txid = txid;
            }
        }

        if (best_txid.IsNull()) {
            break;
        }

        // Add this transaction to the linearized order
        result.push_back(best_txid);

        // Remove this transaction from all other entries' ancestor/descendant sets
        for (auto& [txid, entry] : entries_copy) {
            entry.ancestors.erase(best_txid);
            entry.descendants.erase(best_txid);
        }

        // Remove the selected entry
        entries_copy.erase(best_txid);
    }

    return result;
}

CAmount MiniMiner::CalculateBumpFee(int target_blocks) {
    if (!m_ready || m_entries.empty()) {
        return 0;
    }

    // Get the block boundary fee rate
    double boundary_rate = GetBlockBoundaryFeeRate();
    if (boundary_rate <= 0.0) {
        return 0;
    }

    // For each outpoint's transaction, calculate how much additional fee
    // is needed for its ancestor package to exceed the boundary rate.
    // We use the first outpoint's transaction as the target.
    if (m_outpoint_to_tx.empty()) {
        return 0;
    }

    const uint256& target_txid = m_outpoint_to_tx.begin()->second;
    auto it = m_entries.find(target_txid);
    if (it == m_entries.end()) {
        return 0;
    }

    // Calculate current ancestor fee rate for the target
    CAmount ancestor_fee = 0;
    int64_t ancestor_vsize = 0;
    for (const auto& anc_txid : it->second.ancestors) {
        auto anc_it = m_entries.find(anc_txid);
        if (anc_it != m_entries.end()) {
            ancestor_fee += anc_it->second.fee;
            ancestor_vsize += anc_it->second.vsize;
        }
    }

    if (ancestor_vsize <= 0) {
        return 0;
    }

    double current_rate = static_cast<double>(ancestor_fee) / static_cast<double>(ancestor_vsize);

    if (current_rate >= boundary_rate) {
        // Already above the boundary - no bump needed
        return 0;
    }

    // Calculate the fee needed: boundary_rate * ancestor_vsize - ancestor_fee
    CAmount needed_fee = static_cast<CAmount>(
        boundary_rate * static_cast<double>(ancestor_vsize)) - ancestor_fee;

    // Ensure at least 1 base unit bump
    return std::max(needed_fee, CAmount{1});
}

std::map<COutPoint, CAmount> MiniMiner::CalculateBumpFees(int target_blocks) {
    std::map<COutPoint, CAmount> result;

    if (!m_ready || m_entries.empty()) {
        for (const auto& [outpoint, txid] : m_outpoint_to_tx) {
            result[outpoint] = 0;
        }
        return result;
    }

    double boundary_rate = GetBlockBoundaryFeeRate();

    for (const auto& [outpoint, txid] : m_outpoint_to_tx) {
        auto it = m_entries.find(txid);
        if (it == m_entries.end()) {
            result[outpoint] = 0;
            continue;
        }

        // Calculate ancestor fee rate for this transaction
        CAmount ancestor_fee = 0;
        int64_t ancestor_vsize = 0;
        for (const auto& anc_txid : it->second.ancestors) {
            auto anc_it = m_entries.find(anc_txid);
            if (anc_it != m_entries.end()) {
                ancestor_fee += anc_it->second.fee;
                ancestor_vsize += anc_it->second.vsize;
            }
        }

        if (ancestor_vsize <= 0 || boundary_rate <= 0.0) {
            result[outpoint] = 0;
            continue;
        }

        double current_rate = static_cast<double>(ancestor_fee) /
                              static_cast<double>(ancestor_vsize);

        if (current_rate >= boundary_rate) {
            result[outpoint] = 0;
        } else {
            CAmount needed = static_cast<CAmount>(
                boundary_rate * static_cast<double>(ancestor_vsize)) - ancestor_fee;
            result[outpoint] = std::max(needed, CAmount{1});
        }
    }

    return result;
}

double MiniMiner::GetBlockBoundaryFeeRate() const {
    if (m_cached_boundary_feerate.has_value()) {
        return *m_cached_boundary_feerate;
    }

    if (!m_ready || m_entries.empty()) {
        m_cached_boundary_feerate = 0.0;
        return 0.0;
    }

    // Linearize all entries by ancestor fee rate and find where the block
    // weight limit is reached. The fee rate at that boundary is the minimum
    // fee rate to get into the next block.

    // Collect entries sorted by individual fee rate (descending) as a proxy
    // for the block assembly order
    struct SortEntry {
        uint256 txid;
        double feeRate;
        int64_t vsize;
    };

    std::vector<SortEntry> sorted;
    sorted.reserve(m_entries.size());
    for (const auto& [txid, entry] : m_entries) {
        sorted.push_back({txid, entry.feeRate, entry.vsize});
    }

    std::sort(sorted.begin(), sorted.end(),
              [](const SortEntry& a, const SortEntry& b) {
                  return a.feeRate > b.feeRate;
              });

    // Walk through sorted entries accumulating weight until we hit the limit
    int64_t accumulated_weight = 0;
    double boundary_rate = 0.0;

    for (const auto& se : sorted) {
        int64_t weight = se.vsize * 4; // No witness discount in INTcoin
        accumulated_weight += weight;

        if (accumulated_weight >= static_cast<int64_t>(MINI_MINER_MAX_BLOCK_WEIGHT)) {
            boundary_rate = se.feeRate;
            break;
        }
        boundary_rate = se.feeRate;
    }

    // If all transactions fit in one block, the boundary rate is the lowest
    // fee rate in the set (everything would get in)
    m_cached_boundary_feerate = boundary_rate;
    return boundary_rate;
}

} // namespace wallet
