// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <net/netaddress.h>
#include <net/p2p_features.h>

#include <algorithm>
#include <cstring>
#include <random>
#include <sstream>
#include <stdexcept>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#endif

namespace net {

std::string NetworkToString(Network net) {
    switch (net) {
        case Network::UNROUTABLE: return "unroutable";
        case Network::IPV4: return "ipv4";
        case Network::IPV6: return "ipv6";
        case Network::ONION: return "onion";
        case Network::I2P: return "i2p";
        case Network::CJDNS: return "cjdns";
        case Network::INTERNAL: return "internal";
        default: return "unknown";
    }
}

Network ParseNetwork(const std::string& net) {
    if (net == "ipv4") return Network::IPV4;
    if (net == "ipv6") return Network::IPV6;
    if (net == "onion" || net == "tor") return Network::ONION;
    if (net == "i2p") return Network::I2P;
    if (net == "cjdns") return Network::CJDNS;
    return Network::UNROUTABLE;
}

// ============================================================================
// CNetAddr
// ============================================================================

CNetAddr::CNetAddr() : m_net{Network::IPV4}, m_addr(4, 0) {}

CNetAddr::CNetAddr(const std::array<uint8_t, 4>& ipv4)
    : m_net{Network::IPV4}, m_addr(ipv4.begin(), ipv4.end()) {}

CNetAddr::CNetAddr(const std::array<uint8_t, 16>& ipv6)
    : m_net{Network::IPV6}, m_addr(ipv6.begin(), ipv6.end()) {}

CNetAddr::CNetAddr(const struct in_addr& ipv4Addr) {
    const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&ipv4Addr);
    std::array<uint8_t, 4> ipv4;
    std::memcpy(ipv4.data(), bytes, 4);
    SetIPv4(ipv4);
}

CNetAddr::CNetAddr(const struct in6_addr& ipv6Addr, uint32_t scope) {
    const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&ipv6Addr);
    std::array<uint8_t, 16> ipv6;
    std::memcpy(ipv6.data(), bytes, 16);
    SetIPv6(ipv6);
    m_scope_id = scope;
}

void CNetAddr::SetIPv4(const std::array<uint8_t, 4>& ipv4) {
    m_net = Network::IPV4;
    m_addr.assign(ipv4.begin(), ipv4.end());
}

void CNetAddr::SetIPv6(const std::array<uint8_t, 16>& ipv6) {
    m_net = Network::IPV6;
    m_addr.assign(ipv6.begin(), ipv6.end());

    // Check for CJDNS (fc00::/8)
    if (m_addr[0] == 0xfc) {
        m_net = Network::CJDNS;
    }
}

void CNetAddr::SetTorV3(const std::array<uint8_t, 32>& pubkey) {
    m_net = Network::ONION;
    m_addr.assign(pubkey.begin(), pubkey.end());
}

void CNetAddr::SetI2P(const std::array<uint8_t, 32>& hash) {
    m_net = Network::I2P;
    m_addr.assign(hash.begin(), hash.end());
}

void CNetAddr::SetIP(const CNetAddr& ip) {
    m_net = ip.m_net;
    m_addr = ip.m_addr;
    m_scope_id = ip.m_scope_id;
}

void CNetAddr::SetLegacyIPv6(const std::array<uint8_t, 16>& ipv6) {
    // Check for IPv4-mapped IPv6 (::ffff:x.x.x.x)
    if (std::memcmp(ipv6.data(), IPV4_IN_IPV6_PREFIX.data(), 12) == 0) {
        m_net = Network::IPV4;
        m_addr.resize(4);
        m_addr[0] = ipv6[12];
        m_addr[1] = ipv6[13];
        m_addr[2] = ipv6[14];
        m_addr[3] = ipv6[15];
        return;
    }

    // Check for CJDNS (fc00::/8)
    if (ipv6[0] == CJDNS_PREFIX) {
        m_net = Network::CJDNS;
        m_addr.assign(ipv6.begin(), ipv6.end());
        return;
    }

    // Check for deprecated Tor v2 prefix (for compatibility)
    if (std::memcmp(ipv6.data(), TORV2_IN_IPV6_PREFIX.data(), 6) == 0) {
        // Tor v2 is deprecated - treat as unroutable
        m_net = Network::UNROUTABLE;
        m_addr.assign(ipv6.begin(), ipv6.end());
        return;
    }

    // Regular IPv6
    m_net = Network::IPV6;
    m_addr.assign(ipv6.begin(), ipv6.end());
}

bool CNetAddr::GetInAddr(struct in_addr* pipv4Addr) const {
    if (pipv4Addr == nullptr) return false;
    if (m_net != Network::IPV4 || m_addr.size() != 4) return false;
    std::memcpy(pipv4Addr, m_addr.data(), 4);
    return true;
}

bool CNetAddr::GetIn6Addr(struct in6_addr* pipv6Addr) const {
    if (pipv6Addr == nullptr) return false;
    if ((m_net != Network::IPV6 && m_net != Network::CJDNS) || m_addr.size() != 16) return false;
    std::memcpy(pipv6Addr, m_addr.data(), 16);
    return true;
}

bool CNetAddr::SetInternal(const std::string& name) {
    if (name.empty()) {
        return false;
    }

    m_net = Network::INTERNAL;

    // Create internal address: hash of name truncated to ADDR_INTERNAL_SIZE bytes
    // Uses a simple hash for now - SHA3 would be better but adds dependency
    m_addr.resize(ADDR_INTERNAL_SIZE);

    uint32_t hash = 0;
    for (char c : name) {
        hash = hash * 31 + static_cast<uint8_t>(c);
    }

    // Fill with hash bytes, cycling through
    for (size_t i = 0; i < ADDR_INTERNAL_SIZE; i++) {
        m_addr[i] = static_cast<uint8_t>((hash >> ((i % 4) * 8)) & 0xff);
        if (i % 4 == 3) {
            hash = hash * 31 + static_cast<uint8_t>(name[i % name.size()]);
        }
    }

    return true;
}

