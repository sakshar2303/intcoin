// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_NET_NETBASE_H
#define INTCOIN_NET_NETBASE_H

#include <net/netaddress.h>
#include <net/socket.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <type_traits>
#include <unordered_set>
#include <vector>

namespace net {

// ============================================================================
// Constants
// ============================================================================

//! Default connect timeout in milliseconds
static constexpr int DEFAULT_CONNECT_TIMEOUT = 5000;

//! Default: allow DNS lookups for hostnames
static constexpr bool DEFAULT_NAME_LOOKUP = true;

//! Prefix for UNIX domain socket addresses
const std::string ADDR_PREFIX_UNIX = "unix:";

//! SOCKS5 receive timeout for slow proxies (e.g., Tor)
static constexpr std::chrono::milliseconds SOCKS5_RECV_TIMEOUT{20000};

//! Maximum time to wait for socket I/O in blocking operations
static constexpr int MAX_WAIT_FOR_IO = 1000;

// ============================================================================
// Global Settings
// ============================================================================

//! Connect timeout (milliseconds)
extern int nConnectTimeout;

//! Allow DNS hostname lookups
extern bool fNameLookup;

// ============================================================================
// ConnectionDirection
// ============================================================================

/**
 * Connection direction flags.
 */
enum class ConnectionDirection {
    None = 0,
    In = (1U << 0),
    Out = (1U << 1),
    Both = (In | Out),
};

inline ConnectionDirection& operator|=(ConnectionDirection& a, ConnectionDirection b) {
    using underlying = std::underlying_type_t<ConnectionDirection>;
    a = ConnectionDirection(underlying(a) | underlying(b));
    return a;
}

inline bool operator&(ConnectionDirection a, ConnectionDirection b) {
    using underlying = std::underlying_type_t<ConnectionDirection>;
    return (underlying(a) & underlying(b)) != 0;
}

// ============================================================================
// UNIX Socket Support
// ============================================================================

/**
 * Check if a string is a valid UNIX domain socket path.
 *
 * @param name The string provided by the user representing a local path
 * @returns Whether the string has proper format, length, and points to an existing file path
 */
bool IsUnixSocketPath(const std::string& name);

// ============================================================================
// Proxy Classes
// ============================================================================

/**
 * Credentials for proxy authentication.
 */
struct ProxyCredentials {
    std::string username;
    std::string password;
};

/**
 * Proxy configuration.
 *
 * Supports both TCP (IP:port) and UNIX socket proxies.
 * Optional Tor stream isolation generates unique credentials per connection.
 */
class Proxy {
public:
    Proxy() : m_is_unix_socket(false), m_tor_stream_isolation(false) {}

    explicit Proxy(const CService& proxy_addr, bool tor_stream_isolation = false)
        : proxy(proxy_addr), m_is_unix_socket(false), m_tor_stream_isolation(tor_stream_isolation) {}

    explicit Proxy(std::string path, bool tor_stream_isolation = false)
        : m_unix_socket_path(std::move(path)), m_is_unix_socket(true), m_tor_stream_isolation(tor_stream_isolation) {}

    //! TCP proxy address
    CService proxy;

    //! UNIX socket path (if m_is_unix_socket is true)
    std::string m_unix_socket_path;

    //! Whether this proxy is a UNIX socket
    bool m_is_unix_socket;

    //! Whether to use random credentials for Tor stream isolation
    bool m_tor_stream_isolation;

    /**
     * Check if proxy configuration is valid.
     */
    [[nodiscard]] bool IsValid() const {
        if (m_is_unix_socket) return IsUnixSocketPath(m_unix_socket_path);
        return proxy.IsValid();
    }

    /**
     * Get socket address family.
     */
    [[nodiscard]] sa_family_t GetFamily() const {
        if (m_is_unix_socket) return AF_UNIX;
        return proxy.GetSAFamily();
    }

    /**
     * Get string representation.
     */
    [[nodiscard]] std::string ToString() const {
        if (m_is_unix_socket) return m_unix_socket_path;
        return proxy.ToString();
    }

    /**
     * Connect to the proxy server.
     * @return Connected socket, or nullptr on failure
     */
    std::unique_ptr<Socket> Connect() const;
};

// ============================================================================
// Reachable Networks
// ============================================================================

/**
 * Thread-safe set of reachable networks.
 *
 * Everything is reachable by default. Networks can be disabled via
 * configuration options like -onlynet.
 */
class ReachableNets {
public:
    ReachableNets() : m_reachable(DefaultNets()) {}

    /**
     * Add a network to the reachable set.
     */
    void Add(Network net) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_reachable.insert(net);
    }

