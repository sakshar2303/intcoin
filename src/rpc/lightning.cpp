// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <rpc/lightning.h>
#include <lightning/node.h>
#include <primitives/uint256.h>
#include <rpc/request.h>

#include <algorithm>
#include <iomanip>
#include <sstream>

namespace rpc {

// Global Lightning node pointer
static lightning::LightningNode* g_lightning_node = nullptr;

void SetLightningNode(lightning::LightningNode* node)
{
    g_lightning_node = node;
}

lightning::LightningNode* GetLightningNode()
{
    return g_lightning_node;
}

static lightning::LightningNode& RequireLightningNode()
{
    if (!g_lightning_node) {
        throw JSONRPCError(RPCErrorCode::INTERNAL_ERROR, "Lightning node not initialized");
    }
    return *g_lightning_node;
}

// Helper to convert hex string to bytes
static std::vector<uint8_t> ParseHex(const std::string& str)
{
    std::vector<uint8_t> result;
    result.reserve(str.size() / 2);
    for (size_t i = 0; i + 1 < str.size(); i += 2) {
        unsigned int byte;
        std::stringstream ss;
        ss << std::hex << str.substr(i, 2);
        ss >> byte;
        result.push_back(static_cast<uint8_t>(byte));
    }
    return result;
}

// Helper to convert bytes to hex string
static std::string HexStr(const std::vector<uint8_t>& data)
{
    std::ostringstream ss;
    ss << std::hex << std::setfill('0');
    for (uint8_t byte : data) {
        ss << std::setw(2) << static_cast<int>(byte);
    }
    return ss.str();
}

// ============================================================================
// ln_getinfo
// ============================================================================

static JSONValue ln_getinfo(const JSONRPCRequest& request)
{
    auto& node = RequireLightningNode();

    JSONObject result;
    result.emplace_back("node_id", JSONValue{HexStr(node.GetNodePubKey().GetVch())});
    result.emplace_back("alias", JSONValue{node.GetAlias()});
    result.emplace_back("num_peers", JSONValue{static_cast<int64_t>(node.ListPeers().size())});
    result.emplace_back("num_channels", JSONValue{static_cast<int64_t>(node.ListChannels().size())});
    result.emplace_back("num_pending_channels", JSONValue{static_cast<int64_t>(node.ListPendingChannels().size())});

    return JSONValue{std::move(result)};
}

// ============================================================================
// ln_listpeers
// ============================================================================

static JSONValue ln_listpeers(const JSONRPCRequest& request)
{
    auto& node = RequireLightningNode();

    JSONArray peers;
    for (const auto& peer : node.ListPeers()) {
        JSONObject p;
        p.emplace_back("peer_id", JSONValue{static_cast<int64_t>(peer.peer_id)});
        p.emplace_back("node_id", JSONValue{HexStr(peer.node_id.GetVch())});
        p.emplace_back("address", JSONValue{peer.address});
        p.emplace_back("state", JSONValue{static_cast<int>(peer.state)});
        p.emplace_back("inbound", JSONValue{peer.inbound});
        peers.push_back(JSONValue{std::move(p)});
    }

    return JSONValue{std::move(peers)};
}

// ============================================================================
// ln_listchannels
// ============================================================================

static JSONValue ln_listchannels(const JSONRPCRequest& request)
{
    auto& node = RequireLightningNode();

    JSONArray channels;
    for (const auto& ch : node.ListChannels()) {
        JSONObject c;
        c.emplace_back("short_channel_id", JSONValue{ch.short_channel_id.ToString()});
        c.emplace_back("node1", JSONValue{HexStr(ch.node1.GetVch())});
        c.emplace_back("node2", JSONValue{HexStr(ch.node2.GetVch())});
        c.emplace_back("capacity_mint", JSONValue{static_cast<int64_t>(ch.capacity_mint)});
        channels.push_back(JSONValue{std::move(c)});
    }

    return JSONValue{std::move(channels)};
}

// ============================================================================
// ln_pendingchannels
// ============================================================================

static JSONValue ln_pendingchannels(const JSONRPCRequest& request)
{
    auto& node = RequireLightningNode();

    JSONArray channels;
    for (const auto& ch : node.ListPendingChannels()) {
        JSONObject c;
        c.emplace_back("short_channel_id", JSONValue{ch.short_channel_id.ToString()});
        c.emplace_back("capacity_mint", JSONValue{static_cast<int64_t>(ch.capacity_mint)});
        channels.push_back(JSONValue{std::move(c)});
    }

    return JSONValue{std::move(channels)};
}

// ============================================================================
// ln_connect
// ============================================================================

static JSONValue ln_connect(const JSONRPCRequest& request)
{
    if (request.paramCount() < 2) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Usage: ln_connect <node_id> <address>");
    }

    auto& node = RequireLightningNode();