bool CNetAddr::IsValid() const {
    switch (m_net) {
        case Network::IPV4:
            if (m_addr.size() != 4) return false;
            // Reject unspecified address 0.0.0.0
            if (m_addr[0] == 0 && m_addr[1] == 0 && m_addr[2] == 0 && m_addr[3] == 0) {
                return false;
            }
            return true;
        case Network::IPV6:
        case Network::CJDNS:
            if (m_addr.size() != 16) return false;
            // Reject unspecified address ::
            {
                bool allZeros = true;
                for (size_t i = 0; i < 16; ++i) {
                    if (m_addr[i] != 0) {
                        allZeros = false;
                        break;
                    }
                }
                if (allZeros) return false;
            }
            return true;
        case Network::ONION:
        case Network::I2P:
            return m_addr.size() == 32;
        case Network::INTERNAL:
            return true;
        default:
            return false;
    }
}

bool CNetAddr::IsRoutable() const {
    if (!IsValid()) return false;
    if (IsLocal()) return false;
    if (IsRFC1918()) return false;
    if (IsRFC4193()) return false;
    if (IsMulticast()) return false;
    if (m_net == Network::UNROUTABLE) return false;
    if (m_net == Network::INTERNAL) return false;
    return true;
}

bool CNetAddr::IsLocal() const {
    if (m_net == Network::IPV4 && m_addr.size() == 4) {
        // 127.0.0.0/8
        return m_addr[0] == 127;
    }
    if (m_net == Network::IPV6 && m_addr.size() == 16) {
        // ::1
        for (size_t i = 0; i < 15; i++) {
            if (m_addr[i] != 0) return false;
        }
        return m_addr[15] == 1;
    }
    return false;
}

bool CNetAddr::IsRFC1918() const {
    if (m_net != Network::IPV4 || m_addr.size() != 4) return false;

    // 10.0.0.0/8
    if (m_addr[0] == 10) return true;

    // 172.16.0.0/12
    if (m_addr[0] == 172 && (m_addr[1] >= 16 && m_addr[1] <= 31)) return true;

    // 192.168.0.0/16
    if (m_addr[0] == 192 && m_addr[1] == 168) return true;

    return false;
}

bool CNetAddr::IsRFC4193() const {
    if (m_net != Network::IPV6 || m_addr.size() != 16) return false;

    // fc00::/7
    return (m_addr[0] & 0xfe) == 0xfc;
}

bool CNetAddr::IsMulticast() const {
    if (m_net == Network::IPV4 && m_addr.size() == 4) {
        // 224.0.0.0/4
        return (m_addr[0] & 0xf0) == 0xe0;
    }
    if (m_net == Network::IPV6 && m_addr.size() == 16) {
        // ff00::/8
        return m_addr[0] == 0xff;
    }
    return false;
}

// ============================================================================
// RFC Address Classifications
// ============================================================================

bool CNetAddr::IsBindAny() const {
    if (m_net == Network::IPV4 && m_addr.size() == 4) {
        return m_addr[0] == 0 && m_addr[1] == 0 && m_addr[2] == 0 && m_addr[3] == 0;
    }
    if (m_net == Network::IPV6 && m_addr.size() == 16) {
        for (size_t i = 0; i < 16; i++) {
            if (m_addr[i] != 0) return false;
        }
        return true;
    }
    return false;
}

bool CNetAddr::IsRFC2544() const {
    // 198.18.0.0/15 - Benchmark testing
    if (m_net != Network::IPV4 || m_addr.size() != 4) return false;
    return m_addr[0] == 198 && (m_addr[1] == 18 || m_addr[1] == 19);
}

bool CNetAddr::IsRFC3927() const {
    // 169.254.0.0/16 - Link-local (APIPA)
    if (m_net != Network::IPV4 || m_addr.size() != 4) return false;
    return m_addr[0] == 169 && m_addr[1] == 254;
}

bool CNetAddr::IsRFC6598() const {
    // 100.64.0.0/10 - Carrier-grade NAT (CGNAT)
    if (m_net != Network::IPV4 || m_addr.size() != 4) return false;
    return m_addr[0] == 100 && (m_addr[1] >= 64 && m_addr[1] <= 127);
}

bool CNetAddr::IsRFC5737() const {
    // Documentation addresses:
    // 192.0.2.0/24 (TEST-NET-1)
    // 198.51.100.0/24 (TEST-NET-2)
    // 203.0.113.0/24 (TEST-NET-3)
    if (m_net != Network::IPV4 || m_addr.size() != 4) return false;
    if (m_addr[0] == 192 && m_addr[1] == 0 && m_addr[2] == 2) return true;
    if (m_addr[0] == 198 && m_addr[1] == 51 && m_addr[2] == 100) return true;
    if (m_addr[0] == 203 && m_addr[1] == 0 && m_addr[2] == 113) return true;
    return false;
}

bool CNetAddr::IsRFC3849() const {
    // 2001:db8::/32 - Documentation IPv6
    if (m_net != Network::IPV6 || m_addr.size() != 16) return false;
    return m_addr[0] == 0x20 && m_addr[1] == 0x01 &&
           m_addr[2] == 0x0d && m_addr[3] == 0xb8;
}

bool CNetAddr::IsRFC3964() const {
    // 2002::/16 - 6to4 tunneling
    if (m_net != Network::IPV6 || m_addr.size() != 16) return false;
    return m_addr[0] == 0x20 && m_addr[1] == 0x02;
}

