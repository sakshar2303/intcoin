// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_NET_NETADDRESS_H
#define INTCOIN_NET_NETADDRESS_H

#include <util/serialize.h>

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

// Include socket types for socklen_t, sockaddr, in_addr, in6_addr
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
// Windows uses ADDRESS_FAMILY instead of sa_family_t
using sa_family_t = ADDRESS_FAMILY;
// Undefine Windows macros that conflict with our method names
#ifdef SetPort
#undef SetPort
#endif
#ifdef SetPortA
#undef SetPortA
#endif
#ifdef SetPortW
#undef SetPortW
#endif
#else
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#endif

namespace net {

// ============================================================================
// Address Size Constants
// ============================================================================

static constexpr size_t ADDR_IPV4_SIZE = 4;
static constexpr size_t ADDR_IPV6_SIZE = 16;
static constexpr size_t ADDR_TORV3_SIZE = 32;
static constexpr size_t ADDR_I2P_SIZE = 32;
static constexpr size_t ADDR_CJDNS_SIZE = 16;
static constexpr size_t ADDR_INTERNAL_SIZE = 10;

// CJDNS addresses start with 0xFC
static constexpr uint8_t CJDNS_PREFIX = 0xFC;

// Internal address prefix (0xFD + first 5 bytes of SHA256("intcoin"))
static constexpr std::array<uint8_t, 6> INTERNAL_IN_IPV6_PREFIX = {
    0xFD, 0x6B, 0x88, 0xC0, 0x87, 0x24
};

// IPv4-mapped IPv6 prefix (::ffff:x.x.x.x)
static constexpr std::array<uint8_t, 12> IPV4_IN_IPV6_PREFIX = {
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF
};

// Tor v2 prefix (deprecated, for ADDRv1 compatibility only)
static constexpr std::array<uint8_t, 6> TORV2_IN_IPV6_PREFIX = {
    0xFD, 0x87, 0xD8, 0x7E, 0xEB, 0x43
};

/**
 * BIP155 network identifiers for ADDRv2 message format.
 */
enum class BIP155Network : uint8_t {
    IPV4 = 1,
    IPV6 = 2,
    TORV2 = 3,  // Deprecated
    TORV3 = 4,
    I2P = 5,
    CJDNS = 6,
};

/**
 * Network reachability for routing decisions.
 * Higher values indicate better reachability.
 */
enum class Reachability : int {
    UNREACHABLE = 0,
    DEFAULT = 1,
    TEREDO = 2,
    IPV6_WEAK = 3,  // RFC 3964, RFC 6052
    IPV4 = 4,
    IPV6_STRONG = 5,
    PRIVATE = 6,
};

/**
 * Network types for address classification.
 */
enum class Network {
    UNROUTABLE = 0,
    IPV4,
    IPV6,
    ONION,      // Tor v3 (.onion)
    I2P,        // I2P (.b32.i2p)
    CJDNS,      // CJDNS (fc00::/8)
    INTERNAL,   // Internal use only
};

} // namespace net

// Allow Network enum to be used as hash key
namespace std {
template<>
struct hash<net::Network> {
    size_t operator()(net::Network net) const noexcept {
        return static_cast<size_t>(net);
    }
};
} // namespace std

namespace net {

/**
 * Get string representation of network type.
 */
std::string NetworkToString(Network net);

/**
 * Parse network type from string.
 */
Network ParseNetwork(const std::string& net);

/**
 * Network address (IP or onion/I2P).
 *
 * Internally stores addresses in a unified format:
 * - IPv4: 4 bytes
 * - IPv6: 16 bytes
 * - Tor v3: 32 bytes (ed25519 pubkey)
 * - I2P: 32 bytes (b32 hash)
 */
class CNetAddr {
protected:
    Network m_net{Network::IPV4};
    std::vector<uint8_t> m_addr;
    uint32_t m_scope_id{0};  // IPv6 scope ID for link-local addresses

public:
    CNetAddr();
    explicit CNetAddr(const std::array<uint8_t, 4>& ipv4);
    explicit CNetAddr(const std::array<uint8_t, 16>& ipv6);

    /**
     * Construct from native IPv4 socket address.
     */
    explicit CNetAddr(const struct in_addr& ipv4Addr);

    /**
     * Construct from native IPv6 socket address.
     * @param ipv6Addr IPv6 address
     * @param scope Scope ID for link-local addresses
     */
    explicit CNetAddr(const struct in6_addr& ipv6Addr, uint32_t scope = 0);

