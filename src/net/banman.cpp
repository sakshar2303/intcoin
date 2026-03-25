// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <net/banman.h>

#include <util/logging.h>

#include <chrono>

namespace net {

std::string BanReasonToString(BanReason reason) {
    switch (reason) {
        case BanReason::UNKNOWN: return "unknown";
        case BanReason::MANUAL: return "manual";
        case BanReason::NODE_MISBEHAVING: return "misbehaving";
        case BanReason::INVALID_BLOCK: return "invalid-block";
        case BanReason::INVALID_TX: return "invalid-tx";
        case BanReason::DOS_ATTACK: return "dos-attack";
        default: return "unknown";
    }
}

BanReason ParseBanReason(const std::string& str) {
    if (str == "manual") return BanReason::MANUAL;
    if (str == "misbehaving") return BanReason::NODE_MISBEHAVING;
    if (str == "invalid-block") return BanReason::INVALID_BLOCK;
    if (str == "invalid-tx") return BanReason::INVALID_TX;
    if (str == "dos-attack") return BanReason::DOS_ATTACK;
    return BanReason::UNKNOWN;
}

// ============================================================================
// BanEntry
// ============================================================================

BanEntry::BanEntry(int64_t banUntil, BanReason reason)
    : nBanUntil{banUntil}, banReason{reason}
{
    nCreateTime = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()
    ).count();
}

bool BanEntry::IsExpired(int64_t now) const {
    // Permanent ban
    if (nBanUntil == 0) return false;
    return now >= nBanUntil;
}

// ============================================================================
// BanMan
// ============================================================================

void BanMan::Ban(const CSubNet& subnet, BanReason reason, int64_t duration) {
    std::lock_guard<std::mutex> lock(m_mutex);

    int64_t now = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()
    ).count();

    int64_t banUntil = (duration == 0) ? 0 : now + duration;

    m_banned[subnet] = BanEntry(banUntil, reason);
    m_dirty = true;
}

void BanMan::Ban(const CNetAddr& addr, BanReason reason, int64_t duration) {
    // Ban as /32 (single address)
    CSubNet subnet(addr, addr.IsIPv4() ? 32 : 128);
    Ban(subnet, reason, duration);
}

bool BanMan::Unban(const CSubNet& subnet) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_banned.find(subnet);
    if (it != m_banned.end()) {
        m_banned.erase(it);
        m_dirty = true;
        return true;
    }
    return false;
}

bool BanMan::Unban(const CNetAddr& addr) {
    CSubNet subnet(addr, addr.IsIPv4() ? 32 : 128);
    return Unban(subnet);
}

bool BanMan::IsBanned(const CNetAddr& addr) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    int64_t now = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()
    ).count();

    for (const auto& [subnet, entry] : m_banned) {
        if (!entry.IsExpired(now) && subnet.Match(addr)) {
            return true;
        }
    }
    return false;
}

bool BanMan::IsBanned(const CSubNet& subnet) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    int64_t now = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()
    ).count();

    auto it = m_banned.find(subnet);
    if (it != m_banned.end() && !it->second.IsExpired(now)) {
        return true;
    }
    return false;
}

bool BanMan::GetBanEntry(const CNetAddr& addr, BanEntry& entry) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    int64_t now = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()
    ).count();

    for (const auto& [subnet, banEntry] : m_banned) {
        if (!banEntry.IsExpired(now) && subnet.Match(addr)) {
            entry = banEntry;
            return true;
        }
    }
    return false;
}

std::map<CSubNet, BanEntry> BanMan::GetBanned() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_banned;
}

void BanMan::ClearBanned() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_banned.clear();
    m_dirty = true;
}

void BanMan::SweepBanned() {
    std::lock_guard<std::mutex> lock(m_mutex);

    int64_t now = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()
    ).count();

    for (auto it = m_banned.begin(); it != m_banned.end();) {
        if (it->second.IsExpired(now)) {
            it = m_banned.erase(it);
            m_dirty = true;
        } else {
            ++it;
        }
    }
}

size_t BanMan::Size() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_banned.size();
}

// ============================================================================
// MisbehaviorTracker
// ============================================================================

bool MisbehaviorTracker::Misbehaving(const CNetAddr& addr, int howmuch) {
    std::lock_guard<std::mutex> lock(m_mutex);

    int oldScore = m_scores[addr];
    m_scores[addr] += howmuch;
    int newScore = m_scores[addr];

    bool thresholdExceeded = newScore >= BAN_THRESHOLD;

    logging::GetLogger().Debug(logging::Category::NET, "banman.cpp:Misbehaving",
        "Address " + addr.ToString() + " misbehavior: score " +
        std::to_string(oldScore) + " -> " + std::to_string(newScore) +
        " (+" + std::to_string(howmuch) + ")" +
        (thresholdExceeded ? " [BAN_THRESHOLD reached]" : ""));

    return thresholdExceeded;
}

int MisbehaviorTracker::GetScore(const CNetAddr& addr) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_scores.find(addr);
    if (it != m_scores.end()) {
        return it->second;
    }
    return 0;
}

void MisbehaviorTracker::ClearScore(const CNetAddr& addr) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_scores.erase(addr);
}

void MisbehaviorTracker::ClearAll() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_scores.clear();
}

} // namespace net
