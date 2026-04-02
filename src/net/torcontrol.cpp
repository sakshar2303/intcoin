// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <net/torcontrol.h>
#include <util/logging.h>

#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace net {

// ============================================================================
// Constants
// ============================================================================

// SAFECOOKIE authentication constants (from Tor control-spec)
static const std::string SAFECOOKIE_SERVER_TO_CONTROLLER =
    "Tor safe cookie authentication server-to-controller hash";
static const std::string SAFECOOKIE_CONTROLLER_TO_SERVER =
    "Tor safe cookie authentication controller-to-server hash";

// ============================================================================
// Result Codes
// ============================================================================

const char* TorResultString(TorResult result) {
    switch (result) {
        case TorResult::SUCCESS:            return "Success";
        case TorResult::NOT_CONNECTED:      return "Not connected";
        case TorResult::CONNECTION_FAILED:  return "Connection failed";
        case TorResult::AUTH_FAILED:        return "Authentication failed";
        case TorResult::PROTOCOL_ERROR:     return "Protocol error";
        case TorResult::TIMEOUT:            return "Timeout";
        case TorResult::INVALID_RESPONSE:   return "Invalid response";
        case TorResult::SERVICE_CREATE_FAILED: return "Service creation failed";
        case TorResult::SERVICE_DELETE_FAILED: return "Service deletion failed";
        case TorResult::UNSUPPORTED_AUTH:   return "Unsupported authentication method";
        case TorResult::COOKIE_NOT_FOUND:   return "Cookie file not found";
        case TorResult::COOKIE_READ_FAILED: return "Cookie file read failed";
        case TorResult::SAFECOOKIE_MISMATCH: return "SAFECOOKIE hash mismatch";
        case TorResult::ALREADY_CONNECTED:  return "Already connected";
        case TorResult::SHUTDOWN:           return "Shutdown";
        case TorResult::UNKNOWN_ERROR:      return "Unknown error";
        default: return "Unknown";
    }
}

const char* TorEventString(TorEvent event) {
    switch (event) {
        case TorEvent::CIRC:            return "CIRC";
        case TorEvent::STREAM:          return "STREAM";
        case TorEvent::ORCONN:          return "ORCONN";
        case TorEvent::BW:              return "BW";
        case TorEvent::NEWDESC:         return "NEWDESC";
        case TorEvent::ADDRMAP:         return "ADDRMAP";
        case TorEvent::DESCCHANGED:     return "DESCCHANGED";
        case TorEvent::STATUS_GENERAL:  return "STATUS_GENERAL";
        case TorEvent::STATUS_CLIENT:   return "STATUS_CLIENT";
        case TorEvent::STATUS_SERVER:   return "STATUS_SERVER";
        case TorEvent::GUARD:           return "GUARD";
        case TorEvent::NS:              return "NS";
        case TorEvent::HS_DESC:         return "HS_DESC";
        case TorEvent::HS_DESC_CONTENT: return "HS_DESC_CONTENT";
        case TorEvent::NETWORK_LIVENESS: return "NETWORK_LIVENESS";
        default: return "UNKNOWN";
    }
}

// ============================================================================
// Utility Functions
// ============================================================================

std::string HexEncode(const std::vector<uint8_t>& data) {
    return HexEncode(data.data(), data.size());
}

std::string HexEncode(const uint8_t* data, size_t len) {
    static const char hexchars[] = "0123456789ABCDEF";
    std::string result;
    result.reserve(len * 2);
    for (size_t i = 0; i < len; ++i) {
        result.push_back(hexchars[(data[i] >> 4) & 0xF]);
        result.push_back(hexchars[data[i] & 0xF]);
    }
    return result;
}

bool HexDecode(const std::string& hex, std::vector<uint8_t>& data) {
    if (hex.size() % 2 != 0) return false;
    data.clear();
    data.reserve(hex.size() / 2);

    for (size_t i = 0; i < hex.size(); i += 2) {
        int high = 0, low = 0;

        char c = hex[i];
        if (c >= '0' && c <= '9') high = c - '0';
        else if (c >= 'A' && c <= 'F') high = c - 'A' + 10;
        else if (c >= 'a' && c <= 'f') high = c - 'a' + 10;
        else return false;

        c = hex[i + 1];
        if (c >= '0' && c <= '9') low = c - '0';
        else if (c >= 'A' && c <= 'F') low = c - 'A' + 10;
        else if (c >= 'a' && c <= 'f') low = c - 'a' + 10;
        else return false;

        data.push_back(static_cast<uint8_t>((high << 4) | low));
    }
    return true;
}

std::string QuoteString(const std::string& str) {
    std::string result = "\"";
    for (char c : str) {
        if (c == '"' || c == '\\') {
            result += '\\';
        }
        result += c;
    }
    result += '"';
    return result;
}

std::string UnquoteString(const std::string& str) {
    if (str.size() < 2 || str.front() != '"' || str.back() != '"') {
        return str;
    }
    std::string result;
    result.reserve(str.size() - 2);
    bool escaped = false;
    for (size_t i = 1; i < str.size() - 1; ++i) {
        if (escaped) {
            result += str[i];
            escaped = false;
        } else if (str[i] == '\\') {
            escaped = true;
        } else {
            result += str[i];
        }
    }
    return result;
}

std::vector<uint8_t> GenerateRandomBytes(size_t len) {
    std::vector<uint8_t> bytes(len);
    if (RAND_bytes(bytes.data(), static_cast<int>(len)) != 1) {
        // Fallback to less secure random if OpenSSL fails
        for (size_t i = 0; i < len; ++i) {
            bytes[i] = static_cast<uint8_t>(rand() & 0xFF);
        }
    }
    return bytes;
}