bool CNetAddr::IsRFC6052() const {
    // 64:ff9b::/96 - NAT64 well-known prefix
    if (m_net != Network::IPV6 || m_addr.size() != 16) return false;
    static const uint8_t prefix[12] = {0x00, 0x64, 0xff, 0x9b, 0x00, 0x00,
                                       0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    return std::memcmp(m_addr.data(), prefix, 12) == 0;
}

bool CNetAddr::IsRFC4380() const {
    // 2001::/32 - Teredo tunneling
    if (m_net != Network::IPV6 || m_addr.size() != 16) return false;
    return m_addr[0] == 0x20 && m_addr[1] == 0x01 &&
           m_addr[2] == 0x00 && m_addr[3] == 0x00;
}

bool CNetAddr::IsRFC4862() const {
    // fe80::/10 - Link-local IPv6
    if (m_net != Network::IPV6 || m_addr.size() != 16) return false;
    return m_addr[0] == 0xfe && (m_addr[1] & 0xc0) == 0x80;
}

bool CNetAddr::IsRFC6145() const {
    // ::ffff:0:0:0/96 - IPv4-translated address
    if (m_net != Network::IPV6 || m_addr.size() != 16) return false;
    static const uint8_t prefix[12] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                                       0x00, 0x00, 0xff, 0xff, 0x00, 0x00};
    return std::memcmp(m_addr.data(), prefix, 12) == 0;
}

bool CNetAddr::IsRFC4843() const {
    // 2001:10::/28 - ORCHID v1 (deprecated)
    if (m_net != Network::IPV6 || m_addr.size() != 16) return false;
    return m_addr[0] == 0x20 && m_addr[1] == 0x01 &&
           m_addr[2] == 0x00 && (m_addr[3] & 0xf0) == 0x10;
}

bool CNetAddr::IsRFC7343() const {
    // 2001:20::/28 - ORCHID v2
    if (m_net != Network::IPV6 || m_addr.size() != 16) return false;
    return m_addr[0] == 0x20 && m_addr[1] == 0x01 &&
           m_addr[2] == 0x00 && (m_addr[3] & 0xf0) == 0x20;
}

bool CNetAddr::IsIPv4MappedIPv6() const {
    // ::ffff:x.x.x.x (bytes 10-11 are 0xff)
    if (m_net != Network::IPV6 || m_addr.size() != 16) return false;
    for (int i = 0; i < 10; i++) {
        if (m_addr[i] != 0) return false;
    }
    return m_addr[10] == 0xff && m_addr[11] == 0xff;
}

bool CNetAddr::IsHeNet() const {
    // Hurricane Electric IPv6 tunnel broker: 2001:470::/32
    if (m_net != Network::IPV6 || m_addr.size() != 16) return false;
    return m_addr[0] == 0x20 && m_addr[1] == 0x01 &&
           m_addr[2] == 0x04 && m_addr[3] == 0x70;
}

// ============================================================================
// Tunneling Detection
// ============================================================================

std::array<uint8_t, 4> CNetAddr::GetTunneledIPv4() const {
    std::array<uint8_t, 4> result{};

    if (m_net != Network::IPV6 || m_addr.size() != 16) {
        return result;
    }

    // 6to4 (RFC3964): 2002:XXXX:XXXX::/48 where XXXX:XXXX is the IPv4
    if (IsRFC3964()) {
        result[0] = m_addr[2];
        result[1] = m_addr[3];
        result[2] = m_addr[4];
        result[3] = m_addr[5];
        return result;
    }

    // Teredo (RFC4380): 2001:0000:XXXX:XXXX:XXXX:XXXX:YYYY:YYYY
    // The client IPv4 is XOR'd with 0xFFFFFFFF at bytes 12-15
    if (IsRFC4380()) {
        result[0] = m_addr[12] ^ 0xff;
        result[1] = m_addr[13] ^ 0xff;
        result[2] = m_addr[14] ^ 0xff;
        result[3] = m_addr[15] ^ 0xff;
        return result;
    }

    // NAT64 (RFC6052): 64:ff9b::x.x.x.x
    if (IsRFC6052()) {
        result[0] = m_addr[12];
        result[1] = m_addr[13];
        result[2] = m_addr[14];
        result[3] = m_addr[15];
        return result;
    }

    return result;
}

bool CNetAddr::HasLinkedIPv4() const {
    return IsRFC3964() || IsRFC4380() || IsRFC6052() || IsIPv4MappedIPv6();
}

std::array<uint8_t, 4> CNetAddr::GetLinkedIPv4() const {
    if (IsIPv4MappedIPv6() && m_addr.size() == 16) {
        return {m_addr[12], m_addr[13], m_addr[14], m_addr[15]};
    }
    return GetTunneledIPv4();
}

uint32_t CNetAddr::GetLinkedIPv4Raw() const {
    auto ipv4 = GetLinkedIPv4();
    // Return in network byte order
    return (static_cast<uint32_t>(ipv4[0]) << 24) |
           (static_cast<uint32_t>(ipv4[1]) << 16) |
           (static_cast<uint32_t>(ipv4[2]) << 8) |
           static_cast<uint32_t>(ipv4[3]);
}

// ============================================================================
// Routing and Reachability
// ============================================================================

Reachability CNetAddr::GetReachabilityFrom(const CNetAddr& source) const {
    // Special cases
    if (!IsValid()) return Reachability::UNREACHABLE;
    if (!IsRoutable()) return Reachability::UNREACHABLE;

    // Prefer same network type
    if (source.GetNetwork() == GetNetwork()) {
        if (m_net == Network::IPV4) return Reachability::IPV4;
        if (m_net == Network::ONION || m_net == Network::I2P) return Reachability::PRIVATE;
        if (m_net == Network::IPV6 || m_net == Network::CJDNS) return Reachability::IPV6_STRONG;
    }

    // IPv4 to IPv6 tunneled
    if (source.IsIPv4() && IsRFC4380()) return Reachability::TEREDO;
    if (source.IsIPv4() && (IsRFC3964() || IsRFC6052())) return Reachability::IPV6_WEAK;

    // Default routing
    if (m_net == Network::IPV4) return Reachability::IPV4;
    if (m_net == Network::IPV6) return Reachability::IPV6_STRONG;
    if (m_net == Network::ONION || m_net == Network::I2P) return Reachability::PRIVATE;

    return Reachability::DEFAULT;
}

