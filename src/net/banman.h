// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_NET_BANMAN_H
#define INTCOIN_NET_BANMAN_H

#include <net/netaddress.h>

#include <chrono>
#include <map>
#include <mutex>
#include <string>

namespace net {

/**
 * Reason for banning a peer.
 */
enum class BanReason {
    UNKNOWN = 0,
    MANUAL,           // Manually banned by user
    NODE_MISBEHAVING, // Protocol violation or misbehavior
    INVALID_BLOCK,    // Sent invalid block
    INVALID_TX,       // Sent invalid transaction
    DOS_ATTACK,       // Suspected DoS attack
};

/**
 * Get string representation of ban reason.
 */
std::string BanReasonToString(BanReason reason);

/**
 * Parse ban reason from string.
 */
BanReason ParseBanReason(const std::string& str);

/**
 * Ban entry for a subnet.
 */
struct BanEntry {
    int64_t nBanUntil{0};     // Unix timestamp when ban expires (0 = permanent)
    int64_t nCreateTime{0};   // When ban was created
    BanReason banReason{BanReason::UNKNOWN};

    BanEntry() = default;
    BanEntry(int64_t banUntil, BanReason reason);

    /**
     * Check if ban has expired.
     */
    bool IsExpired(int64_t now) const;

    /**
     * Serialization.
     */
    template<typename Stream>
    void Serialize(Stream& s) const {
        ::Serialize(s, nBanUntil);
        ::Serialize(s, nCreateTime);
        ::Serialize(s, static_cast<uint8_t>(banReason));
    }

    template<typename Stream>
    void Unserialize(Stream& s) {
        ::Unserialize(s, nBanUntil);
        ::Unserialize(s, nCreateTime);
        uint8_t reason;
        ::Unserialize(s, reason);
        banReason = static_cast<BanReason>(reason);
    }
};

/**
 * Default ban duration (24 hours).
 */
constexpr int64_t DEFAULT_MISBEHAVING_BANTIME = 24 * 60 * 60;

/**
 * Manual ban duration (1 year).
 */
constexpr int64_t DEFAULT_MANUAL_BANTIME = 365 * 24 * 60 * 60;

/**
 * Ban manager - tracks banned subnets.
 */
class BanMan {
    mutable std::mutex m_mutex;
    std::map<CSubNet, BanEntry> m_banned;
    bool m_dirty{false};

public:
    BanMan() = default;

    /**
     * Ban a subnet.
     *
     * @param subnet Subnet to ban
     * @param reason Reason for ban
     * @param duration Duration in seconds (0 = permanent)
     */
    void Ban(const CSubNet& subnet, BanReason reason, int64_t duration = DEFAULT_MISBEHAVING_BANTIME);

    /**
     * Ban an address.
     *
     * @param addr Address to ban
     * @param reason Reason for ban
     * @param duration Duration in seconds (0 = permanent)
     */
    void Ban(const CNetAddr& addr, BanReason reason, int64_t duration = DEFAULT_MISBEHAVING_BANTIME);

    /**
     * Unban a subnet.
     *
     * @param subnet Subnet to unban
     * @return true if subnet was banned
     */
    bool Unban(const CSubNet& subnet);

    /**
     * Unban an address.
     *
     * @param addr Address to unban
     * @return true if address was banned
     */
    bool Unban(const CNetAddr& addr);

    /**
     * Check if an address is banned.
     *
     * @param addr Address to check
     * @return true if address is banned
     */
    bool IsBanned(const CNetAddr& addr) const;

    /**
     * Check if a subnet is banned.
     *
     * @param subnet Subnet to check
     * @return true if subnet is banned
     */
    bool IsBanned(const CSubNet& subnet) const;

    /**
     * Get ban entry for an address (if banned).
     *
     * @param addr Address to look up
     * @param entry Output: ban entry
     * @return true if address is banned
     */
    bool GetBanEntry(const CNetAddr& addr, BanEntry& entry) const;

    /**
     * Get all banned subnets.
     *
     * @return Map of subnet to ban entry
     */
    std::map<CSubNet, BanEntry> GetBanned() const;

    /**
     * Clear all bans.
     */
    void ClearBanned();

    /**
     * Remove expired bans.
     */
    void SweepBanned();

    /**
     * Get number of banned subnets.
     */
    size_t Size() const;

    /**
     * Check if banlist has been modified.
     */
    bool IsDirty() const { return m_dirty; }

    /**
     * Clear dirty flag.
     */
    void ClearDirty() { m_dirty = false; }
};

/**
 * Misbehavior tracker - accumulates misbehavior score for peers.
 */
class MisbehaviorTracker {
    mutable std::mutex m_mutex;
    std::map<CNetAddr, int> m_scores;

    static constexpr int BAN_THRESHOLD = 100;

public:
    /**
     * Record misbehavior for an address.
     *
     * @param addr Address that misbehaved
     * @param howmuch Score to add
     * @return true if address should be banned
     */
    bool Misbehaving(const CNetAddr& addr, int howmuch);

    /**
     * Get misbehavior score for an address.
     */
    int GetScore(const CNetAddr& addr) const;

    /**
     * Clear score for an address.
     */
    void ClearScore(const CNetAddr& addr);

    /**
     * Clear all scores.
     */
    void ClearAll();
};

} // namespace net

#endif // INTCOIN_NET_BANMAN_H
