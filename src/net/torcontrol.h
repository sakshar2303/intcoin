// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_NET_TORCONTROL_H
#define INTCOIN_NET_TORCONTROL_H

#include <net/socket.h>
#include <net/netaddress.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace net {

// ============================================================================
// Constants
// ============================================================================

/** Default Tor control port */
constexpr uint16_t DEFAULT_TOR_CONTROL_PORT = 9051;

/** Default Tor SOCKS port */
constexpr uint16_t DEFAULT_TOR_SOCKS_PORT = 9050;

/** Maximum control message size (64KB) */
constexpr size_t MAX_CONTROL_MESSAGE_SIZE = 65536;

/** Connection timeout for control port (ms) */
constexpr int TOR_CONTROL_CONNECT_TIMEOUT = 10000;

/** Read timeout for control replies (ms) */
constexpr int TOR_CONTROL_READ_TIMEOUT = 30000;

/** Reconnection delay after disconnect (ms) */
constexpr int TOR_RECONNECT_DELAY = 5000;

/** Maximum reconnection attempts before giving up */
constexpr int TOR_MAX_RECONNECT_ATTEMPTS = 10;

// Common cookie auth file paths
#ifdef _WIN32
constexpr const char* TOR_COOKIE_PATHS[] = {
    "C:\\Users\\<user>\\AppData\\Roaming\\tor\\control_auth_cookie",
    "C:\\ProgramData\\tor\\control_auth_cookie",
};
#else
constexpr const char* TOR_COOKIE_PATHS[] = {
    "/var/run/tor/control.authcookie",
    "/var/lib/tor/control_auth_cookie",
    "/run/tor/control.authcookie",
    "~/.tor/control_auth_cookie",
};
#endif
constexpr size_t TOR_COOKIE_PATHS_COUNT = sizeof(TOR_COOKIE_PATHS) / sizeof(TOR_COOKIE_PATHS[0]);

// ============================================================================
// Tor Control Result Codes
// ============================================================================

enum class TorResult {
    SUCCESS = 0,
    NOT_CONNECTED,
    CONNECTION_FAILED,
    AUTH_FAILED,
    PROTOCOL_ERROR,
    TIMEOUT,
    INVALID_RESPONSE,
    SERVICE_CREATE_FAILED,
    SERVICE_DELETE_FAILED,
    UNSUPPORTED_AUTH,
    COOKIE_NOT_FOUND,
    COOKIE_READ_FAILED,
    SAFECOOKIE_MISMATCH,
    ALREADY_CONNECTED,
    SHUTDOWN,
    UNKNOWN_ERROR
};

/**
 * Convert TorResult to string.
 */
const char* TorResultString(TorResult result);

// ============================================================================
// Tor Authentication Methods
// ============================================================================

enum class TorAuthMethod {
    NONE,           // No authentication required (NULL)
    HASHEDPASSWORD, // Password authentication
    COOKIE,         // Cookie file authentication
    SAFECOOKIE      // Safe cookie authentication (preferred)
};

/**
 * Authentication method priority (higher = preferred).
 */
inline int AuthMethodPriority(TorAuthMethod method) {
    switch (method) {
        case TorAuthMethod::SAFECOOKIE:      return 4;
        case TorAuthMethod::COOKIE:          return 3;
        case TorAuthMethod::HASHEDPASSWORD:  return 2;
        case TorAuthMethod::NONE:            return 1;
        default: return 0;
    }
}

// ============================================================================
// Tor Control Protocol Info
// ============================================================================

/**
 * Information from PROTOCOLINFO response.
 */
struct TorProtocolInfo {
    int protocolVersion{0};
    std::vector<TorAuthMethod> authMethods;
    std::string cookieFile;
    std::string torVersion;

    /**
     * Get best authentication method.
     */
    TorAuthMethod GetBestAuthMethod() const {
        TorAuthMethod best = TorAuthMethod::NONE;
        for (auto method : authMethods) {
            if (AuthMethodPriority(method) > AuthMethodPriority(best)) {
                best = method;
            }
        }
        return best;
    }

    /**
     * Check if a specific auth method is supported.
     */
    bool SupportsAuth(TorAuthMethod method) const {
        for (auto m : authMethods) {
            if (m == method) return true;
        }
        return false;
    }
};

// ============================================================================
// Hidden Service Configuration
// ============================================================================

/**
 * Onion service key type.
 */