std::vector<uint8_t> ComputeHMACSHA256(const std::vector<uint8_t>& key,
                                        const std::vector<uint8_t>& data) {
    std::vector<uint8_t> result(32);
    unsigned int len = 32;

    HMAC(EVP_sha256(),
         key.data(), static_cast<int>(key.size()),
         data.data(), data.size(),
         result.data(), &len);

    return result;
}

std::vector<uint8_t> ComputeSafeCookieServerHash(const std::vector<uint8_t>& cookie,
                                                   const std::vector<uint8_t>& clientNonce,
                                                   const std::vector<uint8_t>& serverNonce) {
    // Data = cookie + clientNonce + serverNonce
    std::vector<uint8_t> data;
    data.reserve(cookie.size() + clientNonce.size() + serverNonce.size());
    data.insert(data.end(), cookie.begin(), cookie.end());
    data.insert(data.end(), clientNonce.begin(), clientNonce.end());
    data.insert(data.end(), serverNonce.begin(), serverNonce.end());

    // Key = "Tor safe cookie authentication server-to-controller hash"
    std::vector<uint8_t> key(SAFECOOKIE_SERVER_TO_CONTROLLER.begin(),
                              SAFECOOKIE_SERVER_TO_CONTROLLER.end());

    return ComputeHMACSHA256(key, data);
}

std::vector<uint8_t> ComputeSafeCookieClientHash(const std::vector<uint8_t>& cookie,
                                                   const std::vector<uint8_t>& clientNonce,
                                                   const std::vector<uint8_t>& serverNonce) {
    // Data = cookie + clientNonce + serverNonce
    std::vector<uint8_t> data;
    data.reserve(cookie.size() + clientNonce.size() + serverNonce.size());
    data.insert(data.end(), cookie.begin(), cookie.end());
    data.insert(data.end(), clientNonce.begin(), clientNonce.end());
    data.insert(data.end(), serverNonce.begin(), serverNonce.end());

    // Key = "Tor safe cookie authentication controller-to-server hash"
    std::vector<uint8_t> key(SAFECOOKIE_CONTROLLER_TO_SERVER.begin(),
                              SAFECOOKIE_CONTROLLER_TO_SERVER.end());

    return ComputeHMACSHA256(key, data);
}

// ============================================================================
// TorReply
// ============================================================================

std::unordered_map<std::string, std::string> TorReply::ParseKeyValue() const {
    std::unordered_map<std::string, std::string> result;

    for (const auto& line : lines) {
        std::string text = line.text;
        size_t pos = 0;

        while (pos < text.size()) {
            // Skip whitespace
            while (pos < text.size() && std::isspace(text[pos])) ++pos;
            if (pos >= text.size()) break;

            // Find key
            size_t keyStart = pos;
            while (pos < text.size() && text[pos] != '=' && !std::isspace(text[pos])) ++pos;
            if (pos >= text.size() || text[pos] != '=') break;

            std::string key = text.substr(keyStart, pos - keyStart);
            ++pos;  // Skip '='

            // Find value
            std::string value;
            if (pos < text.size() && text[pos] == '"') {
                // Quoted value
                ++pos;  // Skip opening quote
                while (pos < text.size()) {
                    if (text[pos] == '\\' && pos + 1 < text.size()) {
                        value += text[pos + 1];
                        pos += 2;
                    } else if (text[pos] == '"') {
                        ++pos;  // Skip closing quote
                        break;
                    } else {
                        value += text[pos];
                        ++pos;
                    }
                }
            } else {
                // Unquoted value
                size_t valueStart = pos;
                while (pos < text.size() && !std::isspace(text[pos])) ++pos;
                value = text.substr(valueStart, pos - valueStart);
            }

            result[key] = value;
        }
    }

    return result;
}

// ============================================================================
// TorControlConnection
// ============================================================================

TorControlConnection::TorControlConnection() = default;

TorControlConnection::~TorControlConnection() {
    Disconnect();
}

TorResult TorControlConnection::Connect(const CService& address, int timeoutMs) {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (m_connected.load()) {
        return TorResult::ALREADY_CONNECTED;
    }

    m_socket = std::make_unique<Socket>();

    SocketOptions opts;
    opts.nonBlocking = true;
    opts.connectTimeout = timeoutMs;

    SocketError err = m_socket->Connect(address, opts);
    if (err == SocketError::IN_PROGRESS) {
        err = m_socket->WaitConnect(timeoutMs);
    }

    if (err != SocketError::SUCCESS) {
        LogNet(logging::Level::WARNING, "Tor control connection failed: " +
               SocketErrorString(err));
        m_socket.reset();
        return TorResult::CONNECTION_FAILED;
    }

    m_connected = true;
    m_recvBuffer.clear();

    LogNet(logging::Level::DBG, "Connected to Tor control port " + address.ToString());

    return TorResult::SUCCESS;
}

void TorControlConnection::Disconnect() {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (m_socket) {
        m_socket->Close();
        m_socket.reset();
    }
    m_connected = false;
    m_recvBuffer.clear();
    m_pendingCallbacks.clear();
}

TorResult TorControlConnection::SendRaw(const std::string& data) {
    if (!m_socket || !m_connected.load()) {
        return TorResult::NOT_CONNECTED;
    }

    // Wait for socket to be writable
    if (!m_socket->WaitWritable(TOR_CONTROL_READ_TIMEOUT)) {
        return TorResult::TIMEOUT;
    }

    size_t totalSent = 0;
    while (totalSent < data.size()) {
        size_t sent = 0;
        SocketError err = m_socket->Send(
            reinterpret_cast<const uint8_t*>(data.data() + totalSent),
            data.size() - totalSent, sent);

        if (err == SocketError::WOULD_BLOCK) {
            if (!m_socket->WaitWritable(TOR_CONTROL_READ_TIMEOUT)) {
                return TorResult::TIMEOUT;
            }
            continue;
        }

        if (err != SocketError::SUCCESS) {
            m_connected = false;
            return TorResult::CONNECTION_FAILED;
        }

        totalSent += sent;
    }

    return TorResult::SUCCESS;
}

