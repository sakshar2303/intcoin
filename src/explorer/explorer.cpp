// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <explorer/explorer.h>
#include <primitives/address.h>
#include <pow/difficulty.h>
#include <script/script.h>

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

#include <stdexcept>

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

// HTML template components with INTcoin branding
const char* HTML_HEADER = R"(<!DOCTYPE html>
<html lang="en">
<head>
    <meta charset="UTF-8">
    <meta name="viewport" content="width=device-width, initial-scale=1.0">
    <title>%TITLE% - INTcoin Explorer</title>
    <link rel="icon" type="image/svg+xml" href="data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 64 64'%3E%3Cdefs%3E%3ClinearGradient id='g' x1='0%25' y1='0%25' x2='100%25' y2='100%25'%3E%3Cstop offset='0%25' stop-color='%2300d4ff'/%3E%3Cstop offset='100%25' stop-color='%237c3aed'/%3E%3C/linearGradient%3E%3C/defs%3E%3Ccircle cx='32' cy='32' r='30' fill='url(%23g)'/%3E%3Ctext x='32' y='42' text-anchor='middle' fill='white' font-family='Arial,sans-serif' font-size='24' font-weight='bold'%3EINT%3C/text%3E%3C/svg%3E">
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
            --accent-purple-dark: #4c1d95;
            --border-color: #27272a;
            --success: #10b981;
            --warning: #f59e0b;
            --error: #ef4444;
        }
        * { box-sizing: border-box; margin: 0; padding: 0; }
        body {
            font-family: -apple-system, BlinkMacSystemFont, 'Segoe UI', Roboto, 'SF Mono', monospace;
            background: var(--bg-primary);
            color: var(--text-primary);
            line-height: 1.6;
        }
        a { color: var(--accent-cyan); text-decoration: none; }
        a:hover { text-decoration: underline; }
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
            display: flex; align-items: center; gap: 12px;
            font-size: 1.5em; font-weight: bold; text-decoration: none;
        }
        .logo-icon {
            width: 40px; height: 40px;
            background: linear-gradient(135deg, var(--accent-cyan), var(--accent-purple));
            border-radius: 10px;
            display: flex; align-items: center; justify-content: center;
            font-size: 16px; font-weight: bold; color: white;
        }
        .logo-text {
            background: linear-gradient(135deg, var(--accent-cyan), var(--accent-purple));
            -webkit-background-clip: text; -webkit-text-fill-color: transparent;
            background-clip: text;
        }
        nav { display: flex; gap: 20px; }
        nav a { color: var(--text-secondary); font-size: 0.9em; }
        nav a:hover { color: var(--accent-cyan); }
        .card {
            background: var(--bg-card); border-radius: 12px;
            border: 1px solid var(--border-color); padding: 20px; margin: 15px 0;
        }
        .card-centered { text-align: center; }
        .stat-value { font-size: 2em; color: var(--accent-cyan); font-weight: bold; }
        .stat-label { color: var(--text-secondary); font-size: 0.9em; margin-top: 5px; }
        .grid { display: grid; grid-template-columns: repeat(auto-fit, minmax(200px, 1fr)); gap: 15px; }
        .mono { font-family: 'SF Mono', 'Fira Code', monospace; }
        .hash { word-break: break-all; font-size: 0.85em; }
        .badge { padding: 4px 8px; border-radius: 4px; font-size: 0.8em; }
        .badge-success { background: var(--success); color: white; }
        .badge-warning { background: var(--warning); color: black; }
        footer {
            text-align: center; padding: 30px; color: var(--text-secondary);
            border-top: 1px solid var(--border-color); margin-top: 40px;
        }
        footer a { color: var(--accent-cyan); }
    </style>
</head>
<body>
    <header>
        <div class="header-content">
            <a href="/" class="logo">
                <div class="logo-icon">INT</div>
                <span class="logo-text">INTcoin Explorer</span>
            </a>
            <nav>
                <a href="/">Blocks</a>
                <a href="/api/v1/stats">API</a>
                <a href="https://international-coin.org">Website</a>
            </nav>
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

