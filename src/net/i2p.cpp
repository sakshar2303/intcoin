// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <net/i2p.h>
#include <net/netbase.h>
#include <util/logging.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <iomanip>
#include <sstream>
#include <thread>

// For SHA-256 used in Base32 address generation
#include <openssl/evp.h>
#include <openssl/sha.h>

// Logging macros for I2P module (use existing logging infrastructure)
#define LOG_I2P_DEBUG(msg) LOG_DEBUG(logging::Category::NET, msg)
#define LOG_I2P_INFO(msg) LOG_INFO(logging::Category::NET, msg)
#define LOG_I2P_WARNING(msg) LOG_WARNING(logging::Category::NET, msg)
#define LOG_I2P_ERROR(msg) LOG_ERROR(logging::Category::NET, msg)

namespace net {

// ============================================================================
// Base32/Base64 Encoding Utilities
// ============================================================================

namespace {

// I2P uses a modified Base64 alphabet (+ and / replaced with - and ~)
static const char I2P_BASE64_CHARS[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
    "abcdefghijklmnopqrstuvwxyz"
    "0123456789-~";

static const char BASE32_CHARS[] = "abcdefghijklmnopqrstuvwxyz234567";

// Decode table for I2P Base64
static const int8_t I2P_BASE64_DECODE[256] = {
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,62,-1,-1,  // - at 45 = 62
    52,53,54,55,56,57,58,59,60,61,-1,-1,-1,-1,-1,-1,  // 0-9
    -1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9,10,11,12,13,14,  // A-O
    15,16,17,18,19,20,21,22,23,24,25,-1,-1,-1,-1,-1,  // P-Z
    -1,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,  // a-o
    41,42,43,44,45,46,47,48,49,50,51,-1,-1,-1,63,-1,  // p-z, ~ at 126 = 63
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
};

std::string EncodeBase64I2P(const std::vector<uint8_t>& data) {
    std::string result;
    result.reserve((data.size() + 2) / 3 * 4);

    size_t i = 0;
    while (i < data.size()) {
        uint32_t triple = static_cast<uint32_t>(data[i++]) << 16;
        if (i < data.size()) triple |= static_cast<uint32_t>(data[i++]) << 8;
        if (i < data.size()) triple |= data[i++];

        result.push_back(I2P_BASE64_CHARS[(triple >> 18) & 0x3F]);
        result.push_back(I2P_BASE64_CHARS[(triple >> 12) & 0x3F]);
        result.push_back(I2P_BASE64_CHARS[(triple >> 6) & 0x3F]);
        result.push_back(I2P_BASE64_CHARS[triple & 0x3F]);
    }

    // Adjust for padding (I2P doesn't use = padding, but length tells us)
    size_t padding = (3 - (data.size() % 3)) % 3;
    if (padding > 0) {
        result.resize(result.size() - padding);
    }

    return result;
}

std::vector<uint8_t> DecodeBase64I2P(const std::string& encoded) {
    std::vector<uint8_t> result;
    if (encoded.empty()) return result;

    // Calculate expected output size
    size_t padding = (4 - (encoded.size() % 4)) % 4;
    result.reserve((encoded.size() + padding) / 4 * 3);

    uint32_t buffer = 0;
    int bits = 0;

    for (char c : encoded) {
        int8_t val = I2P_BASE64_DECODE[static_cast<uint8_t>(c)];
        if (val < 0) {
            // Skip whitespace and invalid chars
            continue;
        }

        buffer = (buffer << 6) | static_cast<uint32_t>(val);
        bits += 6;

        if (bits >= 8) {
            bits -= 8;
            result.push_back(static_cast<uint8_t>((buffer >> bits) & 0xFF));
        }
    }

    return result;
}

std::string EncodeBase32(const std::vector<uint8_t>& data) {
    std::string result;
    if (data.empty()) return result;

    result.reserve((data.size() * 8 + 4) / 5);

    uint32_t buffer = 0;
    int bits = 0;

    for (uint8_t byte : data) {
        buffer = (buffer << 8) | byte;
        bits += 8;

        while (bits >= 5) {
            bits -= 5;
            result.push_back(BASE32_CHARS[(buffer >> bits) & 0x1F]);
        }
    }

    // Handle remaining bits
    if (bits > 0) {
        buffer <<= (5 - bits);
        result.push_back(BASE32_CHARS[buffer & 0x1F]);
    }

    return result;
}

std::vector<uint8_t> DecodeBase32(const std::string& encoded) {
    std::vector<uint8_t> result;
    if (encoded.empty()) return result;

    result.reserve(encoded.size() * 5 / 8);

    uint32_t buffer = 0;
    int bits = 0;

    for (char c : encoded) {
        int val = -1;
        if (c >= 'a' && c <= 'z') {
            val = c - 'a';
        } else if (c >= 'A' && c <= 'Z') {
            val = c - 'A';
        } else if (c >= '2' && c <= '7') {
            val = c - '2' + 26;
        } else if (c == '=') {
            // Padding - ignore
            continue;
        } else {
            // Invalid character
            continue;
        }

        buffer = (buffer << 5) | static_cast<uint32_t>(val);
        bits += 5;

        if (bits >= 8) {
            bits -= 8;
            result.push_back(static_cast<uint8_t>((buffer >> bits) & 0xFF));
        }
    }

    return result;
}

// Compute SHA-256 hash
std::array<uint8_t, 32> SHA256Hash(const std::vector<uint8_t>& data) {
    std::array<uint8_t, 32> hash{};
    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    if (ctx) {
        if (EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr) &&
            EVP_DigestUpdate(ctx, data.data(), data.size())) {
            unsigned int len = 32;
            EVP_DigestFinal_ex(ctx, hash.data(), &len);
        }
        EVP_MD_CTX_free(ctx);
    }
    return hash;
}

// Parse SAM response into key=value pairs
bool ParseSAMResponse(const std::string& response,
                      std::string& command,
                      std::string& subCommand,
                      std::unordered_map<std::string, std::string>& params) {
    params.clear();

    std::istringstream iss(response);
    if (!(iss >> command)) return false;

    // Some commands have a sub-command (e.g., "SESSION STATUS")
    std::string token;
    if (!(iss >> token)) return true;

    // Check if this looks like a key=value or a sub-command
    if (token.find('=') == std::string::npos) {
        subCommand = token;
        if (!(iss >> token)) return true;
    }

    // Parse key=value pairs
    do {
        auto eqPos = token.find('=');
        if (eqPos == std::string::npos) continue;

        std::string key = token.substr(0, eqPos);
        std::string value = token.substr(eqPos + 1);

        // Handle quoted values
        if (!value.empty() && value[0] == '"') {
            // Read until closing quote
            if (value.size() > 1 && value.back() == '"') {
                value = value.substr(1, value.size() - 2);
            } else {
                // Multi-word quoted value
                std::string rest;
                while (iss >> rest) {
                    value += " " + rest;
                    if (!rest.empty() && rest.back() == '"') break;
                }
                if (value.size() >= 2) {
                    value = value.substr(1, value.size() - 2);
                }
            }
        }

        params[key] = value;
    } while (iss >> token);

    return true;
}

} // anonymous namespace

// ============================================================================
// SAMResult
// ============================================================================

std::string SAMResultToString(SAMResult result) {
    switch (result) {
        case SAMResult::OK: return "OK";
        case SAMResult::CANT_REACH_PEER: return "CANT_REACH_PEER";
        case SAMResult::PEER_NOT_FOUND: return "PEER_NOT_FOUND";
        case SAMResult::DUPLICATED_ID: return "DUPLICATED_ID";
        case SAMResult::DUPLICATED_DEST: return "DUPLICATED_DEST";
        case SAMResult::INVALID_KEY: return "INVALID_KEY";
        case SAMResult::KEY_NOT_FOUND: return "KEY_NOT_FOUND";
        case SAMResult::TIMEOUT: return "TIMEOUT";
        case SAMResult::I2P_ERROR: return "I2P_ERROR";
        case SAMResult::INVALID_ID: return "INVALID_ID";
        case SAMResult::ALREADY_ACCEPTING: return "ALREADY_ACCEPTING";
        case SAMResult::SOCKET_ERROR: return "SOCKET_ERROR";
        case SAMResult::CONNECTION_REFUSED: return "CONNECTION_REFUSED";
        case SAMResult::PROTOCOL_ERROR: return "PROTOCOL_ERROR";
        case SAMResult::SESSION_CLOSED: return "SESSION_CLOSED";
        case SAMResult::NOT_CONNECTED: return "NOT_CONNECTED";
        default: return "UNKNOWN";
    }
}

// ============================================================================
// I2PDestination
// ============================================================================

I2PDestination::I2PDestination(const std::string& base64)
    : m_base64(base64) {}

std::string I2PDestination::ToBase32() const {
    if (!m_base32Cache.empty()) {
        return m_base32Cache;
    }

    if (m_base64.empty()) {
        return "";
    }

    // Decode Base64 destination
    std::vector<uint8_t> destBytes = DecodeBase64I2P(m_base64);
    if (destBytes.empty()) {
        return "";
    }

    // Hash with SHA-256
    auto hash = SHA256Hash(destBytes);

    // Encode as Base32 and add .b32.i2p suffix
    m_base32Cache = EncodeBase32(std::vector<uint8_t>(hash.begin(), hash.end()));
    m_base32Cache += ".b32.i2p";

    return m_base32Cache;
}

std::string I2PDestination::ToShortString() const {
    std::string b32 = ToBase32();
    if (b32.size() > 20) {
        return b32.substr(0, 16) + "...";
    }
    return b32;
}

CNetAddr I2PDestination::ToCNetAddr() const {
    CNetAddr addr;
    std::string b32 = ToBase32();

    // Remove .b32.i2p suffix for hash extraction
    const std::string suffix = ".b32.i2p";
    if (b32.size() > suffix.size() &&
        b32.compare(b32.size() - suffix.size(), suffix.size(), suffix) == 0) {
        std::string hashStr = b32.substr(0, b32.size() - suffix.size());
        std::vector<uint8_t> hashBytes = DecodeBase32(hashStr);

        // I2P addresses are 32 bytes (SHA-256 hash)
        if (hashBytes.size() == 32) {
            std::array<uint8_t, 32> arr;
            std::copy(hashBytes.begin(), hashBytes.end(), arr.begin());
            addr.SetI2P(arr);
        }
    }

    return addr;
}

I2PDestination I2PDestination::FromBase32(const std::string& b32addr) {
    I2PDestination dest;

    // This creates a destination from just the Base32 hash
    // The full Base64 destination is not available - this is used
    // for address book entries where we only have the .b32.i2p address
    // The actual connection will need to look up the full destination

    // We don't have the full destination, but we can store a marker
    // that indicates this is a Base32-only destination
    dest.m_base32Cache = b32addr;

    return dest;
}

// ============================================================================
// I2PPrivateKey
// ============================================================================

I2PPrivateKey::I2PPrivateKey(const std::string& base64)
    : m_base64(base64) {}

// ============================================================================
// SAMSession
// ============================================================================

#ifndef _WIN32
// Full I2P implementation for Unix platforms

SAMSession::SAMSession() = default;

SAMSession::~SAMSession() {
    Disconnect();
}

SAMResult SAMSession::Connect(const std::string& host, uint16_t port) {
    std::lock_guard<std::mutex> lock(m_mutex);

    LOG_I2P_DEBUG("I2P: Connecting to SAM router at " + host + ":" + std::to_string(port));

    if (m_connected.load()) {
        Disconnect();
    }

    m_samHost = host;
    m_samPort = port;

    // Resolve SAM router address
    auto samAddr = LookupNumeric(host, port);
    if (!samAddr.IsValid()) {
        m_lastError = SAMResult::CONNECTION_REFUSED;
        m_lastErrorMessage = "Invalid SAM router address: " + host;
        LOG_I2P_ERROR("I2P: " + m_lastErrorMessage);
        return m_lastError;
    }

    // Create socket and connect
    m_controlSocket = std::make_unique<Socket>();
    SocketError err = m_controlSocket->Connect(samAddr);

    if (err == SocketError::IN_PROGRESS) {
        err = m_controlSocket->WaitConnect(i2p::SAM_COMMAND_TIMEOUT);
    }

    if (err != SocketError::SUCCESS) {
        m_controlSocket.reset();
        m_lastError = SAMResult::CONNECTION_REFUSED;
        m_lastErrorMessage = "Failed to connect to SAM router: " + SocketErrorString(err);
        LOG_I2P_ERROR("I2P: " + m_lastErrorMessage);
        return m_lastError;
    }

    // Perform SAM handshake (HELLO)
    SAMResult result = Hello();
    if (result != SAMResult::OK) {
        LOG_I2P_ERROR("I2P: SAM handshake failed");
        m_controlSocket.reset();
        return result;
    }

    m_connected.store(true);
    LOG_I2P_INFO("I2P: Connected to SAM router at " + host + ":" + std::to_string(port));
    return SAMResult::OK;
}

void SAMSession::Disconnect() {
    std::lock_guard<std::mutex> lock(m_mutex);

    m_sessionActive.store(false);
    m_connected.store(false);

    if (m_controlSocket) {
        m_controlSocket->Close();
        m_controlSocket.reset();
    }

    m_sessionId.clear();
}

bool SAMSession::IsConnected() const {
    return m_connected.load();
}

SAMResult SAMSession::Hello() {
    // SAM HELLO handshake
    std::string cmd = "HELLO VERSION MIN=" + std::string(i2p::SAM_VERSION_MIN) +
                      " MAX=" + std::string(i2p::SAM_VERSION_MAX) + "\n";

    SAMResult result = SendCommand(cmd);
    if (result != SAMResult::OK) return result;

    std::string response;
    result = ReadResponse(response);
    if (result != SAMResult::OK) return result;

    // Parse response
    std::string command, subCommand;
    std::unordered_map<std::string, std::string> params;
    if (!ParseSAMResponse(response, command, subCommand, params)) {
        m_lastError = SAMResult::PROTOCOL_ERROR;
        m_lastErrorMessage = "Failed to parse HELLO response";
        return m_lastError;
    }

    if (command != "HELLO" || subCommand != "REPLY") {
        m_lastError = SAMResult::PROTOCOL_ERROR;
        m_lastErrorMessage = "Unexpected response: " + response;
        return m_lastError;
    }

    auto resultIt = params.find("RESULT");
    if (resultIt == params.end() || resultIt->second != "OK") {
        m_lastError = SAMResult::PROTOCOL_ERROR;
        m_lastErrorMessage = "HELLO failed: " + (resultIt != params.end() ? resultIt->second : "unknown");
        return m_lastError;
    }

    return SAMResult::OK;
}

SAMResult SAMSession::CreateSession(const std::string& sessionId, int signatureType) {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_connected.load()) {
        m_lastError = SAMResult::NOT_CONNECTED;
        m_lastErrorMessage = "Not connected to SAM router";
        return m_lastError;
    }

