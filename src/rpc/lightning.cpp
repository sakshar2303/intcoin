// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <rpc/lightning.h>
#include <lightning/channeldb.h>
#include <lightning/node.h>
#include <lightning/onion.h>
#include <rpc/util.h>
#include <util/strencodings.h>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

static lightning::LightningNode* g_lightning_node = nullptr;

void SetLightningNode(lightning::LightningNode* node)
{
    g_lightning_node = node;
}

lightning::LightningNode* GetLightningNode()
{
    return g_lightning_node;
}

static void RequireLightningNode()
{
    if (!g_lightning_node) {
        throw JSONRPCError(RPC_INTERNAL_ERROR, "Lightning node not initialized");
    }
    if (!g_lightning_node->IsRunning()) {
        throw JSONRPCError(RPC_INTERNAL_ERROR, "Lightning node not running");
    }
}

// ============================================================================
// Node Commands
// ============================================================================

static QJsonValue ln_getinfo(const QJsonArray& params)
{
    RequireLightningNode();

    auto stats = g_lightning_node->GetStats();

    QJsonObject result;
    result["node_id"] = QString::fromStdString(g_lightning_node->GetNodeId().ToString());
    result["alias"] = QString::fromStdString(g_lightning_node->GetAlias());
    result["num_peers"] = static_cast<qint64>(stats.num_peers);
    result["num_active_channels"] = static_cast<qint64>(stats.num_active_channels);
    result["num_inactive_channels"] = static_cast<qint64>(stats.num_inactive_channels);
    result["num_pending_channels"] = static_cast<qint64>(stats.num_pending_channels);
    result["total_capacity"] = static_cast<qint64>(stats.total_capacity);
    result["local_balance"] = static_cast<qint64>(stats.local_balance);
    result["remote_balance"] = static_cast<qint64>(stats.remote_balance);
    result["synced_to_chain"] = stats.synced_to_chain;
    result["chain_height"] = stats.chain_height;
    result["uptime_seconds"] = static_cast<qint64>(stats.uptime_seconds);

    // Network graph
    QJsonObject graph;
    graph["num_nodes"] = static_cast<qint64>(stats.num_nodes);
    graph["num_channels"] = static_cast<qint64>(stats.num_channels);
    result["network"] = graph;

    return result;
}

static QJsonValue ln_getbalance(const QJsonArray& params)
{
    RequireLightningNode();

    auto stats = g_lightning_node->GetStats();

    QJsonObject result;
    result["total_capacity"] = static_cast<qint64>(stats.total_capacity);
    result["local_balance"] = static_cast<qint64>(stats.local_balance);
    result["remote_balance"] = static_cast<qint64>(stats.remote_balance);
    result["pending_open_balance"] = 0;  // TODO
    result["pending_close_balance"] = 0; // TODO

    return result;
}

// ============================================================================
// Peer Commands
// ============================================================================

static QJsonValue ln_connect(const QJsonArray& params)
{
    RequireLightningNode();

    if (params.size() < 1) {
        throw JSONRPCError(RPC_INVALID_PARAMS, "Usage: ln_connect <pubkey@host:port>");
    }

    QString target = params[0].toString();

    // Parse pubkey@host:port
    int atIndex = target.indexOf('@');
    if (atIndex < 0) {
        throw JSONRPCError(RPC_INVALID_PARAMS, "Invalid format. Use: pubkey@host:port");
    }

    QString pubkeyHex = target.left(atIndex);
    QString address = target.mid(atIndex + 1);

    // Parse node ID from pubkey
    lightning::NodeId node_id;
    auto pubkey_bytes = ParseHex(pubkeyHex.toStdString());
    if (pubkey_bytes.size() < 33) {
        throw JSONRPCError(RPC_INVALID_PARAMS, "Invalid pubkey");
    }
    std::memcpy(node_id.id.data(), pubkey_bytes.data(), 33);

    bool success = g_lightning_node->ConnectPeer(node_id, address.toStdString());

    QJsonObject result;
    result["success"] = success;
    result["node_id"] = pubkeyHex;

    return result;
}

