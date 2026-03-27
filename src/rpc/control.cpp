// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <rpc/control.h>

#include <blockfilter/blockfilterindex.h>
#include <storage/addrindex.h>
#include <storage/txindex.h>

#include <algorithm>
#include <chrono>
#include <sstream>

namespace rpc {

// Global shutdown callback
static std::function<void()> g_shutdownCallback;
static int64_t g_startTime = 0;

void SetShutdownCallback(std::function<void()> callback)
{
    g_shutdownCallback = std::move(callback);
}

// ============================================================================
// help
// ============================================================================

JSONValue help(const JSONRPCRequest& request)
{
    auto& server = GetRPCServer();

    std::string filter;
    if (request.paramCount() >= 1 && request.getParam(0).isString()) {
        filter = request.getParam(0).getString();
    }

    if (!filter.empty()) {
        // Return help for specific command
        const auto* cmd = server.GetCommand(filter);
        if (!cmd) {
            throw JSONRPCError(RPCErrorCode::METHOD_NOT_FOUND, "Unknown command: " + filter);
        }
        return JSONValue{cmd->getHelp()};
    }

    // Return list of all commands
    auto names = server.GetCommandNames();
    std::sort(names.begin(), names.end());

    std::ostringstream ss;
    ss << "== Blockchain ==\n";
    for (const auto& name : names) {
        const auto* cmd = server.GetCommand(name);
        if (cmd && cmd->category == RPCCategory::BLOCKCHAIN) {
            ss << name << "\n";
        }
    }

    ss << "\n== Control ==\n";
    for (const auto& name : names) {
        const auto* cmd = server.GetCommand(name);
        if (cmd && cmd->category == RPCCategory::CONTROL) {
            ss << name << "\n";
        }
    }

    ss << "\n== Network ==\n";
    for (const auto& name : names) {
        const auto* cmd = server.GetCommand(name);
        if (cmd && cmd->category == RPCCategory::NETWORK) {
            ss << name << "\n";
        }
    }

    ss << "\n== Util ==\n";
    for (const auto& name : names) {
        const auto* cmd = server.GetCommand(name);
        if (cmd && cmd->category == RPCCategory::UTIL) {
            ss << name << "\n";
        }
    }

    return JSONValue{ss.str()};
}

// ============================================================================
// stop
// ============================================================================

JSONValue stop(const JSONRPCRequest& request)
{
    if (g_shutdownCallback) {
        g_shutdownCallback();
    }
    return JSONValue{"INTcoin server stopping"};
}

// ============================================================================
// uptime
// ============================================================================

JSONValue uptime(const JSONRPCRequest& request)
{
    if (g_startTime == 0) {
        g_startTime = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
    }

    int64_t now = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();

    return JSONValue{now - g_startTime};
}

// ============================================================================
// getmemoryinfo
// ============================================================================

JSONValue getmemoryinfo(const JSONRPCRequest& request)
{
    JSONObject result;

    // Memory usage info (simplified)
    JSONObject locked;
    locked.emplace_back("used", JSONValue{0});
    locked.emplace_back("free", JSONValue{0});
    locked.emplace_back("total", JSONValue{0});
    locked.emplace_back("locked", JSONValue{0});
    locked.emplace_back("chunks_used", JSONValue{0});
    locked.emplace_back("chunks_free", JSONValue{0});

    result.emplace_back("locked", JSONValue{std::move(locked)});

    return JSONValue{std::move(result)};
}

// ============================================================================
// logging
// ============================================================================

JSONValue logging(const JSONRPCRequest& request)
{
    // Return current logging categories (simplified)
    JSONObject result;
    result.emplace_back("net", JSONValue{true});
    result.emplace_back("mempool", JSONValue{true});
    result.emplace_back("validation", JSONValue{true});
    result.emplace_back("rpc", JSONValue{true});

    return JSONValue{std::move(result)};
}

// ============================================================================
// getrpcinfo
// ============================================================================

JSONValue getrpcinfo(const JSONRPCRequest& request)
{
    auto& server = GetRPCServer();
    auto stats = server.GetStats();

    JSONObject result;

    // Active commands
    JSONArray activeCommands;
    // In a real implementation, we'd track currently executing commands
    // For now, return empty array
    result.emplace_back("active_commands", JSONValue{std::move(activeCommands)});

    // Logged in users (we don't track this)
    result.emplace_back("logpath", JSONValue{""});

    // RPC statistics
    JSONObject statsObj;
    statsObj.emplace_back("requests", JSONValue{static_cast<int64_t>(stats.nRequests)});
    statsObj.emplace_back("errors", JSONValue{static_cast<int64_t>(stats.nErrors)});
    statsObj.emplace_back("bytes_sent", JSONValue{static_cast<int64_t>(stats.nBytesSent)});
    statsObj.emplace_back("bytes_recv", JSONValue{static_cast<int64_t>(stats.nBytesRecv)});
    statsObj.emplace_back("start_time", JSONValue{stats.nStartTime});
    result.emplace_back("stats", JSONValue{std::move(statsObj)});

    // Server info
    result.emplace_back("is_warmup", JSONValue{server.IsInWarmup()});
    if (server.IsInWarmup()) {
        result.emplace_back("warmup_status", JSONValue{server.GetWarmupStatus()});
    }

    // Command count
    auto cmdNames = server.GetCommandNames();
    result.emplace_back("command_count", JSONValue{static_cast<int64_t>(cmdNames.size())});

    return JSONValue{std::move(result)};
}

// ============================================================================
// getindexinfo
// ============================================================================

JSONValue getindexinfo(const JSONRPCRequest& request)
{
    // Check for optional index_name parameter
    std::string indexName;
    if (request.paramCount() > 0 && request.getParam(0).isString()) {
        indexName = request.getParam(0).getString();
    }

    JSONObject result;

    // Transaction index
    if (indexName.empty() || indexName == "txindex") {
        JSONObject txindex;
        if (storage::IsTxIndexEnabled()) {
            auto& index = storage::GetTxIndex();
            txindex.emplace_back("synced", JSONValue{true});
            txindex.emplace_back("best_block_height", JSONValue{static_cast<int64_t>(index.GetBestBlockHeight())});
            txindex.emplace_back("tx_count", JSONValue{static_cast<int64_t>(index.GetTxCount())});
        } else {
            txindex.emplace_back("synced", JSONValue{false});
            txindex.emplace_back("best_block_height", JSONValue{0});
        }
        result.emplace_back("txindex", JSONValue{std::move(txindex)});
    }

    // Address index
    if (indexName.empty() || indexName == "addrindex") {
        JSONObject addrindex;
        auto& index = storage::GetAddressIndex();
        if (index.IsInitialized()) {
            auto stats = index.GetStats();
            addrindex.emplace_back("synced", JSONValue{true});
            addrindex.emplace_back("best_block_height", JSONValue{static_cast<int64_t>(stats.best_height)});
            addrindex.emplace_back("address_count", JSONValue{static_cast<int64_t>(stats.address_count)});
            addrindex.emplace_back("entry_count", JSONValue{static_cast<int64_t>(stats.entry_count)});
        } else {
            addrindex.emplace_back("synced", JSONValue{false});
            addrindex.emplace_back("best_block_height", JSONValue{0});
        }
        result.emplace_back("addrindex", JSONValue{std::move(addrindex)});
    }

    // Block filter index (BIP 157/158)
    if (indexName.empty() || indexName == "basic block filter index") {
        JSONObject blockfilterindex;
        if (blockfilter::IsBlockFilterIndexEnabled()) {
            auto& index = blockfilter::GetBasicBlockFilterIndex();
            auto stats = index.GetStats();
            blockfilterindex.emplace_back("synced", JSONValue{stats.synced});
            blockfilterindex.emplace_back("best_block_height", JSONValue{static_cast<int64_t>(stats.best_height)});
            blockfilterindex.emplace_back("filter_count", JSONValue{static_cast<int64_t>(stats.filter_count)});
        } else {
            blockfilterindex.emplace_back("synced", JSONValue{false});
            blockfilterindex.emplace_back("best_block_height", JSONValue{0});
        }
        result.emplace_back("basic block filter index", JSONValue{std::move(blockfilterindex)});
    }

    return JSONValue{std::move(result)};
}

// ============================================================================
// echo
// ============================================================================

JSONValue echo(const JSONRPCRequest& request)
{
    // Echo back the parameters (for testing)
    return request.params;
}

// ============================================================================
// Registration
// ============================================================================

void RegisterControlRPCCommands(RPCServer& server)
{
    // Set start time
    g_startTime = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();

    std::vector<RPCCommand> commands = {
        {
            "help",
            RPCCategory::CONTROL,
            "List all commands, or get help for a specified command.",
            {
                {"command", RPCArg::Type::STR, RPCArg::Flags::OPT, "The command to get help on"}
            },
            {RPCResult::Type::STR, "help text"},
            {"help", "help \"getblockchaininfo\""},
            help
        },
        {
            "stop",
            RPCCategory::CONTROL,
            "Request a graceful shutdown of INTcoin Core.",
            {},
            {RPCResult::Type::STR, "shutdown message"},
            {"stop"},
            stop
        },
        {
            "uptime",
            RPCCategory::CONTROL,
            "Returns the total uptime of the server in seconds.",
            {},
            {RPCResult::Type::NUM, "uptime in seconds"},
            {"uptime"},
            uptime
        },
        {
            "getmemoryinfo",
            RPCCategory::CONTROL,
            "Returns an object containing information about memory usage.",
            {},
            {RPCResult::Type::OBJ, "memory info"},
            {"getmemoryinfo"},
            getmemoryinfo
        },
        {
            "logging",
            RPCCategory::CONTROL,
            "Gets and sets the logging configuration.",
            {},
            {RPCResult::Type::OBJ, "logging categories"},
            {"logging"},
            logging
        },
        {
            "getrpcinfo",
            RPCCategory::CONTROL,
            "Returns details of the RPC server.",
            {},
            {RPCResult::Type::OBJ, "RPC server info including stats and active commands"},
            {"getrpcinfo"},
            getrpcinfo
        },
        {
            "getindexinfo",
            RPCCategory::CONTROL,
            "Returns the status of one or all available indices currently running in the node.",
            {
                {"index_name", RPCArg::Type::STR, RPCArg::Flags::OPT, "The specific index to check status for"}
            },
            {RPCResult::Type::OBJ, "Index status info"},
            {"getindexinfo"},
            getindexinfo
        },
        {
            "echo",
            RPCCategory::HIDDEN,
            "Simply echo back the input arguments (for testing).",
            {},
            {RPCResult::Type::ANY, "input parameters"},
            {},
            echo
        },
    };

    server.RegisterCommands(std::move(commands));
}

} // namespace rpc
