// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <rpc/server.h>
#include <rpc/cookie.h>

#include <util/logging.h>

#include <chrono>
#include <sstream>
#include <cstring>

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
    auto startTime = std::chrono::steady_clock::now();

    logging::GetLogger().Debug(logging::Category::RPC, "server.cpp:ExecuteRequest",
        "Received RPC request: method=" + request.method +
        " params_count=" + std::to_string(request.paramCount()));

    // Check warmup - return error unless callback allows request
    if (m_warmup) {
        // If no callback or callback returns false, reject the request
        if (!m_onWarmup || !m_onWarmup()) {
            logging::GetLogger().Debug(logging::Category::RPC, "server.cpp:ExecuteRequest",
                "Rejected request during warmup: method=" + request.method +
                " status=" + m_warmupStatus);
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
        logging::GetLogger().Debug(logging::Category::RPC, "server.cpp:ExecuteRequest",
            "Method not found: " + request.method);
        return JSONRPCResponse::makeError(
            RPCErrorCode::METHOD_NOT_FOUND,
            "Method not found: " + request.method,
            request.id);
    }

    // Handle help request
    if (request.fHelp) {
        logging::GetLogger().Debug(logging::Category::RPC, "server.cpp:ExecuteRequest",
            "Returning help for method: " + request.method);
        return JSONRPCResponse::success(JSONValue{cmd->getHelp()}, request.id);
    }

    // Execute
    try {
        ++m_stats.nRequests;
        JSONValue result = cmd->execute(request);

        auto endTime = std::chrono::steady_clock::now();
        auto durationMs = std::chrono::duration_cast<std::chrono::milliseconds>(endTime - startTime).count();
        logging::GetLogger().Debug(logging::Category::RPC, "server.cpp:ExecuteRequest",
            "RPC success: method=" + request.method + " duration_ms=" + std::to_string(durationMs));

        return JSONRPCResponse::success(std::move(result), request.id);
    } catch (const JSONRPCError& e) {
        ++m_stats.nErrors;
        auto endTime = std::chrono::steady_clock::now();
        auto durationMs = std::chrono::duration_cast<std::chrono::milliseconds>(endTime - startTime).count();
        logging::GetLogger().Debug(logging::Category::RPC, "server.cpp:ExecuteRequest",
            "RPC error: method=" + request.method + " code=" + std::to_string(static_cast<int>(e.code())) +
            " message=" + std::string(e.what()) + " duration_ms=" + std::to_string(durationMs));
        return JSONRPCResponse::makeError(e.code(), e.what(), request.id);
    } catch (const std::exception& e) {
        // Security: Log the actual error server-side, return generic message to client
        ++m_stats.nErrors;
        auto endTime = std::chrono::steady_clock::now();
        auto durationMs = std::chrono::duration_cast<std::chrono::milliseconds>(endTime - startTime).count();
        logging::GetLogger().Error(
            logging::Category::RPC,
            "server.cpp:ExecuteRequest",
            std::string("Internal error in RPC method '") + request.method + "': " + e.what() +
            " duration_ms=" + std::to_string(durationMs));
        return JSONRPCResponse::makeError(
            RPCErrorCode::INTERNAL_ERROR,
            "Internal server error",
            request.id);
    }
}