    if (m_sessionActive.load()) {
        m_lastError = SAMResult::DUPLICATED_ID;
        m_lastErrorMessage = "Session already active";
        return m_lastError;
    }

    // Create transient session
    std::ostringstream cmd;
    cmd << "SESSION CREATE"
        << " STYLE=" << i2p::SESSION_STYLE_STREAM
        << " ID=" << sessionId
        << " DESTINATION=TRANSIENT"
        << " SIGNATURE_TYPE=" << signatureType
        << "\n";

    SAMResult result = SendCommand(cmd.str());
    if (result != SAMResult::OK) return result;

    std::string response;
    result = ReadResponse(response);
    if (result != SAMResult::OK) return result;

    // Parse response
    std::string command, subCommand;
    std::unordered_map<std::string, std::string> params;
    if (!ParseSAMResponse(response, command, subCommand, params)) {
        m_lastError = SAMResult::PROTOCOL_ERROR;
        m_lastErrorMessage = "Failed to parse SESSION CREATE response";
        return m_lastError;
    }

    if (command != "SESSION" || subCommand != "STATUS") {
        m_lastError = SAMResult::PROTOCOL_ERROR;
        m_lastErrorMessage = "Unexpected response: " + response;
        return m_lastError;
    }

    auto resultIt = params.find("RESULT");
    if (resultIt == params.end()) {
        m_lastError = SAMResult::PROTOCOL_ERROR;
        m_lastErrorMessage = "Missing RESULT in SESSION STATUS";
        return m_lastError;
    }

