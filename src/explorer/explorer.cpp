// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://www.opensource.org/licenses/mit-license.php.

#include <explorer/explorer.h>
#include <net/params.h>
#include <primitives/address.h>
#include <pow/difficulty.h>
#include <script/script.h>
#include <wallet/walletmanager.h>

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

// Escape HTML special characters to prevent XSS
std::string HtmlEscape(const std::string& str) {
    std::string result;
    result.reserve(str.size());
    for (char c : str) {
        switch (c) {
            case '&':  result += "&amp;";  break;
            case '<':  result += "&lt;";   break;
            case '>':  result += "&gt;";   break;
            case '"':  result += "&quot;"; break;
            case '\'': result += "&#39;";  break;
            default:   result += c;        break;
        }
    }
    return result;
}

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
 * URL decode a string (handle %XX encoding).
 */
std::string UrlDecode(const std::string& str) {
    std::string result;
    result.reserve(str.size());

    // Intentional: advance i inside loop body to skip hex digits after %XX decoding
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

    // Validate method (GET, HEAD for explorer; POST for faucet API)
    if (req.method != "GET" && req.method != "HEAD" && req.method != "POST") {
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

    // Parse headers
    std::string headerSection = rawData.substr(firstLineEnd + 2, headerEnd - firstLineEnd - 2);
    std::istringstream headerStream(headerSection);
    std::string headerLine;
    while (std::getline(headerStream, headerLine)) {
        if (!headerLine.empty() && headerLine.back() == '\r') {
            headerLine.pop_back();
        }
        size_t colonPos = headerLine.find(':');
        if (colonPos != std::string::npos) {
            std::string key = headerLine.substr(0, colonPos);
            std::string val = headerLine.substr(colonPos + 1);
            // Trim leading whitespace from value
            size_t start = val.find_first_not_of(' ');
            if (start != std::string::npos) {
                val = val.substr(start);
            }
            // Lowercase the key for case-insensitive lookup
            std::string lowerKey;
            lowerKey.reserve(key.size());
            for (char c : key) {
                lowerKey.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
            }
            req.headers[lowerKey] = val;
        }
    }

    // Extract body for POST requests
    if (req.method == "POST") {
        if (rawData.size() < 4 || headerEnd > rawData.size() - 4) {
            // Not enough room for \r\n\r\n separator plus body
            req.valid = true;
            return req;
        }
        size_t bodyStart = headerEnd + 4;  // After \r\n\r\n
        if (bodyStart < rawData.size()) {
            auto clIt = req.headers.find("content-length");
            size_t contentLength = rawData.size() - bodyStart;  // Safe: bodyStart < rawData.size() verified above
            if (clIt != req.headers.end()) {
                contentLength = std::min(contentLength,
                    static_cast<size_t>(std::max(0, std::atoi(clIt->second.c_str()))));
            }
            // Limit body size to 4KB
            contentLength = std::min(contentLength, static_cast<size_t>(4096));
            req.body = rawData.substr(bodyStart, contentLength);
        }
    }

    req.valid = true;
    return req;
}

/**
 * Parse query string into key-value pairs.
 * Handles URL-encoded values.
 */
std::map<std::string, std::string> ParseQueryString(const std::string& query) {
    std::map<std::string, std::string> params;
    if (query.empty()) return params;

    std::string key, value;
    bool readingValue = false;
    for (size_t i = 0; i < query.size(); ++i) {
        char c = query[i];
        if (c == '=') {
            readingValue = true;
        } else if (c == '&') {
            if (!key.empty()) {
                params[key] = UrlDecode(value);
            }
            key.clear();
            value.clear();
            readingValue = false;
        } else {
            if (readingValue) {
                value += c;
            } else {
                key += c;
            }
        }
    }
    // Don't forget the last pair
    if (!key.empty()) {
        params[key] = UrlDecode(value);
    }
    return params;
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
%NETWORK_BANNER%    <header>
        <div class="header-content">
            <a href="/" class="logo">
                <div class="logo-icon">INT</div>
                <span class="logo-text">INTcoin Explorer</span>
            </a>
            <nav>
                <a href="/">Blocks</a>
                <a href="/api/v1/stats">API</a>
%FAUCET_LINK%                <a href="https://international-coin.org">Website</a>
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

std::string Explorer::GetPageHeader(const std::string& title) const {
    std::string header = ReplaceAll(HTML_HEADER, "%TITLE%", title);

    std::string networkBanner;
    if (m_config.chain_type == net::ChainType::TESTNET) {
        networkBanner = R"(    <div style="background:#ff6600;color:white;text-align:center;padding:8px;font-weight:bold;font-size:14px;">TESTNET - Coins have no value</div>
)";
    } else if (m_config.chain_type == net::ChainType::SIGNET) {
        networkBanner = R"(    <div style="background:#6b4ce6;color:white;text-align:center;padding:8px;font-weight:bold;font-size:14px;">SIGNET - Controlled test network</div>
)";
    }
    header = ReplaceAll(header, "%NETWORK_BANNER%", networkBanner);

    std::string faucetLink;
    if (m_config.chain_type == net::ChainType::TESTNET || m_config.chain_type == net::ChainType::SIGNET) {
        faucetLink = "                <a href=\"/faucet\">Faucet</a>\n";
    }
    header = ReplaceAll(header, "%FAUCET_LINK%", faucetLink);

    return header;
}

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
                          std::shared_ptr<mempool::Mempool> mempool,
                          std::shared_ptr<storage::TxIndex> txindex,
                          std::shared_ptr<storage::AddressIndex> addrindex) {
    if (m_initialized) {
        return false;
    }

    m_config = config;
    m_chainstate = std::move(chainstate);
    m_utxo_set = std::move(utxo_set);
    m_mempool = std::move(mempool);
    m_txindex = std::move(txindex);
    m_addrindex = std::move(addrindex);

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

    // Get client IP address
    struct sockaddr_in peerAddr{};
    socklen_t peerLen = sizeof(peerAddr);
    std::string clientIP = "unknown";
    if (getpeername(client_socket, reinterpret_cast<struct sockaddr*>(&peerAddr), &peerLen) == 0) {
        char ipBuf[INET_ADDRSTRLEN];
        if (inet_ntop(AF_INET, &peerAddr.sin_addr, ipBuf, sizeof(ipBuf))) {
            clientIP = ipBuf;
        }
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
        } else if (req.path == "/blocks" || req.path.substr(0, 8) == "/blocks?") {
            // Blocks list page with pagination
            int page = 1, limit = 25;
            if (!req.query.empty()) {
                // Parse query params: page=X&limit=Y
                auto params = ParseQueryString(req.query);
                auto pit = params.find("page");
                if (pit != params.end()) {
                    page = std::max(1, std::atoi(pit->second.c_str()));
                }
                auto lit = params.find("limit");
                if (lit != params.end()) {
                    limit = std::min(100, std::max(1, std::atoi(lit->second.c_str())));
                }
            }
            response = RenderBlocksPage(page, limit);
        } else if (req.path.substr(0, 7) == "/block/") {
            // Block detail page
            std::string blockId = req.path.substr(7);
            // Remove trailing slash if present
            if (!blockId.empty() && blockId.back() == '/') {
                blockId.pop_back();
            }
            response = RenderBlockPage(blockId);
        } else if (req.path.substr(0, 4) == "/tx/") {
            // Transaction detail page
            std::string txid = req.path.substr(4);
            if (!txid.empty() && txid.back() == '/') {
                txid.pop_back();
            }
            response = RenderTxPage(txid);
        } else if (req.path.substr(0, 9) == "/address/") {
            // Address detail page
            std::string address = req.path.substr(9);
            if (!address.empty() && address.back() == '/') {
                address.pop_back();
            }
            response = RenderAddressPage(address);
        } else if (req.path == "/mempool" || req.path == "/mempool/") {
            // Mempool page
            response = RenderMempoolPage();
        } else if (req.path == "/richlist" || req.path == "/richlist/") {
            // Rich list page
            response = RenderRichListPage();
        } else if (req.path == "/search" || req.path.substr(0, 8) == "/search?") {
            // Search page/handler
            std::string query;
            if (!req.query.empty()) {
                auto params = ParseQueryString(req.query);
                auto qit = params.find("q");
                if (qit != params.end()) {
                    query = qit->second;
                }
            }
            response = RenderSearchPage(query);
        } else if (req.path == "/faucet" || req.path == "/faucet/") {
            // Faucet page (GET only)
            if (IsFaucetAvailable()) {
                response = RenderFaucetPage();
            } else {
                statusCode = 404;
                statusText = "Not Found";
                response = R"(<!DOCTYPE html><html><body><h1>404 Not Found</h1></body></html>)";
            }
        } else if (req.path == "/api/faucet" || req.path == "/api/faucet/") {
            // Faucet API endpoint (POST only)
            contentType = "application/json";
            if (req.method != "POST") {
                statusCode = 405;
                statusText = "Method Not Allowed";
                response = R"({"success": false, "error": "Method not allowed. Use POST."})";
            } else if (!IsFaucetAvailable()) {
                statusCode = 503;
                statusText = "Service Unavailable";
                response = R"({"success": false, "error": "Faucet is not available on this network."})";
            } else {
                // Extract address from JSON body
                std::string address;
                // Simple JSON parsing for {"address": "..."}
                size_t addrKeyPos = req.body.find("\"address\"");
                if (addrKeyPos != std::string::npos) {
                    size_t colonPos = req.body.find(':', addrKeyPos);
                    if (colonPos != std::string::npos) {
                        size_t firstQuote = req.body.find('"', colonPos + 1);
                        if (firstQuote != std::string::npos) {
                            size_t secondQuote = req.body.find('"', firstQuote + 1);
                            if (secondQuote != std::string::npos) {
                                address = req.body.substr(firstQuote + 1, secondQuote - firstQuote - 1);
                            }
                        }
                    }
                }
                response = HandleFaucetRequest(address, clientIP);
            }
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
    http << "Content-Security-Policy: default-src 'self'; style-src 'self' 'unsafe-inline'; script-src 'self' 'unsafe-inline'\r\n";
    http << "\r\n";
    http << response;

    std::string full_response = http.str();
    send(client_socket, full_response.c_str(), full_response.size(), 0);

    ShutdownAndCloseSocket(client_socket);
}

std::string Explorer::RenderHomePage() const {
    std::ostringstream html;
    html << GetPageHeader("Home");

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
    } else if (endpoint == "supply" || endpoint == "supply/") {
        return HandleSupplyRequest();
    } else if (endpoint == "blocks" || endpoint == "blocks/") {
        return HandleBlocksRequest(1, 25);
    } else if (endpoint.substr(0, 7) == "blocks?") {
        // Parse page/limit from query string
        int page = 1, limit = 25;
        std::string query = endpoint.substr(7);
        auto params = ParseQueryString(query);
        auto pit = params.find("page");
        if (pit != params.end()) page = std::max(1, std::atoi(pit->second.c_str()));
        auto lit = params.find("limit");
        if (lit != params.end()) limit = std::min(100, std::max(1, std::atoi(lit->second.c_str())));
        return HandleBlocksRequest(page, limit);
    } else if (endpoint.find("block/") == 0) {
        if (endpoint.size() <= 6) {
            return HandleBlockRequest("");
        }
        std::string blockPath = endpoint.substr(6);
        // Check for /block/{id}/txs
        size_t txsPos = blockPath.find("/txs");
        if (txsPos != std::string::npos) {
            std::string blockId = blockPath.substr(0, txsPos);
            return HandleBlockTxsRequest(blockId);
        }
        return HandleBlockRequest(blockPath);
    } else if (endpoint == "mempool" || endpoint == "mempool/") {
        return HandleMempoolRequest();
    } else if (endpoint == "richlist" || endpoint == "richlist/") {
        return HandleRichListRequest(100);
    } else if (endpoint.substr(0, 9) == "richlist?") {
        int limit = 100;
        std::string query = endpoint.substr(9);
        auto params = ParseQueryString(query);
        auto lit = params.find("limit");
        if (lit != params.end()) limit = std::min(1000, std::max(1, std::atoi(lit->second.c_str())));
        return HandleRichListRequest(limit);
    } else if (endpoint.find("search") == 0) {
        std::string query;
        size_t qpos = endpoint.find("?q=");
        if (qpos != std::string::npos) {
            query = UrlDecode(endpoint.substr(qpos + 3));
        }
        return HandleSearchRequest(query);
    } else if (endpoint.find("tx/") == 0) {
        std::string txid = endpoint.substr(3);
        return HandleTxRequest(txid);
    } else if (endpoint.find("address/") == 0) {
        std::string addrPath = endpoint.substr(8);
        // Check for /address/{addr}/txs or /address/{addr}/utxos
        size_t txsPos = addrPath.find("/txs");
        size_t utxosPos = addrPath.find("/utxos");
        if (txsPos != std::string::npos) {
            std::string address = addrPath.substr(0, txsPos);
            return HandleAddressTxsRequest(address, 100, 0);
        } else if (utxosPos != std::string::npos) {
            std::string address = addrPath.substr(0, utxosPos);
            return HandleAddressUtxosRequest(address);
        }
        return HandleAddressRequest(addrPath);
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
    json << R"("merkle_root": ")" << pindex->hashMerkleRoot.ToString() << R"(",)";
    json << R"("confirmations": )" << confirmations << ",";
    json << R"("chainwork": ")" << pindex->nChainWork << R"(",)";

    // Get block size/weight from disk
    CBlock block;
    size_t blockSize = 0;
    size_t blockWeight = 0;
    size_t txCount = 0;
    if (m_chainstate->GetBlockStore().ReadBlock(pindex->location, block)) {
        blockSize = ::GetSerializeSize(block);
        // Weight = size * 4 (no segwit discount in INTcoin)
        blockWeight = blockSize * 4;
        txCount = block.vtx.size();
    }
    json << R"("size": )" << blockSize << ",";
    json << R"("weight": )" << blockWeight << ",";
    json << R"("tx_count": )" << txCount << ",";

    // Previous block hash (null for genesis)
    if (pindex->pprev) {
        json << R"("prev_block": ")" << pindex->hashPrev.ToString() << R"(",)";
    } else {
        json << R"("prev_block": null,)";
    }

    // Next block hash (if not tip) - using locked activeHeight
    const storage::CBlockIndex* pnext = nullptr;
    if (pindex->nHeight < activeHeight) {
        pnext = m_chainstate->ActiveChain()[pindex->nHeight + 1];
    }
    if (pnext) {
        json << R"("next_block": ")" << pnext->GetBlockHash().ToString() << R"(")";
    } else {
        json << R"("next_block": null)";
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

    // Not in mempool - try txindex for on-chain lookup
    if (m_txindex && m_txindex->IsInitialized()) {
        auto txInfo = m_txindex->GetTxInfo(hash);
        if (txInfo && m_chainstate) {
            // Found in txindex - get the block and transaction
            const storage::CBlockIndex* pindex = m_chainstate->GetBlockIndex(txInfo->block_hash);
            if (pindex) {
                CBlock block;
                if (m_chainstate->GetBlockStore().ReadBlock(pindex->location, block)) {
                    // Find transaction in block
                    if (txInfo->tx_index < block.vtx.size()) {
                        const CTransaction& tx = *block.vtx[txInfo->tx_index];

                        // Calculate confirmations
                        int32_t confirmations = m_chainstate->ActiveHeight() - txInfo->block_height + 1;

                        // Calculate total output value
                        CAmount totalValue = 0;
                        for (const auto& out : tx.vout) {
                            totalValue += out.nValue;
                        }

                        // Check if coinbase
                        bool isCoinbase = tx.IsCoinBase();

                        // Calculate fee (for non-coinbase)
                        // Note: For full fee calculation we'd need spent outputs
                        // This is a simplification - show fee as 0 for confirmed txs
                        CAmount fee = 0;

                        std::ostringstream json;
                        json << "{";
                        json << R"("txid": ")" << tx.GetHash().ToString() << R"(",)";
                        json << R"("block_hash": ")" << txInfo->block_hash.ToString() << R"(",)";
                        json << R"("block_height": )" << txInfo->block_height << ",";
                        json << R"("confirmations": )" << confirmations << ",";
                        json << R"("timestamp": )" << txInfo->timestamp << ",";
                        json << R"("size": )" << ::GetSerializeSize(tx) << ",";
                        json << R"("is_coinbase": )" << (isCoinbase ? "true" : "false") << ",";

                        // Inputs
                        json << R"("vin": [)";
                        bool firstIn = true;
                        for (const auto& vin : tx.vin) {
                            if (!firstIn) json << ",";
                            firstIn = false;
                            json << "{";
                            if (isCoinbase) {
                                json << R"("coinbase": true)";
                            } else {
                                json << R"("txid": ")" << vin.prevout.hash.ToString() << R"(",)";
                                json << R"("vout": )" << vin.prevout.n;
                                // Note: value requires looking up the spent output
                            }
                            json << "}";
                        }
                        json << "],";

                        // Outputs
                        json << R"("vout": [)";
                        bool firstOut = true;
                        for (size_t i = 0; i < tx.vout.size(); ++i) {
                            if (!firstOut) json << ",";
                            firstOut = false;
                            json << "{";
                            json << R"("value": )" << tx.vout[i].nValue << ",";
                            json << R"("n": )" << i << ",";
                            std::string addr = GetAddressFromScript(tx.vout[i].scriptPubKey);
                            if (!addr.empty()) {
                                json << R"("address": ")" << addr << R"(")";
                            } else {
                                json << R"("address": null)";
                            }
                            json << "}";
                        }
                        json << "],";

                        json << R"("value": )" << totalValue << ",";
                        json << R"("fee": )" << fee << ",";
                        json << R"("in_mempool": false)";
                        json << "}";
                        return json.str();
                    }
                }
            }
        }
    }

    return R"({"error": "Transaction not found", "code": 404, "in_mempool": false})";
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

    // Get additional data from address index if available
    CAmount totalReceived = 0;
    CAmount totalSent = 0;
    uint64_t txCount = 0;
    bool hasAddressIndex = false;

    if (m_addrindex && m_addrindex->IsInitialized()) {
        auto addrBalance = m_addrindex->GetAddressBalanceByHash(addrHash);
        if (addrBalance) {
            totalReceived = addrBalance->total_received;
            totalSent = addrBalance->total_sent;
            txCount = addrBalance->tx_count;
            hasAddressIndex = true;
        }
    }

    std::ostringstream json;
    json << "{";
    json << R"("address": ")" << address << R"(",)";
    json << R"("balance": )" << balance << ",";

    // Add total_received, total_sent, tx_count if address index available
    if (hasAddressIndex) {
        json << R"("total_received": )" << totalReceived << ",";
        json << R"("total_sent": )" << totalSent << ",";
        json << R"("tx_count": )" << txCount << ",";
    }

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

    // Build notification data JSON
    std::ostringstream data;
    data << "{";
    data << R"("hash": ")" << block.GetHash().ToString() << R"(",)";
    data << R"("prev_block": ")" << block.hashPrevBlock.ToString() << R"(",)";
    data << R"("time": )" << block.nTime << ",";
    data << R"("tx_count": )" << block.vtx.size();
    data << "}";

    // Broadcast to WebSocket clients
    if (m_ws_server) {
        m_ws_server->BroadcastJson("new_block", data.str());
    }
}

void Explorer::NotifyNewTransaction(const CTransaction& tx) {
    if (!m_running) {
        return;
    }

    // Build notification data JSON
    std::ostringstream data;
    data << "{";
    data << R"("txid": ")" << tx.GetHash().ToString() << R"(",)";
    data << R"("is_coinbase": )" << (tx.IsCoinBase() ? "true" : "false") << ",";
    data << R"("vin_count": )" << tx.vin.size() << ",";
    data << R"("vout_count": )" << tx.vout.size() << ",";

    // Calculate total output value
    CAmount totalValue = 0;
    for (const auto& out : tx.vout) {
        totalValue += out.nValue;
    }
    data << R"("value": )" << totalValue;
    data << "}";

    // Broadcast to WebSocket clients
    if (m_ws_server) {
        m_ws_server->BroadcastJson("new_tx", data.str());
    }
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

// ============================================================================
// Helper Functions
// ============================================================================

std::string Explorer::FormatAmount(CAmount amount) const {
    double value = static_cast<double>(amount) / 10000.0;
    std::ostringstream ss;
    ss << std::fixed << std::setprecision(4) << value << " INT";
    return ss.str();
}

std::string Explorer::FormatRelativeTime(int64_t timestamp) const {
    auto now = std::chrono::system_clock::now();
    auto blockTime = std::chrono::system_clock::from_time_t(timestamp);
    auto diff = std::chrono::duration_cast<std::chrono::seconds>(now - blockTime).count();

    if (diff < 0) return "in the future";
    if (diff < 60) return std::to_string(diff) + " seconds ago";
    if (diff < 3600) return std::to_string(diff / 60) + " minutes ago";
    if (diff < 86400) return std::to_string(diff / 3600) + " hours ago";
    return std::to_string(diff / 86400) + " days ago";
}

std::string Explorer::GetAddressFromScript(const std::vector<uint8_t>& script) const {
    // Extract address from P2PKH or P2SH script
    if (script.size() == 25 && script[0] == 0x76 && script[1] == 0xa9 &&
        script[2] == 20 && script[23] == 0x88 && script[24] == 0xac) {
        // P2PKH
        uint160 hash;
        std::memcpy(hash.begin(), &script[3], 20);
        return EncodeHash160(hash, "int1q");
    } else if (script.size() == 23 && script[0] == 0xa9 && script[1] == 20 && script[22] == 0x87) {
        // P2SH
        uint160 hash;
        std::memcpy(hash.begin(), &script[2], 20);
        return EncodeHash160(hash, "int1s");
    }
    return "";
}

CBlock Explorer::GetBlockByHeight(int height) const {
    CBlock block;
    if (!m_chainstate) return block;

    const storage::CBlockIndex* pindex = m_chainstate->ActiveChain()[height];
    if (pindex) {
        m_chainstate->GetBlockStore().ReadBlock(pindex->location, block);
    }
    return block;
}

SearchResult Explorer::PerformSearch(const std::string& query) const {
    SearchResult result;

    // Check if it's a block height
    if (std::all_of(query.begin(), query.end(), ::isdigit)) {
        int height = std::stoi(query);
        if (m_chainstate && height <= m_chainstate->ActiveHeight()) {
            result.type = SearchResultType::BLOCK_HEIGHT;
            result.value = query;
            result.display_name = "Block #" + query;
            return result;
        }
    }

    // Check if it's a hash (64 hex chars)
    if (query.length() == 64 &&
        std::all_of(query.begin(), query.end(), [](char c) { return std::isxdigit(c); })) {
        uint256 hash;
        hash.SetHex(query);

        // Check if it's a block hash
        if (m_chainstate && m_chainstate->GetBlockIndex(hash)) {
            result.type = SearchResultType::BLOCK_HASH;
            result.value = query;
            result.display_name = "Block";
            return result;
        }

        // Check if it's a transaction (via txindex)
        if (m_txindex) {
            auto txinfo = m_txindex->GetTxInfo(hash);
            if (txinfo) {
                result.type = SearchResultType::TRANSACTION;
                result.value = query;
                result.display_name = "Transaction";
                return result;
            }
        }

        // Check mempool
        if (m_mempool && m_mempool->GetEntry(hash)) {
            result.type = SearchResultType::TRANSACTION;
            result.value = query;
            result.display_name = "Transaction (unconfirmed)";
            return result;
        }
    }

    // Check if it's an address
    if (IsValidAddress(query)) {
        result.type = SearchResultType::ADDRESS;
        result.value = query;
        result.display_name = "Address";
        return result;
    }

    return result;
}

std::vector<RichListEntry> Explorer::ComputeRichList(size_t limit) const {
    std::map<std::string, CAmount> balances;

    if (m_utxo_set) {
        m_utxo_set->ForEachCoin([&](const COutPoint& outpoint, const storage::Coin& coin) {
            std::string addr = GetAddressFromScript(
                std::vector<uint8_t>(coin.out.scriptPubKey.begin(), coin.out.scriptPubKey.end()));
            if (!addr.empty()) {
                balances[addr] += coin.out.nValue;
            }
            return true;
        });
    }

    // Sort by balance
    std::vector<std::pair<std::string, CAmount>> sorted(balances.begin(), balances.end());
    std::sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) {
        return a.second > b.second;
    });

    // Calculate total supply
    CAmount totalSupply = 0;
    for (const auto& [addr, balance] : sorted) {
        totalSupply += balance;
    }

    // Build result
    std::vector<RichListEntry> result;
    size_t count = std::min(limit, sorted.size());
    for (size_t i = 0; i < count; ++i) {
        RichListEntry entry;
        entry.address = sorted[i].first;
        entry.balance = sorted[i].second;
        // NOLINTNEXTLINE(readability-simplify-boolean-expr) lgtm[cpp/constant-comparison]: guard against division by zero
        entry.percentage = totalSupply > 0 ? (static_cast<double>(sorted[i].second) / totalSupply) * 100.0 : 0.0;
        result.push_back(entry);
    }

    return result;
}

// ============================================================================
// New API Handlers
// ============================================================================

std::string Explorer::HandleBlocksRequest(int page, int limit) const {
    if (!m_chainstate) {
        return R"({"error": "Chainstate not available", "code": 503})";
    }

    limit = std::min(std::max(limit, 1), 100);
    int height = m_chainstate->ActiveHeight();
    int start = height - (page * limit);
    int end = start - limit + 1;
    if (end < 0) end = 0;

    std::ostringstream json;
    json << R"({"blocks": [)";

    bool first = true;
    for (int h = start; h >= end; --h) {
        const storage::CBlockIndex* pindex = m_chainstate->ActiveChain()[h];
        if (!pindex) continue;

        if (!first) json << ",";
        first = false;

        json << "{";
        json << R"("height": )" << h << ",";
        json << R"("hash": ")" << pindex->GetBlockHash().ToString() << R"(",)";
        json << R"("time": )" << pindex->nTime << ",";
        json << R"("difficulty": )" << std::fixed << std::setprecision(8)
             << mining::GetDifficulty(pindex->nBits);
        json << "}";
    }

    json << R"(], "page": )" << page;
    json << R"(, "limit": )" << limit;
    json << R"(, "total": )" << (height + 1);
    json << "}";

    return json.str();
}

std::string Explorer::HandleBlockTxsRequest(const std::string& blockId) const {
    if (!m_chainstate) {
        return R"({"error": "Chainstate not available", "code": 503})";
    }

    const storage::CBlockIndex* pindex = nullptr;

    if (std::all_of(blockId.begin(), blockId.end(), ::isdigit)) {
        int height = std::stoi(blockId);
        pindex = m_chainstate->ActiveChain()[height];
    } else if (blockId.length() == 64) {
        uint256 hash;
        hash.SetHex(blockId);
        pindex = m_chainstate->GetBlockIndex(hash);
    }

    if (!pindex) {
        return R"({"error": "Block not found", "code": 404})";
    }

    CBlock block;
    if (!m_chainstate->GetBlockStore().ReadBlock(pindex->location, block)) {
        return R"({"error": "Could not read block", "code": 500})";
    }

    std::ostringstream json;
    json << R"({"txs": [)";

    bool first = true;
    for (const auto& tx : block.vtx) {
        if (!first) json << ",";
        first = false;

        CAmount value = 0;
        for (const auto& out : tx->vout) value += out.nValue;

        json << "{";
        json << R"("txid": ")" << tx->GetHash().ToString() << R"(",)";
        json << R"("is_coinbase": )" << (tx->IsCoinBase() ? "true" : "false") << ",";
        json << R"("vin_count": )" << tx->vin.size() << ",";
        json << R"("vout_count": )" << tx->vout.size() << ",";
        json << R"("value": )" << value;
        json << "}";
    }

    json << R"(], "count": )" << block.vtx.size();
    json << "}";

    return json.str();
}

std::string Explorer::HandleMempoolRequest() const {
    if (!m_mempool) {
        return R"({"error": "Mempool not available", "code": 503})";
    }

    auto txids = m_mempool->GetAllTxIds(100);

    std::ostringstream json;
    json << R"({"txs": [)";

    bool first = true;
    for (const auto& txid : txids) {
        const auto* entry = m_mempool->GetEntry(txid);
        if (!entry) continue;

        if (!first) json << ",";
        first = false;

        const auto& tx = entry->GetTx();
        CAmount value = 0;
        for (const auto& out : tx->vout) value += out.nValue;

        json << "{";
        json << R"("txid": ")" << tx->GetHash().ToString() << R"(",)";
        json << R"("size": )" << entry->GetTxSize() << ",";
        json << R"("fee": )" << entry->GetFee() << ",";
        json << R"("time": )" << entry->GetTime() << ",";
        json << R"("value": )" << value;
        json << "}";
    }

    json << R"(], "size": )" << m_mempool->Size();
    json << R"(, "bytes": )" << m_mempool->Bytes();
    json << "}";

    return json.str();
}

std::string Explorer::HandleRichListRequest(int limit) const {
    // Use cached rich list if recent
    auto now = std::chrono::system_clock::now().time_since_epoch().count() / 1000000000;
    size_t actualLimit = static_cast<size_t>(limit > 0 ? limit : m_config.rich_list_size);

    {
        std::lock_guard<std::mutex> lock(m_richlist_mutex);
        if (now - m_richlist_cache_time < 60 && !m_richlist_cache.empty() &&
            m_richlist_cache.size() >= actualLimit) {
            // Use cache
            std::ostringstream json;
            json << R"({"addresses": [)";
            bool first = true;
            size_t count = 0;
            for (const auto& entry : m_richlist_cache) {
                if (count >= actualLimit) break;
                if (!first) json << ",";
                first = false;
                json << R"({"address": ")" << entry.address << R"(",)";
                json << R"("balance": )" << entry.balance << ",";
                json << R"("percentage": )" << std::fixed << std::setprecision(2) << entry.percentage;
                json << "}";
                ++count;
            }
            json << R"(], "cached": true})";
            return json.str();
        }
    }

    auto richList = ComputeRichList(actualLimit);

    {
        std::lock_guard<std::mutex> lock(m_richlist_mutex);
        m_richlist_cache = richList;
        m_richlist_cache_time = now;
    }

    std::ostringstream json;
    json << R"({"addresses": [)";
    bool first = true;
    for (const auto& entry : richList) {
        if (!first) json << ",";
        first = false;
        json << R"({"address": ")" << entry.address << R"(",)";
        json << R"("balance": )" << entry.balance << ",";
        json << R"("percentage": )" << std::fixed << std::setprecision(2) << entry.percentage;
        json << "}";
    }
    json << R"(], "cached": false})";

    return json.str();
}

std::string Explorer::HandleSearchRequest(const std::string& query) const {
    auto result = PerformSearch(query);

    std::ostringstream json;
    json << "{";
    json << R"("found": )" << (result.type != SearchResultType::NONE ? "true" : "false") << ",";
    json << R"("type": ")";
    switch (result.type) {
        case SearchResultType::BLOCK_HASH: json << "block"; break;
        case SearchResultType::BLOCK_HEIGHT: json << "block"; break;
        case SearchResultType::TRANSACTION: json << "transaction"; break;
        case SearchResultType::ADDRESS: json << "address"; break;
        default: json << "none"; break;
    }
    json << R"(",)";
    json << R"("value": ")" << result.value << R"(",)";
    json << R"("display": ")" << result.display_name << R"(")";
    json << "}";

    return json.str();
}