    /**
     * Set from IPv4 address (4 bytes).
     */
    void SetIPv4(const std::array<uint8_t, 4>& ipv4);

    /**
     * Set from IPv6 address (16 bytes).
     */
    void SetIPv6(const std::array<uint8_t, 16>& ipv6);

    /**
     * Set from Tor v3 onion address (32-byte pubkey).
     */
    void SetTorV3(const std::array<uint8_t, 32>& pubkey);

    /**
     * Set from I2P address (32-byte hash).
     */
    void SetI2P(const std::array<uint8_t, 32>& hash);

    /**
     * Create an internal address from a hostname.
     * Used for tracking DNS seed sources without exposing them.
     * @param name The hostname to create an internal address for
     * @return true if successfully created
     */
    bool SetInternal(const std::string& name);

    /**
     * Copy IP address from another CNetAddr.
     * @param ip Source address to copy from
     */
    void SetIP(const CNetAddr& ip);

    /**
     * Set from legacy 16-byte IPv6 format (ADDRv1 compatibility).
     * Detects IPv4-mapped, CJDNS, and Tor v2 (deprecated) formats.
     * @param ipv6 16 bytes of IPv6 address data
     */
    void SetLegacyIPv6(const std::array<uint8_t, 16>& ipv6);

    /**
     * Get IPv4 address as native struct in_addr.
     * @param pipv4Addr Output pointer
     * @return true if this is an IPv4 address
     */
    [[nodiscard]] bool GetInAddr(struct in_addr* pipv4Addr) const;

    /**
     * Get IPv6 address as native struct in6_addr.
     * @param pipv6Addr Output pointer
     * @return true if this is an IPv6 or CJDNS address
     */
    [[nodiscard]] bool GetIn6Addr(struct in6_addr* pipv6Addr) const;

    /**
     * Get the network type.
     */
    [[nodiscard]] Network GetNetwork() const { return m_net; }

    /**
     * Get raw address bytes.
     */
    const std::vector<uint8_t>& GetAddrBytes() const { return m_addr; }

    /**
     * Check if this is an IPv4 address.
     */
    bool IsIPv4() const { return m_net == Network::IPV4; }

    /**
     * Check if this is an IPv6 address.
     */
    bool IsIPv6() const { return m_net == Network::IPV6; }

    /**
     * Check if this is a Tor address.
     */
    bool IsTor() const { return m_net == Network::ONION; }

    /**
     * Check if this is an I2P address.
     */
    bool IsI2P() const { return m_net == Network::I2P; }

    /**
     * Check if this is a CJDNS address.
     */
    [[nodiscard]] bool IsCJDNS() const { return m_net == Network::CJDNS; }

    /**
     * Check if this address has the CJDNS prefix (0xFC).
     */
    [[nodiscard]] bool HasCJDNSPrefix() const {
        return !m_addr.empty() && m_addr[0] == CJDNS_PREFIX;
    }

    /**
     * Check if this is a privacy network address (Tor or I2P).
     */
    [[nodiscard]] bool IsPrivacyNet() const { return IsTor() || IsI2P(); }

    /**
     * Check if this address should be relayed to other peers.
     */
    [[nodiscard]] bool IsRelayable() const {
        return IsIPv4() || IsIPv6() || IsTor() || IsI2P() || IsCJDNS();
    }

    /**
     * Check if this is an internal address.
     */
    [[nodiscard]] bool IsInternal() const { return m_net == Network::INTERNAL; }

    /**
     * Check if address is valid (non-empty, proper format).
     */
    [[nodiscard]] bool IsValid() const;

    /**
     * Check if address is routable (not local/private/reserved).
     */
    [[nodiscard]] bool IsRoutable() const;

    /**
     * Check if this is a local address (127.0.0.0/8, ::1).
     */
    bool IsLocal() const;

    /**
     * Check if this is an RFC1918 private address.
     */
    bool IsRFC1918() const;

    /**
     * Check if this is an RFC4193 unique local address.
     */
    bool IsRFC4193() const;

    /**
     * Check if this is a multicast address.
     */
    bool IsMulticast() const;

    // =========================================================================
    // RFC Address Classifications
    // =========================================================================

    /**
     * Check for bind-any address (0.0.0.0 or ::).
     */
    bool IsBindAny() const;

    /**
     * Check if this is an RFC2544 benchmark address (198.18.0.0/15).
     */
    bool IsRFC2544() const;

