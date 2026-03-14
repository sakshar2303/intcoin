// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <explorer/explorer.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <fstream>
#include <iomanip>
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

            if (bytes > 0) {
                buffer[bytes] = '\0';

                // Simple response
                std::string response = RenderHomePage();

                std::ostringstream http;
                http << "HTTP/1.1 200 OK\r\n";
                http << "Content-Type: text/html; charset=utf-8\r\n";
                http << "Content-Length: " << response.size() << "\r\n";
                http << "Connection: close\r\n";
                http << "\r\n";
                http << response;

                std::string full_response = http.str();
                send(client_socket, full_response.c_str(), full_response.size(), 0);
            }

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

// Stub implementations for API
std::string Explorer::HandleApiRequest(const std::string& /*method*/,
                                         const std::string& /*path*/,
                                         const std::string& /*body*/) {
    return R"({"status": "initializing"})";
}

NetworkStats Explorer::GetNetworkStats() const {
    return NetworkStats{};
}

bool Explorer::IsValidAddress(const std::string& address) const {
    if (address.empty()) return false;
    if (address.substr(0, 4) == "int1" && address.length() > 10) {
        return true;
    }
    return false;
}

void Explorer::NotifyNewBlock(const CBlock& /*block*/) {
    // TODO: Implement
}

void Explorer::NotifyNewTransaction(const CTransaction& /*tx*/) {
    // TODO: Implement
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
