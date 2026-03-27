// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <rpc/lightning.h>
#include <lightning/node.h>
#include <lightning/offers.h>
#include <primitives/uint256.h>
#include <rpc/request.h>

#include <algorithm>
#include <chrono>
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
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
            "Usage: ln_sendpayment <invoice> [amount_mint] [timeout_seconds]");
    }

    auto& node = RequireLightningNode();

    std::string invoice = request.getParam(0).getString();
    std::optional<CAmount> amount;
    if (request.paramCount() > 1 && !request.getParam(1).isNull()) {
        amount = request.getParam(1).getInt();
    }

    int timeout_seconds = 60;  // Default 60 second timeout
    if (request.paramCount() > 2 && !request.getParam(2).isNull()) {
        timeout_seconds = request.getParam(2).getInt();
    }

    auto result = node.SendPayment(invoice, amount, timeout_seconds);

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
// ln_createinvoice
// ============================================================================

static JSONValue ln_createinvoice(const JSONRPCRequest& request)
{
    auto& node = RequireLightningNode();

    if (request.paramCount() < 1) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
                           "Usage: ln_createinvoice <amount_mint> [description] [expiry_seconds]");
    }

    CAmount amount_mint = request.getParam(0).getInt();
    std::string description = request.paramCount() > 1 ? request.getParam(1).getString() : "";
    uint32_t expiry = request.paramCount() > 2 ? static_cast<uint32_t>(request.getParam(2).getInt()) : 3600;

    auto [invoice, payment_hash] = node.CreateInvoice(amount_mint, description, expiry);

    JSONObject result;
    result.emplace_back("invoice", JSONValue{invoice});
    result.emplace_back("payment_hash", JSONValue{payment_hash.ToString()});
    result.emplace_back("amount_mint", JSONValue{static_cast<int64_t>(amount_mint)});
    result.emplace_back("description", JSONValue{description});
    result.emplace_back("expiry_seconds", JSONValue{static_cast<int64_t>(expiry)});

    return JSONValue{std::move(result)};
}

// ============================================================================
// ln_listinvoices
// ============================================================================

static JSONValue ln_listinvoices(const JSONRPCRequest& request)
{
    auto& node = RequireLightningNode();

    JSONArray invoices;
    for (const auto& inv : node.ListInvoices()) {
        JSONObject obj;
        obj.emplace_back("payment_hash", JSONValue{inv.payment_hash.ToString()});
        obj.emplace_back("amount_mint", JSONValue{static_cast<int64_t>(inv.amount_mint)});
        obj.emplace_back("description", JSONValue{inv.description});
        obj.emplace_back("created_time", JSONValue{inv.created_time});
        obj.emplace_back("expiry_seconds", JSONValue{static_cast<int64_t>(inv.expiry)});

        std::string status;
        switch (inv.status) {
            case lightning::InvoiceData::Status::UNPAID: status = "unpaid"; break;
            case lightning::InvoiceData::Status::PAID: status = "paid"; break;
            case lightning::InvoiceData::Status::EXPIRED: status = "expired"; break;
            case lightning::InvoiceData::Status::CANCELLED: status = "cancelled"; break;
        }
        obj.emplace_back("status", JSONValue{status});

        invoices.push_back(JSONValue{std::move(obj)});
    }

    return JSONValue{std::move(invoices)};
}

// ============================================================================
// ln_decodeinvoice
// ============================================================================

static JSONValue ln_decodeinvoice(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Usage: ln_decodeinvoice <invoice>");
    }

    std::string invoice_str = request.getParam(0).getString();
    auto invoice = lightning::Invoice::Decode(invoice_str);

    if (!invoice) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid BOLT 11 invoice");
    }

    JSONObject result;
    result.emplace_back("payment_hash", JSONValue{invoice->GetPaymentHash().ToString()});
    result.emplace_back("description", JSONValue{invoice->GetDescription()});

    if (invoice->GetAmountMint()) {
        result.emplace_back("amount_mint", JSONValue{static_cast<int64_t>(*invoice->GetAmountMint())});
    }

    result.emplace_back("payee", JSONValue{HexStr(invoice->GetPayeePubKey().GetVch())});
    result.emplace_back("expiry_seconds", JSONValue{static_cast<int64_t>(invoice->GetExpiry())});

    // Check if expired
    int64_t timestamp = invoice->GetTimestamp();
    int64_t now = static_cast<int64_t>(std::time(nullptr));
    result.emplace_back("timestamp", JSONValue{timestamp});
    result.emplace_back("expired", JSONValue{now > timestamp + static_cast<int64_t>(invoice->GetExpiry())});

    return JSONValue{std::move(result)};
}

