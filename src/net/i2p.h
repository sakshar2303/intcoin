// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_NET_I2P_H
#define INTCOIN_NET_I2P_H

#include <net/netaddress.h>
#include <net/socket.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace net {

// ============================================================================
// I2P SAM Protocol Constants
// ============================================================================

namespace i2p {

//! Default SAM router address
static constexpr const char* DEFAULT_SAM_HOST = "127.0.0.1";

//! Default SAM router port
static constexpr uint16_t DEFAULT_SAM_PORT = 7656;

//! SAM protocol version we support
static constexpr const char* SAM_VERSION_MIN = "3.1";
static constexpr const char* SAM_VERSION_MAX = "3.1";

//! Default session style
static constexpr const char* SESSION_STYLE_STREAM = "STREAM";

//! Default signature type for destinations
//! EdDSA_SHA512_Ed25519 is efficient and widely supported
static constexpr int DEFAULT_SIGNATURE_TYPE = 7;  // EdDSA_SHA512_Ed25519

//! Maximum line length for SAM responses
static constexpr size_t MAX_SAM_RESPONSE_SIZE = 16384;

//! SAM command timeout (milliseconds)
static constexpr int SAM_COMMAND_TIMEOUT = 30000;

//! Connection timeout for stream connections
static constexpr int STREAM_CONNECT_TIMEOUT = 120000;  // 2 minutes

//! Accept timeout for incoming connections
static constexpr int STREAM_ACCEPT_TIMEOUT = 0;  // 0 = wait indefinitely

//! Reconnect delay after SAM session failure (milliseconds)
static constexpr int SAM_RECONNECT_DELAY = 5000;

//! Maximum reconnect attempts before giving up
static constexpr int MAX_RECONNECT_ATTEMPTS = 10;

//! Session idle timeout (milliseconds) - 0 means no timeout
static constexpr int SESSION_IDLE_TIMEOUT = 0;

} // namespace i2p

// ============================================================================
// I2P Destination
// ============================================================================

/**
 * I2P destination (address).
 *
 * An I2P destination is the public address of an I2P endpoint. It consists of:
 * - Public signing key
 * - Public encryption key
 * - Certificate (signature type specification)
 *
 * Destinations are typically represented as either:
 * - Base64 encoded full destination (~516+ chars)
 * - Base32 encoded hash with .b32.i2p suffix (52 chars + suffix)
 */
class I2PDestination {
public:
    I2PDestination() = default;

    /**
     * Create destination from Base64-encoded string.
     */
    explicit I2PDestination(const std::string& base64);

    /**
     * Check if destination is valid.
     */
    [[nodiscard]] bool IsValid() const { return !m_base64.empty(); }

    /**
     * Get Base64-encoded destination (full public key).
     */
    [[nodiscard]] const std::string& ToBase64() const { return m_base64; }

    /**
     * Get Base32-encoded address (.b32.i2p suffix included).
     */
    [[nodiscard]] std::string ToBase32() const;

    /**
     * Get short Base32 address for logging (first 16 chars + ...).
     */
    [[nodiscard]] std::string ToShortString() const;

    /**
     * Create CNetAddr from this destination.
     */
    [[nodiscard]] CNetAddr ToCNetAddr() const;

    /**
     * Parse destination from .b32.i2p address.
     * Note: This only stores the hash, not the full destination.
     */
    static I2PDestination FromBase32(const std::string& b32addr);

    bool operator==(const I2PDestination& other) const { return m_base64 == other.m_base64; }
    bool operator!=(const I2PDestination& other) const { return !(*this == other); }

private:
    std::string m_base64;  // Full Base64-encoded destination
    mutable std::string m_base32Cache;  // Cached Base32 representation
};

// ============================================================================
// I2P Private Key
// ============================================================================

/**
 * I2P destination with private keys.
 *
 * Contains everything needed to act as an I2P endpoint:
 * - Full destination (public keys)
 * - Private signing key
 * - Private encryption key
 */
class I2PPrivateKey {
public:
    I2PPrivateKey() = default;

    /**
     * Create from Base64-encoded private key material.
     */
    explicit I2PPrivateKey(const std::string& base64);

    /**
     * Check if private key is valid.
     */
    [[nodiscard]] bool IsValid() const { return !m_base64.empty(); }

    /**
     * Get Base64-encoded private key data.
     * WARNING: Contains sensitive key material.
     */
    [[nodiscard]] const std::string& ToBase64() const { return m_base64; }

    /**
     * Get the public destination corresponding to this private key.
     */
    [[nodiscard]] I2PDestination GetDestination() const { return m_destination; }