    if (resultIt->second != "OK") {
        // Map SAM error to our error codes
        if (resultIt->second == "DUPLICATED_ID") {
            m_lastError = SAMResult::DUPLICATED_ID;
        } else if (resultIt->second == "DUPLICATED_DEST") {
            m_lastError = SAMResult::DUPLICATED_DEST;
        } else if (resultIt->second == "INVALID_KEY") {
            m_lastError = SAMResult::INVALID_KEY;
        } else {
            m_lastError = SAMResult::I2P_ERROR;
        }
        m_lastErrorMessage = "SESSION CREATE failed: " + resultIt->second;
        auto msgIt = params.find("MESSAGE");
        if (msgIt != params.end()) {
            m_lastErrorMessage += " - " + msgIt->second;
        }
        return m_lastError;
    }

    // Extract destination
    auto destIt = params.find("DESTINATION");
    if (destIt != params.end()) {
        m_destination = I2PDestination(destIt->second);
    }

    m_sessionId = sessionId;
    m_sessionActive.store(true);
    m_stats.sessionCreated = std::chrono::steady_clock::now();

    LOG_I2P_INFO("I2P: Session '" + sessionId + "' created, destination: " + m_destination.ToShortString());
    return SAMResult::OK;
}

SAMResult SAMSession::CreateSession(const std::string& sessionId, const I2PPrivateKey& privateKey) {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_connected.load()) {
        m_lastError = SAMResult::NOT_CONNECTED;
        m_lastErrorMessage = "Not connected to SAM router";
        return m_lastError;
    }

    if (m_sessionActive.load()) {
        m_lastError = SAMResult::DUPLICATED_ID;
        m_lastErrorMessage = "Session already active";
        return m_lastError;
    }

    if (!privateKey.IsValid()) {
        m_lastError = SAMResult::INVALID_KEY;
        m_lastErrorMessage = "Invalid private key";
        return m_lastError;
    }

    // Create session with persistent destination
    std::ostringstream cmd;
    cmd << "SESSION CREATE"
        << " STYLE=" << i2p::SESSION_STYLE_STREAM
        << " ID=" << sessionId
        << " DESTINATION=" << privateKey.ToBase64()
        << "\n";

    SAMResult result = SendCommand(cmd.str());
    if (result != SAMResult::OK) return result;

    std::string response;
    result = ReadResponse(response);
    if (result != SAMResult::OK) return result;

    // Parse response
    std::string command, subCommand;
    std::unordered_map<std::string, std::string> params;
    if (!ParseSAMResponse(response, command, subCommand, params)) {
        m_lastError = SAMResult::PROTOCOL_ERROR;
        m_lastErrorMessage = "Failed to parse SESSION CREATE response";
        return m_lastError;
    }

    if (command != "SESSION" || subCommand != "STATUS") {
        m_lastError = SAMResult::PROTOCOL_ERROR;
        m_lastErrorMessage = "Unexpected response: " + response;
        return m_lastError;
    }

    auto resultIt = params.find("RESULT");
    if (resultIt == params.end() || resultIt->second != "OK") {
        if (resultIt != params.end()) {
            if (resultIt->second == "DUPLICATED_ID") {
                m_lastError = SAMResult::DUPLICATED_ID;
            } else if (resultIt->second == "DUPLICATED_DEST") {
                m_lastError = SAMResult::DUPLICATED_DEST;
            } else if (resultIt->second == "INVALID_KEY") {
                m_lastError = SAMResult::INVALID_KEY;
            } else {
                m_lastError = SAMResult::I2P_ERROR;
            }
        } else {
            m_lastError = SAMResult::PROTOCOL_ERROR;
        }
        m_lastErrorMessage = "SESSION CREATE failed";
        return m_lastError;
    }

    // Extract destination
    auto destIt = params.find("DESTINATION");
    if (destIt != params.end()) {
        m_destination = I2PDestination(destIt->second);
    } else {
        // Use the destination from the private key
        m_destination = privateKey.GetDestination();
    }

    m_privateKey = privateKey;
    m_sessionId = sessionId;
    m_sessionActive.store(true);
    m_stats.sessionCreated = std::chrono::steady_clock::now();

    LOG_I2P_INFO("I2P: Session '" + sessionId + "' created with persistent key, destination: " + m_destination.ToShortString());
    return SAMResult::OK;
}

