// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_RPC_HTTPSERVER_H
#define INTCOIN_RPC_HTTPSERVER_H

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace rpc {

/**
 * HTTP server configuration.
 */
struct HTTPServerConfig {
    std::string bindAddress{"127.0.0.1"};
    uint16_t port{2211};
    int threads{4};
    size_t maxRequestSize{1024 * 1024};  // 1 MB
    int64_t timeout{30};  // seconds
};

/**
 * HTTP request handler callback.
 * Returns HTTP response body.
 */
using HTTPRequestHandler = std::function<std::string(
    const std::string& method,
    const std::string& path,
    const std::string& body,
    const std::string& authHeader
)>;

/**
 * Simple HTTP server for RPC.
 *
 * Handles HTTP POST requests on the root path and passes them
 * to the RPC request handler.
 */
class HTTPServer {
public:
    HTTPServer();
    explicit HTTPServer(const HTTPServerConfig& config);
    ~HTTPServer();

    // Non-copyable
    HTTPServer(const HTTPServer&) = delete;
    HTTPServer& operator=(const HTTPServer&) = delete;

    /**
     * Set the request handler.
     */
    void SetHandler(HTTPRequestHandler handler);

    /**
     * Start the server.
     * @return true on success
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
     * Get server port.
     */
    uint16_t GetPort() const { return m_config.port; }

private:
    void AcceptLoop();
    void HandleConnection(int clientSocket);
    std::string ParseHTTPRequest(const std::string& request,
                                  std::string& method,
                                  std::string& path,
                                  std::string& body,
                                  std::string& authHeader);
    std::string BuildHTTPResponse(int statusCode,
                                   const std::string& statusText,
                                   const std::string& body);

    HTTPServerConfig m_config;
    HTTPRequestHandler m_handler;
    int m_serverSocket{-1};
    std::atomic<bool> m_running{false};
    std::thread m_acceptThread;
    std::vector<std::thread> m_workerThreads;
};

/**
 * Initialize and start the global HTTP RPC server.
 *
 * @param config Server configuration
 * @param handler Request handler function
 * @return true on success
 */
bool StartHTTPRPCServer(const HTTPServerConfig& config, HTTPRequestHandler handler);

/**
 * Stop the global HTTP RPC server.
 */
void StopHTTPRPCServer();

/**
 * Check if HTTP RPC server is running.
 */
bool IsHTTPRPCRunning();

} // namespace rpc

#endif // INTCOIN_RPC_HTTPSERVER_H
