// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <rpc/net.h>
#include <net/addrman.h>
#include <net/banman.h>

#include <ctime>

namespace rpc {

// Global connection manager pointer (set during init)
static net::ConnectionManager* g_connman = nullptr;
static net::BanMan* g_banman = nullptr;
static net::AddrMan* g_addrman = nullptr;

void SetConnectionManager(net::ConnectionManager* connman)
{
    g_connman = connman;
}

void SetBanManager(net::BanMan* banman)
{
    g_banman = banman;
}

void SetAddrManager(net::AddrMan* addrman)
{
    g_addrman = addrman;
}

static net::AddrMan& GetAddrman()
{
    if (!g_addrman) {
        throw JSONRPCError(RPCErrorCode::CLIENT_P2P_DISABLED, "Address management is disabled");
    }
    return *g_addrman;
}

static net::BanMan& GetBanman()
{
    if (!g_banman) {
        throw JSONRPCError(RPCErrorCode::CLIENT_P2P_DISABLED, "Ban management is disabled");
    }
    return *g_banman;
}

static net::ConnectionManager& GetConnman()
{
    if (!g_connman) {
        throw JSONRPCError(RPCErrorCode::CLIENT_P2P_DISABLED, "P2P networking is disabled");
    }
    return *g_connman;
}

// ============================================================================
// getnetworkinfo
// ============================================================================

JSONValue getnetworkinfo(const JSONRPCRequest& request)
{
    JSONObject result;

    result.emplace_back("version", JSONValue{10000});  // 1.00.00
    result.emplace_back("subversion", JSONValue{"/INTcoin:1.0.0/"});
    result.emplace_back("protocolversion", JSONValue{70016});

    if (g_connman) {
        auto stats = g_connman->GetStats();
        result.emplace_back("connections", JSONValue{static_cast<int64_t>(stats.nPeers)});
        result.emplace_back("connections_in", JSONValue{static_cast<int64_t>(stats.nInbound)});
        result.emplace_back("connections_out", JSONValue{static_cast<int64_t>(stats.nOutbound)});
    } else {
        result.emplace_back("connections", JSONValue{0});
        result.emplace_back("connections_in", JSONValue{0});
        result.emplace_back("connections_out", JSONValue{0});
    }

    result.emplace_back("networkactive", JSONValue{g_connman != nullptr});
    result.emplace_back("localservices", JSONValue{"0000000000000009"});
    result.emplace_back("localservicesnames", JSONValue{JSONArray{JSONValue{"NETWORK"}, JSONValue{"PQ"}}});
    result.emplace_back("localrelay", JSONValue{true});
    result.emplace_back("timeoffset", JSONValue{0});

    // Networks
    JSONArray networks;
    {
        JSONObject ipv4;
        ipv4.emplace_back("name", JSONValue{"ipv4"});
        ipv4.emplace_back("limited", JSONValue{false});
        ipv4.emplace_back("reachable", JSONValue{true});
        networks.push_back(JSONValue{std::move(ipv4)});
    }
    {
        JSONObject ipv6;
        ipv6.emplace_back("name", JSONValue{"ipv6"});
        ipv6.emplace_back("limited", JSONValue{false});
        ipv6.emplace_back("reachable", JSONValue{true});
        networks.push_back(JSONValue{std::move(ipv6)});
    }
    result.emplace_back("networks", JSONValue{std::move(networks)});

    result.emplace_back("relayfee", JSONValue{0.00001});
    result.emplace_back("incrementalfee", JSONValue{0.00001});
    result.emplace_back("warnings", JSONValue{""});

    return JSONValue{std::move(result)};
}

// ============================================================================
// getpeerinfo
// ============================================================================

JSONValue getpeerinfo(const JSONRPCRequest& request)
{
    auto& connman = GetConnman();

    JSONArray result;
    auto peerIds = connman.GetPeerIds();

    for (net::PeerId id : peerIds) {
        auto* peer = connman.GetPeer(id);
        if (!peer) continue;

        const auto& stats = peer->GetStats();

        JSONObject peerObj;
        peerObj.emplace_back("id", JSONValue{static_cast<int64_t>(id)});
        peerObj.emplace_back("addr", JSONValue{peer->GetAddress().ToString()});
        peerObj.emplace_back("services", JSONValue{std::to_string(stats.nServices)});
        peerObj.emplace_back("relaytxes", JSONValue{stats.fRelay});
        peerObj.emplace_back("lastsend", JSONValue{stats.nLastSend});
        peerObj.emplace_back("lastrecv", JSONValue{stats.nLastRecv});
        peerObj.emplace_back("bytessent", JSONValue{static_cast<int64_t>(stats.nBytesSent)});
        peerObj.emplace_back("bytesrecv", JSONValue{static_cast<int64_t>(stats.nBytesRecv)});
        peerObj.emplace_back("conntime", JSONValue{stats.nConnectTime});
        peerObj.emplace_back("pingtime", JSONValue{static_cast<double>(stats.nPingTime) / 1000000.0});
        peerObj.emplace_back("minping", JSONValue{static_cast<double>(stats.nMinPingTime) / 1000000.0});
        peerObj.emplace_back("version", JSONValue{stats.nVersion});
        peerObj.emplace_back("subver", JSONValue{stats.strSubVer});
        peerObj.emplace_back("inbound", JSONValue{peer->IsInbound()});
        peerObj.emplace_back("startingheight", JSONValue{stats.nStartingHeight});
        peerObj.emplace_back("banscore", JSONValue{0});

        // Transport info
        peerObj.emplace_back("transport_protocol_type", JSONValue{
            peer->GetTransportVersion() == net::TransportVersion::V2 ? "v2" : "v1"
        });

        result.push_back(JSONValue{std::move(peerObj)});
    }

    return JSONValue{std::move(result)};
}

// ============================================================================
// getconnectioncount
// ============================================================================

JSONValue getconnectioncount(const JSONRPCRequest& request)
{
    auto& connman = GetConnman();
    return JSONValue{static_cast<int64_t>(connman.GetPeerCount())};
}

// ============================================================================
// ping
// ============================================================================

JSONValue ping(const JSONRPCRequest& request)
{
    // Send a ping to all peers
    // In a real implementation, this would send ping messages
    return JSONValue{nullptr};
}

// ============================================================================
// addnode
// ============================================================================

JSONValue addnode(const JSONRPCRequest& request)
{
    if (request.paramCount() < 2) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "addnode \"node\" \"add|remove|onetry\"");
    }

    if (!request.getParam(0).isString() || !request.getParam(1).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid parameters");
    }

    std::string node = request.getParam(0).getString();
    std::string command = request.getParam(1).getString();

    auto& connman = GetConnman();

    if (command == "onetry") {
        // Try to connect once
        net::CService addr(node, connman.GetListenPort());
        if (!addr.IsValid()) {
            throw JSONRPCError(RPCErrorCode::CLIENT_INVALID_IP_OR_SUBNET, "Invalid node address");
        }
        connman.Connect(addr);
    } else if (command == "add") {
        // Add to persistent connection list
        if (!connman.AddNode(node)) {
            throw JSONRPCError(RPCErrorCode::CLIENT_NODE_ALREADY_ADDED, "Node already added");
        }
    } else if (command == "remove") {
        // Remove from persistent connection list
        if (!connman.RemoveNode(node)) {
            throw JSONRPCError(RPCErrorCode::CLIENT_NODE_NOT_ADDED, "Node not found in added nodes");
        }
    } else {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid command");
    }

    return JSONValue{nullptr};
}

