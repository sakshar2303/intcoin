// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <net/netbase.h>
#include <crypto/interface/random.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <map>
#include <set>
#include <thread>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "Ws2_32.lib")
#else
#include <fcntl.h>
#include <netdb.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#endif

namespace net {

// ============================================================================
// Global Variables
// ============================================================================

int nConnectTimeout = DEFAULT_CONNECT_TIMEOUT;
bool fNameLookup = DEFAULT_NAME_LOOKUP;
ReachableNets g_reachable_nets;
std::atomic<bool> g_socks5_interrupt{false};

// Per-network proxy settings
static std::mutex g_proxy_mutex;
static std::map<Network, Proxy> g_proxyInfo;
static Proxy g_nameProxy;
static bool g_nameProxySet = false;

// DNS lookup function
DNSLookupFn g_dns_lookup = WrappedGetAddrInfo;

// Socket factory
std::function<std::unique_ptr<Socket>(int, int, int)> CreateSock = CreateSockOS;

// ============================================================================
// Bad Ports List
// ============================================================================

// Ports that are commonly used by other services and should be avoided
// for P2P connections to prevent issues.
static const std::set<uint16_t> BAD_PORTS = {
    1,      // tcpmux
    7,      // echo
    9,      // discard
    11,     // systat
    13,     // daytime
    15,     // netstat
    17,     // qotd
    19,     // chargen
    20,     // ftp-data
    21,     // ftp
    22,     // ssh
    23,     // telnet
    25,     // smtp
    37,     // time
    42,     // nameserver
    43,     // nicname
    53,     // domain
    69,     // tftp
    77,     // rje
    79,     // finger
    87,     // link
    95,     // supdup
    101,    // hostname
    102,    // iso-tsap
    103,    // gppitnp
    104,    // acr-nema
    109,    // pop2
    110,    // pop3
    111,    // sunrpc
    113,    // auth
    115,    // sftp
    117,    // uucp-path
    119,    // nntp
    123,    // ntp
    135,    // epmap
    137,    // netbios-ns
    139,    // netbios-ssn
    143,    // imap
    161,    // snmp
    179,    // bgp
    389,    // ldap
    427,    // svrloc
    465,    // submissions
    512,    // exec
    513,    // login
    514,    // shell
    515,    // printer
    526,    // tempo
    530,    // courier
    531,    // chat
    532,    // netnews
    540,    // uucp
    548,    // afp
    554,    // rtsp
    556,    // remotefs
    563,    // nntps
    587,    // submission
    601,    // syslog-conn
    636,    // ldaps
    989,    // ftps-data
    990,    // ftps
    993,    // imaps
    995,    // pop3s
    1719,   // h323gatestat
    1720,   // h323hostcall
    1723,   // pptp
    2049,   // nfs
    3659,   // apple-sasl
    4045,   // npp
    5060,   // sip
    5061,   // sips
    6000,   // x11
    6566,   // sane-port
    6665,   // ircu
    6666,   // ircu
    6667,   // ircu
    6668,   // ircu
    6669,   // ircu
    6697,   // ircs-u
    10080,  // amanda
};

bool IsBadPort(uint16_t port) {
    return BAD_PORTS.count(port) > 0;
}

// ============================================================================
// UNIX Socket Support
// ============================================================================

bool IsUnixSocketPath(const std::string& name) {
#ifdef _WIN32
    // Unix domain sockets are not supported on Windows
    (void)name;
    return false;
#else
    if (name.empty() || name.size() >= sizeof(sockaddr_un::sun_path)) {
        return false;
    }

    // Must be an absolute path
    if (name[0] != '/') {
        return false;
    }

    // Check if path exists and is a socket
    struct stat st;
    if (stat(name.c_str(), &st) == 0) {
        return S_ISSOCK(st.st_mode);
    }

    // Path doesn't exist yet - that's OK for binding
    return true;
#endif
}

// ============================================================================
// DNS Lookup Implementation
// ============================================================================

std::vector<CNetAddr> WrappedGetAddrInfo(const std::string& name, bool allow_lookup) {
    std::vector<CNetAddr> addresses;

    struct addrinfo hints = {};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    if (!allow_lookup) {
        hints.ai_flags = AI_NUMERICHOST;
    }

    struct addrinfo* result = nullptr;
    int error = getaddrinfo(name.c_str(), nullptr, &hints, &result);

    if (error != 0) {
        return addresses;
    }

    for (struct addrinfo* ai = result; ai != nullptr; ai = ai->ai_next) {
        CNetAddr addr;
        if (ai->ai_family == AF_INET) {
            struct sockaddr_in* sin = reinterpret_cast<struct sockaddr_in*>(ai->ai_addr);
            std::array<uint8_t, 4> ipv4;
            std::memcpy(ipv4.data(), &sin->sin_addr, 4);
            addr.SetIPv4(ipv4);
            addresses.push_back(addr);
        } else if (ai->ai_family == AF_INET6) {
            struct sockaddr_in6* sin6 = reinterpret_cast<struct sockaddr_in6*>(ai->ai_addr);
            std::array<uint8_t, 16> ipv6;
            std::memcpy(ipv6.data(), &sin6->sin6_addr, 16);
            addr.SetIPv6(ipv6);
            addr.SetScopeId(sin6->sin6_scope_id);
            addresses.push_back(addr);
        }
    }

    freeaddrinfo(result);
    return addresses;
}

std::vector<CNetAddr> LookupHost(const std::string& name,
                                  unsigned int nMaxSolutions,
                                  bool fAllowLookup,
                                  DNSLookupFn dns_lookup_function) {
    std::string hostname = name;

    // Strip brackets from IPv6 addresses
    if (!hostname.empty() && hostname[0] == '[' && hostname.back() == ']') {
        hostname = hostname.substr(1, hostname.size() - 2);
    }

    std::vector<CNetAddr> addresses = dns_lookup_function(hostname, fAllowLookup);

    if (nMaxSolutions > 0 && addresses.size() > nMaxSolutions) {
        addresses.resize(nMaxSolutions);
    }

    return addresses;
}

std::optional<CNetAddr> LookupHost(const std::string& name,
                                    bool fAllowLookup,
                                    DNSLookupFn dns_lookup_function) {
    auto addresses = LookupHost(name, 1, fAllowLookup, dns_lookup_function);
    if (addresses.empty()) {
        return std::nullopt;
    }
    return addresses[0];
}

std::vector<CService> Lookup(const std::string& name,
                              uint16_t portDefault,
                              bool fAllowLookup,
                              unsigned int nMaxSolutions,
                              DNSLookupFn dns_lookup_function) {
    std::string hostname;
    uint16_t port = portDefault;
    SplitHostPort(name, port, hostname);

    std::vector<CNetAddr> addresses = LookupHost(hostname, nMaxSolutions, fAllowLookup, dns_lookup_function);

    std::vector<CService> services;
    services.reserve(addresses.size());
    for (const auto& addr : addresses) {
        services.emplace_back(addr, port);
    }

    return services;
}

std::optional<CService> Lookup(const std::string& name,
                                uint16_t portDefault,
                                bool fAllowLookup,
                                DNSLookupFn dns_lookup_function) {
    auto services = Lookup(name, portDefault, fAllowLookup, 1, dns_lookup_function);
    if (services.empty()) {
        return std::nullopt;
    }
    return services[0];
}

CService LookupNumeric(const std::string& name,
                       uint16_t portDefault,
                       DNSLookupFn dns_lookup_function) {
    auto result = Lookup(name, portDefault, false, dns_lookup_function);
    if (result) {
        return *result;
    }
    return CService();
}

CSubNet LookupSubNet(const std::string& subnet_str) {
    CSubNet subnet;
    subnet.SetFromString(subnet_str);
    return subnet;
}

// ============================================================================
// Proxy Management
// ============================================================================

bool SetProxy(Network net, const Proxy& addrProxy) {
    if (!addrProxy.IsValid()) {
        return false;
    }

    std::lock_guard<std::mutex> lock(g_proxy_mutex);
    g_proxyInfo[net] = addrProxy;
    return true;
}

bool GetProxy(Network net, Proxy& proxyInfoOut) {
    std::lock_guard<std::mutex> lock(g_proxy_mutex);
    auto it = g_proxyInfo.find(net);
    if (it == g_proxyInfo.end()) {
        return false;
    }
    proxyInfoOut = it->second;
    return true;
}

bool IsProxy(const CNetAddr& addr) {
    std::lock_guard<std::mutex> lock(g_proxy_mutex);
    for (const auto& [net, proxy] : g_proxyInfo) {
        if (!proxy.m_is_unix_socket && proxy.proxy == CService(addr, 0)) {
            return true;
        }
    }
    return false;
}

bool SetNameProxy(const Proxy& addrProxy) {
    if (!addrProxy.IsValid()) {
        return false;
    }

    std::lock_guard<std::mutex> lock(g_proxy_mutex);
    g_nameProxy = addrProxy;
    g_nameProxySet = true;
    return true;
}

bool HaveNameProxy() {
    std::lock_guard<std::mutex> lock(g_proxy_mutex);
    return g_nameProxySet;
}

bool GetNameProxy(Proxy& nameProxyOut) {
    std::lock_guard<std::mutex> lock(g_proxy_mutex);
    if (!g_nameProxySet) {
        return false;
    }
    nameProxyOut = g_nameProxy;
    return true;
}

// ============================================================================
// SOCKS5 Implementation
// ============================================================================

// SOCKS5 constants (RFC 1928)
enum SOCKS5 {
    VERSION = 0x05,
    AUTH_NONE = 0x00,
    AUTH_USERPASS = 0x02,
    AUTH_NO_ACCEPTABLE = 0xFF,
    CMD_CONNECT = 0x01,
    ATYP_IPV4 = 0x01,
    ATYP_DOMAINNAME = 0x03,
    ATYP_IPV6 = 0x04,
    REP_SUCCESS = 0x00,
};

// SOCKS5 username/password authentication (RFC 1929)
enum SOCKS5_AUTH {
    USERPASS_VERSION = 0x01,
    USERPASS_SUCCESS = 0x00,
};

static bool Socks5Recv(Socket& sock, std::vector<uint8_t>& data, size_t len) {
    data.resize(len);
    size_t received = 0;

    auto deadline = std::chrono::steady_clock::now() + SOCKS5_RECV_TIMEOUT;

    while (received < len) {
        if (g_socks5_interrupt.load()) {
            return false;
        }

        if (std::chrono::steady_clock::now() > deadline) {
            return false;
        }

        size_t bytesRead = 0;
        SocketError err = sock.Receive(data.data() + received, len - received, bytesRead);
        if (err == SocketError::SUCCESS) {
            if (bytesRead == 0) return false;  // Connection closed
            received += bytesRead;
        } else if (err == SocketError::WOULD_BLOCK) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            continue;
        } else {
            return false;
        }
    }

