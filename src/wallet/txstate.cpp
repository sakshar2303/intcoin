// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <wallet/txstate.h>

#include <chrono>

namespace wallet {

// =============================================================================
// String Conversions
// =============================================================================

const char* TxStateToString(TxState state) {
    switch (state) {
        case TxState::CREATED:     return "created";
        case TxState::UNCONFIRMED: return "unconfirmed";
        case TxState::CONFIRMED:   return "confirmed";
        case TxState::FINAL:       return "final";
        case TxState::CONFLICTED:  return "conflicted";
        case TxState::ABANDONED:   return "abandoned";
        case TxState::REPLACED:    return "replaced";
        default:                   return "unknown";
    }
}

const char* TxStateReasonToString(TxStateReason reason) {
    switch (reason) {
        case TxStateReason::NONE:              return "none";
        case TxStateReason::BROADCAST:         return "broadcast";
        case TxStateReason::MEMPOOL_ACCEPT:    return "mempool_accept";
        case TxStateReason::MEMPOOL_REJECT:    return "mempool_reject";
        case TxStateReason::BLOCK_CONFIRMED:   return "block_confirmed";
        case TxStateReason::BLOCK_DISCONNECTED:return "block_disconnected";
        case TxStateReason::DEPTH_REACHED:     return "depth_reached";
        case TxStateReason::CONFLICT_DETECTED: return "conflict_detected";
        case TxStateReason::USER_ABANDONED:    return "user_abandoned";
        case TxStateReason::RBF_REPLACED:      return "rbf_replaced";
        case TxStateReason::EXPIRY:            return "expiry";
        default:                               return "unknown";
    }
}

// =============================================================================
// TxStateManager Implementation
// =============================================================================

void TxStateManager::RegisterTransaction(const uint256& txid) {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (m_states.count(txid)) {
        return;  // Already tracked
    }

    TxStateInfo info;
    info.txid = txid;
    info.state = TxState::CREATED;
    info.created_time = std::chrono::system_clock::to_time_t(
        std::chrono::system_clock::now());

    m_states[txid] = std::move(info);
}

bool TxStateManager::UpdateState(const uint256& txid, TxState new_state, TxStateReason reason) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_states.find(txid);
    if (it == m_states.end()) {
        return false;
    }

    TxState old_state = it->second.state;
    if (old_state == new_state) {
        return true;  // No change needed
    }

    RecordTransition(it->second, old_state, new_state, reason);
    it->second.state = new_state;

    // Unlock before callback to prevent deadlock
    m_mutex.unlock();
    NotifyStateChange(txid, old_state, new_state, reason);
    m_mutex.lock();

    return true;
}

bool TxStateManager::MarkBroadcast(const uint256& txid) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_states.find(txid);
    if (it == m_states.end()) {
        return false;
    }

    it->second.broadcast_time = std::chrono::system_clock::to_time_t(
        std::chrono::system_clock::now());

    return true;
}

bool TxStateManager::MarkInMempool(const uint256& txid) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_states.find(txid);
    if (it == m_states.end()) {
        // Auto-register if not tracked
        TxStateInfo info;
        info.txid = txid;
        info.state = TxState::UNCONFIRMED;
        info.created_time = std::chrono::system_clock::to_time_t(
            std::chrono::system_clock::now());
        info.broadcast_time = info.created_time;
        m_states[txid] = std::move(info);
        return true;
    }

    TxState old_state = it->second.state;
    if (old_state == TxState::CREATED || old_state == TxState::ABANDONED) {
        RecordTransition(it->second, old_state, TxState::UNCONFIRMED, TxStateReason::MEMPOOL_ACCEPT);
        it->second.state = TxState::UNCONFIRMED;

        m_mutex.unlock();
        NotifyStateChange(txid, old_state, TxState::UNCONFIRMED, TxStateReason::MEMPOOL_ACCEPT);
        m_mutex.lock();
    }

    return true;
}

bool TxStateManager::MarkConfirmed(const uint256& txid, int height, const uint256& block_hash) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_states.find(txid);
    if (it == m_states.end()) {
        // Auto-register if not tracked
        TxStateInfo info;
        info.txid = txid;
        info.state = TxState::CONFIRMED;
        info.created_time = std::chrono::system_clock::to_time_t(
            std::chrono::system_clock::now());
        info.confirm_time = info.created_time;
        info.confirmations = 1;
        info.block_height = height;
        info.block_hash = block_hash;
        m_states[txid] = std::move(info);
        return true;
    }

    TxState old_state = it->second.state;
    if (old_state == TxState::FINAL) {
        return true;  // Already final, nothing to do
    }

    it->second.block_height = height;
    it->second.block_hash = block_hash;
    it->second.confirmations = 1;
    it->second.confirm_time = std::chrono::system_clock::to_time_t(
        std::chrono::system_clock::now());

    if (old_state != TxState::CONFIRMED) {
        RecordTransition(it->second, old_state, TxState::CONFIRMED,
                         TxStateReason::BLOCK_CONFIRMED, height, block_hash);
        it->second.state = TxState::CONFIRMED;

        m_mutex.unlock();
        NotifyStateChange(txid, old_state, TxState::CONFIRMED, TxStateReason::BLOCK_CONFIRMED);
        m_mutex.lock();
    }

    return true;
}

