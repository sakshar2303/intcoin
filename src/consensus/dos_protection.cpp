// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <consensus/dos_protection.h>
#include <util/logging.h>
#include <util/overflow.h>

namespace consensus {

// ============================================================================
// DoS Category Helpers
// ============================================================================

const char* DoSCategoryToString(DoSCategory category) {
    switch (category) {
        case DoSCategory::INVALID_BLOCK:        return "invalid-block";
        case DoSCategory::INVALID_TRANSACTION:  return "invalid-tx";
        case DoSCategory::INVALID_HEADER:       return "invalid-header";
        case DoSCategory::INVALID_SIGNATURE:    return "invalid-signature";
        case DoSCategory::OVERSIZED_MESSAGE:    return "oversized-message";
        case DoSCategory::RATE_LIMIT_EXCEEDED:  return "rate-limit";
        case DoSCategory::MALFORMED_MESSAGE:    return "malformed-message";
        case DoSCategory::RESOURCE_EXHAUSTION:  return "resource-exhaustion";
        case DoSCategory::CHECKPOINT_VIOLATION: return "checkpoint-violation";
        case DoSCategory::PROTOCOL_VIOLATION:   return "protocol-violation";
        default:                                return "unknown";
    }
}

int GetDefaultDoSScore(DoSCategory category) {
    switch (category) {
        case DoSCategory::INVALID_BLOCK:        return 100;  // Immediate ban
        case DoSCategory::INVALID_TRANSACTION:  return 10;
        case DoSCategory::INVALID_HEADER:       return 20;
        case DoSCategory::INVALID_SIGNATURE:    return 5;
        case DoSCategory::OVERSIZED_MESSAGE:    return 10;
        case DoSCategory::RATE_LIMIT_EXCEEDED:  return 5;
        case DoSCategory::MALFORMED_MESSAGE:    return 10;
        case DoSCategory::RESOURCE_EXHAUSTION:  return 20;
        case DoSCategory::CHECKPOINT_VIOLATION: return 100;  // Immediate ban
        case DoSCategory::PROTOCOL_VIOLATION:   return 10;
        default:                                return 1;
    }
}

// ============================================================================
// PeerDoSState
// ============================================================================

bool PeerDoSState::AddScore(int amount, const std::string& reason) {
    score += amount;
    misbehavior_count++;
    last_misbehavior = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()
        ).count()
    );

    if (score >= 100 && !banned) {
        banned = true;
        ban_time = last_misbehavior;
        ban_reason = reason;
        return true;  // Should ban
    }

    return false;
}

void PeerDoSState::DecayScore(uint64_t now) {
    // Decay 1 point per minute
    if (last_misbehavior > 0 && now > last_misbehavior) {
        uint64_t elapsed_minutes = (now - last_misbehavior) / 60;
        if (elapsed_minutes > 0) {
            score = std::max(0, score - static_cast<int>(elapsed_minutes));
            last_misbehavior = now;
        }
    }
}

// ============================================================================
// RateLimiter
// ============================================================================

RateLimiter::RateLimiter(double rate_per_second, size_t burst_size)
    : m_rate(rate_per_second)
    , m_capacity(burst_size)
    , m_tokens(static_cast<double>(burst_size))
    , m_last_refill(std::chrono::steady_clock::now())
{}

bool RateLimiter::TryConsume(size_t count) {
    std::lock_guard<std::mutex> lock(m_mutex);

    Refill();

    if (m_tokens >= static_cast<double>(count)) {
        m_tokens -= static_cast<double>(count);
        return true;
    }

    return false;
}

size_t RateLimiter::GetTokens() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return static_cast<size_t>(m_tokens);
}

void RateLimiter::Reset() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_tokens = static_cast<double>(m_capacity);
    m_last_refill = std::chrono::steady_clock::now();
}

void RateLimiter::Refill() {
    auto now = std::chrono::steady_clock::now();
    auto elapsed = std::chrono::duration<double>(now - m_last_refill).count();

    m_tokens = std::min(
        static_cast<double>(m_capacity),
        m_tokens + elapsed * m_rate
    );
    m_last_refill = now;
}

// ============================================================================
// ValidationCostTracker
// ============================================================================

bool ValidationCostTracker::StartValidation(const uint256& item_hash, size_t item_size) {
    std::lock_guard<std::mutex> lock(m_mutex);

    // Check if already validating
    if (m_in_progress.count(item_hash)) {
        return false;
    }

    // Check concurrent validation limit
    if (m_in_progress.size() >= m_max_concurrent) {
        return false;
    }

    // Check total size limit (with overflow protection)
    size_t total_size = item_size;
    for (const auto& [hash, entry] : m_in_progress) {
        if (util::AddOverflow(total_size, entry.size, &total_size)) {
            return false;  // Overflow - reject to prevent resource exhaustion
        }
    }
    if (total_size > m_max_total_size) {
        return false;
    }

    // Add entry
    ValidationEntry entry;
    entry.hash = item_hash;
    entry.size = item_size;
    entry.start_time = std::chrono::steady_clock::now();
    m_in_progress[item_hash] = entry;

    return true;
}

void ValidationCostTracker::CompleteValidation(const uint256& item_hash, bool success,
                                                uint32_t /* sigops */) {
    std::lock_guard<std::mutex> lock(m_mutex);

    m_in_progress.erase(item_hash);

    if (success) {
        ++m_total_validated;
    } else {
        ++m_total_failed;
    }
}