    return true;
}

static bool Socks5Send(Socket& sock, const std::vector<uint8_t>& data) {
    size_t sent = 0;
    auto deadline = std::chrono::steady_clock::now() + SOCKS5_RECV_TIMEOUT;

    while (sent < data.size()) {
        if (g_socks5_interrupt.load()) {
            return false;
        }

        if (std::chrono::steady_clock::now() > deadline) {
            return false;
        }

        size_t bytesSent = 0;
        SocketError err = sock.Send(data.data() + sent, data.size() - sent, bytesSent);
        if (err == SocketError::SUCCESS) {
            sent += bytesSent;
        } else if (err == SocketError::WOULD_BLOCK) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            continue;
        } else {
            return false;
        }
    }

    return true;
}

bool Socks5(const std::string& strDest, uint16_t port, const ProxyCredentials* auth, Socket& sock) {
    // Step 1: Send greeting with supported auth methods
    std::vector<uint8_t> greeting;
    greeting.push_back(SOCKS5::VERSION);

    if (auth) {
        greeting.push_back(2);  // Number of methods
        greeting.push_back(SOCKS5::AUTH_NONE);
        greeting.push_back(SOCKS5::AUTH_USERPASS);
    } else {
        greeting.push_back(1);  // Number of methods
        greeting.push_back(SOCKS5::AUTH_NONE);
    }

    if (!Socks5Send(sock, greeting)) {
        return false;
    }

    // Step 2: Receive server's auth method choice
    std::vector<uint8_t> response;
    if (!Socks5Recv(sock, response, 2)) {
        return false;
    }

    if (response[0] != SOCKS5::VERSION) {
        return false;  // Wrong SOCKS version
    }

    uint8_t chosenAuth = response[1];

    // Step 3: Handle authentication
    if (chosenAuth == SOCKS5::AUTH_USERPASS) {
        if (!auth) {
            return false;  // Server requires auth but we have no credentials
        }

        // Send username/password (RFC 1929 - max 255 bytes each)
        if (auth->username.size() > 255 || auth->password.size() > 255) {
            return false;
        }
        std::vector<uint8_t> authRequest;
        authRequest.push_back(SOCKS5_AUTH::USERPASS_VERSION);
        authRequest.push_back(static_cast<uint8_t>(auth->username.size()));
        authRequest.insert(authRequest.end(), auth->username.begin(), auth->username.end());
        authRequest.push_back(static_cast<uint8_t>(auth->password.size()));
        authRequest.insert(authRequest.end(), auth->password.begin(), auth->password.end());

        if (!Socks5Send(sock, authRequest)) {
            return false;
        }

        // Receive auth response
        if (!Socks5Recv(sock, response, 2)) {
            return false;
        }

        if (response[0] != SOCKS5_AUTH::USERPASS_VERSION || response[1] != SOCKS5_AUTH::USERPASS_SUCCESS) {
            return false;  // Authentication failed
        }
    } else if (chosenAuth == SOCKS5::AUTH_NO_ACCEPTABLE) {
        return false;  // No acceptable auth method
    } else if (chosenAuth != SOCKS5::AUTH_NONE) {
        return false;  // Unknown auth method
    }

    // Step 4: Send connect request
    std::vector<uint8_t> connectRequest;
    connectRequest.push_back(SOCKS5::VERSION);
    connectRequest.push_back(SOCKS5::CMD_CONNECT);
    connectRequest.push_back(0x00);  // Reserved

    // Use domain name type (proxy will resolve, max 255 bytes per SOCKS5 spec)
    if (strDest.size() > 255) {
        return false;
    }
    connectRequest.push_back(SOCKS5::ATYP_DOMAINNAME);
    connectRequest.push_back(static_cast<uint8_t>(strDest.size()));
    connectRequest.insert(connectRequest.end(), strDest.begin(), strDest.end());

    // Port in network byte order
    connectRequest.push_back(static_cast<uint8_t>(port >> 8));
    connectRequest.push_back(static_cast<uint8_t>(port & 0xFF));

    if (!Socks5Send(sock, connectRequest)) {
        return false;
    }

    // Step 5: Receive connect response
    if (!Socks5Recv(sock, response, 4)) {
        return false;
    }

    if (response[0] != SOCKS5::VERSION) {
        return false;
    }

    if (response[1] != SOCKS5::REP_SUCCESS) {
        return false;  // Connection failed (response[1] contains error code)
    }

    // Skip bound address
    uint8_t addrType = response[3];
    size_t addrLen = 0;

    switch (addrType) {
        case SOCKS5::ATYP_IPV4:
            addrLen = 4;
            break;
        case SOCKS5::ATYP_IPV6:
            addrLen = 16;
            break;
        case SOCKS5::ATYP_DOMAINNAME:
            // Read domain length
            if (!Socks5Recv(sock, response, 1)) {
                return false;
            }
            addrLen = response[0];
            break;
        default:
            return false;
    }

    // Read address and port
    if (!Socks5Recv(sock, response, addrLen + 2)) {
        return false;
    }

    return true;
}