    /**
     * Check if this is an RFC3927 link-local address (169.254.0.0/16).
     */
    bool IsRFC3927() const;

    /**
     * Check if this is an RFC6598 carrier-grade NAT address (100.64.0.0/10).
     */
    bool IsRFC6598() const;

    /**
     * Check if this is an RFC5737 documentation address (192.0.2.0/24, 198.51.100.0/24, 203.0.113.0/24).
     */
    bool IsRFC5737() const;

    /**
     * Check if this is an RFC3849 documentation IPv6 address (2001:db8::/32).
     */
    bool IsRFC3849() const;

    /**
     * Check if this is an RFC3964 6to4 tunneled address (2002::/16).
     */
    bool IsRFC3964() const;

    /**
     * Check if this is an RFC6052 well-known prefix (64:ff9b::/96).
     */
    bool IsRFC6052() const;

    /**
     * Check if this is an RFC4380 Teredo address (2001::/32).
     */
    bool IsRFC4380() const;

    /**
     * Check if this is an RFC4862 link-local IPv6 (fe80::/10).
     */
    bool IsRFC4862() const;

    /**
     * Check if this is an RFC6145 IPv4-translated IPv6 (::ffff:0:0:0/96).
     */
    bool IsRFC6145() const;

    /**
     * Check if this is an RFC4843 ORCHID v1 address (deprecated, 2001:10::/28).
     */
    bool IsRFC4843() const;

    /**
     * Check if this is an RFC7343 ORCHID v2 address (2001:20::/28).
     */
    bool IsRFC7343() const;

    /**
     * Check if this is an IPv4-mapped IPv6 address (::ffff:x.x.x.x).
     */
    bool IsIPv4MappedIPv6() const;

    /**
     * Check if this is a Teredo address containing internal IPv4.
     */
    bool IsHeNet() const;

    // =========================================================================
    // Tunneling Detection
    // =========================================================================

    /**
     * Get tunneled IPv4 address if this is a tunneling IPv6 address.
     * Works for 6to4 (RFC3964), Teredo (RFC4380), and NAT64 (RFC6052).
     * @return IPv4 address, or empty if not tunneled
     */
    std::array<uint8_t, 4> GetTunneledIPv4() const;

    /**
     * Check if this address has an embedded IPv4 that should be used for grouping.
     */
    bool HasLinkedIPv4() const;

    /**
     * Get the linked IPv4 address for grouping.
     */
    std::array<uint8_t, 4> GetLinkedIPv4() const;

    /**
     * Get linked IPv4 as raw uint32_t (network byte order).
     * @return IPv4 address, or 0 if not applicable
     */
    [[nodiscard]] uint32_t GetLinkedIPv4Raw() const;

    // =========================================================================
    // Routing and Reachability
    // =========================================================================

    /**
     * Calculate network reachability from source to this address.
     * Higher values mean better reachability.
     * @param source Source address
     * @return Reachability score
     */
    Reachability GetReachabilityFrom(const CNetAddr& source) const;

    /**
     * Get network class for diversity grouping.
     * Different addresses in the same class shouldn't be treated as diverse.
     */
    uint32_t GetNetClass() const;

    /**
     * Get canonical key for address lookup/deduplication.
     * @return Key bytes (varies by network type)
     */
    std::vector<uint8_t> GetKey() const;

    /**
     * Get AS group key for eclipse attack prevention.
     * Maps addresses to their likely AS origin.
     */
    std::vector<uint8_t> GetGroup() const;

    // =========================================================================
    // Scope ID (for IPv6 link-local)
    // =========================================================================

    /**
     * Get scope ID for link-local addresses.
     */
    uint32_t GetScopeId() const { return m_scope_id; }

    /**
     * Set scope ID for link-local addresses.
     */
    void SetScopeId(uint32_t scopeId) { m_scope_id = scopeId; }

    // =========================================================================
    // sockaddr Interoperability
    // =========================================================================

    /**
     * Set from sockaddr structure.
     * @param paddr Pointer to sockaddr (sockaddr_in or sockaddr_in6)
     * @return true on success
     */
    bool SetSockAddr(const struct sockaddr* paddr);

    /**
     * Get as sockaddr structure.
     * @param paddr Output sockaddr buffer (must be large enough)
     * @param addrlen Input: buffer size, Output: actual size used
     * @return true on success
     */
    bool GetSockAddr(struct sockaddr* paddr, socklen_t* addrlen) const;