I2PDestination SAMSession::GetDestination() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_destination;
}

I2PPrivateKey SAMSession::GetPrivateKey() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_privateKey;
}

std::string SAMSession::GetSessionId() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_sessionId;
}

bool SAMSession::IsSessionActive() const {
    return m_sessionActive.load();
}

std::unique_ptr<Socket> SAMSession::StreamConnect(const I2PDestination& destination,
                                                   int timeoutMs) {
    std::lock_guard<std::mutex> lock(m_mutex);

    LOG_I2P_DEBUG("I2P: Connecting to " + destination.ToShortString());

    if (!m_sessionActive.load()) {
        m_lastError = SAMResult::SESSION_CLOSED;
        m_lastErrorMessage = "Session not active";
        LOG_I2P_ERROR("I2P: Stream connect failed - session not active");
        return nullptr;
    }

    m_stats.connectAttempts++;

    // Create a new socket for this stream
    auto streamSocket = CreateControlSocket();
    if (!streamSocket) {
        return nullptr;
    }

    // Send STREAM CONNECT command
    std::ostringstream cmd;
    cmd << "STREAM CONNECT"
        << " ID=" << m_sessionId
        << " DESTINATION=" << destination.ToBase64()
        << " SILENT=false"
        << "\n";

    // Send on the stream socket
    size_t bytesSent = 0;
    std::string cmdStr = cmd.str();
    SocketError err = streamSocket->Send(
        reinterpret_cast<const uint8_t*>(cmdStr.data()),
        cmdStr.size(),
        bytesSent);

    if (err != SocketError::SUCCESS || bytesSent != cmdStr.size()) {
        m_lastError = SAMResult::SOCKET_ERROR;
        m_lastErrorMessage = "Failed to send STREAM CONNECT";
        return nullptr;
    }

    // Wait for response with timeout
    if (!streamSocket->WaitReadable(timeoutMs)) {
        m_lastError = SAMResult::TIMEOUT;
        m_lastErrorMessage = "Timeout waiting for STREAM CONNECT response";
        return nullptr;
    }

    // Read response
    std::string response;
    std::array<char, 1024> buffer;
    size_t bytesRead = 0;

    while (true) {
        err = streamSocket->Receive(
            reinterpret_cast<uint8_t*>(buffer.data()),
            buffer.size(),
            bytesRead);

        if (err == SocketError::WOULD_BLOCK) {
            if (!streamSocket->WaitReadable(1000)) {
                break;
            }
            continue;
        }

        if (err != SocketError::SUCCESS || bytesRead == 0) {
            break;
        }

        response.append(buffer.data(), bytesRead);

        // Check if we have a complete response (ends with newline)
        if (!response.empty() && response.back() == '\n') {
            break;
        }
    }

    // Parse response
    std::string command, subCommand;
    std::unordered_map<std::string, std::string> params;
    if (!ParseSAMResponse(response, command, subCommand, params)) {
        m_lastError = SAMResult::PROTOCOL_ERROR;
        m_lastErrorMessage = "Failed to parse STREAM CONNECT response";
        return nullptr;
    }

    if (command != "STREAM" || subCommand != "STATUS") {
        m_lastError = SAMResult::PROTOCOL_ERROR;
        m_lastErrorMessage = "Unexpected response: " + response;
        return nullptr;
    }

    auto resultIt = params.find("RESULT");
    if (resultIt == params.end() || resultIt->second != "OK") {
        if (resultIt != params.end()) {
            if (resultIt->second == "CANT_REACH_PEER") {
                m_lastError = SAMResult::CANT_REACH_PEER;
            } else if (resultIt->second == "PEER_NOT_FOUND") {
                m_lastError = SAMResult::PEER_NOT_FOUND;
            } else if (resultIt->second == "TIMEOUT") {
                m_lastError = SAMResult::TIMEOUT;
            } else {
                m_lastError = SAMResult::I2P_ERROR;
            }
            m_lastErrorMessage = "STREAM CONNECT failed: " + resultIt->second;
        } else {
            m_lastError = SAMResult::PROTOCOL_ERROR;
            m_lastErrorMessage = "Missing RESULT in STREAM STATUS";
        }
        return nullptr;
    }

    m_stats.connectSuccesses++;
    LOG_I2P_DEBUG("I2P: Stream connected to destination");
    return streamSocket;
}