// ============================================================================
// Connection Functions
// ============================================================================

std::unique_ptr<Socket> Proxy::Connect() const {
#ifndef _WIN32
    if (m_is_unix_socket) {
        SocketHandle fd = socket(AF_UNIX, SOCK_STREAM, 0);
        if (fd < 0) {
            return nullptr;
        }

        struct sockaddr_un addr = {};
        addr.sun_family = AF_UNIX;
        std::strncpy(addr.sun_path, m_unix_socket_path.c_str(), sizeof(addr.sun_path) - 1);

        if (connect(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) < 0) {
            close(fd);
            return nullptr;
        }

        // UNIX sockets don't have a remote CService, use empty
        CService emptyRemote;
        return std::make_unique<Socket>(fd, emptyRemote);
    }
#else
    // Windows doesn't support UNIX sockets in the same way
    if (m_is_unix_socket) {
        return nullptr;
    }
#endif

    // TCP proxy
    return ConnectDirectly(proxy, false);
}

std::unique_ptr<Socket> CreateSockOS(int domain, int type, int protocol) {
    SocketHandle fd = socket(domain, type, protocol);
    if (fd == INVALID_SOCKET_HANDLE) {
        return nullptr;
    }
    // Created but not connected - use empty CService
    CService emptyRemote;
    return std::make_unique<Socket>(fd, emptyRemote);
}