TorResult TorControlConnection::SendCommand(const std::string& command, TorReply& reply,
                                             int timeoutMs) {
    std::lock_guard<std::mutex> lock(m_mutex);

    // Send command with CRLF terminator
    std::string fullCommand = command + "\r\n";
    TorResult sendResult = SendRaw(fullCommand);
    if (sendResult != TorResult::SUCCESS) {
        return sendResult;
    }

    LogNet(logging::Level::TRACE, "Tor control TX: " + command);

    // Read reply
    TorResult readResult = ReadReply(reply, timeoutMs);
    if (readResult == TorResult::SUCCESS) {
        LogNet(logging::Level::TRACE, "Tor control RX: " + std::to_string(reply.code) +
               " " + reply.GetFirstLine());
    }

    return readResult;
}

void TorControlConnection::SendCommandAsync(const std::string& command,
                                              TorReplyCallback callback) {
    std::lock_guard<std::mutex> lock(m_mutex);

    std::string fullCommand = command + "\r\n";
    TorResult sendResult = SendRaw(fullCommand);

    if (sendResult != TorResult::SUCCESS) {
        if (callback) {
            callback(sendResult, TorReply{});
        }
        return;
    }

    if (callback) {
        m_pendingCallbacks.push_back(std::move(callback));
    }
}

bool TorControlConnection::ParseReplyLine(const std::string& line, TorReplyLine& parsed) {
    if (line.size() < 4) return false;

    // First 3 chars are status code
    for (int i = 0; i < 3; ++i) {
        if (!std::isdigit(line[i])) return false;
    }
    parsed.code = std::stoi(line.substr(0, 3));

    // 4th char indicates continuation
    parsed.type = line[3];
    if (parsed.type != ' ' && parsed.type != '-' && parsed.type != '+') {
        return false;
    }

    // Rest is text
    parsed.text = (line.size() > 4) ? line.substr(4) : "";

    return true;
}

TorResult TorControlConnection::ReadReply(TorReply& reply, int timeoutMs) {
    reply = TorReply{};

    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);

    while (true) {
        // Check for complete line in buffer
        size_t lineEnd = m_recvBuffer.find("\r\n");
        if (lineEnd != std::string::npos) {
            std::string line = m_recvBuffer.substr(0, lineEnd);
            m_recvBuffer.erase(0, lineEnd + 2);

            TorReplyLine parsed;
            if (!ParseReplyLine(line, parsed)) {
                return TorResult::PROTOCOL_ERROR;
            }

            reply.code = parsed.code;
            reply.lines.push_back(parsed);

            // Handle data blocks (lines starting with '+')
            if (parsed.type == '+') {
                // Read until ".\r\n"
                std::string dataBlock;
                while (true) {
                    lineEnd = m_recvBuffer.find("\r\n");
                    if (lineEnd == std::string::npos) {
                        // Need more data
                        if (std::chrono::steady_clock::now() >= deadline) {
                            return TorResult::TIMEOUT;
                        }
                        if (!m_socket->WaitReadable(100)) continue;

                        uint8_t buf[4096];
                        size_t received = 0;
                        SocketError err = m_socket->Receive(buf, sizeof(buf), received);
                        if (err != SocketError::SUCCESS && err != SocketError::WOULD_BLOCK) {
                            m_connected = false;
                            return TorResult::CONNECTION_FAILED;
                        }
                        if (received > 0) {
                            m_recvBuffer.append(reinterpret_cast<char*>(buf), received);
                        }
                        continue;
                    }

                    std::string dataLine = m_recvBuffer.substr(0, lineEnd);
                    m_recvBuffer.erase(0, lineEnd + 2);

                    if (dataLine == ".") {
                        break;
                    }

                    // Handle dot-stuffing
                    if (dataLine.size() >= 1 && dataLine[0] == '.') {
                        dataLine = dataLine.substr(1);
                    }

                    if (!dataBlock.empty()) dataBlock += "\n";
                    dataBlock += dataLine;
                }
                reply.data = dataBlock;
            }

            // Check if this is the final line
            if (parsed.type == ' ' || parsed.type == '+') {
                return TorResult::SUCCESS;
            }

            // More lines coming (type == '-')
            continue;
        }

        // Need to read more data
        if (std::chrono::steady_clock::now() >= deadline) {
            return TorResult::TIMEOUT;
        }

        if (!m_socket->WaitReadable(100)) {
            continue;
        }

        uint8_t buf[4096];
        size_t received = 0;
        SocketError err = m_socket->Receive(buf, sizeof(buf), received);

        if (err == SocketError::WOULD_BLOCK) {
            continue;
        }

        if (err != SocketError::SUCCESS) {
            m_connected = false;
            return TorResult::CONNECTION_FAILED;
        }

        if (received == 0) {
            m_connected = false;
            return TorResult::CONNECTION_FAILED;
        }

        m_recvBuffer.append(reinterpret_cast<char*>(buf), received);

        if (m_recvBuffer.size() > MAX_CONTROL_MESSAGE_SIZE) {
            return TorResult::PROTOCOL_ERROR;
        }
    }
}