std::unique_ptr<Socket> SAMSession::StreamConnect(const std::string& b32Address, int timeoutMs) {
    // First, look up the full destination
    I2PDestination dest;
    SAMResult result = NamingLookup(b32Address, dest);
    if (result != SAMResult::OK) {
        return nullptr;
    }

    return StreamConnect(dest, timeoutMs);
}

std::unique_ptr<Socket> SAMSession::StreamAccept(int timeoutMs, I2PDestination* peerDest) {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_sessionActive.load()) {
        m_lastError = SAMResult::SESSION_CLOSED;
        m_lastErrorMessage = "Session not active";
        return nullptr;
    }

    m_stats.acceptAttempts++;

    // Create a new socket for accepting
    auto acceptSocket = CreateControlSocket();
    if (!acceptSocket) {
        return nullptr;
    }

    // Send STREAM ACCEPT command
    std::ostringstream cmd;
    cmd << "STREAM ACCEPT"
        << " ID=" << m_sessionId
        << " SILENT=false"
        << "\n";

    size_t bytesSent = 0;
    std::string cmdStr = cmd.str();
    SocketError err = acceptSocket->Send(
        reinterpret_cast<const uint8_t*>(cmdStr.data()),
        cmdStr.size(),
        bytesSent);

    if (err != SocketError::SUCCESS || bytesSent != cmdStr.size()) {
        m_lastError = SAMResult::SOCKET_ERROR;
        m_lastErrorMessage = "Failed to send STREAM ACCEPT";
        return nullptr;
    }

    // Wait for incoming connection with timeout
    int waitTime = timeoutMs > 0 ? timeoutMs : -1;  // -1 = infinite
    if (!acceptSocket->WaitReadable(waitTime)) {
        m_lastError = SAMResult::TIMEOUT;
        m_lastErrorMessage = "Timeout waiting for incoming connection";
        return nullptr;
    }

    // Read response
    std::string response;
    std::array<char, 1024> buffer;
    size_t bytesRead = 0;

    while (true) {
        err = acceptSocket->Receive(
            reinterpret_cast<uint8_t*>(buffer.data()),
            buffer.size(),
            bytesRead);

        if (err == SocketError::WOULD_BLOCK) {
            if (!acceptSocket->WaitReadable(1000)) {
                break;
            }
            continue;
        }

        if (err != SocketError::SUCCESS || bytesRead == 0) {
            break;
        }

        response.append(buffer.data(), bytesRead);

        // Check if we have a complete response (ends with newline)
        if (!response.empty() && response.back() == '\n') {
            break;
        }
    }

    // Parse response
    std::string command, subCommand;
    std::unordered_map<std::string, std::string> params;
    if (!ParseSAMResponse(response, command, subCommand, params)) {
        m_lastError = SAMResult::PROTOCOL_ERROR;
        m_lastErrorMessage = "Failed to parse STREAM ACCEPT response";
        return nullptr;
    }

    if (command != "STREAM" || subCommand != "STATUS") {
        m_lastError = SAMResult::PROTOCOL_ERROR;
        m_lastErrorMessage = "Unexpected response: " + response;
        return nullptr;
    }

    auto resultIt = params.find("RESULT");
    if (resultIt == params.end() || resultIt->second != "OK") {
        if (resultIt != params.end()) {
            if (resultIt->second == "ALREADY_ACCEPTING") {
                m_lastError = SAMResult::ALREADY_ACCEPTING;
            } else if (resultIt->second == "INVALID_ID") {
                m_lastError = SAMResult::INVALID_ID;
            } else {
                m_lastError = SAMResult::I2P_ERROR;
            }
            m_lastErrorMessage = "STREAM ACCEPT failed: " + resultIt->second;
        } else {
            m_lastError = SAMResult::PROTOCOL_ERROR;
            m_lastErrorMessage = "Missing RESULT in STREAM STATUS";
        }
        return nullptr;
    }

    // Extract peer destination if requested
    if (peerDest) {
        auto destIt = params.find("DESTINATION");
        if (destIt != params.end()) {
            *peerDest = I2PDestination(destIt->second);
        }
    }

    m_stats.acceptSuccesses++;
    return acceptSocket;
}

SAMResult SAMSession::NamingLookup(const std::string& name, I2PDestination& dest) {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_connected.load()) {
        m_lastError = SAMResult::NOT_CONNECTED;
        m_lastErrorMessage = "Not connected to SAM router";
        return m_lastError;
    }

    m_stats.lookupAttempts++;

    // Send NAMING LOOKUP command
    std::ostringstream cmd;
    cmd << "NAMING LOOKUP NAME=" << name << "\n";

    SAMResult result = SendCommand(cmd.str());
    if (result != SAMResult::OK) return result;

    std::string response;
    result = ReadResponse(response);
    if (result != SAMResult::OK) return result;

    // Parse response
    std::string command, subCommand;
    std::unordered_map<std::string, std::string> params;
    if (!ParseSAMResponse(response, command, subCommand, params)) {
        m_lastError = SAMResult::PROTOCOL_ERROR;
        m_lastErrorMessage = "Failed to parse NAMING LOOKUP response";
        return m_lastError;
    }

    if (command != "NAMING" || subCommand != "REPLY") {
        m_lastError = SAMResult::PROTOCOL_ERROR;
        m_lastErrorMessage = "Unexpected response: " + response;
        return m_lastError;
    }

    auto resultIt = params.find("RESULT");
    if (resultIt == params.end() || resultIt->second != "OK") {
        if (resultIt != params.end() && resultIt->second == "KEY_NOT_FOUND") {
            m_lastError = SAMResult::KEY_NOT_FOUND;
        } else {
            m_lastError = SAMResult::I2P_ERROR;
        }
        m_lastErrorMessage = "NAMING LOOKUP failed: " +
                             (resultIt != params.end() ? resultIt->second : "unknown");
        return m_lastError;
    }

    // Extract destination
    auto valueIt = params.find("VALUE");
    if (valueIt == params.end()) {
        m_lastError = SAMResult::PROTOCOL_ERROR;
        m_lastErrorMessage = "Missing VALUE in NAMING REPLY";
        return m_lastError;
    }

    dest = I2PDestination(valueIt->second);
    m_stats.lookupSuccesses++;

    return SAMResult::OK;
}