std::unique_ptr<Socket> ConnectDirectly(const CService& dest, bool manual_connection) {
    if (!dest.IsValid()) {
        return nullptr;
    }

    // Check if network is reachable
    if (!g_reachable_nets.Contains(dest.GetNetwork())) {
        return nullptr;
    }

    // Check for bad ports (unless manual connection)
    if (!manual_connection && IsBadPort(dest.GetPort())) {
        return nullptr;
    }

    // Create socket
    int domain = dest.IsIPv4() ? AF_INET : AF_INET6;
    SocketHandle fd = socket(domain, SOCK_STREAM, IPPROTO_TCP);
    if (fd == INVALID_SOCKET_HANDLE) {
        return nullptr;
    }

    // Set non-blocking for timeout support
#ifdef _WIN32
    u_long mode = 1;
    ioctlsocket(fd, FIONBIO, &mode);
#else
    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
#endif

    // Connect
    struct sockaddr_storage ss;
    socklen_t sslen = sizeof(ss);
    dest.GetSockAddr(reinterpret_cast<struct sockaddr*>(&ss), &sslen);

    int result = connect(fd, reinterpret_cast<struct sockaddr*>(&ss), sslen);

#ifdef _WIN32
    if (result == SOCKET_ERROR && WSAGetLastError() != WSAEWOULDBLOCK) {
        closesocket(fd);
        return nullptr;
    }
#else
    if (result < 0 && errno != EINPROGRESS) {
        close(fd);
        return nullptr;
    }
#endif

    // Wait for connection with timeout
    fd_set fdset;
    FD_ZERO(&fdset);
    FD_SET(fd, &fdset);

    struct timeval tv;
    tv.tv_sec = nConnectTimeout / 1000;
    tv.tv_usec = (nConnectTimeout % 1000) * 1000;

    result = select(static_cast<int>(fd + 1), nullptr, &fdset, nullptr, &tv);

    if (result <= 0) {
#ifdef _WIN32
        closesocket(fd);
#else
        close(fd);
#endif
        return nullptr;  // Timeout or error
    }

    // Check for connection errors
    int error = 0;
    socklen_t errlen = sizeof(error);
    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &errlen) < 0 || error != 0) {
#ifdef _WIN32
        closesocket(fd);
#else
        close(fd);
#endif
        return nullptr;
    }

    // Restore blocking mode