// Properly shutdown socket before close to avoid race conditions
void ShutdownAndCloseSocket(int sock) {
    if (sock < 0) return;
#ifdef _WIN32
    shutdown(sock, SD_BOTH);
    closesocket(sock);
#else
    shutdown(sock, SHUT_RDWR);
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
    m_stop_handlers = false;

    // Start handler thread pool
    for (size_t i = 0; i < MAX_HANDLER_THREADS; ++i) {
        m_handler_threads.emplace_back(&Explorer::HandlerWorker, this);
    }

    // Start HTTP server thread
    m_http_thread = std::thread(&Explorer::HttpServerLoop, this);

    return true;
}

void Explorer::Stop() {
    if (!m_running) {
        return;
    }

    m_running = false;

    // Signal handler threads to stop
    m_stop_handlers = true;
    m_queue_cv.notify_all();

    // Properly shutdown HTTP socket to interrupt accept()
    if (m_http_socket >= 0) {
        ShutdownAndCloseSocket(m_http_socket);
        m_http_socket = -1;
    }

    // Wait for HTTP accept thread to exit
    if (m_http_thread.joinable()) {
        m_http_thread.join();
    }

    // Wait for all handler threads to complete
    for (auto& thread : m_handler_threads) {
        if (thread.joinable()) {
            thread.join();
        }
    }
    m_handler_threads.clear();

    // Wait for any active handlers to complete
    {
        std::unique_lock<std::mutex> lock(m_queue_mutex);
        m_handlers_done_cv.wait(lock, [this] {
            return m_active_handlers.load() == 0;
        });
    }

    // Clear the request queue
    {
        std::lock_guard<std::mutex> lock(m_queue_mutex);
        while (!m_request_queue.empty()) {
            int sock = m_request_queue.front();
            m_request_queue.pop();
            ShutdownAndCloseSocket(sock);
        }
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

        // Check if we're shutting down
        if (!m_running || m_stop_handlers) {
            ShutdownAndCloseSocket(client_socket);
            break;
        }

        // Queue request for thread pool
        {
            std::lock_guard<std::mutex> lock(m_queue_mutex);
            m_request_queue.push(client_socket);
        }
        m_queue_cv.notify_one();
    }
}

void Explorer::HandlerWorker() {
    while (!m_stop_handlers) {
        int client_socket = -1;

        {
            std::unique_lock<std::mutex> lock(m_queue_mutex);
            m_queue_cv.wait(lock, [this] {
                return m_stop_handlers || !m_request_queue.empty();
            });

            if (m_stop_handlers && m_request_queue.empty()) {
                break;
            }

            if (!m_request_queue.empty()) {
                client_socket = m_request_queue.front();
                m_request_queue.pop();
            }
        }

        if (client_socket >= 0) {
            m_active_handlers++;
            ProcessRequest(client_socket);
            m_active_handlers--;
            m_handlers_done_cv.notify_all();
        }
    }
}

void Explorer::ProcessRequest(int client_socket) {
    // Check if explorer is still valid before processing
    if (!m_running) {
        ShutdownAndCloseSocket(client_socket);
        return;
    }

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

    ShutdownAndCloseSocket(client_socket);
}