SAMResult SAMSession::LookupMyDestination(I2PDestination& dest) {
    return NamingLookup("ME", dest);
}

SAMResult SAMSession::GenerateDestination(int signatureType,
                                           I2PPrivateKey& privateKey,
                                           I2PDestination& destination) {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_connected.load()) {
        m_lastError = SAMResult::NOT_CONNECTED;
        m_lastErrorMessage = "Not connected to SAM router";
        return m_lastError;
    }

    // Send DEST GENERATE command
    std::ostringstream cmd;
    cmd << "DEST GENERATE SIGNATURE_TYPE=" << signatureType << "\n";

    SAMResult result = SendCommand(cmd.str());
    if (result != SAMResult::OK) return result;

    std::string response;
    result = ReadResponse(response);
    if (result != SAMResult::OK) return result;

    // Parse response
    std::string command, subCommand;
    std::unordered_map<std::string, std::string> params;
    if (!ParseSAMResponse(response, command, subCommand, params)) {
        m_lastError = SAMResult::PROTOCOL_ERROR;
        m_lastErrorMessage = "Failed to parse DEST GENERATE response";
        return m_lastError;
    }

    if (command != "DEST" || subCommand != "REPLY") {
        m_lastError = SAMResult::PROTOCOL_ERROR;
        m_lastErrorMessage = "Unexpected response: " + response;
        return m_lastError;
    }

    // Extract public and private keys
    auto pubIt = params.find("PUB");
    auto privIt = params.find("PRIV");

    if (pubIt == params.end() || privIt == params.end()) {
        m_lastError = SAMResult::PROTOCOL_ERROR;
        m_lastErrorMessage = "Missing PUB or PRIV in DEST REPLY";
        return m_lastError;
    }

    destination = I2PDestination(pubIt->second);
    privateKey = I2PPrivateKey(privIt->second);
    privateKey.SetDestination(destination);

    return SAMResult::OK;
}

SAMSession::Stats SAMSession::GetStats() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_stats;
}

SAMResult SAMSession::SendCommand(const std::string& command) {
    if (!m_controlSocket || !m_controlSocket->IsValid()) {
        m_lastError = SAMResult::NOT_CONNECTED;
        m_lastErrorMessage = "Control socket not connected";
        return m_lastError;
    }

    size_t bytesSent = 0;
    SocketError err = m_controlSocket->Send(
        reinterpret_cast<const uint8_t*>(command.data()),
        command.size(),
        bytesSent);

    if (err != SocketError::SUCCESS || bytesSent != command.size()) {
        m_lastError = SAMResult::SOCKET_ERROR;
        m_lastErrorMessage = "Failed to send command: " + SocketErrorString(err);
        return m_lastError;
    }

    return SAMResult::OK;
}

SAMResult SAMSession::ReadResponse(std::string& response) {
    if (!m_controlSocket || !m_controlSocket->IsValid()) {
        m_lastError = SAMResult::NOT_CONNECTED;
        m_lastErrorMessage = "Control socket not connected";
        return m_lastError;
    }

    response.clear();
    std::array<char, 1024> buffer;

    // Wait for data
    if (!m_controlSocket->WaitReadable(i2p::SAM_COMMAND_TIMEOUT)) {
        m_lastError = SAMResult::TIMEOUT;
        m_lastErrorMessage = "Timeout waiting for SAM response";
        return m_lastError;
    }

    // Read until newline
    while (response.size() < i2p::MAX_SAM_RESPONSE_SIZE) {
        size_t bytesRead = 0;
        SocketError err = m_controlSocket->Receive(
            reinterpret_cast<uint8_t*>(buffer.data()),
            buffer.size(),
            bytesRead);

        if (err == SocketError::WOULD_BLOCK) {
            if (!m_controlSocket->WaitReadable(1000)) {
                break;
            }
            continue;
        }

        if (err != SocketError::SUCCESS) {
            m_lastError = SAMResult::SOCKET_ERROR;
            m_lastErrorMessage = "Error reading response: " + SocketErrorString(err);
            return m_lastError;
        }

        if (bytesRead == 0) {
            m_lastError = SAMResult::SESSION_CLOSED;
            m_lastErrorMessage = "SAM connection closed";
            return m_lastError;
        }

        response.append(buffer.data(), bytesRead);

        // Check for complete response (ends with newline)
        if (!response.empty() && response.back() == '\n') {
            // Remove trailing newline
            response.pop_back();
            break;
        }
    }

    return SAMResult::OK;
}

SAMResult SAMSession::ParseResponse(const std::string& response,
                                     std::unordered_map<std::string, std::string>& params) {
    std::string command, subCommand;
    if (!ParseSAMResponse(response, command, subCommand, params)) {
        m_lastError = SAMResult::PROTOCOL_ERROR;
        m_lastErrorMessage = "Failed to parse response: " + response;
        return m_lastError;
    }
    return SAMResult::OK;
}

