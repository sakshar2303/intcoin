// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <crypto/crypto.h>
#include <mining/coinbase.h>
#include <mining/p2p_client.h>
#include <pow/pow.h>
#include <primitives/address.h>
#include <primitives/block.h>
#include <rpc/request.h>
#include <script/script.h>
#include <util/serialize.h>
#include <version.h>

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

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

// Global shutdown flag
std::atomic<bool> g_shutdown{false};

void SignalHandler(int) {
    std::cout << "\nShutdown requested..." << std::endl;
    g_shutdown = true;
}

// Configuration
struct MinerConfig {
    // RPC mode settings
    std::string rpcHost{"127.0.0.1"};
    uint16_t rpcPort{2211};
    std::string rpcUser;
    std::string rpcPassword;

    // P2P mode settings
    std::string p2pHost;
    uint16_t p2pPort{2210};
    bool p2pMode{false};
    // Note: V2 (post-quantum encrypted) transport is always used

    // Common settings
    std::string minerAddress;
    int threads{1};
    bool testnet{false};
    bool regtest{false};
    bool benchmark{false};
};

// Mining statistics
struct MiningStats {
    std::atomic<uint64_t> hashesComputed{0};
    std::atomic<uint64_t> blocksFound{0};
    std::chrono::steady_clock::time_point startTime;

    double getHashRate() const {
        auto now = std::chrono::steady_clock::now();
        auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(now - startTime).count();
        return elapsed > 0 ? static_cast<double>(hashesComputed.load()) / elapsed : 0;
    }
};

// Base64 encoding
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

// Simple HTTP client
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
        ssize_t sent = send(m_socket, reqStr.c_str(), reqStr.size(), 0);
        if (sent != static_cast<ssize_t>(reqStr.size())) {
            return "";
        }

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

// RPC client wrapper
class RPCClient {
public:
    RPCClient(const MinerConfig& config)
        : m_config{config} {}

    std::optional<rpc::JSONValue> call(const std::string& method,
                                       const rpc::JSONArray& params = {}) {
        HTTPClient client(m_config.rpcHost, m_config.rpcPort);

        if (!client.connect()) {
            return std::nullopt;
        }

        rpc::JSONObject request;
        request.push_back({"jsonrpc", rpc::JSONValue("1.0")});
        request.push_back({"id", rpc::JSONValue("intcoin-miner")});
        request.push_back({"method", rpc::JSONValue(method)});
        request.push_back({"params", rpc::JSONValue(params)});

        std::string body = rpc::JSONValue(std::move(request)).write();
        std::string response = client.post("/", body, m_config.rpcUser, m_config.rpcPassword);

        if (response.empty()) {
            return std::nullopt;
        }

        std::string jsonBody = extractBody(response);
        auto parsed = rpc::JSONValue::parse(jsonBody);

        if (!parsed.has_value()) {
            return std::nullopt;
        }

        if (parsed->hasKey("error") && !parsed->operator[]("error").isNull()) {
            return std::nullopt;
        }

        if (parsed->hasKey("result")) {
            return parsed->operator[]("result");
        }

        return std::nullopt;
    }

private:
    const MinerConfig& m_config;
};

// Hex string utilities
std::string toHex(const std::vector<uint8_t>& data) {
    static const char* hex = "0123456789abcdef";
    std::string result;
    result.reserve(data.size() * 2);
    for (uint8_t byte : data) {
        result.push_back(hex[byte >> 4]);
        result.push_back(hex[byte & 0x0f]);
    }
    return result;
}

std::vector<uint8_t> fromHex(const std::string& hex) {
    std::vector<uint8_t> result;
    result.reserve(hex.size() / 2);
    for (size_t i = 0; i + 1 < hex.size(); i += 2) {
        int high = hex[i] >= 'a' ? (hex[i] - 'a' + 10) :
                   hex[i] >= 'A' ? (hex[i] - 'A' + 10) : (hex[i] - '0');
        int low = hex[i+1] >= 'a' ? (hex[i+1] - 'a' + 10) :
                  hex[i+1] >= 'A' ? (hex[i+1] - 'A' + 10) : (hex[i+1] - '0');
        result.push_back(static_cast<uint8_t>((high << 4) | low));
    }
    return result;
}

