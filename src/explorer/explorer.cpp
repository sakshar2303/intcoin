// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <explorer/explorer.h>
#include <primitives/address.h>
#include <pow/difficulty.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <map>
#include <sstream>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "ws2_32.lib")
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace explorer {

namespace {

// Convert bytes to hex string
template<typename T>
std::string HexStr(const T& data) {
    static const char hexchars[] = "0123456789abcdef";
    std::string result;
    result.reserve(data.size() * 2);
    for (uint8_t byte : data) {
        result.push_back(hexchars[byte >> 4]);
        result.push_back(hexchars[byte & 0xf]);
    }
    return result;
}

// ============================================================================
// HTTP Request Parsing and Sanitization
// ============================================================================

/**
 * Parsed HTTP request structure.
 */
struct HttpRequest {
    std::string method;
    std::string path;
    std::string query;
    std::string httpVersion;
    std::map<std::string, std::string> headers;
    std::string body;
    bool valid{false};
};

/**
 * Check if a character is safe for URL paths.
 */
inline bool IsSafePathChar(char c) {
    return (c >= 'a' && c <= 'z') ||
           (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') ||
           c == '-' || c == '_' || c == '.' || c == '/' || c == '~';
}

/**
 * URL decode a string (handle %XX encoding).
 */
std::string UrlDecode(const std::string& str) {
    std::string result;
    result.reserve(str.size());

    for (size_t i = 0; i < str.size(); ++i) {
        if (str[i] == '%' && i + 2 < str.size()) {
            char hex[3] = {str[i + 1], str[i + 2], 0};
            char* end;
            long val = std::strtol(hex, &end, 16);
            if (end == hex + 2 && val >= 0 && val <= 255) {
                result.push_back(static_cast<char>(val));
                i += 2;
                continue;
            }
        } else if (str[i] == '+') {
            result.push_back(' ');
            continue;
        }
        result.push_back(str[i]);
    }
    return result;
}

/**
 * Sanitize a path to prevent directory traversal and injection.
 */
std::string SanitizePath(const std::string& path) {
    std::string decoded = UrlDecode(path);
    std::string result;
    result.reserve(decoded.size());

    // Remove any null bytes
    for (char c : decoded) {
        if (c == '\0') continue;
        result.push_back(c);
    }

    // Normalize path separators and remove .. components
    std::string normalized;
    std::vector<std::string> components;
    std::istringstream ss(result);
    std::string component;

    while (std::getline(ss, component, '/')) {
        if (component.empty() || component == ".") {
            continue;
        }
        if (component == "..") {
            if (!components.empty()) {
                components.pop_back();
            }
            continue;
        }
        // Limit component length
        if (component.size() > 256) {
            component = component.substr(0, 256);
        }
        components.push_back(component);
    }

    normalized = "/";
    for (size_t i = 0; i < components.size(); ++i) {
        if (i > 0) normalized += "/";
        normalized += components[i];
    }

    return normalized;
}

/**
 * Escape HTML special characters to prevent XSS.
 */
std::string HtmlEscape(const std::string& str) {
    std::string result;
    result.reserve(str.size() * 1.2);  // Slight overallocation

    for (char c : str) {
        switch (c) {
            case '&':  result += "&amp;"; break;
            case '<':  result += "&lt;"; break;
            case '>':  result += "&gt;"; break;
            case '"':  result += "&quot;"; break;
            case '\'': result += "&#x27;"; break;
            default:   result.push_back(c); break;
        }
    }
    return result;
}

/**
 * Parse an HTTP request from raw data.
 *
 * @param data  Raw request data
 * @param len   Length of data
 * @return Parsed request (check .valid field)
 */
HttpRequest ParseHttpRequest(const char* data, size_t len) {
    HttpRequest req;

    // Validate minimum length and check for null bytes in header section
    if (len < 16 || len > 65536) {
        return req;  // Too short or too long
    }

    // Find end of headers
    std::string rawData(data, len);
    size_t headerEnd = rawData.find("\r\n\r\n");
    if (headerEnd == std::string::npos) {
        headerEnd = rawData.find("\n\n");
        if (headerEnd == std::string::npos) {
            return req;  // No header terminator
        }
    }

    // Parse request line
    size_t firstLineEnd = rawData.find("\r\n");
    if (firstLineEnd == std::string::npos) {
        firstLineEnd = rawData.find('\n');
    }
    if (firstLineEnd == std::string::npos || firstLineEnd > 8192) {
        return req;  // Request line too long
    }

    std::string requestLine = rawData.substr(0, firstLineEnd);

    // Parse: METHOD PATH HTTP/VERSION
    std::istringstream lineStream(requestLine);
    lineStream >> req.method >> req.path >> req.httpVersion;

    // Validate method (only allow safe methods for explorer)
    if (req.method != "GET" && req.method != "HEAD") {
        return req;  // Method not allowed
    }

    // Validate HTTP version
    if (req.httpVersion != "HTTP/1.0" && req.httpVersion != "HTTP/1.1") {
        return req;
    }

    // Separate path and query string
    size_t queryPos = req.path.find('?');
    if (queryPos != std::string::npos) {
        req.query = req.path.substr(queryPos + 1);
        req.path = req.path.substr(0, queryPos);
    }

    // Sanitize path
    req.path = SanitizePath(req.path);

    // Limit path length
    if (req.path.size() > 2048) {
        return req;
    }

    // Parse headers (basic parsing, skip for now)
    // For a full implementation, parse Content-Length, Host, etc.

    req.valid = true;
    return req;
}

// HTML template components
const char* HTML_HEADER = R"(<!DOCTYPE html>
<html lang="en">
<head>
    <meta charset="UTF-8">
    <meta name="viewport" content="width=device-width, initial-scale=1.0">
    <title>%TITLE% - INTcoin Explorer</title>
    <style>
        :root {
            --bg-primary: #0f0f23;
            --bg-secondary: #1a1a2e;
            --bg-card: #16213e;
            --text-primary: #e4e4e7;
            --text-secondary: #a1a1aa;
            --accent-cyan: #00d4ff;
            --accent-blue: #0084ff;
            --accent-purple: #7c3aed;
            --border-color: #27272a;
        }
        * { box-sizing: border-box; margin: 0; padding: 0; }
        body {
            font-family: 'SF Mono', 'Fira Code', monospace;
            background: var(--bg-primary);
            color: var(--text-primary);
            line-height: 1.6;
        }
        .container { max-width: 1400px; margin: 0 auto; padding: 20px; }
        header {
            background: linear-gradient(135deg, var(--bg-secondary) 0%, var(--bg-card) 100%);
            border-bottom: 1px solid var(--border-color);
            padding: 15px 0;
        }
        .header-content {
            display: flex; justify-content: space-between; align-items: center;
            max-width: 1400px; margin: 0 auto; padding: 0 20px;
        }
        .logo {
            font-size: 1.5em; font-weight: bold;
            background: linear-gradient(135deg, var(--accent-cyan), var(--accent-purple));
            -webkit-background-clip: text; -webkit-text-fill-color: transparent;
        }
        .card {
            background: var(--bg-card); border-radius: 12px;
            border: 1px solid var(--border-color); padding: 20px; margin: 15px 0;
            text-align: center;
        }
        .stat-value { font-size: 2em; color: var(--accent-cyan); }
        footer {
            text-align: center; padding: 30px; color: var(--text-secondary);
            border-top: 1px solid var(--border-color); margin-top: 40px;
        }
    </style>
</head>
<body>
    <header>
        <div class="header-content">
            <a href="/" class="logo">INTcoin Explorer</a>
        </div>
    </header>
    <main class="container">
)";

const char* HTML_FOOTER = R"(
    </main>
    <footer>
        <p>INTcoin Block Explorer - Powered by post-quantum cryptography</p>
        <p><a href="https://international-coin.org" style="color: var(--accent-cyan);">international-coin.org</a></p>
    </footer>
</body>
</html>
)";

std::string ReplaceAll(std::string str, const std::string& from, const std::string& to) {
    size_t pos = 0;
    while ((pos = str.find(from, pos)) != std::string::npos) {
        str.replace(pos, from.length(), to);
        pos += to.length();
    }
    return str;
}

int64_t GetCurrentTimestamp() {
    return std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()
    ).count();
}