// ============================================================================
// disconnectnode
// ============================================================================

JSONValue disconnectnode(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "disconnectnode requires address or nodeid");
    }

    auto& connman = GetConnman();

    if (request.getParam(0).isString()) {
        // Disconnect by address
        std::string addr = request.getParam(0).getString();
        // Find peer by address and disconnect
        auto peerIds = connman.GetPeerIds();
        for (net::PeerId id : peerIds) {
            auto* peer = connman.GetPeer(id);
            if (peer && peer->GetAddress().ToString() == addr) {
                connman.Disconnect(id);
                return JSONValue{nullptr};
            }
        }
        throw JSONRPCError(RPCErrorCode::CLIENT_NODE_NOT_CONNECTED, "Node not found");
    } else if (request.getParam(0).isInt()) {
        // Disconnect by peer ID
        net::PeerId id = static_cast<net::PeerId>(request.getParam(0).getInt());
        if (!connman.GetPeer(id)) {
            throw JSONRPCError(RPCErrorCode::CLIENT_NODE_NOT_CONNECTED, "Node not found");
        }
        connman.Disconnect(id);
    } else {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid parameter type");
    }

    return JSONValue{nullptr};
}

// ============================================================================
// getaddednodeinfo
// ============================================================================

JSONValue getaddednodeinfo(const JSONRPCRequest& request)
{
    auto& connman = GetConnman();

    JSONArray result;
    auto addedNodes = connman.GetAddedNodes();

    for (const auto& addr : addedNodes) {
        JSONObject nodeObj;
        nodeObj.emplace_back("addednode", JSONValue{addr});

        // Check if connected
        bool connected = false;
        auto peerIds = connman.GetPeerIds();
        for (net::PeerId id : peerIds) {
            auto* peer = connman.GetPeer(id);
            if (peer) {
                std::string peerAddr = peer->GetAddress().ToString();
                // Check if address matches (may need port normalization)
                if (peerAddr == addr || peerAddr.find(addr) == 0) {
                    connected = true;
                    break;
                }
            }
        }

        nodeObj.emplace_back("connected", JSONValue{connected});

        // Addresses array (for compatibility with standard RPC format)
        JSONArray addresses;
        if (connected) {
            JSONObject addrInfo;
            addrInfo.emplace_back("address", JSONValue{addr});
            addrInfo.emplace_back("connected", JSONValue{"outbound"});
            addresses.push_back(JSONValue{std::move(addrInfo)});
        }
        nodeObj.emplace_back("addresses", JSONValue{std::move(addresses)});

        result.push_back(JSONValue{std::move(nodeObj)});
    }

    return JSONValue{std::move(result)};
}