enum class OnionKeyType {
    ED25519_V3,     // v3 onion (56 chars) - current standard
    RSA1024,        // v2 onion (16 chars) - deprecated
    BEST            // Let Tor choose best available
};

/**
 * Port mapping for hidden service.
 */
struct OnionPortMapping {
    uint16_t virtualPort;   // Port exposed on .onion address
    std::string target;     // Target address (e.g., "127.0.0.1:2210")

    OnionPortMapping() = default;
    OnionPortMapping(uint16_t vport, const std::string& tgt)
        : virtualPort(vport), target(tgt) {}
    OnionPortMapping(uint16_t vport, uint16_t targetPort)
        : virtualPort(vport), target("127.0.0.1:" + std::to_string(targetPort)) {}
};

/**
 * Hidden service configuration for ADD_ONION.
 */
struct OnionServiceConfig {
    OnionKeyType keyType{OnionKeyType::ED25519_V3};
    std::string privateKey;     // Empty = generate new
    std::vector<OnionPortMapping> ports;
    bool discardKey{false};     // Don't return generated key
    bool detach{false};         // Service persists after control connection closes
    bool nonAnonymous{false};   // Non-anonymous mode (faster but less private)
    int maxStreams{0};          // Max concurrent streams (0 = unlimited)
    int maxStreamsCloseCircuit{0}; // Close circuit when limit reached
};

/**
 * Created hidden service info.
 */
struct OnionService {
    std::string serviceId;      // .onion address (without .onion suffix)
    std::string privateKey;     // Private key (if not discarded)
    OnionKeyType keyType{OnionKeyType::ED25519_V3};
    std::vector<OnionPortMapping> ports;
    std::chrono::steady_clock::time_point createdAt;

    /**
     * Get full .onion address.
     */
    std::string GetAddress() const {
        return serviceId + ".onion";
    }
};

// ============================================================================
// Tor Control Reply
// ============================================================================

/**
 * Single line in a Tor control reply.
 */
struct TorReplyLine {
    int code{0};            // 3-digit status code
    char type{' '};         // ' ' = final, '-' = more lines, '+' = data follows
    std::string text;       // Reply text
};

/**
 * Complete Tor control reply (may span multiple lines).
 */
struct TorReply {
    int code{0};                        // Status code
    std::vector<TorReplyLine> lines;    // All reply lines
    std::string data;                   // Concatenated data lines

    bool IsSuccess() const { return code >= 200 && code < 300; }
    bool IsError() const { return code >= 400; }

    /**
     * Get first line text.
     */
    std::string GetFirstLine() const {
        return lines.empty() ? "" : lines[0].text;
    }

    /**
     * Get all text lines concatenated.
     */
    std::string GetAllText() const {
        std::string result;
        for (const auto& line : lines) {
            if (!result.empty()) result += "\n";
            result += line.text;
        }
        return result;
    }

    /**
     * Parse key=value pairs from reply text.
     */
    std::unordered_map<std::string, std::string> ParseKeyValue() const;
};

// ============================================================================
// Tor Control Event Types
// ============================================================================

enum class TorEvent {
    CIRC,           // Circuit status changed
    STREAM,         // Stream status changed
    ORCONN,         // OR connection status changed
    BW,             // Bandwidth used
    NEWDESC,        // New server descriptors
    ADDRMAP,        // Address mappings changed
    DESCCHANGED,    // Server descriptor changed
    STATUS_GENERAL, // General status event
    STATUS_CLIENT,  // Client status event
    STATUS_SERVER,  // Server status event
    GUARD,          // Guard status changed
    NS,             // Network status changed
    HS_DESC,        // Hidden service descriptor event
    HS_DESC_CONTENT,// Hidden service descriptor content
    NETWORK_LIVENESS,// Network liveness changed
};

/**
 * Convert TorEvent to string for SETEVENTS.
 */
const char* TorEventString(TorEvent event);

// ============================================================================
// Tor Control Connection
// ============================================================================

/**
 * Callback for async replies.
 */
using TorReplyCallback = std::function<void(TorResult, const TorReply&)>;

/**
 * Callback for async events.
 */
using TorEventCallback = std::function<void(TorEvent, const std::string&)>;

/**
 * Low-level Tor control connection handler.
 *
 * Handles the TCP connection to Tor's control port and provides
 * async command/reply handling with proper continuation line support.
 */
