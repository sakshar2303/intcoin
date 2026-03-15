// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <net/pcp.h>
#include <crypto/interface/random.h>
#include <util/logging.h>

#include <algorithm>
#include <cstring>
#include <random>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#pragma comment(lib, "iphlpapi.lib")
#pragma comment(lib, "ws2_32.lib")
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#include <ifaddrs.h>
#include <net/if.h>
#ifdef __linux__
#include <linux/rtnetlink.h>
#elif defined(__APPLE__) || defined(__FreeBSD__)
#include <net/route.h>
#include <sys/sysctl.h>
#endif
#endif

namespace net {

// ============================================================================
// Utility Functions
// ============================================================================

const char* PCPResultString(PCPResult result) {
    switch (result) {
        case PCPResult::SUCCESS: return "success";
        case PCPResult::NETWORK_ERROR: return "network error";
        case PCPResult::TIMEOUT: return "timeout";
        case PCPResult::PROTOCOL_ERROR: return "protocol error";
        case PCPResult::UNSUPP_VERSION: return "unsupported version";
        case PCPResult::NOT_AUTHORIZED: return "not authorized";
        case PCPResult::NO_RESOURCES: return "no resources";
        case PCPResult::UNSUPP_PROTOCOL: return "unsupported protocol";
        case PCPResult::ADDRESS_MISMATCH: return "address mismatch";
        case PCPResult::MALFORMED_REQUEST: return "malformed request";
        case PCPResult::GATEWAY_NOT_FOUND: return "gateway not found";
        case PCPResult::FALLBACK_TO_NATPMP: return "fallback to NAT-PMP";
    }
    return "unknown";
}

std::string PCPMappingResult::ToString() const {
    std::string result;
    result += "v" + std::to_string(version) + " ";
    result += internalAddr.ToString() + " -> ";
    result += externalAddr.ToString();
    result += " (lifetime=" + std::to_string(lifetime) + "s)";
    return result;
}

PCPNonce GeneratePCPNonce() {
    PCPNonce nonce;
    crypto::GetStrongRandomBytes(crypto::MutableByteSpan{nonce.data(), nonce.size()});
    return nonce;
}

// ============================================================================
// Platform-specific Gateway Discovery
// ============================================================================

#ifdef __linux__
std::optional<CNetAddr> QueryDefaultGateway(Network network) {
    int sock = socket(AF_NETLINK, SOCK_RAW, NETLINK_ROUTE);
    if (sock < 0) {
        return std::nullopt;
    }

    struct {
        struct nlmsghdr nlh;
        struct rtmsg rtm;
    } request;

    memset(&request, 0, sizeof(request));
    request.nlh.nlmsg_len = NLMSG_LENGTH(sizeof(struct rtmsg));
    request.nlh.nlmsg_type = RTM_GETROUTE;
    request.nlh.nlmsg_flags = NLM_F_REQUEST | NLM_F_DUMP;
    request.nlh.nlmsg_seq = 1;
    request.nlh.nlmsg_pid = getpid();
    request.rtm.rtm_family = (network == Network::IPV6) ? AF_INET6 : AF_INET;
    request.rtm.rtm_table = RT_TABLE_MAIN;

    if (send(sock, &request, request.nlh.nlmsg_len, 0) < 0) {
        close(sock);
        return std::nullopt;
    }

    char buf[8192];
    ssize_t len = recv(sock, buf, sizeof(buf), 0);
    close(sock);

    if (len <= 0) {
        return std::nullopt;
    }

    for (struct nlmsghdr* nlh = reinterpret_cast<struct nlmsghdr*>(buf);
         NLMSG_OK(nlh, static_cast<size_t>(len));
         nlh = NLMSG_NEXT(nlh, len)) {

        if (nlh->nlmsg_type == NLMSG_DONE) break;
        if (nlh->nlmsg_type == NLMSG_ERROR) break;
        if (nlh->nlmsg_type != RTM_NEWROUTE) continue;

        struct rtmsg* rtm = static_cast<struct rtmsg*>(NLMSG_DATA(nlh));

        // Only interested in default routes (dst_len == 0)
        if (rtm->rtm_dst_len != 0) continue;
        if (rtm->rtm_table != RT_TABLE_MAIN) continue;

        struct rtattr* rta = RTM_RTA(rtm);
        int rtl = RTM_PAYLOAD(nlh);

        while (RTA_OK(rta, rtl)) {
            if (rta->rta_type == RTA_GATEWAY) {
                if (network == Network::IPV6 && rtm->rtm_family == AF_INET6) {
                    struct in6_addr* addr = static_cast<struct in6_addr*>(RTA_DATA(rta));
                    return CNetAddr(*addr);
                } else if (network == Network::IPV4 && rtm->rtm_family == AF_INET) {
                    struct in_addr* addr = static_cast<struct in_addr*>(RTA_DATA(rta));
                    return CNetAddr(*addr);
                }
            }
            rta = RTA_NEXT(rta, rtl);
        }
    }

    return std::nullopt;
}

#elif defined(__APPLE__) || defined(__FreeBSD__)
std::optional<CNetAddr> QueryDefaultGateway(Network network) {
    int mib[6];
    mib[0] = CTL_NET;
    mib[1] = PF_ROUTE;
    mib[2] = 0;
    mib[3] = (network == Network::IPV6) ? AF_INET6 : AF_INET;
    mib[4] = NET_RT_FLAGS;
    mib[5] = RTF_GATEWAY;

    size_t len = 0;
    if (sysctl(mib, 6, nullptr, &len, nullptr, 0) < 0) {
        return std::nullopt;
    }

    std::vector<char> buf(len);
    if (sysctl(mib, 6, buf.data(), &len, nullptr, 0) < 0) {
        return std::nullopt;
    }

    for (char* ptr = buf.data(); ptr < buf.data() + len; ) {
        struct rt_msghdr* rtm = reinterpret_cast<struct rt_msghdr*>(ptr);

        if (rtm->rtm_flags & RTF_GATEWAY) {
            struct sockaddr* sa = reinterpret_cast<struct sockaddr*>(rtm + 1);

            // Skip destination address
            if (sa->sa_family == AF_INET || sa->sa_family == AF_INET6) {
                sa = reinterpret_cast<struct sockaddr*>(
                    reinterpret_cast<char*>(sa) + sa->sa_len);
            }

            // This should be the gateway
            if (network == Network::IPV4 && sa->sa_family == AF_INET) {
                struct sockaddr_in* sin = reinterpret_cast<struct sockaddr_in*>(sa);
                return CNetAddr(sin->sin_addr);
            } else if (network == Network::IPV6 && sa->sa_family == AF_INET6) {
                struct sockaddr_in6* sin6 = reinterpret_cast<struct sockaddr_in6*>(sa);
                return CNetAddr(sin6->sin6_addr);
            }
        }

        ptr += rtm->rtm_msglen;
    }

    return std::nullopt;
}

#elif defined(_WIN32)
std::optional<CNetAddr> QueryDefaultGateway(Network network) {
    ULONG bufLen = 15000;
    std::vector<char> buf(bufLen);
    PIP_ADAPTER_ADDRESSES addresses = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data());