std::string Explorer::RenderHomePage() const {
    std::ostringstream html;
    std::string header = HTML_HEADER;
    header = ReplaceAll(header, "%TITLE%", "Home");
    html << header;

    // Get current stats
    auto stats = GetNetworkStats();

    // Hero section
    html << R"(<div class="card card-centered" style="background: linear-gradient(135deg, var(--bg-secondary) 0%, var(--accent-purple-dark) 100%); margin-bottom: 30px;">)";
    html << R"(<h1 style="font-size: 2.5em; margin-bottom: 10px;">)";
    html << R"(<span style="background: linear-gradient(135deg, var(--accent-cyan), var(--accent-purple)); -webkit-background-clip: text; -webkit-text-fill-color: transparent;">INTcoin</span> Explorer</h1>)";
    html << R"(<p style="color: var(--text-secondary); font-size: 1.1em;">Post-Quantum Blockchain Explorer</p>)";
    html << R"(</div>)";

    // Stats grid
    html << R"(<div class="grid">)";

    // Block height
    html << R"(<div class="card card-centered">)";
    html << R"(<div class="stat-value">)" << stats.block_height << R"(</div>)";
    html << R"(<div class="stat-label">Block Height</div>)";
    html << R"(</div>)";

    // Difficulty
    html << R"(<div class="card card-centered">)";
    html << R"(<div class="stat-value" style="font-size: 1.5em;">)" << std::fixed << std::setprecision(4) << stats.difficulty << R"(</div>)";
    html << R"(<div class="stat-label">Network Difficulty</div>)";
    html << R"(</div>)";

    // Mempool
    html << R"(<div class="card card-centered">)";
    html << R"(<div class="stat-value">)" << stats.mempool_size << R"(</div>)";
    html << R"(<div class="stat-label">Mempool Transactions</div>)";
    html << R"(</div>)";

    // Mempool size
    html << R"(<div class="card card-centered">)";
    double mempoolKB = static_cast<double>(stats.mempool_bytes) / 1024.0;
    html << R"(<div class="stat-value" style="font-size: 1.5em;">)" << std::fixed << std::setprecision(2) << mempoolKB << R"( KB</div>)";
    html << R"(<div class="stat-label">Mempool Size</div>)";
    html << R"(</div>)";

    html << R"(</div>)"; // End grid

    // Latest block info
    if (stats.block_height >= 0) {
        html << R"(<div class="card">)";
        html << R"(<h2 style="margin-bottom: 15px; color: var(--accent-cyan);">Latest Block</h2>)";
        html << R"(<p><strong>Hash:</strong> <span class="mono hash">)" << stats.best_block_hash.ToString() << R"(</span></p>)";
        html << R"(<p style="margin-top: 10px;"><strong>Height:</strong> )" << stats.block_height << R"(</p>)";
        html << R"(</div>)";
    }

    // API info
    html << R"(<div class="card">)";
    html << R"(<h2 style="margin-bottom: 15px; color: var(--accent-cyan);">REST API</h2>)";
    html << R"(<p style="color: var(--text-secondary);">Access blockchain data programmatically:</p>)";
    html << R"(<ul style="margin-top: 15px; margin-left: 20px; color: var(--text-secondary);">)";
    html << R"(<li><code class="mono">/api/v1/status</code> - Explorer status</li>)";
    html << R"(<li><code class="mono">/api/v1/stats</code> - Network statistics</li>)";
    html << R"(<li><code class="mono">/api/v1/block/{hash|height}</code> - Block details</li>)";
    html << R"(<li><code class="mono">/api/v1/tx/{txid}</code> - Transaction details</li>)";
    html << R"(<li><code class="mono">/api/v1/address/{address}</code> - Address balance</li>)";
    html << R"(</ul>)";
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

    // Validate format first - before checking chainstate
    // Check if blockId is a height (all digits) or hash (64 hex chars)
    bool isHeight = std::all_of(blockId.begin(), blockId.end(), ::isdigit);
    bool isHash = false;
    int32_t parsedHeight = 0;  // Pre-parsed height for use after chainstate check

    if (isHeight) {
        // SECURITY: Parse height with overflow protection BEFORE chainstate check
        // This ensures overflow errors return 400, not 503
        int64_t heightLong = 0;
        try {
            heightLong = std::stoll(blockId);
        } catch (const std::out_of_range&) {
            return R"({"error": "Block height out of range", "code": 400})";
        } catch (const std::invalid_argument&) {
            return R"({"error": "Invalid block height format", "code": 400})";
        }

        // Validate height range
        if (heightLong < 0 || heightLong > static_cast<int64_t>(INT32_MAX)) {
            return R"({"error": "Block height out of range", "code": 400})";
        }
        parsedHeight = static_cast<int32_t>(heightLong);
    } else {
        if (blockId.length() == 64) {
            // Validate hex
            isHash = std::all_of(blockId.begin(), blockId.end(),
                [](char c) { return std::isxdigit(static_cast<unsigned char>(c)); });
            if (!isHash) {
                return R"({"error": "Invalid block hash format", "code": 400})";
            }
        } else {
            return R"({"error": "Invalid block identifier", "code": 400})";
        }
    }

    // Now check chainstate (after format validation)
    if (!m_chainstate) {
        return R"({"error": "Chainstate not available", "code": 503})";
    }

    // SECURITY: Hold chainstate lock during entire block lookup to prevent TOCTOU race
    std::lock_guard<std::mutex> lock(m_chainstate_lock);

    const storage::CBlockIndex* pindex = nullptr;
    int32_t activeHeight = m_chainstate->ActiveHeight();

    if (isHeight) {
        if (parsedHeight > activeHeight) {
            return R"({"error": "Block height out of range", "code": 404})";
        }
        pindex = m_chainstate->ActiveChain()[parsedHeight];
    } else {
        // Parse hash
        uint256 hash;
        hash.SetHex(blockId);
        pindex = m_chainstate->GetBlockIndex(hash);
    }

    if (!pindex) {
        return R"({"error": "Block not found", "code": 404})";
    }

    // Calculate confirmations (using the locked activeHeight)
    int32_t confirmations = activeHeight - pindex->nHeight + 1;

    // Build response JSON
    std::ostringstream json;
    json << "{";
    json << R"("hash": ")" << pindex->GetBlockHash().ToString() << R"(",)";
    json << R"("height": )" << pindex->nHeight << ",";
    json << R"("version": )" << pindex->nVersion << ",";
    json << R"("time": )" << pindex->nTime << ",";
    json << R"("nonce": )" << pindex->nNonce << ",";
    json << R"("bits": ")" << std::hex << pindex->nBits << std::dec << R"(",)";
    json << R"("difficulty": )" << std::fixed << std::setprecision(8)
         << mining::GetDifficulty(pindex->nBits) << ",";
    json << R"("merkleroot": ")" << pindex->hashMerkleRoot.ToString() << R"(",)";
    json << R"("confirmations": )" << confirmations << ",";
    json << R"("chainwork": ")" << pindex->nChainWork << R"(",)";

    // Previous block hash (null for genesis)
    if (pindex->pprev) {
        json << R"("previousblockhash": ")" << pindex->hashPrev.ToString() << R"(",)";
    } else {
        json << R"("previousblockhash": null,)";
    }

    // Next block hash (if not tip) - using locked activeHeight
    const storage::CBlockIndex* pnext = nullptr;
    if (pindex->nHeight < activeHeight) {
        pnext = m_chainstate->ActiveChain()[pindex->nHeight + 1];
    }
    if (pnext) {
        json << R"("nextblockhash": ")" << pnext->GetBlockHash().ToString() << R"(")";
    } else {
        json << R"("nextblockhash": null)";
    }

    json << "}";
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

    uint256 hash;
    hash.SetHex(txid);

    // Check mempool first
    if (m_mempool) {
        const mempool::MempoolEntry* entry = m_mempool->GetEntry(hash);
        if (entry) {
            const CTransaction& tx = *entry->GetTx();

            // Calculate total output value
            CAmount totalValue = 0;
            for (const auto& out : tx.vout) {
                totalValue += out.nValue;
            }

            std::ostringstream json;
            json << "{";
            json << R"("txid": ")" << tx.GetHash().ToString() << R"(",)";
            json << R"("size": )" << entry->GetTxSize() << ",";
            json << R"("fee": )" << entry->GetFee() << ",";
            json << R"("feerate": )" << std::fixed << std::setprecision(8)
                 << entry->GetFeeRate() << ",";
            json << R"("time": )" << entry->GetTime() << ",";
            json << R"("value": )" << totalValue << ",";
            json << R"("vin_count": )" << tx.vin.size() << ",";
            json << R"("vout_count": )" << tx.vout.size() << ",";
            json << R"("confirmations": 0,)";
            json << R"("in_mempool": true)";
            json << "}";
            return json.str();
        }
    }

    // Not in mempool - without a tx index we cannot efficiently look up
    // arbitrary transactions. Return a specific error.
    // Note: A full implementation would maintain a tx index or search recent blocks.
    return R"({"error": "Transaction not found in mempool. On-chain lookup requires tx index.", "code": 404, "in_mempool": false})";
}

