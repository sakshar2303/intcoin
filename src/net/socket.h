// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_NET_SOCKET_H
#define INTCOIN_NET_SOCKET_H

#include <net/netaddress.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
// Undefine Windows macros that conflict with our method names
#ifdef SetPort
#undef SetPort
#endif
using SocketHandle = SOCKET;
constexpr SocketHandle INVALID_SOCKET_HANDLE = INVALID_SOCKET;
#else
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>
#include <netdb.h>
#include <errno.h>
using SocketHandle = int;
constexpr SocketHandle INVALID_SOCKET_HANDLE = -1;
#endif

namespace net {

// ============================================================================
// Socket Error Codes
// ============================================================================

enum class SocketError {
    SUCCESS = 0,
    WOULD_BLOCK,           // Operation would block (non-blocking mode)
    IN_PROGRESS,           // Connection in progress
    ALREADY_CONNECTED,     // Already connected
    CONNECTION_REFUSED,    // Connection refused
    CONNECTION_RESET,      // Connection reset by peer
    CONNECTION_ABORTED,    // Connection aborted
    HOST_UNREACHABLE,      // No route to host
    NETWORK_UNREACHABLE,   // Network unreachable
    TIMEOUT,               // Operation timed out
    ADDRESS_IN_USE,        // Address already in use
    ADDRESS_NOT_AVAILABLE, // Address not available
    NOT_CONNECTED,         // Socket not connected
    SOCKET_INVALID,        // Invalid socket (renamed to avoid Windows macro conflict)
    PERMISSION_DENIED,     // Permission denied
    TOO_MANY_OPEN_FILES,   // Too many open files
    UNKNOWN_ERROR          // Unknown error
};

/**
 * Convert platform error code to SocketError.
 */
SocketError GetSocketError();

/**
 * Get error description string.
 */
std::string SocketErrorString(SocketError err);

// ============================================================================
// Socket Options
// ============================================================================

struct SocketOptions {
    bool nonBlocking{true};           // Non-blocking I/O
    bool reuseAddr{true};             // SO_REUSEADDR
    bool noDelay{true};               // TCP_NODELAY (disable Nagle)
    bool keepAlive{true};             // SO_KEEPALIVE
    int recvBufferSize{65536};        // SO_RCVBUF (64KB)
    int sendBufferSize{65536};        // SO_SNDBUF (64KB)
    int connectTimeout{60000};        // Connect timeout (ms)
    int readTimeout{0};               // Read timeout (ms), 0 = no timeout
    int writeTimeout{0};              // Write timeout (ms), 0 = no timeout
};

// ============================================================================
// Socket Class
// ============================================================================

/**
 * Cross-platform TCP socket wrapper.
 *
 * Provides non-blocking socket operations with proper error handling.
 * Supports IPv4, IPv6, and optionally Tor/I2P (via SOCKS5 proxy).
 */
class Socket {
public:
    /**
     * Create an unconnected socket.
     */
    Socket();

    /**
     * Create socket from existing handle.
     */
    explicit Socket(SocketHandle handle, const CService& remote);

    ~Socket();

    // Non-copyable, but movable
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;
    Socket(Socket&& other) noexcept;
    Socket& operator=(Socket&& other) noexcept;

    /**
     * Check if socket is valid.
     */
    bool IsValid() const { return m_handle != INVALID_SOCKET_HANDLE; }

    /**
     * Get the underlying socket handle.
     */
    SocketHandle GetHandle() const { return m_handle; }

    /**
     * Release ownership of the socket handle.
     *
     * Returns the handle and sets internal state to invalid.
     * Caller takes ownership and is responsible for closing.
     *
     * @return The socket handle, or INVALID_SOCKET_HANDLE if not valid
     */
    SocketHandle Release() {
        SocketHandle h = m_handle;
        m_handle = INVALID_SOCKET_HANDLE;
        return h;
    }

    /**
     * Get remote address.
     */
    const CService& GetRemote() const { return m_remote; }

    /**
     * Get local address.
     */
    CService GetLocal() const;