    /**
     * Set destination (called after SAM generates or returns it).
     */
    void SetDestination(const I2PDestination& dest) { m_destination = dest; }

private:
    std::string m_base64;           // Full private key in Base64
    I2PDestination m_destination;   // Corresponding public destination
};

// ============================================================================
// SAM Error Codes
// ============================================================================

/**
 * SAM protocol result codes.
 */
enum class SAMResult {
    OK,                     // Success
    CANT_REACH_PEER,        // Cannot connect to destination
    PEER_NOT_FOUND,         // Destination not found in NetDB
    DUPLICATED_ID,          // Session ID already exists
    DUPLICATED_DEST,        // Destination already in use
    INVALID_KEY,            // Invalid private key
    KEY_NOT_FOUND,          // Named destination not found
    TIMEOUT,                // Operation timed out
    I2P_ERROR,              // General I2P error
    INVALID_ID,             // Invalid session ID
    ALREADY_ACCEPTING,      // Already accepting on this session

    // Connection errors (not SAM protocol)
    SOCK_ERROR,             // Socket operation failed (not SOCKET_ERROR - Windows macro)
    CONNECTION_REFUSED,     // SAM router not available
    PROTOCOL_ERROR,         // Invalid SAM response
    SESSION_CLOSED,         // Session was closed
    NOT_CONNECTED,          // Not connected to SAM router
};

/**
 * Get string description of SAM result.
 */
std::string SAMResultToString(SAMResult result);

#ifndef _WIN32
// SAM Session and I2PSessionManager are not available on Windows
// I2P support requires Unix socket operations and SAM router

// ============================================================================
// SAM Session
// ============================================================================

/**
 * I2P SAM session.
 *
 * A SAM session represents a connection to the I2P SAM router and manages:
 * - Session creation with a unique destination
 * - Stream connections to remote I2P destinations
 * - Accepting incoming stream connections
 * - Destination naming lookups
 *
 * Thread-safety:
 * - Multiple streams can be used concurrently
 * - Session commands (Connect, Accept, Lookup) are serialized
 * - Shutdown can be called from any thread
 *
 * Typical usage:
 * @code
 *   SAMSession session;
 *   auto result = session.Connect("127.0.0.1", 7656);
 *   if (result == SAMResult::OK) {
 *       result = session.CreateSession("myapp");
 *       if (result == SAMResult::OK) {
 *           auto dest = session.GetDestination();
 *           // session.StreamConnect(remoteDest), etc.
 *       }
 *   }
 *   session.Shutdown();
 * @endcode
 */
class SAMSession {
public:
    SAMSession();
    ~SAMSession();

    // Non-copyable, non-movable
    SAMSession(const SAMSession&) = delete;
    SAMSession& operator=(const SAMSession&) = delete;

    // =========================================================================
    // Connection Management
    // =========================================================================

    /**
     * Connect to SAM router.
     *
     * @param host  SAM router hostname/IP
     * @param port  SAM router port
     * @return SAMResult::OK on success
     */
    SAMResult Connect(const std::string& host = i2p::DEFAULT_SAM_HOST,
                      uint16_t port = i2p::DEFAULT_SAM_PORT);

    /**
     * Disconnect from SAM router and close session.
     */
    void Disconnect();

    /**
     * Check if connected to SAM router.
     */
    [[nodiscard]] bool IsConnected() const;

    // =========================================================================
    // Session Management
    // =========================================================================

    /**
     * Create a new SAM session with a transient (ephemeral) destination.
     *
     * @param sessionId  Unique session identifier
     * @param signatureType  Signature type for destination (default: EdDSA)
     * @return SAMResult::OK on success
     */
    SAMResult CreateSession(const std::string& sessionId,
                            int signatureType = i2p::DEFAULT_SIGNATURE_TYPE);

    /**
     * Create a new SAM session with a persistent destination.
     *
     * @param sessionId  Unique session identifier
     * @param privateKey  Persistent private key (from previous session or generated)
     * @return SAMResult::OK on success
     */
    SAMResult CreateSession(const std::string& sessionId,
                            const I2PPrivateKey& privateKey);

    /**
     * Get the session's destination.
     */
    [[nodiscard]] I2PDestination GetDestination() const;

    /**
     * Get the session's private key (for persistence).
     */
    [[nodiscard]] I2PPrivateKey GetPrivateKey() const;

    /**
     * Get the session ID.
     */
    [[nodiscard]] std::string GetSessionId() const;