    ULONG family = (network == Network::IPV6) ? AF_INET6 : AF_INET;
    DWORD ret = GetAdaptersAddresses(family, GAA_FLAG_INCLUDE_GATEWAYS, nullptr, addresses, &bufLen);

    if (ret == ERROR_BUFFER_OVERFLOW) {
        buf.resize(bufLen);
        addresses = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data());
        ret = GetAdaptersAddresses(family, GAA_FLAG_INCLUDE_GATEWAYS, nullptr, addresses, &bufLen);
    }

    if (ret != NO_ERROR) {
        return std::nullopt;
    }

    for (PIP_ADAPTER_ADDRESSES addr = addresses; addr; addr = addr->Next) {
        if (addr->OperStatus != IfOperStatusUp) continue;

        for (PIP_ADAPTER_GATEWAY_ADDRESS gw = addr->FirstGatewayAddress; gw; gw = gw->Next) {
            if (network == Network::IPV4 && gw->Address.lpSockaddr->sa_family == AF_INET) {
                struct sockaddr_in* sin = reinterpret_cast<struct sockaddr_in*>(gw->Address.lpSockaddr);
                return CNetAddr(sin->sin_addr);
            } else if (network == Network::IPV6 && gw->Address.lpSockaddr->sa_family == AF_INET6) {
                struct sockaddr_in6* sin6 = reinterpret_cast<struct sockaddr_in6*>(gw->Address.lpSockaddr);
                return CNetAddr(sin6->sin6_addr);
            }
        }
    }

    return std::nullopt;
}

#else
std::optional<CNetAddr> QueryDefaultGateway(Network /*network*/) {
    // Unsupported platform
    return std::nullopt;
}
#endif

// ============================================================================
// Local Address Discovery
// ============================================================================

std::vector<CNetAddr> GetLocalAddresses() {
    std::vector<CNetAddr> addresses;

#ifdef _WIN32
    ULONG bufLen = 15000;
    std::vector<char> buf(bufLen);
    PIP_ADAPTER_ADDRESSES adapters = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data());

    DWORD ret = GetAdaptersAddresses(AF_UNSPEC, 0, nullptr, adapters, &bufLen);
    if (ret == ERROR_BUFFER_OVERFLOW) {
        buf.resize(bufLen);
        adapters = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data());
        ret = GetAdaptersAddresses(AF_UNSPEC, 0, nullptr, adapters, &bufLen);
    }

    if (ret != NO_ERROR) {
        return addresses;
    }

    for (PIP_ADAPTER_ADDRESSES adapter = adapters; adapter; adapter = adapter->Next) {
        if (adapter->OperStatus != IfOperStatusUp) continue;

        for (PIP_ADAPTER_UNICAST_ADDRESS ua = adapter->FirstUnicastAddress; ua; ua = ua->Next) {
            CNetAddr addr;
            if (ua->Address.lpSockaddr->sa_family == AF_INET) {
                struct sockaddr_in* sin = reinterpret_cast<struct sockaddr_in*>(ua->Address.lpSockaddr);
                addr = CNetAddr(sin->sin_addr);
            } else if (ua->Address.lpSockaddr->sa_family == AF_INET6) {
                struct sockaddr_in6* sin6 = reinterpret_cast<struct sockaddr_in6*>(ua->Address.lpSockaddr);
                addr = CNetAddr(sin6->sin6_addr);
            } else {
                continue;
            }

            if (!addr.IsLocal()) {
                addresses.push_back(addr);
            }
        }
    }