    /**
     * Remove a network from the reachable set.
     */
    void Remove(Network net) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_reachable.erase(net);
    }

    /**
     * Remove all networks from the reachable set.
     */
    void RemoveAll() {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_reachable.clear();
    }

    /**
     * Reset to default (all networks reachable).
     */
    void Reset() {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_reachable = DefaultNets();
    }

    /**
     * Check if a network type is reachable.
     */
    [[nodiscard]] bool Contains(Network net) const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_reachable.count(net) > 0;
    }

    /**
     * Check if an address's network is reachable.
     */
    [[nodiscard]] bool Contains(const CNetAddr& addr) const {
        return Contains(addr.GetNetwork());
    }

    /**
     * Get copy of all reachable networks.
     */
    [[nodiscard]] std::unordered_set<Network> All() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_reachable;
    }

private:
    static std::unordered_set<Network> DefaultNets() {
        return {
            Network::UNROUTABLE,
            Network::IPV4,
            Network::IPV6,
            Network::ONION,
            Network::I2P,
            Network::CJDNS,
            Network::INTERNAL
        };
    }

    mutable std::mutex m_mutex;
    std::unordered_set<Network> m_reachable;
};

//! Global reachable networks
extern ReachableNets g_reachable_nets;

// ============================================================================
// DNS Lookup Functions
// ============================================================================

/**
 * DNS lookup function type.
 */
using DNSLookupFn = std::function<std::vector<CNetAddr>(const std::string&, bool)>;

/**
 * Default DNS lookup function using getaddrinfo.
 */
extern DNSLookupFn g_dns_lookup;

/**
 * Wrapper for getaddrinfo(3). Do not use directly: call Lookup/LookupHost/LookupNumeric/LookupSubNet.
 */
std::vector<CNetAddr> WrappedGetAddrInfo(const std::string& name, bool allow_lookup);

/**
 * Resolve a host string to its corresponding network addresses.
 *
 * @param name    The string representing a host. Could be a name or a numerical
 *                IP address (IPv6 addresses in their bracketed form are allowed).
 * @param nMaxSolutions Maximum number of addresses to return (0 = all)
 * @param fAllowLookup  Whether DNS lookups are permitted
 * @param dns_lookup_function Optional custom DNS resolver
 *
 * @returns The resulting network addresses
 */
std::vector<CNetAddr> LookupHost(const std::string& name,
                                  unsigned int nMaxSolutions,
                                  bool fAllowLookup,
                                  DNSLookupFn dns_lookup_function = g_dns_lookup);

/**
 * Resolve a host string to its first corresponding network address.
 *
 * @returns The resulting network address or std::nullopt if resolution failed
 */
std::optional<CNetAddr> LookupHost(const std::string& name,
                                    bool fAllowLookup,
                                    DNSLookupFn dns_lookup_function = g_dns_lookup);

/**
 * Resolve a service string to its corresponding services.
 *
 * @param name    The string representing a service. Could be a name or a
 *                numerical IP address (IPv6 addresses should be in their
 *                disambiguated bracketed form), optionally followed by a port.
 *                (e.g., example.com:2210 or [2001:db8::1]:2210)
 * @param portDefault The default port if not specified in the string
 * @param fAllowLookup Whether DNS lookups are permitted
 * @param nMaxSolutions Maximum number of results (0 = all)
 * @param dns_lookup_function Optional custom DNS resolver
 *
 * @returns The resulting services
 */
std::vector<CService> Lookup(const std::string& name,
                              uint16_t portDefault,
                              bool fAllowLookup,
                              unsigned int nMaxSolutions,
                              DNSLookupFn dns_lookup_function = g_dns_lookup);

/**
 * Resolve a service string to its first corresponding service.
 */
std::optional<CService> Lookup(const std::string& name,
                                uint16_t portDefault,
                                bool fAllowLookup,
                                DNSLookupFn dns_lookup_function = g_dns_lookup);

/**
 * Resolve a service string with a numeric IP to its first corresponding service.
 *
 * @returns The resulting CService if successful, [::]:0 otherwise
 */
CService LookupNumeric(const std::string& name,
                       uint16_t portDefault = 0,
                       DNSLookupFn dns_lookup_function = g_dns_lookup);

/**
 * Parse and resolve a specified subnet string.
 *
 * @param subnet_str A string representation of a subnet:
 *                   `network address [ "/" ( CIDR-style suffix | netmask ) ]`
 *                   e.g., "2001:db8::/32", "192.0.2.0/255.255.255.0", or "8.8.8.8"
 * @returns A CSubNet object (may or may not be valid)
 */
CSubNet LookupSubNet(const std::string& subnet_str);

// ============================================================================
// Proxy Management
// ============================================================================

/**
 * Set proxy for a specific network type.
 *
 * @param net Network type (IPV4, IPV6, ONION, etc.)
 * @param addrProxy Proxy configuration
 * @return true on success
 */
bool SetProxy(Network net, const Proxy& addrProxy);

/**
 * Get proxy for a specific network type.
 *
 * @param net Network type
 * @param proxyInfoOut Output: proxy configuration
 * @return true if proxy is configured for this network
 */
bool GetProxy(Network net, Proxy& proxyInfoOut);

/**
 * Check if an address is a configured proxy.
 */
bool IsProxy(const CNetAddr& addr);

