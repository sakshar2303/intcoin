// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_NET_SELFCONN_H
#define INTCOIN_NET_SELFCONN_H

#include <net/netaddress.h>

#include <cstdint>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace net {

/**
 * Reasons for rejecting a self-connection.
 */
enum class SelfConnectReason {
    NOT_SELF,           // Not a self-connection
    LOOPBACK_IPV4,      // 127.0.0.0/8 loopback
    LOOPBACK_IPV6,      // ::1 loopback
    LOCAL_BIND,         // One of our bound listening addresses
    EXTERNAL_IP,        // Our discovered external/public IP
    SAME_NONCE,         // Same connection nonce (detected during handshake)
};

/**
 * Source of external IP discovery.
 */
enum class ExternalIPSource {
    UNKNOWN,
    NAT_PMP,            // Discovered via NAT-PMP/PCP
    UPNP,               // Discovered via UPnP
    PEER_REPORTED,      // Reported by connecting peer
    HTTP_SERVICE,       // Queried from external HTTP service
    MANUAL,             // Manually configured
    SELF_CONNECT,       // Detected via self-connection (nonce match)
};

/**
 * Get string representation of self-connect reason.
 */
std::string SelfConnectReasonToString(SelfConnectReason reason);

/**
 * Self-connection detector and preventer.
 *
 * Tracks local addresses and detects attempts to connect to ourselves.
 * This prevents wasted connections and potential issues from self-loops.
 *
 * Detection methods:
 * 1. Loopback addresses (127.x.x.x, ::1)
 * 2. Bound listening addresses (our IP:port combinations)
 * 3. Connection nonce matching (during VERSION handshake)
 *
 * Thread Safety: All public methods are thread-safe.
 */
class SelfConnectionDetector {
    mutable std::mutex m_mutex;

    // Our bound listening addresses (IP:port)
    std::set<CService> m_local_addrs;

    // Our listening ports (for checking against loopback with our port)
    std::set<uint16_t> m_local_ports;

    // Our connection nonce (random, set at startup)
    uint64_t m_local_nonce{0};

    // Nonces we've seen from incoming connections (for cycle detection)
    std::set<uint64_t> m_seen_nonces;

    // External (public) IP addresses we've discovered
    std::set<CNetAddr> m_external_addrs;

    // Peer-reported external addresses with vote count
    std::map<CNetAddr, int> m_peer_reported_addrs;

    // Minimum peer consensus to consider an IP as our external IP
    static constexpr int MIN_PEER_CONSENSUS = 3;

    // Statistics
    mutable uint64_t m_rejected_loopback{0};
    mutable uint64_t m_rejected_local{0};
    mutable uint64_t m_rejected_external{0};
    mutable uint64_t m_rejected_nonce{0};

public:
    /**
     * Create a self-connection detector.
     *
     * Generates a random nonce for VERSION message comparison.
     */
    SelfConnectionDetector();

    // Non-copyable
    SelfConnectionDetector(const SelfConnectionDetector&) = delete;
    SelfConnectionDetector& operator=(const SelfConnectionDetector&) = delete;

    /**
     * Get our local nonce for VERSION messages.
     *
     * This nonce is included in outgoing VERSION messages. If we receive
     * a VERSION with our own nonce, we know it's a self-connection.
     */
    uint64_t GetLocalNonce() const { return m_local_nonce; }

    /**
     * Add a local listening address.
     *
     * Call this for each address:port we're listening on.
     *
     * @param addr  The address:port we're bound to
     */
    void AddLocalAddress(const CService& addr);

    /**
     * Add multiple local addresses.
     */
    void AddLocalAddresses(const std::vector<CService>& addrs);

    /**
     * Remove a local address (e.g., when unbinding).
     */
    void RemoveLocalAddress(const CService& addr);

    /**
     * Clear all local addresses.
     */
    void ClearLocalAddresses();

    /**
     * Get all registered local addresses.
     */
    std::vector<CService> GetLocalAddresses() const;

    /**
     * Check if an address is a loopback address.
     *
     * @param addr  Address to check
     * @return true if loopback (127.x.x.x or ::1)
     */
    static bool IsLoopback(const CNetAddr& addr);