bool TxStateManager::UpdateConfirmations(const uint256& txid, int new_confirmations) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_states.find(txid);
    if (it == m_states.end()) {
        return false;
    }

    it->second.confirmations = new_confirmations;

    // Check for finality
    if (it->second.state == TxState::CONFIRMED && new_confirmations >= m_finality_depth) {
        TxState old_state = it->second.state;
        RecordTransition(it->second, old_state, TxState::FINAL, TxStateReason::DEPTH_REACHED);
        it->second.state = TxState::FINAL;

        m_mutex.unlock();
        NotifyStateChange(txid, old_state, TxState::FINAL, TxStateReason::DEPTH_REACHED);
        if (m_finality_callback) {
            m_finality_callback(txid, new_confirmations);
        }
        m_mutex.lock();

        return true;  // State changed to final
    }

    return false;
}

bool TxStateManager::MarkConflicted(const uint256& txid, const uint256& conflicting_txid) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_states.find(txid);
    if (it == m_states.end()) {
        return false;
    }

    TxState old_state = it->second.state;

    // Don't mark confirmed/final transactions as conflicted
    if (old_state == TxState::CONFIRMED || old_state == TxState::FINAL) {
        return false;
    }

    RecordTransition(it->second, old_state, TxState::CONFLICTED, TxStateReason::CONFLICT_DETECTED);
    it->second.state = TxState::CONFLICTED;

    m_mutex.unlock();
    NotifyStateChange(txid, old_state, TxState::CONFLICTED, TxStateReason::CONFLICT_DETECTED);
    if (m_conflict_callback) {
        m_conflict_callback(txid, conflicting_txid);
    }
    m_mutex.lock();

    return true;
}

bool TxStateManager::MarkReplaced(const uint256& txid, const uint256& replacement_txid) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_states.find(txid);
    if (it == m_states.end()) {
        return false;
    }

    TxState old_state = it->second.state;

    // Can't replace confirmed/final transactions
    if (old_state == TxState::CONFIRMED || old_state == TxState::FINAL) {
        return false;
    }

    it->second.replaced_by.push_back(replacement_txid);

    TxStateTransition transition;
    transition.from_state = old_state;
    transition.to_state = TxState::REPLACED;
    transition.reason = TxStateReason::RBF_REPLACED;
    transition.timestamp = std::chrono::system_clock::to_time_t(
        std::chrono::system_clock::now());
    transition.replacing_txid = replacement_txid;
    it->second.history.push_back(transition);

    it->second.state = TxState::REPLACED;

    // Also track the replacement's "replaces" list
    auto repl_it = m_states.find(replacement_txid);
    if (repl_it != m_states.end()) {
        repl_it->second.replaces.push_back(txid);
    }

    m_mutex.unlock();
    NotifyStateChange(txid, old_state, TxState::REPLACED, TxStateReason::RBF_REPLACED);
    m_mutex.lock();

    return true;
}

bool TxStateManager::MarkAbandoned(const uint256& txid) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_states.find(txid);
    if (it == m_states.end()) {
        return false;
    }

    TxState old_state = it->second.state;

    // Can only abandon unconfirmed transactions
    if (old_state != TxState::CREATED && old_state != TxState::UNCONFIRMED) {
        return false;
    }

    RecordTransition(it->second, old_state, TxState::ABANDONED, TxStateReason::USER_ABANDONED);
    it->second.state = TxState::ABANDONED;

    m_mutex.unlock();
    NotifyStateChange(txid, old_state, TxState::ABANDONED, TxStateReason::USER_ABANDONED);
    m_mutex.lock();

    return true;
}

std::vector<uint256> TxStateManager::HandleBlockDisconnect(const uint256& block_hash) {
    std::lock_guard<std::mutex> lock(m_mutex);

    std::vector<uint256> affected;

    for (auto& [txid, info] : m_states) {
        if (info.block_hash == block_hash) {
            TxState old_state = info.state;
            RecordTransition(info, old_state, TxState::UNCONFIRMED,
                             TxStateReason::BLOCK_DISCONNECTED);
            info.state = TxState::UNCONFIRMED;
            info.block_height = -1;
            info.block_hash = uint256();
            info.confirmations = 0;
            info.confirm_time = 0;
            affected.push_back(txid);
        }
    }

    // Notify outside lock
    m_mutex.unlock();
    for (const auto& txid : affected) {
        NotifyStateChange(txid, TxState::CONFIRMED, TxState::UNCONFIRMED,
                          TxStateReason::BLOCK_DISCONNECTED);
    }
    m_mutex.lock();

    return affected;
}

std::optional<TxStateInfo> TxStateManager::GetStateInfo(const uint256& txid) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_states.find(txid);
    if (it == m_states.end()) {
        return std::nullopt;
    }
    return it->second;
}

std::optional<TxState> TxStateManager::GetState(const uint256& txid) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_states.find(txid);
    if (it == m_states.end()) {
        return std::nullopt;
    }
    return it->second.state;
}