// Mining thread function
void MiningThread(int threadId, MinerConfig& config, MiningStats& stats) {
    RPCClient rpc(config);

    std::cout << "Mining thread " << threadId << " started" << std::endl;

    // Decode mining address and create coinbase script
    CScript coinbaseScript;
    uint160 addrHash;
    bool isPubkeyHash = false;

    if (!DecodeHash160(config.minerAddress, addrHash, isPubkeyHash)) {
        std::cerr << "Thread " << threadId << ": Invalid mining address: "
                  << config.minerAddress << std::endl;
        return;
    }

    // Create P2PKH-style coinbase script
    std::vector<uint8_t> hashVec(addrHash.begin(), addrHash.end());
    coinbaseScript << OP_DUP << OP_HASH160;
    coinbaseScript << hashVec << OP_EQUALVERIFY << OP_CHECKSIG_DILITHIUM;

    while (!g_shutdown) {
        // Get block template
        rpc::JSONArray params;
        rpc::JSONObject templateRequest;
        templateRequest.push_back({"rules", rpc::JSONArray{}});
        params.push_back(rpc::JSONValue(std::move(templateRequest)));

        auto templateResult = rpc.call("getblocktemplate", params);
        if (!templateResult.has_value()) {
            std::cerr << "Thread " << threadId << ": Failed to get block template" << std::endl;
            std::this_thread::sleep_for(std::chrono::seconds(5));
            continue;
        }

        const auto& tmpl = *templateResult;

        // Extract template fields
        int32_t version = static_cast<int32_t>(tmpl["version"].getInt());
        std::string prevHash = tmpl["previousblockhash"].getString();
        uint32_t curTime = static_cast<uint32_t>(tmpl["curtime"].getInt());
        std::string bits = tmpl["bits"].getString();
        int32_t height = static_cast<int32_t>(tmpl["height"].getInt());
        CAmount coinbaseValue = tmpl.hasKey("coinbasevalue") ?
            static_cast<CAmount>(tmpl["coinbasevalue"].getInt()) : 0;

        // Build full block
        CBlock block;
        block.nVersion = version;
        block.hashPrevBlock.SetHex(prevHash);
        block.nTime = curTime;
        block.nBits = static_cast<uint32_t>(std::stoul(bits, nullptr, 16));
        block.nNonce = 0;

        // Build coinbase transaction
        CTransactionRef coinbaseTx = mining::CreateCoinbase(
            height, coinbaseScript, coinbaseValue, 0, "INTcoin Miner");
        if (!coinbaseTx) {
            std::cerr << "Thread " << threadId << ": Failed to create coinbase" << std::endl;
            std::this_thread::sleep_for(std::chrono::seconds(5));
            continue;
        }
        block.vtx.push_back(coinbaseTx);

        // Add transactions from template (if any)
        if (tmpl.hasKey("transactions") && tmpl["transactions"].isArray()) {
            const auto& txArray = tmpl["transactions"].getArray();
            for (const auto& txObj : txArray) {
                if (txObj.hasKey("data")) {
                    auto txHex = txObj["data"].getString();
                    auto txData = fromHex(txHex);
                    DataStream ss(txData);
                    CMutableTransaction mtx;
                    ss >> mtx;
                    block.vtx.push_back(MakeTransactionRef(std::move(mtx)));
                }
            }
        }

        // Compute merkle root
        block.hashMerkleRoot = BlockMerkleRoot(block);

        // Mine nonces
        uint64_t startNonce = static_cast<uint64_t>(threadId) * (UINT64_MAX / config.threads);
        uint64_t noncesPerBatch = 100000;

        for (uint64_t nonce = startNonce; nonce < startNonce + noncesPerBatch && !g_shutdown; nonce++) {
            block.nNonce = nonce;

            // Check proof of work
            if (mining::GetPoW().CheckProof(block)) {
                stats.blocksFound++;
                std::cout << "\nBlock found by thread " << threadId << "!" << std::endl;
                std::cout << "  Height: " << height << std::endl;
                std::cout << "  Hash: " << block.GetHash().ToString() << std::endl;
                std::cout << "  Nonce: " << nonce << std::endl;

                // Serialize block to hex
                DataStream ss;
                ss << block;
                std::string blockHex = toHex(std::vector<uint8_t>(ss.data(), ss.data() + ss.size()));

                // Submit block via RPC
                rpc::JSONArray submitParams;
                submitParams.push_back(rpc::JSONValue(blockHex));
                auto submitResult = rpc.call("submitblock", submitParams);
                if (submitResult.has_value()) {
                    auto& result = *submitResult;
                    if (result.isNull()) {
                        std::cout << "  Block accepted!" << std::endl;
                    } else if (result.isString()) {
                        std::cout << "  Block rejected: " << result.getString() << std::endl;
                    }
                } else {
                    std::cerr << "  Failed to submit block" << std::endl;
                }

                // Get a new template after finding a block
                break;
            }

            stats.hashesComputed++;
        }
    }

    std::cout << "Mining thread " << threadId << " stopped" << std::endl;
}