class TorControlConnection {
public:
    TorControlConnection();
    ~TorControlConnection();

    // Non-copyable
    TorControlConnection(const TorControlConnection&) = delete;
    TorControlConnection& operator=(const TorControlConnection&) = delete;

    /**
     * Connect to Tor control port.
     *
     * @param address  Control port address (default 127.0.0.1:9051)
     * @param timeoutMs  Connection timeout
     * @return SUCCESS or error
     */
    TorResult Connect(const CService& address, int timeoutMs = TOR_CONTROL_CONNECT_TIMEOUT);

    /**
     * Disconnect from control port.
     */
    void Disconnect();

    /**
     * Check if connected.
     */
    bool IsConnected() const { return m_connected.load(); }

    /**
     * Send a command and wait for reply (synchronous).
     *
     * @param command  Command string (without CRLF)
     * @param reply    Output reply
     * @param timeoutMs  Read timeout
     * @return SUCCESS or error
     */
    TorResult SendCommand(const std::string& command, TorReply& reply,
                          int timeoutMs = TOR_CONTROL_READ_TIMEOUT);

    /**
     * Send a command asynchronously.
     *
     * @param command  Command string
     * @param callback  Callback for reply
     */
    void SendCommandAsync(const std::string& command, TorReplyCallback callback);

    /**
     * Process pending async replies.
     * Call this periodically or when socket is readable.
     *
     * @param timeoutMs  Read timeout
     * @return Number of replies/events processed, -1 on error
     */
    int ProcessReplies(int timeoutMs = 100);

    /**
     * Set event callback.
     */
    void SetEventCallback(TorEventCallback callback) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_eventCallback = std::move(callback);
    }

    /**
     * Get socket handle for external polling.
     */
    SocketHandle GetSocketHandle() const {
        return m_socket ? m_socket->GetHandle() : INVALID_SOCKET_HANDLE;
    }

private:
    std::unique_ptr<Socket> m_socket;
    std::atomic<bool> m_connected{false};

    // Receive buffer for partial reads
    std::string m_recvBuffer;

    // Pending async commands
    std::deque<TorReplyCallback> m_pendingCallbacks;

    // Event callback
    TorEventCallback m_eventCallback;

    // Thread safety
    mutable std::mutex m_mutex;

    /**
     * Send raw data to control port.
     */
    TorResult SendRaw(const std::string& data);

    /**
     * Read a complete reply from buffer or socket.
     */
    TorResult ReadReply(TorReply& reply, int timeoutMs);

    /**
     * Parse a single reply line.
     */
    bool ParseReplyLine(const std::string& line, TorReplyLine& parsed);

    /**
     * Dispatch event to callback.
     */
    void DispatchEvent(const TorReply& reply);
};

// ============================================================================
// Tor Controller
// ============================================================================

/**
 * Tor control state.
 */
enum class TorControlState {
    DISCONNECTED,
    CONNECTING,
    CONNECTED,
    AUTHENTICATING,
    AUTHENTICATED,
    READY,
    RECONNECTING,
    SHUTDOWN
};

/**
 * Tor controller configuration.
 */
struct TorControllerConfig {
    CService controlAddress{CService("127.0.0.1", DEFAULT_TOR_CONTROL_PORT)};
    std::string password;           // For HASHEDPASSWORD auth
    std::string cookieFile;         // Explicit cookie file path
    bool autoConnect{true};         // Connect on Initialize()
    bool autoReconnect{true};       // Reconnect on disconnect
    int reconnectDelayMs{TOR_RECONNECT_DELAY};
    int maxReconnectAttempts{TOR_MAX_RECONNECT_ATTEMPTS};
    std::vector<TorEvent> subscribeEvents;  // Events to subscribe to
};

/**
 * Tor controller statistics.
 */
struct TorControllerStats {
    std::atomic<uint64_t> commandsSent{0};
    std::atomic<uint64_t> repliesReceived{0};
    std::atomic<uint64_t> eventsReceived{0};
    std::atomic<uint64_t> reconnectAttempts{0};
    std::chrono::steady_clock::time_point connectedSince;
    std::string torVersion;
};

/**
 * State change callback.
 */
using TorStateCallback = std::function<void(TorControlState, TorControlState)>;

/**
 * Service ready callback.
 */
using TorServiceCallback = std::function<void(const OnionService&)>;