#else
    struct ifaddrs* ifap = nullptr;
    if (getifaddrs(&ifap) != 0) {
        return addresses;
    }

    for (struct ifaddrs* ifa = ifap; ifa; ifa = ifa->ifa_next) {
        if (!ifa->ifa_addr) continue;
        if (!(ifa->ifa_flags & IFF_UP)) continue;
        if (ifa->ifa_flags & IFF_LOOPBACK) continue;

        CNetAddr addr;
        if (ifa->ifa_addr->sa_family == AF_INET) {
            struct sockaddr_in* sin = reinterpret_cast<struct sockaddr_in*>(ifa->ifa_addr);
            addr = CNetAddr(sin->sin_addr);
        } else if (ifa->ifa_addr->sa_family == AF_INET6) {
            struct sockaddr_in6* sin6 = reinterpret_cast<struct sockaddr_in6*>(ifa->ifa_addr);
            addr = CNetAddr(sin6->sin6_addr);
        } else {
            continue;
        }

        if (!addr.IsLocal()) {
            addresses.push_back(addr);
        }
    }

    freeifaddrs(ifap);
#endif

    return addresses;
}

// ============================================================================
// Socket Utilities
// ============================================================================

namespace {

class UDPSocket {
public:
    UDPSocket() : m_sock(-1) {}
    ~UDPSocket() { Close(); }

    bool Create(int family) {
        Close();
#ifdef _WIN32
        m_sock = static_cast<int>(socket(family, SOCK_DGRAM, IPPROTO_UDP));
#else
        m_sock = socket(family, SOCK_DGRAM, IPPROTO_UDP);
#endif
        return m_sock >= 0;
    }

    bool SetTimeout(std::chrono::milliseconds timeout) {
        if (m_sock < 0) return false;

#ifdef _WIN32
        DWORD tv = static_cast<DWORD>(timeout.count());
        return setsockopt(m_sock, SOL_SOCKET, SO_RCVTIMEO,
                         reinterpret_cast<const char*>(&tv), sizeof(tv)) == 0;
#else
        struct timeval tv;
        tv.tv_sec = timeout.count() / 1000;
        tv.tv_usec = (timeout.count() % 1000) * 1000;
        return setsockopt(m_sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)) == 0;
#endif
    }

    ssize_t SendTo(const void* data, size_t len, const CNetAddr& addr, uint16_t port) {
        if (m_sock < 0) return -1;

        struct sockaddr_storage ss;
        socklen_t sslen = sizeof(ss);
        memset(&ss, 0, sizeof(ss));

        if (addr.IsIPv4()) {
            struct sockaddr_in* sin = reinterpret_cast<struct sockaddr_in*>(&ss);
            sin->sin_family = AF_INET;
            sin->sin_port = htons(port);
            (void)addr.GetInAddr(&sin->sin_addr);
            sslen = sizeof(*sin);
        } else {
            struct sockaddr_in6* sin6 = reinterpret_cast<struct sockaddr_in6*>(&ss);
            sin6->sin6_family = AF_INET6;
            sin6->sin6_port = htons(port);
            (void)addr.GetIn6Addr(&sin6->sin6_addr);
            sslen = sizeof(*sin6);
        }

        return sendto(m_sock, static_cast<const char*>(data), len, 0,
                     reinterpret_cast<struct sockaddr*>(&ss), sslen);
    }

    ssize_t RecvFrom(void* buf, size_t len, CNetAddr* fromAddr = nullptr) {
        if (m_sock < 0) return -1;

        struct sockaddr_storage ss;
        socklen_t sslen = sizeof(ss);

        ssize_t ret = recvfrom(m_sock, static_cast<char*>(buf), len, 0,
                               reinterpret_cast<struct sockaddr*>(&ss), &sslen);

        if (ret > 0 && fromAddr) {
            if (ss.ss_family == AF_INET) {
                struct sockaddr_in* sin = reinterpret_cast<struct sockaddr_in*>(&ss);
                *fromAddr = CNetAddr(sin->sin_addr);
            } else if (ss.ss_family == AF_INET6) {
                struct sockaddr_in6* sin6 = reinterpret_cast<struct sockaddr_in6*>(&ss);
                *fromAddr = CNetAddr(sin6->sin6_addr);
            }
        }

        return ret;
    }

    void Close() {
        if (m_sock >= 0) {
#ifdef _WIN32
            closesocket(m_sock);
#else
            close(m_sock);
#endif
            m_sock = -1;
        }
    }

private:
    int m_sock;
};

// Write uint16 in network byte order
void WriteUint16BE(uint8_t* buf, uint16_t val) {
    buf[0] = (val >> 8) & 0xFF;
    buf[1] = val & 0xFF;
}

