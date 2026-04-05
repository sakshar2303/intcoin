// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://www.opensource.org/licenses/mit-license.php.

#include <metrics/metrics.h>
#include <node/node.h>
#include <pow/difficulty.h>
#include <version.h>
#include <util/logging.h>

#include <chrono>
#include <cstring>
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

namespace metrics {

namespace {

void CloseSocket(int sock) {
#ifdef _WIN32
    closesocket(sock);
#else
    close(sock);
#endif
}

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

MetricsServer::~MetricsServer() {
    Stop();
}

bool MetricsServer::Start(const MetricsConfig& config, node::Node& node) {
    if (m_running) {
        return false;
    }

    m_config = config;
    m_node = &node;

#ifdef _WIN32
    WSADATA wsaData;
    if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0) {
        LOG_ERROR(logging::Category::NET, "Metrics: WSAStartup failed");
        return false;
    }
#endif

    // Create listening socket
    m_listenSocket = socket(AF_INET, SOCK_STREAM, 0);
    if (m_listenSocket < 0) {
        LOG_ERROR(logging::Category::NET, "Metrics: Failed to create socket");
        return false;
    }

    int opt = 1;
    setsockopt(m_listenSocket, SOL_SOCKET, SO_REUSEADDR,
               reinterpret_cast<const char*>(&opt), sizeof(opt));

    struct sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(m_config.port);

    if (m_config.bind_address == "0.0.0.0") {
        addr.sin_addr.s_addr = INADDR_ANY;
    } else {
        inet_pton(AF_INET, m_config.bind_address.c_str(), &addr.sin_addr);
    }

    if (bind(m_listenSocket, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) < 0) {
        LOG_ERROR(logging::Category::NET, "Metrics: Failed to bind to " +
                  m_config.bind_address + ":" + std::to_string(m_config.port));
        CloseSocket(m_listenSocket);
        m_listenSocket = -1;
        return false;
    }

    if (listen(m_listenSocket, 5) < 0) {
        LOG_ERROR(logging::Category::NET, "Metrics: Failed to listen");
        CloseSocket(m_listenSocket);
        m_listenSocket = -1;
        return false;
    }

    m_running = true;
    m_thread = std::thread(&MetricsServer::ServerLoop, this);

