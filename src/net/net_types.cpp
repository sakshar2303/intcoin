// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <net/net_types.h>

#include <net/netaddress.h>
#include <util/json.h>

#include <stdexcept>

namespace net {

// JSON keys for ban entry serialization
static const char* BANMAN_JSON_VERSION_KEY = "version";
static const char* BANMAN_JSON_ADDR_KEY = "address";
static const char* BANMAN_JSON_CREATED_KEY = "ban_created";
static const char* BANMAN_JSON_UNTIL_KEY = "banned_until";
static const char* BANMAN_JSON_REASON_KEY = "ban_reason";

CBanEntry::CBanEntry(const util::JSONValue& json)
{
    if (!json.isObject()) {
        throw std::runtime_error("CBanEntry: expected JSON object");
    }

    if (!json.hasKey(BANMAN_JSON_VERSION_KEY)) {
        throw std::runtime_error("CBanEntry: missing version field");
    }
    nVersion = static_cast<int>(json[BANMAN_JSON_VERSION_KEY].getInt());

    if (!json.hasKey(BANMAN_JSON_CREATED_KEY)) {
        throw std::runtime_error("CBanEntry: missing ban_created field");
    }
    nCreateTime = json[BANMAN_JSON_CREATED_KEY].getInt();

    if (!json.hasKey(BANMAN_JSON_UNTIL_KEY)) {
        throw std::runtime_error("CBanEntry: missing banned_until field");
    }
    nBanUntil = json[BANMAN_JSON_UNTIL_KEY].getInt();

    // Ban reason is optional for backward compatibility
    if (json.hasKey(BANMAN_JSON_REASON_KEY) && json[BANMAN_JSON_REASON_KEY].isString()) {
        banReason = json[BANMAN_JSON_REASON_KEY].getString();
    }
}

util::JSONValue CBanEntry::ToJson() const
{
    util::JSONObject obj;
    obj.emplace_back(BANMAN_JSON_VERSION_KEY, static_cast<int64_t>(nVersion));
    obj.emplace_back(BANMAN_JSON_CREATED_KEY, nCreateTime);
    obj.emplace_back(BANMAN_JSON_UNTIL_KEY, nBanUntil);
    if (!banReason.empty()) {
        obj.emplace_back(BANMAN_JSON_REASON_KEY, banReason);
    }
    return util::JSONValue(std::move(obj));
}

util::JSONValue BanMapToJson(const banmap_t& bans)
{
    util::JSONArray arr;
    for (const auto& [subnet, entry] : bans) {
        util::JSONValue entryJson = entry.ToJson();
        // Add the address to the entry
        entryJson[BANMAN_JSON_ADDR_KEY] = subnet.ToString();
        arr.push_back(std::move(entryJson));
    }
    return util::JSONValue(std::move(arr));
}

void BanMapFromJson(const util::JSONValue& bans_json, banmap_t& bans)
{
    if (!bans_json.isArray()) {
        throw std::runtime_error("BanMapFromJson: expected JSON array");
    }

    for (const auto& entryJson : bans_json.getArray()) {
        if (!entryJson.isObject()) {
            continue;  // Skip invalid entries
        }

        // Check version
        if (!entryJson.hasKey(BANMAN_JSON_VERSION_KEY)) {
            continue;
        }
        int version = static_cast<int>(entryJson[BANMAN_JSON_VERSION_KEY].getInt());
        if (version != CBanEntry::CURRENT_VERSION) {
            // Skip entries with unknown version
            continue;
        }

        // Parse address
        if (!entryJson.hasKey(BANMAN_JSON_ADDR_KEY)) {
            continue;
        }
        std::string addrStr = entryJson[BANMAN_JSON_ADDR_KEY].getString();

        CSubNet subnet;
        if (!subnet.SetFromString(addrStr)) {
            // Try as a plain address (will create /32 or /128 subnet)
            CNetAddr addr;
            if (addr.SetFromString(addrStr)) {
                subnet = CSubNet(addr, addr.IsIPv4() ? 32 : 128);
            } else {
                // Skip unparseable addresses
                continue;
            }
        }

        if (!subnet.IsValid()) {
            continue;
        }

        // Create ban entry
        try {
            CBanEntry entry(entryJson);
            bans.insert_or_assign(subnet, std::move(entry));
        } catch (const std::exception&) {
            // Skip entries that fail to parse
            continue;
        }
    }
}

} // namespace net