    /**
     * Get the socket address family.
     * @return AF_INET for IPv4, AF_INET6 for IPv6/CJDNS, AF_UNSPEC otherwise
     */
    [[nodiscard]] sa_family_t GetSAFamily() const;

    // =========================================================================
    // BIP155 (ADDRv2) Support
    // =========================================================================

    /**
     * Get BIP155 network ID.
     */
    BIP155Network GetBIP155Network() const;

    /**
     * Check if address can be serialized in ADDRv1 format.
     * IPv4 and IPv6 are v1-compatible, others are not.
     */
    bool IsAddrV1Compatible() const;

    /**
     * Serialize in BIP155 (ADDRv2) format.
     */
    template<typename Stream>
    void SerializeV2(Stream& s) const;

    /**
     * Unserialize from BIP155 (ADDRv2) format.
     */
    template<typename Stream>
    void UnserializeV2(Stream& s);

    /**
     * Serialize in ADDRv1 format (16 bytes, IPv4 as IPv4-mapped IPv6).
     */
    template<typename Stream>
    void SerializeV1(Stream& s) const;

    /**
     * Unserialize from ADDRv1 format.
     */
    template<typename Stream>
    void UnserializeV1(Stream& s);

    /**
     * Convert to string representation.
     */
    std::string ToString() const;

    /**
     * Parse from string (IPv4, IPv6, or onion).
     */
    bool SetFromString(const std::string& str);

    /**
     * Get IPv4 address if this is IPv4.
     */
    std::array<uint8_t, 4> GetIPv4() const;

    /**
     * Get IPv6 address if this is IPv6.
     */
    std::array<uint8_t, 16> GetIPv6() const;

    /**
     * Comparison operators.
     */
    bool operator==(const CNetAddr& other) const;
    bool operator!=(const CNetAddr& other) const { return !(*this == other); }
    bool operator<(const CNetAddr& other) const;

    /**
     * Serialization.
     */
    template<typename Stream>
    void Serialize(Stream& s) const {
        uint8_t netType = static_cast<uint8_t>(m_net);
        ::Serialize(s, netType);
        ::Serialize(s, m_addr);
    }

    template<typename Stream>
    void Unserialize(Stream& s) {
        uint8_t netType;
        ::Unserialize(s, netType);
        m_net = static_cast<Network>(netType);
        ::Unserialize(s, m_addr);
    }
};

/**
 * Network address with port and services.
 */
class CService : public CNetAddr {
protected:
    uint16_t m_port{0};

public:
    CService();
    CService(const CNetAddr& addr, uint16_t port);
    explicit CService(const std::string& strAddr, uint16_t defaultPort = 0);

    /**
     * Construct from native IPv4 socket address.
     */
    explicit CService(const struct sockaddr_in& addr);

    /**
     * Construct from native IPv6 socket address.
     */
    explicit CService(const struct sockaddr_in6& addr);

    /**
     * Set from sockaddr with length validation.
     * @param paddr Pointer to sockaddr
     * @param addrlen Size of the sockaddr structure
     * @return true on success
     */
    bool SetSockAddr(const struct sockaddr* paddr, socklen_t addrlen);

    /**
     * Get the port number.
     */
    uint16_t GetPort() const { return m_port; }

    /**
     * Set the port number.
     */
    void SetPort(uint16_t port) { m_port = port; }

    /**
     * Convert to string with port (addr:port).
     */
    std::string ToString() const;

    /**
     * Parse from string (addr:port or just addr).
     */
    bool SetFromString(const std::string& str, uint16_t defaultPort = 0);

    /**
     * Set from sockaddr structure (includes port).
     */
    bool SetSockAddr(const struct sockaddr* paddr);

    /**
     * Get as sockaddr structure (includes port).
     */
    bool GetSockAddr(struct sockaddr* paddr, socklen_t* addrlen) const;

    /**
     * Get unique key for this service (address + port).
     * Used for hash table lookups and deduplication.
     */
    [[nodiscard]] std::vector<uint8_t> GetKey() const;

    /**
     * Comparison operators.
     */
    bool operator==(const CService& other) const;
    bool operator!=(const CService& other) const { return !(*this == other); }
    bool operator<(const CService& other) const;

    /**
     * Serialization.
     */
    template<typename Stream>
    void Serialize(Stream& s) const {
        CNetAddr::Serialize(s);
        ::Serialize(s, m_port);
    }