static QJsonValue ln_disconnect(const QJsonArray& params)
{
    RequireLightningNode();

    if (params.size() < 1) {
        throw JSONRPCError(RPC_INVALID_PARAMS, "Usage: ln_disconnect <node_id>");
    }

    QString pubkeyHex = params[0].toString();

    lightning::NodeId node_id;
    auto pubkey_bytes = ParseHex(pubkeyHex.toStdString());
    if (pubkey_bytes.size() < 33) {
        throw JSONRPCError(RPC_INVALID_PARAMS, "Invalid node_id");
    }
    std::memcpy(node_id.id.data(), pubkey_bytes.data(), 33);

    g_lightning_node->DisconnectPeer(node_id);

    QJsonObject result;
    result["success"] = true;

    return result;
}

static QJsonValue ln_listpeers(const QJsonArray& params)
{
    RequireLightningNode();

    auto peers = g_lightning_node->ListPeers();

    QJsonArray result;
    for (const auto& peer : peers) {
        QJsonObject obj;
        obj["node_id"] = QString::fromStdString(peer.node_id.ToString());
        obj["address"] = QString::fromStdString(peer.address);
        obj["connected"] = (peer.state == lightning::PeerState::CONNECTED);
        obj["inbound"] = peer.inbound;
        obj["bytes_sent"] = static_cast<qint64>(peer.bytes_sent);
        obj["bytes_recv"] = static_cast<qint64>(peer.bytes_recv);
        obj["sat_sent"] = static_cast<qint64>(peer.sat_sent);
        obj["sat_recv"] = static_cast<qint64>(peer.sat_recv);
        obj["ping_time_ms"] = peer.ping_time_ms;
        result.append(obj);
    }

    return result;
}

// ============================================================================
// Channel Commands
// ============================================================================

static QJsonValue ln_openchannel(const QJsonArray& params)
{
    RequireLightningNode();

    if (params.size() < 2) {
        throw JSONRPCError(RPC_INVALID_PARAMS,
            "Usage: ln_openchannel <node_id> <amount> [push_amount] [private]");
    }

    QString pubkeyHex = params[0].toString();
    qint64 amount = params[1].toVariant().toLongLong();
    qint64 push_amount = params.size() > 2 ? params[2].toVariant().toLongLong() : 0;
    bool is_private = params.size() > 3 ? params[3].toBool() : false;

    lightning::NodeId node_id;
    auto pubkey_bytes = ParseHex(pubkeyHex.toStdString());
    if (pubkey_bytes.size() < 33) {
        throw JSONRPCError(RPC_INVALID_PARAMS, "Invalid node_id");
    }
    std::memcpy(node_id.id.data(), pubkey_bytes.data(), 33);

    lightning::OpenChannelRequest request;
    request.node_id = node_id;
    request.funding_amount = amount;
    request.push_amount = push_amount;
    request.private_channel = is_private;

    auto result = g_lightning_node->OpenChannel(request);

    QJsonObject obj;
    obj["success"] = result.success;
    if (result.success) {
        obj["channel_id"] = QString::fromStdString(result.channel_id.ToString());
        obj["funding_txid"] = QString::fromStdString(result.funding_txid.ToString());
        obj["funding_output_index"] = static_cast<int>(result.funding_output_index);
    } else {
        obj["error"] = QString::fromStdString(result.error);
    }

    return obj;
}