bool TxStateManager::IsTracked(const uint256& txid) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_states.count(txid) > 0;
}

std::vector<uint256> TxStateManager::GetTransactionsByState(TxState state) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    std::vector<uint256> result;
    for (const auto& [txid, info] : m_states) {
        if (info.state == state) {
            result.push_back(txid);
        }
    }
    return result;
}

std::vector<uint256> TxStateManager::GetPendingFinality() const {
    return GetTransactionsByState(TxState::CONFIRMED);
}

std::vector<uint256> TxStateManager::GetUnconfirmed() const {
    return GetTransactionsByState(TxState::UNCONFIRMED);
}

std::vector<uint256> TxStateManager::GetReplacementChain(const uint256& txid) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    std::vector<uint256> chain;

    // Find the original transaction in the chain
    uint256 current = txid;
    while (true) {
        auto it = m_states.find(current);
        if (it == m_states.end()) break;

        if (it->second.replaces.empty()) {
            // This is the original
            chain.insert(chain.begin(), current);
            break;
        }
        // Go back to what this one replaced
        current = it->second.replaces[0];
    }

    // Now follow the replacement chain forward
    current = txid;
    while (true) {
        auto it = m_states.find(current);
        if (it == m_states.end()) break;

        if (current != chain.front()) {
            chain.push_back(current);
        }

        if (it->second.replaced_by.empty()) {
            break;
        }
        current = it->second.replaced_by[0];
    }

    return chain;
}

void TxStateManager::SetStateCallback(TxStateCallback callback) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_state_callback = std::move(callback);
}

void TxStateManager::SetFinalityCallback(TxFinalityCallback callback) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_finality_callback = std::move(callback);
}

void TxStateManager::SetConflictCallback(TxConflictCallback callback) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_conflict_callback = std::move(callback);
}

void TxStateManager::ProcessNewBlock(int current_height) {
    std::lock_guard<std::mutex> lock(m_mutex);

    std::vector<std::pair<uint256, int>> finalized;

    for (auto& [txid, info] : m_states) {
        if (info.state == TxState::CONFIRMED && info.block_height > 0) {
            int new_confirmations = current_height - info.block_height + 1;
            info.confirmations = new_confirmations;

            if (new_confirmations >= m_finality_depth) {
                RecordTransition(info, TxState::CONFIRMED, TxState::FINAL,
                                 TxStateReason::DEPTH_REACHED);
                info.state = TxState::FINAL;
                finalized.push_back({txid, new_confirmations});
            }
        }
    }

    // Notify outside lock
    m_mutex.unlock();
    for (const auto& [txid, confirmations] : finalized) {
        NotifyStateChange(txid, TxState::CONFIRMED, TxState::FINAL, TxStateReason::DEPTH_REACHED);
        if (m_finality_callback) {
            m_finality_callback(txid, confirmations);
        }
    }
    m_mutex.lock();
}

size_t TxStateManager::PruneOldTransactions(int64_t max_age) {
    std::lock_guard<std::mutex> lock(m_mutex);

    int64_t cutoff = std::chrono::system_clock::to_time_t(
        std::chrono::system_clock::now()) - max_age;

    size_t pruned = 0;
    for (auto it = m_states.begin(); it != m_states.end(); ) {
        const auto& info = it->second;
        // Only prune abandoned/conflicted/replaced transactions
        if ((info.state == TxState::ABANDONED ||
             info.state == TxState::CONFLICTED ||
             info.state == TxState::REPLACED) &&
            info.created_time < cutoff) {
            it = m_states.erase(it);
            ++pruned;
        } else {
            ++it;
        }
    }

    return pruned;
}

TxStateManager::Stats TxStateManager::GetStats() const {
    std::lock_guard<std::mutex> lock(m_mutex);

    Stats stats;
    stats.total = m_states.size();

    for (const auto& [txid, info] : m_states) {
        switch (info.state) {
            case TxState::CREATED:     ++stats.created; break;
            case TxState::UNCONFIRMED: ++stats.unconfirmed; break;
            case TxState::CONFIRMED:   ++stats.confirmed; break;
            case TxState::FINAL:       ++stats.final; break;
            case TxState::CONFLICTED:  ++stats.conflicted; break;
            case TxState::ABANDONED:   ++stats.abandoned; break;
            case TxState::REPLACED:    ++stats.replaced; break;
        }
    }

    return stats;
}

void TxStateManager::RecordTransition(TxStateInfo& info, TxState from, TxState to,
                                       TxStateReason reason, std::optional<int> height,
                                       std::optional<uint256> block_hash) {
    TxStateTransition transition;
    transition.from_state = from;
    transition.to_state = to;
    transition.reason = reason;
    transition.timestamp = std::chrono::system_clock::to_time_t(
        std::chrono::system_clock::now());
    transition.height = height;
    transition.block_hash = block_hash;
    info.history.push_back(transition);
}

void TxStateManager::NotifyStateChange(const uint256& txid, TxState oldState,
                                        TxState newState, TxStateReason reason) {
    if (m_state_callback) {
        m_state_callback(txid, oldState, newState, reason);
    }
}

} // namespace wallet