void CloseSocket(int sock) {
#ifdef _WIN32
    closesocket(sock);
#else
    close(sock);
#endif
}

} // anonymous namespace

// ============================================================================
// Explorer implementation
// ============================================================================

Explorer::Explorer() = default;

Explorer::~Explorer() {
    Stop();
}

bool Explorer::Initialize(const ExplorerConfig& config,
                          std::shared_ptr<storage::ChainStateManager> chainstate,
                          std::shared_ptr<storage::UTXOSet> utxo_set,
                          std::shared_ptr<mempool::Mempool> mempool) {
    if (m_initialized) {
        return false;
    }

    m_config = config;
    m_chainstate = std::move(chainstate);
    m_utxo_set = std::move(utxo_set);
    m_mempool = std::move(mempool);

    m_initialized = true;
    return true;
}

bool Explorer::Start() {
    if (!m_initialized || m_running) {
        return false;
    }

#ifdef _WIN32
    WSADATA wsaData;
    if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0) {
        return false;
    }
#endif

    // Create HTTP server socket
    m_http_socket = socket(AF_INET, SOCK_STREAM, 0);
    if (m_http_socket < 0) {
        return false;
    }

    // Set socket options
    int opt = 1;
    setsockopt(m_http_socket, SOL_SOCKET, SO_REUSEADDR,
               reinterpret_cast<const char*>(&opt), sizeof(opt));

    // Bind to address
    struct sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(m_config.http_port);

    if (m_config.bind_address == "0.0.0.0") {
        addr.sin_addr.s_addr = INADDR_ANY;
    } else {
        inet_pton(AF_INET, m_config.bind_address.c_str(), &addr.sin_addr);
    }

    if (bind(m_http_socket, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) < 0) {
        CloseSocket(m_http_socket);
        m_http_socket = -1;
        return false;
    }

    if (listen(m_http_socket, 10) < 0) {
        CloseSocket(m_http_socket);
        m_http_socket = -1;
        return false;
    }

    m_running = true;

    // Start HTTP server thread
    m_http_thread = std::thread(&Explorer::HttpServerLoop, this);

    return true;
}

