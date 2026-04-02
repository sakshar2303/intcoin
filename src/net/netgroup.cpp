// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <net/netgroup.h>

#include <crypto/crypto.h>
#include <util/logging.h>

#include <random>
#include <sstream>

namespace net {

// Special group IDs for overlay networks
static constexpr uint64_t GROUP_TOR = 0x0001'0000'0000'0001ULL;
static constexpr uint64_t GROUP_I2P = 0x0001'0000'0000'0002ULL;
static constexpr uint64_t GROUP_LOCAL = 0x0001'0000'0000'0003ULL;
static constexpr uint64_t GROUP_CJDNS = 0x0001'0000'0000'0004ULL;

// ============================================================================
// NetGroupManager
// ============================================================================

NetGroupManager::NetGroupManager()
    : m_limits{}
{
    // Initialize with random key for hash privacy
    std::random_device rd;
    std::mt19937_64 gen(rd());
    m_hash_key = gen();
}

NetGroupManager::NetGroupManager(const NetGroupLimits& limits)
    : m_limits{limits}
{
    // Initialize with random key for hash privacy
    std::random_device rd;
    std::mt19937_64 gen(rd());
    m_hash_key = gen();
}

void NetGroupManager::SetWarnCallback(std::function<void(const std::string&)> callback)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_warn_callback = std::move(callback);
}

void NetGroupManager::GetGroupPrefix(const CNetAddr& addr, std::array<uint8_t, 16>& prefix, size_t& prefix_len) const
{
    prefix.fill(0);
    prefix_len = 0;

    switch (addr.GetNetwork()) {
        case Network::IPV4: {
            // /16 prefix: first 2 octets
            auto ipv4 = addr.GetIPv4();
            prefix[0] = ipv4[0];
            prefix[1] = ipv4[1];
            prefix_len = 2;
            break;
        }
        case Network::IPV6: {
            // /32 prefix: first 4 octets
            auto ipv6 = addr.GetIPv6();
            prefix[0] = ipv6[0];
            prefix[1] = ipv6[1];
            prefix[2] = ipv6[2];
            prefix[3] = ipv6[3];
            prefix_len = 4;
            break;
        }
        case Network::ONION:
        case Network::I2P:
        case Network::CJDNS:
        case Network::INTERNAL:
        case Network::UNROUTABLE:
            // These use special group IDs, not prefix hashing
            prefix_len = 0;
            break;
    }
}

uint64_t NetGroupManager::HashPrefix(const uint8_t* data, size_t len) const
{
    // Use SHA3-256 with the instance key mixed in for deterministic hashing
    // Take first 8 bytes of hash as group ID
    auto hasher = crypto::GetHasher();

    // Mix in the instance key
    uint8_t key_bytes[8];
    for (size_t i = 0; i < 8; ++i) {
        key_bytes[i] = static_cast<uint8_t>(m_hash_key >> (i * 8));
    }

    hasher->Init();
    hasher->Update(crypto::ByteSpan{key_bytes, 8});
    hasher->Update(crypto::ByteSpan{data, len});

    crypto::HashBytes hash = hasher->Finalize();

    // Extract 64-bit group ID from hash
    uint64_t group_id = 0;
    for (size_t i = 0; i < 8; ++i) {
        group_id |= static_cast<uint64_t>(hash[i]) << (i * 8);
    }

    // Ensure we don't collide with special group IDs
    // Clear the top bit to avoid collision with 0x0001... range
    group_id &= 0x0000'FFFF'FFFF'FFFFULL;

    return group_id;
}

uint64_t NetGroupManager::GetGroup(const CNetAddr& addr) const
{
    // Handle special network types
    switch (addr.GetNetwork()) {
        case Network::ONION:
            return GROUP_TOR;
        case Network::I2P:
            return GROUP_I2P;
        case Network::CJDNS:
            return GROUP_CJDNS;
        case Network::INTERNAL:
        case Network::UNROUTABLE:
            return GROUP_LOCAL;
        default:
            break;
    }

    // Check for local addresses
    if (addr.IsLocal() || addr.IsRFC1918() || addr.IsRFC4193()) {
        return GROUP_LOCAL;
    }

    // Extract and hash the network prefix
    std::array<uint8_t, 16> prefix;
    size_t prefix_len;
    GetGroupPrefix(addr, prefix, prefix_len);

    if (prefix_len == 0) {
        // Fallback for unknown types
        return GROUP_LOCAL;
    }

    return HashPrefix(prefix.data(), prefix_len);
}

bool NetGroupManager::AllowConnection(const CNetAddr& addr, bool inbound) const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    uint64_t group = GetGroup(addr);

    if (inbound) {
        auto it = m_inbound_per_group.find(group);
        size_t current_count = (it != m_inbound_per_group.end()) ? it->second : 0;

        logging::GetLogger().Debug(logging::Category::NET, "netgroup.cpp:AllowConnection",
            "Inbound check for " + addr.ToString() + ": group=0x" +
            ([](uint64_t g) {
                char buf[17];
                snprintf(buf, sizeof(buf), "%016llx", (unsigned long long)g);
                return std::string(buf);
            })(group) +
            " count=" + std::to_string(current_count) +
            " limit=" + std::to_string(m_limits.maxInboundPerGroup));

        if (it != m_inbound_per_group.end()) {
            if (it->second >= m_limits.maxInboundPerGroup) {
                return false;
            }
        }
    } else {
        auto it = m_outbound_per_group.find(group);
        size_t current_count = (it != m_outbound_per_group.end()) ? it->second : 0;

        logging::GetLogger().Debug(logging::Category::NET, "netgroup.cpp:AllowConnection",
            "Outbound check for " + addr.ToString() + ": group=0x" +
            ([](uint64_t g) {
                char buf[17];
                snprintf(buf, sizeof(buf), "%016llx", (unsigned long long)g);
                return std::string(buf);
            })(group) +
            " count=" + std::to_string(current_count) +
            " limit=" + std::to_string(m_limits.maxOutboundPerGroup));

        if (it != m_outbound_per_group.end()) {
            if (it->second >= m_limits.maxOutboundPerGroup) {
                return false;
            }
        }
    }

    return true;
}