uint32_t CNetAddr::GetNetClass() const {
    // Same class = not diverse for eclipse protection
    switch (m_net) {
        case Network::IPV4:
            return 1;
        case Network::IPV6:
            if (IsRFC4380() || IsRFC3964() || IsRFC6052()) {
                // Tunneled IPv6 groups with IPv4
                return 1;
            }
            return 2;
        case Network::ONION:
            return 3;
        case Network::I2P:
            return 4;
        case Network::CJDNS:
            return 5;
        default:
            return 0;
    }
}

std::vector<uint8_t> CNetAddr::GetKey() const {
    std::vector<uint8_t> key;
    key.push_back(static_cast<uint8_t>(m_net));
    key.insert(key.end(), m_addr.begin(), m_addr.end());
    return key;
}

std::vector<uint8_t> CNetAddr::GetGroup() const {
    std::vector<uint8_t> group;

    // lgtm[cpp/long-switch] - Network grouping requires specific handling for each network type
    switch (m_net) {
        case Network::IPV4:
            // /16 prefix for IPv4
            group.push_back(static_cast<uint8_t>(Network::IPV4));
            if (m_addr.size() >= 2) {
                group.push_back(m_addr[0]);
                group.push_back(m_addr[1]);
            }
            break;

        case Network::IPV6:
            if (IsRFC3964() || IsRFC6052()) {
                // Group by embedded IPv4 /16
                auto ipv4 = GetTunneledIPv4();
                group.push_back(static_cast<uint8_t>(Network::IPV4));
                group.push_back(ipv4[0]);
                group.push_back(ipv4[1]);
            } else if (IsRFC4380()) {
                // Teredo: group by embedded IPv4 /16
                auto ipv4 = GetTunneledIPv4();
                group.push_back(static_cast<uint8_t>(Network::IPV4));
                group.push_back(ipv4[0]);
                group.push_back(ipv4[1]);
            } else if (IsHeNet()) {
                // HE.net tunnel broker: group separately
                group.push_back(static_cast<uint8_t>(Network::IPV6));
                group.push_back(m_addr[0]);
                group.push_back(m_addr[1]);
                group.push_back(m_addr[2]);
                group.push_back(m_addr[3]);
            } else {
                // Native IPv6: /32 prefix
                group.push_back(static_cast<uint8_t>(Network::IPV6));
                if (m_addr.size() >= 4) {
                    group.push_back(m_addr[0]);
                    group.push_back(m_addr[1]);
                    group.push_back(m_addr[2]);
                    group.push_back(m_addr[3]);
                }
            }
            break;

        case Network::ONION:
        case Network::I2P:
        case Network::CJDNS:
            // Each privacy network is its own group
            group.push_back(static_cast<uint8_t>(m_net));
            break;

        default:
            group.push_back(static_cast<uint8_t>(Network::UNROUTABLE));
            break;
    }

    return group;
}

// ============================================================================
// sockaddr Interoperability
// ============================================================================

bool CNetAddr::SetSockAddr(const struct sockaddr* paddr) {
    if (paddr == nullptr) return false;

    if (paddr->sa_family == AF_INET) {
        const struct sockaddr_in* s4 = reinterpret_cast<const struct sockaddr_in*>(paddr);
        const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&s4->sin_addr);
        std::array<uint8_t, 4> ipv4;
        std::memcpy(ipv4.data(), bytes, 4);
        SetIPv4(ipv4);
        return true;
    }

    if (paddr->sa_family == AF_INET6) {
        const struct sockaddr_in6* s6 = reinterpret_cast<const struct sockaddr_in6*>(paddr);
        const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&s6->sin6_addr);
        std::array<uint8_t, 16> ipv6;
        std::memcpy(ipv6.data(), bytes, 16);
        SetIPv6(ipv6);
        m_scope_id = s6->sin6_scope_id;
        return true;
    }

    return false;
}

bool CNetAddr::GetSockAddr(struct sockaddr* paddr, socklen_t* addrlen) const {
    if (paddr == nullptr || addrlen == nullptr) return false;

    if (m_net == Network::IPV4 && m_addr.size() == 4) {
        if (*addrlen < static_cast<socklen_t>(sizeof(struct sockaddr_in))) return false;
        struct sockaddr_in* s4 = reinterpret_cast<struct sockaddr_in*>(paddr);
        std::memset(s4, 0, sizeof(*s4));
        s4->sin_family = AF_INET;
        std::memcpy(&s4->sin_addr, m_addr.data(), 4);
        *addrlen = sizeof(struct sockaddr_in);
        return true;
    }

    if ((m_net == Network::IPV6 || m_net == Network::CJDNS) && m_addr.size() == 16) {
        if (*addrlen < static_cast<socklen_t>(sizeof(struct sockaddr_in6))) return false;
        struct sockaddr_in6* s6 = reinterpret_cast<struct sockaddr_in6*>(paddr);
        std::memset(s6, 0, sizeof(*s6));
        s6->sin6_family = AF_INET6;
        std::memcpy(&s6->sin6_addr, m_addr.data(), 16);
        s6->sin6_scope_id = m_scope_id;
        *addrlen = sizeof(struct sockaddr_in6);
        return true;
    }

    return false;
}

sa_family_t CNetAddr::GetSAFamily() const {
    switch (m_net) {
        case Network::IPV4:
            return AF_INET;
        case Network::IPV6:
        case Network::CJDNS:
            return AF_INET6;
        default:
            return AF_UNSPEC;
    }
}

// ============================================================================
// BIP155 Support
// ============================================================================