// ============================================================================
// getnettotals
// ============================================================================

JSONValue getnettotals(const JSONRPCRequest& request)
{
    auto& connman = GetConnman();
    auto stats = connman.GetStats();

    JSONObject result;
    result.emplace_back("totalbytesrecv", JSONValue{static_cast<int64_t>(stats.nTotalBytesRecv)});
    result.emplace_back("totalbytessent", JSONValue{static_cast<int64_t>(stats.nTotalBytesSent)});
    result.emplace_back("timemillis", JSONValue{stats.nStartTime * 1000});

    return JSONValue{std::move(result)};
}

// ============================================================================
// Ban management
// ============================================================================

JSONValue setban(const JSONRPCRequest& request)
{
    if (request.paramCount() < 2) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
            "setban \"subnet\" \"add|remove\" (bantime) (absolute)\n"
            "Arguments:\n"
            "1. subnet    (string, required) IP/subnet to ban\n"
            "2. command   (string, required) 'add' to ban, 'remove' to unban\n"
            "3. bantime   (numeric, optional) seconds (default: 86400 for add)\n"
            "4. absolute  (bool, optional) if true, bantime is absolute time");
    }

    // Get parameters - handle both string and other types gracefully
    std::string subnetStr;
    std::string command;

    const auto& param0 = request.getParam(0);
    const auto& param1 = request.getParam(1);

    if (param0.isString()) {
        subnetStr = param0.getString();
    } else if (param0.isInt()) {
        // Handle case where CLI parses as number
        subnetStr = std::to_string(param0.getInt());
    } else {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
            "Invalid subnet parameter - expected string");
    }

    if (param1.isString()) {
        command = param1.getString();
    } else {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
            "Invalid command parameter - expected string");
    }

    auto& banman = GetBanman();

    // Parse subnet or address
    net::CSubNet subnet;
    net::CNetAddr addr;
    bool isSubnet = false;

    // Check if it contains a slash (subnet notation)
    if (subnetStr.find('/') != std::string::npos) {
        if (!subnet.SetFromString(subnetStr)) {
            throw JSONRPCError(RPCErrorCode::CLIENT_INVALID_IP_OR_SUBNET, "Invalid subnet");
        }
        isSubnet = true;
    } else {
        if (!addr.SetFromString(subnetStr)) {
            throw JSONRPCError(RPCErrorCode::CLIENT_INVALID_IP_OR_SUBNET, "Invalid IP address");
        }
        // Convert single address to /32 (IPv4) or /128 (IPv6) subnet
        uint8_t prefix = addr.IsIPv4() ? 32 : 128;
        subnet = net::CSubNet(addr, prefix);
    }

    if (command == "add") {
        // Get optional ban duration
        int64_t banTime = net::DEFAULT_MANUAL_BANTIME;  // 1 year default
        bool absolute = false;

        if (request.paramCount() > 2 && request.getParam(2).isInt()) {
            banTime = request.getParam(2).getInt();
        }
        if (request.paramCount() > 3 && request.getParam(3).isBool()) {
            absolute = request.getParam(3).getBool();
        }

        // Calculate duration
        int64_t duration;
        if (absolute) {
            // banTime is absolute unix timestamp
            int64_t now = std::time(nullptr);
            duration = banTime - now;
            if (duration <= 0) {
                throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Ban time is in the past");
            }
        } else {
            duration = banTime;
        }

        if (isSubnet) {
            banman.Ban(subnet, net::BanReason::MANUAL, duration);
        } else {
            banman.Ban(addr, net::BanReason::MANUAL, duration);
        }

        // Disconnect any peers in the banned subnet
        if (g_connman) {
            auto peerIds = g_connman->GetPeerIds();
            for (net::PeerId id : peerIds) {
                auto* peer = g_connman->GetPeer(id);
                if (peer && banman.IsBanned(peer->GetAddress())) {
                    g_connman->Disconnect(id);
                }
            }
        }
    } else if (command == "remove") {
        bool success;
        if (isSubnet) {
            success = banman.Unban(subnet);
        } else {
            success = banman.Unban(addr);
        }
        if (!success) {
            throw JSONRPCError(RPCErrorCode::CLIENT_INVALID_IP_OR_SUBNET,
                "Error: Unban failed. IP/subnet was not banned.");
        }
    } else {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid command (use 'add' or 'remove')");
    }

    return JSONValue{nullptr};
}