int TorControlConnection::ProcessReplies(int timeoutMs) {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_socket || !m_connected.load()) {
        return -1;
    }

    int processed = 0;

    // Try to read data if socket is readable
    if (m_socket->WaitReadable(timeoutMs)) {
        uint8_t buf[4096];
        size_t received = 0;
        SocketError err = m_socket->Receive(buf, sizeof(buf), received);

        if (err == SocketError::SUCCESS && received > 0) {
            m_recvBuffer.append(reinterpret_cast<char*>(buf), received);
        } else if (err != SocketError::SUCCESS && err != SocketError::WOULD_BLOCK) {
            m_connected = false;
            return -1;
        }
    }

    // Process complete replies
    while (true) {
        size_t lineEnd = m_recvBuffer.find("\r\n");
        if (lineEnd == std::string::npos) break;

        // Check if this is an async event (650)
        if (m_recvBuffer.size() >= 3 && m_recvBuffer.substr(0, 3) == "650") {
            TorReply reply;
            TorResult result = ReadReply(reply, 0);
            if (result == TorResult::SUCCESS) {
                DispatchEvent(reply);
                ++processed;
            }
        } else if (!m_pendingCallbacks.empty()) {
            // Regular reply for pending command
            TorReply reply;
            TorResult result = ReadReply(reply, 0);
            if (result == TorResult::SUCCESS) {
                auto callback = std::move(m_pendingCallbacks.front());
                m_pendingCallbacks.pop_front();
                if (callback) {
                    callback(TorResult::SUCCESS, reply);
                }
                ++processed;
            }
        } else {
            break;
        }
    }

    return processed;
}

void TorControlConnection::DispatchEvent(const TorReply& reply) {
    if (!m_eventCallback) return;

    // Parse event type from reply
    std::string text = reply.GetFirstLine();
    size_t spacePos = text.find(' ');
    std::string eventStr = (spacePos != std::string::npos) ? text.substr(0, spacePos) : text;
    std::string eventData = (spacePos != std::string::npos) ? text.substr(spacePos + 1) : "";

    TorEvent event = TorEvent::STATUS_GENERAL;  // Default
    if (eventStr == "CIRC") event = TorEvent::CIRC;
    else if (eventStr == "STREAM") event = TorEvent::STREAM;
    else if (eventStr == "ORCONN") event = TorEvent::ORCONN;
    else if (eventStr == "BW") event = TorEvent::BW;
    else if (eventStr == "NEWDESC") event = TorEvent::NEWDESC;
    else if (eventStr == "ADDRMAP") event = TorEvent::ADDRMAP;
    else if (eventStr == "DESCCHANGED") event = TorEvent::DESCCHANGED;
    else if (eventStr == "STATUS_GENERAL") event = TorEvent::STATUS_GENERAL;
    else if (eventStr == "STATUS_CLIENT") event = TorEvent::STATUS_CLIENT;
    else if (eventStr == "STATUS_SERVER") event = TorEvent::STATUS_SERVER;
    else if (eventStr == "GUARD") event = TorEvent::GUARD;
    else if (eventStr == "NS") event = TorEvent::NS;
    else if (eventStr == "HS_DESC") event = TorEvent::HS_DESC;
    else if (eventStr == "HS_DESC_CONTENT") event = TorEvent::HS_DESC_CONTENT;
    else if (eventStr == "NETWORK_LIVENESS") event = TorEvent::NETWORK_LIVENESS;

    m_eventCallback(event, eventData);
}

// ============================================================================
// TorController
// ============================================================================

TorController::TorController() = default;

TorController::~TorController() {
    Shutdown();
}

TorResult TorController::Initialize(const TorControllerConfig& config) {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (m_state != TorControlState::DISCONNECTED) {
        return TorResult::ALREADY_CONNECTED;
    }

    m_config = config;
    m_connection = std::make_unique<TorControlConnection>();
    m_shutdownRequested = false;

    if (config.autoConnect) {
        TorResult result = Connect();
        if (result != TorResult::SUCCESS) {
            return result;
        }

        result = Authenticate();
        if (result != TorResult::SUCCESS) {
            Disconnect();
            return result;
        }

        // Subscribe to requested events
        if (!config.subscribeEvents.empty()) {
            result = SubscribeEvents(config.subscribeEvents);
            if (result != TorResult::SUCCESS) {
                LogNet(logging::Level::WARNING, "Failed to subscribe to Tor events");
            }
        }

        SetState(TorControlState::READY);
    }

    return TorResult::SUCCESS;
}

void TorController::Shutdown() {
    m_shutdownRequested = true;

    // Stop reconnection thread
    if (m_reconnectThread.joinable()) {
        m_reconnectThread.join();
    }

    // Remove all hidden services
    RemoveAllHiddenServices();

    // Disconnect
    Disconnect();

    SetState(TorControlState::DISCONNECTED);
}

void TorController::SetState(TorControlState newState) {
    TorControlState oldState = m_state.exchange(newState);
    if (oldState != newState && m_stateCallback) {
        m_stateCallback(oldState, newState);
    }
}

TorResult TorController::Connect() {
    SetState(TorControlState::CONNECTING);

    TorResult result = m_connection->Connect(m_config.controlAddress);
    if (result != TorResult::SUCCESS) {
        SetState(TorControlState::DISCONNECTED);

        if (m_config.autoReconnect && !m_shutdownRequested.load()) {
            StartReconnectThread();
        }
        return result;
    }

    SetState(TorControlState::CONNECTED);
    m_stats.connectedSince = std::chrono::steady_clock::now();
    m_reconnectAttempts = 0;

    return TorResult::SUCCESS;
}

void TorController::Disconnect() {
    if (m_connection) {
        m_connection->Disconnect();
    }
    SetState(TorControlState::DISCONNECTED);
}