// Write uint32 in network byte order
void WriteUint32BE(uint8_t* buf, uint32_t val) {
    buf[0] = (val >> 24) & 0xFF;
    buf[1] = (val >> 16) & 0xFF;
    buf[2] = (val >> 8) & 0xFF;
    buf[3] = val & 0xFF;
}

// Read uint16 in network byte order
uint16_t ReadUint16BE(const uint8_t* buf) {
    return (static_cast<uint16_t>(buf[0]) << 8) | buf[1];
}

// Read uint32 in network byte order
uint32_t ReadUint32BE(const uint8_t* buf) {
    return (static_cast<uint32_t>(buf[0]) << 24) |
           (static_cast<uint32_t>(buf[1]) << 16) |
           (static_cast<uint32_t>(buf[2]) << 8) |
           buf[3];
}

// Convert IPv4 address to IPv4-mapped IPv6 for PCP
void IPv4ToMappedIPv6(const CNetAddr& v4addr, uint8_t* out) {
    memset(out, 0, 10);
    out[10] = 0xFF;
    out[11] = 0xFF;

    struct in_addr addr;
    (void)v4addr.GetInAddr(&addr);
    memcpy(out + 12, &addr, 4);
}

// Build PCP MAP request
size_t BuildPCPMapRequest(uint8_t* buf, const PCPNonce& nonce, const CNetAddr& internalAddr,
                          uint16_t internalPort, uint16_t externalPort, uint8_t protocol,
                          uint32_t lifetime) {
    size_t pos = 0;

    // PCP Common Request Header (24 bytes)
    buf[pos++] = PCP_VERSION;                          // Version
    buf[pos++] = PCP_OPCODE_MAP;                       // Opcode (MAP = 1)
    WriteUint16BE(buf + pos, 0);                       // Reserved
    pos += 2;
    WriteUint32BE(buf + pos, lifetime);                // Requested lifetime
    pos += 4;

    // Client IP address (128 bits as IPv4-mapped IPv6)
    if (internalAddr.IsIPv4()) {
        IPv4ToMappedIPv6(internalAddr, buf + pos);
    } else {
        struct in6_addr addr6;
        (void)internalAddr.GetIn6Addr(&addr6);
        memcpy(buf + pos, &addr6, 16);
    }
    pos += 16;

    // MAP Opcode-specific payload (36 bytes)
    memcpy(buf + pos, nonce.data(), PCP_NONCE_SIZE);   // Mapping nonce
    pos += PCP_NONCE_SIZE;
    buf[pos++] = protocol;                             // Protocol
    memset(buf + pos, 0, 3);                           // Reserved
    pos += 3;
    WriteUint16BE(buf + pos, internalPort);            // Internal port
    pos += 2;
    WriteUint16BE(buf + pos, externalPort);            // Suggested external port
    pos += 2;

    // Suggested external address (128 bits, all zeros = any)
    memset(buf + pos, 0, 16);
    pos += 16;

    return pos;  // Should be 60 bytes total
}