    /**
     * Check if session is active.
     */
    [[nodiscard]] bool IsSessionActive() const;

    // =========================================================================
    // Stream Operations
    // =========================================================================

    /**
     * Connect to a remote I2P destination.
     *
     * Creates a new socket and establishes a stream connection through I2P.
     *
     * @param destination  Remote I2P destination to connect to
     * @param timeoutMs    Connection timeout in milliseconds
     * @return Connected socket, or nullptr on failure (call GetLastError())
     */
    std::unique_ptr<Socket> StreamConnect(const I2PDestination& destination,
                                          int timeoutMs = i2p::STREAM_CONNECT_TIMEOUT);

    /**
     * Connect to a remote I2P destination by .b32.i2p address.
     *
     * @param b32Address   Base32 address (e.g., "abcdef...xyz.b32.i2p")
     * @param timeoutMs    Connection timeout in milliseconds
     * @return Connected socket, or nullptr on failure
     */
    std::unique_ptr<Socket> StreamConnect(const std::string& b32Address,
                                          int timeoutMs = i2p::STREAM_CONNECT_TIMEOUT);

    /**
     * Accept an incoming stream connection.
     *
     * Blocks until a connection is received or timeout.
     *
     * @param timeoutMs    Accept timeout in milliseconds (0 = indefinite)
     * @param peerDest     Output: connecting peer's destination
     * @return Accepted socket, or nullptr on failure/timeout
     */
    std::unique_ptr<Socket> StreamAccept(int timeoutMs = i2p::STREAM_ACCEPT_TIMEOUT,
                                         I2PDestination* peerDest = nullptr);

    // =========================================================================
    // Naming Lookups
    // =========================================================================

    /**
     * Look up an I2P destination by name.
     *
     * Resolves both:
     * - Named destinations (e.g., "i2p-projekt.i2p")
     * - Base32 addresses (e.g., "xyz...abc.b32.i2p")
     *
     * @param name  Name or address to resolve
     * @param dest  Output: resolved destination
     * @return SAMResult::OK on success, KEY_NOT_FOUND if not found
     */
    SAMResult NamingLookup(const std::string& name, I2PDestination& dest);

    /**
     * Look up "ME" - get our own destination.
     */
    SAMResult LookupMyDestination(I2PDestination& dest);

    // =========================================================================
    // Destination Generation
    // =========================================================================

    /**
     * Generate a new I2P destination keypair.
     *
     * This is a standalone operation that doesn't require an active session.
     *
     * @param signatureType  Signature algorithm type
     * @param privateKey     Output: generated private key
     * @param destination    Output: corresponding public destination
     * @return SAMResult::OK on success
     */
    SAMResult GenerateDestination(int signatureType,
                                  I2PPrivateKey& privateKey,
                                  I2PDestination& destination);

    // =========================================================================
    // Error Handling
    // =========================================================================

    /**
     * Get the last error result.
     */
    [[nodiscard]] SAMResult GetLastError() const { return m_lastError; }

    /**
     * Get the last error message.
     */
    [[nodiscard]] std::string GetLastErrorMessage() const { return m_lastErrorMessage; }

    // =========================================================================
    // Statistics
    // =========================================================================

    struct Stats {
        uint64_t connectAttempts{0};
        uint64_t connectSuccesses{0};
        uint64_t acceptAttempts{0};
        uint64_t acceptSuccesses{0};
        uint64_t lookupAttempts{0};
        uint64_t lookupSuccesses{0};
        std::chrono::steady_clock::time_point sessionCreated;
    };

    [[nodiscard]] Stats GetStats() const;

private:
    // SAM protocol helpers
    SAMResult SendCommand(const std::string& command);
    SAMResult ReadResponse(std::string& response);
    SAMResult ParseResponse(const std::string& response,
                            std::unordered_map<std::string, std::string>& params);
    SAMResult Hello();

    // Create a new control socket to SAM
    std::unique_ptr<Socket> CreateControlSocket();

    // Session state
    mutable std::mutex m_mutex;
    std::unique_ptr<Socket> m_controlSocket;
    std::string m_samHost;
    uint16_t m_samPort{0};
    std::string m_sessionId;
    I2PDestination m_destination;
    I2PPrivateKey m_privateKey;
    std::atomic<bool> m_connected{false};
    std::atomic<bool> m_sessionActive{false};

    // Error state
    mutable SAMResult m_lastError{SAMResult::OK};
    mutable std::string m_lastErrorMessage;

    // Statistics
    Stats m_stats;
};

// ============================================================================
// I2P Session Manager
// ============================================================================