static QJsonValue ln_closechannel(const QJsonArray& params)
{
    RequireLightningNode();

    if (params.size() < 1) {
        throw JSONRPCError(RPC_INVALID_PARAMS,
            "Usage: ln_closechannel <channel_id> [force]");
    }

    QString channelIdHex = params[0].toString();
    bool force = params.size() > 1 ? params[1].toBool() : false;

    lightning::ChannelId channel_id;
    channel_id.id = uint256S(channelIdHex.toStdString());

    lightning::CloseChannelRequest request;
    request.channel_id = channel_id;
    request.force = force;

    auto result = g_lightning_node->CloseChannel(request);

    QJsonObject obj;
    obj["success"] = result.success;
    if (result.success) {
        obj["closing_txid"] = QString::fromStdString(result.closing_txid.ToString());
        obj["close_type"] = force ? "force" : "cooperative";
    } else {
        obj["error"] = QString::fromStdString(result.error);
    }

    return obj;
}

static QJsonValue ln_listchannels(const QJsonArray& params)
{
    RequireLightningNode();

    auto channels = g_lightning_node->ListChannels();

    QJsonArray result;
    for (const auto& chan : channels) {
        QJsonObject obj;
        obj["channel_id"] = QString::fromStdString(chan.channel_id.ToString());
        obj["node1"] = QString::fromStdString(chan.node1.ToString());
        obj["node2"] = QString::fromStdString(chan.node2.ToString());
        obj["capacity"] = static_cast<qint64>(chan.capacity);
        obj["active"] = true;  // From ListChannels, these are all active
        result.append(obj);
    }

    return result;
}

static QJsonValue ln_channelbalance(const QJsonArray& params)
{
    RequireLightningNode();

    if (params.size() < 1) {
        throw JSONRPCError(RPC_INVALID_PARAMS, "Usage: ln_channelbalance <channel_id>");
    }

    QString channelIdHex = params[0].toString();
    lightning::ChannelId channel_id;
    channel_id.id = uint256S(channelIdHex.toStdString());

    auto [local, remote] = g_lightning_node->GetChannelBalance(channel_id);

    QJsonObject result;
    result["channel_id"] = channelIdHex;
    result["local_balance"] = static_cast<qint64>(local);
    result["remote_balance"] = static_cast<qint64>(remote);

    return result;
}

static QJsonValue ln_pendingchannels(const QJsonArray& params)
{
    RequireLightningNode();

    auto pending = g_lightning_node->ListPendingChannels();

    QJsonArray result;
    for (const auto& chan : pending) {
        QJsonObject obj;
        obj["channel_id"] = QString::fromStdString(chan.channel_id.ToString());
        obj["capacity"] = static_cast<qint64>(chan.capacity);
        // TODO: Add state-specific fields
        result.append(obj);
    }

    return result;
}

// ============================================================================
// Payment Commands
// ============================================================================

static QJsonValue ln_sendpayment(const QJsonArray& params)
{
    RequireLightningNode();

    if (params.size() < 1) {
        throw JSONRPCError(RPC_INVALID_PARAMS,
            "Usage: ln_sendpayment <invoice> [amount_mint]");
    }

    QString invoice = params[0].toString();
    std::optional<CAmount> amount;
    if (params.size() > 1) {
        amount = params[1].toVariant().toLongLong();
    }

    auto result = g_lightning_node->SendPayment(invoice.toStdString(), amount);

    QJsonObject obj;
    obj["payment_hash"] = QString::fromStdString(result.payment_hash.ToString());
    obj["status"] = result.status == lightning::PaymentStatus::SUCCEEDED ? "succeeded" :
                    result.status == lightning::PaymentStatus::PENDING ? "pending" : "failed";
    obj["amount_mint"] = static_cast<qint64>(result.amount_mint);
    obj["fee_mint"] = static_cast<qint64>(result.fee_mint);

    if (result.status == lightning::PaymentStatus::SUCCEEDED) {
        obj["preimage"] = QString::fromStdString(result.preimage.ToString());
    }
    if (result.status == lightning::PaymentStatus::FAILED) {
        obj["failure_reason"] = QString::fromStdString(result.failure_reason);
    }

    // Add path
    QJsonArray path;
    for (const auto& hop : result.path) {
        path.append(QString::fromStdString(hop.ToString()));
    }
    obj["path"] = path;

    return obj;
}