// P2P Mining thread function
void P2PMiningThread(int threadId, MinerConfig& config, MiningStats& stats,
                     mining::P2PClient& p2pClient, std::mutex& clientMutex) {
    std::cout << "P2P Mining thread " << threadId << " started" << std::endl;

    // Decode mining address and create coinbase script
    CScript coinbaseScript;
    uint160 addrHash;
    bool isPubkeyHash = false;

    if (!DecodeHash160(config.minerAddress, addrHash, isPubkeyHash)) {
        std::cerr << "Thread " << threadId << ": Invalid mining address: "
                  << config.minerAddress << std::endl;
        std::cerr << "  Address must start with 'int1q' (mainnet) or 'tint1q' (testnet)" << std::endl;
        return;
    }

    // Create P2PKH-style coinbase script
    std::vector<uint8_t> hashVec(addrHash.begin(), addrHash.end());
    coinbaseScript << OP_DUP << OP_HASH160;
    coinbaseScript << hashVec << OP_EQUALVERIFY << OP_CHECKSIG_DILITHIUM;

    std::cout << "Thread " << threadId << ": Mining to address " << config.minerAddress << std::endl;

    while (!g_shutdown) {
        // Wait for P2P client to be ready
        if (!p2pClient.IsReady()) {
            std::this_thread::sleep_for(std::chrono::seconds(1));
            continue;
        }

        // Get block template from P2P client
        std::optional<mining::P2PBlockTemplate> tmpl;
        {
            std::lock_guard<std::mutex> lock(clientMutex);
            tmpl = mining::CreateP2PBlockTemplate(p2pClient, coinbaseScript, "INTcoin Miner");
        }

        if (!tmpl || !tmpl->IsValid()) {
            std::cerr << "Thread " << threadId << ": Failed to create P2P block template" << std::endl;
            std::this_thread::sleep_for(std::chrono::seconds(5));
            continue;
        }

        // Copy the block header for this thread
        CBlockHeader header = tmpl->header;

        // Mine nonces
        uint64_t startNonce = static_cast<uint64_t>(threadId) * (UINT64_MAX / config.threads);
        uint64_t noncesPerBatch = 100000;

        for (uint64_t nonce = startNonce; nonce < startNonce + noncesPerBatch && !g_shutdown; nonce++) {
            header.nNonce = nonce;

            // Check proof of work
            if (mining::GetPoW().CheckProof(header)) {
                stats.blocksFound++;
                std::cout << "\nBlock found by P2P thread " << threadId << "!" << std::endl;
                std::cout << "  Hash: " << header.GetHash().ToString() << std::endl;
                std::cout << "  Height: " << tmpl->height << std::endl;
                std::cout << "  Nonce: " << nonce << std::endl;

                // Build full block for submission
                CBlock block;
                block.nVersion = header.nVersion;
                block.hashPrevBlock = header.hashPrevBlock;
                block.hashMerkleRoot = header.hashMerkleRoot;
                block.nTime = header.nTime;
                block.nBits = header.nBits;
                block.nNonce = nonce;

                // Submit block via P2P
                {
                    std::lock_guard<std::mutex> lock(clientMutex);
                    if (p2pClient.SubmitBlock(block)) {
                        std::cout << "  Block submitted via P2P!" << std::endl;
                    } else {
                        std::cerr << "  Failed to submit block: " << p2pClient.GetLastError() << std::endl;
                    }
                }

                // Get a new template after finding a block
                break;
            }

            stats.hashesComputed++;
        }
    }

    std::cout << "P2P Mining thread " << threadId << " stopped" << std::endl;
}