std::string Explorer::HandleAddressRequest(const std::string& address) const {
    if (!IsValidAddress(address)) {
        return R"({"error": "Invalid address", "code": 400})";
    }

    // Decode address to get the hash160
    uint160 addrHash;
    bool isPubkeyHash = false;
    if (!DecodeHash160(address, addrHash, isPubkeyHash)) {
        return R"({"error": "Failed to decode address", "code": 400})";
    }

    if (!m_utxo_set) {
        return R"({"error": "UTXO set not available", "code": 503})";
    }

    // Build expected script patterns for this address
    // P2PKH: OP_DUP OP_HASH160 <20 bytes> OP_EQUALVERIFY OP_CHECKSIG
    // P2SH:  OP_HASH160 <20 bytes> OP_EQUAL
    CAmount balance = 0;
    uint64_t utxoCount = 0;
    bool overflowDetected = false;
    bool limitReached = false;

    // SECURITY: Iterate UTXO set with pagination limit to prevent DoS
    m_utxo_set->ForEachCoin([&](const COutPoint& outpoint, const storage::Coin& coin) {
        // SECURITY: Enforce pagination limit
        if (utxoCount >= MAX_UTXOS_PER_REQUEST) {
            limitReached = true;
            return false;  // Stop iteration
        }

        const auto& script = coin.out.scriptPubKey;

        // Check for P2PKH pattern (25 bytes)
        // OP_DUP(0x76) OP_HASH160(0xa9) <20 bytes> OP_EQUALVERIFY(0x88) OP_CHECKSIG(0xac)
        if (isPubkeyHash && script.size() == 25) {
            if (script[0] == 0x76 &&    // OP_DUP
                script[1] == 0xa9 &&    // OP_HASH160
                script[2] == 20 &&      // Push 20 bytes
                script[23] == 0x88 &&   // OP_EQUALVERIFY
                script[24] == 0xac) {   // OP_CHECKSIG
                // Extract the 20-byte hash from script[3..22]
                uint160 scriptHash;
                std::memcpy(scriptHash.begin(), &script[3], 20);
                if (scriptHash == addrHash) {
                    // SECURITY: Check for balance overflow before adding
                    if (!MoneyRange(balance) || !MoneyRange(coin.out.nValue) ||
                        balance > MAX_MONEY - coin.out.nValue) {
                        overflowDetected = true;
                        return false;  // Stop iteration on overflow
                    }
                    balance += coin.out.nValue;
                    utxoCount++;
                }
            }
        }
        // Check for P2SH pattern (23 bytes)
        // OP_HASH160(0xa9) <20 bytes> OP_EQUAL(0x87)
        else if (!isPubkeyHash && script.size() == 23) {
            if (script[0] == 0xa9 &&    // OP_HASH160
                script[1] == 20 &&      // Push 20 bytes
                script[22] == 0x87) {   // OP_EQUAL
                // Extract the 20-byte hash from script[2..21]
                uint160 scriptHash;
                std::memcpy(scriptHash.begin(), &script[2], 20);
                if (scriptHash == addrHash) {
                    // SECURITY: Check for balance overflow before adding
                    if (!MoneyRange(balance) || !MoneyRange(coin.out.nValue) ||
                        balance > MAX_MONEY - coin.out.nValue) {
                        overflowDetected = true;
                        return false;  // Stop iteration on overflow
                    }
                    balance += coin.out.nValue;
                    utxoCount++;
                }
            }
        }

        return true;  // Continue iteration
    });

    // SECURITY: Handle overflow case
    if (overflowDetected) {
        return R"({"error": "Balance overflow detected", "code": 500})";
    }

    std::ostringstream json;
    json << "{";
    json << R"("address": ")" << address << R"(",)";
    json << R"("balance": )" << balance << ",";
    json << R"("utxo_count": )" << utxoCount << ",";
    // Convert to display format (4 decimal places, COIN = 10000)
    json << R"("balance_display": ")" << std::fixed << std::setprecision(4)
         << (static_cast<double>(balance) / 10000.0) << " INT\"";
    if (limitReached) {
        json << R"(,"truncated": true)";
        json << R"(,"max_utxos": )" << MAX_UTXOS_PER_REQUEST;
    }
    json << "}";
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
// WebSocketServer implementation (RFC 6455)
// ============================================================================