std::string RPCServer::ExecuteRequest(const std::string& requestStr)
{
    // Security: Enforce maximum request size to prevent DoS
    if (requestStr.size() > m_options.maxRequestSize) {
        logging::GetLogger().Debug(logging::Category::RPC, "server.cpp:ExecuteRequest",
            "Request rejected: size=" + std::to_string(requestStr.size()) +
            " max=" + std::to_string(m_options.maxRequestSize));
        auto resp = JSONRPCResponse::makeError(
            RPCErrorCode::INVALID_REQUEST,
            "Request exceeds maximum size",
            nullptr);
        return resp.write();
    }

    m_stats.nBytesRecv += requestStr.size();

    // Parse request
    auto reqOpt = JSONRPCRequest::parse(requestStr);
    if (!reqOpt) {
        logging::GetLogger().Debug(logging::Category::RPC, "server.cpp:ExecuteRequest",
            "Failed to parse RPC request: size=" + std::to_string(requestStr.size()));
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

std::string RPCServer::ExecuteRequest(const std::string& requestStr, const std::string& authHeader)
{
    // Security: Check authentication before processing request
    if (!CheckAuth(authHeader)) {
        logging::GetLogger().Debug(logging::Category::RPC, "server.cpp:ExecuteRequest",
            "Authentication failed: auth_header_present=" + std::string(authHeader.empty() ? "false" : "true"));
        auto resp = JSONRPCResponse::makeError(
            RPCErrorCode::INVALID_REQUEST,
            "Authorization required",
            nullptr);
        return resp.write();
    }

    return ExecuteRequest(requestStr);
}

bool RPCServer::RequiresAuth() const
{
    // Auth is required if explicit credentials or cookie auth is configured
    return !m_options.rpcuser.empty() || !m_options.rpcpassword.empty() || m_useCookieAuth;
}

bool RPCServer::InitCookieAuth()
{
    // If explicit credentials are configured, don't use cookie auth
    if (!IsCookieAuthEnabled(m_options.rpcuser, m_options.rpcpassword)) {
        m_useCookieAuth = false;
        return true;
    }

    // Need datadir for cookie file
    if (m_options.datadir.empty()) {
        logging::GetLogger().Warning(
            logging::Category::RPC,
            "server.cpp:InitCookieAuth",
            "No data directory configured for cookie authentication");
        return false;
    }

    // Generate the cookie
    auto result = GenerateAuthCookie(m_options.datadir, m_cookieUser, m_cookiePassword);
    if (result == GenerateAuthCookieResult::OK) {
        m_useCookieAuth = true;
        logging::GetLogger().Info(
            logging::Category::RPC,
            "server.cpp:InitCookieAuth",
            "Cookie authentication enabled");
        return true;
    } else if (result == GenerateAuthCookieResult::DISABLED) {
        m_useCookieAuth = false;
        return true;
    } else {
        logging::GetLogger().Error(
            logging::Category::RPC,
            "server.cpp:InitCookieAuth",
            "Failed to generate authentication cookie");
        return false;
    }
}

void RPCServer::CleanupCookieAuth()
{
    if (m_useCookieAuth && !m_options.datadir.empty()) {
        DeleteAuthCookie(m_options.datadir);
        m_useCookieAuth = false;
        m_cookieUser.clear();
        m_cookiePassword.clear();
    }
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

// Base64 decoding table for auth header parsing
static const int8_t BASE64_DECODE_TABLE[256] = {
    -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
    -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
    -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, 62, -1, -1, -1, 63,
    52, 53, 54, 55, 56, 57, 58, 59, 60, 61, -1, -1, -1, -1, -1, -1,
    -1,  0,  1,  2,  3,  4,  5,  6,  7,  8,  9, 10, 11, 12, 13, 14,
    15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, -1, -1, -1, -1, -1,
    -1, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40,
    41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, -1, -1, -1, -1, -1,
    -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
    -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
    -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
    -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
    -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
    -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
    -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
    -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
};

static std::optional<std::string> Base64DecodeAuth(const std::string& encoded)
{
    std::string result;
    result.reserve((encoded.size() * 3) / 4);

    int val = 0;
    int valb = -8;

    for (char c : encoded) {
        if (c == '=') break;  // Padding

        int8_t d = BASE64_DECODE_TABLE[static_cast<uint8_t>(c)];
        if (d == -1) {
            // Invalid character - reject entire string
            return std::nullopt;
        }

        val = (val << 6) + d;
        valb += 6;
        if (valb >= 0) {
            result.push_back(static_cast<char>((val >> valb) & 0xFF));
            valb -= 8;
        }
    }

    return result;
}

bool RPCServer::CheckAuth(const std::string& authHeader) const
{
    // If no credentials configured and no cookie auth, auth is not required
    if (m_options.rpcuser.empty() && m_options.rpcpassword.empty() && !m_useCookieAuth) {
        return true;
    }

    // Require auth header when credentials are configured
    if (authHeader.empty()) {
        return false;
    }

    // Must start with "Basic "
    static const std::string BASIC_PREFIX = "Basic ";
    if (authHeader.size() < BASIC_PREFIX.size() ||
        authHeader.compare(0, BASIC_PREFIX.size(), BASIC_PREFIX) != 0) {
        return false;
    }

    // Decode Base64 credentials
    std::string encodedCreds = authHeader.substr(BASIC_PREFIX.size());

    // Trim any whitespace
    while (!encodedCreds.empty() && (encodedCreds.back() == ' ' || encodedCreds.back() == '\t')) {
        encodedCreds.pop_back();
    }

    auto decodedOpt = Base64DecodeAuth(encodedCreds);
    if (!decodedOpt) {
        return false;  // Invalid Base64
    }

    const std::string& decoded = *decodedOpt;

    // Find colon separator between user and password
    size_t colonPos = decoded.find(':');
    if (colonPos == std::string::npos) {
        return false;  // Invalid format
    }

    std::string user = decoded.substr(0, colonPos);
    std::string password = decoded.substr(colonPos + 1);

    // Determine which credentials to check against
    std::string expectedUser;
    std::string expectedPassword;

    if (m_useCookieAuth && user == COOKIE_AUTH_USER) {
        // Cookie authentication
        expectedUser = m_cookieUser;
        expectedPassword = m_cookiePassword;
    } else if (!m_options.rpcuser.empty()) {
        // Explicit RPC credentials
        expectedUser = m_options.rpcuser;
        expectedPassword = m_options.rpcpassword;
    } else if (m_useCookieAuth) {
        // Only cookie auth is available, but wrong username
        return false;
    } else {
        // No authentication configured
        return true;
    }

    // Constant-time comparison to prevent timing attacks
    bool userMatch = (user.size() == expectedUser.size());
    bool passMatch = (password.size() == expectedPassword.size());

    // XOR each byte to avoid timing leaks
    volatile uint8_t userDiff = 0;
    for (size_t i = 0; i < expectedUser.size(); ++i) {
        if (i < user.size()) {
            userDiff |= static_cast<uint8_t>(user[i] ^ expectedUser[i]);
        } else {
            userDiff |= 1;
        }
    }

    volatile uint8_t passDiff = 0;
    for (size_t i = 0; i < expectedPassword.size(); ++i) {
        if (i < password.size()) {
            passDiff |= static_cast<uint8_t>(password[i] ^ expectedPassword[i]);
        } else {
            passDiff |= 1;
        }
    }

    return userMatch && passMatch && (userDiff == 0) && (passDiff == 0);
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