std::unique_ptr<Socket> SAMSession::CreateControlSocket() {
    // Resolve SAM router address
    auto samAddr = LookupNumeric(m_samHost, m_samPort);
    if (!samAddr.IsValid()) {
        m_lastError = SAMResult::CONNECTION_REFUSED;
        m_lastErrorMessage = "Invalid SAM router address";
        return nullptr;
    }

    // Create and connect socket
    auto sock = std::make_unique<Socket>();
    SocketError err = sock->Connect(samAddr);

    if (err == SocketError::IN_PROGRESS) {
        err = sock->WaitConnect(i2p::SAM_COMMAND_TIMEOUT);
    }

    if (err != SocketError::SUCCESS) {
        m_lastError = SAMResult::CONNECTION_REFUSED;
        m_lastErrorMessage = "Failed to connect to SAM router";
        return nullptr;
    }

    // Perform HELLO handshake on this socket
    std::string helloCmd = "HELLO VERSION MIN=" + std::string(i2p::SAM_VERSION_MIN) +
                           " MAX=" + std::string(i2p::SAM_VERSION_MAX) + "\n";

    size_t bytesSent = 0;
    err = sock->Send(reinterpret_cast<const uint8_t*>(helloCmd.data()),
                     helloCmd.size(), bytesSent);

    if (err != SocketError::SUCCESS || bytesSent != helloCmd.size()) {
        m_lastError = SAMResult::SOCKET_ERROR;
        m_lastErrorMessage = "Failed to send HELLO on stream socket";
        return nullptr;
    }

    // Read HELLO response
    if (!sock->WaitReadable(i2p::SAM_COMMAND_TIMEOUT)) {
        m_lastError = SAMResult::TIMEOUT;
        m_lastErrorMessage = "Timeout waiting for HELLO response";
        return nullptr;
    }

    std::string response;
    std::array<char, 256> buffer;
    while (response.size() < 256) {
        size_t bytesRead = 0;
        err = sock->Receive(reinterpret_cast<uint8_t*>(buffer.data()),
                           buffer.size(), bytesRead);

        if (err == SocketError::WOULD_BLOCK) {
            if (!sock->WaitReadable(1000)) break;
            continue;
        }
        if (err != SocketError::SUCCESS || bytesRead == 0) break;

        response.append(buffer.data(), bytesRead);
        if (!response.empty() && response.back() == '\n') break;
    }

    // Verify HELLO response
    if (response.find("HELLO REPLY RESULT=OK") == std::string::npos) {
        m_lastError = SAMResult::PROTOCOL_ERROR;
        m_lastErrorMessage = "HELLO failed on stream socket";
        return nullptr;
    }

    return sock;
}

// ============================================================================
// I2PSessionManager
// ============================================================================

I2PSessionManager::I2PSessionManager() = default;

I2PSessionManager::~I2PSessionManager() {
    Stop();
}

bool I2PSessionManager::Initialize(const Config& config) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_config = config;
    return true;
}

bool I2PSessionManager::Start() {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (m_running.load()) return true;

    m_shouldStop.store(false);

    // Create session
    m_session = std::make_unique<SAMSession>();
    SAMResult result = m_session->Connect(m_config.samHost, m_config.samPort);
    if (result != SAMResult::OK) {
        m_session.reset();
        return false;
    }

    // Create session with either persistent or transient destination
    if (m_config.persistentKey.IsValid()) {
        result = m_session->CreateSession(m_config.sessionId, m_config.persistentKey);
    } else {
        result = m_session->CreateSession(m_config.sessionId, m_config.signatureType);
    }

    if (result != SAMResult::OK) {
        m_session.reset();
        return false;
    }

    m_running.store(true);

    // Start accept thread if callback is set
    if (m_config.acceptCallback) {
        m_acceptThread = std::thread(&I2PSessionManager::AcceptLoop, this);
    }

    // Start reconnect thread if auto-reconnect is enabled
    if (m_config.autoReconnect) {
        m_reconnectThread = std::thread(&I2PSessionManager::ReconnectLoop, this);
    }

    return true;
}

void I2PSessionManager::Stop() {
    m_shouldStop.store(true);
    m_running.store(false);

    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_session) {
            m_session->Disconnect();
        }
    }

    if (m_acceptThread.joinable()) {
        m_acceptThread.join();
    }
    if (m_reconnectThread.joinable()) {
        m_reconnectThread.join();
    }

    std::lock_guard<std::mutex> lock(m_mutex);
    m_session.reset();
}

std::unique_ptr<Socket> I2PSessionManager::Connect(const I2PDestination& destination,
                                                    int timeoutMs) {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_session || !m_session->IsSessionActive()) {
        return nullptr;
    }

    return m_session->StreamConnect(destination, timeoutMs);
}

std::unique_ptr<Socket> I2PSessionManager::Connect(const std::string& address, int timeoutMs) {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_session || !m_session->IsSessionActive()) {
        return nullptr;
    }

    return m_session->StreamConnect(address, timeoutMs);
}

I2PDestination I2PSessionManager::GetDestination() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_session) {
        return m_session->GetDestination();
    }
    return I2PDestination();
}

I2PPrivateKey I2PSessionManager::GetPrivateKey() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_session) {
        return m_session->GetPrivateKey();
    }
    return I2PPrivateKey();
}

SAMResult I2PSessionManager::Lookup(const std::string& name, I2PDestination& dest) {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_session || !m_session->IsConnected()) {
        return SAMResult::NOT_CONNECTED;
    }

    return m_session->NamingLookup(name, dest);
}

SAMSession::Stats I2PSessionManager::GetStats() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_session) {
        return m_session->GetStats();
    }
    return SAMSession::Stats();
}

void I2PSessionManager::AcceptLoop() {
    while (!m_shouldStop.load()) {
        std::unique_ptr<Socket> sock;
        I2PDestination peerDest;

        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (!m_session || !m_session->IsSessionActive()) {
                // Wait for session to be recreated
                std::this_thread::sleep_for(std::chrono::milliseconds(1000));
                continue;
            }

            // Accept with 5 second timeout so we can check m_shouldStop
            sock = m_session->StreamAccept(5000, &peerDest);
        }

        if (sock && m_config.acceptCallback) {
            m_config.acceptCallback(std::move(sock), peerDest);
        }
    }
}

void I2PSessionManager::ReconnectLoop() {
    int reconnectAttempts = 0;

    while (!m_shouldStop.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1000));

        if (m_shouldStop.load()) break;

        bool needReconnect = false;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            needReconnect = !m_session || !m_session->IsSessionActive();
        }

        if (needReconnect && reconnectAttempts < m_config.maxReconnectAttempts) {
            std::this_thread::sleep_for(std::chrono::milliseconds(i2p::SAM_RECONNECT_DELAY));

            std::lock_guard<std::mutex> lock(m_mutex);

            // Clean up old session
            if (m_session) {
                m_session->Disconnect();
            }
            m_session = std::make_unique<SAMSession>();

            // Reconnect
            SAMResult result = m_session->Connect(m_config.samHost, m_config.samPort);
            if (result == SAMResult::OK) {
                // Recreate session
                if (m_config.persistentKey.IsValid()) {
                    result = m_session->CreateSession(m_config.sessionId, m_config.persistentKey);
                } else {
                    result = m_session->CreateSession(m_config.sessionId, m_config.signatureType);
                }

                if (result == SAMResult::OK) {
                    reconnectAttempts = 0;  // Reset on success
                    continue;
                }
            }

            reconnectAttempts++;
        }
    }
}