// Parse PCP MAP response
PCPMappingResponse ParsePCPMapResponse(const uint8_t* buf, size_t len, const PCPNonce& expectedNonce,
                                       uint16_t /*internalPort*/, const CNetAddr& internalAddr) {
    if (len < 60) {
        return PCPMappingError(PCPResult::PROTOCOL_ERROR, "Response too short");
    }

    // Check version
    uint8_t version = buf[0];
    if (version != PCP_VERSION) {
        if (version == 0) {
            // NAT-PMP response to PCP request - indicates PCP not supported
            return PCPMappingError(PCPResult::FALLBACK_TO_NATPMP, "Server responded with NAT-PMP");
        }
        return PCPMappingError(PCPResult::UNSUPP_VERSION, version, "Unsupported version");
    }

    // Check response bit (bit 7 of opcode byte)
    uint8_t opcode = buf[1];
    if (!(opcode & 0x80)) {
        return PCPMappingError(PCPResult::PROTOCOL_ERROR, "Not a response");
    }
    opcode &= 0x7F;

    if (opcode != PCP_OPCODE_MAP) {
        return PCPMappingError(PCPResult::PROTOCOL_ERROR, "Wrong opcode");
    }

    // Result code
    uint8_t resultCode = buf[3];
    if (resultCode != PCP_RESULT_SUCCESS) {
        PCPResult result;
        switch (resultCode) {
            case PCP_RESULT_UNSUPP_VERSION: result = PCPResult::UNSUPP_VERSION; break;
            case PCP_RESULT_NOT_AUTHORIZED: result = PCPResult::NOT_AUTHORIZED; break;
            case PCP_RESULT_NO_RESOURCES: result = PCPResult::NO_RESOURCES; break;
            case PCP_RESULT_UNSUPP_PROTOCOL: result = PCPResult::UNSUPP_PROTOCOL; break;
            case PCP_RESULT_ADDRESS_MISMATCH: result = PCPResult::ADDRESS_MISMATCH; break;
            case PCP_RESULT_MALFORMED_REQUEST: result = PCPResult::MALFORMED_REQUEST; break;
            default: result = PCPResult::PROTOCOL_ERROR; break;
        }
        return PCPMappingError(result, resultCode, "PCP error");
    }

    // Lifetime
    uint32_t lifetime = ReadUint32BE(buf + 4);

    // Skip epoch time (4 bytes) and reserved (12 bytes)

    // MAP response payload starts at offset 24
    const uint8_t* payload = buf + 24;

    // Check nonce
    PCPNonce responseNonce;
    memcpy(responseNonce.data(), payload, PCP_NONCE_SIZE);
    if (responseNonce != expectedNonce) {
        return PCPMappingError(PCPResult::PROTOCOL_ERROR, "Nonce mismatch");
    }

    // Protocol, reserved (skip)
    // Internal port
    uint16_t assignedInternalPort = ReadUint16BE(payload + 16);
    // External port
    uint16_t externalPort = ReadUint16BE(payload + 18);
    // External address (16 bytes)
    const uint8_t* extAddrBytes = payload + 20;

    // Build result
    PCPMappingResult mapping_result;
    mapping_result.version = PCP_VERSION;
    mapping_result.nonce = responseNonce;
    mapping_result.lifetime = lifetime;
    mapping_result.createdAt = std::chrono::steady_clock::now();
    mapping_result.expiresAt = mapping_result.createdAt + std::chrono::seconds(lifetime);

    // Set internal address
    mapping_result.internalAddr = CService(internalAddr, assignedInternalPort);

    // Parse external address (check if IPv4-mapped)
    bool isIPv4Mapped = true;
    for (int i = 0; i < 10; i++) {
        if (extAddrBytes[i] != 0) { isIPv4Mapped = false; break; }
    }
    if (isIPv4Mapped && extAddrBytes[10] == 0xFF && extAddrBytes[11] == 0xFF) {
        // IPv4-mapped address
        std::array<uint8_t, 4> ipv4Bytes;
        memcpy(ipv4Bytes.data(), extAddrBytes + 12, 4);
        CNetAddr extAddr(ipv4Bytes);
        mapping_result.externalAddr = CService(extAddr, externalPort);
    } else {
        // IPv6 address
        std::array<uint8_t, 16> ipv6Bytes;
        memcpy(ipv6Bytes.data(), extAddrBytes, 16);
        CNetAddr extAddr(ipv6Bytes);
        mapping_result.externalAddr = CService(extAddr, externalPort);
    }

    return mapping_result;
}

// Build NAT-PMP request
size_t BuildNATPMPRequest(uint8_t* buf, uint16_t internalPort, uint16_t externalPort,
                          uint8_t protocol, uint32_t lifetime) {
    size_t pos = 0;

    buf[pos++] = NATPMP_VERSION;                       // Version
    buf[pos++] = (protocol == IPPROTO_TCP_NUM) ? 2 : 1; // Opcode (1=UDP, 2=TCP)
    WriteUint16BE(buf + pos, 0);                       // Reserved
    pos += 2;
    WriteUint16BE(buf + pos, internalPort);            // Internal port
    pos += 2;
    WriteUint16BE(buf + pos, externalPort);            // Suggested external port
    pos += 2;
    WriteUint32BE(buf + pos, lifetime);                // Requested lifetime
    pos += 4;

    return pos;  // 12 bytes total
}

// Parse NAT-PMP response
PCPMappingResponse ParseNATPMPResponse(const uint8_t* buf, size_t len, uint16_t /*internalPort*/,
                                       const CNetAddr& /*gateway*/) {
    if (len < 16) {
        return PCPMappingError(PCPResult::PROTOCOL_ERROR, "Response too short");
    }

    // Check version
    if (buf[0] != NATPMP_VERSION) {
        return PCPMappingError(PCPResult::UNSUPP_VERSION, buf[0], "Unsupported version");
    }

    // Check opcode (response has bit 7 set)
    uint8_t opcode = buf[1];
    if (opcode != 129 && opcode != 130) {  // 128+1 (UDP) or 128+2 (TCP)
        return PCPMappingError(PCPResult::PROTOCOL_ERROR, "Wrong opcode");
    }

    // Result code
    uint16_t resultCode = ReadUint16BE(buf + 2);
    if (resultCode != 0) {
        PCPResult result;
        switch (resultCode) {
            case 1: result = PCPResult::UNSUPP_VERSION; break;
            case 2: result = PCPResult::NOT_AUTHORIZED; break;
            case 3: result = PCPResult::NETWORK_ERROR; break;
            case 4: result = PCPResult::NO_RESOURCES; break;
            case 5: result = PCPResult::UNSUPP_PROTOCOL; break;
            default: result = PCPResult::PROTOCOL_ERROR; break;
        }
        return PCPMappingError(result, static_cast<uint8_t>(resultCode), "NAT-PMP error");
    }

    // Skip epoch time (4 bytes)
    uint16_t assignedInternalPort = ReadUint16BE(buf + 8);
    uint16_t externalPort = ReadUint16BE(buf + 10);
    uint32_t lifetime = ReadUint32BE(buf + 12);

    // NAT-PMP doesn't provide external address in response
    PCPMappingResult mapping_result;
    mapping_result.version = NATPMP_VERSION;
    mapping_result.nonce = {};  // NAT-PMP doesn't use nonces
    mapping_result.lifetime = lifetime;
    mapping_result.createdAt = std::chrono::steady_clock::now();
    mapping_result.expiresAt = mapping_result.createdAt + std::chrono::seconds(lifetime);

    // For NAT-PMP, we don't know the external address from this response
    // Use 0.0.0.0 as placeholder
    std::array<uint8_t, 4> zeroBytes = {0, 0, 0, 0};
    CNetAddr anyAddr(zeroBytes);
    mapping_result.internalAddr = CService(anyAddr, assignedInternalPort);
    mapping_result.externalAddr = CService(anyAddr, externalPort);

    return mapping_result;
}

} // anonymous namespace