    return true;
}

void MetricsServer::Stop() {
    if (!m_running) {
        return;
    }

    m_running = false;

    if (m_listenSocket >= 0) {
        ShutdownAndCloseSocket(m_listenSocket);
        m_listenSocket = -1;
    }

    if (m_thread.joinable()) {
        m_thread.join();
    }

#ifdef _WIN32
    WSACleanup();
#endif
}

void MetricsServer::ServerLoop() {
    while (m_running) {
        // Set timeout on accept so we can check m_running periodically
        struct timeval tv;
        tv.tv_sec = 1;
        tv.tv_usec = 0;
        setsockopt(m_listenSocket, SOL_SOCKET, SO_RCVTIMEO,
                   reinterpret_cast<const char*>(&tv), sizeof(tv));

        struct sockaddr_in clientAddr{};
        socklen_t clientLen = sizeof(clientAddr);

        int clientSocket = accept(m_listenSocket,
                                   reinterpret_cast<struct sockaddr*>(&clientAddr),
                                   &clientLen);
        if (clientSocket < 0) {
            continue;
        }

        if (!m_running) {
            ShutdownAndCloseSocket(clientSocket);
            break;
        }

        HandleConnection(clientSocket);
    }
}

void MetricsServer::HandleConnection(int clientSocket) {
    // Set a short timeout to prevent slow-client DoS
    struct timeval tv;
    tv.tv_sec = 2;
    tv.tv_usec = 0;
    setsockopt(clientSocket, SOL_SOCKET, SO_RCVTIMEO,
               reinterpret_cast<const char*>(&tv), sizeof(tv));
    setsockopt(clientSocket, SOL_SOCKET, SO_SNDTIMEO,
               reinterpret_cast<const char*>(&tv), sizeof(tv));

    // Read the HTTP request (we only need the first line)
    char buffer[4096];
    int bytes = recv(clientSocket, buffer, sizeof(buffer) - 1, 0);
    if (bytes <= 0) {
        ShutdownAndCloseSocket(clientSocket);
        return;
    }
    buffer[bytes] = '\0';

    // Parse request line
    std::string request(buffer, bytes);
    bool isMetricsRequest = (request.find("GET /metrics") == 0 ||
                             request.find("GET /metrics ") != std::string::npos ||
                             request.find("GET /metrics HTTP") != std::string::npos);

    std::string responseBody;
    std::string statusLine;
    std::string contentType;

    if (isMetricsRequest) {
        responseBody = GenerateMetrics();
        statusLine = "HTTP/1.1 200 OK\r\n";
        contentType = "text/plain; version=0.0.4; charset=utf-8";
    } else if (request.find("GET / ") != std::string::npos ||
               request.find("GET / HTTP") != std::string::npos) {
        // Root path - redirect to /metrics
        std::string redirect = "HTTP/1.1 301 Moved Permanently\r\n"
                               "Location: /metrics\r\n"
                               "Content-Length: 0\r\n"
                               "Connection: close\r\n\r\n";
        send(clientSocket, redirect.c_str(), redirect.size(), 0);
        ShutdownAndCloseSocket(clientSocket);
        return;
    } else {
        responseBody = "Not Found\n";
        statusLine = "HTTP/1.1 404 Not Found\r\n";
        contentType = "text/plain";
    }

    std::string response = statusLine +
                           "Content-Type: " + contentType + "\r\n" +
                           "Content-Length: " + std::to_string(responseBody.size()) + "\r\n" +
                           "Connection: close\r\n" +
                           "\r\n" +
                           responseBody;

    send(clientSocket, response.c_str(), response.size(), 0);
    ShutdownAndCloseSocket(clientSocket);
}

std::string MetricsServer::GenerateMetrics() {
    std::ostringstream out;

    // Gather stats from the node
    auto stats = m_node->GetStats();

    // =========================================================================
    // Blockchain metrics
    // =========================================================================

    out << "# HELP intcoin_blocks Current block height\n"
        << "# TYPE intcoin_blocks gauge\n"
        << "intcoin_blocks " << stats.chainHeight << "\n\n";

    // Difficulty
    double difficulty = 0.0;
    const auto& chainState = m_node->GetChainState();
    const auto* tip = chainState.ActiveTip();
    if (tip) {
        difficulty = mining::GetDifficulty(tip->nBits);
    }

    out << "# HELP intcoin_difficulty Current mining difficulty\n"
        << "# TYPE intcoin_difficulty gauge\n"
        << "intcoin_difficulty " << std::fixed << difficulty << "\n\n";

    // Chain work (convert from CAmount to double for Prometheus)
    double chainWork = 0.0;
    if (tip) {
        chainWork = static_cast<double>(tip->nChainWork);
    }

    out << "# HELP intcoin_chainwork Total chain work\n"
        << "# TYPE intcoin_chainwork gauge\n"
        << "intcoin_chainwork " << std::fixed << chainWork << "\n\n";

    // Verification progress (sync progress)
    out << "# HELP intcoin_verification_progress Blockchain sync progress (0.0 to 1.0)\n"
        << "# TYPE intcoin_verification_progress gauge\n"
        << "intcoin_verification_progress " << stats.syncProgress << "\n\n";

    // Size on disk
    uint64_t sizeOnDisk = 0;
    if (tip) {
        // Approximate from block count and average block size
        // Use chain height * estimated average block size as a rough metric
        sizeOnDisk = static_cast<uint64_t>(stats.chainHeight) * 1000;  // rough estimate
    }

    out << "# HELP intcoin_size_on_disk Estimated blockchain size in bytes\n"
        << "# TYPE intcoin_size_on_disk gauge\n"
        << "intcoin_size_on_disk " << sizeOnDisk << "\n\n";

    // =========================================================================
    // Mempool metrics
    // =========================================================================

    out << "# HELP intcoin_mempool_size Number of transactions in mempool\n"
        << "# TYPE intcoin_mempool_size gauge\n"
        << "intcoin_mempool_size " << stats.mempoolSize << "\n\n";

    out << "# HELP intcoin_mempool_bytes Total mempool size in bytes\n"
        << "# TYPE intcoin_mempool_bytes gauge\n"
        << "intcoin_mempool_bytes " << stats.mempoolBytes << "\n\n";

    // =========================================================================
    // Network metrics
    // =========================================================================

    out << "# HELP intcoin_connections Total peer connections\n"
        << "# TYPE intcoin_connections gauge\n"
        << "intcoin_connections " << stats.connectionCount << "\n\n";

    out << "# HELP intcoin_connections_in Inbound peer connections\n"
        << "# TYPE intcoin_connections_in gauge\n"
        << "intcoin_connections_in " << stats.inboundCount << "\n\n";

    out << "# HELP intcoin_connections_out Outbound peer connections\n"
        << "# TYPE intcoin_connections_out gauge\n"
        << "intcoin_connections_out " << stats.outboundCount << "\n\n";

    // =========================================================================
    // Mining metrics
    // =========================================================================

    // Estimate network hashrate from difficulty
    // hashrate = difficulty * 2^32 / block_time
    // INTcoin target block time is from consensus params
    double hashrate = 0.0;
    if (difficulty > 0) {
        const auto& consensusParams = m_node->GetConsensusParams();
        double blockTime = static_cast<double>(consensusParams.nPowTargetSpacing);
        if (blockTime > 0) {
            hashrate = difficulty * 4294967296.0 / blockTime;
        }
    }

    out << "# HELP intcoin_hashrate Estimated network hashrate (H/s)\n"
        << "# TYPE intcoin_hashrate gauge\n"
        << "intcoin_hashrate " << std::fixed << hashrate << "\n\n";

    // =========================================================================
    // Wallet metrics (if loaded)
    // =========================================================================

    if (m_node->HasWallet()) {
        auto* walletMgr = m_node->GetWalletManager();
        if (walletMgr) {
            int height = stats.chainHeight >= 0 ? stats.chainHeight : 0;
            auto balance = walletMgr->GetBalance(height);

            out << "# HELP intcoin_wallet_balance Wallet balance in base units\n"
                << "# TYPE intcoin_wallet_balance gauge\n"
                << "intcoin_wallet_balance " << balance.confirmed << "\n\n";
        }
    }

    // =========================================================================
    // System metrics
    // =========================================================================

    // Uptime - compute from process start
    static auto startTime = std::chrono::steady_clock::now();
    auto now = std::chrono::steady_clock::now();
    auto uptimeSeconds = std::chrono::duration_cast<std::chrono::seconds>(now - startTime).count();

    out << "# HELP intcoin_uptime_seconds Node uptime in seconds\n"
        << "# TYPE intcoin_uptime_seconds gauge\n"
        << "intcoin_uptime_seconds " << uptimeSeconds << "\n\n";

    // Version info (with labels)
    out << "# HELP intcoin_version_info Version information\n"
        << "# TYPE intcoin_version_info gauge\n"
        << "intcoin_version_info{version=\"" << version::GetVersionString()
        << "\",network=\"" << (m_node->GetConfig().network == net::ChainType::MAINNET ? "mainnet" :
                               m_node->GetConfig().network == net::ChainType::TESTNET ? "testnet" :
                               m_node->GetConfig().network == net::ChainType::SIGNET ? "signet" : "regtest")
        << "\"} 1\n";

    return out.str();
}

} // namespace metrics