// ============================================================================
// Utility Functions
// ============================================================================

bool IsValidI2PBase32(const std::string& address) {
    // I2P Base32 addresses are 52 characters (256 bits encoded as Base32)
    // Optionally followed by .b32.i2p suffix

    std::string addr = address;

    // Remove .b32.i2p suffix if present
    const std::string suffix = ".b32.i2p";
    if (addr.size() > suffix.size() &&
        addr.compare(addr.size() - suffix.size(), suffix.size(), suffix) == 0) {
        addr = addr.substr(0, addr.size() - suffix.size());
    }

    // Should be exactly 52 characters
    if (addr.size() != 52) {
        return false;
    }

    // All characters should be valid Base32
    for (char c : addr) {
        if (!((c >= 'a' && c <= 'z') || (c >= '2' && c <= '7') ||
              (c >= 'A' && c <= 'Z'))) {
            return false;
        }
    }

    return true;
}

bool IsValidI2PBase64(const std::string& destination) {
    // I2P destinations are at least 516 characters in Base64
    // (387 bytes minimum = 256 pubkey + 128 sigkey + 3 cert)

    if (destination.size() < 516) {
        return false;
    }

    // Check for valid I2P Base64 characters
    for (char c : destination) {
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
              (c >= '0' && c <= '9') || c == '-' || c == '~' || c == '=')) {
            return false;
        }
    }

    return true;
}

CService I2PDestinationToService(const I2PDestination& destination, uint16_t port) {
    CNetAddr addr = destination.ToCNetAddr();
    return CService(addr, port);
}

I2PDestination ServiceToI2PDestination(const CService& service) {
    if (!service.IsI2P()) {
        return I2PDestination();
    }

    // Get the raw address bytes (32-byte hash)
    const auto& addrBytes = service.GetAddrBytes();
    if (addrBytes.size() != 32) {
        return I2PDestination();
    }

    // Convert back to Base32
    std::string base32 = EncodeBase32(addrBytes);
    base32 += ".b32.i2p";

    return I2PDestination::FromBase32(base32);
}

CService GetDefaultSAMAddress() {
    return LookupNumeric(i2p::DEFAULT_SAM_HOST, i2p::DEFAULT_SAM_PORT);
}

#else
// Windows stub implementation - I2P not supported on Windows builds
// Note: I2P support requires SAM router and Unix socket operations

SAMSession::SAMSession() = default;
SAMSession::~SAMSession() {}
SAMResult SAMSession::Connect(const std::string&, uint16_t) { return SAMResult::SOCKET_ERROR; }
void SAMSession::Disconnect() {}
bool SAMSession::IsConnected() const { return false; }
SAMResult SAMSession::CreateSession(const std::string&, int) { return SAMResult::SOCKET_ERROR; }
SAMResult SAMSession::CreateSession(const std::string&, const I2PPrivateKey&) { return SAMResult::SOCKET_ERROR; }
I2PDestination SAMSession::GetDestination() const { return {}; }
I2PPrivateKey SAMSession::GetPrivateKey() const { return {}; }
std::string SAMSession::GetSessionId() const { return {}; }
bool SAMSession::IsSessionActive() const { return false; }
std::unique_ptr<Socket> SAMSession::StreamConnect(const I2PDestination&, int) { return nullptr; }
std::unique_ptr<Socket> SAMSession::StreamConnect(const std::string&, int) { return nullptr; }
std::unique_ptr<Socket> SAMSession::StreamAccept(int, I2PDestination*) { return nullptr; }
SAMResult SAMSession::NamingLookup(const std::string&, I2PDestination&) { return SAMResult::SOCKET_ERROR; }
SAMResult SAMSession::LookupMyDestination(I2PDestination&) { return SAMResult::SOCKET_ERROR; }
SAMResult SAMSession::GenerateDestination(int, I2PPrivateKey&, I2PDestination&) { return SAMResult::SOCKET_ERROR; }
SAMSession::Stats SAMSession::GetStats() const { return {}; }
// Private methods
SAMResult SAMSession::SendCommand(const std::string&) { return SAMResult::SOCKET_ERROR; }
SAMResult SAMSession::ReadResponse(std::string&) { return SAMResult::SOCKET_ERROR; }
SAMResult SAMSession::ParseResponse(const std::string&, std::unordered_map<std::string, std::string>&) { return SAMResult::SOCKET_ERROR; }
SAMResult SAMSession::Hello() { return SAMResult::SOCKET_ERROR; }
std::unique_ptr<Socket> SAMSession::CreateControlSocket() { return nullptr; }

I2PSessionManager::I2PSessionManager() = default;
I2PSessionManager::~I2PSessionManager() {}
bool I2PSessionManager::Initialize(const Config&) { return false; }
bool I2PSessionManager::Start() { return false; }
void I2PSessionManager::Stop() {}
std::unique_ptr<Socket> I2PSessionManager::Connect(const I2PDestination&, int) { return nullptr; }
std::unique_ptr<Socket> I2PSessionManager::Connect(const std::string&, int) { return nullptr; }
I2PDestination I2PSessionManager::GetDestination() const { return {}; }
I2PPrivateKey I2PSessionManager::GetPrivateKey() const { return {}; }
SAMResult I2PSessionManager::Lookup(const std::string&, I2PDestination&) { return SAMResult::SOCKET_ERROR; }
SAMSession::Stats I2PSessionManager::GetStats() const { return {}; }
void I2PSessionManager::AcceptLoop() {}
void I2PSessionManager::ReconnectLoop() {}

bool ValidateI2PDestination(const std::string&) { return false; }
CService I2PDestinationToService(const I2PDestination&, uint16_t) { return {}; }
I2PDestination ServiceToI2PDestination(const CService&) { return {}; }
CService GetDefaultSAMAddress() { return {}; }

#endif // _WIN32

} // namespace net
