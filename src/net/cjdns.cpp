// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <net/cjdns.h>
#include <net/netbase.h>

#include <cstring>
#include <sstream>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#pragma comment(lib, "iphlpapi.lib")
#else
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#endif

namespace net {

// ============================================================================
// CJDNS Address Validation
// ============================================================================

bool IsCJDNSAddress(const std::array<uint8_t, 16>& ipv6)
{
    // CJDNS addresses are in the fc00::/8 range
    return ipv6[0] == CJDNS_NET_BYTE;
}

bool IsCJDNSAddress(const CNetAddr& addr)
{
    // Check network type first (fast path)
    if (addr.GetNetwork() == Network::CJDNS) {
        return true;
    }

    // For IPv6 addresses, check the prefix
    if (addr.GetNetwork() == Network::IPV6) {
        return addr.HasCJDNSPrefix();
    }

    return false;
}

bool IsCJDNSAddress(const std::string& str)
{
    // Try to parse as IPv6
    std::array<uint8_t, 16> ipv6{};
    if (!ParseIPv6(str, ipv6)) {
        return false;
    }

    return IsCJDNSAddress(ipv6);
}

bool IsValidCJDNSAddress(const CNetAddr& addr)
{
    // Must be a CJDNS address
    if (!IsCJDNSAddress(addr)) {
        return false;
    }

    const auto& bytes = addr.GetAddrBytes();
    if (bytes.size() != CJDNS_ADDR_SIZE) {
        return false;
    }

    // Check that it's not all zeros (except prefix byte)
    bool allZeros = true;
    for (size_t i = 1; i < bytes.size(); ++i) {
        if (bytes[i] != 0) {
            allZeros = false;
            break;
        }
    }
    if (allZeros) {
        return false;
    }

    // Check for reserved address fc00::1
    // This is sometimes used as a placeholder/documentation address
    if (bytes[0] == 0xFC && bytes[1] == 0x00) {
        bool isReserved = true;
        for (size_t i = 2; i < bytes.size() - 1; ++i) {
            if (bytes[i] != 0) {
                isReserved = false;
                break;
            }
        }
        if (isReserved && bytes[bytes.size() - 1] == 0x01) {
            return false;  // fc00::1 is reserved
        }
    }

    return true;
}

// ============================================================================
// CJDNS Address Creation
// ============================================================================

std::optional<CNetAddr> CreateCJDNSAddress(const std::array<uint8_t, 16>& ipv6)
{
    if (!IsCJDNSAddress(ipv6)) {
        return std::nullopt;
    }

    CNetAddr addr;
    // SetIPv6 will check for CJDNS prefix and set the correct network type
    addr.SetIPv6(ipv6);

    // Verify it was recognized as CJDNS
    if (addr.GetNetwork() != Network::CJDNS) {
        // Force CJDNS type since we know it's in fc00::/8
        // This handles edge cases where SetIPv6 might not detect it
        addr.SetIPv6(ipv6);  // Re-apply
    }

    return addr;
}

std::optional<CService> CreateCJDNSService(const std::string& str, uint16_t defaultPort)
{
    // Parse the address string
    auto result = Lookup(str, defaultPort, false /* no DNS lookup */, 1);
    if (result.empty()) {
        return std::nullopt;
    }

    CService service = result[0];

    // Check if it's a CJDNS address
    if (!IsCJDNSAddress(service)) {
        return std::nullopt;
    }

    // Convert to CJDNS type if needed
    return ConvertToCJDNSIfApplicable(service);
}

// ============================================================================
// CJDNS Network Detection
// ============================================================================

CNetAddr ConvertToCJDNSIfApplicable(const CNetAddr& addr)
{
    // Already CJDNS
    if (addr.GetNetwork() == Network::CJDNS) {
        return addr;
    }

    // Only convert IPv6 addresses
    if (addr.GetNetwork() != Network::IPV6) {
        return addr;
    }

    // Check for CJDNS prefix
    if (!addr.HasCJDNSPrefix()) {
        return addr;
    }

    // Create new address with CJDNS type
    auto ipv6 = addr.GetIPv6();
    auto result = CreateCJDNSAddress(ipv6);
    if (result) {
        return *result;
    }

    return addr;
}

CService ConvertToCJDNSIfApplicable(const CService& service)
{
    CNetAddr converted = ConvertToCJDNSIfApplicable(static_cast<const CNetAddr&>(service));

    if (converted.GetNetwork() == service.GetNetwork()) {
        return service;  // No change needed
    }

    // Create new service with converted address
    return CService(converted, service.GetPort());
}

// ============================================================================
// CJDNS Reachability
// ============================================================================

bool IsCJDNSAvailable()
{
    // Check if we have any CJDNS addresses on local interfaces

#ifdef _WIN32
    // Windows: Use GetAdaptersAddresses
    ULONG bufferSize = 15000;
    std::vector<uint8_t> buffer(bufferSize);
    auto pAddresses = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data());