/**
 * High-level Tor controller for hidden service management.
 *
 * Provides automatic authentication, hidden service creation/deletion,
 * and reconnection handling.
 *
 * Usage:
 * @code
 * TorControllerConfig config;
 * config.controlAddress = CService("127.0.0.1", 9051);
 *
 * TorController controller;
 * if (controller.Initialize(config) == TorResult::SUCCESS) {
 *     // Create hidden service for port 2210
 *     OnionServiceConfig svcConfig;
 *     svcConfig.ports.emplace_back(2210, 2210);
 *
 *     OnionService service;
 *     if (controller.CreateHiddenService(svcConfig, service) == TorResult::SUCCESS) {
 *         std::cout << "Onion address: " << service.GetAddress() << std::endl;
 *     }
 * }
 * @endcode
 */
class TorController {
public:
    TorController();
    ~TorController();

    // Non-copyable
    TorController(const TorController&) = delete;
    TorController& operator=(const TorController&) = delete;

    /**
     * Initialize the controller.
     *
     * If autoConnect is enabled, connects and authenticates to Tor.
     *
     * @param config  Controller configuration
     * @return SUCCESS or error
     */
    TorResult Initialize(const TorControllerConfig& config);

    /**
     * Shutdown the controller.
     *
     * Removes all hidden services and disconnects.
     */
    void Shutdown();

    /**
     * Check if initialized.
     */
    bool IsInitialized() const { return m_state != TorControlState::DISCONNECTED; }

    /**
     * Check if ready (connected and authenticated).
     */
    bool IsReady() const { return m_state == TorControlState::READY; }

    /**
     * Get current state.
     */
    TorControlState GetState() const { return m_state.load(); }

    /**
     * Get Tor version string.
     */
    std::string GetTorVersion() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_protocolInfo.torVersion;
    }

    // =========================================================================
    // Connection Management
    // =========================================================================

    /**
     * Connect to Tor control port.
     *
     * @return SUCCESS or error
     */
    TorResult Connect();

    /**
     * Disconnect from control port.
     */
    void Disconnect();

    /**
     * Authenticate with Tor.
     *
     * Called automatically after Connect() if auth method is detected.
     *
     * @return SUCCESS or error
     */
    TorResult Authenticate();

    // =========================================================================
    // Hidden Service Management
    // =========================================================================

    /**
     * Create a new hidden service.
     *
     * @param config  Service configuration
     * @param service  Output service info
     * @return SUCCESS or error
     */
    TorResult CreateHiddenService(const OnionServiceConfig& config, OnionService& service);

    /**
     * Remove a hidden service.
     *
     * @param serviceId  Service ID (without .onion suffix)
     * @return SUCCESS or error
     */
    TorResult RemoveHiddenService(const std::string& serviceId);

    /**
     * Remove all hidden services created by this controller.
     */
    void RemoveAllHiddenServices();

    /**
     * Get list of active hidden services.
     */
    std::vector<OnionService> GetHiddenServices() const;

    // =========================================================================
    // Tor Status Queries
    // =========================================================================

    /**
     * Get Tor status info (GETINFO).
     *
     * @param key  Info key (e.g., "version", "status/circuit-established")
     * @param value  Output value
     * @return SUCCESS or error
     */
    TorResult GetInfo(const std::string& key, std::string& value);

    /**
     * Check if Tor circuit is established.
     */
    bool IsCircuitEstablished();

    /**
     * Get Tor SOCKS port.
     */
    std::optional<uint16_t> GetSocksPort();

    /**
     * Get network liveness status.
     */
    bool IsNetworkLive();

    // =========================================================================
    // Event Subscription
    // =========================================================================

    /**
     * Subscribe to Tor events.
     *
     * @param events  Events to subscribe to
     * @return SUCCESS or error
     */
    TorResult SubscribeEvents(const std::vector<TorEvent>& events);

    /**
     * Process pending events.
     * Call this periodically.
     */
    void ProcessEvents();

    // =========================================================================
    // Callbacks
    // =========================================================================

    /**
     * Set state change callback.
     */
    void SetStateCallback(TorStateCallback callback) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_stateCallback = std::move(callback);
    }

    /**
     * Set event callback.
     */
    void SetEventCallback(TorEventCallback callback);

    /**
     * Set service ready callback.
     */
    void SetServiceCallback(TorServiceCallback callback) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_serviceCallback = std::move(callback);
    }

    // =========================================================================
    // Statistics
    // =========================================================================

    /**
     * Get controller statistics.
     */
    const TorControllerStats& GetStats() const { return m_stats; }