#ifdef _WIN32
    mode = 0;
    ioctlsocket(fd, FIONBIO, &mode);
#else
    fcntl(fd, F_SETFL, flags);
#endif

    return std::make_unique<Socket>(fd, dest);
}

std::unique_ptr<Socket> ConnectThroughProxy(const Proxy& proxy,
                                             const std::string& dest,
                                             uint16_t port,
                                             bool& proxy_connection_failed) {
    proxy_connection_failed = false;

    // Connect to proxy
    auto sock = proxy.Connect();
    if (!sock) {
        proxy_connection_failed = true;
        return nullptr;
    }

    // Generate credentials for Tor stream isolation if needed
    ProxyCredentials creds;
    const ProxyCredentials* auth = nullptr;

    if (proxy.m_tor_stream_isolation) {
        creds.username = std::to_string(crypto::GetRandomUInt64());
        creds.password = std::to_string(crypto::GetRandomUInt64());
        auth = &creds;
    }

    // Perform SOCKS5 handshake
    if (!Socks5(dest, port, auth, *sock)) {
        return nullptr;
    }

    return sock;
}

// ============================================================================
// Utility Functions
// ============================================================================

void SplitHostPort(const std::string& hostPort, uint16_t& port, std::string& host) {
    // Check for [IPv6]:port format
    if (!hostPort.empty() && hostPort[0] == '[') {
        size_t bracket = hostPort.find(']');
        if (bracket != std::string::npos) {
            host = hostPort.substr(1, bracket - 1);
            if (bracket + 1 < hostPort.size() && hostPort[bracket + 1] == ':') {
                try {
                    port = static_cast<uint16_t>(std::stoi(hostPort.substr(bracket + 2)));
                } catch (...) {
                    // Keep default port
                }
            }
            return;
        }
    }

    // Check for host:port format (single colon)
    size_t colon = hostPort.rfind(':');
    if (colon != std::string::npos && hostPort.find(':') == colon) {
        // Single colon - this is host:port, not IPv6
        host = hostPort.substr(0, colon);
        try {
            port = static_cast<uint16_t>(std::stoi(hostPort.substr(colon + 1)));
        } catch (...) {
            // Keep default port
        }
        return;
    }

    // No port specified
    host = hostPort;
}

