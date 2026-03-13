// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_NET_NETADDRESS_H
#define INTCOIN_NET_NETADDRESS_H

#include <util/serialize.h>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace net {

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

public:
    CNetAddr();
    explicit CNetAddr(const std::array<uint8_t, 4>& ipv4);
    explicit CNetAddr(const std::array<uint8_t, 16>& ipv6);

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
     * Get the network type.
     */
    Network GetNetwork() const { return m_net; }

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
    bool IsCJDNS() const { return m_net == Network::CJDNS; }

    /**
     * Check if address is valid (non-empty, proper format).
     */
    bool IsValid() const;

    /**
     * Check if address is routable (not local/private/reserved).
     */
    bool IsRoutable() const;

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

} // namespace net

#endif // INTCOIN_NET_NETADDRESS_H