// ============================================================================
// ln_getbalance
// ============================================================================

static JSONValue ln_getbalance([[maybe_unused]] const JSONRPCRequest& request)
{
    auto& node = RequireLightningNode();

    CAmount local_balance = 0;
    CAmount remote_balance = 0;
    CAmount pending_open = 0;
    CAmount pending_close = 0;

    // Sum balances from active channels
    for (const auto& channel : node.ListChannels()) {
        auto [local, remote] = node.GetChannelBalance(
            lightning::ChannelId{uint256(std::span<const uint8_t>(
                channel.node1.begin(), std::min(size_t(32), channel.node1.size())))});
        local_balance += local;
        remote_balance += remote;
    }

    // Count pending channel funds
    for (const auto& channel : node.ListPendingChannels()) {
        pending_open += channel.capacity_mint;
    }

    JSONObject result;
    result.emplace_back("local_balance_mint", JSONValue{static_cast<int64_t>(local_balance)});
    result.emplace_back("remote_balance_mint", JSONValue{static_cast<int64_t>(remote_balance)});
    result.emplace_back("pending_open_mint", JSONValue{static_cast<int64_t>(pending_open)});
    result.emplace_back("pending_close_mint", JSONValue{static_cast<int64_t>(pending_close)});
    result.emplace_back("total_local_mint", JSONValue{static_cast<int64_t>(local_balance + pending_open)});

    return JSONValue{std::move(result)};
}

// ============================================================================
// ln_exportbackup
// ============================================================================

static JSONValue ln_exportbackup([[maybe_unused]] const JSONRPCRequest& request)
{
    auto& node = RequireLightningNode();

    auto backup = node.ExportChannelBackup();

    JSONObject result;
    result.emplace_back("backup", JSONValue{HexStr(backup)});
    result.emplace_back("size", JSONValue{static_cast<int64_t>(backup.size())});
    result.emplace_back("num_channels", JSONValue{static_cast<int64_t>(node.ListChannels().size())});

    return JSONValue{std::move(result)};
}

// ============================================================================
// ln_verifybackup
// ============================================================================

static JSONValue ln_verifybackup(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Usage: ln_verifybackup <backup_hex>");
    }

    auto& node = RequireLightningNode();
    std::string backup_hex = request.getParam(0).getString();
    auto backup = ParseHex(backup_hex);

    bool valid = node.VerifyBackup(backup);

    JSONObject result;
    result.emplace_back("valid", JSONValue{valid});

    return JSONValue{std::move(result)};
}

// ============================================================================
// ln_keysend
// ============================================================================

static JSONValue ln_keysend(const JSONRPCRequest& request)
{
    if (request.paramCount() < 2) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
            "Usage: ln_keysend <destination> <amount_mint> [timeout_seconds]");
    }

    auto& node = RequireLightningNode();

    std::string dest_hex = request.getParam(0).getString();
    auto dest_bytes = ParseHex(dest_hex);
    wallet::CPubKey dest(dest_bytes.data(), dest_bytes.size());

    if (!dest.IsValid()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid destination pubkey");
    }

    CAmount amount_mint = request.getParam(1).getInt();

    int timeout_seconds = 60;  // Default 60 second timeout
    if (request.paramCount() > 2 && !request.getParam(2).isNull()) {
        timeout_seconds = request.getParam(2).getInt();
    }

    auto result = node.SendKeysend(dest, amount_mint, std::nullopt, timeout_seconds);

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
// BOLT 12 Offers
// ============================================================================

// Global offer manager
static std::unique_ptr<lightning::OfferManager> g_offer_manager;

void SetOfferManager(std::unique_ptr<lightning::OfferManager> manager)
{
    g_offer_manager = std::move(manager);
}

lightning::OfferManager* GetOfferManager()
{
    return g_offer_manager.get();
}

static lightning::OfferManager& RequireOfferManager()
{
    if (!g_offer_manager) {
        throw JSONRPCError(RPCErrorCode::INTERNAL_ERROR, "Offer manager not initialized");
    }
    return *g_offer_manager;
}

