// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <rpc/httpserver.h>

#include <util/logging.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <sstream>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "Ws2_32.lib")
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace rpc {

// Platform-specific socket helpers
#ifdef _WIN32
static void CloseSocket(int sock) { closesocket(sock); }
static int GetLastSocketError() { return WSAGetLastError(); }
#else
static void CloseSocket(int sock) { close(sock); }
static int GetLastSocketError() { return errno; }
#endif

// Global HTTP server instance
static std::unique_ptr<HTTPServer> g_httpServer;

HTTPServer::HTTPServer() = default;

HTTPServer::HTTPServer(const HTTPServerConfig& config)
    : m_config{config}
{
}

HTTPServer::~HTTPServer()
{
    Stop();
}

void HTTPServer::SetHandler(HTTPRequestHandler handler)
{
    m_handler = std::move(handler);
}

bool HTTPServer::Start()
{
    if (m_running) {
        return true;
    }

#ifdef _WIN32
    // Initialize Winsock
    WSADATA wsaData;
    if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0) {
        logging::GetLogger().Error(logging::Category::RPC, "httpserver.cpp:Start",
            "WSAStartup failed");
        return false;
    }
#endif

    // Create socket
    m_serverSocket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (m_serverSocket < 0) {
        logging::GetLogger().Error(logging::Category::RPC, "httpserver.cpp:Start",
            "Failed to create socket: " + std::to_string(GetLastSocketError()));
        return false;
    }

    // Set socket options
    int opt = 1;
#ifdef _WIN32
    setsockopt(m_serverSocket, SOL_SOCKET, SO_REUSEADDR, (const char*)&opt, sizeof(opt));
#else
    setsockopt(m_serverSocket, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
#endif

    // Bind socket
    struct sockaddr_in serverAddr{};
    serverAddr.sin_family = AF_INET;
    serverAddr.sin_port = htons(m_config.port);

    if (m_config.bindAddress == "0.0.0.0") {
        serverAddr.sin_addr.s_addr = INADDR_ANY;
    } else {
        inet_pton(AF_INET, m_config.bindAddress.c_str(), &serverAddr.sin_addr);
    }

    if (bind(m_serverSocket, reinterpret_cast<struct sockaddr*>(&serverAddr),
             sizeof(serverAddr)) < 0) {
        logging::GetLogger().Error(logging::Category::RPC, "httpserver.cpp:Start",
            "Failed to bind socket to " + m_config.bindAddress + ":" +
            std::to_string(m_config.port) + ": " + std::to_string(GetLastSocketError()));
        CloseSocket(m_serverSocket);
        m_serverSocket = -1;
        return false;
    }

    // Listen
    if (listen(m_serverSocket, SOMAXCONN) < 0) {
        logging::GetLogger().Error(logging::Category::RPC, "httpserver.cpp:Start",
            "Failed to listen: " + std::to_string(GetLastSocketError()));
        CloseSocket(m_serverSocket);
        m_serverSocket = -1;
        return false;
    }

    m_running = true;

    // Start accept thread
    m_acceptThread = std::thread(&HTTPServer::AcceptLoop, this);

    logging::GetLogger().Info(logging::Category::RPC, "httpserver.cpp:Start",
        "HTTP RPC server listening on " + m_config.bindAddress + ":" +
        std::to_string(m_config.port));

    return true;
}

void HTTPServer::Stop()
{
    if (!m_running) {
        return;
    }

    m_running = false;

    // Close server socket to unblock accept()
    if (m_serverSocket >= 0) {
        CloseSocket(m_serverSocket);
        m_serverSocket = -1;
    }

    // Wait for accept thread
    if (m_acceptThread.joinable()) {
        m_acceptThread.join();
    }

    // Wait for worker threads
    for (auto& worker : m_workerThreads) {
        if (worker.joinable()) {
            worker.join();
        }
    }
    m_workerThreads.clear();

#ifdef _WIN32
    WSACleanup();
#endif

    logging::GetLogger().Info(logging::Category::RPC, "httpserver.cpp:Stop",
        "HTTP RPC server stopped");
}

bool HTTPServer::IsRunning() const
{
    return m_running;
}

void HTTPServer::AcceptLoop()
{
    while (m_running) {
        struct sockaddr_in clientAddr{};
        socklen_t clientLen = sizeof(clientAddr);

        int clientSocket = accept(m_serverSocket,
                                   reinterpret_cast<struct sockaddr*>(&clientAddr),
                                   &clientLen);

        if (clientSocket < 0) {
            if (m_running) {
                // Real error
                int err = GetLastSocketError();
#ifdef _WIN32
                if (err != WSAEINTR && err != WSAEWOULDBLOCK) {
#else
                if (err != EINTR && err != EAGAIN) {
#endif
                    logging::GetLogger().Warning(logging::Category::RPC, "httpserver.cpp:AcceptLoop",
                        "Accept failed: " + std::to_string(err));
                }
            }
            continue;
        }

        // Set socket timeout
#ifdef _WIN32
        DWORD timeout = static_cast<DWORD>(m_config.timeout * 1000);
        setsockopt(clientSocket, SOL_SOCKET, SO_RCVTIMEO, (const char*)&timeout, sizeof(timeout));
        setsockopt(clientSocket, SOL_SOCKET, SO_SNDTIMEO, (const char*)&timeout, sizeof(timeout));
#else
        struct timeval tv;
        tv.tv_sec = m_config.timeout;
        tv.tv_usec = 0;
        setsockopt(clientSocket, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        setsockopt(clientSocket, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
#endif

        // Handle connection in this thread (simple single-threaded for now)
        // For production, you'd want a thread pool
        HandleConnection(clientSocket);
    }
}

void HTTPServer::HandleConnection(int clientSocket)
{
    // Read request
    std::string requestData;
    char buffer[4096];
    size_t contentLength = 0;
    bool headersComplete = false;

    while (requestData.size() < m_config.maxRequestSize) {
        int bytesRead = recv(clientSocket, buffer, sizeof(buffer), 0);
        if (bytesRead <= 0) {
            break;
        }

        requestData.append(buffer, bytesRead);

        // Check if we've received all headers
        if (!headersComplete) {
            size_t headerEnd = requestData.find("\r\n\r\n");
            if (headerEnd != std::string::npos) {
                headersComplete = true;

                // Find Content-Length
                std::string headers = requestData.substr(0, headerEnd);
                size_t clPos = headers.find("Content-Length:");
                if (clPos == std::string::npos) {
                    clPos = headers.find("content-length:");
                }
                if (clPos != std::string::npos) {
                    size_t clStart = clPos + 15;  // strlen("Content-Length:")
                    // Bounds check for clStart
                    if (clStart <= headers.size()) {
                        size_t clEnd = headers.find("\r\n", clStart);
                        // Safe subtraction: clEnd found at position >= clStart (find starts at clStart)
                        if (clEnd != std::string::npos && clEnd >= clStart) {
                            // NOLINTNEXTLINE(cppcoreguidelines-avoid-magic-numbers): clEnd >= clStart verified above
                            size_t clLen = clEnd - clStart;  // lgtm[cpp/integer-overflow]
                            std::string clStr = headers.substr(clStart, clLen);
                            // Trim whitespace
                            while (!clStr.empty() && clStr[0] == ' ') clStr.erase(0, 1);
                            try {
                                contentLength = std::stoul(clStr);
                                // Validate against max request size to prevent overflow
                                if (contentLength > m_config.maxRequestSize) {
                                    contentLength = m_config.maxRequestSize;
                                }
                            } catch (...) {
                                contentLength = 0;
                            }
                        }
                    }
                }

                // Check if we have enough body data
                size_t bodyStart = headerEnd + 4;
                // Safe comparison: contentLength <= requestData.size() verified before subtraction
                // lgtm[cpp/integer-overflow]
                if (contentLength <= requestData.size() &&
                    requestData.size() - contentLength >= bodyStart) {
                    break;  // We have the complete request
                }
            }
        } else {
            // Check if we have enough body data
            size_t headerEnd = requestData.find("\r\n\r\n");
            if (headerEnd != std::string::npos) {
                size_t bodyStart = headerEnd + 4;
                // Safe comparison: contentLength <= requestData.size() verified before subtraction
                // lgtm[cpp/integer-overflow]
                if (contentLength <= requestData.size() &&
                    requestData.size() - contentLength >= bodyStart) {
                    break;
                }
            }
        }
    }

    // Parse request
    std::string method, path, body, authHeader;
    ParseHTTPRequest(requestData, method, path, body, authHeader);

    // Generate response
    std::string responseBody;

    if (method != "POST" && method != "OPTIONS") {
        responseBody = BuildHTTPResponse(405, "Method Not Allowed", "");
    } else if (method == "OPTIONS") {
        // CORS preflight
        responseBody = BuildHTTPResponse(200, "OK", "");
    } else if (m_handler) {
        try {
            std::string result = m_handler(method, path, body, authHeader);
            responseBody = BuildHTTPResponse(200, "OK", result);
        } catch (const std::exception& e) {
            responseBody = BuildHTTPResponse(500, "Internal Server Error", e.what());
        }
    } else {
        responseBody = BuildHTTPResponse(503, "Service Unavailable", "No handler configured");
    }

    // Send response
    send(clientSocket, responseBody.c_str(), responseBody.size(), 0);

    // Close connection
    CloseSocket(clientSocket);
}

std::string HTTPServer::ParseHTTPRequest(const std::string& request,
                                          std::string& method,
                                          std::string& path,
                                          std::string& body,
                                          std::string& authHeader)
{
    // Parse request line
    size_t lineEnd = request.find("\r\n");
    if (lineEnd == std::string::npos) {
        return "Invalid request";
    }

    std::string requestLine = request.substr(0, lineEnd);
    std::istringstream iss(requestLine);
    std::string version;
    iss >> method >> path >> version;

    // Parse headers
    size_t headerStart = lineEnd + 2;
    size_t headerEnd = request.find("\r\n\r\n", headerStart);
    if (headerEnd == std::string::npos) {
        return "Headers incomplete";
    }

    // Safe subtraction: headerEnd >= headerStart verified below
    if (headerEnd < headerStart) {
        return "Invalid header structure";
    }
    // lgtm[cpp/integer-overflow]: headerEnd >= headerStart verified above
    std::string headers = request.substr(headerStart, headerEnd - headerStart);

    // Find Authorization header
    size_t authPos = headers.find("Authorization:");
    if (authPos == std::string::npos) {
        authPos = headers.find("authorization:");
    }
    if (authPos != std::string::npos) {
        size_t authStart = authPos + 14;  // strlen("Authorization:")
        // Bounds check for authStart
        if (authStart <= headers.size()) {
            size_t authEnd = headers.find("\r\n", authStart);
            // Safe subtraction: authEnd found at position >= authStart (find starts at authStart)
            if (authEnd != std::string::npos && authEnd >= authStart) {
                // lgtm[cpp/integer-overflow]: authEnd >= authStart verified above
                size_t authLen = authEnd - authStart;
                authHeader = headers.substr(authStart, authLen);
                // Trim leading whitespace
                while (!authHeader.empty() && authHeader[0] == ' ') {
                    authHeader.erase(0, 1);
                }
            }
        }
    }

    // Extract body
    body = request.substr(headerEnd + 4);

    return "";  // Success
}

std::string HTTPServer::BuildHTTPResponse(int statusCode,
                                           const std::string& statusText,
                                           const std::string& body)
{
    std::ostringstream response;
    response << "HTTP/1.1 " << statusCode << " " << statusText << "\r\n";
    response << "Content-Type: application/json\r\n";
    response << "Content-Length: " << body.size() << "\r\n";
    response << "Connection: close\r\n";
    response << "Access-Control-Allow-Origin: *\r\n";
    response << "Access-Control-Allow-Methods: POST, OPTIONS\r\n";
    response << "Access-Control-Allow-Headers: Content-Type, Authorization\r\n";
    response << "\r\n";
    response << body;
    return response.str();
}

// ============================================================================
// Global functions
// ============================================================================

bool StartHTTPRPCServer(const HTTPServerConfig& config, HTTPRequestHandler handler)
{
    if (g_httpServer && g_httpServer->IsRunning()) {
        return true;
    }

    g_httpServer = std::make_unique<HTTPServer>(config);
    g_httpServer->SetHandler(std::move(handler));

    return g_httpServer->Start();
}

void StopHTTPRPCServer()
{
    if (g_httpServer) {
        g_httpServer->Stop();
        g_httpServer.reset();
    }
}

bool IsHTTPRPCRunning()
{
    return g_httpServer && g_httpServer->IsRunning();
}

} // namespace rpc
