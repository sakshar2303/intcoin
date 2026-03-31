// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <rpc/request.h>

#include <cstdlib>
#include <cstring>
#include <iostream>
#include <sstream>
#include <string>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "ws2_32.lib")
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace {

// Configuration
struct CLIConfig {
    std::string rpcHost{"127.0.0.1"};
    uint16_t rpcPort{2211};
    std::string rpcUser;
    std::string rpcPassword;
    bool testnet{false};
    bool regtest{false};
    bool signet{false};
};

// Base64 encoding for HTTP auth
std::string Base64Encode(const std::string& input) {
    static const char* chars = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string result;
    int val = 0;
    int valb = -6;

    for (unsigned char c : input) {
        val = (val << 8) + c;
        valb += 8;
        while (valb >= 0) {
            result.push_back(chars[(val >> valb) & 0x3F]);
            valb -= 6;
        }
    }

    if (valb > -6) {
        result.push_back(chars[((val << 8) >> (valb + 8)) & 0x3F]);
    }

    while (result.size() % 4) {
        result.push_back('=');
    }

    return result;
}

// Simple HTTP client for RPC
class HTTPClient {
public:
    HTTPClient(const std::string& host, uint16_t port)
        : m_host{host}, m_port{port}, m_socket{-1} {}

    ~HTTPClient() {
        disconnect();
    }

    bool connect() {
        struct addrinfo hints{}, *result;
        hints.ai_family = AF_UNSPEC;
        hints.ai_socktype = SOCK_STREAM;

        std::string portStr = std::to_string(m_port);
        if (getaddrinfo(m_host.c_str(), portStr.c_str(), &hints, &result) != 0) {
            return false;
        }

        m_socket = socket(result->ai_family, result->ai_socktype, result->ai_protocol);
        if (m_socket < 0) {
            freeaddrinfo(result);
            return false;
        }

        if (::connect(m_socket, result->ai_addr, result->ai_addrlen) < 0) {
            freeaddrinfo(result);
            disconnect();
            return false;
        }

        freeaddrinfo(result);
        return true;
    }

    void disconnect() {
        if (m_socket >= 0) {
#ifdef _WIN32
            closesocket(m_socket);
#else
            close(m_socket);
#endif
            m_socket = -1;
        }
    }

    std::string post(const std::string& path, const std::string& body,
                     const std::string& authUser = "", const std::string& authPass = "") {
        std::ostringstream request;
        request << "POST " << path << " HTTP/1.1\r\n";
        request << "Host: " << m_host << ":" << m_port << "\r\n";
        request << "Content-Type: application/json\r\n";
        request << "Content-Length: " << body.size() << "\r\n";

        if (!authUser.empty()) {
            std::string auth = authUser + ":" + authPass;
            request << "Authorization: Basic " << Base64Encode(auth) << "\r\n";
        }

        request << "Connection: close\r\n";
        request << "\r\n";
        request << body;

        std::string reqStr = request.str();

        // Send request
        ssize_t sent = send(m_socket, reqStr.c_str(), reqStr.size(), 0);
        if (sent != static_cast<ssize_t>(reqStr.size())) {
            return "";
        }

        // Receive response
        std::string response;
        char buffer[4096];
        ssize_t received;

        while ((received = recv(m_socket, buffer, sizeof(buffer) - 1, 0)) > 0) {
            buffer[received] = '\0';
            response += buffer;
        }

        return response;
    }

private:
    std::string m_host;
    uint16_t m_port;
    int m_socket;
};

// Extract HTTP body from response
std::string extractBody(const std::string& response) {
    size_t pos = response.find("\r\n\r\n");
    if (pos == std::string::npos) {
        pos = response.find("\n\n");
        if (pos == std::string::npos) {
            return response;
        }
        return response.substr(pos + 2);
    }
    return response.substr(pos + 4);
}

// Extract HTTP status code
int extractStatusCode(const std::string& response) {
    size_t pos = response.find(' ');
    if (pos == std::string::npos) return 0;

    size_t end = response.find(' ', pos + 1);
    if (end == std::string::npos) return 0;

    // Safe subtraction: end > pos guaranteed since find starts at pos + 1
    // Need end > pos + 1 to have at least one digit
    if (end <= pos + 1) return 0;

    try {
        size_t start = pos + 1;
        size_t len = end - start;  // Safe: end > pos + 1 = start
        return std::stoi(response.substr(start, len));
    } catch (...) {
        return 0;
    }
}

void PrintUsage(const char* progname) {
    std::cout << "INTcoin CLI version 1.0.0\n\n";
    std::cout << "Usage: " << progname << " [options] <command> [params]\n\n";
    std::cout << "Options:\n";
    std::cout << "  -rpcconnect=<ip>    Connect to RPC at <ip> (default: 127.0.0.1)\n";
    std::cout << "  -rpcport=<port>     Connect to RPC port (default: 2211, testnet: 12211)\n";
    std::cout << "  -rpcuser=<user>     RPC username\n";
    std::cout << "  -rpcpassword=<pass> RPC password\n";
    std::cout << "  -testnet            Use testnet\n";
    std::cout << "  -regtest            Use regtest\n";
    std::cout << "  -signet             Use signet\n";
    std::cout << "  -help               Print this help\n";
    std::cout << "\nCommands:\n";
    std::cout << "  getblockchaininfo   Get blockchain info\n";
    std::cout << "  getblockcount       Get current block height\n";
    std::cout << "  getbestblockhash    Get best block hash\n";
    std::cout << "  getblock <hash>     Get block by hash\n";
    std::cout << "  getblockhash <n>    Get block hash at height\n";
    std::cout << "  getnetworkinfo      Get network info\n";
    std::cout << "  getpeerinfo         Get connected peers info\n";
    std::cout << "  getmempoolinfo      Get mempool info\n";
    std::cout << "  getrawmempool       Get mempool transaction IDs\n";
    std::cout << "  getrawtransaction   Get raw transaction\n";
    std::cout << "  sendrawtransaction  Submit raw transaction\n";
    std::cout << "  stop                Stop the server\n";
    std::cout << "  help [command]      Get help for commands\n";
}

void PrintVersion() {
    std::cout << "INTcoin CLI version 1.0.0\n";
    std::cout << "Copyright (c) 2024-2026 The INTcoin Core developers\n";
}

bool ParseArg(const std::string& arg, const std::string& prefix, std::string& value) {
    if (arg.find(prefix + "=") == 0) {
        value = arg.substr(prefix.length() + 1);
        return true;
    }
    return false;
}

// Build JSON-RPC request
std::string buildRequest(const std::string& method, const std::vector<std::string>& params) {
    rpc::JSONObject request;
    request.push_back({"jsonrpc", rpc::JSONValue("1.0")});
    request.push_back({"id", rpc::JSONValue("intcoin-cli")});
    request.push_back({"method", rpc::JSONValue(method)});

    rpc::JSONArray paramsArray;
    for (const auto& param : params) {
        // Try to parse as JSON first
        auto parsed = rpc::JSONValue::parse(param);
        if (parsed.has_value()) {
            paramsArray.push_back(std::move(*parsed));
        } else {
            // Try as number only if entire string is numeric
            try {
                if (param.find('.') != std::string::npos) {
                    size_t pos = 0;
                    double d = std::stod(param, &pos);
                    if (pos == param.size()) {
                        paramsArray.push_back(rpc::JSONValue(d));
                    } else {
                        paramsArray.push_back(rpc::JSONValue(param));
                    }
                } else {
                    size_t pos = 0;
                    int64_t n = std::stoll(param, &pos);
                    if (pos == param.size()) {
                        paramsArray.push_back(rpc::JSONValue(n));
                    } else {
                        paramsArray.push_back(rpc::JSONValue(param));
                    }
                }
            } catch (...) {
                // Use as string
                paramsArray.push_back(rpc::JSONValue(param));
            }
        }
    }

    request.push_back({"params", rpc::JSONValue(std::move(paramsArray))});

    return rpc::JSONValue(std::move(request)).write();
}

} // namespace