    template<typename Stream>
    void Unserialize(Stream& s) {
        CNetAddr::Unserialize(s);
        ::Unserialize(s, m_port);
    }
};

/**
 * Network address with timestamp and services (for addr messages).
 */
class CAddress : public CService {
public:
    uint64_t nServices{0};
    int64_t nTime{0};

    CAddress();
    CAddress(const CService& service, uint64_t services, int64_t time = 0);

    /**
     * Serialization (ADDRv1 format).
     */
    template<typename Stream>
    void Serialize(Stream& s) const {
        ::Serialize(s, static_cast<uint32_t>(nTime));
        ::Serialize(s, nServices);
        CService::Serialize(s);
    }

    template<typename Stream>
    void Unserialize(Stream& s) {
        uint32_t time32;
        ::Unserialize(s, time32);
        nTime = time32;
        ::Unserialize(s, nServices);
        CService::Unserialize(s);
    }

    /**
     * BIP155 ADDRv2 format serialization.
     * Format: time (4 bytes) + services (varint) + network ID (1 byte) + addr length (varint) + addr + port
     */
    template<typename Stream>
    void SerializeV2(Stream& s) const {
        ::Serialize(s, static_cast<uint32_t>(nTime));
        CompactSize servicesCs(nServices);
        servicesCs.Serialize(s);
        CNetAddr::SerializeV2(s);
        ::Serialize(s, GetPort());
    }

    /**
     * BIP155 ADDRv2 format unserialization.
     */
    template<typename Stream>
    void UnserializeV2(Stream& s) {
        uint32_t time32;
        ::Unserialize(s, time32);
        nTime = time32;
        CompactSize servicesCs;
        servicesCs.Unserialize(s);
        nServices = servicesCs.n;
        CNetAddr::UnserializeV2(s);
        uint16_t port;
        ::Unserialize(s, port);
        SetPort(port);
    }
};

/**
 * Subnet for address matching (e.g., 192.168.0.0/16).
 */
class CSubNet {
    CNetAddr network;
    std::vector<uint8_t> netmask;
    bool valid{false};

public:
    CSubNet();
    CSubNet(const CNetAddr& addr, uint8_t prefix);
    CSubNet(const CNetAddr& addr, const CNetAddr& mask);

    /**
     * Parse from CIDR notation (e.g., "192.168.0.0/16").
     */
    bool SetFromString(const std::string& str);

    /**
     * Check if an address matches this subnet.
     */
    bool Match(const CNetAddr& addr) const;

    /**
     * Check if subnet is valid.
     */
    bool IsValid() const { return valid; }

    /**
     * Convert to string (CIDR notation).
     */
    std::string ToString() const;

    bool operator==(const CSubNet& other) const;
    bool operator!=(const CSubNet& other) const { return !(*this == other); }
    bool operator<(const CSubNet& other) const;
};

/**
 * Hash functor for CService.
 * Enables use in std::unordered_map and std::unordered_set.
 */
class CServiceHash {
public:
    CServiceHash();
    CServiceHash(uint64_t salt_k0, uint64_t salt_k1);