TorResult TorController::QueryProtocolInfo() {
    TorReply reply;
    TorResult result = m_connection->SendCommand("PROTOCOLINFO 1", reply);
    if (result != TorResult::SUCCESS) {
        return result;
    }

    if (!reply.IsSuccess()) {
        return TorResult::PROTOCOL_ERROR;
    }

    m_protocolInfo = TorProtocolInfo{};

    // Parse PROTOCOLINFO response
    auto kv = reply.ParseKeyValue();

    // Extract auth methods
    auto authIt = kv.find("METHODS");
    if (authIt != kv.end()) {
        std::string methods = authIt->second;
        if (methods.find("NULL") != std::string::npos) {
            m_protocolInfo.authMethods.push_back(TorAuthMethod::NONE);
        }
        if (methods.find("HASHEDPASSWORD") != std::string::npos) {
            m_protocolInfo.authMethods.push_back(TorAuthMethod::HASHEDPASSWORD);
        }
        if (methods.find("COOKIE") != std::string::npos) {
            m_protocolInfo.authMethods.push_back(TorAuthMethod::COOKIE);
        }
        if (methods.find("SAFECOOKIE") != std::string::npos) {
            m_protocolInfo.authMethods.push_back(TorAuthMethod::SAFECOOKIE);
        }
    }

    // Extract cookie file path
    auto cookieIt = kv.find("COOKIEFILE");
    if (cookieIt != kv.end()) {
        m_protocolInfo.cookieFile = UnquoteString(cookieIt->second);
    }

    // Extract Tor version
    auto versionIt = kv.find("Tor");
    if (versionIt != kv.end()) {
        m_protocolInfo.torVersion = UnquoteString(versionIt->second);
        m_stats.torVersion = m_protocolInfo.torVersion;
    }

    LogNet(logging::Level::DBG, "Tor version: " + m_protocolInfo.torVersion);

    return TorResult::SUCCESS;
}

TorResult TorController::Authenticate() {
    SetState(TorControlState::AUTHENTICATING);

    // Query PROTOCOLINFO first
    TorResult result = QueryProtocolInfo();
    if (result != TorResult::SUCCESS) {
        SetState(TorControlState::CONNECTED);
        return result;
    }

    // Get best auth method
    TorAuthMethod method = m_protocolInfo.GetBestAuthMethod();

    // Try authentication
    switch (method) {
        case TorAuthMethod::SAFECOOKIE:
            result = AuthenticateSafeCookie(
                m_config.cookieFile.empty() ? m_protocolInfo.cookieFile : m_config.cookieFile);
            break;
        case TorAuthMethod::COOKIE:
            result = AuthenticateCookie(
                m_config.cookieFile.empty() ? m_protocolInfo.cookieFile : m_config.cookieFile);
            break;
        case TorAuthMethod::HASHEDPASSWORD:
            result = AuthenticatePassword(m_config.password);
            break;
        case TorAuthMethod::NONE:
            result = AuthenticateNone();
            break;
        default:
            result = TorResult::UNSUPPORTED_AUTH;
    }

    if (result != TorResult::SUCCESS) {
        SetState(TorControlState::CONNECTED);
        return result;
    }

    SetState(TorControlState::AUTHENTICATED);

    return TorResult::SUCCESS;
}

// Security: Validate cookie file path to prevent path traversal attacks
static bool IsValidCookiePath(const std::string& path) {
    // Reject paths with traversal sequences
    if (path.find("..") != std::string::npos) {
        return false;
    }
    // Require absolute paths (after tilde expansion)
    if (path.empty() || (path[0] != '/' && path[0] != '~')) {
#ifdef _WIN32
        // Allow Windows absolute paths (e.g., C:\...)
        if (path.size() < 3 || path[1] != ':' || path[2] != '\\') {
            return false;
        }
#else
        return false;
#endif
    }
    return true;
}

bool TorController::ReadCookieFile(const std::string& path, std::vector<uint8_t>& cookie) {
    // Security: Validate path to prevent path traversal attacks
    // codeql[cpp/path-injection] - Path validation performed below
    if (!IsValidCookiePath(path)) {
        return false;
    }

    // Canonicalize to resolve symlinks and verify path is safe
    std::error_code ec;
    std::filesystem::path canonicalPath = std::filesystem::weakly_canonical(path, ec);
    if (ec) {
        return false;
    }

    // CodeQL cpp/PT: path validated and canonicalized above
    std::ifstream file(canonicalPath, std::ios::binary);
    if (!file.is_open()) {
        return false;
    }

    cookie.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    return cookie.size() == 32;  // Cookie is always 32 bytes
}

std::string TorController::FindCookieFile() {
    // Check configured path first (user-controlled, requires validation)
    if (!m_config.cookieFile.empty()) {
        // Security: Validate user-provided path
        if (IsValidCookiePath(m_config.cookieFile)) {
            std::ifstream f(m_config.cookieFile);
            if (f.good()) return m_config.cookieFile;
        }
    }

    // Check PROTOCOLINFO path (from Tor daemon, requires validation)
    if (!m_protocolInfo.cookieFile.empty()) {
        // Security: Validate Tor-provided path
        if (IsValidCookiePath(m_protocolInfo.cookieFile)) {
            std::ifstream f(m_protocolInfo.cookieFile);
            if (f.good()) return m_protocolInfo.cookieFile;
        }
    }

    // Try common paths (hardcoded, safe after tilde expansion)
    for (size_t i = 0; i < TOR_COOKIE_PATHS_COUNT; ++i) {
        std::string path = TOR_COOKIE_PATHS[i];

        // Expand ~ to home directory
        if (path[0] == '~') {
            const char* home = getenv("HOME");
            if (home) {
                // Security: Validate HOME to prevent path injection
                std::string homeStr(home);
                if (homeStr.find("..") != std::string::npos || homeStr.empty() || homeStr[0] != '/') {
                    continue;  // Skip invalid HOME
                }
                path = homeStr + path.substr(1);
            } else {
                continue;  // Skip paths requiring HOME expansion
            }
        }

        // Security: Validate expanded path before use
        if (!IsValidCookiePath(path)) {
            continue;
        }

        // Canonicalize to resolve any symlinks
        std::error_code ec;
        std::filesystem::path canonicalPath = std::filesystem::weakly_canonical(path, ec);
        if (ec) {
            continue;  // Skip invalid paths
        }

        // CodeQL cpp/PT: path validated - no "..", absolute, and canonicalized above
        std::ifstream f(canonicalPath);
        if (f.good()) return canonicalPath.string();
    }

    return "";
}