BIP155Network CNetAddr::GetBIP155Network() const {
    switch (m_net) {
        case Network::IPV4:
            return BIP155Network::IPV4;
        case Network::IPV6:
            return BIP155Network::IPV6;
        case Network::ONION:
            return BIP155Network::TORV3;
        case Network::I2P:
            return BIP155Network::I2P;
        case Network::CJDNS:
            return BIP155Network::CJDNS;
        default:
            return BIP155Network::IPV4;  // Fallback
    }
}

bool CNetAddr::IsAddrV1Compatible() const {
    // Only IPv4 and IPv6 can be serialized in v1 format
    return m_net == Network::IPV4 || m_net == Network::IPV6 || m_net == Network::CJDNS;
}

std::string CNetAddr::ToString() const {
    switch (m_net) {
        case Network::IPV4: {
            if (m_addr.size() != 4) return "";
            std::array<uint8_t, 4> arr;
            std::copy_n(m_addr.begin(), 4, arr.begin());
            return FormatIPv4(arr);
        }
        case Network::IPV6:
        case Network::CJDNS: {
            if (m_addr.size() != 16) return "";
            std::array<uint8_t, 16> arr;
            std::copy_n(m_addr.begin(), 16, arr.begin());
            return FormatIPv6(arr);
        }
        case Network::ONION: {
            // Tor v3 address encoding
            if (m_addr.size() != 32) return "";
            std::array<uint8_t, 32> pubkey;
            std::copy_n(m_addr.begin(), 32, pubkey.begin());
            return EncodeTorV3Address(pubkey) + ".onion";
        }
        case Network::I2P: {
            // I2P address encoding
            if (m_addr.size() != 32) return "";
            std::array<uint8_t, 32> hash;
            std::copy_n(m_addr.begin(), 32, hash.begin());
            return EncodeI2PAddress(hash) + ".b32.i2p";
        }
        default:
            return "";
    }
}

bool CNetAddr::SetFromString(const std::string& str) {
    // Try IPv4 first
    std::array<uint8_t, 4> ipv4;
    if (ParseIPv4(str, ipv4)) {
        SetIPv4(ipv4);
        return true;
    }

    // Try IPv6
    std::array<uint8_t, 16> ipv6;
    if (ParseIPv6(str, ipv6)) {
        SetIPv6(ipv6);
        return true;
    }

    // Try Tor v3 address (.onion)
    if (str.size() > 6 && str.substr(str.size() - 6) == ".onion") {
        std::string addrPart = str.substr(0, str.size() - 6);
        std::array<uint8_t, 32> pubkey;
        if (ParseTorV3Address(addrPart, pubkey)) {
            SetTorV3(pubkey);
            return true;
        }
    }

    // Try I2P address (.b32.i2p)
    if (str.size() > 8 && str.substr(str.size() - 8) == ".b32.i2p") {
        std::string addrPart = str.substr(0, str.size() - 8);
        std::array<uint8_t, 32> hash;
        if (ParseI2PAddress(addrPart, hash)) {
            SetI2P(hash);
            return true;
        }
    }

    return false;
}

std::array<uint8_t, 4> CNetAddr::GetIPv4() const {
    std::array<uint8_t, 4> result{};
    if (m_net == Network::IPV4 && m_addr.size() == 4) {
        std::copy_n(m_addr.begin(), 4, result.begin());
    }
    return result;
}

std::array<uint8_t, 16> CNetAddr::GetIPv6() const {
    std::array<uint8_t, 16> result{};
    if ((m_net == Network::IPV6 || m_net == Network::CJDNS) && m_addr.size() == 16) {
        std::copy_n(m_addr.begin(), 16, result.begin());
    }
    return result;
}

bool CNetAddr::operator==(const CNetAddr& other) const {
    return m_net == other.m_net && m_addr == other.m_addr;
}

bool CNetAddr::operator<(const CNetAddr& other) const {
    if (m_net != other.m_net) return m_net < other.m_net;
    return m_addr < other.m_addr;
}

// ============================================================================
// CService
// ============================================================================

CService::CService() : CNetAddr(), m_port{0} {}

CService::CService(const CNetAddr& addr, uint16_t port)
    : CNetAddr(addr), m_port{port} {}

CService::CService(const std::string& strAddr, uint16_t defaultPort) {
    SetFromString(strAddr, defaultPort);
}

CService::CService(const struct sockaddr_in& addr) {
    const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&addr.sin_addr);
    std::array<uint8_t, 4> ipv4;
    std::memcpy(ipv4.data(), bytes, 4);
    SetIPv4(ipv4);
    m_port = ntohs(addr.sin_port);
}

CService::CService(const struct sockaddr_in6& addr) {
    const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&addr.sin6_addr);
    std::array<uint8_t, 16> ipv6;
    std::memcpy(ipv6.data(), bytes, 16);
    SetIPv6(ipv6);
    m_scope_id = addr.sin6_scope_id;
    m_port = ntohs(addr.sin6_port);
}

bool CService::SetSockAddr(const struct sockaddr* paddr, socklen_t addrlen) {
    if (paddr == nullptr) return false;

    if (paddr->sa_family == AF_INET) {
        if (addrlen < static_cast<socklen_t>(sizeof(struct sockaddr_in))) return false;
        const struct sockaddr_in* s4 = reinterpret_cast<const struct sockaddr_in*>(paddr);
        const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&s4->sin_addr);
        std::array<uint8_t, 4> ipv4;
        std::memcpy(ipv4.data(), bytes, 4);
        SetIPv4(ipv4);
        m_port = ntohs(s4->sin_port);
        return true;
    }

    if (paddr->sa_family == AF_INET6) {
        if (addrlen < static_cast<socklen_t>(sizeof(struct sockaddr_in6))) return false;
        const struct sockaddr_in6* s6 = reinterpret_cast<const struct sockaddr_in6*>(paddr);
        const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&s6->sin6_addr);
        std::array<uint8_t, 16> ipv6;
        std::memcpy(ipv6.data(), bytes, 16);
        SetIPv6(ipv6);
        m_scope_id = s6->sin6_scope_id;
        m_port = ntohs(s6->sin6_port);
        return true;
    }

    return false;
}

