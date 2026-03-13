// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <rpc/control.h>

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
                {"command", RPCArg::Type::STR, RPCArg::Flags::OPTIONAL, "The command to get help on"}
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