// ============================================================================
// PCP Request Functions
// ============================================================================

PCPMappingResponse PCPRequestPortMap(
    const PCPNonce& nonce,
    const CNetAddr& gateway,
    const CNetAddr& bind,
    uint16_t port,
    PCPProtocol protocol,
    uint32_t lifetime,
    std::chrono::milliseconds timeout,
    int retries) {

    UDPSocket sock;
    int family = gateway.IsIPv4() ? AF_INET : AF_INET6;

    if (!sock.Create(family)) {
        return PCPMappingError(PCPResult::NETWORK_ERROR, "Failed to create socket");
    }

    if (!sock.SetTimeout(timeout)) {
        return PCPMappingError(PCPResult::NETWORK_ERROR, "Failed to set timeout");
    }

    // Build request
    uint8_t request[PCP_MAX_MESSAGE_SIZE];
    size_t reqLen = BuildPCPMapRequest(request, nonce, bind, port, port,
                                       static_cast<uint8_t>(protocol), lifetime);

    // Send with retries
    uint8_t response[PCP_MAX_MESSAGE_SIZE];

    for (int attempt = 0; attempt < retries; attempt++) {
        ssize_t sent = sock.SendTo(request, reqLen, gateway, PCP_PORT);
        if (sent < 0) {
            continue;
        }

        CNetAddr fromAddr;
        ssize_t recvLen = sock.RecvFrom(response, sizeof(response), &fromAddr);

        if (recvLen > 0) {
            // Got a response
            return ParsePCPMapResponse(response, static_cast<size_t>(recvLen), nonce, port, bind);
        }

        // Double timeout for next attempt (exponential backoff)
        timeout *= 2;
        sock.SetTimeout(timeout);
    }

    return PCPMappingError(PCPResult::TIMEOUT, "No response from gateway");
}

PCPMappingResponse NATPMPRequestPortMap(
    const CNetAddr& gateway,
    uint16_t port,
    PCPProtocol protocol,
    uint32_t lifetime,
    std::chrono::milliseconds timeout,
    int retries) {

    if (!gateway.IsIPv4()) {
        return PCPMappingError(PCPResult::PROTOCOL_ERROR, "NAT-PMP only supports IPv4");
    }

    UDPSocket sock;
    if (!sock.Create(AF_INET)) {
        return PCPMappingError(PCPResult::NETWORK_ERROR, "Failed to create socket");
    }

    if (!sock.SetTimeout(timeout)) {
        return PCPMappingError(PCPResult::NETWORK_ERROR, "Failed to set timeout");
    }

    // Build request
    uint8_t request[12];
    size_t reqLen = BuildNATPMPRequest(request, port, port,
                                       static_cast<uint8_t>(protocol), lifetime);

    // Send with retries
    uint8_t response[16];

    for (int attempt = 0; attempt < retries; attempt++) {
        ssize_t sent = sock.SendTo(request, reqLen, gateway, PCP_PORT);
        if (sent < 0) {
            continue;
        }

        CNetAddr fromAddr;
        ssize_t recvLen = sock.RecvFrom(response, sizeof(response), &fromAddr);

        if (recvLen > 0) {
            return ParseNATPMPResponse(response, static_cast<size_t>(recvLen), port, gateway);
        }

        // Double timeout for next attempt
        timeout *= 2;
        sock.SetTimeout(timeout);
    }

    return PCPMappingError(PCPResult::TIMEOUT, "No response from gateway");
}