    /**
     * Connect to a remote address.
     *
     * In non-blocking mode, may return IN_PROGRESS. Use WaitConnect() to
     * complete the connection.
     *
     * @param addr  Remote address
     * @param opts  Socket options
     * @return SUCCESS, IN_PROGRESS, or error
     */
    SocketError Connect(const CService& addr, const SocketOptions& opts = SocketOptions());

    /**
     * Wait for connection to complete.
     *
     * @param timeoutMs  Timeout in milliseconds
     * @return SUCCESS if connected, TIMEOUT if timed out, or error
     */
    SocketError WaitConnect(int timeoutMs);

    /**
     * Check if connection is established.
     */
    bool IsConnected() const { return m_connected.load(); }

    /**
     * Send data.
     *
     * @param data  Data to send
     * @param size  Size of data
     * @param bytesSent  Output: actual bytes sent
     * @return SUCCESS, WOULD_BLOCK, or error
     */
    SocketError Send(const uint8_t* data, size_t size, size_t& bytesSent);

    /**
     * Receive data.
     *
     * @param buffer  Buffer to receive into
     * @param size  Buffer size
     * @param bytesReceived  Output: actual bytes received
     * @return SUCCESS, WOULD_BLOCK, or error
     */
    SocketError Receive(uint8_t* buffer, size_t size, size_t& bytesReceived);

    /**
     * Close the socket.
     */
    void Close();

    /**
     * Wait for socket to be readable.
     *
     * @param timeoutMs  Timeout in milliseconds (-1 = infinite)
     * @return true if readable, false if timeout or error
     */
    bool WaitReadable(int timeoutMs);

    /**
     * Wait for socket to be writable.
     *
     * @param timeoutMs  Timeout in milliseconds (-1 = infinite)
     * @return true if writable, false if timeout or error
     */
    bool WaitWritable(int timeoutMs);

    /**
     * Apply socket options.
     */
    bool ApplyOptions(const SocketOptions& opts);

    /**
     * Set non-blocking mode.
     */
    bool SetNonBlocking(bool nonBlocking);

private:
    SocketHandle m_handle{INVALID_SOCKET_HANDLE};
    CService m_remote;
    std::atomic<bool> m_connected{false};
    bool m_nonBlocking{true};
};

// ============================================================================
// Listening Socket
// ============================================================================

/**
 * TCP listening socket.
 */
class ListenSocket {
public:
    ListenSocket();
    ~ListenSocket();

    // Non-copyable
    ListenSocket(const ListenSocket&) = delete;
    ListenSocket& operator=(const ListenSocket&) = delete;

    /**
     * Bind and listen on an address.
     *
     * @param bindAddr  Address to bind to (0.0.0.0:port for all interfaces)
     * @param backlog  Listen backlog
     * @param opts  Socket options
     * @return SUCCESS or error
     */
    SocketError Listen(const CService& bindAddr, int backlog = 128,
                       const SocketOptions& opts = SocketOptions());

    /**
     * Accept an incoming connection.
     *
     * @param clientAddr  Output: client address
     * @return Connected socket, or nullptr if would block or error
     */
    std::unique_ptr<Socket> Accept(CService& clientAddr);

    /**
     * Close the listening socket.
     */
    void Close();

    /**
     * Check if listening.
     */
    bool IsListening() const { return m_handle != INVALID_SOCKET_HANDLE; }

    /**
     * Get the socket handle (for polling).
     */
    SocketHandle GetHandle() const { return m_handle; }

    /**
     * Get the bound address.
     */
    const CService& GetBindAddress() const { return m_bindAddr; }

