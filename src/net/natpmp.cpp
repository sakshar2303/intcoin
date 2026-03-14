// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <net/natpmp.h>

#include <algorithm>
#include <cstring>
#include <fstream>
#include <sstream>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "iphlpapi.lib")
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#include <net/if.h>
#include <ifaddrs.h>
#ifdef __linux__
#include <linux/rtnetlink.h>
#elif defined(__APPLE__)
#include <net/route.h>
#include <sys/sysctl.h>
#endif
#endif

namespace net {

// NAT-PMP protocol constants
static constexpr uint8_t NATPMP_VERSION = 0;
static constexpr uint8_t NATPMP_OP_EXTERNAL_ADDRESS = 0;
static constexpr uint8_t NATPMP_OP_MAP_UDP = 1;
static constexpr uint8_t NATPMP_OP_MAP_TCP = 2;
static constexpr uint16_t NATPMP_PORT = 5351;
static constexpr uint8_t NATPMP_RESPONSE_FLAG = 128;

// NAT-PMP result codes from gateway
static constexpr uint16_t NATPMP_SUCCESS = 0;
static constexpr uint16_t NATPMP_UNSUPPORTED_VERSION = 1;
static constexpr uint16_t NATPMP_NOT_AUTHORIZED = 2;
static constexpr uint16_t NATPMP_NETWORK_FAILURE = 3;
static constexpr uint16_t NATPMP_OUT_OF_RESOURCES = 4;
static constexpr uint16_t NATPMP_UNSUPPORTED_OPCODE = 5;

const char* NatPmpResultString(NatPmpResult result)
{
    switch (result) {
    case NatPmpResult::SUCCESS: return "Success";
    case NatPmpResult::NOT_INITIALIZED: return "Not initialized";
    case NatPmpResult::GATEWAY_NOT_FOUND: return "Gateway not found";
    case NatPmpResult::GATEWAY_UNREACHABLE: return "Gateway unreachable";
    case NatPmpResult::UNSUPPORTED: return "NAT-PMP not supported";
    case NatPmpResult::MAPPING_FAILED: return "Mapping failed";
    case NatPmpResult::NETWORK_ERROR: return "Network error";
    case NatPmpResult::TIMEOUT: return "Request timed out";
    case NatPmpResult::INVALID_RESPONSE: return "Invalid response";
    case NatPmpResult::REFUSED: return "Request refused";
    }
    return "Unknown error";
}

NatPmpClient::NatPmpClient(const NatPmpConfig& config)
    : config_(config)
{
}

NatPmpClient::~NatPmpClient()
{
    StopRenewalThread();
    RemoveAllMappings();

    if (socket_ >= 0) {
#ifdef _WIN32
        closesocket(socket_);
#else
        close(socket_);
#endif
        socket_ = -1;
    }
}

NatPmpResult NatPmpClient::Initialize()
{
    if (!config_.enabled) {
        return NatPmpResult::NOT_INITIALIZED;
    }

    // Discover gateway if not explicitly configured
    if (config_.gatewayAddress.empty()) {
        auto result = DiscoverGateway();
        if (result != NatPmpResult::SUCCESS) {
            return result;
        }
    } else {
        gatewayAddress_ = config_.gatewayAddress;
    }

    // Create UDP socket
#ifdef _WIN32
    socket_ = static_cast<int>(socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP));
#else
    socket_ = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
#endif
    if (socket_ < 0) {
        return NatPmpResult::NETWORK_ERROR;
    }