std::string CService::ToString() const {
    std::string addr = CNetAddr::ToString();
    if (addr.empty()) return "";

    if (IsIPv6() || IsCJDNS()) {
        return "[" + addr + "]:" + std::to_string(m_port);
    }
    return addr + ":" + std::to_string(m_port);
}

bool CService::SetFromString(const std::string& str, uint16_t defaultPort) {
    std::string addr = str;
    uint16_t port = defaultPort;

    // Check for [IPv6]:port format
    if (!str.empty() && str[0] == '[') {
        size_t bracket = str.find(']');
        if (bracket == std::string::npos) return false;

        addr = str.substr(1, bracket - 1);

        if (bracket + 1 < str.size() && str[bracket + 1] == ':') {
            try {
                port = static_cast<uint16_t>(std::stoi(str.substr(bracket + 2)));
            } catch (...) {
                return false;
            }
        }
    } else {
        // Check for IPv4:port or hostname:port
        size_t colon = str.rfind(':');
        if (colon != std::string::npos) {
            // Make sure it's not an IPv6 address (multiple colons)
            if (str.find(':') == colon) {
                addr = str.substr(0, colon);
                try {
                    port = static_cast<uint16_t>(std::stoi(str.substr(colon + 1)));
                } catch (...) {
                    return false;
                }
            }
        }
    }

    if (!CNetAddr::SetFromString(addr)) {
        return false;
    }

    m_port = port;
    return true;
}

bool CService::operator==(const CService& other) const {
    return CNetAddr::operator==(other) && m_port == other.m_port;
}

bool CService::operator<(const CService& other) const {
    if (CNetAddr::operator<(other)) return true;
    if (other.CNetAddr::operator<(*this)) return false;
    return m_port < other.m_port;
}

std::vector<uint8_t> CService::GetKey() const {
    std::vector<uint8_t> key = CNetAddr::GetKey();
    // Append port in big-endian format
    key.push_back(static_cast<uint8_t>(m_port >> 8));
    key.push_back(static_cast<uint8_t>(m_port & 0xff));
    return key;
}

bool CService::SetSockAddr(const struct sockaddr* paddr) {
    if (paddr == nullptr) return false;

    if (paddr->sa_family == AF_INET) {
        const struct sockaddr_in* s4 = reinterpret_cast<const struct sockaddr_in*>(paddr);
        if (!CNetAddr::SetSockAddr(paddr)) return false;
        m_port = ntohs(s4->sin_port);
        return true;
    }

    if (paddr->sa_family == AF_INET6) {
        const struct sockaddr_in6* s6 = reinterpret_cast<const struct sockaddr_in6*>(paddr);
        if (!CNetAddr::SetSockAddr(paddr)) return false;
        m_port = ntohs(s6->sin6_port);
        return true;
    }

    return false;
}

bool CService::GetSockAddr(struct sockaddr* paddr, socklen_t* addrlen) const {
    if (paddr == nullptr || addrlen == nullptr) return false;

    if (m_net == Network::IPV4 && m_addr.size() == 4) {
        if (*addrlen < static_cast<socklen_t>(sizeof(struct sockaddr_in))) return false;
        struct sockaddr_in* s4 = reinterpret_cast<struct sockaddr_in*>(paddr);
        std::memset(s4, 0, sizeof(*s4));
        s4->sin_family = AF_INET;
        std::memcpy(&s4->sin_addr, m_addr.data(), 4);
        s4->sin_port = htons(m_port);
        *addrlen = sizeof(struct sockaddr_in);
        return true;
    }

    if ((m_net == Network::IPV6 || m_net == Network::CJDNS) && m_addr.size() == 16) {
        if (*addrlen < static_cast<socklen_t>(sizeof(struct sockaddr_in6))) return false;
        struct sockaddr_in6* s6 = reinterpret_cast<struct sockaddr_in6*>(paddr);
        std::memset(s6, 0, sizeof(*s6));
        s6->sin6_family = AF_INET6;
        std::memcpy(&s6->sin6_addr, m_addr.data(), 16);
        s6->sin6_port = htons(m_port);
        s6->sin6_scope_id = m_scope_id;
        *addrlen = sizeof(struct sockaddr_in6);
        return true;
    }

    return false;
}

// ============================================================================
// CAddress
// ============================================================================

CAddress::CAddress() : CService(), nServices{0}, nTime{0} {}

CAddress::CAddress(const CService& service, uint64_t services, int64_t time)
    : CService(service), nServices{services}, nTime{time} {}

// ============================================================================
// CSubNet
// ============================================================================

CSubNet::CSubNet() : valid{false} {}

CSubNet::CSubNet(const CNetAddr& addr, uint8_t prefix) : network(addr), valid{false} {
    if (!addr.IsValid()) return;

    size_t addrLen = addr.GetAddrBytes().size();
    netmask.resize(addrLen, 0);

    // Build netmask from prefix
    size_t fullBytes = prefix / 8;
    uint8_t partialBits = prefix % 8;

    for (size_t i = 0; i < fullBytes && i < addrLen; i++) {
        netmask[i] = 0xff;
    }
    if (fullBytes < addrLen && partialBits > 0) {
        netmask[fullBytes] = static_cast<uint8_t>(0xff << (8 - partialBits));
    }

    valid = true;
}

CSubNet::CSubNet(const CNetAddr& addr, const CNetAddr& mask)
    : network(addr), netmask(mask.GetAddrBytes()), valid{false}
{
    if (!addr.IsValid()) return;
    if (addr.GetNetwork() != mask.GetNetwork()) return;
    valid = true;
}