/**
 * Callback for incoming I2P connections.
 *
 * @param socket  Connected socket (ownership transferred)
 * @param source  Source destination of the connection
 */
using I2PConnectionCallback = std::function<void(std::unique_ptr<Socket>, const I2PDestination&)>;

/**
 * I2P session manager.
 *
 * Manages multiple SAM sessions and provides:
 * - Automatic session recovery on failure
 * - Connection pooling
 * - Accept loop management
 * - Statistics aggregation
 *
 * Thread-safety:
 * - All public methods are thread-safe
 * - Callbacks are invoked on internal threads
 */
class I2PSessionManager {
public:
    struct Config {
        std::string samHost{i2p::DEFAULT_SAM_HOST};
        uint16_t samPort{i2p::DEFAULT_SAM_PORT};
        std::string sessionId;
        I2PPrivateKey persistentKey;       // Optional: use persistent destination
        int signatureType{i2p::DEFAULT_SIGNATURE_TYPE};
        bool autoReconnect{true};
        int maxReconnectAttempts{i2p::MAX_RECONNECT_ATTEMPTS};
        I2PConnectionCallback acceptCallback;  // For incoming connections
    };

    I2PSessionManager();
    ~I2PSessionManager();

    // Non-copyable
    I2PSessionManager(const I2PSessionManager&) = delete;
    I2PSessionManager& operator=(const I2PSessionManager&) = delete;

    /**
     * Initialize the session manager.
     *
     * @param config  Configuration settings
     * @return true on success
     */
    bool Initialize(const Config& config);

    /**
     * Start the session manager.
     *
     * Creates SAM session and begins accepting connections if callback set.
     */
    bool Start();

    /**
     * Stop the session manager.
     *
     * Closes all connections and sessions.
     */
    void Stop();

    /**
     * Check if running.
     */
    [[nodiscard]] bool IsRunning() const { return m_running.load(); }

    /**
     * Connect to an I2P destination.
     *
     * @param destination  Target destination
     * @param timeoutMs    Connection timeout
     * @return Connected socket, or nullptr on failure
     */
    std::unique_ptr<Socket> Connect(const I2PDestination& destination,
                                    int timeoutMs = i2p::STREAM_CONNECT_TIMEOUT);

    /**
     * Connect to an I2P destination by address string.
     *
     * @param address  Base32 or named address
     * @param timeoutMs  Connection timeout
     * @return Connected socket, or nullptr on failure
     */
    std::unique_ptr<Socket> Connect(const std::string& address,
                                    int timeoutMs = i2p::STREAM_CONNECT_TIMEOUT);

    /**
     * Get our I2P destination.
     */
    [[nodiscard]] I2PDestination GetDestination() const;

    /**
     * Get our private key for persistence.
     */
    [[nodiscard]] I2PPrivateKey GetPrivateKey() const;

    /**
     * Look up a named destination.
     */
    SAMResult Lookup(const std::string& name, I2PDestination& dest);

    /**
     * Get aggregated statistics.
     */
    [[nodiscard]] SAMSession::Stats GetStats() const;

private:
    void AcceptLoop();
    void ReconnectLoop();

    Config m_config;
    std::unique_ptr<SAMSession> m_session;
    std::atomic<bool> m_running{false};
    std::atomic<bool> m_shouldStop{false};
    std::thread m_acceptThread;
    std::thread m_reconnectThread;
    mutable std::mutex m_mutex;
};

#endif // !_WIN32

// ============================================================================
// Utility Functions
// ============================================================================

/**
 * Check if a string is a valid I2P Base32 address.
 *
 * @param address  Address to check (with or without .b32.i2p suffix)
 * @return true if valid Base32 format
 */
bool IsValidI2PBase32(const std::string& address);

/**
 * Check if a string is a valid I2P Base64 destination.
 */
bool IsValidI2PBase64(const std::string& destination);

/**
 * Convert I2P destination to CService.
 *
 * @param destination  I2P destination
 * @param port  Port number (for CService compatibility, not used in I2P)
 * @return CService with I2P network type
 */
CService I2PDestinationToService(const I2PDestination& destination, uint16_t port = 0);

/**
 * Parse CService to I2P destination.
 *
 * @param service  CService with I2P network type
 * @return I2P destination, or empty if not I2P
 */
I2PDestination ServiceToI2PDestination(const CService& service);

/**
 * Get default SAM address as CService.
 */
CService GetDefaultSAMAddress();

} // namespace net

#endif // INTCOIN_NET_I2P_H