void PrintUsage(const char* progname) {
    std::cout << "INTcoin Miner version " << version::GetVersionString() << "\n\n";
    std::cout << "Usage: " << progname << " [options]\n\n";
    std::cout << "Options:\n";
    std::cout << "\nConnection Mode (choose one):\n";
    std::cout << "  RPC Mode (default):\n";
    std::cout << "    -rpcconnect=<ip>    Connect to RPC at <ip> (default: 127.0.0.1)\n";
    std::cout << "    -rpcport=<port>     Connect to RPC port (default: 2211)\n";
    std::cout << "    -rpcuser=<user>     RPC username\n";
    std::cout << "    -rpcpassword=<pass> RPC password\n";
    std::cout << "\n  P2P Mode (standalone, no intcoind required):\n";
    std::cout << "    -p2p                Enable P2P mode (connect directly to network)\n";
    std::cout << "    -connect=<ip:port>  P2P node to connect to (required for -p2p)\n";
    std::cout << "    -nov2               Disable V2 encrypted transport\n";
    std::cout << "\nGeneral Options:\n";
    std::cout << "  -address=<addr>     Mining reward address (required)\n";
    std::cout << "  -threads=<n>        Number of mining threads (default: 1)\n";
    std::cout << "  -testnet            Use testnet\n";
    std::cout << "  -regtest            Use regtest\n";
    std::cout << "  -benchmark          Run hashrate benchmark and exit\n";
    std::cout << "  -help               Print this help\n";
    std::cout << "\nExamples:\n";
    std::cout << "  RPC mode:  " << progname << " -address=int1q... -rpcuser=user -rpcpassword=pass\n";
    std::cout << "  P2P mode:  " << progname << " -p2p -connect=51.155.97.192:2210 -address=int1q...\n";
}

void PrintVersion() {
    std::cout << "INTcoin Miner version " << version::GetVersionString() << "\n";
    std::cout << "Copyright (c) 2024-2026 The INTcoin Core developers\n";
    std::cout << "Features: RPC mode, P2P mode, V2 transport\n";
}

bool ParseArg(const std::string& arg, const std::string& prefix, std::string& value) {
    if (arg.find(prefix + "=") == 0) {
        value = arg.substr(prefix.length() + 1);
        return true;
    }
    return false;
}

void RunBenchmark(int threads) {
    std::cout << "Running hashrate benchmark with " << threads << " thread(s)..." << std::endl;

    // Initialize PoW (RandomX - ASIC resistant)
    std::string epochKey = mining::GetEpochKey(0);
    mining::InitializePoW(epochKey);

    CBlockHeader header;
    header.nVersion = 1;
    header.nTime = static_cast<uint32_t>(std::time(nullptr));
    header.nBits = 0x1f00ffff;

    std::atomic<uint64_t> hashes{0};
    std::atomic<bool> stop{false};

    // Start benchmark threads
    std::vector<std::thread> benchThreads;
    for (int i = 0; i < threads; i++) {
        benchThreads.emplace_back([&hashes, &stop, i, header]() mutable {
            uint64_t localHashes = 0;
            uint64_t nonce = static_cast<uint64_t>(i) * 1000000000ULL;

            while (!stop) {
                header.nNonce = nonce++;
                mining::GetPoW().CheckProof(header);
                localHashes++;

                if (localHashes % 10000 == 0) {
                    hashes += 10000;
                    localHashes = 0;
                }
            }
            hashes += localHashes;
        });
    }

    // Run for 10 seconds
    auto start = std::chrono::steady_clock::now();
    std::this_thread::sleep_for(std::chrono::seconds(10));
    stop = true;
    auto end = std::chrono::steady_clock::now();

    for (auto& t : benchThreads) {
        t.join();
    }

    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(end - start).count();
    double hashRate = static_cast<double>(hashes) / elapsed * 1000;

    std::cout << "\nBenchmark Results:" << std::endl;
    std::cout << "  Threads: " << threads << std::endl;
    std::cout << "  Hashes: " << hashes << std::endl;
    std::cout << "  Time: " << elapsed << " ms" << std::endl;
    std::cout << "  Hash rate: " << std::fixed << std::setprecision(2)
              << hashRate << " H/s" << std::endl;

    mining::ShutdownPoW();
}

} // namespace