JSONValue listbanned(const JSONRPCRequest& request)
{
    auto& banman = GetBanman();

    // Sweep expired bans first
    banman.SweepBanned();

    JSONArray result;
    auto banned = banman.GetBanned();

    for (const auto& [subnet, entry] : banned) {
        JSONObject banObj;
        banObj.emplace_back("address", JSONValue{subnet.ToString()});
        banObj.emplace_back("ban_created", JSONValue{entry.nCreateTime});
        banObj.emplace_back("banned_until", JSONValue{entry.nBanUntil});
        banObj.emplace_back("ban_reason", JSONValue{net::BanReasonToString(entry.banReason)});

        // Calculate time remaining
        int64_t now = std::time(nullptr);
        int64_t remaining = (entry.nBanUntil > 0) ? (entry.nBanUntil - now) : -1;
        banObj.emplace_back("ban_duration", JSONValue{remaining});

        result.push_back(JSONValue{std::move(banObj)});
    }

    return JSONValue{std::move(result)};
}

JSONValue clearbanned(const JSONRPCRequest& request)
{
    auto& banman = GetBanman();
    banman.ClearBanned();
    return JSONValue{nullptr};
}

// ============================================================================
// getaddrmaninfo
// ============================================================================

JSONValue getaddrmaninfo(const JSONRPCRequest& request)
{
    auto& addrman = GetAddrman();
    auto stats = addrman.GetStats();
    auto networkStats = addrman.GetNetworkStats();

    JSONObject result;

    // Per-network address counts
    JSONObject allNets;

    // Helper lambda to build network stats object
    auto buildNetStats = [&networkStats](net::Network netType) -> JSONObject {
        JSONObject obj;
        auto it = networkStats.find(netType);
        if (it != networkStats.end()) {
            obj.emplace_back("new", JSONValue{static_cast<int64_t>(it->second.nNew)});
            obj.emplace_back("tried", JSONValue{static_cast<int64_t>(it->second.nTried)});
            obj.emplace_back("total", JSONValue{static_cast<int64_t>(it->second.nTotal)});
        } else {
            obj.emplace_back("new", JSONValue{static_cast<int64_t>(0)});
            obj.emplace_back("tried", JSONValue{static_cast<int64_t>(0)});
            obj.emplace_back("total", JSONValue{static_cast<int64_t>(0)});
        }
        return obj;
    };

    // IPv4
    allNets.emplace_back("ipv4", JSONValue{buildNetStats(net::Network::IPV4)});

    // IPv6
    allNets.emplace_back("ipv6", JSONValue{buildNetStats(net::Network::IPV6)});

    // Onion (Tor)
    allNets.emplace_back("onion", JSONValue{buildNetStats(net::Network::ONION)});

    // I2P
    allNets.emplace_back("i2p", JSONValue{buildNetStats(net::Network::I2P)});

    // CJDNS
    allNets.emplace_back("cjdns", JSONValue{buildNetStats(net::Network::CJDNS)});

    // All networks summary
    JSONObject allSummary;
    allSummary.emplace_back("new", JSONValue{static_cast<int64_t>(stats.nNew)});
    allSummary.emplace_back("tried", JSONValue{static_cast<int64_t>(stats.nTried)});
    allSummary.emplace_back("total", JSONValue{static_cast<int64_t>(stats.nTotal)});
    allNets.emplace_back("all_networks", JSONValue{std::move(allSummary)});

    result.emplace_back("addresses", JSONValue{std::move(allNets)});

    // Bucket info
    JSONObject buckets;
    buckets.emplace_back("new_buckets_used", JSONValue{static_cast<int64_t>(stats.nNewBuckets)});
    buckets.emplace_back("new_buckets_total", JSONValue{static_cast<int64_t>(net::AddrManConfig::NEW_BUCKET_COUNT)});
    buckets.emplace_back("tried_buckets_used", JSONValue{static_cast<int64_t>(stats.nTriedBuckets)});
    buckets.emplace_back("tried_buckets_total", JSONValue{static_cast<int64_t>(net::AddrManConfig::TRIED_BUCKET_COUNT)});
    result.emplace_back("buckets", JSONValue{std::move(buckets)});

    return JSONValue{std::move(result)};
}