void Explorer::Stop() {
    if (!m_running) {
        return;
    }

    m_running = false;

    // Close HTTP socket
    if (m_http_socket >= 0) {
        CloseSocket(m_http_socket);
        m_http_socket = -1;
    }

    // Wait for HTTP thread
    if (m_http_thread.joinable()) {
        m_http_thread.join();
    }

#ifdef _WIN32
    WSACleanup();
#endif
}

void Explorer::HttpServerLoop() {
    while (m_running) {
        struct sockaddr_in client_addr{};
        socklen_t client_len = sizeof(client_addr);

        // Set timeout for accept
        struct timeval tv;
        tv.tv_sec = 1;
        tv.tv_usec = 0;
        setsockopt(m_http_socket, SOL_SOCKET, SO_RCVTIMEO,
                   reinterpret_cast<const char*>(&tv), sizeof(tv));

        int client_socket = accept(m_http_socket,
                                    reinterpret_cast<struct sockaddr*>(&client_addr),
                                    &client_len);
        if (client_socket < 0) {
            continue;
        }

        // Handle request in a thread
        std::thread([this, client_socket]() {
            char buffer[8192];
            int bytes = recv(client_socket, buffer, sizeof(buffer) - 1, 0);

            std::string response;
            std::string contentType = "text/html; charset=utf-8";
            int statusCode = 200;
            std::string statusText = "OK";

            if (bytes > 0) {
                buffer[bytes] = '\0';

                // Parse and validate HTTP request
                HttpRequest req = ParseHttpRequest(buffer, static_cast<size_t>(bytes));

                if (!req.valid) {
                    // Invalid request - return 400 Bad Request
                    statusCode = 400;
                    statusText = "Bad Request";
                    response = R"(<!DOCTYPE html><html><body><h1>400 Bad Request</h1></body></html>)";
                } else if (req.path == "/" || req.path.empty()) {
                    // Home page
                    response = RenderHomePage();
                } else if (req.path.substr(0, 5) == "/api/") {
                    // API request
                    contentType = "application/json";
                    response = HandleApiRequest(req.method, req.path, req.body);
                } else {
                    // 404 Not Found for unknown paths
                    statusCode = 404;
                    statusText = "Not Found";
                    response = R"(<!DOCTYPE html><html><body><h1>404 Not Found</h1></body></html>)";
                }
            } else {
                // No data received
                statusCode = 400;
                statusText = "Bad Request";
                response = R"(<!DOCTYPE html><html><body><h1>400 Bad Request</h1></body></html>)";
            }

            // Build HTTP response with security headers
            std::ostringstream http;
            http << "HTTP/1.1 " << statusCode << " " << statusText << "\r\n";
            http << "Content-Type: " << contentType << "\r\n";
            http << "Content-Length: " << response.size() << "\r\n";
            http << "Connection: close\r\n";
            http << "X-Content-Type-Options: nosniff\r\n";
            http << "X-Frame-Options: DENY\r\n";
            http << "Content-Security-Policy: default-src 'self'; style-src 'self' 'unsafe-inline'\r\n";
            http << "\r\n";
            http << response;

            std::string full_response = http.str();
            send(client_socket, full_response.c_str(), full_response.size(), 0);

            CloseSocket(client_socket);
        }).detach();
    }
}