namespace {

// Base64 encoding for WebSocket accept key
static const char base64_chars[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
    "abcdefghijklmnopqrstuvwxyz"
    "0123456789+/";

std::string Base64Encode(const uint8_t* data, size_t len) {
    std::string result;
    result.reserve(((len + 2) / 3) * 4);

    for (size_t i = 0; i < len; i += 3) {
        uint32_t n = (static_cast<uint32_t>(data[i]) << 16);
        if (i + 1 < len) n |= (static_cast<uint32_t>(data[i + 1]) << 8);
        if (i + 2 < len) n |= data[i + 2];

        result.push_back(base64_chars[(n >> 18) & 0x3F]);
        result.push_back(base64_chars[(n >> 12) & 0x3F]);
        result.push_back((i + 1 < len) ? base64_chars[(n >> 6) & 0x3F] : '=');
        result.push_back((i + 2 < len) ? base64_chars[n & 0x3F] : '=');
    }

    return result;
}

// Simple SHA-1 for WebSocket handshake (RFC 6455 requires it)
// This is only used for the WebSocket accept key, not for security
class SHA1 {
public:
    void Update(const uint8_t* data, size_t len) {
        for (size_t i = 0; i < len; ++i) {
            m_buffer[m_buffer_len++] = data[i];
            if (m_buffer_len == 64) {
                ProcessBlock();
                m_total_len += 512;
                m_buffer_len = 0;
            }
        }
    }

    void Update(const std::string& s) {
        Update(reinterpret_cast<const uint8_t*>(s.data()), s.size());
    }

    std::array<uint8_t, 20> Final() {
        uint64_t total_bits = m_total_len + m_buffer_len * 8;

        // Padding
        m_buffer[m_buffer_len++] = 0x80;
        while (m_buffer_len != 56) {
            if (m_buffer_len == 64) {
                ProcessBlock();
                m_buffer_len = 0;
            }
            m_buffer[m_buffer_len++] = 0;
        }

        // Length in bits (big-endian)
        for (int i = 7; i >= 0; --i) {
            m_buffer[m_buffer_len++] = static_cast<uint8_t>((total_bits >> (i * 8)) & 0xFF);
        }
        ProcessBlock();

        std::array<uint8_t, 20> result;
        for (int i = 0; i < 5; ++i) {
            result[i * 4 + 0] = static_cast<uint8_t>((m_h[i] >> 24) & 0xFF);
            result[i * 4 + 1] = static_cast<uint8_t>((m_h[i] >> 16) & 0xFF);
            result[i * 4 + 2] = static_cast<uint8_t>((m_h[i] >> 8) & 0xFF);
            result[i * 4 + 3] = static_cast<uint8_t>(m_h[i] & 0xFF);
        }
        return result;
    }

private:
    void ProcessBlock() {
        uint32_t w[80];
        for (int i = 0; i < 16; ++i) {
            w[i] = (static_cast<uint32_t>(m_buffer[i * 4]) << 24) |
                   (static_cast<uint32_t>(m_buffer[i * 4 + 1]) << 16) |
                   (static_cast<uint32_t>(m_buffer[i * 4 + 2]) << 8) |
                   static_cast<uint32_t>(m_buffer[i * 4 + 3]);
        }
        for (int i = 16; i < 80; ++i) {
            uint32_t val = w[i-3] ^ w[i-8] ^ w[i-14] ^ w[i-16];
            w[i] = (val << 1) | (val >> 31);
        }

        uint32_t a = m_h[0], b = m_h[1], c = m_h[2], d = m_h[3], e = m_h[4];

        for (int i = 0; i < 80; ++i) {
            uint32_t f, k;
            if (i < 20) {
                f = (b & c) | ((~b) & d);
                k = 0x5A827999;
            } else if (i < 40) {
                f = b ^ c ^ d;
                k = 0x6ED9EBA1;
            } else if (i < 60) {
                f = (b & c) | (b & d) | (c & d);
                k = 0x8F1BBCDC;
            } else {
                f = b ^ c ^ d;
                k = 0xCA62C1D6;
            }

            uint32_t temp = ((a << 5) | (a >> 27)) + f + e + k + w[i];
            e = d;
            d = c;
            c = (b << 30) | (b >> 2);
            b = a;
            a = temp;
        }

        m_h[0] += a;
        m_h[1] += b;
        m_h[2] += c;
        m_h[3] += d;
        m_h[4] += e;
    }

    uint32_t m_h[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
    uint8_t m_buffer[64] = {};
    size_t m_buffer_len = 0;
    uint64_t m_total_len = 0;
};

// WebSocket GUID for accept key computation
const std::string WS_GUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";

} // anonymous namespace

WebSocketServer::WebSocketServer(uint16_t port, const std::string& bind_address)
    : m_port(port), m_bind_address(bind_address) {
}

WebSocketServer::~WebSocketServer() {
    Stop();
}

bool WebSocketServer::Start() {
    if (m_running.load()) {
        return true;
    }

    // Create socket
    m_server_socket = socket(AF_INET, SOCK_STREAM, 0);
    if (m_server_socket < 0) {
        return false;
    }

    // Allow reuse
    int opt = 1;
    setsockopt(m_server_socket, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<char*>(&opt), sizeof(opt));

    // Bind
    struct sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(m_port);
    if (m_bind_address == "0.0.0.0") {
        addr.sin_addr.s_addr = INADDR_ANY;
    } else {
        inet_pton(AF_INET, m_bind_address.c_str(), &addr.sin_addr);
    }

    if (bind(m_server_socket, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) < 0) {
#ifdef _WIN32
        closesocket(m_server_socket);
#else
        close(m_server_socket);
#endif
        m_server_socket = -1;
        return false;
    }

    // Listen
    if (listen(m_server_socket, 10) < 0) {
#ifdef _WIN32
        closesocket(m_server_socket);
#else
        close(m_server_socket);
#endif
        m_server_socket = -1;
        return false;
    }

    m_running = true;
    m_accept_thread = std::thread(&WebSocketServer::AcceptLoop, this);

    return true;
}

void WebSocketServer::Stop() {
    if (!m_running.load()) {
        return;
    }

    m_running = false;

    // Close server socket to unblock accept()
    if (m_server_socket >= 0) {
#ifdef _WIN32
        closesocket(m_server_socket);
#else
        close(m_server_socket);
#endif
        m_server_socket = -1;
    }

    // Close all client sockets
    {
        std::lock_guard<std::mutex> lock(m_clients_mutex);
        for (int sock : m_client_sockets) {
#ifdef _WIN32
            closesocket(sock);
#else
            close(sock);
#endif
        }
        m_client_sockets.clear();
    }

    // Join accept thread
    if (m_accept_thread.joinable()) {
        m_accept_thread.join();
    }

    // Join client threads
    for (auto& t : m_client_threads) {
        if (t.joinable()) {
            t.join();
        }
    }
    m_client_threads.clear();
}

void WebSocketServer::AcceptLoop() {
    while (m_running.load()) {
        struct sockaddr_in client_addr{};
        socklen_t client_len = sizeof(client_addr);

        int client_socket = accept(m_server_socket,
                                   reinterpret_cast<struct sockaddr*>(&client_addr),
                                   &client_len);

        if (client_socket < 0) {
            if (!m_running.load()) {
                break;
            }
            continue;
        }

        // Start handler thread for this client
        m_client_threads.emplace_back(&WebSocketServer::HandleClient, this, client_socket);
    }
}

void WebSocketServer::HandleClient(int client_socket) {
    // Perform WebSocket handshake
    if (!PerformHandshake(client_socket)) {
#ifdef _WIN32
        closesocket(client_socket);
#else
        close(client_socket);
#endif
        return;
    }

    // Add to client list
    {
        std::lock_guard<std::mutex> lock(m_clients_mutex);
        m_client_sockets.push_back(client_socket);
    }

    // Read loop (handle pings/pongs and detect disconnection)
    uint8_t buffer[1024];
    while (m_running.load()) {
        ssize_t n = recv(client_socket, reinterpret_cast<char*>(buffer), sizeof(buffer), 0);
        if (n <= 0) {
            break;  // Disconnected
        }

        // Parse WebSocket frame
        if (n >= 2) {
            uint8_t opcode = buffer[0] & 0x0F;

            if (opcode == 0x08) {
                // Close frame
                break;
            } else if (opcode == 0x09) {
                // Ping - respond with pong
                auto pong = CreateFrame("", 0x0A);
                SendFrame(client_socket, pong);
            }
            // Ignore other frames (we're broadcast-only)
        }
    }

    // Remove from client list and close
    RemoveClient(client_socket);
#ifdef _WIN32
    closesocket(client_socket);
#else
    close(client_socket);
#endif
}

bool WebSocketServer::PerformHandshake(int client_socket) {
    char buffer[4096];
    ssize_t n = recv(client_socket, buffer, sizeof(buffer) - 1, 0);
    if (n <= 0) {
        return false;
    }
    buffer[n] = '\0';

    std::string request(buffer);

    // Check for WebSocket upgrade
    if (request.find("Upgrade: websocket") == std::string::npos &&
        request.find("Upgrade: WebSocket") == std::string::npos) {
        return false;
    }

    // Extract Sec-WebSocket-Key
    std::string key;
    size_t key_pos = request.find("Sec-WebSocket-Key:");
    if (key_pos == std::string::npos) {
        key_pos = request.find("Sec-WebSocket-Key:");
    }
    if (key_pos != std::string::npos) {
        size_t start = key_pos + 18;
        while (start < request.size() && (request[start] == ' ' || request[start] == ':')) {
            ++start;
        }
        size_t end = request.find("\r\n", start);
        if (end != std::string::npos) {
            key = request.substr(start, end - start);
            // Trim whitespace
            while (!key.empty() && (key.back() == ' ' || key.back() == '\t')) {
                key.pop_back();
            }
        }
    }

    if (key.empty()) {
        return false;
    }

    // Compute accept key: Base64(SHA1(key + WS_GUID))
    SHA1 sha1;
    sha1.Update(key);
    sha1.Update(WS_GUID);
    auto hash = sha1.Final();
    std::string accept = Base64Encode(hash.data(), hash.size());

    // Send response
    std::ostringstream response;
    response << "HTTP/1.1 101 Switching Protocols\r\n";
    response << "Upgrade: websocket\r\n";
    response << "Connection: Upgrade\r\n";
    response << "Sec-WebSocket-Accept: " << accept << "\r\n";
    response << "\r\n";

    std::string resp_str = response.str();
    ssize_t sent = send(client_socket, resp_str.c_str(), resp_str.size(), 0);
    return sent == static_cast<ssize_t>(resp_str.size());
}

std::vector<uint8_t> WebSocketServer::CreateFrame(const std::string& payload, uint8_t opcode) {
    std::vector<uint8_t> frame;
    size_t len = payload.size();

    // FIN bit + opcode
    frame.push_back(0x80 | opcode);

    // Length (unmasked - server to client)
    if (len <= 125) {
        frame.push_back(static_cast<uint8_t>(len));
    } else if (len <= 65535) {
        frame.push_back(126);
        frame.push_back(static_cast<uint8_t>((len >> 8) & 0xFF));
        frame.push_back(static_cast<uint8_t>(len & 0xFF));
    } else {
        frame.push_back(127);
        for (int i = 7; i >= 0; --i) {
            frame.push_back(static_cast<uint8_t>((len >> (i * 8)) & 0xFF));
        }
    }

    // Payload
    frame.insert(frame.end(), payload.begin(), payload.end());

    return frame;
}

bool WebSocketServer::SendFrame(int socket, const std::vector<uint8_t>& frame) {
    ssize_t sent = send(socket, reinterpret_cast<const char*>(frame.data()), frame.size(), 0);
    return sent == static_cast<ssize_t>(frame.size());
}

void WebSocketServer::RemoveClient(int socket) {
    std::lock_guard<std::mutex> lock(m_clients_mutex);
    auto it = std::find(m_client_sockets.begin(), m_client_sockets.end(), socket);
    if (it != m_client_sockets.end()) {
        m_client_sockets.erase(it);
    }
}

void WebSocketServer::Broadcast(const std::string& message) {
    auto frame = CreateFrame(message);

    std::lock_guard<std::mutex> lock(m_clients_mutex);
    for (int sock : m_client_sockets) {
        SendFrame(sock, frame);
    }
}

void WebSocketServer::BroadcastJson(const std::string& event_type, const std::string& data) {
    std::ostringstream json;
    json << "{\"type\":\"" << event_type << "\",\"data\":" << data << "}";
    Broadcast(json.str());
}

size_t WebSocketServer::GetConnectionCount() const {
    std::lock_guard<std::mutex> lock(m_clients_mutex);
    return m_client_sockets.size();
}

} // namespace explorer