std::string Explorer::HandleAddressTxsRequest(const std::string& address, int page, int limit) const {
    if (!IsValidAddress(address)) {
        return R"({"error": "Invalid address", "code": 400})";
    }

    if (!m_addrindex) {
        return R"({"error": "Address index not available", "code": 503})";
    }

    page = std::max(page, 0);
    limit = std::min(std::max(limit, 1), 100);
    size_t offset = static_cast<size_t>(page) * static_cast<size_t>(limit);

    auto history = m_addrindex->GetAddressHistory(address, limit, offset);

    std::ostringstream json;
    json << R"({"txs": [)";

    bool first = true;
    for (const auto& entry : history) {
        if (!first) json << ",";
        first = false;

        json << "{";
        json << R"("txid": ")" << entry.txid.ToString() << R"(",)";
        json << R"("height": )" << entry.block_height << ",";
        json << R"("time": )" << entry.timestamp << ",";
        json << R"("is_input": )" << (entry.is_input ? "true" : "false") << ",";
        json << R"("value": )" << entry.value;
        json << "}";
    }

    json << R"(], "page": )" << page;
    json << R"(, "limit": )" << limit;
    json << "}";

    return json.str();
}

std::string Explorer::HandleAddressUtxosRequest(const std::string& address) const {
    if (!IsValidAddress(address)) {
        return R"({"error": "Invalid address", "code": 400})";
    }

    uint160 addrHash;
    bool isPubkeyHash;
    if (!DecodeHash160(address, addrHash, isPubkeyHash)) {
        return R"({"error": "Failed to decode address", "code": 400})";
    }

    if (!m_utxo_set) {
        return R"({"error": "UTXO set not available", "code": 503})";
    }

    std::ostringstream json;
    json << R"({"utxos": [)";

    bool first = true;
    size_t count = 0;

    m_utxo_set->ForEachCoin([&](const COutPoint& outpoint, const storage::Coin& coin) {
        if (count >= 100) return false;

        const auto& script = coin.out.scriptPubKey;
        uint160 scriptHash;

        // Check P2PKH
        if (isPubkeyHash && script.size() == 25 && script[0] == 0x76) {
            std::memcpy(scriptHash.begin(), &script[3], 20);
            if (scriptHash == addrHash) {
                if (!first) json << ",";
                first = false;
                json << "{";
                json << R"("txid": ")" << outpoint.hash.ToString() << R"(",)";
                json << R"("vout": )" << outpoint.n << ",";
                json << R"("value": )" << coin.out.nValue << ",";
                json << R"("height": )" << coin.nHeight;
                json << "}";
                count++;
            }
        }
        // Check P2SH
        else if (!isPubkeyHash && script.size() == 23 && script[0] == 0xa9) {
            std::memcpy(scriptHash.begin(), &script[2], 20);
            if (scriptHash == addrHash) {
                if (!first) json << ",";
                first = false;
                json << "{";
                json << R"("txid": ")" << outpoint.hash.ToString() << R"(",)";
                json << R"("vout": )" << outpoint.n << ",";
                json << R"("value": )" << coin.out.nValue << ",";
                json << R"("height": )" << coin.nHeight;
                json << "}";
                count++;
            }
        }

        return true;
    });

    json << R"(], "count": )" << count << "}";

    return json.str();
}