void NetGroupManager::RecordConnection(const CNetAddr& addr, bool inbound)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    uint64_t group = GetGroup(addr);

    if (inbound) {
        m_inbound_per_group[group]++;
    } else {
        m_outbound_per_group[group]++;
    }
}

void NetGroupManager::RemoveConnection(const CNetAddr& addr, bool inbound)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    uint64_t group = GetGroup(addr);

    if (inbound) {
        auto it = m_inbound_per_group.find(group);
        if (it != m_inbound_per_group.end()) {
            if (it->second > 1) {
                it->second--;
            } else {
                m_inbound_per_group.erase(it);
            }
        }
    } else {
        auto it = m_outbound_per_group.find(group);
        if (it != m_outbound_per_group.end()) {
            if (it->second > 1) {
                it->second--;
            } else {
                m_outbound_per_group.erase(it);
            }
        }
    }
}

size_t NetGroupManager::GetGroupCount() const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    // Collect all unique groups
    std::map<uint64_t, bool> all_groups;
    for (const auto& [group, count] : m_outbound_per_group) {
        all_groups[group] = true;
    }
    for (const auto& [group, count] : m_inbound_per_group) {
        all_groups[group] = true;
    }

    return all_groups.size();
}

size_t NetGroupManager::GetOutboundGroupCount() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_outbound_per_group.size();
}

size_t NetGroupManager::GetInboundGroupCount() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_inbound_per_group.size();
}

std::map<uint64_t, size_t> NetGroupManager::GetGroupStats() const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    std::map<uint64_t, size_t> stats;

    for (const auto& [group, count] : m_outbound_per_group) {
        stats[group] += count;
    }
    for (const auto& [group, count] : m_inbound_per_group) {
        stats[group] += count;
    }

    return stats;
}

size_t NetGroupManager::GetOutboundCountForGroup(uint64_t group_id) const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_outbound_per_group.find(group_id);
    return (it != m_outbound_per_group.end()) ? it->second : 0;
}

size_t NetGroupManager::GetInboundCountForGroup(uint64_t group_id) const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_inbound_per_group.find(group_id);
    return (it != m_inbound_per_group.end()) ? it->second : 0;
}

size_t NetGroupManager::GetTotalOutboundCount() const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    size_t total = 0;
    for (const auto& [group, count] : m_outbound_per_group) {
        total += count;
    }
    return total;
}

size_t NetGroupManager::GetTotalInboundCount() const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    size_t total = 0;
    for (const auto& [group, count] : m_inbound_per_group) {
        total += count;
    }
    return total;
}

bool NetGroupManager::MeetsOutboundDiversity() const
{
    // Must be called with lock held
    size_t total_outbound = 0;
    for (const auto& [group, count] : m_outbound_per_group) {
        total_outbound += count;
    }

    // If we haven't reached target outbound yet, we don't enforce diversity
    if (total_outbound < m_limits.targetOutbound) {
        return true;
    }

    // Check if we have minimum required groups
    return m_outbound_per_group.size() >= m_limits.minGroupsForOutbound;
}

uint64_t NetGroupManager::GetDominantGroup(double& fraction) const
{
    // Must be called with lock held
    size_t total = 0;
    size_t max_count = 0;
    uint64_t dominant_group = 0;

    for (const auto& [group, count] : m_outbound_per_group) {
        total += count;
        if (count > max_count) {
            max_count = count;
            dominant_group = group;
        }
    }
    for (const auto& [group, count] : m_inbound_per_group) {
        total += count;
        // Check if this group (including outbound) is now dominant
        size_t group_total = count;
        auto out_it = m_outbound_per_group.find(group);
        if (out_it != m_outbound_per_group.end()) {
            group_total += out_it->second;
        }
        if (group_total > max_count) {
            max_count = group_total;
            dominant_group = group;
        }
    }

    // lgtm[cpp/constant-comparison]: guard against division by zero (total could be 0 if no connections)
    fraction = (total > 0) ? static_cast<double>(max_count) / static_cast<double>(total) : 0.0;  // NOLINT(readability-simplify-boolean-expr) lgtm[cpp/constant-comparison]
    return dominant_group;
}

void NetGroupManager::CheckDiversity()
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_warn_callback) {
        return;
    }

    // Check outbound diversity
    if (!MeetsOutboundDiversity()) {
        size_t total_outbound = 0;
        for (const auto& [group, count] : m_outbound_per_group) {
            total_outbound += count;
        }

        std::ostringstream oss;
        oss << "Low network diversity: " << m_outbound_per_group.size()
            << " groups for " << total_outbound << " outbound connections"
            << " (minimum " << m_limits.minGroupsForOutbound << " required)";
        m_warn_callback(oss.str());
    }

    // Check dominant group
    double fraction;
    uint64_t dominant = GetDominantGroup(fraction);

    if (fraction > m_limits.warnThreshold) {
        std::ostringstream oss;
        oss << "Network group concentration warning: "
            << static_cast<int>(fraction * 100) << "% of connections from group 0x"
            << std::hex << dominant;
        m_warn_callback(oss.str());
    }
}

void NetGroupManager::Clear()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_outbound_per_group.clear();
    m_inbound_per_group.clear();
}

void NetGroupManager::SetLimits(const NetGroupLimits& limits)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_limits = limits;
}

} // namespace net
