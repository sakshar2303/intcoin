// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_NET_PERMISSIONS_H
#define INTCOIN_NET_PERMISSIONS_H

#include <net/netaddress.h>
#include <net/netbase.h>

#include <cassert>
#include <cstdint>
#include <string>
#include <type_traits>
#include <vector>

namespace net {

/**
 * Documentation strings for P2P permission flags.
 * Used for help text and configuration documentation.
 */
extern const std::vector<std::string> NET_PERMISSIONS_DOC;

/** Default for -whitelistrelay. */
constexpr bool DEFAULT_WHITELISTRELAY = true;

/** Default for -whitelistforcerelay. */
constexpr bool DEFAULT_WHITELISTFORCERELAY = false;

/**
 * Permission flags for P2P connections.
 *
 * These flags control what operations a peer is allowed to perform
 * and what restrictions are relaxed for them. Configured via
 * -whitebind and -whitelist options.
 */
enum class NetPermissionFlags : uint32_t {
    /** No special permissions. */
    None = 0,

    /**
     * Can query bloom filter even if -peerbloomfilters is false.
     * Allows BIP37 filtered block and transaction requests.
     */
    BloomFilter = (1U << 1),

    /**
     * Relay and accept transactions from this peer, even if -blocksonly is true.
     * This peer is also not subject to limits on how many transaction INVs are tracked.
     */
    Relay = (1U << 3),

    /**
     * Always relay transactions from this peer, even if already in mempool.
     * Keep parameter interaction: forcerelay implies relay.
     */
    ForceRelay = (1U << 2) | Relay,

    /**
     * Allow getheaders during IBD and block-download after maxuploadtarget limit.
     */
    Download = (1U << 6),

    /**
     * Can't be banned/disconnected/discouraged for misbehavior.
     * Implies Download permission.
     */
    NoBan = (1U << 4) | Download,

    /**
     * Can query the mempool via BIP35 mempool message.
     */
    Mempool = (1U << 5),

    /**
     * Can request addresses without hitting a privacy-preserving cache,
     * and send us unlimited amounts of addresses.
     */
    Addr = (1U << 7),

    /**
     * True if the user did not specifically set fine-grained permissions with
     * the -whitebind or -whitelist configuration options.
     * This flag is used to determine if default permissions should be applied.
     */
    Implicit = (1U << 31),

    /**
     * All permission flags combined (except Implicit).
     */
    All = BloomFilter | ForceRelay | Relay | NoBan | Mempool | Download | Addr,
};

/**
 * Bitwise OR operator for NetPermissionFlags.
 */
inline constexpr NetPermissionFlags operator|(NetPermissionFlags a, NetPermissionFlags b) {
    using T = std::underlying_type_t<NetPermissionFlags>;
    return static_cast<NetPermissionFlags>(static_cast<T>(a) | static_cast<T>(b));
}

/**
 * Bitwise OR assignment operator for NetPermissionFlags.
 */
inline constexpr NetPermissionFlags& operator|=(NetPermissionFlags& a, NetPermissionFlags b) {
    a = a | b;
    return a;
}

/**
 * Utility class for working with NetPermissionFlags.
 *
 * Provides static methods for checking, adding, and clearing flags,
 * as well as converting flags to human-readable strings.
 */
class NetPermissions {
public:
    /** The permission flags for this instance. */
    NetPermissionFlags m_flags{NetPermissionFlags::None};

    /**
     * Convert permission flags to a vector of human-readable strings.
     * @param flags The flags to convert
     * @return Vector of permission names
     */
    static std::vector<std::string> ToStrings(NetPermissionFlags flags);

    /**
     * Check if a specific flag is set.
     * @param flags The flags to check
     * @param f The flag to look for
     * @return true if the flag is set
     */
    static inline bool HasFlag(NetPermissionFlags flags, NetPermissionFlags f) {
        using T = std::underlying_type_t<NetPermissionFlags>;
        return (static_cast<T>(flags) & static_cast<T>(f)) == static_cast<T>(f);
    }

    /**
     * Add a flag to the permission set.
     * @param flags The flags to modify (in/out)
     * @param f The flag to add
     */
    static inline void AddFlag(NetPermissionFlags& flags, NetPermissionFlags f) {
        flags = flags | f;
    }

    /**
     * Clear a specific flag from the permission set.
     *
     * @note ClearFlag should only be called with f == NetPermissionFlags::Implicit.
     *       If that should change in the future, be aware that ClearFlag should not
     *       be called with a subflag of a multiflag, e.g. NetPermissionFlags::Relay
     *       or NetPermissionFlags::Download, as that would leave flags in an
     *       invalid state corresponding to none of the existing flags.
     *
     * @param flags The flags to modify (in/out)
     * @param f The flag to clear
     */
    static inline void ClearFlag(NetPermissionFlags& flags, NetPermissionFlags f) {
        assert(f == NetPermissionFlags::Implicit);
        using T = std::underlying_type_t<NetPermissionFlags>;
        flags = static_cast<NetPermissionFlags>(static_cast<T>(flags) & ~static_cast<T>(f));
    }
};

/**
 * Whitebind permissions for a specific bind address.
 *
 * Parsed from -whitebind configuration option with format:
 *   [permissions@]address:port
 *
 * All connections accepted on this bind address will receive
 * the specified permissions.
 */
class NetWhitebindPermissions : public NetPermissions {
public:
    /**
     * Parse a whitebind configuration string.
     *
     * Format: [perm1,perm2,...@]address:port
     *
     * @param str The configuration string to parse
     * @param output The parsed result (only valid if returns true)
     * @param error Error message on failure
     * @return true on success, false on parse error
     */
    static bool TryParse(const std::string& str, NetWhitebindPermissions& output, std::string& error);

    /** The service address to bind to. */
    CService m_service;
};

/**
 * Whitelist permissions for a subnet.
 *
 * Parsed from -whitelist configuration option with format:
 *   [permissions@]netmask
 *
 * All connections from addresses in this subnet will receive
 * the specified permissions.
 */
class NetWhitelistPermissions : public NetPermissions {
public:
    /**
     * Parse a whitelist configuration string.
     *
     * Format: [perm1,perm2,...@]netmask
     *
     * Permissions can include connection direction specifiers:
     *   - "in"  - Apply to incoming connections
     *   - "out" - Apply to outgoing connections
     *
     * @param str The configuration string to parse
     * @param output The parsed result (only valid if returns true)
     * @param output_connection_direction The connection direction(s) to apply
     * @param error Error message on failure
     * @return true on success, false on parse error
     */
    static bool TryParse(const std::string& str, NetWhitelistPermissions& output,
                         ConnectionDirection& output_connection_direction, std::string& error);

    /** The subnet to match. */
    CSubNet m_subnet;
};

} // namespace net

#endif // INTCOIN_NET_PERMISSIONS_H
