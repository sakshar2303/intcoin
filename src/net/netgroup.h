// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_NET_NETGROUP_H
#define INTCOIN_NET_NETGROUP_H

#include <net/netaddress.h>

#include <cstdint>
#include <functional>
#include <map>
#include <mutex>

namespace net {

/**
 * Network diversity limits for connection management.
 */
struct NetGroupLimits {
    size_t maxOutboundPerGroup{2};   // Maximum outbound connections per network group
    size_t maxInboundPerGroup{4};    // Maximum inbound connections per network group
    size_t minGroupsForOutbound{4};  // Minimum different groups for outbound connections
    size_t targetOutbound{8};        // Target number of outbound connections
    double warnThreshold{0.5};       // Warn if any group has > this fraction of connections
};

/**
 * Default limits.
 */
constexpr size_t DEFAULT_MAX_OUTBOUND_PER_GROUP = 2;
constexpr size_t DEFAULT_MAX_INBOUND_PER_GROUP = 4;
constexpr size_t DEFAULT_MIN_GROUPS_FOR_OUTBOUND = 4;
constexpr size_t DEFAULT_TARGET_OUTBOUND = 8;
constexpr double DEFAULT_WARN_THRESHOLD = 0.5;

/**
 * Network group manager for preventing eclipse attacks.
 *
 * Groups peer addresses by network prefix to ensure connection diversity:
 * - IPv4: /16 prefix (first 2 octets)
 * - IPv6: /32 prefix
 * - Tor: All .onion addresses in one group
 * - I2P: All .i2p addresses in one group
 * - Local: All local addresses in one group
 *
 * Thread-safe: All methods can be called from any thread.
 */
class NetGroupManager {
    mutable std::mutex m_mutex;

    // Connection tracking per group
    std::map<uint64_t, size_t> m_outbound_per_group;
    std::map<uint64_t, size_t> m_inbound_per_group;

    // Configuration
    NetGroupLimits m_limits;

    // Callback for logging warnings (optional)
    std::function<void(const std::string&)> m_warn_callback;

    // Deterministic key for hashing (randomized per instance for privacy)
    uint64_t m_hash_key{0};

public:
    /**
     * Construct with default limits.
     */
    NetGroupManager();

    /**
     * Construct with custom limits.
     *
     * @param limits Connection limits per group
     */
    explicit NetGroupManager(const NetGroupLimits& limits);

    /**
     * Set warning callback for diversity issues.
     *
     * @param callback Function to call with warning messages
     */
    void SetWarnCallback(std::function<void(const std::string&)> callback);

    /**
     * Get deterministic group ID for an address.
     *
     * Group IDs are consistent within a process but different between
     * processes (keyed hash) to prevent group enumeration attacks.
     *
     * @param addr Address to classify
     * @return 64-bit group identifier
     */
    uint64_t GetGroup(const CNetAddr& addr) const;

    /**
     * Check if a new connection to this address would be allowed.
     *
     * Checks connection limits per group and diversity requirements.
     *
     * @param addr Address to connect to
     * @param inbound true for inbound connection, false for outbound
     * @return true if connection is allowed
     */
    bool AllowConnection(const CNetAddr& addr, bool inbound) const;

    /**
     * Record a new connection.
     *
     * Call this after successfully establishing a connection.
     *
     * @param addr Connected address
     * @param inbound true for inbound connection, false for outbound
     */
    void RecordConnection(const CNetAddr& addr, bool inbound);

    /**
     * Remove a connection.
     *
     * Call this when a connection is closed.
     *
     * @param addr Disconnected address
     * @param inbound true for inbound connection, false for outbound
     */
    void RemoveConnection(const CNetAddr& addr, bool inbound);

    /**
     * Get the number of unique groups with active connections.
     *
     * @return Number of distinct groups
     */
    size_t GetGroupCount() const;

    /**
     * Get the number of unique outbound groups.
     *
     * @return Number of distinct outbound groups
     */
    size_t GetOutboundGroupCount() const;

    /**
     * Get the number of unique inbound groups.
     *
     * @return Number of distinct inbound groups
     */
    size_t GetInboundGroupCount() const;

    /**
     * Get connection statistics per group.
     *
     * @return Map of group ID to total connection count
     */
    std::map<uint64_t, size_t> GetGroupStats() const;

    /**
     * Get outbound connection count for a specific group.
     *
     * @param group_id Group identifier
     * @return Number of outbound connections in this group
     */
    size_t GetOutboundCountForGroup(uint64_t group_id) const;

    /**
     * Get inbound connection count for a specific group.
     *
     * @param group_id Group identifier
     * @return Number of inbound connections in this group
     */
    size_t GetInboundCountForGroup(uint64_t group_id) const;

    /**
     * Get total outbound connection count.
     *
     * @return Total number of outbound connections
     */
    size_t GetTotalOutboundCount() const;

    /**
     * Get total inbound connection count.
     *
     * @return Total number of inbound connections
     */
    size_t GetTotalInboundCount() const;

    /**
     * Check diversity and emit warnings if needed.
     *
     * Checks:
     * - If any group has more than warnThreshold of connections
     * - If outbound connections don't have enough group diversity
     */
    void CheckDiversity();

    /**
     * Clear all connection tracking.
     */
    void Clear();

    /**
     * Get current limits.
     */
    const NetGroupLimits& GetLimits() const { return m_limits; }

    /**
     * Update limits.
     *
     * @param limits New limits to apply
     */
    void SetLimits(const NetGroupLimits& limits);

private:
    /**
     * Get group prefix bytes for an address.
     *
     * @param addr Address to extract prefix from
     * @param prefix Output: prefix bytes
     * @param prefix_len Output: number of valid bytes in prefix
     */
    void GetGroupPrefix(const CNetAddr& addr, std::array<uint8_t, 16>& prefix, size_t& prefix_len) const;

    /**
     * Hash prefix bytes to get group ID.
     *
     * @param data Prefix bytes
     * @param len Number of bytes to hash
     * @return 64-bit group ID
     */
    uint64_t HashPrefix(const uint8_t* data, size_t len) const;

    /**
     * Check if outbound diversity requirements are met.
     *
     * @return true if diversity requirements are satisfied
     */
    bool MeetsOutboundDiversity() const;

    /**
     * Get the most dominant group and its fraction of total connections.
     *
     * @param fraction Output: fraction of connections in dominant group
     * @return Group ID of the most connected group
     */
    uint64_t GetDominantGroup(double& fraction) const;
};

} // namespace net

#endif // INTCOIN_NET_NETGROUP_H
