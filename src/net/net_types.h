// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_NET_TYPES_H
#define INTCOIN_NET_TYPES_H

#include <cstdint>
#include <map>
#include <string>

namespace net {

class CSubNet;

} // namespace net

namespace util {
class JSONValue;
}

namespace net {

/**
 * Ban entry for JSON persistence (banlist.json).
 *
 * This class provides version-tracked serialization compatible with
 * the JSON-based ban database format. For in-memory usage with binary
 * serialization, see BanEntry in banman.h.
 */
class CBanEntry
{
public:
    static constexpr int CURRENT_VERSION{1};

    int nVersion{CBanEntry::CURRENT_VERSION};
    int64_t nCreateTime{0};
    int64_t nBanUntil{0};
    std::string banReason;  // String reason for JSON compatibility

    CBanEntry() = default;

    explicit CBanEntry(int64_t nCreateTimeIn)
        : nCreateTime{nCreateTimeIn} {}

    CBanEntry(int64_t nCreateTimeIn, int64_t nBanUntilIn, const std::string& reason = "")
        : nCreateTime{nCreateTimeIn}, nBanUntil{nBanUntilIn}, banReason{reason} {}

    /**
     * Create a ban entry from JSON.
     * @param[in] json A JSON representation of a ban entry, as created by `ToJson()`.
     * @throw std::runtime_error if the JSON does not have the expected fields.
     */
    explicit CBanEntry(const util::JSONValue& json);

    /**
     * Generate a JSON representation of this ban entry.
     * @return JSON suitable for passing to the `CBanEntry(const util::JSONValue&)` constructor.
     */
    util::JSONValue ToJson() const;

    /**
     * Check if ban has expired.
     * @param now Current Unix timestamp
     * @return true if expired
     */
    bool IsExpired(int64_t now) const {
        if (nBanUntil == 0) return false;  // Permanent ban
        return now >= nBanUntil;
    }
};

/**
 * Map of subnets to ban entries.
 */
using banmap_t = std::map<CSubNet, CBanEntry>;

/**
 * Convert a `banmap_t` object to a JSON array.
 * @param[in] bans Bans list to convert.
 * @return a JSON array, similar to the one returned by the `listbanned` RPC.
 *         Suitable for passing to `BanMapFromJson()`.
 */
util::JSONValue BanMapToJson(const banmap_t& bans);

/**
 * Convert a JSON array to a `banmap_t` object.
 * @param[in] bans_json JSON to convert, must be as returned by `BanMapToJson()`.
 * @param[out] bans Bans list to create from the JSON.
 * @throws std::runtime_error if the JSON does not have the expected fields or
 *         they contain unparsable values.
 */
void BanMapFromJson(const util::JSONValue& bans_json, banmap_t& bans);

} // namespace net

#endif // INTCOIN_NET_TYPES_H