void ValidationCostTracker::CancelValidation(const uint256& item_hash) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_in_progress.erase(item_hash);
}

bool ValidationCostTracker::IsValidating(const uint256& item_hash) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_in_progress.count(item_hash) > 0;
}

ValidationCostTracker::Load ValidationCostTracker::GetLoad() const {
    std::lock_guard<std::mutex> lock(m_mutex);

    Load load;
    load.items_in_progress = m_in_progress.size();
    load.total_size_in_progress = 0;
    for (const auto& [hash, entry] : m_in_progress) {
        // Use saturating add to prevent overflow in stats (safe to saturate)
        load.total_size_in_progress = util::SaturatingAdd(load.total_size_in_progress, entry.size);
    }
    load.total_validated = m_total_validated.load();
    load.total_failed = m_total_failed.load();

    return load;
}

// ============================================================================
// DoSProtection
// ============================================================================

DoSProtection::DoSProtection() {
    // Initialize default rate limiters
    m_rate_limiters["block_validation"] = std::make_unique<RateLimiter>(10.0, 50);
    m_rate_limiters["tx_validation"] = std::make_unique<RateLimiter>(1000.0, 5000);
    m_rate_limiters["signature_verification"] = std::make_unique<RateLimiter>(500.0, 2000);
    m_rate_limiters["header_validation"] = std::make_unique<RateLimiter>(100.0, 500);
    m_rate_limiters["peer_connection"] = std::make_unique<RateLimiter>(5.0, 20);
}

bool DoSProtection::RecordMisbehavior(int64_t peer_id, DoSCategory category,
                                       const std::string& details) {
    std::lock_guard<std::mutex> lock(m_mutex);

    ++m_total_misbehaviors;

    auto& state = m_peer_states[peer_id];
    int score = GetDefaultDoSScore(category);
    std::string reason = std::string(DoSCategoryToString(category));
    if (!details.empty()) {
        reason += ": " + details;
    }

    bool should_ban = state.AddScore(score, reason);

    if (should_ban) {
        ++m_total_bans;
        logging::GetLogger().Warning(
            logging::Category::NET,
            __FILE__,
            logging::FormatLogMessage(
                "DoS: Banning peer %lld (score=%d, reason=%s)",
                static_cast<long long>(peer_id), state.score, reason.c_str()
            )
        );
    }

    return should_ban;
}

bool DoSProtection::IsBanned(int64_t peer_id) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_peer_states.find(peer_id);
    if (it == m_peer_states.end()) {
        return false;
    }

    return it->second.ShouldBan();
}

std::optional<PeerDoSState> DoSProtection::GetPeerState(int64_t peer_id) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_peer_states.find(peer_id);
    if (it == m_peer_states.end()) {
        return std::nullopt;
    }

    return it->second;
}

void DoSProtection::Clear() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_peer_states.clear();
}

void DoSProtection::DecayScores() {
    std::lock_guard<std::mutex> lock(m_mutex);

    uint64_t now = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()
        ).count()
    );

    for (auto& [peer_id, state] : m_peer_states) {
        state.DecayScore(now);
    }

    // Remove peers with zero score and not banned
    for (auto it = m_peer_states.begin(); it != m_peer_states.end(); ) {
        if (it->second.score == 0 && !it->second.banned) {
            it = m_peer_states.erase(it);
        } else {
            ++it;
        }
    }
}

RateLimiter& DoSProtection::GetRateLimiter(const std::string& operation) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_rate_limiters.find(operation);
    if (it == m_rate_limiters.end()) {
        // Create default rate limiter for unknown operations
        m_rate_limiters[operation] = std::make_unique<RateLimiter>(100.0, 500);
        return *m_rate_limiters[operation];
    }

    return *it->second;
}

DoSProtection::Stats DoSProtection::GetStats() const {
    std::lock_guard<std::mutex> lock(m_mutex);

    Stats stats;
    stats.tracked_peers = m_peer_states.size();
    stats.banned_peers = 0;
    for (const auto& [peer_id, state] : m_peer_states) {
        if (state.banned) {
            ++stats.banned_peers;
        }
    }
    stats.total_misbehaviors = m_total_misbehaviors.load();
    stats.total_bans = m_total_bans.load();

    return stats;
}

// ============================================================================
// Global Instance
// ============================================================================

static DoSProtection s_dos_protection;

DoSProtection& GetDoSProtection() {
    return s_dos_protection;
}

// ============================================================================
// ValidationGuard
// ============================================================================

ValidationGuard::ValidationGuard(const uint256& hash, size_t size)
    : m_hash(hash)
    , m_valid(false)
    , m_completed(false)
    , m_sigops(0)
{
    m_valid = GetDoSProtection().GetValidationTracker().StartValidation(hash, size);
}

ValidationGuard::~ValidationGuard() {
    if (m_valid && !m_completed) {
        GetDoSProtection().GetValidationTracker().CancelValidation(m_hash);
    }
}

void ValidationGuard::SetSuccess(uint32_t sigops) {
    if (m_valid && !m_completed) {
        m_sigops = sigops;
        m_completed = true;
        GetDoSProtection().GetValidationTracker().CompleteValidation(m_hash, true, sigops);
    }
}

} // namespace consensus