// ============================================================================
// addpeeraddress
// ============================================================================

JSONValue addpeeraddress(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1 || !request.getParam(0).isString()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
            "addpeeraddress \"address\" (port) (tried)\n"
            "Add an address to the address manager.");
    }

    auto& addrman = GetAddrman();

    std::string addrStr = request.getParam(0).getString();

    // Get optional port (default to mainnet port)
    uint16_t port = 2210;
    if (request.paramCount() >= 2 && request.getParam(1).isInt()) {
        port = static_cast<uint16_t>(request.getParam(1).getInt());
    }

    // Get optional tried flag
    bool markTried = false;
    if (request.paramCount() >= 3 && request.getParam(2).isBool()) {
        markTried = request.getParam(2).getBool();
    }

    // Parse address
    net::CNetAddr addr;
    if (!addr.SetFromString(addrStr)) {
        throw JSONRPCError(RPCErrorCode::CLIENT_INVALID_IP_OR_SUBNET, "Invalid address");
    }

    // Create CAddress with services and time
    net::CService service(addr, port);
    net::CAddress caddr(service, net::ServiceFlags::NODE_NETWORK);

    // Use local address as source (manual add)
    net::CNetAddr sourceAddr;
    sourceAddr.SetFromString("127.0.0.1");

    bool added = addrman.AddAddress(caddr, sourceAddr, net::AddrSource::MANUAL);

    // If requested and successfully added, mark as tried
    if (added && markTried) {
        addrman.Good(service);
    }

    JSONObject result;
    result.emplace_back("success", JSONValue{added});
    if (added) {
        result.emplace_back("address", JSONValue{service.ToString()});
        result.emplace_back("tried", JSONValue{markTried});
    } else {
        result.emplace_back("error", JSONValue{"Address already exists or invalid"});
    }

    return JSONValue{std::move(result)};
}

// ============================================================================
// getnodeaddresses
// ============================================================================

