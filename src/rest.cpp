// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <rest.h>

#include <consensus/amount.h>
#include <mempool/mempool.h>
#include <node/node.h>
#include <primitives/block.h>
#include <primitives/transaction.h>
#include <rpc/request.h>
#include <storage/chainstate.h>
#include <storage/utxo.h>
#include <util/logging.h>
#include <util/serialize.h>
#include <util/strencodings.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <iomanip>
#include <sstream>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "Ws2_32.lib")
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace rest {

// Platform-specific socket helpers
#ifdef _WIN32
static void CloseSocket(int sock) { closesocket(sock); }
static int GetLastSocketError() { return WSAGetLastError(); }
#else
static void CloseSocket(int sock) { close(sock); }
static int GetLastSocketError() { return errno; }
#endif

// Maximum number of headers to return in one request
static constexpr int MAX_HEADERS = 2000;

// Maximum number of UTXO queries per request
static constexpr size_t MAX_GETUTXOS_OUTPOINTS = 15;

// Global REST server instance
static std::unique_ptr<RESTServer> g_restServer;

// ============================================================================
// Format parsing
// ============================================================================

RetFormat ParseFormat(std::string& path)
{
    // Find the last dot
    auto dotPos = path.rfind('.');
    if (dotPos == std::string::npos) {
        return RetFormat::UNDEF;
    }

    std::string ext = path.substr(dotPos + 1);
    path = path.substr(0, dotPos);

    if (ext == "json") return RetFormat::JSON;
    if (ext == "hex") return RetFormat::HEX;
    if (ext == "bin") return RetFormat::BINARY;
    return RetFormat::UNDEF;
}

// ============================================================================
// Helper: convert bytes to hex string
// ============================================================================

static std::string ToHex(const uint8_t* data, size_t len)
{
    std::ostringstream hex;
    for (size_t i = 0; i < len; ++i) {
        hex << std::hex << std::setw(2) << std::setfill('0')
            << static_cast<int>(data[i]);
    }
    return hex.str();
}

static std::string ToHex(const std::vector<uint8_t>& data)
{
    return ToHex(data.data(), data.size());
}

// ============================================================================
// Helper: parse hex hash string
// ============================================================================

static bool ParseHashStr(const std::string& str, uint256& hash)
{
    if (str.size() != 64) return false;
    for (char c : str) {
        if (!std::isxdigit(static_cast<unsigned char>(c))) return false;
    }
    hash.SetHex(str);
    return true;
}

// ============================================================================
// RESTServer implementation
// ============================================================================

RESTServer::RESTServer() = default;

RESTServer::~RESTServer()
{
    Stop();
}

bool RESTServer::Start(const RESTConfig& config, node::Node& node)
{
    if (m_running) {
        return true;
    }

    m_config = config;
    m_node = &node;

#ifdef _WIN32
    WSADATA wsaData;
    if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0) {
        LOG_ERROR(logging::Category::RPC, "REST: WSAStartup failed");
        return false;
    }
#endif

    m_serverSocket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (m_serverSocket < 0) {
        LOG_ERROR(logging::Category::RPC,
            FormatLogMessage("REST: Failed to create socket: %d", GetLastSocketError()));
        return false;
    }

    int opt = 1;
#ifdef _WIN32
    setsockopt(m_serverSocket, SOL_SOCKET, SO_REUSEADDR, (const char*)&opt, sizeof(opt));
#else
    setsockopt(m_serverSocket, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
#endif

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
        LOG_ERROR(logging::Category::RPC,
            FormatLogMessage("REST: Failed to bind to %s:%u: %d",
                m_config.bindAddress.c_str(), m_config.port, GetLastSocketError()));
        CloseSocket(m_serverSocket);
        m_serverSocket = -1;
        return false;
    }

    if (listen(m_serverSocket, SOMAXCONN) < 0) {
        LOG_ERROR(logging::Category::RPC,
            FormatLogMessage("REST: Failed to listen: %d", GetLastSocketError()));
        CloseSocket(m_serverSocket);
        m_serverSocket = -1;
        return false;
    }

    m_running = true;
    m_acceptThread = std::thread(&RESTServer::AcceptLoop, this);

    LOG_INFO(logging::Category::RPC,
        FormatLogMessage("REST server listening on %s:%u",
            m_config.bindAddress.c_str(), m_config.port));

    return true;
}