TorResult TorController::AuthenticateSafeCookie(const std::string& cookieFile) {
    // Read cookie
    std::string path = cookieFile.empty() ? FindCookieFile() : cookieFile;
    if (path.empty()) {
        return TorResult::COOKIE_NOT_FOUND;
    }

    std::vector<uint8_t> cookie;
    if (!ReadCookieFile(path, cookie)) {
        return TorResult::COOKIE_READ_FAILED;
    }

    // Generate client nonce (32 bytes)
    std::vector<uint8_t> clientNonce = GenerateRandomBytes(32);

    // Send AUTHCHALLENGE
    TorReply reply;
    std::string cmd = "AUTHCHALLENGE SAFECOOKIE " + HexEncode(clientNonce);
    TorResult result = m_connection->SendCommand(cmd, reply);
    if (result != TorResult::SUCCESS) {
        return result;
    }

    if (!reply.IsSuccess()) {
        return TorResult::AUTH_FAILED;
    }

    // Parse server response
    auto kv = reply.ParseKeyValue();
    auto serverHashIt = kv.find("SERVERHASH");
    auto serverNonceIt = kv.find("SERVERNONCE");

    if (serverHashIt == kv.end() || serverNonceIt == kv.end()) {
        return TorResult::INVALID_RESPONSE;
    }

    std::vector<uint8_t> serverHash, serverNonce;
    if (!HexDecode(serverHashIt->second, serverHash) ||
        !HexDecode(serverNonceIt->second, serverNonce)) {
        return TorResult::INVALID_RESPONSE;
    }

    // Verify server hash
    std::vector<uint8_t> expectedServerHash =
        ComputeSafeCookieServerHash(cookie, clientNonce, serverNonce);
    if (serverHash != expectedServerHash) {
        LogNet(logging::Level::WARNING, "SAFECOOKIE server hash mismatch - possible MITM attack");
        return TorResult::SAFECOOKIE_MISMATCH;
    }

    // Compute client hash and send AUTHENTICATE
    std::vector<uint8_t> clientHash =
        ComputeSafeCookieClientHash(cookie, clientNonce, serverNonce);

    cmd = "AUTHENTICATE " + HexEncode(clientHash);
    result = m_connection->SendCommand(cmd, reply);
    if (result != TorResult::SUCCESS) {
        return result;
    }

    if (!reply.IsSuccess()) {
        return TorResult::AUTH_FAILED;
    }

    LogNet(logging::Level::INFO, "Authenticated with Tor using SAFECOOKIE");
    return TorResult::SUCCESS;
}

TorResult TorController::AuthenticateCookie(const std::string& cookieFile) {
    std::string path = cookieFile.empty() ? FindCookieFile() : cookieFile;
    if (path.empty()) {
        return TorResult::COOKIE_NOT_FOUND;
    }

    std::vector<uint8_t> cookie;
    if (!ReadCookieFile(path, cookie)) {
        return TorResult::COOKIE_READ_FAILED;
    }

    TorReply reply;
    std::string cmd = "AUTHENTICATE " + HexEncode(cookie);
    TorResult result = m_connection->SendCommand(cmd, reply);
    if (result != TorResult::SUCCESS) {
        return result;
    }

    if (!reply.IsSuccess()) {
        return TorResult::AUTH_FAILED;
    }

    LogNet(logging::Level::INFO, "Authenticated with Tor using COOKIE");
    return TorResult::SUCCESS;
}

TorResult TorController::AuthenticatePassword(const std::string& password) {
    TorReply reply;
    std::string cmd = "AUTHENTICATE " + QuoteString(password);
    TorResult result = m_connection->SendCommand(cmd, reply);
    if (result != TorResult::SUCCESS) {
        return result;
    }

    if (!reply.IsSuccess()) {
        return TorResult::AUTH_FAILED;
    }

    LogNet(logging::Level::INFO, "Authenticated with Tor using password");
    return TorResult::SUCCESS;
}

TorResult TorController::AuthenticateNone() {
    TorReply reply;
    TorResult result = m_connection->SendCommand("AUTHENTICATE", reply);
    if (result != TorResult::SUCCESS) {
        return result;
    }

    if (!reply.IsSuccess()) {
        return TorResult::AUTH_FAILED;
    }

    LogNet(logging::Level::INFO, "Authenticated with Tor (no auth required)");
    return TorResult::SUCCESS;
}