std::string Explorer::HandleSupplyRequest() const {
    CAmount totalSupply = 0;

    if (m_utxo_set) {
        m_utxo_set->ForEachCoin([&](const COutPoint& outpoint, const storage::Coin& coin) {
            totalSupply += coin.out.nValue;
            return true;
        });
    }

    int height = m_chainstate ? m_chainstate->ActiveHeight() : 0;

    std::ostringstream json;
    json << "{";
    json << R"("total_supply": )" << totalSupply << ",";
    json << R"("total_supply_display": ")" << FormatAmount(totalSupply) << R"(",)";
    json << R"("max_supply": 2210000000000000000,)";  // 221 trillion * 10000
    json << R"("block_height": )" << height;
    json << "}";

    return json.str();
}

// ============================================================================
// HTML Page Renderers
// ============================================================================

std::string Explorer::RenderBlocksPage(int page, int limit) const {
    std::ostringstream html;
    html << GetPageHeader("Blocks");

    // Search bar
    html << R"(<div class="card" style="margin-bottom: 20px;">)";
    html << R"(<form action="/search" method="GET" style="display: flex; gap: 10px;">)";
    html << R"(<input type="text" name="q" placeholder="Search by block hash, tx, or address..." )";
    html << R"(style="flex: 1; padding: 12px; border-radius: 8px; border: 1px solid var(--border-color); )";
    html << R"(background: var(--bg-secondary); color: var(--text-primary);">)";
    html << R"(<button type="submit" style="padding: 12px 24px; border-radius: 8px; )";
    html << R"(background: linear-gradient(135deg, var(--accent-cyan), var(--accent-purple)); )";
    html << R"(border: none; color: white; cursor: pointer; font-weight: bold;">Search</button>)";
    html << R"(</form></div>)";

    html << R"(<div class="card">)";
    html << R"(<h2 style="margin-bottom: 20px; color: var(--accent-cyan);">Recent Blocks</h2>)";
    html << R"(<div style="overflow-x: auto;">)";
    html << R"(<table style="width: 100%; border-collapse: collapse;">)";
    html << R"(<thead><tr style="border-bottom: 1px solid var(--border-color);">)";
    html << R"(<th style="text-align: left; padding: 12px; color: var(--text-secondary);">Height</th>)";
    html << R"(<th style="text-align: left; padding: 12px; color: var(--text-secondary);">Hash</th>)";
    html << R"(<th style="text-align: left; padding: 12px; color: var(--text-secondary);">Age</th>)";
    html << R"(<th style="text-align: right; padding: 12px; color: var(--text-secondary);">Txs</th>)";
    html << R"(</tr></thead><tbody>)";

    if (m_chainstate) {
        int height = m_chainstate->ActiveHeight();
        int start = height - (page * limit);
        int end = start - limit + 1;
        if (end < 0) end = 0;

        for (int h = start; h >= end; --h) {
            const storage::CBlockIndex* pindex = m_chainstate->ActiveChain()[h];
            if (!pindex) continue;

            // Get tx count from block
            CBlock block;
            size_t txCount = 0;
            if (m_chainstate->GetBlockStore().ReadBlock(pindex->location, block)) {
                txCount = block.vtx.size();
            }

            html << R"(<tr style="border-bottom: 1px solid var(--border-color);">)";
            html << R"(<td style="padding: 12px;"><a href="/block/)" << h << R"(">)" << h << R"(</a></td>)";
            html << R"(<td style="padding: 12px;" class="mono hash">)";
            html << R"(<a href="/block/)" << pindex->GetBlockHash().ToString() << R"(">)";
            html << pindex->GetBlockHash().ToString().substr(0, 16) << "...";
            html << R"(</a></td>)";
            html << R"(<td style="padding: 12px; color: var(--text-secondary);">)" << FormatRelativeTime(pindex->nTime) << R"(</td>)";
            html << R"(<td style="padding: 12px; text-align: right;">)" << txCount << R"(</td>)";
            html << R"(</tr>)";
        }
    }

    html << R"(</tbody></table></div>)";

    // Pagination
    html << R"(<div style="margin-top: 20px; display: flex; justify-content: center; gap: 10px;">)";
    if (page > 0) {
        html << R"(<a href="/blocks?page=)" << (page - 1) << R"(" style="padding: 8px 16px; )";
        html << R"(background: var(--bg-secondary); border-radius: 4px;">&laquo; Previous</a>)";
    }
    html << R"(<span style="padding: 8px 16px;">Page )" << (page + 1) << R"(</span>)";
    html << R"(<a href="/blocks?page=)" << (page + 1) << R"(" style="padding: 8px 16px; )";
    html << R"(background: var(--bg-secondary); border-radius: 4px;">Next &raquo;</a>)";
    html << R"(</div></div>)";

    html << HTML_FOOTER;
    return html.str();
}