PCPMappingResponse RequestPortMapping(
    uint16_t port,
    PCPProtocol protocol,
    const PCPConfig& config,
    std::optional<PCPNonce> nonce) {

    if (!config.enabled) {
        return PCPMappingError(PCPResult::NOT_AUTHORIZED, "PCP disabled");
    }

    // Generate nonce if not provided
    PCPNonce mappingNonce = nonce.value_or(GeneratePCPNonce());

    // Discover gateway
    auto discoveredGw = QueryDefaultGateway(Network::IPV4);
    if (!discoveredGw) {
        return PCPMappingError(PCPResult::GATEWAY_NOT_FOUND, "Could not discover gateway");
    }
    CNetAddr gateway = *discoveredGw;

    // Get local address
    auto localAddrs = GetLocalAddresses();
    if (localAddrs.empty()) {
        return PCPMappingError(PCPResult::NETWORK_ERROR, "No local addresses found");
    }

    // Use first IPv4 address
    CNetAddr localAddr;
    for (const auto& addr : localAddrs) {
        if (addr.IsIPv4()) {
            localAddr = addr;
            break;
        }
    }

    if (!localAddr.IsValid()) {
        localAddr = localAddrs[0];
    }

    // Try PCP first if preferred
    if (config.preferPCP) {
        auto result = PCPRequestPortMap(
            mappingNonce, gateway, localAddr, port, protocol,
            config.defaultLifetime,
            std::chrono::milliseconds(config.requestTimeout),
            config.maxRetries);

        if (auto* mapping = std::get_if<PCPMappingResult>(&result)) {
            return *mapping;
        }

        // Check if we should fall back to NAT-PMP
        if (auto* error = std::get_if<PCPMappingError>(&result)) {
            if (error->result == PCPResult::FALLBACK_TO_NATPMP ||
                error->result == PCPResult::UNSUPP_VERSION) {
                if (config.fallbackToNatPmp) {
                    // Fall through to NAT-PMP
                } else {
                    return *error;
                }
            } else {
                return *error;
            }
        }
    }

    // Try NAT-PMP
    if (config.fallbackToNatPmp || !config.preferPCP) {
        return NATPMPRequestPortMap(
            gateway, port, protocol, config.defaultLifetime,
            std::chrono::milliseconds(config.requestTimeout / 2),
            config.maxRetries);
    }

    return PCPMappingError(PCPResult::PROTOCOL_ERROR, "No mapping method available");
}

PCPResult DeletePortMapping(
    const PCPNonce& nonce,
    const CNetAddr& gateway,
    const CNetAddr& bind,
    uint16_t port,
    PCPProtocol protocol) {

    // Delete mapping by requesting with lifetime=0
    auto result = PCPRequestPortMap(nonce, gateway, bind, port, protocol, 0,
                                    std::chrono::milliseconds(2000), 3);

    if (std::holds_alternative<PCPMappingResult>(result)) {
        return PCPResult::SUCCESS;
    }

    return std::get<PCPMappingError>(result).result;
}

// ============================================================================
// PCP Client Implementation
// ============================================================================

PCPClient::PCPClient() = default;

PCPClient::~PCPClient() {
    Shutdown();
}

bool PCPClient::Initialize(const PCPConfig& config) {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (m_initialized) {
        return false;
    }

    m_config = config;

    if (!config.enabled) {
        return true;  // Disabled is valid state
    }

    // Discover gateway
    if (!DiscoverGateway()) {
        LogNet(logging::Level::WARNING, "PCP: Failed to discover gateway");
        return false;
    }

    // Get local addresses
    auto addrs = GetLocalAddresses();
    for (const auto& addr : addrs) {
        if (addr.IsIPv4()) {
            m_localAddr = addr;
            break;
        }
    }

    m_initialized = true;
    m_shutdown = false;

    // Start renewal thread
    m_renewalThread = std::thread(&PCPClient::RenewalThread, this);

    LogNet(logging::Level::INFO, "PCP: Initialized (gateway=" +
              (m_gateway ? m_gateway->ToString() : "none") +
              ", using_pcp=" + (m_usingPCP ? "true" : "false") + ")");

    return true;
}

void PCPClient::Shutdown() {
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (!m_initialized) {
            return;
        }
        m_shutdown = true;
    }

    // Wait for renewal thread
    if (m_renewalThread.joinable()) {
        m_renewalThread.join();
    }

    // Delete all mappings
    std::lock_guard<std::mutex> lock(m_mutex);
    for (const auto& entry : m_mappings) {
        if (m_gateway && m_localAddr) {
            (void)DeletePortMapping(entry.nonce, *m_gateway, *m_localAddr,
                                    entry.internalPort, entry.protocol);
        }
    }
    m_mappings.clear();

    m_initialized = false;
    LogNet(logging::Level::INFO, "PCP: Shutdown complete");
}

bool PCPClient::DiscoverGateway() {
    // Auto-discover
    auto gw = QueryDefaultGateway(Network::IPV4);
    if (gw) {
        m_gateway = *gw;
        return true;
    }

    return false;
}