// ============================================================================
// ln_createoffer
// ============================================================================

static JSONValue ln_createoffer(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
            "Usage: ln_createoffer <description> [amount_mint] [expiry_seconds] [issuer]");
    }

    auto& mgr = RequireOfferManager();

    std::string description = request.getParam(0).getString();
    std::optional<CAmount> amount_mint;
    if (request.paramCount() > 1 && !request.getParam(1).isNull()) {
        amount_mint = request.getParam(1).getInt();
    }

    auto offer = mgr.CreateOffer(description, amount_mint);

    // Set optional fields
    if (request.paramCount() > 2 && !request.getParam(2).isNull()) {
        uint64_t expiry_seconds = request.getParam(2).getInt();
        uint64_t now = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        offer.SetAbsoluteExpiry(now + expiry_seconds);
    }

    if (request.paramCount() > 3 && !request.getParam(3).isNull()) {
        offer.SetIssuer(request.getParam(3).getString());
    }

    mgr.RegisterOffer(offer);

    JSONObject result;
    result.emplace_back("offer_id", JSONValue{offer.GetOfferId().ToString()});
    result.emplace_back("bolt12", JSONValue{offer.Encode()});
    result.emplace_back("description", JSONValue{offer.GetDescription()});
    if (amount_mint) {
        result.emplace_back("amount_mint", JSONValue{static_cast<int64_t>(*amount_mint)});
    }
    result.emplace_back("active", JSONValue{true});

    return JSONValue{std::move(result)};
}

// ============================================================================
// ln_decodeoffer
// ============================================================================

static JSONValue ln_decodeoffer(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Usage: ln_decodeoffer <offer_string>");
    }

    std::string offer_str = request.getParam(0).getString();
    auto offer = lightning::Offer::Decode(offer_str);

    if (!offer) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid offer string");
    }

    JSONObject result;
    result.emplace_back("offer_id", JSONValue{offer->GetOfferId().ToString()});
    result.emplace_back("description", JSONValue{offer->GetDescription()});
    result.emplace_back("node_id", JSONValue{HexStr(offer->GetNodeId().GetVch())});
    result.emplace_back("currency", JSONValue{offer->GetCurrency()});

    if (offer->GetAmountMint()) {
        result.emplace_back("amount_mint", JSONValue{static_cast<int64_t>(*offer->GetAmountMint())});
    }

    if (offer->GetAbsoluteExpiry()) {
        result.emplace_back("absolute_expiry", JSONValue{static_cast<int64_t>(*offer->GetAbsoluteExpiry())});
        result.emplace_back("expired", JSONValue{offer->IsExpired()});
    }

    if (!offer->GetIssuer().empty()) {
        result.emplace_back("issuer", JSONValue{offer->GetIssuer()});
    }

    result.emplace_back("type", JSONValue{offer->GetType() == lightning::OfferType::SEND_INVOICE ?
        "send_invoice" : "receive_invoice"});

    if (offer->IsRecurring()) {
        JSONObject recurrence;
        const auto& rec = offer->GetRecurrence();
        switch (rec->interval) {
            case lightning::RecurrenceInterval::SECONDS:
                recurrence.emplace_back("interval", JSONValue{"seconds"});
                break;
            case lightning::RecurrenceInterval::DAYS:
                recurrence.emplace_back("interval", JSONValue{"days"});
                break;
            case lightning::RecurrenceInterval::WEEKS:
                recurrence.emplace_back("interval", JSONValue{"weeks"});
                break;
            case lightning::RecurrenceInterval::MONTHS:
                recurrence.emplace_back("interval", JSONValue{"months"});
                break;
            case lightning::RecurrenceInterval::YEARS:
                recurrence.emplace_back("interval", JSONValue{"years"});
                break;
        }
        recurrence.emplace_back("period", JSONValue{static_cast<int64_t>(rec->period)});
        if (rec->limit) {
            recurrence.emplace_back("limit", JSONValue{static_cast<int64_t>(*rec->limit)});
        }
        result.emplace_back("recurrence", JSONValue{std::move(recurrence)});
    }

    // Paths
    JSONArray paths;
    for (const auto& path : offer->GetPaths()) {
        JSONObject p;
        p.emplace_back("introduction_node_id", JSONValue{HexStr(path.introduction_node_id.GetVch())});
        p.emplace_back("num_hops", JSONValue{static_cast<int64_t>(path.GetHopCount())});
        paths.push_back(JSONValue{std::move(p)});
    }
    if (!paths.empty()) {
        result.emplace_back("paths", JSONValue{std::move(paths)});
    }

    result.emplace_back("valid", JSONValue{offer->Verify()});

    return JSONValue{std::move(result)};
}