void RESTServer::Stop()
{
    if (!m_running) {
        return;
    }

    m_running = false;

    if (m_serverSocket >= 0) {
        CloseSocket(m_serverSocket);
        m_serverSocket = -1;
    }

    if (m_acceptThread.joinable()) {
        m_acceptThread.join();
    }

#ifdef _WIN32
    WSACleanup();
#endif

    LOG_INFO(logging::Category::RPC, "REST server stopped");
}

void RESTServer::AcceptLoop()
{
    while (m_running) {
        struct sockaddr_in clientAddr{};
        socklen_t clientLen = sizeof(clientAddr);

        int clientSocket = accept(m_serverSocket,
                                   reinterpret_cast<struct sockaddr*>(&clientAddr),
                                   &clientLen);

        if (clientSocket < 0) {
            if (m_running) {
                int err = GetLastSocketError();
#ifdef _WIN32
                if (err != WSAEINTR && err != WSAEWOULDBLOCK) {
#else
                if (err != EINTR && err != EAGAIN) {
#endif
                    LOG_WARNING(logging::Category::RPC,
                        FormatLogMessage("REST: Accept failed: %d", err));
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

        HandleConnection(clientSocket);
    }
}

void RESTServer::HandleConnection(int clientSocket)
{
    // Read the HTTP request (just headers, REST is GET-only with no body)
    std::string requestData;
    char buffer[4096];

    while (requestData.size() < 65536) {
        int bytesRead = recv(clientSocket, buffer, sizeof(buffer), 0);
        if (bytesRead <= 0) break;

        requestData.append(buffer, bytesRead);

        // Check if headers are complete
        if (requestData.find("\r\n\r\n") != std::string::npos) {
            break;
        }
    }

    // Parse request
    std::string method, path;
    ParseHTTPRequest(requestData, method, path);

    // Only allow GET requests
    if (method != "GET") {
        std::string response = BuildHTTPResponse(
            405, "Method Not Allowed", "text/plain", "Only GET requests are supported");
        send(clientSocket, response.c_str(), response.size(), 0);
        CloseSocket(clientSocket);
        return;
    }

    // Route to handler
    std::string responseBody;
    std::string contentType;
    int httpStatus = 200;

    // Strip /rest/ prefix
    const std::string prefix = "/rest/";
    if (path.substr(0, prefix.size()) == prefix) {
        std::string restPath = path.substr(prefix.size());
        HandleRequest(restPath, method, responseBody, contentType, httpStatus);
    } else {
        httpStatus = 404;
        contentType = "text/plain";
        responseBody = "REST API is available at /rest/";
    }

    std::string response = BuildHTTPResponse(httpStatus,
        httpStatus == 200 ? "OK" :
        httpStatus == 400 ? "Bad Request" :
        httpStatus == 404 ? "Not Found" :
        httpStatus == 500 ? "Internal Server Error" : "Error",
        contentType, responseBody);

    send(clientSocket, response.c_str(), response.size(), 0);
    CloseSocket(clientSocket);
}

void RESTServer::ParseHTTPRequest(const std::string& request,
                                   std::string& method, std::string& path)
{
    size_t lineEnd = request.find("\r\n");
    if (lineEnd == std::string::npos) {
        method = "";
        path = "";
        return;
    }

    std::string requestLine = request.substr(0, lineEnd);
    std::istringstream iss(requestLine);
    std::string version;
    iss >> method >> path >> version;
}

std::string RESTServer::BuildHTTPResponse(int statusCode, const std::string& statusText,
                                           const std::string& contentType,
                                           const std::string& body)
{
    std::ostringstream response;
    response << "HTTP/1.1 " << statusCode << " " << statusText << "\r\n";
    response << "Content-Type: " << contentType << "\r\n";
    response << "Content-Length: " << body.size() << "\r\n";
    response << "Connection: close\r\n";
    response << "Access-Control-Allow-Origin: *\r\n";
    response << "\r\n";
    response << body;
    return response.str();
}

// ============================================================================
// Request routing
// ============================================================================

void RESTServer::HandleRequest(const std::string& path, const std::string& /*method*/,
                                std::string& response, std::string& contentType,
                                int& httpStatus)
{
    try {
        if (path.substr(0, 6) == "block/") {
            std::string remainder = path.substr(6);
            if (remainder.substr(0, 13) == "notxdetails/") {
                HandleBlock(remainder.substr(13), false, response, contentType, httpStatus);
            } else {
                HandleBlock(remainder, true, response, contentType, httpStatus);
            }
        } else if (path.substr(0, 8) == "headers/") {
            HandleHeaders(path.substr(8), response, contentType, httpStatus);
        } else if (path.substr(0, 3) == "tx/") {
            HandleTx(path.substr(3), response, contentType, httpStatus);
        } else if (path.substr(0, 19) == "blockhashbyheight/") {
            HandleBlockHashByHeight(path.substr(19), response, contentType, httpStatus);
        } else if (path == "chaininfo.json") {
            HandleChainInfo(response, contentType, httpStatus);
        } else if (path == "mempool/info.json") {
            HandleMempoolInfo(response, contentType, httpStatus);
        } else if (path == "mempool/contents.json") {
            HandleMempoolContents(response, contentType, httpStatus);
        } else if (path.substr(0, 9) == "getutxos/") {
            HandleGetUTXOs(path.substr(9), response, contentType, httpStatus);
        } else {
            httpStatus = 404;
            contentType = "application/json";
            response = "{\"error\":\"Endpoint not found\"}";
        }
    } catch (const std::exception& e) {
        httpStatus = 500;
        contentType = "application/json";
        rpc::JSONObject err;
        err.emplace_back("error", rpc::JSONValue{std::string(e.what())});
        response = rpc::JSONValue{std::move(err)}.write();
    }
}

// ============================================================================
// GET /rest/block/<hash>.<format>
// GET /rest/block/notxdetails/<hash>.<format>
// ============================================================================

void RESTServer::HandleBlock(const std::string& params, bool withTxDetails,
                              std::string& response, std::string& contentType,
                              int& httpStatus)
{
    std::string hashStr = params;
    RetFormat format = ParseFormat(hashStr);

    if (format == RetFormat::UNDEF) {
        httpStatus = 400;
        contentType = "text/plain";
        response = "Invalid format. Use .json, .hex, or .bin";
        return;
    }

    uint256 hash;
    if (!ParseHashStr(hashStr, hash)) {
        httpStatus = 400;
        contentType = "text/plain";
        response = "Invalid hash";
        return;
    }

    CBlock block;
    if (!m_node->GetBlock(hash, block)) {
        httpStatus = 404;
        contentType = "application/json";
        response = "{\"error\":\"Block not found\"}";
        return;
    }

    switch (format) {
    case RetFormat::BINARY: {
        DataStream ss;
        ss << block;
        contentType = "application/octet-stream";
        response.assign(reinterpret_cast<const char*>(ss.data()), ss.size());
        break;
    }
    case RetFormat::HEX: {
        DataStream ss;
        ss << block;
        contentType = "text/plain";
        response = ToHex(ss.data(), ss.size()) + "\n";
        break;
    }
    case RetFormat::JSON: {
        contentType = "application/json";

        rpc::JSONObject result;
        result.emplace_back("hash", rpc::JSONValue{block.GetHash().ToString()});
        result.emplace_back("version", rpc::JSONValue{block.nVersion});
        result.emplace_back("merkleroot", rpc::JSONValue{block.hashMerkleRoot.ToString()});
        result.emplace_back("time", rpc::JSONValue{static_cast<int64_t>(block.nTime)});
        result.emplace_back("nonce", rpc::JSONValue{static_cast<int64_t>(block.nNonce)});
        result.emplace_back("bits", rpc::JSONValue{static_cast<int64_t>(block.nBits)});

        // Calculate block size
        size_t blockSize = GetSerializeSize(block);
        result.emplace_back("size", rpc::JSONValue{static_cast<int64_t>(blockSize)});

        result.emplace_back("nTx", rpc::JSONValue{static_cast<int64_t>(block.vtx.size())});
        result.emplace_back("previousblockhash",
            rpc::JSONValue{block.hashPrevBlock.ToString()});

        // Transactions
        rpc::JSONArray txs;
        for (const auto& tx : block.vtx) {
            if (withTxDetails) {
                rpc::JSONObject txObj;
                txObj.emplace_back("txid", rpc::JSONValue{tx->GetHash().ToString()});
                txObj.emplace_back("version", rpc::JSONValue{tx->nVersion});
                txObj.emplace_back("locktime",
                    rpc::JSONValue{static_cast<int64_t>(tx->nLockTime)});

                // Inputs
                rpc::JSONArray vins;
                for (const auto& input : tx->vin) {
                    rpc::JSONObject vinObj;
                    if (tx->IsCoinBase()) {
                        vinObj.emplace_back("coinbase", rpc::JSONValue{"..."});
                    } else {
                        vinObj.emplace_back("txid",
                            rpc::JSONValue{input.prevout.hash.ToString()});
                        vinObj.emplace_back("vout",
                            rpc::JSONValue{static_cast<int64_t>(input.prevout.n)});
                    }
                    vinObj.emplace_back("sequence",
                        rpc::JSONValue{static_cast<int64_t>(input.nSequence)});
                    vins.push_back(rpc::JSONValue{std::move(vinObj)});
                }
                txObj.emplace_back("vin", rpc::JSONValue{std::move(vins)});

                // Outputs
                rpc::JSONArray vouts;
                for (size_t i = 0; i < tx->vout.size(); ++i) {
                    const auto& output = tx->vout[i];
                    rpc::JSONObject voutObj;
                    voutObj.emplace_back("value",
                        rpc::JSONValue{static_cast<double>(output.nValue) / COIN});
                    voutObj.emplace_back("n", rpc::JSONValue{static_cast<int64_t>(i)});
                    vouts.push_back(rpc::JSONValue{std::move(voutObj)});
                }
                txObj.emplace_back("vout", rpc::JSONValue{std::move(vouts)});

                txs.push_back(rpc::JSONValue{std::move(txObj)});
            } else {
                txs.push_back(rpc::JSONValue{tx->GetHash().ToString()});
            }
        }
        result.emplace_back("tx", rpc::JSONValue{std::move(txs)});

        response = rpc::JSONValue{std::move(result)}.write(true);
        break;
    }
    default:
        httpStatus = 400;
        contentType = "text/plain";
        response = "Invalid format";
        break;
    }
}

// ============================================================================
// GET /rest/headers/<count>/<hash>.<format>
// ============================================================================

void RESTServer::HandleHeaders(const std::string& params,
                                std::string& response, std::string& contentType,
                                int& httpStatus)
{
    // Parse count and hash: <count>/<hash>.<format>
    auto slashPos = params.find('/');
    if (slashPos == std::string::npos) {
        httpStatus = 400;
        contentType = "text/plain";
        response = "Invalid format: expected headers/<count>/<hash>.<format>";
        return;
    }

    int count = 0;
    try {
        count = std::stoi(params.substr(0, slashPos));
    } catch (...) {
        httpStatus = 400;
        contentType = "text/plain";
        response = "Invalid header count";
        return;
    }

    if (count < 1 || count > MAX_HEADERS) {
        httpStatus = 400;
        contentType = "text/plain";
        response = "Header count must be between 1 and " + std::to_string(MAX_HEADERS);
        return;
    }

    std::string hashStr = params.substr(slashPos + 1);
    RetFormat format = ParseFormat(hashStr);

    if (format == RetFormat::UNDEF) {
        httpStatus = 400;
        contentType = "text/plain";
        response = "Invalid format. Use .json, .hex, or .bin";
        return;
    }

    uint256 hash;
    if (!ParseHashStr(hashStr, hash)) {
        httpStatus = 400;
        contentType = "text/plain";
        response = "Invalid hash";
        return;
    }

    // Get the block to start from, then iterate forward
    auto& chainState = m_node->GetChainState();
    auto* pindex = chainState.LookupBlockIndex(hash);
    if (!pindex) {
        httpStatus = 404;
        contentType = "application/json";
        response = "{\"error\":\"Block not found\"}";
        return;
    }

    // Collect headers starting from pindex, going forward
    std::vector<const storage::CBlockIndex*> headers;
    auto* current = pindex;
    for (int i = 0; i < count && current; ++i) {
        headers.push_back(current);
        current = chainState.GetNextBlock(current);
    }

    switch (format) {
    case RetFormat::BINARY: {
        DataStream ss;
        for (const auto* idx : headers) {
            CBlockHeader header;
            header.nVersion = idx->nVersion;
            header.hashPrevBlock = idx->GetPrevBlockHash();
            header.hashMerkleRoot = idx->hashMerkleRoot;
            header.nTime = idx->nTime;
            header.nBits = idx->nBits;
            header.nNonce = idx->nNonce;
            ss << header;
        }
        contentType = "application/octet-stream";
        response.assign(reinterpret_cast<const char*>(ss.data()), ss.size());
        break;
    }
    case RetFormat::HEX: {
        DataStream ss;
        for (const auto* idx : headers) {
            CBlockHeader header;
            header.nVersion = idx->nVersion;
            header.hashPrevBlock = idx->GetPrevBlockHash();
            header.hashMerkleRoot = idx->hashMerkleRoot;
            header.nTime = idx->nTime;
            header.nBits = idx->nBits;
            header.nNonce = idx->nNonce;
            ss << header;
        }
        contentType = "text/plain";
        response = ToHex(ss.data(), ss.size()) + "\n";
        break;
    }
    case RetFormat::JSON: {
        contentType = "application/json";
        rpc::JSONArray result;

        for (const auto* idx : headers) {
            rpc::JSONObject hdrObj;
            hdrObj.emplace_back("hash", rpc::JSONValue{idx->GetBlockHash().ToString()});
            hdrObj.emplace_back("height", rpc::JSONValue{idx->nHeight});
            hdrObj.emplace_back("version", rpc::JSONValue{idx->nVersion});
            hdrObj.emplace_back("merkleroot",
                rpc::JSONValue{idx->hashMerkleRoot.ToString()});
            hdrObj.emplace_back("time",
                rpc::JSONValue{static_cast<int64_t>(idx->nTime)});
            hdrObj.emplace_back("nonce",
                rpc::JSONValue{static_cast<int64_t>(idx->nNonce)});
            hdrObj.emplace_back("bits",
                rpc::JSONValue{static_cast<int64_t>(idx->nBits)});
            hdrObj.emplace_back("previousblockhash",
                rpc::JSONValue{idx->GetPrevBlockHash().ToString()});

            result.push_back(rpc::JSONValue{std::move(hdrObj)});
        }

        response = rpc::JSONValue{std::move(result)}.write(true);
        break;
    }
    default:
        httpStatus = 400;
        contentType = "text/plain";
        response = "Invalid format";
        break;
    }
}

// ============================================================================
// GET /rest/tx/<hash>.<format>
// ============================================================================

void RESTServer::HandleTx(const std::string& params,
                           std::string& response, std::string& contentType,
                           int& httpStatus)
{
    std::string hashStr = params;
    RetFormat format = ParseFormat(hashStr);

    if (format == RetFormat::UNDEF) {
        httpStatus = 400;
        contentType = "text/plain";
        response = "Invalid format. Use .json, .hex, or .bin";
        return;
    }

    uint256 hash;
    if (!ParseHashStr(hashStr, hash)) {
        httpStatus = 400;
        contentType = "text/plain";
        response = "Invalid hash";
        return;
    }

    // Try mempool first
    CTransactionRef tx;
    const auto& mempool = m_node->GetMempool();
    auto entry = mempool.Get(hash);
    if (entry) {
        tx = entry->GetTx();
    }

    // If not in mempool, try to find in blocks via chain state
    if (!tx) {
        auto& chainState = m_node->GetChainState();
        auto txResult = chainState.GetTransaction(hash);
        if (txResult) {
            tx = *txResult;
        }
    }

    if (!tx) {
        httpStatus = 404;
        contentType = "application/json";
        response = "{\"error\":\"Transaction not found\"}";
        return;
    }

    switch (format) {
    case RetFormat::BINARY: {
        DataStream ss;
        ss << *tx;
        contentType = "application/octet-stream";
        response.assign(reinterpret_cast<const char*>(ss.data()), ss.size());
        break;
    }
    case RetFormat::HEX: {
        DataStream ss;
        ss << *tx;
        contentType = "text/plain";
        response = ToHex(ss.data(), ss.size()) + "\n";
        break;
    }
    case RetFormat::JSON: {
        contentType = "application/json";

        rpc::JSONObject result;
        result.emplace_back("txid", rpc::JSONValue{tx->GetHash().ToString()});
        result.emplace_back("version", rpc::JSONValue{tx->nVersion});
        result.emplace_back("locktime",
            rpc::JSONValue{static_cast<int64_t>(tx->nLockTime)});

        size_t txSize = GetSerializeSize(*tx);
        result.emplace_back("size", rpc::JSONValue{static_cast<int64_t>(txSize)});

        // Inputs
        rpc::JSONArray vins;
        for (const auto& input : tx->vin) {
            rpc::JSONObject vinObj;
            if (tx->IsCoinBase()) {
                vinObj.emplace_back("coinbase", rpc::JSONValue{"..."});
            } else {
                vinObj.emplace_back("txid",
                    rpc::JSONValue{input.prevout.hash.ToString()});
                vinObj.emplace_back("vout",
                    rpc::JSONValue{static_cast<int64_t>(input.prevout.n)});
            }
            vinObj.emplace_back("sequence",
                rpc::JSONValue{static_cast<int64_t>(input.nSequence)});
            vins.push_back(rpc::JSONValue{std::move(vinObj)});
        }
        result.emplace_back("vin", rpc::JSONValue{std::move(vins)});

        // Outputs
        rpc::JSONArray vouts;
        for (size_t i = 0; i < tx->vout.size(); ++i) {
            const auto& output = tx->vout[i];
            rpc::JSONObject voutObj;
            voutObj.emplace_back("value",
                rpc::JSONValue{static_cast<double>(output.nValue) / COIN});
            voutObj.emplace_back("n", rpc::JSONValue{static_cast<int64_t>(i)});
            vouts.push_back(rpc::JSONValue{std::move(voutObj)});
        }
        result.emplace_back("vout", rpc::JSONValue{std::move(vouts)});

        response = rpc::JSONValue{std::move(result)}.write(true);
        break;
    }
    default:
        httpStatus = 400;
        contentType = "text/plain";
        response = "Invalid format";
        break;
    }
}

// ============================================================================
// GET /rest/blockhashbyheight/<height>.<format>
// ============================================================================

void RESTServer::HandleBlockHashByHeight(const std::string& params,
                                          std::string& response,
                                          std::string& contentType,
                                          int& httpStatus)
{
    std::string heightStr = params;
    RetFormat format = ParseFormat(heightStr);

    if (format == RetFormat::UNDEF) {
        format = RetFormat::JSON;
    }

    int height = 0;
    try {
        height = std::stoi(heightStr);
    } catch (...) {
        httpStatus = 400;
        contentType = "text/plain";
        response = "Invalid height";
        return;
    }

    if (height < 0) {
        httpStatus = 400;
        contentType = "text/plain";
        response = "Height must be non-negative";
        return;
    }

    uint256 hash = m_node->GetBlockHash(height);
    if (hash.IsNull()) {
        httpStatus = 404;
        contentType = "application/json";
        response = "{\"error\":\"Block height out of range\"}";
        return;
    }

    switch (format) {
    case RetFormat::BINARY: {
        contentType = "application/octet-stream";
        response.assign(reinterpret_cast<const char*>(hash.begin()), hash.size());
        break;
    }
    case RetFormat::HEX: {
        contentType = "text/plain";
        response = hash.ToString() + "\n";
        break;
    }
    case RetFormat::JSON: {
        contentType = "application/json";
        rpc::JSONObject result;
        result.emplace_back("blockhash", rpc::JSONValue{hash.ToString()});
        response = rpc::JSONValue{std::move(result)}.write();
        break;
    }
    default:
        httpStatus = 400;
        contentType = "text/plain";
        response = "Invalid format";
        break;
    }
}

// ============================================================================
// GET /rest/chaininfo.json
// ============================================================================

void RESTServer::HandleChainInfo(std::string& response, std::string& contentType,
                                  int& httpStatus)
{
    contentType = "application/json";

    auto stats = m_node->GetStats();
    const auto& netParams = m_node->GetNetworkParams();

    rpc::JSONObject result;
    result.emplace_back("chain", rpc::JSONValue{netParams.networkName});
    result.emplace_back("blocks", rpc::JSONValue{static_cast<int64_t>(stats.chainHeight)});
    result.emplace_back("bestblockhash",
        rpc::JSONValue{stats.bestBlockHash.ToString()});
    result.emplace_back("mediantime",
        rpc::JSONValue{stats.bestBlockTime});
    result.emplace_back("initialblockdownload",
        rpc::JSONValue{stats.isSyncing});

    response = rpc::JSONValue{std::move(result)}.write(true);
}

// ============================================================================
// GET /rest/mempool/info.json
// ============================================================================

void RESTServer::HandleMempoolInfo(std::string& response, std::string& contentType,
                                    int& httpStatus)
{
    contentType = "application/json";

    const auto& mempool = m_node->GetMempool();

    rpc::JSONObject result;
    result.emplace_back("loaded", rpc::JSONValue{true});
    result.emplace_back("size",
        rpc::JSONValue{static_cast<int64_t>(mempool.Size())});
    result.emplace_back("bytes",
        rpc::JSONValue{static_cast<int64_t>(mempool.GetTotalBytes())});
    result.emplace_back("maxmempool",
        rpc::JSONValue{static_cast<int64_t>(mempool.GetMaxSize())});

    response = rpc::JSONValue{std::move(result)}.write(true);
}

// ============================================================================
// GET /rest/mempool/contents.json
// ============================================================================

void RESTServer::HandleMempoolContents(std::string& response, std::string& contentType,
                                        int& httpStatus)
{
    contentType = "application/json";

    const auto& mempool = m_node->GetMempool();
    auto entries = mempool.GetAll();

    rpc::JSONObject result;
    for (const auto& entry : entries) {
        rpc::JSONObject entryObj;
        entryObj.emplace_back("vsize",
            rpc::JSONValue{static_cast<int64_t>(entry.GetTxSize())});
        entryObj.emplace_back("weight",
            rpc::JSONValue{static_cast<int64_t>(entry.GetTxWeight())});
        entryObj.emplace_back("fee",
            rpc::JSONValue{static_cast<double>(entry.GetFee()) / COIN});
        entryObj.emplace_back("time",
            rpc::JSONValue{entry.GetTime()});

        result.emplace_back(entry.GetTxId().ToString(),
            rpc::JSONValue{std::move(entryObj)});
    }

    response = rpc::JSONValue{std::move(result)}.write(true);
}

// ============================================================================
// GET /rest/getutxos/<checkmempool>/<txid>-<n>/...
// ============================================================================

void RESTServer::HandleGetUTXOs(const std::string& params,
                                 std::string& response, std::string& contentType,
                                 int& httpStatus)
{
    contentType = "application/json";

    // Parse: checkmempool/<txid>-<n>/<txid>-<n>/...
    std::vector<std::string> parts;
    std::istringstream ss(params);
    std::string part;
    while (std::getline(ss, part, '/')) {
        if (!part.empty()) {
            parts.push_back(part);
        }
    }

    if (parts.empty()) {
        httpStatus = 400;
        response = "{\"error\":\"No outpoints specified\"}";
        return;
    }

    bool checkMempool = false;
    size_t startIdx = 0;
    if (parts[0] == "checkmempool") {
        checkMempool = true;
        startIdx = 1;
    }

    // Parse outpoints
    struct Outpoint {
        uint256 txid;
        uint32_t n;
    };
    std::vector<Outpoint> outpoints;

    for (size_t i = startIdx; i < parts.size(); ++i) {
        auto dashPos = parts[i].rfind('-');
        if (dashPos == std::string::npos) {
            httpStatus = 400;
            response = "{\"error\":\"Invalid outpoint format, expected txid-n\"}";
            return;
        }

        Outpoint op;
        if (!ParseHashStr(parts[i].substr(0, dashPos), op.txid)) {
            httpStatus = 400;
            response = "{\"error\":\"Invalid txid in outpoint\"}";
            return;
        }

        try {
            op.n = static_cast<uint32_t>(std::stoul(parts[i].substr(dashPos + 1)));
        } catch (...) {
            httpStatus = 400;
            response = "{\"error\":\"Invalid output index in outpoint\"}";
            return;
        }

        outpoints.push_back(op);
        if (outpoints.size() > MAX_GETUTXOS_OUTPOINTS) {
            httpStatus = 400;
            response = "{\"error\":\"Too many outpoints (max " +
                       std::to_string(MAX_GETUTXOS_OUTPOINTS) + ")\"}";
            return;
        }
    }

    // Query UTXO set
    auto& chainState = m_node->GetChainState();
    int tipHeight = chainState.ActiveHeight();
    uint256 tipHash;
    if (auto* tip = chainState.ActiveTip()) {
        tipHash = tip->GetBlockHash();
    }

    rpc::JSONObject result;
    result.emplace_back("chainHeight",
        rpc::JSONValue{static_cast<int64_t>(tipHeight)});
    result.emplace_back("chaintipHash",
        rpc::JSONValue{tipHash.ToString()});

    rpc::JSONArray bitmap;
    rpc::JSONArray utxos;

    auto& utxoSet = chainState.GetUTXOSet();

    for (const auto& op : outpoints) {
        COutPoint outpoint(op.txid, op.n);
        storage::Coin coin;

        bool found = utxoSet.GetCoin(outpoint, coin);

        // Check mempool if requested and not found in UTXO set
        if (!found && checkMempool) {
            const auto& mempool = m_node->GetMempool();
            auto entry = mempool.Get(op.txid);
            if (entry && op.n < entry->GetTx()->vout.size()) {
                // Mempool UTXO
                rpc::JSONObject utxoObj;
                utxoObj.emplace_back("txid",
                    rpc::JSONValue{op.txid.ToString()});
                utxoObj.emplace_back("vout",
                    rpc::JSONValue{static_cast<int64_t>(op.n)});
                utxoObj.emplace_back("value",
                    rpc::JSONValue{static_cast<double>(
                        entry->GetTx()->vout[op.n].nValue) / COIN});
                utxoObj.emplace_back("height",
                    rpc::JSONValue{static_cast<int64_t>(-1)});
                utxos.push_back(rpc::JSONValue{std::move(utxoObj)});
                bitmap.push_back(rpc::JSONValue{1});
                continue;
            }
        }

        if (found) {
            rpc::JSONObject utxoObj;
            utxoObj.emplace_back("txid",
                rpc::JSONValue{op.txid.ToString()});
            utxoObj.emplace_back("vout",
                rpc::JSONValue{static_cast<int64_t>(op.n)});
            utxoObj.emplace_back("value",
                rpc::JSONValue{static_cast<double>(coin.GetValue()) / COIN});
            utxoObj.emplace_back("height",
                rpc::JSONValue{static_cast<int64_t>(coin.GetHeight())});
            utxos.push_back(rpc::JSONValue{std::move(utxoObj)});
            bitmap.push_back(rpc::JSONValue{1});
        } else {
            bitmap.push_back(rpc::JSONValue{0});
        }
    }

    result.emplace_back("bitmap", rpc::JSONValue{std::move(bitmap)});
    result.emplace_back("utxos", rpc::JSONValue{std::move(utxos)});

    response = rpc::JSONValue{std::move(result)}.write(true);
}

// ============================================================================
// Global functions
// ============================================================================

bool StartRESTServer(const RESTConfig& config, node::Node& node)
{
    if (g_restServer && g_restServer->IsRunning()) {
        return true;
    }

    g_restServer = std::make_unique<RESTServer>();
    return g_restServer->Start(config, node);
}

void StopRESTServer()
{
    if (g_restServer) {
        g_restServer->Stop();
        g_restServer.reset();
    }
}

bool IsRESTRunning()
{
    return g_restServer && g_restServer->IsRunning();
}

} // namespace rest