static QJsonValue ln_keysend(const QJsonArray& params)
{
    RequireLightningNode();

    if (params.size() < 2) {
        throw JSONRPCError(RPC_INVALID_PARAMS,
            "Usage: ln_keysend <node_id> <amount_mint>");
    }

    QString pubkeyHex = params[0].toString();
    qint64 amount = params[1].toVariant().toLongLong();

    lightning::NodeId node_id;
    auto pubkey_bytes = ParseHex(pubkeyHex.toStdString());
    if (pubkey_bytes.size() < 33) {
        throw JSONRPCError(RPC_INVALID_PARAMS, "Invalid node_id");
    }
    std::memcpy(node_id.id.data(), pubkey_bytes.data(), 33);

    auto result = g_lightning_node->SendKeysend(node_id, amount);

    QJsonObject obj;
    obj["payment_hash"] = QString::fromStdString(result.payment_hash.ToString());
    obj["preimage"] = QString::fromStdString(result.preimage.ToString());
    obj["status"] = result.status == lightning::PaymentStatus::SUCCEEDED ? "succeeded" :
                    result.status == lightning::PaymentStatus::PENDING ? "pending" : "failed";
    obj["amount_mint"] = static_cast<qint64>(result.amount_mint);
    obj["fee_mint"] = static_cast<qint64>(result.fee_mint);

    return obj;
}

static QJsonValue ln_trackpayment(const QJsonArray& params)
{
    RequireLightningNode();

    if (params.size() < 1) {
        throw JSONRPCError(RPC_INVALID_PARAMS, "Usage: ln_trackpayment <payment_hash>");
    }

    QString hashHex = params[0].toString();
    uint256 payment_hash = uint256S(hashHex.toStdString());

    auto result = g_lightning_node->TrackPayment(payment_hash);

    if (!result) {
        throw JSONRPCError(RPC_INVALID_PARAMS, "Payment not found");
    }

    QJsonObject obj;
    obj["payment_hash"] = hashHex;
    obj["status"] = result->status == lightning::PaymentStatus::SUCCEEDED ? "succeeded" :
                    result->status == lightning::PaymentStatus::PENDING ? "pending" : "failed";
    obj["amount_mint"] = static_cast<qint64>(result->amount_mint);
    obj["fee_mint"] = static_cast<qint64>(result->fee_mint);

    if (result->status == lightning::PaymentStatus::SUCCEEDED) {
        obj["preimage"] = QString::fromStdString(result->preimage.ToString());
    }
    if (result->status == lightning::PaymentStatus::FAILED) {
        obj["failure_reason"] = QString::fromStdString(result->failure_reason);
    }

    return obj;
}

static QJsonValue ln_listpayments(const QJsonArray& params)
{
    RequireLightningNode();

    auto payments = g_lightning_node->ListPayments();

    QJsonArray result;
    for (const auto& payment : payments) {
        QJsonObject obj;
        obj["payment_hash"] = QString::fromStdString(payment.payment_hash.ToString());
        obj["status"] = payment.status == lightning::PaymentStatus::SUCCEEDED ? "succeeded" :
                        payment.status == lightning::PaymentStatus::PENDING ? "pending" : "failed";
        obj["amount_mint"] = static_cast<qint64>(payment.amount_mint);
        obj["fee_mint"] = static_cast<qint64>(payment.fee_mint);
        obj["creation_time"] = static_cast<qint64>(payment.creation_time);

        if (payment.status == lightning::PaymentStatus::SUCCEEDED) {
            obj["preimage"] = QString::fromStdString(payment.preimage.ToString());
            obj["completion_time"] = static_cast<qint64>(payment.completion_time);
        }

        result.append(obj);
    }

    return result;
}

// ============================================================================
// Invoice Commands
// ============================================================================