    /**
     * Wait for incoming connection.
     *
     * @param timeoutMs  Timeout in milliseconds
     * @return true if connection pending, false if timeout
     */
    bool WaitAccept(int timeoutMs);

private:
    SocketHandle m_handle{INVALID_SOCKET_HANDLE};
    CService m_bindAddr;
};

// ============================================================================
// Socket Event Loop
// ============================================================================

/**
 * Socket event types.
 */
enum class SocketEvent {
    READABLE = 1,
    WRITABLE = 2,
    ERR = 4  // Renamed from ERROR to avoid Windows macro conflict
};

inline SocketEvent operator|(SocketEvent a, SocketEvent b) {
    return static_cast<SocketEvent>(static_cast<int>(a) | static_cast<int>(b));
}

inline bool operator&(SocketEvent a, SocketEvent b) {
    return (static_cast<int>(a) & static_cast<int>(b)) != 0;
}

/**
 * Socket event callback.
 */
using SocketEventCallback = std::function<void(SocketHandle, SocketEvent)>;

/**
 * Event-driven socket I/O multiplexer.
 *
 * Uses poll() on POSIX, WSAPoll() on Windows.
 */
class SocketEventLoop {
public:
    SocketEventLoop();
    ~SocketEventLoop();

    /**
     * Register a socket for events.
     *
     * @param handle  Socket handle
     * @param events  Events to monitor
     * @param callback  Callback for events
     */
    void Register(SocketHandle handle, SocketEvent events, SocketEventCallback callback);

    /**
     * Modify events for a registered socket.
     */
    void Modify(SocketHandle handle, SocketEvent events);

    /**
     * Unregister a socket.
     */
    void Unregister(SocketHandle handle);

    /**
     * Run one iteration of the event loop.
     *
     * @param timeoutMs  Timeout in milliseconds (-1 = infinite)
     * @return Number of events processed, -1 on error
     */
    int Poll(int timeoutMs);

    /**
     * Interrupt a blocking Poll() call.
     *
     * Thread-safe, can be called from any thread.
     */
    void Interrupt();

private:
    struct SocketEntry {
        SocketHandle handle;
        SocketEvent events;
        SocketEventCallback callback;
    };

    std::mutex m_mutex;
    std::vector<SocketEntry> m_sockets;
    std::vector<pollfd> m_pollfds;
    bool m_dirty{true};  // Need to rebuild pollfds

    // Interrupt pipe for waking up poll()
    SocketHandle m_interruptPipe[2]{INVALID_SOCKET_HANDLE, INVALID_SOCKET_HANDLE};

    void RebuildPollFds();
};

// ============================================================================
// SOCKS5 Proxy Support
// ============================================================================

/**
 * SOCKS5 proxy configuration.
 */
struct Socks5Proxy {
    CService address;           // Proxy address (host:port)
    std::string username;       // Optional username
    std::string password;       // Optional password
    bool randomizeCredentials{false};  // Use random username for each connection
};

/**
 * Connect through a SOCKS5 proxy.
 *
 * @param sock  Socket to use (must be connected to proxy)
 * @param target  Target address
 * @param proxy  Proxy configuration
 * @param timeoutMs  Timeout in milliseconds
 * @return SUCCESS or error
 */
SocketError Socks5Connect(Socket& sock, const CService& target,
                          const Socks5Proxy& proxy, int timeoutMs);

// ============================================================================
// Global Socket Initialization
// ============================================================================

/**
 * Initialize socket subsystem (Windows WSAStartup).
 * Must be called before using any socket functions.
 * Thread-safe, can be called multiple times.
 */
bool InitSocketSubsystem();

/**
 * Cleanup socket subsystem (Windows WSACleanup).
 */
void CleanupSocketSubsystem();

// ============================================================================
// Utility Functions
// ============================================================================

/**
 * Convert CService to sockaddr.
 */
bool ServiceToSockAddr(const CService& addr, struct sockaddr_storage* ss, socklen_t* len);

/**
 * Convert sockaddr to CService.
 */
bool SockAddrToService(const struct sockaddr* sa, socklen_t len, CService& addr);

/**
 * Get hostname from DNS (blocking).
 */
std::vector<CService> ResolveHostname(const std::string& hostname, uint16_t defaultPort);

} // namespace net

// Ensure Windows macros don't pollute code that includes this header
#ifdef _WIN32
#ifdef SetPort
#undef SetPort
#endif
#ifdef SetPortA
#undef SetPortA
#endif
#ifdef SetPortW
#undef SetPortW
#endif
#endif

#endif // INTCOIN_NET_SOCKET_H
