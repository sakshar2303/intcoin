// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_RPC_SERVER_H
#define INTCOIN_RPC_SERVER_H

#include <rpc/request.h>

#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace rpc {

/**
 * RPC command argument info.
 */
struct RPCArg {
    enum class Type {
        STR,
        STR_HEX,
        NUM,
        AMOUNT,
        BOOL,
        OBJ,
        ARR,
    };

    enum class Flags {
        NONE = 0,
        OPT = 1,  // Optional argument (not OPTIONAL - conflicts with Windows macro)
    };

    std::string name;
    Type type;
    Flags flags{Flags::NONE};
    std::string description;
    std::string defaultVal{};

    bool isOptional() const {
        return static_cast<int>(flags) & static_cast<int>(Flags::OPT);
    }
};

/**
 * RPC command result info.
 */
struct RPCResult {
    enum class Type {
        NONE,
        STR,
        STR_HEX,
        NUM,
        NUM_TIME,
        BOOL,
        OBJ,
        ARR,
        ANY,
    };

    Type type{Type::NONE};
    std::string description;
};

/**
 * RPC command category.
 */
enum class RPCCategory {
    BLOCKCHAIN,
    CONTROL,
    GENERATING,
    MINING,
    NETWORK,
    RAWTRANSACTIONS,
    UTIL,
    WALLET,
    HIDDEN,
};

const char* RPCCategoryString(RPCCategory category);

/**
 * RPC command handler function.
 */
using RPCHandler = std::function<JSONValue(const JSONRPCRequest&)>;

/**
 * RPC command definition.
 */
struct RPCCommand {
    std::string name;
    RPCCategory category;
    std::string description;
    std::vector<RPCArg> args;
    RPCResult result;
    std::vector<std::string> examples;
    RPCHandler handler;

    /**
     * Execute the command.
     */
    JSONValue execute(const JSONRPCRequest& request) const;

    /**
     * Get help text.
     */
    std::string getHelp() const;
};

/**
 * RPC server options.
 */
struct RPCServerOptions {
    std::string bind{"127.0.0.1"};
    uint16_t port{2211};
    std::string rpcuser;
    std::string rpcpassword;
    std::filesystem::path datadir;  // For cookie authentication
    int threads{4};
    size_t maxRequestSize{1024 * 1024};  // 1 MB
    int64_t timeout{30};  // seconds
};

/**
 * RPC server statistics.
 */
struct RPCServerStats {
    uint64_t nRequests{0};
    uint64_t nErrors{0};
    uint64_t nBytesSent{0};
    uint64_t nBytesRecv{0};
    int64_t nStartTime{0};
};

/**
 * RPC server.
 *
 * Handles JSON-RPC requests over HTTP.
 */
class RPCServer {
public:
    RPCServer();
    explicit RPCServer(const RPCServerOptions& options);
    ~RPCServer();

    /**
     * Start the server.
     */
    bool Start();

    /**
     * Stop the server.
     */
    void Stop();

    /**
     * Check if server is running.
     */
    bool IsRunning() const;

    /**
     * Register an RPC command.
     */
    void RegisterCommand(RPCCommand command);

    /**
     * Register multiple commands.
     */
    void RegisterCommands(std::vector<RPCCommand> commands);

    /**
     * Unregister a command.
     */
    void UnregisterCommand(const std::string& name);

    /**
     * Get list of registered commands.
     */
    std::vector<std::string> GetCommandNames() const;

    /**
     * Get command by name.
     */
    const RPCCommand* GetCommand(const std::string& name) const;

    /**
     * Execute a request.
     */
    JSONRPCResponse ExecuteRequest(const JSONRPCRequest& request);

    /**
     * Execute a request from JSON string.
     */
    std::string ExecuteRequest(const std::string& requestStr);

    /**
     * Get server statistics.
     */
    RPCServerStats GetStats() const;

    /**
     * Set signal handlers.
     */
    void OnWarmup(std::function<bool()> callback);
    void OnStopped(std::function<void()> callback);

    /**
     * Signal that warmup is complete.
     */
    void SetWarmupFinished();

    /**
     * Check if in warmup mode.
     */
    bool IsInWarmup() const;

    /**
     * Get warmup status message.
     */
    std::string GetWarmupStatus() const;
    void SetWarmupStatus(const std::string& status);

    /**
     * Execute a request with authentication check.
     * @param requestStr The JSON-RPC request string
     * @param authHeader The HTTP Authorization header (e.g., "Basic dXNlcjpwYXNz")
     * @return JSON-RPC response string
     */
    std::string ExecuteRequest(const std::string& requestStr, const std::string& authHeader);

    /**
     * Check if authentication is required for this server.
     */
    bool RequiresAuth() const;

    /**
     * Initialize cookie authentication.
     * Generates a new cookie file if no rpcuser/rpcpassword is configured.
     * @return true if cookie was generated or not needed
     */
    bool InitCookieAuth();

    /**
     * Clean up cookie authentication on shutdown.
     */
    void CleanupCookieAuth();

private:
    bool CheckAuth(const std::string& authHeader) const;

    RPCServerOptions m_options;
    mutable std::mutex m_mutex;
    std::unordered_map<std::string, RPCCommand> m_commands;
    RPCServerStats m_stats;
    bool m_running{false};
    bool m_warmup{true};
    std::string m_warmupStatus{"Starting..."};

    // Cookie authentication
    std::string m_cookieUser;
    std::string m_cookiePassword;
    bool m_useCookieAuth{false};

    std::function<bool()> m_onWarmup;
    std::function<void()> m_onStopped;
};

/**
 * Global RPC server instance.
 */
RPCServer& GetRPCServer();

/**
 * Initialize the global RPC server.
 */
void InitRPCServer(const RPCServerOptions& options);

/**
 * Register standard commands.
 */
void RegisterAllRPCCommands(RPCServer& server);

/**
 * Table of all RPC commands (for registration).
 */
struct CRPCTable {
    std::vector<RPCCommand> commands;

    void appendCommand(RPCCommand cmd) {
        commands.push_back(std::move(cmd));
    }
};

/**
 * Get the global command table.
 */
CRPCTable& GetRPCTable();

/**
 * Helper macro for defining RPC commands.
 */
#define RPC_COMMAND(name, cat, fn) \
    RPCCommand{name, cat, "", {}, {}, {}, fn}

} // namespace rpc

#endif // INTCOIN_RPC_SERVER_H