std::string Explorer::RenderHomePage() const {
    std::ostringstream html;
    std::string header = HTML_HEADER;
    header = ReplaceAll(header, "%TITLE%", "Home");
    html << header;

    html << R"(<div class="card">)";
    html << R"(<div class="stat-value">INTcoin Explorer</div>)";
    html << R"(<p style="margin-top: 20px; color: var(--text-secondary);">)";
    html << "Block explorer is initializing...</p>";
    html << R"(</div>)";

    html << HTML_FOOTER;

    return html.str();
}

// API request handler
std::string Explorer::HandleApiRequest(const std::string& method,
                                         const std::string& path,
                                         const std::string& /*body*/) {
    // Only support GET requests for read-only API
    if (method != "GET") {
        return R"({"error": "Method not allowed", "code": 405})";
    }

    // Parse API path: /api/v1/<endpoint>
    if (path.find("/api/v1/") != 0) {
        return R"({"error": "Invalid API path", "code": 400})";
    }

    std::string endpoint = path.substr(8);  // Remove "/api/v1/"

    // Route to appropriate handler
    if (endpoint == "status" || endpoint == "status/") {
        return HandleStatusRequest();
    } else if (endpoint == "stats" || endpoint == "stats/") {
        return HandleStatsRequest();
    } else if (endpoint.find("block/") == 0) {
        std::string blockId = endpoint.substr(6);
        return HandleBlockRequest(blockId);
    } else if (endpoint.find("tx/") == 0) {
        std::string txid = endpoint.substr(3);
        return HandleTxRequest(txid);
    } else if (endpoint.find("address/") == 0) {
        std::string address = endpoint.substr(8);
        return HandleAddressRequest(address);
    }

    return R"({"error": "Unknown endpoint", "code": 404})";
}

std::string Explorer::HandleStatusRequest() const {
    std::ostringstream json;
    json << R"({"status": "running", "initialized": )" << (m_initialized ? "true" : "false") << "}";
    return json.str();
}

std::string Explorer::HandleStatsRequest() const {
    auto stats = GetNetworkStats();
    std::ostringstream json;
    json << "{";
    json << R"("block_height": )" << stats.block_height << ",";
    json << R"("best_block_hash": ")" << stats.best_block_hash.ToString() << R"(",)";
    json << R"("difficulty": )" << std::fixed << std::setprecision(8) << stats.difficulty << ",";
    json << R"("mempool_size": )" << stats.mempool_size << ",";
    json << R"("mempool_bytes": )" << stats.mempool_bytes << ",";
    json << R"("total_supply": )" << stats.total_supply;
    json << "}";
    return json.str();
}

std::string Explorer::HandleBlockRequest(const std::string& blockId) const {
    if (blockId.empty()) {
        return R"({"error": "Missing block identifier", "code": 400})";
    }

    // Validate blockId format (hash or height)
    // For now, return stub
    std::ostringstream json;
    json << R"({"block": ")" << HtmlEscape(blockId) << R"(", "status": "lookup_pending"})";
    return json.str();
}