bool CSubNet::SetFromString(const std::string& str) {
    size_t slash = str.find('/');
    if (slash == std::string::npos) {
        // Single address
        if (!network.SetFromString(str)) return false;
        netmask.assign(network.GetAddrBytes().size(), 0xff);
        valid = true;
        return true;
    }

    std::string addrPart = str.substr(0, slash);
    std::string prefixPart = str.substr(slash + 1);

    if (!network.SetFromString(addrPart)) return false;

    try {
        int prefix = std::stoi(prefixPart);
        if (prefix < 0) return false;
        *this = CSubNet(network, static_cast<uint8_t>(prefix));
        return valid;
    } catch (...) {
        return false;
    }
}

bool CSubNet::Match(const CNetAddr& addr) const {
    if (!valid) return false;
    if (addr.GetNetwork() != network.GetNetwork()) return false;

    const auto& addrBytes = addr.GetAddrBytes();
    const auto& netBytes = network.GetAddrBytes();

    if (addrBytes.size() != netBytes.size()) return false;
    if (addrBytes.size() != netmask.size()) return false;

    for (size_t i = 0; i < addrBytes.size(); i++) {
        if ((addrBytes[i] & netmask[i]) != (netBytes[i] & netmask[i])) {
            return false;
        }
    }
    return true;
}

std::string CSubNet::ToString() const {
    if (!valid) return "";

    // Count prefix bits
    int prefix = 0;
    for (uint8_t byte : netmask) {
        for (int i = 7; i >= 0; i--) {
            if (byte & (1 << i)) {
                prefix++;
            } else {
                goto done;
            }
        }
    }
done:
    return network.ToString() + "/" + std::to_string(prefix);
}

bool CSubNet::operator==(const CSubNet& other) const {
    return valid == other.valid && network == other.network && netmask == other.netmask;
}

bool CSubNet::operator<(const CSubNet& other) const {
    if (network < other.network) return true;
    if (other.network < network) return false;
    return netmask < other.netmask;
}

// ============================================================================
// Utility Functions
// ============================================================================

bool ParseIPv4(const std::string& str, std::array<uint8_t, 4>& out) {
    std::array<uint8_t, 4> result{};
    int parts[4] = {0, 0, 0, 0};
    int partIdx = 0;

    for (size_t i = 0; i < str.size(); i++) {
        char c = str[i];
        if (c >= '0' && c <= '9') {
            parts[partIdx] = parts[partIdx] * 10 + (c - '0');
            if (parts[partIdx] > 255) return false;
        } else if (c == '.') {
            partIdx++;
            if (partIdx > 3) return false;
        } else {
            return false;
        }
    }

    if (partIdx != 3) return false;

    for (int i = 0; i < 4; i++) {
        result[i] = static_cast<uint8_t>(parts[i]);
    }
    out = result;
    return true;
}

bool ParseIPv6(const std::string& str, std::array<uint8_t, 16>& out) {
    std::array<uint8_t, 16> result{};

    // Handle :: compression
    size_t doubleColon = str.find("::");

    std::vector<uint16_t> groups;
    std::string remaining = str;
    int insertPos = -1;

    if (doubleColon != std::string::npos) {
        std::string left = str.substr(0, doubleColon);
        std::string right = str.substr(doubleColon + 2);

        // Parse left side
        if (!left.empty()) {
            std::stringstream ss(left);
            std::string group;
            while (std::getline(ss, group, ':')) {
                try {
                    groups.push_back(static_cast<uint16_t>(std::stoul(group, nullptr, 16)));
                } catch (...) {
                    return false;
                }
            }
        }

        insertPos = static_cast<int>(groups.size());

        // Parse right side
        if (!right.empty()) {
            std::stringstream ss(right);
            std::string group;
            while (std::getline(ss, group, ':')) {
                try {
                    groups.push_back(static_cast<uint16_t>(std::stoul(group, nullptr, 16)));
                } catch (...) {
                    return false;
                }
            }
        }

        // Insert zeros for ::
        int zerosNeeded = 8 - static_cast<int>(groups.size());
        if (zerosNeeded < 0) return false;

        std::vector<uint16_t> expanded;
        for (int i = 0; i < insertPos; i++) {
            expanded.push_back(groups[i]);
        }
        for (int i = 0; i < zerosNeeded; i++) {
            expanded.push_back(0);
        }
        for (size_t i = insertPos; i < groups.size(); i++) {
            expanded.push_back(groups[i]);
        }
        groups = expanded;
    } else {
        // No ::, parse normally
        std::stringstream ss(str);
        std::string group;
        while (std::getline(ss, group, ':')) {
            try {
                groups.push_back(static_cast<uint16_t>(std::stoul(group, nullptr, 16)));
            } catch (...) {
                return false;
            }
        }
    }

    if (groups.size() != 8) return false;

    for (int i = 0; i < 8; i++) {
        result[i * 2] = static_cast<uint8_t>(groups[i] >> 8);
        result[i * 2 + 1] = static_cast<uint8_t>(groups[i] & 0xff);
    }

    out = result;
    return true;
}

std::string FormatIPv4(const std::array<uint8_t, 4>& addr) {
    return std::to_string(addr[0]) + "." +
           std::to_string(addr[1]) + "." +
           std::to_string(addr[2]) + "." +
           std::to_string(addr[3]);
}