int main(int argc, char* argv[]) {
#ifdef _WIN32
    WSADATA wsaData;
    WSAStartup(MAKEWORD(2, 2), &wsaData);
#endif

    CLIConfig config;
    std::string method;
    std::vector<std::string> params;
    std::string value;

    // Parse command line arguments
    bool parsingOptions = true;
    for (int i = 1; i < argc; i++) {
        std::string arg = argv[i];

        if (parsingOptions && arg[0] == '-') {
            if (arg == "-help" || arg == "--help" || arg == "-h") {
                PrintUsage(argv[0]);
                return EXIT_SUCCESS;
            }

            if (arg == "-version" || arg == "--version" || arg == "-v") {
                PrintVersion();
                return EXIT_SUCCESS;
            }

            if (arg == "-testnet") {
                config.testnet = true;
                config.rpcPort = 12211;
                continue;
            }

            if (arg == "-regtest") {
                config.regtest = true;
                config.rpcPort = 22211;
                continue;
            }

            if (arg == "-signet") {
                config.signet = true;
                config.rpcPort = 32211;
                continue;
            }

            if (ParseArg(arg, "-rpcconnect", value)) {
                config.rpcHost = value;
                continue;
            }

            if (ParseArg(arg, "-rpcport", value)) {
                config.rpcPort = static_cast<uint16_t>(std::stoi(value));
                continue;
            }

            if (ParseArg(arg, "-rpcuser", value)) {
                config.rpcUser = value;
                continue;
            }

            if (ParseArg(arg, "-rpcpassword", value)) {
                config.rpcPassword = value;
                continue;
            }

            std::cerr << "Unknown option: " << arg << std::endl;
            return EXIT_FAILURE;
        } else {
            parsingOptions = false;
            if (method.empty()) {
                method = arg;
            } else {
                params.push_back(arg);
            }
        }
    }

    if (method.empty()) {
        PrintUsage(argv[0]);
        return EXIT_FAILURE;
    }

    // Build JSON-RPC request
    std::string requestBody = buildRequest(method, params);

    // Connect and send request
    HTTPClient client(config.rpcHost, config.rpcPort);

    if (!client.connect()) {
        std::cerr << "error: Could not connect to server " << config.rpcHost
                  << ":" << config.rpcPort << std::endl;
        std::cerr << "Make sure intcoind is running and accepting RPC connections." << std::endl;
        return EXIT_FAILURE;
    }

    std::string response = client.post("/", requestBody, config.rpcUser, config.rpcPassword);

    if (response.empty()) {
        std::cerr << "error: No response from server" << std::endl;
        return EXIT_FAILURE;
    }

    // Check HTTP status
    int status = extractStatusCode(response);
    if (status == 401) {
        std::cerr << "error: Authorization failed (check -rpcuser/-rpcpassword)" << std::endl;
        return EXIT_FAILURE;
    }

    // Parse response body
    std::string body = extractBody(response);
    auto jsonResponse = rpc::JSONValue::parse(body);

    if (!jsonResponse.has_value()) {
        std::cerr << "error: Failed to parse response" << std::endl;
        std::cerr << body << std::endl;
        return EXIT_FAILURE;
    }

    // Check for error
    if (jsonResponse->hasKey("error") && !jsonResponse->operator[]("error").isNull()) {
        const auto& error = jsonResponse->operator[]("error");
        int code = 0;
        std::string message;

        if (error.hasKey("code")) {
            code = static_cast<int>(error["code"].getInt());
        }
        if (error.hasKey("message")) {
            message = error["message"].getString();
        }

        std::cerr << "error code: " << code << std::endl;
        std::cerr << "error message:" << std::endl;
        std::cerr << message << std::endl;
        return EXIT_FAILURE;
    }

    // Print result
    if (jsonResponse->hasKey("result")) {
        const auto& result = jsonResponse->operator[]("result");
        if (result.isString()) {
            std::cout << result.getString() << std::endl;
        } else if (result.isNull()) {
            // Silent for null results
        } else {
            std::cout << result.write(true) << std::endl;
        }
    }

#ifdef _WIN32
    WSACleanup();
#endif

    return EXIT_SUCCESS;
}