/**
 * Set the name proxy (used for hostname resolution).
 *
 * After setting this proxy, connecting to a node specified by a hostname
 * won't result in a local DNS lookup. Instead, the hostname is sent to
 * the proxy, delegating the lookup to the SOCKS5 proxy.
 *
 * This increases privacy by not leaking DNS queries to local DNS servers.
 *
 * @param addrProxy The name proxy configuration
 * @return true on success
 */
bool SetNameProxy(const Proxy& addrProxy);

/**
 * Check if a name proxy is configured.
 */
bool HaveNameProxy();

/**
 * Get the configured name proxy.
 *
 * @param nameProxyOut Output: proxy configuration
 * @return true if name proxy is configured
 */
bool GetNameProxy(Proxy& nameProxyOut);

// ============================================================================
// Connection Functions
// ============================================================================

/**
 * Create a socket and connect directly to a service.
 *
 * @param dest The service to connect to
 * @param manual_connection Whether this is a manually requested connection
 *                          (affects logging verbosity)
 * @return Connected socket, or nullptr on failure
 */
std::unique_ptr<Socket> ConnectDirectly(const CService& dest, bool manual_connection);

/**
 * Connect to a destination through a SOCKS5 proxy.
 *
 * @param proxy The SOCKS5 proxy configuration
 * @param dest The destination hostname
 * @param port The destination port
 * @param proxy_connection_failed Set to true if connection to proxy itself failed
 * @return Connected socket, or nullptr on failure
 */
std::unique_ptr<Socket> ConnectThroughProxy(const Proxy& proxy,
                                             const std::string& dest,
                                             uint16_t port,
                                             bool& proxy_connection_failed);

// ============================================================================
// SOCKS5 Protocol
// ============================================================================

/**
 * Interrupt flag for SOCKS5 operations.
 */
extern std::atomic<bool> g_socks5_interrupt;

/**
 * Perform SOCKS5 handshake and connect to destination.
 *
 * @param strDest Destination hostname or IP
 * @param port Destination port
 * @param auth Optional proxy credentials
 * @param sock Connected socket to proxy
 * @return true on success
 *
 * @note The socket must already be connected to the SOCKS5 proxy.
 *
 * @see RFC 1928: SOCKS Protocol Version 5
 */
bool Socks5(const std::string& strDest, uint16_t port, const ProxyCredentials* auth, Socket& sock);

// ============================================================================
// Bad Ports
// ============================================================================

/**
 * Check if a port is "bad" for P2P connections.
 *
 * Bad ports are those commonly used by other services where connecting
 * could be problematic (e.g., SSH, SMTP, etc.).
 *
 * @param port Port number to check
 * @return true if the port should be avoided
 *
 * @see doc/p2p-bad-ports.md
 */
bool IsBadPort(uint16_t port);

// ============================================================================
// Utility Functions
// ============================================================================

/**
 * Split host and port from a string.
 *
 * @param hostPort Input string (e.g., "host:port" or "[ipv6]:port")
 * @param port Output/default port
 * @param host Output hostname
 */
void SplitHostPort(const std::string& hostPort, uint16_t& port, std::string& host);

/**
 * Check if string contains no NUL bytes.
 */
bool ContainsNoNUL(const std::string& str);

/**
 * Convert string to lowercase.
 */
std::string ToLower(const std::string& str);

/**
 * Convert IPv6 address to CJDNS if applicable.
 *
 * If an IPv6 address belongs to the CJDNS range (fc00::/8) and CJDNS is
 * reachable, change the network type from IPV6 to CJDNS.
 *
 * @param service Address to potentially convert
 * @return A copy of the service, possibly with network type changed to CJDNS
 */
CService MaybeFlipIPv6toCJDNS(const CService& service);

/**
 * Get the bind address for a socket.
 */
CService GetBindAddress(Socket& sock);

/**
 * Create a real socket from the operating system.
 *
 * @param domain Communications domain (AF_INET, AF_INET6, AF_UNIX)
 * @param type Socket type (SOCK_STREAM for TCP)
 * @param protocol Protocol (IPPROTO_TCP for TCP)
 * @return Connected socket, or nullptr on failure
 */
std::unique_ptr<Socket> CreateSockOS(int domain, int type, int protocol);

/**
 * Socket factory function. Defaults to CreateSockOS but can be overridden for testing.
 */
extern std::function<std::unique_ptr<Socket>(int, int, int)> CreateSock;

// ============================================================================
// Network Name Functions
// ============================================================================

/**
 * Parse network type from string.
 *
 * @param net Network name ("ipv4", "ipv6", "onion", "i2p", "cjdns")
 * @return Network enum value
 */
Network ParseNetworkString(const std::string& net);

/**
 * Get string name for a network type.
 */
std::string GetNetworkName(Network net);

/**
 * Get list of publicly routable network names.
 *
 * @param append_unroutable Also include NET_UNROUTABLE name
 */
std::vector<std::string> GetNetworkNames(bool append_unroutable = false);

} // namespace net

#endif // INTCOIN_NET_NETBASE_H