private:
    TorControllerConfig m_config;
    std::unique_ptr<TorControlConnection> m_connection;
    TorProtocolInfo m_protocolInfo;

    // State
    std::atomic<TorControlState> m_state{TorControlState::DISCONNECTED};
    std::atomic<bool> m_shutdownRequested{false};

    // Active hidden services
    std::vector<OnionService> m_services;

    // Callbacks
    TorStateCallback m_stateCallback;
    TorEventCallback m_eventCallback;
    TorServiceCallback m_serviceCallback;

    // Statistics
    TorControllerStats m_stats;

    // Reconnection
    std::thread m_reconnectThread;
    int m_reconnectAttempts{0};

    // Thread safety
    mutable std::mutex m_mutex;

    /**
     * Set state and notify callback.
     */
    void SetState(TorControlState newState);

    /**
     * Query PROTOCOLINFO.
     */
    TorResult QueryProtocolInfo();

    /**
     * Authenticate using SAFECOOKIE method.
     */
    TorResult AuthenticateSafeCookie(const std::string& cookieFile);

    /**
     * Authenticate using COOKIE method.
     */
    TorResult AuthenticateCookie(const std::string& cookieFile);

    /**
     * Authenticate using HASHEDPASSWORD method.
     */
    TorResult AuthenticatePassword(const std::string& password);

    /**
     * Authenticate using NULL method.
     */
    TorResult AuthenticateNone();

    /**
     * Read cookie file.
     */
    bool ReadCookieFile(const std::string& path, std::vector<uint8_t>& cookie);

    /**
     * Find cookie file.
     */
    std::string FindCookieFile();

    /**
     * Build ADD_ONION command.
     */
    std::string BuildAddOnionCommand(const OnionServiceConfig& config);

    /**
     * Parse ADD_ONION response.
     */
    bool ParseAddOnionResponse(const TorReply& reply, OnionService& service);

    /**
     * Start reconnection thread.
     */
    void StartReconnectThread();

    /**
     * Reconnection loop.
     */
    void ReconnectLoop();

    /**
     * Re-establish hidden services after reconnection.
     */
    TorResult ReestablishServices();
};

// ============================================================================
// Utility Functions
// ============================================================================

/**
 * Encode data as hex string.
 */
std::string HexEncode(const std::vector<uint8_t>& data);
std::string HexEncode(const uint8_t* data, size_t len);

/**
 * Decode hex string to bytes.
 */
bool HexDecode(const std::string& hex, std::vector<uint8_t>& data);

/**
 * Quote a string for Tor control protocol.
 */
std::string QuoteString(const std::string& str);

/**
 * Parse quoted string from Tor control protocol.
 */
std::string UnquoteString(const std::string& str);

/**
 * Generate secure random bytes for SAFECOOKIE authentication.
 */
std::vector<uint8_t> GenerateRandomBytes(size_t len);

/**
 * Compute HMAC-SHA256 for SAFECOOKIE authentication.
 */
std::vector<uint8_t> ComputeHMACSHA256(const std::vector<uint8_t>& key,
                                        const std::vector<uint8_t>& data);

/**
 * Compute server-to-controller hash for SAFECOOKIE.
 */
std::vector<uint8_t> ComputeSafeCookieServerHash(const std::vector<uint8_t>& cookie,
                                                   const std::vector<uint8_t>& clientNonce,
                                                   const std::vector<uint8_t>& serverNonce);

/**
 * Compute controller-to-server hash for SAFECOOKIE.
 */
std::vector<uint8_t> ComputeSafeCookieClientHash(const std::vector<uint8_t>& cookie,
                                                   const std::vector<uint8_t>& clientNonce,
                                                   const std::vector<uint8_t>& serverNonce);

/**
 * Check if Tor is available on this system.
 * Tries to connect to default control port.
 */
bool IsTorAvailable(const CService& controlAddr = CService("127.0.0.1", DEFAULT_TOR_CONTROL_PORT));

/**
 * Get Tor version from control port.
 * Returns empty string if not available.
 */
std::string GetTorVersion(const CService& controlAddr = CService("127.0.0.1", DEFAULT_TOR_CONTROL_PORT));

} // namespace net

#endif // INTCOIN_NET_TORCONTROL_H