// ============================================================================
// ln_listoffers
// ============================================================================

static JSONValue ln_listoffers(const JSONRPCRequest& request)
{
    auto& mgr = RequireOfferManager();

    bool active_only = false;
    if (request.paramCount() > 0) {
        active_only = request.getParam(0).getBool();
    }

    JSONArray offers;
    for (const auto* offer : mgr.GetAllOffers()) {
        if (active_only && offer->IsExpired()) {
            continue;
        }

        JSONObject obj;
        obj.emplace_back("offer_id", JSONValue{offer->GetOfferId().ToString()});
        obj.emplace_back("bolt12", JSONValue{offer->Encode()});
        obj.emplace_back("description", JSONValue{offer->GetDescription()});

        if (offer->GetAmountMint()) {
            obj.emplace_back("amount_mint", JSONValue{static_cast<int64_t>(*offer->GetAmountMint())});
        }

        obj.emplace_back("active", JSONValue{!offer->IsExpired()});
        obj.emplace_back("recurring", JSONValue{offer->IsRecurring()});

        offers.push_back(JSONValue{std::move(obj)});
    }

    return JSONValue{std::move(offers)};
}

// ============================================================================
// ln_disableoffer
// ============================================================================

static JSONValue ln_disableoffer(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Usage: ln_disableoffer <offer_id>");
    }

    auto& mgr = RequireOfferManager();

    std::string offer_id_hex = request.getParam(0).getString();
    auto offer_id_bytes = ParseHex(offer_id_hex);
    uint256 offer_id;
    if (offer_id_bytes.size() >= 32) {
        std::copy_n(offer_id_bytes.begin(), 32, offer_id.begin());
    }

    const auto* offer = mgr.LookupOffer(offer_id);
    if (!offer) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Offer not found");
    }

    mgr.RemoveOffer(offer_id);

    JSONObject result;
    result.emplace_back("offer_id", JSONValue{offer_id.ToString()});
    result.emplace_back("disabled", JSONValue{true});

    return JSONValue{std::move(result)};
}

// ============================================================================
// ln_fetchinvoice
// ============================================================================

static JSONValue ln_fetchinvoice(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
            "Usage: ln_fetchinvoice <offer_string> [amount_mint] [quantity] [payer_note]");
    }

    auto& node = RequireLightningNode();

    std::string offer_str = request.getParam(0).getString();
    auto offer = lightning::Offer::Decode(offer_str);

    if (!offer) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid offer string");
    }

    if (offer->IsExpired()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Offer has expired");
    }

    std::optional<CAmount> amount_mint;
    if (request.paramCount() > 1 && !request.getParam(1).isNull()) {
        amount_mint = request.getParam(1).getInt();
    } else if (!offer->GetAmountMint()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
            "Amount required for offers without fixed amount");
    }

    std::optional<uint64_t> quantity;
    if (request.paramCount() > 2 && !request.getParam(2).isNull()) {
        quantity = request.getParam(2).getInt();
    }

    // Create invoice request
    wallet::CKey payer_key;
    payer_key.MakeNewKey();

    auto inv_request = lightning::InvoiceRequest::Create(*offer, payer_key, amount_mint, quantity);

    if (request.paramCount() > 3 && !request.getParam(3).isNull()) {
        inv_request.SetPayerNote(request.getParam(3).getString());
    }

    inv_request.Sign(payer_key);

    // Send invoice request and wait for response
    auto result = node.FetchBolt12Invoice(inv_request, offer->GetPaths());

    JSONObject obj;
    if (result.success) {
        obj.emplace_back("invoice", JSONValue{result.invoice.Encode()});
        obj.emplace_back("payment_hash", JSONValue{result.invoice.GetPaymentHash().ToString()});
        obj.emplace_back("amount_mint", JSONValue{static_cast<int64_t>(result.invoice.GetAmountMint())});
        obj.emplace_back("description", JSONValue{result.invoice.GetDescription()});
        obj.emplace_back("created_at", JSONValue{static_cast<int64_t>(result.invoice.GetCreatedAt())});
        obj.emplace_back("expires_at", JSONValue{static_cast<int64_t>(
            result.invoice.GetCreatedAt() + result.invoice.GetRelativeExpiry())});
    } else {
        throw JSONRPCError(RPCErrorCode::INTERNAL_ERROR, result.error);
    }

    return JSONValue{std::move(obj)};
}