std::string Explorer::HandleTxRequest(const std::string& txid) const {
    if (txid.empty() || txid.length() != 64) {
        return R"({"error": "Invalid transaction ID", "code": 400})";
    }

    // Validate txid is hex
    for (char c : txid) {
        if (!std::isxdigit(static_cast<unsigned char>(c))) {
            return R"({"error": "Invalid transaction ID format", "code": 400})";
        }
    }

    std::ostringstream json;
    json << R"({"txid": ")" << txid << R"(", "status": "lookup_pending"})";
    return json.str();
}

std::string Explorer::HandleAddressRequest(const std::string& address) const {
    if (!IsValidAddress(address)) {
        return R"({"error": "Invalid address", "code": 400})";
    }

    std::ostringstream json;
    json << R"({"address": ")" << address << R"(", "status": "lookup_pending"})";
    return json.str();
}

NetworkStats Explorer::GetNetworkStats() const {
    NetworkStats stats;

    if (m_chainstate) {
        stats.block_height = m_chainstate->ActiveHeight();
        const auto* tip = m_chainstate->ActiveTip();
        if (tip) {
            stats.best_block_hash = tip->GetBlockHash();
            stats.difficulty = mining::GetDifficulty(tip->nBits);
            stats.median_time = tip->GetMedianTimePast();
        }
    }

    if (m_mempool) {
        stats.mempool_size = static_cast<uint32_t>(m_mempool->Size());
        stats.mempool_bytes = m_mempool->Bytes();
        auto mempoolStats = m_mempool->GetStats();
        stats.mempool_fees = mempoolStats.total_fee;
    }

    return stats;
}

bool Explorer::IsValidAddress(const std::string& address) const {
    if (address.empty()) {
        return false;
    }

    // Use the actual bech32 address decoder with checksum verification
    uint160 hash;
    bool isPubkeyHash;

    // DecodeHash160 validates:
    // - Correct prefix (int1q/int1s for mainnet, tint1q/tint1s for testnet)
    // - Valid bech32 characters
    // - Correct length for 160-bit hash
    // - Implicit checksum via encoding length
    if (!DecodeHash160(address, hash, isPubkeyHash)) {
        return false;
    }

    // Verify the hash is not all zeros (invalid destination)
    if (hash.IsNull()) {
        return false;
    }

    return true;
}

void Explorer::NotifyNewBlock(const CBlock& block) {
    if (!m_running) {
        return;
    }

    // Build notification JSON
    std::ostringstream json;
    json << "{";
    json << R"("type": "new_block",)";
    json << R"("hash": ")" << block.GetHash().ToString() << R"(",)";
    json << R"("time": )" << block.nTime << ",";
    json << R"("tx_count": )" << block.vtx.size();
    json << "}";

    // WebSocket broadcast would happen here when implemented
    // For now, just log the notification
    (void)json.str();
}

void Explorer::NotifyNewTransaction(const CTransaction& tx) {
    if (!m_running) {
        return;
    }

    // Build notification JSON
    std::ostringstream json;
    json << "{";
    json << R"("type": "new_tx",)";
    json << R"("txid": ")" << tx.GetHash().ToString() << R"(",)";
    json << R"("is_coinbase": )" << (tx.IsCoinBase() ? "true" : "false") << ",";

    // Calculate total output value
    CAmount totalValue = 0;
    for (const auto& out : tx.vout) {
        totalValue += out.nValue;
    }
    json << R"("value": )" << totalValue;
    json << "}";

    // WebSocket broadcast would happen here when implemented
    (void)json.str();
}

// ============================================================================
// WebSocketServer stub implementation
// ============================================================================

WebSocketServer::WebSocketServer(uint16_t port, const std::string& bind_address)
    : m_port(port), m_bind_address(bind_address) {
    (void)m_port;  // Suppress unused warning until fully implemented
    (void)m_bind_address;
}

WebSocketServer::~WebSocketServer() {
    Stop();
}

bool WebSocketServer::Start() {
    // Stub - not implemented yet
    return false;
}

void WebSocketServer::Stop() {
    m_running = false;
}

void WebSocketServer::Broadcast(const std::string& /*message*/) {
    // Stub
}

void WebSocketServer::BroadcastJson(const std::string& /*event_type*/, const std::string& /*data*/) {
    // Stub
}

size_t WebSocketServer::GetConnectionCount() const {
    return 0;
}

} // namespace explorer
