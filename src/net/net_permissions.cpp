// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <net/net_permissions.h>

#include <sstream>
#include <string>

namespace net {

const std::vector<std::string> NET_PERMISSIONS_DOC{
    "bloomfilter (allow requesting BIP37 filtered blocks and transactions)",
    "noban (do not ban for misbehavior; implies download)",
    "forcerelay (relay transactions that are already in the mempool; implies relay)",
    "relay (relay even in -blocksonly mode, and unlimited transaction announcements)",
    "mempool (allow requesting BIP35 mempool contents)",
    "download (allow getheaders during IBD, no disconnect after maxuploadtarget limit)",
    "addr (responses to GETADDR avoid hitting the cache and contain random records with the most up-to-date info)"
};

namespace {

/**
 * Parse permission flags from a string.
 *
 * Format: "perm1,perm2@xxxxxx"
 *
 * If '@' is not found, the caller should apply implicit permissions.
 * Otherwise, permissions are parsed from the comma-separated list before '@'.
 *
 * @param str The input string to parse
 * @param output The parsed flags (out)
 * @param output_connection_direction Optional pointer to store connection direction
 *                                    (nullptr for whitebind which is always inbound)
 * @param offset Number of characters consumed from str (out)
 * @param error Error message on failure (out)
 * @return true on success, false on parse error
 */
bool TryParsePermissionFlags(const std::string& str, NetPermissionFlags& output,
                             ConnectionDirection* output_connection_direction,
                             size_t& offset, std::string& error) {
    NetPermissionFlags flags = NetPermissionFlags::None;
    bool has_in = false;
    bool has_out = false;

    const auto atSeparator = str.find('@');

    // If '@' is not found (ie, "xxxxx"), the caller should apply implicit permissions
    if (atSeparator == std::string::npos) {
        NetPermissions::AddFlag(flags, NetPermissionFlags::Implicit);
        offset = 0;
    }
    // Else (ie, "perm1,perm2@xxxxx"), enumerate permissions by splitting by ','
    else {
        offset = 0;
        // permissions == perm1,perm2
        const auto permissions = str.substr(0, atSeparator);

        while (offset < permissions.length()) {
            const auto commaSeparator = permissions.find(',', offset);
            const auto len = (commaSeparator == std::string::npos)
                             ? (permissions.length() - offset)
                             : (commaSeparator - offset);
            // permission == perm1
            const auto permission = permissions.substr(offset, len);
            offset += len;  // We read "perm1"
            if (commaSeparator != std::string::npos) {
                offset++;  // We read ","
            }

            if (permission == "bloomfilter" || permission == "bloom") {
                NetPermissions::AddFlag(flags, NetPermissionFlags::BloomFilter);
            } else if (permission == "noban") {
                NetPermissions::AddFlag(flags, NetPermissionFlags::NoBan);
            } else if (permission == "forcerelay") {
                NetPermissions::AddFlag(flags, NetPermissionFlags::ForceRelay);
            } else if (permission == "mempool") {
                NetPermissions::AddFlag(flags, NetPermissionFlags::Mempool);
            } else if (permission == "download") {
                NetPermissions::AddFlag(flags, NetPermissionFlags::Download);
            } else if (permission == "all") {
                NetPermissions::AddFlag(flags, NetPermissionFlags::All);
            } else if (permission == "relay") {
                NetPermissions::AddFlag(flags, NetPermissionFlags::Relay);
            } else if (permission == "addr") {
                NetPermissions::AddFlag(flags, NetPermissionFlags::Addr);
            } else if (permission == "in") {
                has_in = true;
            } else if (permission == "out") {
                if (output_connection_direction == nullptr) {
                    // Only NetWhitebindPermissions() should pass a nullptr
                    error = "whitebind may only be used for incoming connections (\"out\" was passed)";
                    return false;
                }
                has_out = true;
            } else if (permission.length() == 0) {
                // Allow empty entries (e.g., "relay,,noban@...")
            } else {
                error = "Invalid P2P permission: '" + permission + "'";
                return false;
            }
        }
        offset++;  // Skip '@'
    }

    // Determine connection direction
    ConnectionDirection direction;
    if (has_in && has_out) {
        direction = ConnectionDirection::Both;
    } else if (has_out) {
        direction = ConnectionDirection::Out;
    } else {
        // By default, whitelist only applies to incoming connections
        direction = ConnectionDirection::In;
    }

    // If only direction was set with no actual permissions, that's an error
    if ((has_in || has_out) && flags == NetPermissionFlags::None) {
        error = "Only direction was set, no permissions: '" + str + "'";
        return false;
    }

    output = flags;
    if (output_connection_direction != nullptr) {
        *output_connection_direction = direction;
    }
    error.clear();
    return true;
}

/**
 * Look up and resolve a network address string.
 *
 * @param str The address string (IPv4, IPv6, or hostname)
 * @param defaultPort Port to use if none specified (0 = require explicit port)
 * @param fAllowLookup Whether DNS lookups are allowed
 * @param service Output service address
 * @return true on success
 */
bool Lookup(const std::string& str, uint16_t defaultPort, bool fAllowLookup, CService& service) {
    // Try to parse as address:port
    service = CService(str, defaultPort);

    // Check if parsing succeeded
    if (service.IsValid()) {
        return true;
    }

    // If we allow DNS lookup and have a hostname, try resolving it
    // For now, just require explicit IP addresses
    (void)fAllowLookup;

    return false;
}

/**
 * Parse a subnet string (local helper).
 *
 * @param str The subnet string (e.g., "192.168.1.0/24" or single IP)
 * @return The parsed subnet, or invalid subnet on error
 */
CSubNet ParseSubnetString(const std::string& str) {
    CSubNet subnet;

    // First, check if it contains a '/' for CIDR notation
    size_t slash = str.find('/');
    if (slash != std::string::npos) {
        // Parse as CIDR
        if (subnet.SetFromString(str)) {
            return subnet;
        }
        return CSubNet();  // Invalid
    }

    // No slash - try to parse as a single address
    // SetFromString handles this case by filling netmask with 0xff
    if (subnet.SetFromString(str)) {
        return subnet;
    }

    return CSubNet();  // Invalid
}

} // anonymous namespace

std::vector<std::string> NetPermissions::ToStrings(NetPermissionFlags flags) {
    std::vector<std::string> strings;

    if (HasFlag(flags, NetPermissionFlags::BloomFilter)) {
        strings.emplace_back("bloomfilter");
    }
    if (HasFlag(flags, NetPermissionFlags::NoBan)) {
        strings.emplace_back("noban");
    }
    if (HasFlag(flags, NetPermissionFlags::ForceRelay)) {
        strings.emplace_back("forcerelay");
    }
    if (HasFlag(flags, NetPermissionFlags::Relay)) {
        strings.emplace_back("relay");
    }
    if (HasFlag(flags, NetPermissionFlags::Mempool)) {
        strings.emplace_back("mempool");
    }
    if (HasFlag(flags, NetPermissionFlags::Download)) {
        strings.emplace_back("download");
    }
    if (HasFlag(flags, NetPermissionFlags::Addr)) {
        strings.emplace_back("addr");
    }

    return strings;
}

bool NetWhitebindPermissions::TryParse(const std::string& str, NetWhitebindPermissions& output,
                                       std::string& error) {
    NetPermissionFlags flags;
    size_t offset;

    // Parse permission flags - whitebind is always for incoming connections
    if (!TryParsePermissionFlags(str, flags, /*output_connection_direction=*/nullptr, offset, error)) {
        return false;
    }

    // Parse the bind address
    const std::string strBind = str.substr(offset);
    CService addrBind;

    if (!Lookup(strBind, 0, false, addrBind)) {
        error = "Cannot resolve -whitebind address: '" + strBind + "'";
        return false;
    }

    if (addrBind.GetPort() == 0) {
        error = "Need to specify a port with -whitebind: '" + strBind + "'";
        return false;
    }

    output.m_flags = flags;
    output.m_service = addrBind;
    error.clear();
    return true;
}

bool NetWhitelistPermissions::TryParse(const std::string& str, NetWhitelistPermissions& output,
                                       ConnectionDirection& output_connection_direction,
                                       std::string& error) {
    NetPermissionFlags flags;
    size_t offset;

    // Parse permission flags with connection direction support
    if (!TryParsePermissionFlags(str, flags, &output_connection_direction, offset, error)) {
        return false;
    }

    // Parse the subnet
    const std::string net = str.substr(offset);
    const CSubNet subnet = ParseSubnetString(net);

    if (!subnet.IsValid()) {
        error = "Invalid netmask specified in -whitelist: '" + net + "'";
        return false;
    }

    output.m_flags = flags;
    output.m_subnet = subnet;
    error.clear();
    return true;
}

} // namespace net