static QJsonValue ln_addinvoice(const QJsonArray& params)
{
    RequireLightningNode();

    if (params.size() < 2) {
        throw JSONRPCError(RPC_INVALID_PARAMS,
            "Usage: ln_addinvoice <amount_mint> <description> [expiry_seconds]");
    }

    qint64 amount = params[0].toVariant().toLongLong();
    QString description = params[1].toString();
    uint32_t expiry = params.size() > 2 ? params[2].toInt() : 3600;

    auto [invoice, payment_hash] = g_lightning_node->CreateInvoice(
        amount, description.toStdString(), expiry);

    QJsonObject result;
    result["payment_request"] = QString::fromStdString(invoice);
    result["payment_hash"] = QString::fromStdString(payment_hash.ToString());

    return result;
}

static QJsonValue ln_decodeinvoice(const QJsonArray& params)
{
    RequireLightningNode();

    if (params.size() < 1) {
        throw JSONRPCError(RPC_INVALID_PARAMS, "Usage: ln_decodeinvoice <invoice>");
    }

    QString invoice = params[0].toString();

    auto decoded = g_lightning_node->DecodeInvoice(invoice.toStdString());
    if (!decoded) {
        throw JSONRPCError(RPC_INVALID_PARAMS, "Invalid invoice");
    }

    QJsonObject result;
    result["payment_hash"] = QString::fromStdString(decoded->payment_hash.ToString());
    result["destination"] = QString::fromStdString(decoded->destination.ToString());
    result["amount_mint"] = static_cast<qint64>(decoded->amount_mint);
    result["description"] = QString::fromStdString(decoded->description);
    result["timestamp"] = static_cast<qint64>(decoded->timestamp);
    result["expiry"] = static_cast<int>(decoded->expiry);

    return result;
}

static QJsonValue ln_listinvoices(const QJsonArray& params)
{
    RequireLightningNode();

    bool pending_only = params.size() > 0 ? params[0].toBool() : false;

    auto invoices = g_lightning_node->ListInvoices(pending_only);

    QJsonArray result;
    for (const auto& inv : invoices) {
        QJsonObject obj;
        obj["payment_hash"] = QString::fromStdString(inv.payment_hash.ToString());
        obj["amount_mint"] = static_cast<qint64>(inv.amount_mint);
        obj["description"] = QString::fromStdString(inv.description);
        obj["created_time"] = static_cast<qint64>(inv.created_time);
        obj["expiry"] = static_cast<qint64>(inv.expiry);
        obj["status"] = inv.status == lightning::InvoiceData::Status::PAID ? "paid" :
                        inv.status == lightning::InvoiceData::Status::EXPIRED ? "expired" :
                        inv.status == lightning::InvoiceData::Status::CANCELLED ? "cancelled" : "unpaid";
        if (inv.status == lightning::InvoiceData::Status::PAID) {
            obj["settled_time"] = static_cast<qint64>(inv.settled_time);
        }
        result.append(obj);
    }

    return result;
}

static QJsonValue ln_lookupinvoice(const QJsonArray& params)
{
    RequireLightningNode();

    if (params.size() < 1) {
        throw JSONRPCError(RPC_INVALID_PARAMS, "Usage: ln_lookupinvoice <payment_hash>");
    }

    QString hashHex = params[0].toString();
    uint256 payment_hash = uint256S(hashHex.toStdString());

    auto inv = g_lightning_node->LookupInvoice(payment_hash);
    if (!inv) {
        throw JSONRPCError(RPC_INVALID_PARAMS, "Invoice not found");
    }

    QJsonObject result;
    result["payment_hash"] = hashHex;
    result["amount_mint"] = static_cast<qint64>(inv->amount_mint);
    result["description"] = QString::fromStdString(inv->description);
    result["created_time"] = static_cast<qint64>(inv->created_time);
    result["expiry"] = static_cast<qint64>(inv->expiry);
    result["status"] = inv->status == lightning::InvoiceData::Status::PAID ? "paid" :
                       inv->status == lightning::InvoiceData::Status::EXPIRED ? "expired" :
                       inv->status == lightning::InvoiceData::Status::CANCELLED ? "cancelled" : "unpaid";
    if (inv->status == lightning::InvoiceData::Status::PAID) {
        result["settled_time"] = static_cast<qint64>(inv->settled_time);
        if (inv->preimage) {
            result["preimage"] = QString::fromStdString(inv->preimage->ToString());
        }
    }

    return result;
}