PCPMappingResponse PCPClient::AddMapping(uint16_t internalPort, PCPProtocol protocol,
                                         uint16_t externalPort) {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_initialized || !m_config.enabled) {
        return PCPMappingError(PCPResult::NOT_AUTHORIZED, "Client not initialized");
    }

    if (!m_gateway || !m_localAddr) {
        return PCPMappingError(PCPResult::GATEWAY_NOT_FOUND, "No gateway/local address");
    }

    if (externalPort == 0) {
        externalPort = internalPort;
    }

    // Generate nonce for this mapping
    PCPNonce nonce = GeneratePCPNonce();

    // Try PCP
    PCPMappingResponse result;
    if (m_usingPCP) {
        result = PCPRequestPortMap(nonce, *m_gateway, *m_localAddr, internalPort,
                                   protocol, m_config.defaultLifetime,
                                   std::chrono::milliseconds(m_config.requestTimeout),
                                   m_config.maxRetries);

        if (auto* error = std::get_if<PCPMappingError>(&result)) {
            if (error->result == PCPResult::FALLBACK_TO_NATPMP ||
                error->result == PCPResult::UNSUPP_VERSION) {
                m_usingPCP = false;
            }
        }

        m_stats.pcpRequests++;
    }

    // Fall back to NAT-PMP if needed
    if (!m_usingPCP && m_config.fallbackToNatPmp) {
        result = NATPMPRequestPortMap(*m_gateway, internalPort, protocol,
                                      m_config.defaultLifetime,
                                      std::chrono::milliseconds(m_config.requestTimeout / 2),
                                      m_config.maxRetries);
        m_stats.natpmpRequests++;
    }

    // Handle result
    if (auto* mapping = std::get_if<PCPMappingResult>(&result)) {
        // Store mapping
        MappingEntry entry;
        entry.result = *mapping;
        entry.nonce = nonce;
        entry.internalPort = internalPort;
        entry.protocol = protocol;
        m_mappings.push_back(entry);

        // Update external address (CService inherits from CNetAddr)
        if (!m_externalAddr) {
            m_externalAddr = static_cast<const CNetAddr&>(mapping->externalAddr);
        }

        m_stats.mappingsCreated++;

        LogNet(logging::Level::INFO, "PCP: Created mapping " + mapping->ToString());
        return *mapping;
    }

    m_stats.mappingsFailed++;
    return result;
}

bool PCPClient::RemoveMapping(uint16_t internalPort, PCPProtocol protocol) {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_gateway || !m_localAddr) {
        return false;
    }

    auto it = std::find_if(m_mappings.begin(), m_mappings.end(),
        [internalPort, protocol](const MappingEntry& e) {
            return e.internalPort == internalPort && e.protocol == protocol;
        });

    if (it == m_mappings.end()) {
        return false;
    }

    PCPResult result = DeletePortMapping(it->nonce, *m_gateway, *m_localAddr,
                                         internalPort, protocol);

    m_mappings.erase(it);

    return result == PCPResult::SUCCESS;
}

std::vector<PCPMappingResult> PCPClient::GetMappings() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    std::vector<PCPMappingResult> result;
    result.reserve(m_mappings.size());
    for (const auto& entry : m_mappings) {
        result.push_back(entry.result);
    }
    return result;
}

std::optional<CNetAddr> PCPClient::GetExternalAddress() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_externalAddr;
}

std::optional<CNetAddr> PCPClient::GetGatewayAddress() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_gateway;
}

PCPClient::Stats PCPClient::GetStats() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    Stats stats = m_stats;
    stats.usingPCP = m_usingPCP;
    return stats;
}

void PCPClient::RenewalThread() {
    while (!m_shutdown) {
        // Check every 30 seconds
        for (int i = 0; i < 30 && !m_shutdown; i++) {
            std::this_thread::sleep_for(std::chrono::seconds(1));
        }

        if (m_shutdown) break;

        RenewMappings();
    }
}

void PCPClient::RenewMappings() {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_gateway || !m_localAddr) {
        return;
    }

    for (auto& entry : m_mappings) {
        if (entry.result.NeedsRenewal(m_config.renewalMargin)) {
            // Renew this mapping
            PCPMappingResponse result;

            if (m_usingPCP) {
                result = PCPRequestPortMap(entry.nonce, *m_gateway, *m_localAddr,
                                           entry.internalPort, entry.protocol,
                                           m_config.defaultLifetime,
                                           std::chrono::milliseconds(m_config.requestTimeout),
                                           m_config.maxRetries);
                m_stats.pcpRequests++;
            } else if (m_config.fallbackToNatPmp) {
                result = NATPMPRequestPortMap(*m_gateway, entry.internalPort,
                                              entry.protocol, m_config.defaultLifetime,
                                              std::chrono::milliseconds(m_config.requestTimeout / 2),
                                              m_config.maxRetries);
                m_stats.natpmpRequests++;
            }

            if (auto* mapping = std::get_if<PCPMappingResult>(&result)) {
                entry.result = *mapping;
                m_stats.mappingsRenewed++;
                LogNet(logging::Level::INFO, "PCP: Renewed mapping " + mapping->ToString());
            } else {
                m_stats.mappingsFailed++;
                LogNet(logging::Level::WARNING, "PCP: Failed to renew mapping for port " +
                       std::to_string(entry.internalPort));
            }
        }
    }
}

// ============================================================================
// Global PCP Client
// ============================================================================

namespace {
    std::unique_ptr<PCPClient> g_pcpClient;
    std::mutex g_pcpClientMutex;
}

PCPClient& GetPCPClient() {
    std::lock_guard<std::mutex> lock(g_pcpClientMutex);
    if (!g_pcpClient) {
        g_pcpClient = std::make_unique<PCPClient>();
    }
    return *g_pcpClient;
}

bool InitializePCP(const PCPConfig& config) {
    return GetPCPClient().Initialize(config);
}

void ShutdownPCP() {
    std::lock_guard<std::mutex> lock(g_pcpClientMutex);
    if (g_pcpClient) {
        g_pcpClient->Shutdown();
        g_pcpClient.reset();
    }
}

} // namespace net