    std::string node_id_hex = request.getParam(0).getString();
    std::string address = request.getParam(1).getString();

    auto node_id_bytes = ParseHex(node_id_hex);
    wallet::CPubKey node_id(node_id_bytes);

    if (!node_id.IsValid()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid node_id");
    }

    bool success = node.ConnectPeer(node_id, address);

    JSONObject result;
    result.emplace_back("success", JSONValue{success});

    return JSONValue{std::move(result)};
}

// ============================================================================
// ln_disconnect
// ============================================================================

static JSONValue ln_disconnect(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Usage: ln_disconnect <node_id>");
    }

    auto& node = RequireLightningNode();

    std::string node_id_hex = request.getParam(0).getString();
    auto node_id_bytes = ParseHex(node_id_hex);
    wallet::CPubKey node_id(node_id_bytes);

    if (!node_id.IsValid()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid node_id");
    }

    node.DisconnectPeer(node_id);

    JSONObject result;
    result.emplace_back("success", JSONValue{true});

    return JSONValue{std::move(result)};
}

// ============================================================================
// ln_openchannel
// ============================================================================

static JSONValue ln_openchannel(const JSONRPCRequest& request)
{
    if (request.paramCount() < 2) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Usage: ln_openchannel <node_id> <amount_mint> [push_mint]");
    }

    auto& node = RequireLightningNode();

    std::string node_id_hex = request.getParam(0).getString();
    auto node_id_bytes = ParseHex(node_id_hex);
    wallet::CPubKey peer_id(node_id_bytes);

    if (!peer_id.IsValid()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid node_id");
    }

    CAmount funding_amount = request.getParam(1).getInt();
    CAmount push_amount = 0;
    if (request.paramCount() > 2) {
        push_amount = request.getParam(2).getInt();
    }

    lightning::OpenChannelRequest req;
    req.node_id = peer_id;
    req.funding_amount = funding_amount;
    req.push_amount = push_amount;

    auto result = node.OpenChannel(req);

    JSONObject obj;
    obj.emplace_back("success", JSONValue{result.success});
    if (result.success) {
        obj.emplace_back("channel_id", JSONValue{result.channel_id.ToString()});
        obj.emplace_back("funding_txid", JSONValue{result.funding_txid.ToString()});
    } else {
        obj.emplace_back("error", JSONValue{result.error});
    }

    return JSONValue{std::move(obj)};
}

// ============================================================================
// ln_closechannel
// ============================================================================

static JSONValue ln_closechannel(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Usage: ln_closechannel <channel_id> [force]");
    }

    auto& node = RequireLightningNode();

    std::string channel_id_hex = request.getParam(0).getString();
    bool force = false;
    if (request.paramCount() > 1) {
        force = request.getParam(1).getBool();
    }

    auto channel_bytes = ParseHex(channel_id_hex);
    uint256 id_hash;
    if (channel_bytes.size() >= 32) {
        std::copy_n(channel_bytes.begin(), 32, id_hash.begin());
    }
    lightning::ChannelId channel_id(id_hash);

    lightning::CloseChannelRequest req;
    req.channel_id = channel_id;
    req.force = force;

    auto result = node.CloseChannel(req);

    JSONObject obj;
    obj.emplace_back("success", JSONValue{result.success});
    if (result.success) {
        obj.emplace_back("closing_txid", JSONValue{result.closing_txid.ToString()});
    } else {
        obj.emplace_back("error", JSONValue{result.error});
    }

    return JSONValue{std::move(obj)};
}

// ============================================================================
// ln_sendpayment
// ============================================================================

static JSONValue ln_sendpayment(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Usage: ln_sendpayment <invoice> [amount_mint]");
    }

    auto& node = RequireLightningNode();

    std::string invoice = request.getParam(0).getString();
    std::optional<CAmount> amount;
    if (request.paramCount() > 1) {
        amount = request.getParam(1).getInt();
    }

    auto result = node.SendPayment(invoice, amount);

    JSONObject obj;
    obj.emplace_back("status", JSONValue{result.status == lightning::PaymentStatus::SUCCEEDED ? "succeeded" :
                                         result.status == lightning::PaymentStatus::PENDING ? "pending" : "failed"});
    obj.emplace_back("payment_hash", JSONValue{result.payment_hash.ToString()});
    if (result.status == lightning::PaymentStatus::SUCCEEDED) {
        obj.emplace_back("preimage", JSONValue{result.preimage.ToString()});
        obj.emplace_back("amount_mint", JSONValue{static_cast<int64_t>(result.amount_mint)});
        obj.emplace_back("fee_mint", JSONValue{static_cast<int64_t>(result.fee_mint)});
    } else if (result.status == lightning::PaymentStatus::FAILED) {
        obj.emplace_back("failure_reason", JSONValue{result.failure_reason});
    }

    return JSONValue{std::move(obj)};
}

// ============================================================================
// ln_listpayments
// ============================================================================