std::string FormatIPv6(const std::array<uint8_t, 16>& addr) {
    std::ostringstream ss;

    // Find longest run of zeros for :: compression
    int bestStart = -1, bestLen = 0;
    int curStart = -1, curLen = 0;

    for (int i = 0; i < 8; i++) {
        uint16_t group = (static_cast<uint16_t>(addr[i * 2]) << 8) | addr[i * 2 + 1];
        if (group == 0) {
            if (curStart < 0) {
                curStart = i;
                curLen = 1;
            } else {
                curLen++;
            }
        } else {
            if (curLen > bestLen) {
                bestStart = curStart;
                bestLen = curLen;
            }
            curStart = -1;
            curLen = 0;
        }
    }
    if (curLen > bestLen) {
        bestStart = curStart;
        bestLen = curLen;
    }

    // Only compress if at least 2 groups
    if (bestLen < 2) {
        bestStart = -1;
        bestLen = 0;
    }

    bool first = true;
    // lgtm[cpp/loop-variable-changed] - Intentional: skip compressed zero groups in IPv6 formatting
    for (int i = 0; i < 8; i++) {
        if (i == bestStart) {
            ss << (first ? "::" : ":");
            i += bestLen - 1;
            first = false;
            continue;
        }
        if (!first) ss << ":";
        first = false;
        uint16_t group = (static_cast<uint16_t>(addr[i * 2]) << 8) | addr[i * 2 + 1];
        ss << std::hex << group;
    }

    return ss.str();
}

// ============================================================================
// CServiceHash
// ============================================================================

// Simple random number generation for salt initialization
static uint64_t GetRandomSalt() {
    static std::random_device rd;
    static std::mt19937_64 gen(rd());
    return gen();
}

CServiceHash::CServiceHash()
    : m_salt_k0{GetRandomSalt()}, m_salt_k1{GetRandomSalt()} {}

CServiceHash::CServiceHash(uint64_t salt_k0, uint64_t salt_k1)
    : m_salt_k0{salt_k0}, m_salt_k1{salt_k1} {}

std::string OnionToString(const std::array<uint8_t, 32>& addr) {
    return EncodeTorV3Address(addr) + ".onion";
}

bool MaybeFlipIPv6toCJDNS(CService& service) {
    if (service.IsIPv6() && !service.GetAddrBytes().empty()) {
        const auto& bytes = service.GetAddrBytes();
        if (bytes[0] == CJDNS_PREFIX) {
            // This is actually a CJDNS address masquerading as IPv6
            // Re-set it with proper network type detection
            std::array<uint8_t, 16> addr;
            std::copy_n(bytes.begin(), 16, addr.begin());
            service.SetIPv6(addr);  // SetIPv6 detects CJDNS prefix
            return true;
        }
    }
    return false;
}

size_t CServiceHash::operator()(const CService& addr) const noexcept {
    // SipHash-2-4 style hashing
    uint64_t v0 = m_salt_k0 ^ 0x736f6d6570736575ULL;
    uint64_t v1 = m_salt_k1 ^ 0x646f72616e646f6dULL;
    uint64_t v2 = m_salt_k0 ^ 0x6c7967656e657261ULL;
    uint64_t v3 = m_salt_k1 ^ 0x7465646279746573ULL;

    // Hash the network type
    v3 ^= static_cast<uint64_t>(addr.GetNetwork());
    v0 += v1; v1 = (v1 << 13) | (v1 >> 51); v1 ^= v0;
    v0 = (v0 << 32) | (v0 >> 32);
    v2 += v3; v3 = (v3 << 16) | (v3 >> 48); v3 ^= v2;
    v0 += v3; v3 = (v3 << 21) | (v3 >> 43); v3 ^= v0;
    v2 += v1; v1 = (v1 << 17) | (v1 >> 47); v1 ^= v2;
    v2 = (v2 << 32) | (v2 >> 32);
    v0 ^= static_cast<uint64_t>(addr.GetNetwork());

    // Hash the port
    v3 ^= static_cast<uint64_t>(addr.GetPort());
    v0 += v1; v1 = (v1 << 13) | (v1 >> 51); v1 ^= v0;
    v0 = (v0 << 32) | (v0 >> 32);
    v2 += v3; v3 = (v3 << 16) | (v3 >> 48); v3 ^= v2;
    v0 += v3; v3 = (v3 << 21) | (v3 >> 43); v3 ^= v0;
    v2 += v1; v1 = (v1 << 17) | (v1 >> 47); v1 ^= v2;
    v2 = (v2 << 32) | (v2 >> 32);
    v0 ^= static_cast<uint64_t>(addr.GetPort());

    // Hash the address bytes
    const auto& addrBytes = addr.GetAddrBytes();
    for (size_t i = 0; i < addrBytes.size(); i += 8) {
        uint64_t chunk = 0;
        for (size_t j = 0; j < 8 && i + j < addrBytes.size(); ++j) {
            chunk |= static_cast<uint64_t>(addrBytes[i + j]) << (j * 8);
        }
        v3 ^= chunk;
        v0 += v1; v1 = (v1 << 13) | (v1 >> 51); v1 ^= v0;
        v0 = (v0 << 32) | (v0 >> 32);
        v2 += v3; v3 = (v3 << 16) | (v3 >> 48); v3 ^= v2;
        v0 += v3; v3 = (v3 << 21) | (v3 >> 43); v3 ^= v0;
        v2 += v1; v1 = (v1 << 17) | (v1 >> 47); v1 ^= v2;
        v2 = (v2 << 32) | (v2 >> 32);
        v0 ^= chunk;
    }

    // Finalize
    v2 ^= 0xff;
    for (int i = 0; i < 4; i++) {
        v0 += v1; v1 = (v1 << 13) | (v1 >> 51); v1 ^= v0;
        v0 = (v0 << 32) | (v0 >> 32);
        v2 += v3; v3 = (v3 << 16) | (v3 >> 48); v3 ^= v2;
        v0 += v3; v3 = (v3 << 21) | (v3 >> 43); v3 ^= v0;
        v2 += v1; v1 = (v1 << 17) | (v1 >> 47); v1 ^= v2;
        v2 = (v2 << 32) | (v2 >> 32);
    }

    return static_cast<size_t>(v0 ^ v1 ^ v2 ^ v3);
}

} // namespace net