int main(int argc, char* argv[]) {
#ifdef _WIN32
    WSADATA wsaData;
    WSAStartup(MAKEWORD(2, 2), &wsaData);
#endif

    MinerConfig config;
    std::string value;

    // Parse arguments
    for (int i = 1; i < argc; i++) {
        std::string arg = argv[i];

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

        if (arg == "-benchmark") {
            config.benchmark = true;
            continue;
        }

        if (arg == "-p2p") {
            config.p2pMode = true;
            continue;
        }

        // -nov2 is no longer supported - V2 transport is mandatory
        if (arg == "-nov2") {
            std::cerr << "Warning: -nov2 is ignored - V2 (post-quantum encrypted) transport is always used\n";
            continue;
        }

        if (ParseArg(arg, "-connect", value)) {
            // Parse host:port
            size_t colonPos = value.rfind(':');
            if (colonPos != std::string::npos) {
                config.p2pHost = value.substr(0, colonPos);
                config.p2pPort = static_cast<uint16_t>(std::stoi(value.substr(colonPos + 1)));
            } else {
                config.p2pHost = value;
            }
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

        if (ParseArg(arg, "-address", value)) {
            config.minerAddress = value;
            continue;
        }

        if (ParseArg(arg, "-threads", value)) {
            config.threads = std::stoi(value);
            if (config.threads < 1) config.threads = 1;
            continue;
        }

        std::cerr << "Unknown option: " << arg << std::endl;
        return EXIT_FAILURE;
    }

    // Initialize crypto
    crypto::Initialize();

    // Run benchmark if requested
    if (config.benchmark) {
        RunBenchmark(config.threads);
        crypto::Shutdown();
        return EXIT_SUCCESS;
    }

    // Check required parameters
    if (config.minerAddress.empty()) {
        std::cerr << "Error: Mining address required (-address=<addr>)" << std::endl;
        PrintUsage(argv[0]);
        crypto::Shutdown();
        return EXIT_FAILURE;
    }

    // Check P2P mode requirements
    if (config.p2pMode && config.p2pHost.empty()) {
        std::cerr << "Error: P2P mode requires -connect=<ip:port>" << std::endl;
        PrintUsage(argv[0]);
        crypto::Shutdown();
        return EXIT_FAILURE;
    }

    // Set up signal handlers
    std::signal(SIGINT, SignalHandler);
    std::signal(SIGTERM, SignalHandler);

    // Initialize PoW (RandomX - ASIC resistant)
    std::string epochKey = mining::GetEpochKey(0);
    mining::InitializePoW(epochKey);

    // Print startup info
    std::cout << "INTcoin Miner version " << version::GetVersionString() << std::endl;
    if (config.p2pMode) {
        std::cout << "Mode: P2P (standalone)" << std::endl;
        std::cout << "Peer: " << config.p2pHost << ":" << config.p2pPort << std::endl;
        std::cout << "Transport: V2 (post-quantum encrypted)" << std::endl;
    } else {
        std::cout << "Mode: RPC" << std::endl;
        std::cout << "RPC: " << config.rpcHost << ":" << config.rpcPort << std::endl;
    }
    std::cout << "Address: " << config.minerAddress << std::endl;
    std::cout << "Threads: " << config.threads << std::endl;
    std::cout << std::endl;

    // Start mining statistics
    MiningStats stats;
    stats.startTime = std::chrono::steady_clock::now();

    // P2P mode
    std::unique_ptr<mining::P2PClient> p2pClient;
    std::mutex p2pClientMutex;

    if (config.p2pMode) {
        // Initialize P2P client (V2 transport always used)
        mining::P2PClientConfig p2pConfig;
        p2pConfig.host = config.p2pHost;
        p2pConfig.port = config.p2pPort;
        p2pConfig.testnet = config.testnet;

        p2pClient = std::make_unique<mining::P2PClient>(p2pConfig);

        std::cout << "Connecting to peer..." << std::endl;
        if (!p2pClient->Connect()) {
            std::cerr << "Failed to connect: " << p2pClient->GetLastError() << std::endl;
            mining::ShutdownPoW();
            crypto::Shutdown();
            return EXIT_FAILURE;
        }

        std::cout << "Connected! Syncing headers..." << std::endl;

        // Wait for initial sync
        while (!g_shutdown && !p2pClient->IsReady()) {
            p2pClient->ProcessIO();
            std::this_thread::sleep_for(std::chrono::milliseconds(100));

            auto state = p2pClient->GetState();
            if (state == mining::P2PState::FAILED) {
                std::cerr << "P2P error: " << p2pClient->GetLastError() << std::endl;
                mining::ShutdownPoW();
                crypto::Shutdown();
                return EXIT_FAILURE;
            }
        }

        if (!g_shutdown) {
            std::cout << "Headers synced! Height: " << p2pClient->GetBestHeight() << std::endl;
            std::cout << "Starting mining..." << std::endl;
        }
    }

    // Start mining threads
    std::vector<std::thread> threads;
    for (int i = 0; i < config.threads; i++) {
        if (config.p2pMode) {
            threads.emplace_back(P2PMiningThread, i, std::ref(config), std::ref(stats),
                                 std::ref(*p2pClient), std::ref(p2pClientMutex));
        } else {
            threads.emplace_back(MiningThread, i, std::ref(config), std::ref(stats));
        }
    }

    // Status reporting loop
    auto lastReport = std::chrono::steady_clock::now();
    while (!g_shutdown) {
        std::this_thread::sleep_for(std::chrono::seconds(1));

        // Process P2P I/O if in P2P mode
        if (config.p2pMode && p2pClient) {
            std::lock_guard<std::mutex> lock(p2pClientMutex);
            p2pClient->ProcessIO();
        }

        auto now = std::chrono::steady_clock::now();
        if (now - lastReport >= std::chrono::seconds(30)) {
            double hashRate = stats.getHashRate();
            std::cout << "Hash rate: " << std::fixed << std::setprecision(2)
                      << hashRate << " H/s"
                      << " | Hashes: " << stats.hashesComputed
                      << " | Blocks: " << stats.blocksFound;
            if (config.p2pMode && p2pClient) {
                std::lock_guard<std::mutex> lock(p2pClientMutex);
                std::cout << " | Height: " << p2pClient->GetBestHeight();
            }
            std::cout << std::endl;
            lastReport = now;
        }
    }

    // Wait for threads
    for (auto& t : threads) {
        t.join();
    }

    // Disconnect P2P client
    if (p2pClient) {
        p2pClient->Disconnect();
    }

    std::cout << "\nFinal Statistics:" << std::endl;
    std::cout << "  Total hashes: " << stats.hashesComputed << std::endl;
    std::cout << "  Blocks found: " << stats.blocksFound << std::endl;
    std::cout << "  Avg hash rate: " << std::fixed << std::setprecision(2)
              << stats.getHashRate() << " H/s" << std::endl;

    mining::ShutdownPoW();
    crypto::Shutdown();

#ifdef _WIN32
    WSACleanup();
#endif

    return EXIT_SUCCESS;
}