static JSONValue ln_listpayments(const JSONRPCRequest& request)
{
    auto& node = RequireLightningNode();

    JSONArray payments;
    for (const auto& p : node.ListPayments()) {
        JSONObject obj;
        obj.emplace_back("payment_hash", JSONValue{p.payment_hash.ToString()});
        obj.emplace_back("status", JSONValue{p.status == lightning::PaymentStatus::SUCCEEDED ? "succeeded" :
                                             p.status == lightning::PaymentStatus::PENDING ? "pending" : "failed"});
        obj.emplace_back("amount_mint", JSONValue{static_cast<int64_t>(p.amount_mint)});
        obj.emplace_back("fee_mint", JSONValue{static_cast<int64_t>(p.fee_mint)});
        obj.emplace_back("creation_time", JSONValue{p.creation_time});
        payments.push_back(JSONValue{std::move(obj)});
    }

    return JSONValue{std::move(payments)};
}

// ============================================================================
// Registration
// ============================================================================

void RegisterLightningRPCCommands(RPCServer& server)
{
    // Node info
    server.RegisterCommand({
        "ln_getinfo",
        RPCCategory::NETWORK,
        "Get Lightning node information",
        {},
        {RPCResult::Type::OBJ, "Lightning node info"},
        {},
        ln_getinfo
    });

    // Peers
    server.RegisterCommand({
        "ln_listpeers",
        RPCCategory::NETWORK,
        "List connected Lightning peers",
        {},
        {RPCResult::Type::ARR, "List of peers"},
        {},
        ln_listpeers
    });

    server.RegisterCommand({
        "ln_connect",
        RPCCategory::NETWORK,
        "Connect to a Lightning peer",
        {
            {"node_id", RPCArg::Type::STR_HEX, RPCArg::Flags::NONE, "Peer's node ID (hex)"},
            {"address", RPCArg::Type::STR, RPCArg::Flags::NONE, "Peer's network address (host:port)"}
        },
        {RPCResult::Type::OBJ, "Connection result"},
        {},
        ln_connect
    });

    server.RegisterCommand({
        "ln_disconnect",
        RPCCategory::NETWORK,
        "Disconnect from a Lightning peer",
        {
            {"node_id", RPCArg::Type::STR_HEX, RPCArg::Flags::NONE, "Peer's node ID (hex)"}
        },
        {RPCResult::Type::OBJ, "Disconnection result"},
        {},
        ln_disconnect
    });

    // Channels
    server.RegisterCommand({
        "ln_listchannels",
        RPCCategory::NETWORK,
        "List Lightning channels",
        {},
        {RPCResult::Type::ARR, "List of channels"},
        {},
        ln_listchannels
    });

    server.RegisterCommand({
        "ln_pendingchannels",
        RPCCategory::NETWORK,
        "List pending Lightning channels",
        {},
        {RPCResult::Type::ARR, "List of pending channels"},
        {},
        ln_pendingchannels
    });

    server.RegisterCommand({
        "ln_openchannel",
        RPCCategory::NETWORK,
        "Open a Lightning channel",
        {
            {"node_id", RPCArg::Type::STR_HEX, RPCArg::Flags::NONE, "Peer's node ID (hex)"},
            {"amount_mint", RPCArg::Type::AMOUNT, RPCArg::Flags::NONE, "Channel funding amount in mINT"},
            {"push_mint", RPCArg::Type::AMOUNT, RPCArg::Flags::OPT, "Amount to push to peer in mINT"}
        },
        {RPCResult::Type::OBJ, "Channel open result"},
        {},
        ln_openchannel
    });

    server.RegisterCommand({
        "ln_closechannel",
        RPCCategory::NETWORK,
        "Close a Lightning channel",
        {
            {"channel_id", RPCArg::Type::STR_HEX, RPCArg::Flags::NONE, "Channel ID (hex)"},
            {"force", RPCArg::Type::BOOL, RPCArg::Flags::OPT, "Force close (default: false)"}
        },
        {RPCResult::Type::OBJ, "Channel close result"},
        {},
        ln_closechannel
    });

    // Payments
    server.RegisterCommand({
        "ln_sendpayment",
        RPCCategory::NETWORK,
        "Send a Lightning payment",
        {
            {"invoice", RPCArg::Type::STR, RPCArg::Flags::NONE, "BOLT 11 invoice string"},
            {"amount_mint", RPCArg::Type::AMOUNT, RPCArg::Flags::OPT, "Override amount in mINT"}
        },
        {RPCResult::Type::OBJ, "Payment result"},
        {},
        ln_sendpayment
    });

    server.RegisterCommand({
        "ln_listpayments",
        RPCCategory::NETWORK,
        "List Lightning payments",
        {},
        {RPCResult::Type::ARR, "List of payments"},
        {},
        ln_listpayments
    });
}

} // namespace rpc
