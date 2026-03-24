// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <net/selfconn.h>

#include <random>
#include <sstream>

namespace net {

std::string SelfConnectReasonToString(SelfConnectReason reason)
{
    switch (reason) {
        case SelfConnectReason::NOT_SELF:
            return "not_self";
        case SelfConnectReason::LOOPBACK_IPV4:
            return "loopback_ipv4";
        case SelfConnectReason::LOOPBACK_IPV6:
            return "loopback_ipv6";
        case SelfConnectReason::LOCAL_BIND:
            return "local_bind";
        case SelfConnectReason::EXTERNAL_IP:
            return "external_ip";
        case SelfConnectReason::SAME_NONCE:
            return "same_nonce";
    }
    return "unknown";
}

SelfConnectionDetector::SelfConnectionDetector()
{
    // Generate a random nonce for self-connection detection
    std::random_device rd;
    std::mt19937_64 gen(rd());
    std::uniform_int_distribution<uint64_t> dis;
    m_local_nonce = dis(gen);

    // Ensure nonce is never 0 (reserved for "no nonce")
    if (m_local_nonce == 0) {
        m_local_nonce = 1;
    }
}

void SelfConnectionDetector::AddLocalAddress(const CService& addr)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_local_addrs.insert(addr);
    m_local_ports.insert(addr.GetPort());
}

void SelfConnectionDetector::AddLocalAddresses(const std::vector<CService>& addrs)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    for (const auto& addr : addrs) {
        m_local_addrs.insert(addr);
        m_local_ports.insert(addr.GetPort());
    }
}

void SelfConnectionDetector::RemoveLocalAddress(const CService& addr)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_local_addrs.erase(addr);

    // Recompute ports from remaining addresses
    m_local_ports.clear();
    for (const auto& a : m_local_addrs) {
        m_local_ports.insert(a.GetPort());
    }
}

void SelfConnectionDetector::ClearLocalAddresses()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_local_addrs.clear();
    m_local_ports.clear();
}

std::vector<CService> SelfConnectionDetector::GetLocalAddresses() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return std::vector<CService>(m_local_addrs.begin(), m_local_addrs.end());
}

bool SelfConnectionDetector::IsLoopback(const CNetAddr& addr)
{
    // Check for IPv4 loopback (127.0.0.0/8)
    if (addr.IsIPv4()) {
        auto ipv4 = addr.GetIPv4();
        return ipv4[0] == 127;
    }

    // Check for IPv6 loopback (::1)
    if (addr.IsIPv6()) {
        auto ipv6 = addr.GetIPv6();
        // ::1 is all zeros except the last byte which is 1
        bool allZerosExceptLast = true;
        for (int i = 0; i < 15; ++i) {
            if (ipv6[i] != 0) {
                allZerosExceptLast = false;
                break;
            }
        }
        return allZerosExceptLast && ipv6[15] == 1;
    }

    return false;
}

SelfConnectReason SelfConnectionDetector::IsSelfConnection(const CService& addr) const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    // Check for IPv4 loopback with our port
    if (addr.IsIPv4()) {
        auto ipv4 = addr.GetIPv4();
        if (ipv4[0] == 127) {
            // It's a loopback, check if port matches
            if (m_local_ports.count(addr.GetPort()) > 0) {
                m_rejected_loopback++;
                return SelfConnectReason::LOOPBACK_IPV4;
            }
        }
    }

    // Check for IPv6 loopback (::1) with our port
    if (addr.IsIPv6()) {
        auto ipv6 = addr.GetIPv6();
        // Check if it's ::1 (all zeros except last byte which is 1)
        bool isLoopback = true;
        for (int i = 0; i < 15; ++i) {
            if (ipv6[i] != 0) {
                isLoopback = false;
                break;
            }
        }
        if (isLoopback && ipv6[15] == 1) {
            if (m_local_ports.count(addr.GetPort()) > 0) {
                m_rejected_loopback++;
                return SelfConnectReason::LOOPBACK_IPV6;
            }
        }
    }

    // Check for exact match of our bound addresses
    if (m_local_addrs.count(addr) > 0) {
        m_rejected_local++;
        return SelfConnectReason::LOCAL_BIND;
    }

    // Check for our discovered external IP with our port
    if (m_local_ports.count(addr.GetPort()) > 0) {
        if (m_external_addrs.count(static_cast<const CNetAddr&>(addr)) > 0) {
            m_rejected_external++;
            return SelfConnectReason::EXTERNAL_IP;
        }
    }

    return SelfConnectReason::NOT_SELF;
}

