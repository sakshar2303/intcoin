// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_REST_H
#define INTCOIN_REST_H

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <thread>
#include <vector>

// Forward declarations
namespace node { class Node; }

namespace rest {

/**
 * REST server configuration.
 */
struct RESTConfig {
    std::string bindAddress{"0.0.0.0"};
    uint16_t port{2212};  // Default: RPC port + 1
    int64_t timeout{30};  // seconds
};

/**
 * Supported response formats for REST endpoints.
 */
enum class RetFormat {
    JSON,
    HEX,
    BINARY,
    UNDEF
};

/**
 * Parse format extension from path (e.g., ".json", ".hex", ".bin").
 *
 * @param path    Input path, modified to remove extension
 * @return Detected format
 */
RetFormat ParseFormat(std::string& path);

/**
 * Lightweight REST API server for intcoind.
 *
 * Provides read-only access to blockchain data without authentication.
 * Separate from the RPC server (which requires auth) and the block
 * explorer (which serves HTML).
 *
 * Endpoints:
 *   GET /rest/block/<hash>.<format>
 *   GET /rest/block/notxdetails/<hash>.<format>
 *   GET /rest/headers/<count>/<hash>.<format>
 *   GET /rest/tx/<hash>.<format>
 *   GET /rest/blockhashbyheight/<height>.<format>
 *   GET /rest/chaininfo.json
 *   GET /rest/mempool/info.json
 *   GET /rest/mempool/contents.json
 *   GET /rest/getutxos/<checkmempool>/<txid>-<n>/...
 */
class RESTServer {
public:
    RESTServer();
    ~RESTServer();

    // Non-copyable
    RESTServer(const RESTServer&) = delete;
    RESTServer& operator=(const RESTServer&) = delete;

    /**
     * Start the REST server.
     *
     * @param config  Server configuration
     * @param node    Reference to the running node
     * @return true on success
     */
    bool Start(const RESTConfig& config, node::Node& node);

    /**
     * Stop the REST server.
     */
    void Stop();

    /**
     * Check if server is running.
     */
    bool IsRunning() const { return m_running.load(); }

    /**
     * Get server port.
     */
    uint16_t GetPort() const { return m_config.port; }

private:
    void AcceptLoop();
    void HandleConnection(int clientSocket);

    /**
     * Route a request to the appropriate handler.
     *
     * @param path        Request path (after /rest/)
     * @param method      HTTP method
     * @param response    Output: response body
     * @param contentType Output: Content-Type header value
     * @param httpStatus  Output: HTTP status code
     */
    void HandleRequest(const std::string& path, const std::string& method,
                       std::string& response, std::string& contentType,
                       int& httpStatus);

    // Endpoint handlers
    void HandleBlock(const std::string& params, bool withTxDetails,
                     std::string& response, std::string& contentType,
                     int& httpStatus);
    void HandleHeaders(const std::string& params,
                       std::string& response, std::string& contentType,
                       int& httpStatus);
    void HandleTx(const std::string& params,
                  std::string& response, std::string& contentType,
                  int& httpStatus);
    void HandleBlockHashByHeight(const std::string& params,
                                 std::string& response, std::string& contentType,
                                 int& httpStatus);
    void HandleChainInfo(std::string& response, std::string& contentType,
                         int& httpStatus);
    void HandleMempoolInfo(std::string& response, std::string& contentType,
                           int& httpStatus);
    void HandleMempoolContents(std::string& response, std::string& contentType,
                               int& httpStatus);
    void HandleGetUTXOs(const std::string& params,
                        std::string& response, std::string& contentType,
                        int& httpStatus);

    // HTTP helpers
    std::string BuildHTTPResponse(int statusCode, const std::string& statusText,
                                  const std::string& contentType,
                                  const std::string& body);
    void ParseHTTPRequest(const std::string& request, std::string& method,
                          std::string& path);

    RESTConfig m_config;
    node::Node* m_node{nullptr};
    int m_serverSocket{-1};
    std::atomic<bool> m_running{false};
    std::thread m_acceptThread;
};

/**
 * Initialize and start the global REST server.
 *
 * @param config Server configuration
 * @param node   Reference to the running node
 * @return true on success
 */
bool StartRESTServer(const RESTConfig& config, node::Node& node);

/**
 * Stop the global REST server.
 */
void StopRESTServer();

/**
 * Check if the REST server is running.
 */
bool IsRESTRunning();

} // namespace rest

#endif // INTCOIN_REST_H