bool ContainsNoNUL(const std::string& str) {
    return str.find('\0') == std::string::npos;
}

std::string ToLower(const std::string& str) {
    std::string result = str;
    std::transform(result.begin(), result.end(), result.begin(),
                   [](unsigned char c) { return std::tolower(c); });
    return result;
}

CService MaybeFlipIPv6toCJDNS(const CService& service) {
    if (service.IsIPv6() && service.HasCJDNSPrefix() && g_reachable_nets.Contains(Network::CJDNS)) {
        CService cjdns = service;
        // The address is already stored correctly, just need to mark it as CJDNS
        // This is handled internally by the CNetAddr class
        return cjdns;
    }
    return service;
}

CService GetBindAddress(Socket& sock) {
    struct sockaddr_storage ss;
    socklen_t sslen = sizeof(ss);

    if (getsockname(sock.GetHandle(), reinterpret_cast<struct sockaddr*>(&ss), &sslen) < 0) {
        return CService();
    }

    CService addr;
    addr.SetSockAddr(reinterpret_cast<struct sockaddr*>(&ss), sslen);
    return addr;
}

Network ParseNetworkString(const std::string& net) {
    std::string lower = ToLower(net);

    if (lower == "ipv4") return Network::IPV4;
    if (lower == "ipv6") return Network::IPV6;
    if (lower == "onion" || lower == "tor") return Network::ONION;
    if (lower == "i2p") return Network::I2P;
    if (lower == "cjdns") return Network::CJDNS;

    return Network::UNROUTABLE;
}

std::string GetNetworkName(Network net) {
    switch (net) {
        case Network::IPV4: return "ipv4";
        case Network::IPV6: return "ipv6";
        case Network::ONION: return "onion";
        case Network::I2P: return "i2p";
        case Network::CJDNS: return "cjdns";
        case Network::INTERNAL: return "internal";
        default: return "unroutable";
    }
}

std::vector<std::string> GetNetworkNames(bool append_unroutable) {
    std::vector<std::string> names = {"ipv4", "ipv6", "onion", "i2p", "cjdns"};
    if (append_unroutable) {
        names.push_back("unroutable");
    }
    return names;
}

} // namespace net
