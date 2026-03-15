// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <net/netaddress.h>
#include <net/p2p_features.h>

#include <algorithm>
#include <cstring>
#include <sstream>
#include <stdexcept>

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

} // namespace net