std::string TorController::BuildAddOnionCommand(const OnionServiceConfig& config) {
    std::ostringstream cmd;
    cmd << "ADD_ONION ";

    // Key specification
    if (config.privateKey.empty()) {
        // Generate new key
        switch (config.keyType) {
            case OnionKeyType::ED25519_V3:
                cmd << "NEW:ED25519-V3";
                break;
            case OnionKeyType::RSA1024:
                cmd << "NEW:RSA1024";
                break;
            case OnionKeyType::BEST:
            default:
                cmd << "NEW:BEST";
                break;
        }
    } else {
        // Use existing key
        cmd << config.privateKey;
    }

    // Flags
    std::vector<std::string> flags;
    if (config.discardKey) flags.push_back("DiscardPK");
    if (config.detach) flags.push_back("Detach");
    if (config.nonAnonymous) flags.push_back("NonAnonymous");

    if (!flags.empty()) {
        cmd << " Flags=";
        for (size_t i = 0; i < flags.size(); ++i) {
            if (i > 0) cmd << ",";
            cmd << flags[i];
        }
    }

    // Max streams
    if (config.maxStreams > 0) {
        cmd << " MaxStreams=" << config.maxStreams;
    }
    if (config.maxStreamsCloseCircuit > 0) {
        cmd << " MaxStreamsCloseCircuit=" << config.maxStreamsCloseCircuit;
    }

    // Port mappings
    for (const auto& port : config.ports) {
        cmd << " Port=" << port.virtualPort << "," << port.target;
    }

    return cmd.str();
}

bool TorController::ParseAddOnionResponse(const TorReply& reply, OnionService& service) {
    auto kv = reply.ParseKeyValue();

    // Service ID is required
    auto idIt = kv.find("ServiceID");
    if (idIt == kv.end()) {
        return false;
    }
    service.serviceId = idIt->second;

    // Private key (optional)
    auto keyIt = kv.find("PrivateKey");
    if (keyIt != kv.end()) {
        service.privateKey = keyIt->second;

        // Determine key type from prefix
        if (service.privateKey.find("ED25519-V3:") == 0) {
            service.keyType = OnionKeyType::ED25519_V3;
        } else if (service.privateKey.find("RSA1024:") == 0) {
            service.keyType = OnionKeyType::RSA1024;
        }
    }

    service.createdAt = std::chrono::steady_clock::now();

    return true;
}

TorResult TorController::CreateHiddenService(const OnionServiceConfig& config,
                                               OnionService& service) {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!IsReady()) {
        return TorResult::NOT_CONNECTED;
    }

    std::string cmd = BuildAddOnionCommand(config);

    TorReply reply;
    TorResult result = m_connection->SendCommand(cmd, reply);
    ++m_stats.commandsSent;

    if (result != TorResult::SUCCESS) {
        return result;
    }

    ++m_stats.repliesReceived;

    if (!reply.IsSuccess()) {
        LogNet(logging::Level::ERR, "ADD_ONION failed: " + reply.GetAllText());
        return TorResult::SERVICE_CREATE_FAILED;
    }

    if (!ParseAddOnionResponse(reply, service)) {
        return TorResult::INVALID_RESPONSE;
    }

    service.ports = config.ports;

    // Store for reconnection
    m_services.push_back(service);

    LogNet(logging::Level::INFO, "Created hidden service: " + service.GetAddress());

    // Notify callback
    if (m_serviceCallback) {
        m_serviceCallback(service);
    }

    return TorResult::SUCCESS;
}

TorResult TorController::RemoveHiddenService(const std::string& serviceId) {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!IsReady()) {
        return TorResult::NOT_CONNECTED;
    }

    TorReply reply;
    TorResult result = m_connection->SendCommand("DEL_ONION " + serviceId, reply);
    ++m_stats.commandsSent;

    if (result != TorResult::SUCCESS) {
        return result;
    }

    ++m_stats.repliesReceived;

    if (!reply.IsSuccess()) {
        return TorResult::SERVICE_DELETE_FAILED;
    }

    // Remove from our list
    m_services.erase(
        std::remove_if(m_services.begin(), m_services.end(),
                       [&](const OnionService& s) { return s.serviceId == serviceId; }),
        m_services.end());

    LogNet(logging::Level::INFO, "Removed hidden service: " + serviceId);

    return TorResult::SUCCESS;
}

void TorController::RemoveAllHiddenServices() {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_connection || !m_connection->IsConnected()) {
        m_services.clear();
        return;
    }

    for (const auto& service : m_services) {
        TorReply reply;
        m_connection->SendCommand("DEL_ONION " + service.serviceId, reply);
    }

    m_services.clear();
}

std::vector<OnionService> TorController::GetHiddenServices() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_services;
}

TorResult TorController::GetInfo(const std::string& key, std::string& value) {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!IsReady()) {
        return TorResult::NOT_CONNECTED;
    }

    TorReply reply;
    TorResult result = m_connection->SendCommand("GETINFO " + key, reply);
    ++m_stats.commandsSent;

    if (result != TorResult::SUCCESS) {
        return result;
    }

    ++m_stats.repliesReceived;

    if (!reply.IsSuccess()) {
        return TorResult::INVALID_RESPONSE;
    }

    // Parse response: key=value
    std::string text = reply.GetFirstLine();
    size_t eqPos = text.find('=');
    if (eqPos != std::string::npos) {
        value = text.substr(eqPos + 1);
    } else {
        value = reply.data.empty() ? text : reply.data;
    }

    return TorResult::SUCCESS;
}

bool TorController::IsCircuitEstablished() {
    std::string value;
    if (GetInfo("status/circuit-established", value) != TorResult::SUCCESS) {
        return false;
    }
    return value == "1";
}

std::optional<uint16_t> TorController::GetSocksPort() {
    std::string value;
    if (GetInfo("net/listeners/socks", value) != TorResult::SUCCESS) {
        return std::nullopt;
    }

    // Parse format like "127.0.0.1:9050"
    size_t colonPos = value.rfind(':');
    if (colonPos == std::string::npos) {
        return std::nullopt;
    }

    try {
        return static_cast<uint16_t>(std::stoi(value.substr(colonPos + 1)));
    } catch (...) {
        return std::nullopt;
    }
}

bool TorController::IsNetworkLive() {
    std::string value;
    if (GetInfo("network-liveness", value) != TorResult::SUCCESS) {
        return false;
    }
    return value == "up";
}