static QJsonValue ln_cancelinvoice(const QJsonArray& params)
{
    RequireLightningNode();

    if (params.size() < 1) {
        throw JSONRPCError(RPC_INVALID_PARAMS, "Usage: ln_cancelinvoice <payment_hash>");
    }

    QString hashHex = params[0].toString();
    uint256 payment_hash = uint256S(hashHex.toStdString());

    bool success = g_lightning_node->CancelInvoice(payment_hash);

    QJsonObject result;
    result["success"] = success;

    return result;
}

// ============================================================================
// Routing Commands
// ============================================================================

static QJsonValue ln_findroute(const QJsonArray& params)
{
    RequireLightningNode();

    if (params.size() < 2) {
        throw JSONRPCError(RPC_INVALID_PARAMS,
            "Usage: ln_findroute <destination> <amount_mint> [max_hops]");
    }

    QString destHex = params[0].toString();
    qint64 amount = params[1].toVariant().toLongLong();
    size_t max_hops = params.size() > 2 ? params[2].toInt() : 20;

    lightning::NodeId dest;
    auto dest_bytes = ParseHex(destHex.toStdString());
    if (dest_bytes.size() < 33) {
        throw JSONRPCError(RPC_INVALID_PARAMS, "Invalid destination");
    }
    std::memcpy(dest.id.data(), dest_bytes.data(), 33);

    auto route = g_lightning_node->FindRoute(dest, amount, max_hops);

    if (!route) {
        QJsonObject result;
        result["success"] = false;
        result["error"] = "No route found";
        return result;
    }

    QJsonObject result;
    result["success"] = true;
    result["total_amount_mint"] = static_cast<qint64>(route->total_amount_mint);
    result["total_fees_mint"] = static_cast<qint64>(route->total_fees_mint);
    result["total_cltv_expiry"] = static_cast<int>(route->total_cltv_expiry);

    QJsonArray hops;
    for (const auto& hop : route->hops) {
        QJsonObject hopObj;
        hopObj["pubkey"] = QString::fromStdString(HexStr(hop.pubkey.GetData(), hop.pubkey.GetData() + hop.pubkey.GetSize()));
        hopObj["short_channel_id"] = QString::fromStdString(hop.short_channel_id.ToString());
        hopObj["fee_mint"] = static_cast<qint64>(hop.fee_mint);
        hopObj["cltv_expiry_delta"] = static_cast<int>(hop.cltv_expiry_delta);
        hops.append(hopObj);
    }
    result["hops"] = hops;

    return result;
}

static QJsonValue ln_describegraph(const QJsonArray& params)
{
    RequireLightningNode();

    auto graph = g_lightning_node->GetNetworkGraph();

    QJsonObject result;

    // Nodes
    QJsonArray nodes;
    for (const auto& node : graph.nodes) {
        QJsonObject obj;
        obj["node_id"] = QString::fromStdString(node.node_id.ToString());
        obj["alias"] = QString::fromStdString(node.alias);
        obj["last_update"] = static_cast<qint64>(node.last_update);
        nodes.append(obj);
    }
    result["nodes"] = nodes;

    // Channels
    QJsonArray channels;
    for (const auto& chan : graph.channels) {
        QJsonObject obj;
        obj["channel_id"] = QString::fromStdString(chan.channel_id.ToString());
        obj["node1"] = QString::fromStdString(chan.node1.ToString());
        obj["node2"] = QString::fromStdString(chan.node2.ToString());
        obj["capacity"] = static_cast<qint64>(chan.capacity);
        channels.append(obj);
    }
    result["channels"] = channels;

    return result;
}

// ============================================================================
// Backup Commands
// ============================================================================