bool SelfConnectionDetector::ShouldReject(const CService& addr) const
{
    return IsSelfConnection(addr) != SelfConnectReason::NOT_SELF;
}

bool SelfConnectionDetector::IsLocal(const CNetAddr& addr) const
{
    // Check loopback first (no lock needed - static check)
    if (IsLoopback(addr)) {
        return true;
    }

    std::lock_guard<std::mutex> lock(m_mutex);

    // Check if this IP matches any of our bound addresses (ignoring port)
    for (const auto& localAddr : m_local_addrs) {
        if (static_cast<const CNetAddr&>(localAddr) == addr) {
            return true;
        }
    }

    // Check if this is one of our known external IPs
    if (m_external_addrs.count(addr) > 0) {
        return true;
    }

    return false;
}

bool SelfConnectionDetector::ShouldRejectOutbound(const CNetAddr& addr) const
{
    // For outbound connections, we only check the IP, not the port.
    // We connect to THEIR listening port, not ours, so port matching
    // would never work for detecting self-connections via external IP.
    return IsLocal(addr);
}

bool SelfConnectionDetector::IsOurNonce(uint64_t nonce) const
{
    if (nonce == m_local_nonce) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_rejected_nonce++;
        return true;
    }
    return false;
}

void SelfConnectionDetector::RecordSeenNonce(uint64_t nonce)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_seen_nonces.insert(nonce);
}

bool SelfConnectionDetector::HaveSeenNonce(uint64_t nonce) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_seen_nonces.count(nonce) > 0;
}

void SelfConnectionDetector::ClearSeenNonces()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_seen_nonces.clear();
}

void SelfConnectionDetector::AddExternalAddress(const CNetAddr& addr, ExternalIPSource /*source*/)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_external_addrs.insert(addr);
}

bool SelfConnectionDetector::RecordPeerReportedAddress(const CNetAddr& addr)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    // Skip if already in external addrs
    if (m_external_addrs.count(addr) > 0) {
        return false;
    }

    // Increment vote count
    int& count = m_peer_reported_addrs[addr];
    count++;

    // Check if reached consensus
    if (count >= MIN_PEER_CONSENSUS) {
        m_external_addrs.insert(addr);
        return true;
    }

    return false;
}

std::vector<CNetAddr> SelfConnectionDetector::GetExternalAddresses() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return std::vector<CNetAddr>(m_external_addrs.begin(), m_external_addrs.end());
}

bool SelfConnectionDetector::IsExternalAddress(const CNetAddr& addr) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_external_addrs.count(addr) > 0;
}

void SelfConnectionDetector::ClearExternalAddresses()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_external_addrs.clear();
    m_peer_reported_addrs.clear();
}

std::map<CNetAddr, int> SelfConnectionDetector::GetPeerReportedAddresses() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_peer_reported_addrs;
}

SelfConnectionDetector::Stats SelfConnectionDetector::GetStats() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    Stats stats;
    stats.rejectedLoopback = m_rejected_loopback;
    stats.rejectedLocal = m_rejected_local;
    stats.rejectedExternal = m_rejected_external;
    stats.rejectedNonce = m_rejected_nonce;
    stats.localAddressCount = m_local_addrs.size();
    stats.externalAddressCount = m_external_addrs.size();
    stats.seenNonceCount = m_seen_nonces.size();
    return stats;
}

void SelfConnectionDetector::ResetStats()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_rejected_loopback = 0;
    m_rejected_local = 0;
    m_rejected_external = 0;
    m_rejected_nonce = 0;
}

// Global instance
static SelfConnectionDetector g_self_conn_detector;

SelfConnectionDetector& GetSelfConnectionDetector()
{
    return g_self_conn_detector;
}

} // namespace net
