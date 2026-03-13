// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <rpc/server.h>

#include <chrono>
#include <sstream>

namespace rpc {

// ============================================================================
// RPCCategory string conversion
// ============================================================================

const char* RPCCategoryString(RPCCategory category)
{
    switch (category) {
        case RPCCategory::BLOCKCHAIN: return "blockchain";
        case RPCCategory::CONTROL: return "control";
        case RPCCategory::GENERATING: return "generating";
        case RPCCategory::MINING: return "mining";
        case RPCCategory::NETWORK: return "network";
        case RPCCategory::RAWTRANSACTIONS: return "rawtransactions";
        case RPCCategory::UTIL: return "util";
        case RPCCategory::WALLET: return "wallet";
        case RPCCategory::HIDDEN: return "hidden";
        default: return "unknown";
    }
}

// ============================================================================
// RPCCommand implementation
// ============================================================================

JSONValue RPCCommand::execute(const JSONRPCRequest& request) const
{
    if (!handler) {
        throw JSONRPCError(RPCErrorCode::METHOD_NOT_FOUND, "Method not implemented");
    }
    return handler(request);
}

std::string RPCCommand::getHelp() const
{
    std::ostringstream ss;

    // Command name and args
    ss << name;
    for (const auto& arg : args) {
        if (arg.isOptional()) {
            ss << " ( " << arg.name << " )";
        } else {
            ss << " " << arg.name;
        }
    }
    ss << "\n\n";

    // Description
    if (!description.empty()) {
        ss << description << "\n\n";
    }

    // Arguments
    if (!args.empty()) {
        ss << "Arguments:\n";
        for (size_t i = 0; i < args.size(); ++i) {
            const auto& arg = args[i];
            ss << i + 1 << ". " << arg.name;
            ss << " (";
            switch (arg.type) {
                case RPCArg::Type::STR: ss << "string"; break;
                case RPCArg::Type::STR_HEX: ss << "hex string"; break;
                case RPCArg::Type::NUM: ss << "numeric"; break;
                case RPCArg::Type::AMOUNT: ss << "amount"; break;
                case RPCArg::Type::BOOL: ss << "boolean"; break;
                case RPCArg::Type::OBJ: ss << "object"; break;
                case RPCArg::Type::ARR: ss << "array"; break;
            }
            if (arg.isOptional()) {
                ss << ", optional";
                if (!arg.defaultVal.empty()) {
                    ss << ", default=" << arg.defaultVal;
                }
            } else {
                ss << ", required";
            }
            ss << ")";
            if (!arg.description.empty()) {
                ss << " " << arg.description;
            }
            ss << "\n";
        }
        ss << "\n";
    }

    // Result
    if (result.type != RPCResult::Type::NONE) {
        ss << "Result:\n";
        if (!result.description.empty()) {
            ss << result.description << "\n";
        }
        ss << "\n";
    }

    // Examples
    if (!examples.empty()) {
        ss << "Examples:\n";
        for (const auto& ex : examples) {
            ss << "> intcoin-cli " << ex << "\n";
        }
    }

    return ss.str();
}

// ============================================================================
// RPCServer implementation
// ============================================================================

// Global RPC server
static std::unique_ptr<RPCServer> g_rpcServer;

RPCServer::RPCServer() = default;

RPCServer::RPCServer(const RPCServerOptions& options)
    : m_options{options}
{
}

RPCServer::~RPCServer()
{
    Stop();
}

bool RPCServer::Start()
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (m_running) {
        return true;
    }

    m_stats.nStartTime = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();

    m_running = true;

    // In a real implementation, we would start HTTP server threads here

    return true;
}

void RPCServer::Stop()
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_running) {
        return;
    }

    m_running = false;

    if (m_onStopped) {
        m_onStopped();
    }
}

bool RPCServer::IsRunning() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_running;
}

void RPCServer::RegisterCommand(RPCCommand command)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_commands[command.name] = std::move(command);
}

void RPCServer::RegisterCommands(std::vector<RPCCommand> commands)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    for (auto& cmd : commands) {
        m_commands[cmd.name] = std::move(cmd);
    }
}

void RPCServer::UnregisterCommand(const std::string& name)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_commands.erase(name);
}