static QJsonValue ln_exportchannelbackup(const QJsonArray& params)
{
    RequireLightningNode();

    auto backup = g_lightning_node->ExportChannelBackup();

    QJsonObject result;
    result["backup"] = QString::fromStdString(HexStr(backup));
    result["size"] = static_cast<int>(backup.size());

    return result;
}

static QJsonValue ln_verifychannelbackup(const QJsonArray& params)
{
    RequireLightningNode();

    if (params.size() < 1) {
        throw JSONRPCError(RPC_INVALID_PARAMS, "Usage: ln_verifychannelbackup <backup_hex>");
    }

    QString backupHex = params[0].toString();
    auto backup = ParseHex(backupHex.toStdString());

    bool valid = g_lightning_node->VerifyBackup(backup);

    QJsonObject result;
    result["valid"] = valid;

    return result;
}

// ============================================================================
// Fee Report
// ============================================================================

static QJsonValue ln_feereport(const QJsonArray& params)
{
    RequireLightningNode();

    auto report = g_lightning_node->GetFeeReport();

    QJsonObject result;
    result["total_fees_earned"] = static_cast<qint64>(report.total_fees_earned);
    result["total_fees_paid"] = static_cast<qint64>(report.total_fees_paid);
    result["num_forwards"] = static_cast<qint64>(report.num_forwards);
    result["num_payments"] = static_cast<qint64>(report.num_payments);

    return result;
}

// ============================================================================
// Registration
// ============================================================================

void RegisterLightningRPCCommands(CRPCTable& table)
{
    // Node
    table.Register("ln_getinfo", &ln_getinfo,
        "Get Lightning node information");
    table.Register("ln_getbalance", &ln_getbalance,
        "Get Lightning channel balances");

    // Peers
    table.Register("ln_connect", &ln_connect,
        "Connect to a Lightning peer");
    table.Register("ln_disconnect", &ln_disconnect,
        "Disconnect from a Lightning peer");
    table.Register("ln_listpeers", &ln_listpeers,
        "List connected Lightning peers");

    // Channels
    table.Register("ln_openchannel", &ln_openchannel,
        "Open a Lightning channel");
    table.Register("ln_closechannel", &ln_closechannel,
        "Close a Lightning channel");
    table.Register("ln_listchannels", &ln_listchannels,
        "List Lightning channels");
    table.Register("ln_channelbalance", &ln_channelbalance,
        "Get balance for a specific channel");
    table.Register("ln_pendingchannels", &ln_pendingchannels,
        "List pending Lightning channels");

    // Payments
    table.Register("ln_sendpayment", &ln_sendpayment,
        "Send a Lightning payment");
    table.Register("ln_keysend", &ln_keysend,
        "Send a spontaneous payment (no invoice)");
    table.Register("ln_trackpayment", &ln_trackpayment,
        "Track an in-flight payment");
    table.Register("ln_listpayments", &ln_listpayments,
        "List Lightning payments");

    // Invoices
    table.Register("ln_addinvoice", &ln_addinvoice,
        "Create a Lightning invoice");
    table.Register("ln_decodeinvoice", &ln_decodeinvoice,
        "Decode a Lightning invoice");
    table.Register("ln_listinvoices", &ln_listinvoices,
        "List Lightning invoices");
    table.Register("ln_lookupinvoice", &ln_lookupinvoice,
        "Lookup a specific invoice");
    table.Register("ln_cancelinvoice", &ln_cancelinvoice,
        "Cancel an unpaid invoice");

    // Routing
    table.Register("ln_findroute", &ln_findroute,
        "Find a payment route to a destination");
    table.Register("ln_describegraph", &ln_describegraph,
        "Describe the network graph");

    // Backup
    table.Register("ln_exportchannelbackup", &ln_exportchannelbackup,
        "Export static channel backup");
    table.Register("ln_verifychannelbackup", &ln_verifychannelbackup,
        "Verify a channel backup");

    // Fees
    table.Register("ln_feereport", &ln_feereport,
        "Get fee report");
}