    size_t operator()(const CService& addr) const noexcept;

private:
    uint64_t m_salt_k0;
    uint64_t m_salt_k1;
};

/**
 * Parse IPv4 address from string.
 *
 * @param str IPv4 address string (e.g., "192.168.1.1")
 * @param out Output array for 4 bytes
 * @return true if parsing succeeded
 */
bool ParseIPv4(const std::string& str, std::array<uint8_t, 4>& out);

/**
 * Parse IPv6 address from string.
 *
 * @param str IPv6 address string (e.g., "::1" or "2001:db8::1")
 * @param out Output array for 16 bytes
 * @return true if parsing succeeded
 */
bool ParseIPv6(const std::string& str, std::array<uint8_t, 16>& out);

/**
 * Format IPv4 address to string.
 */
std::string FormatIPv4(const std::array<uint8_t, 4>& addr);

/**
 * Format IPv6 address to string.
 */
std::string FormatIPv6(const std::array<uint8_t, 16>& addr);

/**
 * Convert Tor v3 raw bytes to .onion address string.
 * @param addr 32-byte ed25519 public key
 * @return Full .onion address
 */
std::string OnionToString(const std::array<uint8_t, 32>& addr);

/**
 * Check if IPv6 address should be treated as CJDNS.
 * If the address has CJDNS prefix (fc00::/8), converts it.
 * @param service Input service (may be modified)
 * @return true if converted to CJDNS
 */
bool MaybeFlipIPv6toCJDNS(CService& service);

// ============================================================================
// Template Implementations
// ============================================================================

template<typename Stream>
void CNetAddr::SerializeV2(Stream& s) const {
    // BIP155 format: network ID (1 byte) + address length (varint) + address bytes
    BIP155Network bip155net = GetBIP155Network();
    uint8_t netId = static_cast<uint8_t>(bip155net);
    ::Serialize(s, netId);

    // Compact size for address length
    CompactSize addrLenCs(m_addr.size());
    addrLenCs.Serialize(s);

    // Raw address bytes
    s.write(reinterpret_cast<const char*>(m_addr.data()), m_addr.size());
}

template<typename Stream>
void CNetAddr::UnserializeV2(Stream& s) {
    // Read network ID
    uint8_t netId;
    ::Unserialize(s, netId);

    // Read address length
    CompactSize addrLenCs;
    addrLenCs.Unserialize(s);
    uint64_t addrLen = addrLenCs.n;

    // Sanity limit on address size
    if (addrLen > 512) {
        throw std::runtime_error("BIP155 address too long");
    }

    // Read address bytes
    m_addr.resize(addrLen);
    s.read(reinterpret_cast<char*>(m_addr.data()), addrLen);

    // Set network type from BIP155 ID
    switch (static_cast<BIP155Network>(netId)) {
        case BIP155Network::IPV4:
            if (addrLen != 4) throw std::runtime_error("Invalid IPv4 address length");
            m_net = Network::IPV4;
            break;
        case BIP155Network::IPV6:
            if (addrLen != 16) throw std::runtime_error("Invalid IPv6 address length");
            m_net = Network::IPV6;
            // Check for CJDNS
            if (m_addr[0] == 0xfc) {
                m_net = Network::CJDNS;
            }
            break;
        case BIP155Network::TORV3:
            if (addrLen != 32) throw std::runtime_error("Invalid Tor v3 address length");
            m_net = Network::ONION;
            break;
        case BIP155Network::I2P:
            if (addrLen != 32) throw std::runtime_error("Invalid I2P address length");
            m_net = Network::I2P;
            break;
        case BIP155Network::CJDNS:
            if (addrLen != 16) throw std::runtime_error("Invalid CJDNS address length");
            m_net = Network::CJDNS;
            break;
        default:
            m_net = Network::UNROUTABLE;
            break;
    }
}

template<typename Stream>
void CNetAddr::SerializeV1(Stream& s) const {
    // ADDRv1: Always 16 bytes, IPv4 as IPv4-mapped IPv6 (::ffff:x.x.x.x)
    std::array<uint8_t, 16> v1addr{};

    if (m_net == Network::IPV4 && m_addr.size() == 4) {
        // IPv4-mapped IPv6 format
        v1addr[10] = 0xff;
        v1addr[11] = 0xff;
        v1addr[12] = m_addr[0];
        v1addr[13] = m_addr[1];
        v1addr[14] = m_addr[2];
        v1addr[15] = m_addr[3];
    } else if ((m_net == Network::IPV6 || m_net == Network::CJDNS) && m_addr.size() == 16) {
        std::copy(m_addr.begin(), m_addr.end(), v1addr.begin());
    }
    // Other types serialize as zeros in v1 format

    s.write(reinterpret_cast<const char*>(v1addr.data()), 16);
}

template<typename Stream>
void CNetAddr::UnserializeV1(Stream& s) {
    // Read 16 bytes
    std::array<uint8_t, 16> v1addr{};
    s.read(reinterpret_cast<char*>(v1addr.data()), 16);

    // Check for IPv4-mapped IPv6 (::ffff:x.x.x.x)
    bool isIPv4Mapped = true;
    for (int i = 0; i < 10; i++) {
        if (v1addr[i] != 0) {
            isIPv4Mapped = false;
            break;
        }
    }
    if (isIPv4Mapped && v1addr[10] == 0xff && v1addr[11] == 0xff) {
        m_net = Network::IPV4;
        m_addr.resize(4);
        m_addr[0] = v1addr[12];
        m_addr[1] = v1addr[13];
        m_addr[2] = v1addr[14];
        m_addr[3] = v1addr[15];
    } else if (v1addr[0] == 0xfc) {
        m_net = Network::CJDNS;
        m_addr.assign(v1addr.begin(), v1addr.end());
    } else {
        m_net = Network::IPV6;
        m_addr.assign(v1addr.begin(), v1addr.end());
    }
}

} // namespace net

#endif // INTCOIN_NET_NETADDRESS_H