    /**
     * Check if an IP address is one of our local/external addresses.
     *
     * This is the primary check for outbound connections - we don't want
     * to connect to ourselves. Unlike IsSelfConnection(), this checks
     * the IP only, regardless of port.
     *
     * Checks:
     * 1. Loopback addresses (127.x.x.x, ::1)
     * 2. Any of our bound addresses (ignoring port)
     * 3. Any of our known external IPs
     *
     * @param addr  IP address to check (port ignored)
     * @return true if this is one of our addresses
     */
    bool IsLocal(const CNetAddr& addr) const;

    /**
     * Check if a service address (IP:port) is ourselves.
     *
     * More specific check that considers port. Useful for detecting
     * exact listening address matches.
     *
     * Checks:
     * 1. Loopback addresses (127.x.x.x, ::1) with our listening port
     * 2. Exact match of our bound addresses (IP:port)
     * 3. External IP with our listening port
     *
     * @param addr  Address:port to check
     * @return Reason if self-connection, NOT_SELF otherwise
     */
    SelfConnectReason IsSelfConnection(const CService& addr) const;

    /**
     * Check if a connection should be rejected (for outbound).
     *
     * For outbound connections, checks if the target IP is any of our
     * local/external addresses (regardless of port).
     *
     * @param addr  Address to check
     * @return true if this is a self-connection
     */
    bool ShouldReject(const CService& addr) const;

    /**
     * Check if an outbound connection should be rejected.
     *
     * Checks the IP only (not port) since for outbound we connect to
     * their listening port, not ours.
     *
     * @param addr  IP address to check
     * @return true if this is one of our addresses
     */
    bool ShouldRejectOutbound(const CNetAddr& addr) const;

    /**
     * Check if a VERSION nonce indicates self-connection.
     *
     * Call this when receiving a VERSION message.
     *
     * @param nonce  The nonce from the VERSION message
     * @return true if this is our own nonce (self-connection)
     */
    bool IsOurNonce(uint64_t nonce) const;

    /**
     * Record a seen nonce from an outgoing connection.
     *
     * Used for detecting connection cycles through proxies.
     *
     * @param nonce  The nonce from the remote's VERSION
     */
    void RecordSeenNonce(uint64_t nonce);

    /**
     * Check if we've seen this nonce before.
     *
     * @param nonce  Nonce to check
     * @return true if we've seen this nonce
     */
    bool HaveSeenNonce(uint64_t nonce) const;

    /**
     * Clear seen nonces.
     */
    void ClearSeenNonces();

    // ========== External IP Detection ==========

    /**
     * Add a discovered external IP address.
     *
     * Call this when external IP is discovered via NAT-PMP, UPnP, etc.
     *
     * @param addr    The external IP address
     * @param source  How the IP was discovered
     */
    void AddExternalAddress(const CNetAddr& addr, ExternalIPSource source = ExternalIPSource::UNKNOWN);

    /**
     * Record an external IP reported by a peer.
     *
     * During VERSION handshake, peers tell us what IP they see us as.
     * After multiple peers report the same IP, we accept it as our external IP.
     *
     * @param addr  The IP address the peer reported as our address
     * @return true if this IP reached consensus threshold
     */
    bool RecordPeerReportedAddress(const CNetAddr& addr);

    /**
     * Get all known external addresses.
     */
    std::vector<CNetAddr> GetExternalAddresses() const;

    /**
     * Check if an address is our external IP.
     *
     * @param addr  Address to check
     * @return true if this is a known external address
     */
    bool IsExternalAddress(const CNetAddr& addr) const;

    /**
     * Clear all external addresses.
     */
    void ClearExternalAddresses();

    /**
     * Get peer-reported addresses with their vote counts.
     */
    std::map<CNetAddr, int> GetPeerReportedAddresses() const;

    /**
     * Get detection statistics.
     */
    struct Stats {
        uint64_t rejectedLoopback{0};
        uint64_t rejectedLocal{0};
        uint64_t rejectedExternal{0};
        uint64_t rejectedNonce{0};
        size_t localAddressCount{0};
        size_t externalAddressCount{0};
        size_t seenNonceCount{0};
    };

    Stats GetStats() const;

    /**
     * Reset statistics.
     */
    void ResetStats();
};

/**
 * Global self-connection detector instance.
 *
 * Most code should use this global instance for consistency.
 */
SelfConnectionDetector& GetSelfConnectionDetector();

} // namespace net

#endif // INTCOIN_NET_SELFCONN_H