    // Set socket timeout
    struct timeval tv;
    tv.tv_sec = config_.requestTimeout / 1000;
    tv.tv_usec = (config_.requestTimeout % 1000) * 1000;
#ifdef _WIN32
    DWORD timeout = config_.requestTimeout;
    setsockopt(socket_, SOL_SOCKET, SO_RCVTIMEO, (const char*)&timeout, sizeof(timeout));
#else
    setsockopt(socket_, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
#endif

    // Test connection by getting external address
    std::string addr;
    auto result = GetExternalAddress(addr);
    if (result == NatPmpResult::SUCCESS) {
        externalAddress_ = addr;
        supported_ = true;
        initialized_ = true;
        return NatPmpResult::SUCCESS;
    }

    // Gateway exists but doesn't support NAT-PMP
    if (result == NatPmpResult::TIMEOUT || result == NatPmpResult::UNSUPPORTED) {
        supported_ = false;
        initialized_ = true;
        return NatPmpResult::UNSUPPORTED;
    }

    return result;
}

NatPmpResult NatPmpClient::DiscoverGateway()
{
    std::string gateway;
    if (!DiscoverDefaultGateway(gateway)) {
        return NatPmpResult::GATEWAY_NOT_FOUND;
    }
    gatewayAddress_ = gateway;
    return NatPmpResult::SUCCESS;
}

NatPmpResult NatPmpClient::GetExternalAddress(std::string& address)
{
    if (socket_ < 0 && initialized_) {
        return NatPmpResult::NOT_INITIALIZED;
    }

    // Build request: version (1 byte) + opcode (1 byte)
    std::vector<uint8_t> request(2);
    request[0] = NATPMP_VERSION;
    request[1] = NATPMP_OP_EXTERNAL_ADDRESS;

    std::vector<uint8_t> response;
    auto result = SendRequest(request, response);
    if (result != NatPmpResult::SUCCESS) {
        return result;
    }

    // Response: version (1) + opcode (1) + result (2) + epoch (4) + IP (4) = 12 bytes
    if (response.size() < 12) {
        return NatPmpResult::INVALID_RESPONSE;
    }

    uint16_t resultCode = (static_cast<uint16_t>(response[2]) << 8) | response[3];
    if (resultCode != NATPMP_SUCCESS) {
        return NatPmpResult::REFUSED;
    }

    // Extract external IP (bytes 8-11)
    char ipStr[INET_ADDRSTRLEN];
    struct in_addr ipAddr;
    memcpy(&ipAddr, &response[8], 4);
    inet_ntop(AF_INET, &ipAddr, ipStr, sizeof(ipStr));
    address = ipStr;

    return NatPmpResult::SUCCESS;
}

NatPmpResult NatPmpClient::AddMapping(
    uint16_t internalPort,
    uint16_t externalPort,
    Protocol protocol,
    PortMapping& mapping,
    uint32_t lifetime)
{
    if (!initialized_ || !supported_) {
        return NatPmpResult::NOT_INITIALIZED;
    }

    if (lifetime == 0) {
        lifetime = config_.defaultLifetime;
    }

    // Build mapping request: version (1) + opcode (1) + reserved (2) +
    // internal port (2) + external port (2) + lifetime (4) = 12 bytes
    std::vector<uint8_t> request(12);
    request[0] = NATPMP_VERSION;
    request[1] = (protocol == Protocol::TCP) ? NATPMP_OP_MAP_TCP : NATPMP_OP_MAP_UDP;
    request[2] = 0; // Reserved
    request[3] = 0;
    request[4] = (internalPort >> 8) & 0xFF;
    request[5] = internalPort & 0xFF;
    request[6] = (externalPort >> 8) & 0xFF;
    request[7] = externalPort & 0xFF;
    request[8] = (lifetime >> 24) & 0xFF;
    request[9] = (lifetime >> 16) & 0xFF;
    request[10] = (lifetime >> 8) & 0xFF;
    request[11] = lifetime & 0xFF;

    std::vector<uint8_t> response;
    auto result = SendRequest(request, response);
    if (result != NatPmpResult::SUCCESS) {
        return result;
    }

    result = ParseMappingResponse(response, mapping);
    if (result != NatPmpResult::SUCCESS) {
        return result;
    }

    // Store mapping
    mapping.internalPort = internalPort;
    mapping.protocol = protocol;
    mapping.createdAt = std::chrono::steady_clock::now();
    mapping.expiresAt = mapping.createdAt + std::chrono::seconds(mapping.lifetime);

    {
        std::lock_guard<std::mutex> lock(mappingsMutex_);

        // Remove existing mapping for same port/protocol
        mappings_.erase(
            std::remove_if(mappings_.begin(), mappings_.end(),
                [&](const PortMapping& m) {
                    return m.internalPort == internalPort && m.protocol == protocol;
                }),
            mappings_.end());

        mappings_.push_back(mapping);
    }

    NotifyCallback(mapping, NatPmpResult::SUCCESS);
    return NatPmpResult::SUCCESS;
}

NatPmpResult NatPmpClient::RemoveMapping(uint16_t internalPort, Protocol protocol)
{
    if (!initialized_) {
        return NatPmpResult::NOT_INITIALIZED;
    }

    // To delete a mapping, request with lifetime = 0
    std::vector<uint8_t> request(12);
    request[0] = NATPMP_VERSION;
    request[1] = (protocol == Protocol::TCP) ? NATPMP_OP_MAP_TCP : NATPMP_OP_MAP_UDP;
    request[2] = 0;
    request[3] = 0;
    request[4] = (internalPort >> 8) & 0xFF;
    request[5] = internalPort & 0xFF;
    request[6] = 0; // External port doesn't matter for deletion
    request[7] = 0;
    request[8] = 0; // Lifetime = 0 means delete
    request[9] = 0;
    request[10] = 0;
    request[11] = 0;

    std::vector<uint8_t> response;
    auto result = SendRequest(request, response);

    // Remove from our list regardless of result
    {
        std::lock_guard<std::mutex> lock(mappingsMutex_);
        mappings_.erase(
            std::remove_if(mappings_.begin(), mappings_.end(),
                [&](const PortMapping& m) {
                    return m.internalPort == internalPort && m.protocol == protocol;
                }),
            mappings_.end());
    }

    return result;
}

void NatPmpClient::RemoveAllMappings()
{
    std::vector<PortMapping> toRemove;
    {
        std::lock_guard<std::mutex> lock(mappingsMutex_);
        toRemove = mappings_;
    }

    for (const auto& mapping : toRemove) {
        RemoveMapping(mapping.internalPort, mapping.protocol);
    }
}

size_t NatPmpClient::RenewMappings()
{
    if (!initialized_ || !supported_) {
        return 0;
    }

    std::vector<PortMapping> toRenew;
    {
        std::lock_guard<std::mutex> lock(mappingsMutex_);
        for (const auto& mapping : mappings_) {
            if (mapping.NeedsRenewal(config_.renewalMargin)) {
                toRenew.push_back(mapping);
            }
        }
    }

    size_t renewed = 0;
    for (const auto& mapping : toRenew) {
        PortMapping newMapping;
        auto result = AddMapping(
            mapping.internalPort,
            mapping.externalPort,
            mapping.protocol,
            newMapping,
            config_.defaultLifetime);

        if (result == NatPmpResult::SUCCESS) {
            ++renewed;
        }
    }

    return renewed;
}

std::vector<PortMapping> NatPmpClient::GetMappings() const
{
    std::lock_guard<std::mutex> lock(mappingsMutex_);
    return mappings_;
}

void NatPmpClient::StartRenewalThread()
{
    if (renewalRunning_) {
        return;
    }

    renewalRunning_ = true;
    renewalThread_ = std::thread(&NatPmpClient::RenewalLoop, this);
}

void NatPmpClient::StopRenewalThread()
{
    if (!renewalRunning_) {
        return;
    }

    renewalRunning_ = false;
    if (renewalThread_.joinable()) {
        renewalThread_.join();
    }
}

void NatPmpClient::RenewalLoop()
{
    while (renewalRunning_) {
        // Sleep in small increments (30 seconds total) to allow quick shutdown
        for (int i = 0; i < 30 && renewalRunning_; ++i) {
            std::this_thread::sleep_for(std::chrono::seconds(1));
        }

        if (!renewalRunning_) {
            break;
        }

        RenewMappings();
    }
}

NatPmpResult NatPmpClient::SendRequest(const std::vector<uint8_t>& request, std::vector<uint8_t>& response)
{
    struct sockaddr_in gatewayAddr;
    memset(&gatewayAddr, 0, sizeof(gatewayAddr));
    gatewayAddr.sin_family = AF_INET;
    gatewayAddr.sin_port = htons(NATPMP_PORT);

    if (inet_pton(AF_INET, gatewayAddress_.c_str(), &gatewayAddr.sin_addr) != 1) {
        return NatPmpResult::GATEWAY_UNREACHABLE;
    }

    // Retry loop with exponential backoff
    uint32_t timeout = 250; // Start with 250ms
    for (uint32_t retry = 0; retry <= config_.maxRetries; ++retry) {
        // Send request
        ssize_t sent = sendto(socket_, reinterpret_cast<const char*>(request.data()),
                              request.size(), 0,
                              reinterpret_cast<struct sockaddr*>(&gatewayAddr),
                              sizeof(gatewayAddr));
        if (sent < 0) {
            return NatPmpResult::NETWORK_ERROR;
        }

        // Set timeout for this attempt
        struct timeval tv;
        tv.tv_sec = timeout / 1000;
        tv.tv_usec = (timeout % 1000) * 1000;
#ifdef _WIN32
        DWORD timeoutMs = timeout;
        setsockopt(socket_, SOL_SOCKET, SO_RCVTIMEO, (const char*)&timeoutMs, sizeof(timeoutMs));
#else
        setsockopt(socket_, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
#endif

        // Receive response
        uint8_t buffer[64];
        struct sockaddr_in fromAddr;
        socklen_t fromLen = sizeof(fromAddr);

        ssize_t received = recvfrom(socket_, reinterpret_cast<char*>(buffer), sizeof(buffer), 0,
                                     reinterpret_cast<struct sockaddr*>(&fromAddr), &fromLen);

        if (received > 0) {
            // Verify response is from gateway
            if (fromAddr.sin_addr.s_addr == gatewayAddr.sin_addr.s_addr) {
                response.assign(buffer, buffer + received);

                // Check response validity
                if (response.size() >= 2 && response[0] == NATPMP_VERSION &&
                    (response[1] & NATPMP_RESPONSE_FLAG)) {
                    return NatPmpResult::SUCCESS;
                }
                return NatPmpResult::INVALID_RESPONSE;
            }
        }

        // Double timeout for next attempt (exponential backoff)
        timeout *= 2;
        if (timeout > config_.requestTimeout) {
            break;
        }
    }

    return NatPmpResult::TIMEOUT;
}

NatPmpResult NatPmpClient::ParseMappingResponse(const std::vector<uint8_t>& response, PortMapping& mapping)
{
    // Response format: version (1) + opcode (1) + result (2) + epoch (4) +
    // internal port (2) + external port (2) + lifetime (4) = 16 bytes
    if (response.size() < 16) {
        return NatPmpResult::INVALID_RESPONSE;
    }

    uint16_t resultCode = (static_cast<uint16_t>(response[2]) << 8) | response[3];

    switch (resultCode) {
    case NATPMP_SUCCESS:
        break;
    case NATPMP_UNSUPPORTED_VERSION:
    case NATPMP_UNSUPPORTED_OPCODE:
        return NatPmpResult::UNSUPPORTED;
    case NATPMP_NOT_AUTHORIZED:
        return NatPmpResult::REFUSED;
    case NATPMP_NETWORK_FAILURE:
    case NATPMP_OUT_OF_RESOURCES:
        return NatPmpResult::MAPPING_FAILED;
    default:
        return NatPmpResult::INVALID_RESPONSE;
    }

    // Extract mapping info (skip epoch bytes 4-7)
    mapping.internalPort = (static_cast<uint16_t>(response[8]) << 8) | response[9];
    mapping.externalPort = (static_cast<uint16_t>(response[10]) << 8) | response[11];
    mapping.lifetime = (static_cast<uint32_t>(response[12]) << 24) |
                       (static_cast<uint32_t>(response[13]) << 16) |
                       (static_cast<uint32_t>(response[14]) << 8) |
                       response[15];

    return NatPmpResult::SUCCESS;
}

void NatPmpClient::NotifyCallback(const PortMapping& mapping, NatPmpResult result)
{
    if (callback_) {
        callback_(mapping, result);
    }
}

// Platform-specific gateway discovery
bool DiscoverDefaultGateway(std::string& gateway)
{
#ifdef _WIN32
    // Windows: Use GetBestRoute or IP Helper API
    DWORD destAddr = inet_addr("8.8.8.8");
    DWORD srcAddr;
    DWORD bestRoute;

    if (GetBestInterface(destAddr, &bestRoute) == NO_ERROR) {
        MIB_IPFORWARDROW row;
        if (GetBestRoute(destAddr, 0, &row) == NO_ERROR) {
            struct in_addr addr;
            addr.s_addr = row.dwForwardNextHop;
            char ipStr[INET_ADDRSTRLEN];
            inet_ntop(AF_INET, &addr, ipStr, sizeof(ipStr));
            gateway = ipStr;
            return true;
        }
    }
    return false;

#elif defined(__linux__)
    // Linux: Parse /proc/net/route
    std::ifstream routeFile("/proc/net/route");
    if (!routeFile.is_open()) {
        return false;
    }

    std::string line;
    std::getline(routeFile, line); // Skip header

    while (std::getline(routeFile, line)) {
        std::istringstream iss(line);
        std::string iface;
        uint32_t dest, gw;

        iss >> iface >> std::hex >> dest >> gw;

        // Default route has destination 0.0.0.0
        if (dest == 0 && gw != 0) {
            struct in_addr addr;
            addr.s_addr = gw;
            char ipStr[INET_ADDRSTRLEN];
            inet_ntop(AF_INET, &addr, ipStr, sizeof(ipStr));
            gateway = ipStr;
            return true;
        }
    }
    return false;

#elif defined(__APPLE__)
    // macOS: Use sysctl to get routing table
    int mib[] = {CTL_NET, PF_ROUTE, 0, AF_INET, NET_RT_FLAGS, RTF_GATEWAY};
    size_t len;

    if (sysctl(mib, 6, nullptr, &len, nullptr, 0) < 0) {
        return false;
    }

    std::vector<char> buf(len);
    if (sysctl(mib, 6, buf.data(), &len, nullptr, 0) < 0) {
        return false;
    }

    struct rt_msghdr* rtm;
    for (char* ptr = buf.data(); ptr < buf.data() + len; ptr += rtm->rtm_msglen) {
        rtm = reinterpret_cast<struct rt_msghdr*>(ptr);

        struct sockaddr* sa = reinterpret_cast<struct sockaddr*>(rtm + 1);

        // Check for default route (destination 0.0.0.0)
        if (sa->sa_family == AF_INET) {
            struct sockaddr_in* sin = reinterpret_cast<struct sockaddr_in*>(sa);
            if (sin->sin_addr.s_addr == 0) {
                // Next sockaddr is the gateway
                sa = reinterpret_cast<struct sockaddr*>(
                    reinterpret_cast<char*>(sa) + ((sa->sa_len + 3) & ~3));
                if (sa->sa_family == AF_INET) {
                    struct sockaddr_in* gwSin = reinterpret_cast<struct sockaddr_in*>(sa);
                    char ipStr[INET_ADDRSTRLEN];
                    inet_ntop(AF_INET, &gwSin->sin_addr, ipStr, sizeof(ipStr));
                    gateway = ipStr;
                    return true;
                }
            }
        }
    }
    return false;

#else
    // Unsupported platform
    return false;
#endif
}

std::string FormatMapping(const PortMapping& mapping)
{
    std::ostringstream oss;
    oss << (mapping.protocol == Protocol::TCP ? "TCP" : "UDP")
        << " " << mapping.internalPort
        << " -> " << mapping.externalPort
        << " (expires in " << mapping.lifetime << "s)";
    return oss.str();
}

} // namespace net