JSONValue getnodeaddresses(const JSONRPCRequest& request)
{
    auto& addrman = GetAddrman();

    // Get optional count parameter
    size_t count = 1;
    if (request.paramCount() >= 1 && request.getParam(0).isInt()) {
        count = static_cast<size_t>(request.getParam(0).getInt());
        if (count < 1 || count > 10000) {
            throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Count must be between 1 and 10000");
        }
    }

    // Get optional network filter
    std::string networkFilter;
    if (request.paramCount() >= 2 && request.getParam(1).isString()) {
        networkFilter = request.getParam(1).getString();
    }

    auto addrs = addrman.GetAddresses(count, 100);

    JSONArray result;
    for (const auto& addr : addrs) {
        // Filter by network if specified
        if (!networkFilter.empty()) {
            net::Network net = addr.GetNetwork();
            std::string netName;
            switch (net) {
                case net::Network::IPV4: netName = "ipv4"; break;
                case net::Network::IPV6: netName = "ipv6"; break;
                case net::Network::ONION: netName = "onion"; break;
                case net::Network::I2P: netName = "i2p"; break;
                case net::Network::CJDNS: netName = "cjdns"; break;
                default: netName = "unknown"; break;
            }
            if (netName != networkFilter) {
                continue;
            }
        }

        JSONObject addrObj;
        addrObj.emplace_back("time", JSONValue{addr.nTime});
        addrObj.emplace_back("services", JSONValue{static_cast<int64_t>(addr.nServices)});
        addrObj.emplace_back("address", JSONValue{static_cast<const net::CNetAddr&>(addr).ToString()});
        addrObj.emplace_back("port", JSONValue{static_cast<int64_t>(addr.GetPort())});

        // Network type
        std::string netName;
        switch (addr.GetNetwork()) {
            case net::Network::IPV4: netName = "ipv4"; break;
            case net::Network::IPV6: netName = "ipv6"; break;
            case net::Network::ONION: netName = "onion"; break;
            case net::Network::I2P: netName = "i2p"; break;
            case net::Network::CJDNS: netName = "cjdns"; break;
            default: netName = "unroutable"; break;
        }
        addrObj.emplace_back("network", JSONValue{netName});

        result.push_back(JSONValue{std::move(addrObj)});

        // Check if we have enough after filtering
        if (result.size() >= count) {
            break;
        }
    }

    return JSONValue{std::move(result)};
}

// ============================================================================
// setnetworkactive
// ============================================================================

JSONValue setnetworkactive(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1 || !request.getParam(0).isBool()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "state (boolean) required");
    }

    bool state = request.getParam(0).getBool();
    auto& connman = GetConnman();

    connman.SetNetworkActive(state);

    return JSONValue{connman.GetNetworkActive()};
}

// ============================================================================
// Registration
// ============================================================================

/**
 * Register network RPC commands with the server.
 * Commands include: getnetworkinfo, getpeerinfo, getconnectioncount,
 * addnode, disconnectnode, ping, setban, listbanned, clearbanned,
 * getnettotals, getaddrmaninfo, addpeeraddress, getnodeaddresses.
 */