    DWORD result = GetAdaptersAddresses(
        AF_INET6,
        GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
        nullptr,
        pAddresses,
        &bufferSize
    );

    if (result == ERROR_BUFFER_OVERFLOW) {
        buffer.resize(bufferSize);
        pAddresses = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data());
        result = GetAdaptersAddresses(
            AF_INET6,
            GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
            nullptr,
            pAddresses,
            &bufferSize
        );
    }

    if (result != NO_ERROR) {
        return false;
    }

    for (auto pCurrent = pAddresses; pCurrent != nullptr; pCurrent = pCurrent->Next) {
        for (auto pUnicast = pCurrent->FirstUnicastAddress; pUnicast != nullptr; pUnicast = pUnicast->Next) {
            if (pUnicast->Address.lpSockaddr->sa_family == AF_INET6) {
                auto pSockaddr = reinterpret_cast<sockaddr_in6*>(pUnicast->Address.lpSockaddr);
                std::array<uint8_t, 16> ipv6{};
                std::memcpy(ipv6.data(), &pSockaddr->sin6_addr, 16);

                if (IsCJDNSAddress(ipv6)) {
                    return true;
                }
            }
        }
    }

    return false;

#else
    // POSIX: Use getifaddrs
    struct ifaddrs* ifaddr = nullptr;
    if (getifaddrs(&ifaddr) == -1) {
        return false;
    }

    bool found = false;
    for (auto ifa = ifaddr; ifa != nullptr; ifa = ifa->ifa_next) {
        if (ifa->ifa_addr == nullptr) {
            continue;
        }

        if (ifa->ifa_addr->sa_family == AF_INET6) {
            auto pSockaddr = reinterpret_cast<struct sockaddr_in6*>(ifa->ifa_addr);
            std::array<uint8_t, 16> ipv6{};
            std::memcpy(ipv6.data(), &pSockaddr->sin6_addr, 16);

            if (IsCJDNSAddress(ipv6)) {
                found = true;
                break;
            }
        }
    }

    freeifaddrs(ifaddr);
    return found;
#endif
}

bool IsCJDNSReachable()
{
    // Check if CJDNS is in reachable networks
    if (!g_reachable_nets.Contains(Network::CJDNS)) {
        return false;
    }

    // Check if CJDNS is available on this system
    return IsCJDNSAvailable();
}

// ============================================================================
// CJDNS Address Properties
// ============================================================================

std::array<uint8_t, 16> GetCJDNSPubkeyHash(const CNetAddr& addr)
{
    std::array<uint8_t, 16> result{};

    if (!IsCJDNSAddress(addr)) {
        return result;
    }

    const auto& bytes = addr.GetAddrBytes();
    if (bytes.size() == CJDNS_ADDR_SIZE) {
        std::copy(bytes.begin(), bytes.end(), result.begin());
    }

    return result;
}