TorResult TorController::SubscribeEvents(const std::vector<TorEvent>& events) {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!IsReady() && m_state != TorControlState::AUTHENTICATED) {
        return TorResult::NOT_CONNECTED;
    }

    if (events.empty()) {
        return TorResult::SUCCESS;
    }

    std::ostringstream cmd;
    cmd << "SETEVENTS";
    for (const auto& event : events) {
        cmd << " " << TorEventString(event);
    }

    TorReply reply;
    TorResult result = m_connection->SendCommand(cmd.str(), reply);
    if (result != TorResult::SUCCESS) {
        return result;
    }

    if (!reply.IsSuccess()) {
        return TorResult::PROTOCOL_ERROR;
    }

    return TorResult::SUCCESS;
}

void TorController::ProcessEvents() {
    if (m_connection) {
        int processed = m_connection->ProcessReplies(10);
        if (processed > 0) {
            m_stats.eventsReceived += processed;
        } else if (processed < 0) {
            // Connection lost
            if (m_config.autoReconnect && !m_shutdownRequested.load()) {
                StartReconnectThread();
            }
        }
    }
}

void TorController::SetEventCallback(TorEventCallback callback) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_eventCallback = callback;
    if (m_connection) {
        m_connection->SetEventCallback(callback);
    }
}

void TorController::StartReconnectThread() {
    if (m_reconnectThread.joinable()) {
        return;  // Already running
    }

    SetState(TorControlState::RECONNECTING);
    m_reconnectThread = std::thread(&TorController::ReconnectLoop, this);
}

void TorController::ReconnectLoop() {
    while (!m_shutdownRequested.load() &&
           m_reconnectAttempts < m_config.maxReconnectAttempts) {

        ++m_reconnectAttempts;
        ++m_stats.reconnectAttempts;

        LogNet(logging::Level::INFO, "Reconnecting to Tor (attempt " +
               std::to_string(m_reconnectAttempts) + "/" +
               std::to_string(m_config.maxReconnectAttempts) + ")");

        // Wait before reconnecting
        std::this_thread::sleep_for(std::chrono::milliseconds(m_config.reconnectDelayMs));

        if (m_shutdownRequested.load()) break;

        // Try to reconnect
        TorResult result = Connect();
        if (result != TorResult::SUCCESS) {
            continue;
        }

        result = Authenticate();
        if (result != TorResult::SUCCESS) {
            Disconnect();
            continue;
        }

        // Re-subscribe to events
        if (!m_config.subscribeEvents.empty()) {
            SubscribeEvents(m_config.subscribeEvents);
        }

        // Re-establish hidden services
        result = ReestablishServices();
        if (result != TorResult::SUCCESS) {
            LogNet(logging::Level::WARNING, "Failed to re-establish some hidden services");
        }

        SetState(TorControlState::READY);
        m_reconnectAttempts = 0;

        LogNet(logging::Level::INFO, "Reconnected to Tor successfully");
        return;
    }

    if (!m_shutdownRequested.load()) {
        LogNet(logging::Level::ERR, "Failed to reconnect to Tor after " +
               std::to_string(m_config.maxReconnectAttempts) + " attempts");
        SetState(TorControlState::DISCONNECTED);
    }
}

TorResult TorController::ReestablishServices() {
    // Copy services to re-create
    std::vector<OnionService> servicesToRestore;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        servicesToRestore = m_services;
        m_services.clear();
    }

    TorResult lastError = TorResult::SUCCESS;

    for (const auto& oldService : servicesToRestore) {
        OnionServiceConfig config;
        config.keyType = oldService.keyType;
        config.privateKey = oldService.privateKey;
        config.ports = oldService.ports;

        OnionService newService;
        TorResult result = CreateHiddenService(config, newService);
        if (result != TorResult::SUCCESS) {
            LogNet(logging::Level::ERR, "Failed to re-establish service: " +
                   oldService.serviceId);
            lastError = result;
        } else if (newService.serviceId != oldService.serviceId) {
            LogNet(logging::Level::WARNING, "Service ID changed after reconnect: " +
                   oldService.serviceId + " -> " + newService.serviceId);
        }
    }

    return lastError;
}

// ============================================================================
// Global Utility Functions
// ============================================================================

bool IsTorAvailable(const CService& controlAddr) {
    Socket sock;
    SocketOptions opts;
    opts.connectTimeout = 2000;

    if (sock.Connect(controlAddr, opts) == SocketError::IN_PROGRESS) {
        if (sock.WaitConnect(2000) != SocketError::SUCCESS) {
            return false;
        }
    } else if (!sock.IsConnected()) {
        return false;
    }

    // Try to send PROTOCOLINFO
    std::string cmd = "PROTOCOLINFO 1\r\n";
    size_t sent = 0;
    if (sock.Send(reinterpret_cast<const uint8_t*>(cmd.data()), cmd.size(), sent)
        != SocketError::SUCCESS) {
        return false;
    }

    // Wait for response
    if (!sock.WaitReadable(2000)) {
        return false;
    }

    uint8_t buf[1024];
    size_t received = 0;
    if (sock.Receive(buf, sizeof(buf), received) != SocketError::SUCCESS) {
        return false;
    }

    // Check for valid response
    std::string response(reinterpret_cast<char*>(buf), received);
    return response.find("250") != std::string::npos;
}

std::string GetTorVersion(const CService& controlAddr) {
    TorController controller;
    TorControllerConfig config;
    config.controlAddress = controlAddr;
    config.autoConnect = true;

    if (controller.Initialize(config) != TorResult::SUCCESS) {
        return "";
    }

    return controller.GetTorVersion();
}

} // namespace net