std::vector<std::string> RPCServer::GetCommandNames() const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    std::vector<std::string> names;
    names.reserve(m_commands.size());

    for (const auto& [name, cmd] : m_commands) {
        names.push_back(name);
    }

    return names;
}

const RPCCommand* RPCServer::GetCommand(const std::string& name) const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_commands.find(name);
    if (it != m_commands.end()) {
        return &it->second;
    }

    return nullptr;
}

JSONRPCResponse RPCServer::ExecuteRequest(const JSONRPCRequest& request)
{
    // Check warmup - return error unless callback allows request
    if (m_warmup) {
        // If no callback or callback returns false, reject the request
        if (!m_onWarmup || !m_onWarmup()) {
            return JSONRPCResponse::makeError(
                RPCErrorCode::IN_WARMUP,
                "Server is warming up: " + m_warmupStatus,
                request.id);
        }
    }

    // Find command
    const RPCCommand* cmd = GetCommand(request.method);
    if (!cmd) {
        ++m_stats.nErrors;
        return JSONRPCResponse::makeError(
            RPCErrorCode::METHOD_NOT_FOUND,
            "Method not found: " + request.method,
            request.id);
    }

    // Handle help request
    if (request.fHelp) {
        return JSONRPCResponse::success(JSONValue{cmd->getHelp()}, request.id);
    }

    // Execute
    try {
        ++m_stats.nRequests;
        JSONValue result = cmd->execute(request);
        return JSONRPCResponse::success(std::move(result), request.id);
    } catch (const JSONRPCError& e) {
        ++m_stats.nErrors;
        return JSONRPCResponse::makeError(e.code(), e.what(), request.id);
    } catch (const std::exception& e) {
        ++m_stats.nErrors;
        return JSONRPCResponse::makeError(
            RPCErrorCode::INTERNAL_ERROR,
            std::string("Internal error: ") + e.what(),
            request.id);
    }
}

std::string RPCServer::ExecuteRequest(const std::string& requestStr)
{
    m_stats.nBytesRecv += requestStr.size();

    // Parse request
    auto reqOpt = JSONRPCRequest::parse(requestStr);
    if (!reqOpt) {
        auto resp = JSONRPCResponse::makeError(
            RPCErrorCode::PARSE_ERROR,
            "Parse error",
            nullptr);
        std::string result = resp.write();
        m_stats.nBytesSent += result.size();
        return result;
    }

    // Execute
    auto response = ExecuteRequest(*reqOpt);
    std::string result = response.write();
    m_stats.nBytesSent += result.size();
    return result;
}

RPCServerStats RPCServer::GetStats() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_stats;
}

void RPCServer::OnWarmup(std::function<bool()> callback)
{
    m_onWarmup = std::move(callback);
}

void RPCServer::OnStopped(std::function<void()> callback)
{
    m_onStopped = std::move(callback);
}

void RPCServer::SetWarmupFinished()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_warmup = false;
}

bool RPCServer::IsInWarmup() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_warmup;
}

std::string RPCServer::GetWarmupStatus() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_warmupStatus;
}

void RPCServer::SetWarmupStatus(const std::string& status)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_warmupStatus = status;
}

bool RPCServer::CheckAuth(const std::string& authHeader) const
{
    // Basic auth: "Basic base64(user:pass)"
    if (m_options.rpcuser.empty() && m_options.rpcpassword.empty()) {
        return true;  // No auth required
    }

    // In a real implementation, we would decode and verify the auth header
    return !authHeader.empty();
}

// ============================================================================
// Global functions
// ============================================================================

RPCServer& GetRPCServer()
{
    if (!g_rpcServer) {
        g_rpcServer = std::make_unique<RPCServer>();
    }
    return *g_rpcServer;
}

void InitRPCServer(const RPCServerOptions& options)
{
    g_rpcServer = std::make_unique<RPCServer>(options);
}

// Global command table
static CRPCTable g_rpcTable;

CRPCTable& GetRPCTable()
{
    return g_rpcTable;
}

void RegisterAllRPCCommands(RPCServer& server)
{
    server.RegisterCommands(std::move(g_rpcTable.commands));
}

} // namespace rpc