std::string Explorer::RenderBlockPage(const std::string& blockId) const {
    std::ostringstream html;

    if (!m_chainstate) {
        html << GetPageHeader("Error");
        html << R"(<div class="card"><h2>Error</h2><p>Chainstate not available</p></div>)";
        html << HTML_FOOTER;
        return html.str();
    }

    std::lock_guard<std::mutex> lock(m_chainstate_lock);

    const storage::CBlockIndex* pindex = nullptr;
    if (std::all_of(blockId.begin(), blockId.end(), ::isdigit) && blockId.size() <= 9) {
        int height = std::stoi(blockId);
        if (height >= 0) {
            pindex = m_chainstate->ActiveChain()[height];
        }
    } else if (blockId.length() == 64) {
        uint256 hash;
        hash.SetHex(blockId);
        pindex = m_chainstate->GetBlockIndex(hash);
    }

    if (!pindex) {
        html << GetPageHeader("Block Not Found");
        html << R"(<div class="card"><h2>Block Not Found</h2></div>)";
        html << HTML_FOOTER;
        return html.str();
    }

    CBlock block;
    m_chainstate->GetBlockStore().ReadBlock(pindex->location, block);

    html << GetPageHeader("Block #" + std::to_string(pindex->nHeight));

    // Block details card
    html << R"(<div class="card">)";
    html << R"(<h2 style="color: var(--accent-cyan); margin-bottom: 20px;">Block #)" << pindex->nHeight << R"(</h2>)";

    html << R"(<div style="display: grid; grid-template-columns: auto 1fr; gap: 10px 20px;">)";
    html << R"(<div style="color: var(--text-secondary);">Hash:</div>)";
    html << R"(<div class="mono hash" style="word-break: break-all;">)" << pindex->GetBlockHash().ToString();
    html << R"( <button onclick="navigator.clipboard.writeText(')" << pindex->GetBlockHash().ToString();
    html << "')" << R"( style="background: var(--accent-purple); border: none; padding: 2px 8px; border-radius: 4px; color: white; cursor: pointer; font-size: 0.8em;">Copy</button></div>)";

    html << R"(<div style="color: var(--text-secondary);">Time:</div>)";
    html << R"(<div>)" << FormatRelativeTime(pindex->nTime) << R"( <span style="color: var(--text-secondary);">()" << pindex->nTime << R"()</span></div>)";

    html << R"(<div style="color: var(--text-secondary);">Difficulty:</div>)";
    html << R"(<div>)" << std::fixed << std::setprecision(8) << mining::GetDifficulty(pindex->nBits) << R"(</div>)";

    html << R"(<div style="color: var(--text-secondary);">Merkle Root:</div>)";
    html << R"(<div class="mono hash" style="word-break: break-all;">)" << pindex->hashMerkleRoot.ToString() << R"(</div>)";

    html << R"(<div style="color: var(--text-secondary);">Transactions:</div>)";
    html << R"(<div>)" << block.vtx.size() << R"(</div>)";

    if (pindex->pprev) {
        html << R"(<div style="color: var(--text-secondary);">Previous Block:</div>)";
        html << R"(<div><a href="/block/)" << pindex->hashPrev.ToString() << R"(">)" << pindex->hashPrev.ToString().substr(0, 16) << R"(...</a></div>)";
    }

    html << R"(</div></div>)";

    // Transactions card
    html << R"(<div class="card">)";
    html << R"(<h3 style="color: var(--accent-cyan); margin-bottom: 15px;">Transactions</h3>)";
    html << R"(<table style="width: 100%; border-collapse: collapse;">)";
    html << R"(<thead><tr style="border-bottom: 1px solid var(--border-color);">)";
    html << R"(<th style="text-align: left; padding: 10px; color: var(--text-secondary);">TxID</th>)";
    html << R"(<th style="text-align: center; padding: 10px; color: var(--text-secondary);">Inputs</th>)";
    html << R"(<th style="text-align: center; padding: 10px; color: var(--text-secondary);">Outputs</th>)";
    html << R"(<th style="text-align: right; padding: 10px; color: var(--text-secondary);">Value</th>)";
    html << R"(</tr></thead><tbody>)";

    for (const auto& tx : block.vtx) {
        CAmount value = 0;
        for (const auto& out : tx->vout) value += out.nValue;

        html << R"(<tr style="border-bottom: 1px solid var(--border-color);">)";
        html << R"(<td style="padding: 10px;"><a href="/tx/)" << tx->GetHash().ToString() << R"(" class="mono">)";
        html << tx->GetHash().ToString().substr(0, 16) << R"(...</a>)";
        if (tx->IsCoinBase()) html << R"( <span class="badge badge-success">Coinbase</span>)";
        html << R"(</td>)";
        html << R"(<td style="padding: 10px; text-align: center;">)" << tx->vin.size() << R"(</td>)";
        html << R"(<td style="padding: 10px; text-align: center;">)" << tx->vout.size() << R"(</td>)";
        html << R"(<td style="padding: 10px; text-align: right;">)" << FormatAmount(value) << R"(</td>)";
        html << R"(</tr>)";
    }

    html << R"(</tbody></table></div>)";
    html << HTML_FOOTER;

    return html.str();
}

/**
 * Render the HTML page for a single transaction.
 * Displays transaction details including inputs, outputs, fees, and confirmation status.
 */
std::string Explorer::RenderTxPage(const std::string& txid) const {
    std::ostringstream html;

    if (txid.length() != 64) {
        html << GetPageHeader("Invalid Transaction");
        html << R"(<div class="card"><h2>Invalid Transaction ID</h2></div>)";
        html << HTML_FOOTER;
        return html.str();
    }

    uint256 hash;
    hash.SetHex(txid);

    // Check mempool first
    CTransactionRef tx;
    int32_t blockHeight = -1;
    int64_t timestamp = 0;

    if (m_mempool) {
        const auto* entry = m_mempool->GetEntry(hash);
        if (entry) {
            tx = entry->GetTx();
            timestamp = entry->GetTime();
        }
    }

    // Check txindex
    if (!tx && m_txindex && m_chainstate) {
        auto info = m_txindex->GetTxInfo(hash);
        if (info) {
            const storage::CBlockIndex* pindex = m_chainstate->GetBlockIndex(info->block_hash);
            if (pindex) {
                CBlock block;
                if (m_chainstate->GetBlockStore().ReadBlock(pindex->location, block)) {
                    for (const auto& btx : block.vtx) {
                        if (btx->GetHash() == hash) {
                            tx = btx;
                            blockHeight = info->block_height;
                            timestamp = info->timestamp;
                            break;
                        }
                    }
                }
            }
        }
    }

    if (!tx) {
        html << GetPageHeader("Transaction Not Found");
        html << R"(<div class="card"><h2>Transaction Not Found</h2>)";
        html << R"(<p>Transaction not found. It may not be indexed yet.</p></div>)";
        html << HTML_FOOTER;
        return html.str();
    }

    CAmount totalOut = 0;
    for (const auto& out : tx->vout) totalOut += out.nValue;

    html << GetPageHeader("Transaction");

    html << R"(<div class="card">)";
    html << R"(<h2 style="color: var(--accent-cyan); margin-bottom: 20px;">Transaction</h2>)";

    html << R"(<div style="display: grid; grid-template-columns: auto 1fr; gap: 10px 20px;">)";
    html << R"(<div style="color: var(--text-secondary);">TxID:</div>)";
    html << R"(<div class="mono hash" style="word-break: break-all;">)" << txid;
    html << R"( <button onclick="navigator.clipboard.writeText(')" << txid;
    html << "')" << R"( style="background: var(--accent-purple); border: none; padding: 2px 8px; border-radius: 4px; color: white; cursor: pointer; font-size: 0.8em;">Copy</button></div>)";

    html << R"(<div style="color: var(--text-secondary);">Status:</div>)";
    if (blockHeight >= 0) {
        int confirmations = m_chainstate->ActiveHeight() - blockHeight + 1;
        html << R"(<div><span class="badge badge-success">Confirmed</span> )" << confirmations << R"( confirmations</div>)";
    } else {
        html << R"(<div><span class="badge badge-warning">Unconfirmed</span></div>)";
    }

    if (blockHeight >= 0) {
        html << R"(<div style="color: var(--text-secondary);">Block:</div>)";
        html << R"(<div><a href="/block/)" << blockHeight << R"(">)" << blockHeight << R"(</a></div>)";
    }

    html << R"(<div style="color: var(--text-secondary);">Time:</div>)";
    html << R"(<div>)" << FormatRelativeTime(timestamp) << R"(</div>)";

    html << R"(<div style="color: var(--text-secondary);">Total Output:</div>)";
    html << R"(<div style="color: var(--accent-cyan); font-weight: bold;">)" << FormatAmount(totalOut) << R"(</div>)";

    html << R"(</div></div>)";

    // Outputs
    html << R"(<div class="card">)";
    html << R"(<h3 style="color: var(--accent-cyan); margin-bottom: 15px;">Outputs ()" << tx->vout.size() << R"()</h3>)";

    for (size_t i = 0; i < tx->vout.size(); ++i) {
        const auto& out = tx->vout[i];
        std::string addr = GetAddressFromScript(
            std::vector<uint8_t>(out.scriptPubKey.begin(), out.scriptPubKey.end()));

        html << R"(<div style="display: flex; justify-content: space-between; padding: 10px; border-bottom: 1px solid var(--border-color);">)";
        html << R"(<div>)";
        if (!addr.empty()) {
            html << R"(<a href="/address/)" << addr << R"(" class="mono">)" << addr << R"(</a>)";
        } else {
            html << R"(<span class="mono" style="color: var(--text-secondary);">Non-standard output</span>)";
        }
        html << R"(</div>)";
        html << R"(<div style="color: var(--accent-cyan);">)" << FormatAmount(out.nValue) << R"(</div>)";
        html << R"(</div>)";
    }

    html << R"(</div>)";
    html << HTML_FOOTER;

    return html.str();
}

std::string Explorer::RenderAddressPage(const std::string& address) const {
    std::ostringstream html;

    if (!IsValidAddress(address)) {
        html << GetPageHeader("Invalid Address");
        html << R"(<div class="card"><h2>Invalid Address</h2></div>)";
        html << HTML_FOOTER;
        return html.str();
    }

    // Get balance from UTXO set
    CAmount balance = 0;
    uint64_t utxoCount = 0;

    uint160 addrHash;
    bool isPubkeyHash;
    DecodeHash160(address, addrHash, isPubkeyHash);

    if (m_utxo_set) {
        m_utxo_set->ForEachCoin([&](const COutPoint& outpoint, const storage::Coin& coin) {
            const auto& script = coin.out.scriptPubKey;
            uint160 scriptHash;

            if (isPubkeyHash && script.size() == 25 && script[0] == 0x76) {
                std::memcpy(scriptHash.begin(), &script[3], 20);
                if (scriptHash == addrHash) {
                    if (MoneyRange(coin.out.nValue) && MoneyRange(balance + coin.out.nValue)) {
                        balance += coin.out.nValue;
                    }
                    utxoCount++;
                }
            } else if (!isPubkeyHash && script.size() == 23 && script[0] == 0xa9) {
                std::memcpy(scriptHash.begin(), &script[2], 20);
                if (scriptHash == addrHash) {
                    if (MoneyRange(coin.out.nValue) && MoneyRange(balance + coin.out.nValue)) {
                        balance += coin.out.nValue;
                    }
                    utxoCount++;
                }
            }
            return utxoCount < 10000;  // Limit
        });
    }

    html << GetPageHeader("Address");

    html << R"(<div class="card">)";
    html << R"(<h2 style="color: var(--accent-cyan); margin-bottom: 20px;">Address</h2>)";

    html << R"(<div style="display: grid; grid-template-columns: auto 1fr; gap: 10px 20px;">)";
    html << R"(<div style="color: var(--text-secondary);">Address:</div>)";
    html << R"(<div class="mono hash" style="word-break: break-all;">)" << HtmlEscape(address);
    html << R"( <button onclick="navigator.clipboard.writeText(')" << HtmlEscape(address);
    html << "')" << R"( style="background: var(--accent-purple); border: none; padding: 2px 8px; border-radius: 4px; color: white; cursor: pointer; font-size: 0.8em;">Copy</button></div>)";

    html << R"(<div style="color: var(--text-secondary);">Balance:</div>)";
    html << R"(<div style="color: var(--accent-cyan); font-size: 1.5em; font-weight: bold;">)" << FormatAmount(balance) << R"(</div>)";

    html << R"(<div style="color: var(--text-secondary);">UTXOs:</div>)";
    html << R"(<div>)" << utxoCount << R"(</div>)";

    html << R"(</div></div>)";

    // Transaction history
    if (m_addrindex) {
        auto history = m_addrindex->GetAddressHistory(address, 50, 0);

        if (!history.empty()) {
            html << R"(<div class="card">)";
            html << R"(<h3 style="color: var(--accent-cyan); margin-bottom: 15px;">Transaction History</h3>)";
            html << R"(<table style="width: 100%; border-collapse: collapse;">)";
            html << R"(<thead><tr style="border-bottom: 1px solid var(--border-color);">)";
            html << R"(<th style="text-align: left; padding: 10px; color: var(--text-secondary);">TxID</th>)";
            html << R"(<th style="text-align: center; padding: 10px; color: var(--text-secondary);">Type</th>)";
            html << R"(<th style="text-align: right; padding: 10px; color: var(--text-secondary);">Amount</th>)";
            html << R"(<th style="text-align: right; padding: 10px; color: var(--text-secondary);">Block</th>)";
            html << R"(</tr></thead><tbody>)";

            for (const auto& entry : history) {
                html << R"(<tr style="border-bottom: 1px solid var(--border-color);">)";
                html << R"(<td style="padding: 10px;"><a href="/tx/)" << entry.txid.ToString() << R"(" class="mono">)";
                html << entry.txid.ToString().substr(0, 16) << R"(...</a></td>)";
                html << R"(<td style="padding: 10px; text-align: center;">)";
                if (entry.is_input) {
                    html << R"(<span style="color: var(--error);">Sent</span>)";
                } else {
                    html << R"(<span style="color: var(--success);">Received</span>)";
                }
                html << R"(</td>)";
                html << R"(<td style="padding: 10px; text-align: right;">)" << FormatAmount(entry.value) << R"(</td>)";
                html << R"(<td style="padding: 10px; text-align: right;"><a href="/block/)" << entry.block_height << R"(">)";
                html << entry.block_height << R"(</a></td>)";
                html << R"(</tr>)";
            }

            html << R"(</tbody></table></div>)";
        }
    }

    html << HTML_FOOTER;
    return html.str();
}

std::string Explorer::RenderMempoolPage() const {
    std::ostringstream html;
    html << GetPageHeader("Mempool");

    html << R"(<div class="card">)";
    html << R"(<h2 style="color: var(--accent-cyan); margin-bottom: 20px;">Mempool</h2>)";

    if (!m_mempool) {
        html << R"(<p>Mempool not available</p></div>)";
        html << HTML_FOOTER;
        return html.str();
    }

    auto stats = m_mempool->GetStats();

    html << R"(<div class="grid" style="margin-bottom: 20px;">)";
    html << R"(<div class="card card-centered"><div class="stat-value">)" << m_mempool->Size() << R"(</div>)";
    html << R"(<div class="stat-label">Transactions</div></div>)";
    html << R"(<div class="card card-centered"><div class="stat-value">)" << (m_mempool->Bytes() / 1024) << R"( KB</div>)";
    html << R"(<div class="stat-label">Size</div></div>)";
    html << R"(<div class="card card-centered"><div class="stat-value">)" << FormatAmount(stats.total_fee) << R"(</div>)";
    html << R"(<div class="stat-label">Total Fees</div></div>)";
    html << R"(</div>)";

    auto txids = m_mempool->GetAllTxIds(50);

    if (!txids.empty()) {
        html << R"(<table style="width: 100%; border-collapse: collapse;">)";
        html << R"(<thead><tr style="border-bottom: 1px solid var(--border-color);">)";
        html << R"(<th style="text-align: left; padding: 10px; color: var(--text-secondary);">TxID</th>)";
        html << R"(<th style="text-align: right; padding: 10px; color: var(--text-secondary);">Size</th>)";
        html << R"(<th style="text-align: right; padding: 10px; color: var(--text-secondary);">Fee</th>)";
        html << R"(<th style="text-align: right; padding: 10px; color: var(--text-secondary);">Age</th>)";
        html << R"(</tr></thead><tbody>)";

        for (const auto& txid : txids) {
            const auto* entry = m_mempool->GetEntry(txid);
            if (!entry) continue;

            const auto& tx = entry->GetTx();
            html << R"(<tr style="border-bottom: 1px solid var(--border-color);">)";
            html << R"(<td style="padding: 10px;"><a href="/tx/)" << tx->GetHash().ToString() << R"(" class="mono">)";
            html << tx->GetHash().ToString().substr(0, 20) << R"(...</a></td>)";
            html << R"(<td style="padding: 10px; text-align: right;">)" << entry->GetTxSize() << R"( bytes</td>)";
            html << R"(<td style="padding: 10px; text-align: right;">)" << FormatAmount(entry->GetFee()) << R"(</td>)";
            html << R"(<td style="padding: 10px; text-align: right;">)" << FormatRelativeTime(entry->GetTime()) << R"(</td>)";
            html << R"(</tr>)";
        }

        html << R"(</tbody></table>)";
    } else {
        html << R"(<p style="color: var(--text-secondary);">Mempool is empty</p>)";
    }

    html << R"(</div>)";
    html << HTML_FOOTER;

    return html.str();
}

std::string Explorer::RenderRichListPage() const {
    std::ostringstream html;
    html << GetPageHeader("Rich List");

    html << R"(<div class="card">)";
    html << R"(<h2 style="color: var(--accent-cyan); margin-bottom: 20px;">Top Addresses by Balance</h2>)";

    auto richList = ComputeRichList(100);

    html << R"(<table style="width: 100%; border-collapse: collapse;">)";
    html << R"(<thead><tr style="border-bottom: 1px solid var(--border-color);">)";
    html << R"(<th style="text-align: center; padding: 10px; color: var(--text-secondary);">#</th>)";
    html << R"(<th style="text-align: left; padding: 10px; color: var(--text-secondary);">Address</th>)";
    html << R"(<th style="text-align: right; padding: 10px; color: var(--text-secondary);">Balance</th>)";
    html << R"(<th style="text-align: right; padding: 10px; color: var(--text-secondary);">% of Supply</th>)";
    html << R"(</tr></thead><tbody>)";

    int rank = 1;
    for (const auto& entry : richList) {
        html << R"(<tr style="border-bottom: 1px solid var(--border-color);">)";
        html << R"(<td style="padding: 10px; text-align: center;">)" << rank++ << R"(</td>)";
        html << R"(<td style="padding: 10px;"><a href="/address/)" << entry.address << R"(" class="mono">)";
        html << entry.address << R"(</a></td>)";
        html << R"(<td style="padding: 10px; text-align: right; color: var(--accent-cyan);">)" << FormatAmount(entry.balance) << R"(</td>)";
        html << R"(<td style="padding: 10px; text-align: right;">)" << std::fixed << std::setprecision(2) << entry.percentage << R"(%</td>)";
        html << R"(</tr>)";
    }

    html << R"(</tbody></table></div>)";
    html << HTML_FOOTER;

    return html.str();
}

std::string Explorer::RenderSearchPage(const std::string& query) const {
    auto result = PerformSearch(query);

    // If found, redirect
    if (result.type != SearchResultType::NONE) {
        std::string redirect;
        switch (result.type) {
            case SearchResultType::BLOCK_HASH:
            case SearchResultType::BLOCK_HEIGHT:
                redirect = "/block/" + result.value;
                break;
            case SearchResultType::TRANSACTION:
                redirect = "/tx/" + result.value;
                break;
            case SearchResultType::ADDRESS:
                redirect = "/address/" + result.value;
                break;
            default:
                break;
        }

        if (!redirect.empty()) {
            std::ostringstream html;
            html << R"(<!DOCTYPE html><html><head>)";
            html << R"(<meta http-equiv="refresh" content="0; url=)" << redirect << R"(">)";
            html << R"(</head><body>Redirecting...</body></html>)";
            return html.str();
        }
    }

    std::ostringstream html;
    html << GetPageHeader("Search Results");

    html << R"(<div class="card">)";
    html << R"(<h2 style="color: var(--accent-cyan); margin-bottom: 20px;">Search Results</h2>)";
    html << R"(<p>No results found for: <strong>)" << HtmlEscape(query) << R"(</strong></p>)";
    html << R"(<p style="color: var(--text-secondary);">Try searching for:</p>)";
    html << R"(<ul style="color: var(--text-secondary); margin-left: 20px;">)";
    html << R"(<li>Block height (e.g., 12345)</li>)";
    html << R"(<li>Block hash (64 hex characters)</li>)";
    html << R"(<li>Transaction ID (64 hex characters)</li>)";
    html << R"(<li>Address (int1q... format)</li>)";
    html << R"(</ul></div>)";

    html << HTML_FOOTER;
    return html.str();
}

// ============================================================================
// Faucet implementation
// ============================================================================

bool Explorer::IsFaucetAvailable() const {
    if (!m_config.faucet_enabled) return false;
    if (!m_walletManager) return false;

    // Only available on testnet and signet
    if (m_config.chain_type != net::ChainType::TESTNET &&
        m_config.chain_type != net::ChainType::SIGNET) {
        return false;
    }

    return true;
}

/** Render the testnet/signet faucet page with a form to request coins. */
std::string Explorer::RenderFaucetPage() const {
    std::ostringstream html;
    html << GetPageHeader("Faucet");

    // Determine network name and address prefix
    std::string networkName = "Testnet";
    std::string addrPrefix = "tint1q...";
    if (m_config.chain_type == net::ChainType::SIGNET) {
        networkName = "Signet";
        addrPrefix = "sint1q...";
    }

    double amountDisplay = static_cast<double>(m_config.faucet_amount) / 10000.0;

    html << R"(
<div class="card card-centered" style="background: linear-gradient(135deg, var(--bg-secondary) 0%, var(--accent-purple-dark) 100%); margin-bottom: 30px;">
    <h1 style="font-size: 2.2em; margin-bottom: 10px;">
        <span style="background: linear-gradient(135deg, var(--accent-cyan), var(--accent-purple)); -webkit-background-clip: text; -webkit-text-fill-color: transparent;">INTcoin )" << networkName << R"( Faucet</span>
    </h1>
    <p style="color: var(--text-secondary); font-size: 1.1em;">Get free )" << networkName << R"( INT for testing</p>
</div>

<div class="card" style="max-width: 700px; margin: 0 auto 30px;">
    <h2 style="color: var(--accent-cyan); margin-bottom: 20px; text-align: center;">Request )" << networkName << R"( Coins</h2>

    <div id="faucet-form" style="margin-bottom: 20px;">
        <label style="display: block; color: var(--text-secondary); margin-bottom: 8px; font-size: 0.9em;">
            Your )" << networkName << R"( Address
        </label>
        <input type="text" id="faucet-address"
            placeholder=")" << addrPrefix << R"DELIM("
            style="width: 100%; padding: 12px 16px; background: var(--bg-primary); border: 1px solid var(--border-color);
                   border-radius: 8px; color: var(--text-primary); font-family: 'SF Mono', 'Fira Code', monospace;
                   font-size: 0.9em; outline: none; box-sizing: border-box;"
            onfocus="this.style.borderColor='var(--accent-cyan)'"
            onblur="this.style.borderColor='var(--border-color)'"
        >
        <button id="faucet-submit" onclick="requestCoins()"
            style="width: 100%; margin-top: 15px; padding: 14px; background: linear-gradient(135deg, var(--accent-cyan), var(--accent-purple));
                   border: none; border-radius: 8px; color: white; font-size: 1.1em; font-weight: bold;
                   cursor: pointer; transition: opacity 0.2s;"
            onmouseover="this.style.opacity='0.9'" onmouseout="this.style.opacity='1'"
        >
            Request Coins
        </button>
    </div>

    <div id="faucet-result" style="display: none; padding: 15px; border-radius: 8px; margin-bottom: 15px;"></div>

    <div style="display: flex; justify-content: space-around; padding: 15px 0; border-top: 1px solid var(--border-color);">
        <div style="text-align: center;">
            <div style="color: var(--accent-cyan); font-size: 1.4em; font-weight: bold;">)DELIM" << std::fixed << std::setprecision(4) << amountDisplay << R"( INT</div>
            <div style="color: var(--text-secondary); font-size: 0.85em;">Per request</div>
        </div>
        <div style="text-align: center;">
            <div style="color: var(--accent-cyan); font-size: 1.4em; font-weight: bold;">)" << m_config.faucet_cooldown_hours << R"(h</div>
            <div style="color: var(--text-secondary); font-size: 0.85em;">Cooldown</div>
        </div>
    </div>
</div>

<div class="card" style="max-width: 700px; margin: 0 auto;">
    <h3 style="color: var(--accent-cyan); margin-bottom: 15px;">Recent Transactions</h3>
    <div id="recent-txs">)";

    // Render recent faucet transactions
    {
        std::lock_guard<std::mutex> lock(m_faucetMutex);
        if (m_recentFaucetTxs.empty()) {
            html << R"(<p style="color: var(--text-secondary);">No faucet transactions yet.</p>)";
        } else {
            html << R"(<table style="width: 100%; border-collapse: collapse;">)";
            html << R"(<thead><tr style="border-bottom: 1px solid var(--border-color);">)";
            html << R"(<th style="text-align: left; padding: 8px; color: var(--text-secondary); font-size: 0.85em;">Transaction ID</th>)";
            html << R"(<th style="text-align: left; padding: 8px; color: var(--text-secondary); font-size: 0.85em;">Address</th>)";
            html << R"(<th style="text-align: right; padding: 8px; color: var(--text-secondary); font-size: 0.85em;">Amount</th>)";
            html << R"(</tr></thead><tbody>)";

            for (auto it = m_recentFaucetTxs.rbegin(); it != m_recentFaucetTxs.rend(); ++it) {
                html << R"(<tr style="border-bottom: 1px solid var(--border-color);">)";
                html << R"(<td style="padding: 8px;"><a href="/tx/)" << it->txid << R"(" class="mono" style="font-size: 0.8em;">)";
                html << it->txid.substr(0, 16) << R"(...</a></td>)";
                html << R"(<td style="padding: 8px;"><a href="/address/)" << it->address << R"(" class="mono" style="font-size: 0.8em;">)";
                html << it->address.substr(0, 16) << R"(...</a></td>)";
                html << R"(<td style="padding: 8px; text-align: right; color: var(--accent-cyan);">)" << FormatAmount(it->amount) << R"(</td>)";
                html << R"(</tr>)";
            }

            html << R"(</tbody></table>)";
        }
    }

    html << R"(
    </div>
</div>

<script>
async function requestCoins() {
    const address = document.getElementById('faucet-address').value.trim();
    const resultDiv = document.getElementById('faucet-result');
    const submitBtn = document.getElementById('faucet-submit');

    if (!address) {
        resultDiv.style.display = 'block';
        resultDiv.style.background = 'rgba(239, 68, 68, 0.15)';
        resultDiv.style.border = '1px solid var(--error)';
        resultDiv.innerHTML = '<span style="color: var(--error);">Please enter an address.</span>';
        return;
    }

    submitBtn.disabled = true;
    submitBtn.textContent = 'Requesting...';
    submitBtn.style.opacity = '0.6';

    try {
        const resp = await fetch('/api/faucet', {
            method: 'POST',
            headers: {'Content-Type': 'application/json'},
            body: JSON.stringify({address: address})
        });
        const data = await resp.json();

        resultDiv.style.display = 'block';
        if (data.success) {
            resultDiv.style.background = 'rgba(16, 185, 129, 0.15)';
            resultDiv.style.border = '1px solid var(--success)';
            resultDiv.innerHTML = '<span style="color: var(--success); font-weight: bold;">Coins sent!</span>' +
                '<br><span style="color: var(--text-secondary); font-size: 0.9em;">Amount: ' + data.amount.toFixed(4) + ' INT</span>' +
                '<br><span style="color: var(--text-secondary); font-size: 0.85em;">TX: <a href="/tx/' + data.txid + '" class="mono">' +
                data.txid.substring(0, 24) + '...</a></span>';
        } else {
            resultDiv.style.background = 'rgba(239, 68, 68, 0.15)';
            resultDiv.style.border = '1px solid var(--error)';
            resultDiv.innerHTML = '<span style="color: var(--error);">' + data.error + '</span>';
        }
    } catch (e) {
        resultDiv.style.display = 'block';
        resultDiv.style.background = 'rgba(239, 68, 68, 0.15)';
        resultDiv.style.border = '1px solid var(--error)';
        resultDiv.innerHTML = '<span style="color: var(--error);">Network error. Please try again.</span>';
    }

    submitBtn.disabled = false;
    submitBtn.textContent = 'Request Coins';
    submitBtn.style.opacity = '1';
}

document.getElementById('faucet-address').addEventListener('keypress', function(e) {
    if (e.key === 'Enter') requestCoins();
});
</script>
)";

    html << HTML_FOOTER;
    return html.str();
}

std::string Explorer::HandleFaucetRequest(const std::string& address, const std::string& clientIP) {
    if (!IsFaucetAvailable()) {
        return R"({"success": false, "error": "Faucet is not available."})";
    }

    // Validate address is not empty
    if (address.empty()) {
        return R"({"success": false, "error": "Please provide an address."})";
    }

    // Validate address prefix matches network
    bool validPrefix = false;
    if (m_config.chain_type == net::ChainType::TESTNET) {
        validPrefix = (address.substr(0, 5) == "tint1");
    } else if (m_config.chain_type == net::ChainType::SIGNET) {
        validPrefix = (address.substr(0, 5) == "sint1");
    }

    if (!validPrefix) {
        std::string expected = (m_config.chain_type == net::ChainType::TESTNET) ? "tint1" : "sint1";
        return R"({"success": false, "error": "Invalid address. Must start with ')" + expected + R"('."})";
    }

    // Validate address format
    if (!IsValidAddress(address)) {
        return R"({"success": false, "error": "Invalid address format."})";
    }

    // Check cooldowns
    {
        std::lock_guard<std::mutex> lock(m_faucetMutex);
        auto now = std::chrono::steady_clock::now();
        auto cooldownDuration = std::chrono::hours(m_config.faucet_cooldown_hours);

        // Check IP cooldown
        auto ipIt = m_faucetIPCooldowns.find(clientIP);
        if (ipIt != m_faucetIPCooldowns.end()) {
            auto elapsed = now - ipIt->second;
            if (elapsed < cooldownDuration) {
                auto remaining = std::chrono::duration_cast<std::chrono::minutes>(cooldownDuration - elapsed);
                int hours = static_cast<int>(remaining.count() / 60);
                int mins = static_cast<int>(remaining.count() % 60);
                std::ostringstream err;
                err << R"({"success": false, "error": "Rate limited. Try again in )";
                if (hours > 0) err << hours << "h ";
                err << mins << R"(m."})";
                return err.str();
            }
        }

        // Check address cooldown
        auto addrIt = m_faucetAddressCooldowns.find(address);
        if (addrIt != m_faucetAddressCooldowns.end()) {
            auto elapsed = now - addrIt->second;
            if (elapsed < cooldownDuration) {
                auto remaining = std::chrono::duration_cast<std::chrono::minutes>(cooldownDuration - elapsed);
                int hours = static_cast<int>(remaining.count() / 60);
                int mins = static_cast<int>(remaining.count() % 60);
                std::ostringstream err;
                err << R"({"success": false, "error": "This address was funded recently. Try again in )";
                if (hours > 0) err << hours << "h ";
                err << mins << R"(m."})";
                return err.str();
            }
        }
    }

    // Get current chain height for the send call
    int32_t currentHeight = 0;
    if (m_chainstate) {
        currentHeight = m_chainstate->ActiveHeight();
    }

    // Send coins via wallet
    wallet::SendResult result = m_walletManager->SendToAddress(
        address, m_config.faucet_amount, "faucet", false, currentHeight);

    if (!result.success) {
        std::string errorMsg = result.error;
        // Sanitize error message for JSON
        std::string sanitized;
        for (char c : errorMsg) {
            if (c == '"') sanitized += "\\\"";
            else if (c == '\\') sanitized += "\\\\";
            else if (c == '\n') sanitized += " ";
            else sanitized += c;
        }
        return R"({"success": false, "error": ")" + sanitized + R"("})";
    }

    // Record successful dispensation
    std::string txidStr = result.txid.ToString();
    {
        std::lock_guard<std::mutex> lock(m_faucetMutex);
        auto now = std::chrono::steady_clock::now();

        m_faucetIPCooldowns[clientIP] = now;
        m_faucetAddressCooldowns[address] = now;

        // Clean up expired cooldowns periodically (when we have more than 1000 entries)
        if (m_faucetIPCooldowns.size() > 1000) {
            auto cooldownDuration = std::chrono::hours(m_config.faucet_cooldown_hours);
            for (auto it = m_faucetIPCooldowns.begin(); it != m_faucetIPCooldowns.end(); ) {
                if (now - it->second > cooldownDuration) {
                    it = m_faucetIPCooldowns.erase(it);
                } else {
                    ++it;
                }
            }
        }
        if (m_faucetAddressCooldowns.size() > 1000) {
            auto cooldownDuration = std::chrono::hours(m_config.faucet_cooldown_hours);
            for (auto it = m_faucetAddressCooldowns.begin(); it != m_faucetAddressCooldowns.end(); ) {
                if (now - it->second > cooldownDuration) {
                    it = m_faucetAddressCooldowns.erase(it);
                } else {
                    ++it;
                }
            }
        }

        // Add to recent transactions (keep last 10)
        FaucetTransaction ftx;
        ftx.address = address;
        ftx.txid = txidStr;
        ftx.amount = m_config.faucet_amount;
        ftx.timestamp = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
        m_recentFaucetTxs.push_back(ftx);
        if (m_recentFaucetTxs.size() > 10) {
            m_recentFaucetTxs.erase(m_recentFaucetTxs.begin());
        }
    }

    double amountDisplay = static_cast<double>(m_config.faucet_amount) / 10000.0;
    std::ostringstream json;
    json << R"({"success": true, "txid": ")" << txidStr << R"(", "amount": )"
         << std::fixed << std::setprecision(4) << amountDisplay << "}";
    return json.str();
}

} // namespace explorer
