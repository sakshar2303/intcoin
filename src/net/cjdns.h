// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_NET_CJDNS_H
#define INTCOIN_NET_CJDNS_H

#include <net/netaddress.h>

#include <array>
#include <cstdint>
#include <optional>
#include <string>

namespace net {

// ============================================================================
// CJDNS Constants
// ============================================================================

/**
 * CJDNS addresses use the fc00::/8 IPv6 range.
 * The address is derived from a double SHA-512 of the node's public key,
 * making it self-certifying (the address IS the public key hash).
 */

//! CJDNS address prefix byte (fc00::/8 = 0xFC in first byte)
inline constexpr uint8_t CJDNS_NET_BYTE = 0xFC;

//! CJDNS address size (same as IPv6: 16 bytes)
inline constexpr size_t CJDNS_ADDR_SIZE = 16;

//! CJDNS public key size (Curve25519)
inline constexpr size_t CJDNS_PUBKEY_SIZE = 32;

//! Default CJDNS admin port (cjdns daemon)
inline constexpr uint16_t CJDNS_DEFAULT_ADMIN_PORT = 11234;

// ============================================================================
// CJDNS Address Validation
// ============================================================================

/**
 * Check if raw IPv6 bytes represent a CJDNS address.
 *
 * CJDNS uses the fc00::/8 range, which is reserved for Unique Local Addresses
 * (ULA) in IPv6. The CJDNS address is the first 16 bytes of the double
 * SHA-512 hash of the node's public key.
 *
 * @param ipv6 16-byte IPv6 address to check
 * @return true if the address is in the fc00::/8 range
 */
[[nodiscard]] bool IsCJDNSAddress(const std::array<uint8_t, 16>& ipv6);

/**
 * Check if a CNetAddr is a CJDNS address.
 *
 * This checks both the network type and the address prefix.
 *
 * @param addr Network address to check
 * @return true if this is a CJDNS address
 */
[[nodiscard]] bool IsCJDNSAddress(const CNetAddr& addr);

/**
 * Check if a string represents a CJDNS address.
 *
 * Parses the string as IPv6 and checks if it's in fc00::/8.
 *
 * @param str Address string (e.g., "fc00:1234:5678:...")
 * @return true if the string parses as a valid CJDNS address
 */
[[nodiscard]] bool IsCJDNSAddress(const std::string& str);

/**
 * Validate that a CJDNS address is properly formatted.
 *
 * Checks:
 * - Address is in fc00::/8 range
 * - Address is not all zeros (except prefix)
 * - Address is not fc00::1 (reserved)
 *
 * @param addr Address to validate
 * @return true if the address is a valid CJDNS address
 */
[[nodiscard]] bool IsValidCJDNSAddress(const CNetAddr& addr);

// ============================================================================
// CJDNS Address Creation
// ============================================================================

/**
 * Create a CNetAddr from CJDNS IPv6 bytes.
 *
 * This properly sets the network type to CJDNS if the address
 * is in the fc00::/8 range, otherwise returns std::nullopt.
 *
 * @param ipv6 16-byte address
 * @return CNetAddr with CJDNS network type, or nullopt if not CJDNS
 */
[[nodiscard]] std::optional<CNetAddr> CreateCJDNSAddress(const std::array<uint8_t, 16>& ipv6);

/**
 * Create a CService from a CJDNS address string with port.
 *
 * @param str Address string (e.g., "[fc00:...]:2210" or "fc00:...:2210")
 * @param defaultPort Default port if not specified in string
 * @return CService with CJDNS network type, or nullopt if parsing fails
 */
[[nodiscard]] std::optional<CService> CreateCJDNSService(const std::string& str, uint16_t defaultPort);

// ============================================================================
// CJDNS Network Detection
// ============================================================================

/**
 * Convert an IPv6 address to CJDNS if it's in the fc00::/8 range.
 *
 * If the address has the CJDNS prefix but is marked as IPV6,
 * creates a new CNetAddr with CJDNS network type.
 *
 * @param addr Input address (may be IPv6 or already CJDNS)
 * @return Address with correct network type (CJDNS if applicable)
 */
[[nodiscard]] CNetAddr ConvertToCJDNSIfApplicable(const CNetAddr& addr);

/**
 * Convert an IPv6 service to CJDNS if applicable.
 *
 * Same as ConvertToCJDNSIfApplicable but preserves port information.
 *
 * @param service Input service
 * @return Service with correct network type
 */
[[nodiscard]] CService ConvertToCJDNSIfApplicable(const CService& service);

// ============================================================================
// CJDNS Reachability
// ============================================================================

/**
 * Check if CJDNS is likely available on this system.
 *
 * This checks for the cjdns admin interface by attempting to
 * detect common signs of a running cjdns daemon:
 * - Checks for fc::/8 addresses on local interfaces
 * - Does NOT attempt network connections
 *
 * @return true if CJDNS appears to be available
 */
[[nodiscard]] bool IsCJDNSAvailable();

/**
 * Check if we can route to CJDNS addresses.
 *
 * An address is reachable if:
 * 1. CJDNS is in the reachable networks list
 * 2. The local system has a CJDNS address
 *
 * @return true if CJDNS routing is available
 */
[[nodiscard]] bool IsCJDNSReachable();

// ============================================================================
// CJDNS Address Properties
// ============================================================================

/**
 * CJDNS addresses are self-certifying - the address is derived from
 * the node's public key. This means:
 *
 * 1. Address = first 16 bytes of SHA512(SHA512(pubkey))
 * 2. The address cannot be forged without the private key
 * 3. We can't extract the full public key from the address
 *    (only a truncated hash)
 *
 * The public key would be needed to verify signatures, but INTcoin
 * uses its own Dilithium5 signatures rather than CJDNS crypto.
 */

/**
 * Get the truncated public key hash from a CJDNS address.
 *
 * Returns the 16-byte address itself, which is the first half
 * of double-SHA512(pubkey). This is useful for logging/display
 * but cannot be used to recover the actual public key.
 *
 * @param addr CJDNS address
 * @return 16-byte truncated hash, or empty array if not CJDNS
 */
[[nodiscard]] std::array<uint8_t, 16> GetCJDNSPubkeyHash(const CNetAddr& addr);

/**
 * Get a human-readable string for a CJDNS address.
 *
 * Returns the standard IPv6 representation.
 *
 * @param addr CJDNS address
 * @return IPv6 string representation
 */
[[nodiscard]] std::string CJDNSAddressToString(const CNetAddr& addr);

// ============================================================================
// CJDNS Network Group
// ============================================================================

/**
 * Get network group identifier for a CJDNS address.
 *
 * All CJDNS addresses are placed in a single group since:
 * 1. CJDNS is an overlay network with its own routing
 * 2. Geographic/AS diversity doesn't apply
 * 3. We want to limit total CJDNS connections for eclipse resistance
 *
 * @param addr CJDNS address (ignored, all share same group)
 * @return Group identifier for CJDNS (always the same value)
 */
[[nodiscard]] uint64_t GetCJDNSNetworkGroup(const CNetAddr& addr);

// ============================================================================
// CJDNS Socket Integration
// ============================================================================

/**
 * Check if a socket family is suitable for CJDNS.
 *
 * CJDNS uses standard IPv6 sockets (AF_INET6).
 *
 * @param family Socket address family
 * @return true if family can be used for CJDNS
 */
[[nodiscard]] constexpr bool IsCJDNSSocketFamily(int family) {
    return family == AF_INET6;
}

/**
 * Get the socket address family for CJDNS.
 *
 * @return AF_INET6 (CJDNS uses IPv6 sockets)
 */
[[nodiscard]] constexpr int GetCJDNSSocketFamily() {
    return AF_INET6;
}

/**
 * Can we bind to a CJDNS address?
 *
 * Checks if the address is a valid CJDNS address and if CJDNS
 * is available on the system.
 *
 * @param addr Address to check
 * @return true if we can bind to this CJDNS address
 */
[[nodiscard]] bool CanBindCJDNS(const CNetAddr& addr);

} // namespace net

#endif // INTCOIN_NET_CJDNS_H