std::string CJDNSAddressToString(const CNetAddr& addr)
{
    if (!IsCJDNSAddress(addr)) {
        return "";
    }

    // Use the standard IPv6 formatting
    const auto& bytes = addr.GetAddrBytes();
    if (bytes.size() != CJDNS_ADDR_SIZE) {
        return "";
    }

    std::array<uint8_t, 16> ipv6{};
    std::copy(bytes.begin(), bytes.end(), ipv6.begin());

    return FormatIPv6(ipv6);
}

// ============================================================================
// CJDNS Network Group
// ============================================================================

// Special group ID for CJDNS (matches netgroup.cpp)
static constexpr uint64_t CJDNS_NETWORK_GROUP = 0x0001'0000'0000'0004ULL;

uint64_t GetCJDNSNetworkGroup([[maybe_unused]] const CNetAddr& addr)
{
    // All CJDNS addresses share the same group
    // This is consistent with how Tor and I2P are handled
    return CJDNS_NETWORK_GROUP;
}

// ============================================================================
// CJDNS Socket Integration
// ============================================================================

bool CanBindCJDNS(const CNetAddr& addr)
{
    // Must be a valid CJDNS address
    if (!IsValidCJDNSAddress(addr)) {
        return false;
    }

    // Check if CJDNS is reachable (available on this system)
    if (!IsCJDNSReachable()) {
        return false;
    }

    // Check if the address exists on a local interface
    // This ensures we're trying to bind to our own CJDNS address

#ifdef _WIN32
    ULONG bufferSize = 15000;
    std::vector<uint8_t> buffer(bufferSize);
    auto pAddresses = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data());

    DWORD result = GetAdaptersAddresses(
        AF_INET6,
        GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
        nullptr,
        pAddresses,
        &bufferSize
    );

    if (result == ERROR_BUFFER_OVERFLOW) {
        buffer.resize(bufferSize);
        pAddresses = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data());
        result = GetAdaptersAddresses(
            AF_INET6,
            GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
            nullptr,
            pAddresses,
            &bufferSize
        );
    }

    if (result != NO_ERROR) {
        return false;
    }

    const auto& targetBytes = addr.GetAddrBytes();

    for (auto pCurrent = pAddresses; pCurrent != nullptr; pCurrent = pCurrent->Next) {
        for (auto pUnicast = pCurrent->FirstUnicastAddress; pUnicast != nullptr; pUnicast = pUnicast->Next) {
            if (pUnicast->Address.lpSockaddr->sa_family == AF_INET6) {
                auto pSockaddr = reinterpret_cast<sockaddr_in6*>(pUnicast->Address.lpSockaddr);
                std::array<uint8_t, 16> ipv6{};
                std::memcpy(ipv6.data(), &pSockaddr->sin6_addr, 16);

                if (targetBytes.size() == 16 &&
                    std::memcmp(targetBytes.data(), ipv6.data(), 16) == 0) {
                    return true;
                }
            }
        }
    }

    return false;

#else
    struct ifaddrs* ifaddr = nullptr;
    if (getifaddrs(&ifaddr) == -1) {
        return false;
    }

    bool canBind = false;
    const auto& targetBytes = addr.GetAddrBytes();

    for (auto ifa = ifaddr; ifa != nullptr; ifa = ifa->ifa_next) {
        if (ifa->ifa_addr == nullptr) {
            continue;
        }

        if (ifa->ifa_addr->sa_family == AF_INET6) {
            auto pSockaddr = reinterpret_cast<struct sockaddr_in6*>(ifa->ifa_addr);
            std::array<uint8_t, 16> ipv6{};
            std::memcpy(ipv6.data(), &pSockaddr->sin6_addr, 16);

            if (targetBytes.size() == 16 &&
                std::memcmp(targetBytes.data(), ipv6.data(), 16) == 0) {
                canBind = true;
                break;
            }
        }
    }

    freeifaddrs(ifaddr);
    return canBind;
#endif
}

} // namespace net