void RegisterNetworkRPCCommands(RPCServer& server)  // lgtm[cpp/poorly-documented-function]
{
    std::vector<RPCCommand> commands = {
        {
            "getnetworkinfo",
            RPCCategory::NETWORK,
            "Returns an object containing various state info regarding P2P networking.",
            {},
            {RPCResult::Type::OBJ, "network info"},
            {"getnetworkinfo"},
            getnetworkinfo
        },
        {
            "getpeerinfo",
            RPCCategory::NETWORK,
            "Returns data about each connected network peer.",
            {},
            {RPCResult::Type::ARR, "array of peer info"},
            {"getpeerinfo"},
            getpeerinfo
        },
        {
            "getconnectioncount",
            RPCCategory::NETWORK,
            "Returns the number of connections to other nodes.",
            {},
            {RPCResult::Type::NUM, "connection count"},
            {"getconnectioncount"},
            getconnectioncount
        },
        {
            "ping",
            RPCCategory::NETWORK,
            "Requests that a ping be sent to all other nodes.",
            {},
            {RPCResult::Type::NONE, ""},
            {"ping"},
            ping
        },
        {
            "addnode",
            RPCCategory::NETWORK,
            "Attempts to add or remove a node from the addnode list.",
            {
                {"node", RPCArg::Type::STR, RPCArg::Flags::NONE, "The node address"},
                {"command", RPCArg::Type::STR, RPCArg::Flags::NONE, "add, remove, or onetry"}
            },
            {RPCResult::Type::NONE, ""},
            {"addnode \"192.168.0.1:2210\" \"onetry\""},
            addnode
        },
        {
            "disconnectnode",
            RPCCategory::NETWORK,
            "Disconnects from the specified peer node.",
            {
                {"address", RPCArg::Type::STR, RPCArg::Flags::OPT, "The node address"},
                {"nodeid", RPCArg::Type::NUM, RPCArg::Flags::OPT, "The peer id"}
            },
            {RPCResult::Type::NONE, ""},
            {"disconnectnode \"192.168.0.1:2210\""},
            disconnectnode
        },
        {
            "getaddednodeinfo",
            RPCCategory::NETWORK,
            "Returns information about the given added node.",
            {},
            {RPCResult::Type::ARR, "added node info"},
            {"getaddednodeinfo"},
            getaddednodeinfo
        },
        {
            "getnettotals",
            RPCCategory::NETWORK,
            "Returns information about network traffic.",
            {},
            {RPCResult::Type::OBJ, "network totals"},
            {"getnettotals"},
            getnettotals
        },
        {
            "setban",
            RPCCategory::NETWORK,
            "Add or remove a subnet from the banned list.",
            {
                {"subnet", RPCArg::Type::STR, RPCArg::Flags::NONE, "The IP/subnet"},
                {"command", RPCArg::Type::STR, RPCArg::Flags::NONE, "add or remove"}
            },
            {RPCResult::Type::NONE, ""},
            {"setban \"192.168.0.0/24\" \"add\""},
            setban
        },
        {
            "listbanned",
            RPCCategory::NETWORK,
            "List all banned subnets.",
            {},
            {RPCResult::Type::ARR, "banned list"},
            {"listbanned"},
            listbanned
        },
        {
            "clearbanned",
            RPCCategory::NETWORK,
            "Clear all banned IPs.",
            {},
            {RPCResult::Type::NONE, ""},
            {"clearbanned"},
            clearbanned
        },
        {
            "getaddrmaninfo",
            RPCCategory::NETWORK,
            "Returns information about the address manager.",
            {},
            {RPCResult::Type::OBJ, "address manager info"},
            {"getaddrmaninfo"},
            getaddrmaninfo
        },
        {
            "addpeeraddress",
            RPCCategory::NETWORK,
            "Add an address to the address manager for peer discovery.",
            {
                {"address", RPCArg::Type::STR, RPCArg::Flags::NONE, "IP address to add"},
                {"port", RPCArg::Type::NUM, RPCArg::Flags::OPT, "Port (default: 2210)"},
                {"tried", RPCArg::Type::BOOL, RPCArg::Flags::OPT, "Mark as tried (default: false)"},
            },
            {RPCResult::Type::OBJ, "result with success status"},
            {"addpeeraddress \"192.168.1.1\"", "addpeeraddress \"192.168.1.1\" 2210 true"},
            addpeeraddress
        },
        {
            "getnodeaddresses",
            RPCCategory::NETWORK,
            "Return known addresses for connecting to other nodes.",
            {
                {"count", RPCArg::Type::NUM, RPCArg::Flags::OPT, "Number of addresses (1-10000, default: 1)"},
                {"network", RPCArg::Type::STR, RPCArg::Flags::OPT, "Filter by network (ipv4, ipv6, onion, i2p, cjdns)"},
            },
            {RPCResult::Type::ARR, "array of address objects"},
            {"getnodeaddresses", "getnodeaddresses 10", "getnodeaddresses 5 \"ipv4\""},
            getnodeaddresses
        },
        {
            "setnetworkactive",
            RPCCategory::NETWORK,
            "Enable or disable all P2P network activity.\n"
            "When disabled, all connections are dropped and no new connections are made.",
            {
                {"state", RPCArg::Type::BOOL, RPCArg::Flags::NONE, "true to enable, false to disable"},
            },
            {RPCResult::Type::BOOL, "network active state after the call"},
            {"setnetworkactive true", "setnetworkactive false"},
            setnetworkactive
        },
    };

    server.RegisterCommands(std::move(commands));
}

} // namespace rpc