// ============================================================================
// ln_payoffer
// ============================================================================

static JSONValue ln_payoffer(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
            "Usage: ln_payoffer <offer_string> [amount_mint] [quantity] [timeout_seconds]");
    }

    auto& node = RequireLightningNode();

    std::string offer_str = request.getParam(0).getString();
    auto offer = lightning::Offer::Decode(offer_str);

    if (!offer) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid offer string");
    }

    if (offer->IsExpired()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Offer has expired");
    }

    std::optional<CAmount> amount_mint;
    if (request.paramCount() > 1 && !request.getParam(1).isNull()) {
        amount_mint = request.getParam(1).getInt();
    } else if (!offer->GetAmountMint()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS,
            "Amount required for offers without fixed amount");
    }

    std::optional<uint64_t> quantity;
    if (request.paramCount() > 2 && !request.getParam(2).isNull()) {
        quantity = request.getParam(2).getInt();
    }

    int timeout_seconds = 60;
    if (request.paramCount() > 3 && !request.getParam(3).isNull()) {
        timeout_seconds = request.getParam(3).getInt();
    }

    // Create invoice request
    wallet::CKey payer_key;
    payer_key.MakeNewKey();

    auto inv_request = lightning::InvoiceRequest::Create(*offer, payer_key, amount_mint, quantity);
    inv_request.Sign(payer_key);

    // Fetch invoice
    auto fetch_result = node.FetchBolt12Invoice(inv_request, offer->GetPaths());
    if (!fetch_result.success) {
        throw JSONRPCError(RPCErrorCode::INTERNAL_ERROR, "Failed to fetch invoice: " + fetch_result.error);
    }

    // Pay the invoice with timeout
    auto pay_result = node.SendPayment(fetch_result.invoice.Encode(), std::nullopt, timeout_seconds);

    JSONObject obj;
    obj.emplace_back("offer_id", JSONValue{offer->GetOfferId().ToString()});
    obj.emplace_back("status", JSONValue{pay_result.status == lightning::PaymentStatus::SUCCEEDED ? "succeeded" :
                                         pay_result.status == lightning::PaymentStatus::PENDING ? "pending" : "failed"});
    obj.emplace_back("payment_hash", JSONValue{pay_result.payment_hash.ToString()});

    if (pay_result.status == lightning::PaymentStatus::SUCCEEDED) {
        obj.emplace_back("preimage", JSONValue{pay_result.preimage.ToString()});
        obj.emplace_back("amount_mint", JSONValue{static_cast<int64_t>(pay_result.amount_mint)});
        obj.emplace_back("fee_mint", JSONValue{static_cast<int64_t>(pay_result.fee_mint)});
    } else if (pay_result.status == lightning::PaymentStatus::FAILED) {
        obj.emplace_back("failure_reason", JSONValue{pay_result.failure_reason});
    }

    return JSONValue{std::move(obj)};
}

// ============================================================================
// ln_decodeinvoice (BOLT 12)
// ============================================================================

