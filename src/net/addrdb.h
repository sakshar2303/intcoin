// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_NET_ADDRDB_H
#define INTCOIN_NET_ADDRDB_H

#include <net/netaddress.h>
#include <version.h>

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace net {

// Forward declarations
class AddrMan;
class BanMan;
struct BanEntry;

/**
 * Banlist type: subnet to ban entry mapping.
 */
using banmap_t = std::map<CSubNet, BanEntry>;

/**
 * Access to the banlist database (banlist.json).
 *
 * The banlist is stored in JSON format for human readability and
 * easy debugging. Each entry contains the subnet, ban time, and reason.
 *
 * Thread Safety: Not thread-safe. Caller must synchronize access.
 */
class CBanDB {
public:
    /**
     * Create banlist database handler.
     *
     * @param ban_list_path Path without extension (will use .json)
     */
    explicit CBanDB(const std::filesystem::path& ban_list_path);

    /**
     * Write bans to JSON file.
     *
     * @param banSet Map of subnets to ban entries
     * @return true on success
     */
    bool Write(const banmap_t& banSet);

    /**
     * Read bans from JSON file.
     *
     * @param[out] banSet Loaded ban entries (undefined on failure)
     * @return true on success
     */
    bool Read(banmap_t& banSet);

private:
    /**
     * JSON key under which ban data is stored.
     */
    static constexpr const char* JSON_KEY = "banned_nets";

    std::filesystem::path m_banlist_json;
};

/**
 * Dump peer addresses to peers.dat file.
 *
 * Uses atomic write (temp file + rename) to prevent corruption.
 * Format: [magic bytes][addrman data][checksum]
 *
 * @param datadir Data directory path
 * @param addr Address manager to serialize
 * @return true on success
 */
bool DumpPeerAddresses(const std::filesystem::path& datadir, const AddrMan& addr);

/**
 * Load peer addresses from peers.dat file.
 *
 * @param datadir Data directory path
 * @param addr Address manager to populate
 * @param[out] error Error message on failure
 * @return true on success
 */
bool LoadAddrman(const std::filesystem::path& datadir, AddrMan& addr, std::string& error);

/**
 * Dump anchor peer addresses on shutdown.
 *
 * Anchors are last known outgoing block-relay-only peers that are
 * tried to re-connect to on startup. This provides resistance against
 * eclipse attacks by maintaining connections to known-good peers.
 *
 * Format: [magic bytes][address count][addresses][checksum]
 *
 * @param anchors_db_path Full path to anchors.dat
 * @param anchors Addresses to save
 */
void DumpAnchors(const std::filesystem::path& anchors_db_path,
                 const std::vector<CAddress>& anchors);

/**
 * Read anchor peer addresses on startup.
 *
 * The anchors.dat file is deleted after reading to prevent reuse
 * of stale anchor connections after an unclean shutdown, which
 * could lead to exploitation of the anchor peer policy.
 *
 * @param anchors_db_path Full path to anchors.dat
 * @return Loaded addresses (empty on error)
 */
std::vector<CAddress> ReadAnchors(const std::filesystem::path& anchors_db_path);

// Address database format version is defined in version.h
constexpr uint32_t ADDRDB_FORMAT_VERSION = version::ADDRDB_FORMAT_VERSION;

/**
 * Maximum size for address database files (32 MB).
 */
constexpr size_t MAX_ADDRDB_SIZE = 32 * 1024 * 1024;

} // namespace net

#endif // INTCOIN_NET_ADDRDB_H