static JSONValue ln_decodebolt12invoice(const JSONRPCRequest& request)
{
    if (request.paramCount() < 1) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Usage: ln_decodebolt12invoice <invoice_string>");
    }

    std::string invoice_str = request.getParam(0).getString();
    auto invoice = lightning::Bolt12Invoice::Decode(invoice_str);

    if (!invoice) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Invalid BOLT 12 invoice string");
    }

    JSONObject result;
    result.emplace_back("offer_id", JSONValue{invoice->GetOfferId().ToString()});
    result.emplace_back("payment_hash", JSONValue{invoice->GetPaymentHash().ToString()});
    result.emplace_back("amount_mint", JSONValue{static_cast<int64_t>(invoice->GetAmountMint())});
    result.emplace_back("description", JSONValue{invoice->GetDescription()});
    result.emplace_back("node_id", JSONValue{HexStr(invoice->GetNodeId().GetVch())});
    result.emplace_back("created_at", JSONValue{static_cast<int64_t>(invoice->GetCreatedAt())});
    result.emplace_back("relative_expiry", JSONValue{static_cast<int64_t>(invoice->GetRelativeExpiry())});
    result.emplace_back("expired", JSONValue{invoice->IsExpired()});
    result.emplace_back("min_final_cltv_expiry", JSONValue{static_cast<int64_t>(invoice->GetMinFinalCltvExpiry())});

    // Paths
    JSONArray paths;
    for (const auto& path : invoice->GetPaths()) {
        JSONObject p;
        p.emplace_back("introduction_node_id", JSONValue{HexStr(path.introduction_node_id.GetVch())});
        p.emplace_back("num_hops", JSONValue{static_cast<int64_t>(path.GetHopCount())});
        paths.push_back(JSONValue{std::move(p)});
    }
    if (!paths.empty()) {
        result.emplace_back("paths", JSONValue{std::move(paths)});
    }

    // Fallback addresses
    const auto& fallbacks = invoice->GetFallbackAddresses();
    if (!fallbacks.empty()) {
        JSONArray fb_arr;
        for (const auto& addr : fallbacks) {
            fb_arr.push_back(JSONValue{addr});
        }
        result.emplace_back("fallback_addresses", JSONValue{std::move(fb_arr)});
    }

    result.emplace_back("valid", JSONValue{invoice->Verify()});

    return JSONValue{std::move(result)};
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
            {"amount_mint", RPCArg::Type::AMOUNT, RPCArg::Flags::OPT, "Override amount in mINT"},
            {"timeout_seconds", RPCArg::Type::NUM, RPCArg::Flags::OPT, "Payment timeout in seconds (default: 60)"}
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

    // Invoices
    server.RegisterCommand({
        "ln_createinvoice",
        RPCCategory::NETWORK,
        "Create a BOLT 11 invoice",
        {
            {"amount_mint", RPCArg::Type::AMOUNT, RPCArg::Flags::NONE, "Amount in mINT"},
            {"description", RPCArg::Type::STR, RPCArg::Flags::OPT, "Invoice description"},
            {"expiry_seconds", RPCArg::Type::NUM, RPCArg::Flags::OPT, "Expiry in seconds (default: 3600)"}
        },
        {RPCResult::Type::OBJ, "Created invoice"},
        {},
        ln_createinvoice
    });

    server.RegisterCommand({
        "ln_listinvoices",
        RPCCategory::NETWORK,
        "List Lightning invoices",
        {},
        {RPCResult::Type::ARR, "List of invoices"},
        {},
        ln_listinvoices
    });

    server.RegisterCommand({
        "ln_decodeinvoice",
        RPCCategory::NETWORK,
        "Decode a BOLT 11 invoice",
        {
            {"invoice", RPCArg::Type::STR, RPCArg::Flags::NONE, "BOLT 11 invoice string"}
        },
        {RPCResult::Type::OBJ, "Decoded invoice"},
        {},
        ln_decodeinvoice
    });

    // Balance and backup
    server.RegisterCommand({
        "ln_getbalance",
        RPCCategory::NETWORK,
        "Get Lightning balance",
        {},
        {RPCResult::Type::OBJ, "Lightning balance"},
        {},
        ln_getbalance
    });

    server.RegisterCommand({
        "ln_exportbackup",
        RPCCategory::NETWORK,
        "Export encrypted channel backup",
        {},
        {RPCResult::Type::OBJ, "Channel backup data"},
        {},
        ln_exportbackup
    });

    server.RegisterCommand({
        "ln_verifybackup",
        RPCCategory::NETWORK,
        "Verify a channel backup",
        {
            {"backup_hex", RPCArg::Type::STR_HEX, RPCArg::Flags::NONE, "Backup data in hex"}
        },
        {RPCResult::Type::OBJ, "Verification result"},
        {},
        ln_verifybackup
    });

    // Keysend
    server.RegisterCommand({
        "ln_keysend",
        RPCCategory::NETWORK,
        "Send a spontaneous payment (keysend)",
        {
            {"destination", RPCArg::Type::STR_HEX, RPCArg::Flags::NONE, "Destination node ID (hex)"},
            {"amount_mint", RPCArg::Type::AMOUNT, RPCArg::Flags::NONE, "Amount in mINT"},
            {"timeout_seconds", RPCArg::Type::NUM, RPCArg::Flags::OPT, "Payment timeout in seconds (default: 60)"}
        },
        {RPCResult::Type::OBJ, "Payment result"},
        {},
        ln_keysend
    });

    // BOLT 12 Offers
    server.RegisterCommand({
        "ln_createoffer",
        RPCCategory::NETWORK,
        "Create a BOLT 12 offer",
        {
            {"description", RPCArg::Type::STR, RPCArg::Flags::NONE, "Offer description"},
            {"amount_mint", RPCArg::Type::AMOUNT, RPCArg::Flags::OPT, "Fixed amount in mint (optional, any-amount if omitted)"},
            {"expiry_seconds", RPCArg::Type::NUM, RPCArg::Flags::OPT, "Expiry in seconds from now (optional)"},
            {"issuer", RPCArg::Type::STR, RPCArg::Flags::OPT, "Issuer name (optional)"}
        },
        {RPCResult::Type::OBJ, "Created offer"},
        {},
        ln_createoffer
    });

    server.RegisterCommand({
        "ln_decodeoffer",
        RPCCategory::NETWORK,
        "Decode a BOLT 12 offer string",
        {
            {"offer_string", RPCArg::Type::STR, RPCArg::Flags::NONE, "The lno1... encoded offer"}
        },
        {RPCResult::Type::OBJ, "Decoded offer details"},
        {},
        ln_decodeoffer
    });

    server.RegisterCommand({
        "ln_listoffers",
        RPCCategory::NETWORK,
        "List all BOLT 12 offers",
        {
            {"active_only", RPCArg::Type::BOOL, RPCArg::Flags::OPT, "Only show active (non-expired) offers"}
        },
        {RPCResult::Type::ARR, "List of offers"},
        {},
        ln_listoffers
    });

    server.RegisterCommand({
        "ln_disableoffer",
        RPCCategory::NETWORK,
        "Disable a BOLT 12 offer",
        {
            {"offer_id", RPCArg::Type::STR_HEX, RPCArg::Flags::NONE, "Offer ID (hex)"}
        },
        {RPCResult::Type::OBJ, "Disabled offer result"},
        {},
        ln_disableoffer
    });

    server.RegisterCommand({
        "ln_fetchinvoice",
        RPCCategory::NETWORK,
        "Fetch an invoice for a BOLT 12 offer",
        {
            {"offer_string", RPCArg::Type::STR, RPCArg::Flags::NONE, "The lno1... encoded offer"},
            {"amount_mint", RPCArg::Type::AMOUNT, RPCArg::Flags::OPT, "Amount in mint (required if offer has no fixed amount)"},
            {"quantity", RPCArg::Type::NUM, RPCArg::Flags::OPT, "Quantity (for offers with quantity range)"},
            {"payer_note", RPCArg::Type::STR, RPCArg::Flags::OPT, "Note to include for recipient"}
        },
        {RPCResult::Type::OBJ, "Fetched invoice"},
        {},
        ln_fetchinvoice
    });

    server.RegisterCommand({
        "ln_payoffer",
        RPCCategory::NETWORK,
        "Pay a BOLT 12 offer (fetches invoice and pays)",
        {
            {"offer_string", RPCArg::Type::STR, RPCArg::Flags::NONE, "The lno1... encoded offer"},
            {"amount_mint", RPCArg::Type::AMOUNT, RPCArg::Flags::OPT, "Amount in mint (required if offer has no fixed amount)"},
            {"quantity", RPCArg::Type::NUM, RPCArg::Flags::OPT, "Quantity (for offers with quantity range)"},
            {"timeout_seconds", RPCArg::Type::NUM, RPCArg::Flags::OPT, "Timeout in seconds (default: 60)"}
        },
        {RPCResult::Type::OBJ, "Payment result"},
        {},
        ln_payoffer
    });

    server.RegisterCommand({
        "ln_decodebolt12invoice",
        RPCCategory::NETWORK,
        "Decode a BOLT 12 invoice string",
        {
            {"invoice_string", RPCArg::Type::STR, RPCArg::Flags::NONE, "The lni1... encoded BOLT 12 invoice"}
        },
        {RPCResult::Type::OBJ, "Decoded invoice details"},
        {},
        ln_decodebolt12invoice
    });
}

} // namespace rpc
