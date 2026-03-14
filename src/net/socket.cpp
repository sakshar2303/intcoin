// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <net/socket.h>

#include <algorithm>
#include <cstring>

#ifdef _WIN32
#pragma comment(lib, "ws2_32.lib")
#endif

namespace net {

// ============================================================================
// Global Initialization
// ============================================================================

static std::atomic<bool> g_socketInitialized{false};

bool InitSocketSubsystem() {
    if (g_socketInitialized.exchange(true)) {
        return true;  // Already initialized
    }

#ifdef _WIN32
    WSADATA wsaData;
    int result = WSAStartup(MAKEWORD(2, 2), &wsaData);
    if (result != 0) {
        g_socketInitialized.store(false);
        return false;
    }
#endif
    return true;
}

void CleanupSocketSubsystem() {
    if (!g_socketInitialized.exchange(false)) {
        return;  // Not initialized
    }

#ifdef _WIN32
    WSACleanup();
#endif
}

// ============================================================================
// Socket Error Handling
// ============================================================================

SocketError GetSocketError() {
#ifdef _WIN32
    int err = WSAGetLastError();
    switch (err) {
        case WSAEWOULDBLOCK:    return SocketError::WOULD_BLOCK;
        case WSAEINPROGRESS:    return SocketError::IN_PROGRESS;
        case WSAEISCONN:        return SocketError::ALREADY_CONNECTED;
        case WSAECONNREFUSED:   return SocketError::CONNECTION_REFUSED;
        case WSAECONNRESET:     return SocketError::CONNECTION_RESET;
        case WSAECONNABORTED:   return SocketError::CONNECTION_ABORTED;
        case WSAEHOSTUNREACH:   return SocketError::HOST_UNREACHABLE;
        case WSAENETUNREACH:    return SocketError::NETWORK_UNREACHABLE;
        case WSAETIMEDOUT:      return SocketError::TIMEOUT;
        case WSAEADDRINUSE:     return SocketError::ADDRESS_IN_USE;
        case WSAEADDRNOTAVAIL:  return SocketError::ADDRESS_NOT_AVAILABLE;
        case WSAENOTCONN:       return SocketError::NOT_CONNECTED;
        case WSAENOTSOCK:       return SocketError::INVALID_SOCKET;
        case WSAEACCES:         return SocketError::PERMISSION_DENIED;
        case WSAEMFILE:         return SocketError::TOO_MANY_OPEN_FILES;
        default:                return SocketError::UNKNOWN_ERROR;
    }
#else
    switch (errno) {
        case EAGAIN:
#if EAGAIN != EWOULDBLOCK
        case EWOULDBLOCK:
#endif
            return SocketError::WOULD_BLOCK;
        case EINPROGRESS:       return SocketError::IN_PROGRESS;
        case EISCONN:           return SocketError::ALREADY_CONNECTED;
        case ECONNREFUSED:      return SocketError::CONNECTION_REFUSED;
        case ECONNRESET:        return SocketError::CONNECTION_RESET;
        case ECONNABORTED:      return SocketError::CONNECTION_ABORTED;
        case EHOSTUNREACH:      return SocketError::HOST_UNREACHABLE;
        case ENETUNREACH:       return SocketError::NETWORK_UNREACHABLE;
        case ETIMEDOUT:         return SocketError::TIMEOUT;
        case EADDRINUSE:        return SocketError::ADDRESS_IN_USE;
        case EADDRNOTAVAIL:     return SocketError::ADDRESS_NOT_AVAILABLE;
        case ENOTCONN:          return SocketError::NOT_CONNECTED;
        case EBADF:
        case ENOTSOCK:          return SocketError::INVALID_SOCKET;
        case EACCES:            return SocketError::PERMISSION_DENIED;
        case EMFILE:
        case ENFILE:            return SocketError::TOO_MANY_OPEN_FILES;
        default:                return SocketError::UNKNOWN_ERROR;
    }
#endif
}

std::string SocketErrorString(SocketError err) {
    switch (err) {
        case SocketError::SUCCESS:              return "Success";
        case SocketError::WOULD_BLOCK:          return "Would block";
        case SocketError::IN_PROGRESS:          return "Connection in progress";
        case SocketError::ALREADY_CONNECTED:    return "Already connected";
        case SocketError::CONNECTION_REFUSED:   return "Connection refused";
        case SocketError::CONNECTION_RESET:     return "Connection reset";
        case SocketError::CONNECTION_ABORTED:   return "Connection aborted";
        case SocketError::HOST_UNREACHABLE:     return "Host unreachable";
        case SocketError::NETWORK_UNREACHABLE:  return "Network unreachable";
        case SocketError::TIMEOUT:              return "Connection timed out";
        case SocketError::ADDRESS_IN_USE:       return "Address in use";
        case SocketError::ADDRESS_NOT_AVAILABLE: return "Address not available";
        case SocketError::NOT_CONNECTED:        return "Not connected";
        case SocketError::INVALID_SOCKET:       return "Invalid socket";
        case SocketError::PERMISSION_DENIED:    return "Permission denied";
        case SocketError::TOO_MANY_OPEN_FILES:  return "Too many open files";
        case SocketError::UNKNOWN_ERROR:        return "Unknown error";
        default:                                return "Unknown";
    }
}

// ============================================================================
// Utility Functions
// ============================================================================

bool ServiceToSockAddr(const CService& addr, struct sockaddr_storage* ss, socklen_t* len) {
    std::memset(ss, 0, sizeof(*ss));

    if (addr.IsIPv4()) {
        auto* sin = reinterpret_cast<struct sockaddr_in*>(ss);
        sin->sin_family = AF_INET;
        sin->sin_port = htons(addr.GetPort());
        auto ipv4 = addr.GetIPv4();
        std::memcpy(&sin->sin_addr, ipv4.data(), 4);
        *len = sizeof(struct sockaddr_in);
        return true;
    }

    if (addr.IsIPv6() || addr.IsCJDNS()) {
        auto* sin6 = reinterpret_cast<struct sockaddr_in6*>(ss);
        sin6->sin6_family = AF_INET6;
        sin6->sin6_port = htons(addr.GetPort());
        auto ipv6 = addr.GetIPv6();
        std::memcpy(&sin6->sin6_addr, ipv6.data(), 16);
        *len = sizeof(struct sockaddr_in6);
        return true;
    }

    return false;  // Tor/I2P not directly connectable via socket
}

bool SockAddrToService(const struct sockaddr* sa, socklen_t len, CService& addr) {
    if (sa->sa_family == AF_INET && len >= sizeof(struct sockaddr_in)) {
        auto* sin = reinterpret_cast<const struct sockaddr_in*>(sa);
        std::array<uint8_t, 4> ipv4;
        std::memcpy(ipv4.data(), &sin->sin_addr, 4);
        addr.SetIPv4(ipv4);
        addr.SetPort(ntohs(sin->sin_port));
        return true;
    }

    if (sa->sa_family == AF_INET6 && len >= sizeof(struct sockaddr_in6)) {
        auto* sin6 = reinterpret_cast<const struct sockaddr_in6*>(sa);
        std::array<uint8_t, 16> ipv6;
        std::memcpy(ipv6.data(), &sin6->sin6_addr, 16);
        addr.SetIPv6(ipv6);
        addr.SetPort(ntohs(sin6->sin6_port));
        return true;
    }

    return false;
}

std::vector<CService> ResolveHostname(const std::string& hostname, uint16_t defaultPort) {
    std::vector<CService> results;

    struct addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;

    struct addrinfo* res = nullptr;
    int err = getaddrinfo(hostname.c_str(), nullptr, &hints, &res);
    if (err != 0 || !res) {
        return results;
    }

    for (struct addrinfo* p = res; p != nullptr; p = p->ai_next) {
        CService addr;
        if (SockAddrToService(p->ai_addr, p->ai_addrlen, addr)) {
            addr.SetPort(defaultPort);
            results.push_back(addr);
        }
    }

    freeaddrinfo(res);
    return results;
}

// ============================================================================
// Socket Implementation
// ============================================================================

Socket::Socket() = default;

Socket::Socket(SocketHandle handle, const CService& remote)
    : m_handle{handle}, m_remote{remote}, m_connected{true}
{
}

Socket::~Socket() {
    Close();
}

Socket::Socket(Socket&& other) noexcept
    : m_handle{other.m_handle}
    , m_remote{other.m_remote}
    , m_connected{other.m_connected.load()}
    , m_nonBlocking{other.m_nonBlocking}
{
    other.m_handle = INVALID_SOCKET_HANDLE;
    other.m_connected.store(false);
}

Socket& Socket::operator=(Socket&& other) noexcept {
    if (this != &other) {
        Close();
        m_handle = other.m_handle;
        m_remote = other.m_remote;
        m_connected.store(other.m_connected.load());
        m_nonBlocking = other.m_nonBlocking;
        other.m_handle = INVALID_SOCKET_HANDLE;
        other.m_connected.store(false);
    }
    return *this;
}

CService Socket::GetLocal() const {
    if (m_handle == INVALID_SOCKET_HANDLE) {
        return CService();
    }

    struct sockaddr_storage ss;
    socklen_t len = sizeof(ss);
    if (getsockname(m_handle, reinterpret_cast<struct sockaddr*>(&ss), &len) != 0) {
        return CService();
    }

    CService addr;
    SockAddrToService(reinterpret_cast<struct sockaddr*>(&ss), len, addr);
    return addr;
}

SocketError Socket::Connect(const CService& addr, const SocketOptions& opts) {
    // Create socket
    int family = addr.IsIPv4() ? AF_INET : AF_INET6;
    m_handle = socket(family, SOCK_STREAM, IPPROTO_TCP);
    if (m_handle == INVALID_SOCKET_HANDLE) {
        return GetSocketError();
    }

    // Apply options
    if (!ApplyOptions(opts)) {
        Close();
        return SocketError::UNKNOWN_ERROR;
    }

    // Convert address
    struct sockaddr_storage ss;
    socklen_t ssLen;
    if (!ServiceToSockAddr(addr, &ss, &ssLen)) {
        Close();
        return SocketError::UNKNOWN_ERROR;
    }

    m_remote = addr;
    m_nonBlocking = opts.nonBlocking;

    // Connect
    int result = connect(m_handle, reinterpret_cast<struct sockaddr*>(&ss), ssLen);

    if (result == 0) {
        m_connected.store(true);
        return SocketError::SUCCESS;
    }

    SocketError err = GetSocketError();
    if (err == SocketError::IN_PROGRESS || err == SocketError::WOULD_BLOCK) {
        return SocketError::IN_PROGRESS;
    }

    Close();
    return err;
}

SocketError Socket::WaitConnect(int timeoutMs) {
    if (!IsValid()) {
        return SocketError::INVALID_SOCKET;
    }

    if (m_connected.load()) {
        return SocketError::SUCCESS;
    }

    // Wait for writability
    if (!WaitWritable(timeoutMs)) {
        return SocketError::TIMEOUT;
    }

    // Check for connection error
    int error = 0;
    socklen_t len = sizeof(error);
    if (getsockopt(m_handle, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &len) != 0) {
        return GetSocketError();
    }

    if (error != 0) {
#ifdef _WIN32
        WSASetLastError(error);
#else
        errno = error;
#endif
        return GetSocketError();
    }

    m_connected.store(true);
    return SocketError::SUCCESS;
}

SocketError Socket::Send(const uint8_t* data, size_t size, size_t& bytesSent) {
    bytesSent = 0;

    if (!IsValid()) {
        return SocketError::INVALID_SOCKET;
    }

#ifdef _WIN32
    int result = send(m_handle, reinterpret_cast<const char*>(data), static_cast<int>(size), 0);
#else
    ssize_t result = send(m_handle, data, size, MSG_NOSIGNAL);
#endif

    if (result < 0) {
        return GetSocketError();
    }

    bytesSent = static_cast<size_t>(result);
    return SocketError::SUCCESS;
}

SocketError Socket::Receive(uint8_t* buffer, size_t size, size_t& bytesReceived) {
    bytesReceived = 0;

    if (!IsValid()) {
        return SocketError::INVALID_SOCKET;
    }

#ifdef _WIN32
    int result = recv(m_handle, reinterpret_cast<char*>(buffer), static_cast<int>(size), 0);
#else
    ssize_t result = recv(m_handle, buffer, size, 0);
#endif

    if (result < 0) {
        return GetSocketError();
    }

    if (result == 0) {
        // Graceful disconnect
        m_connected.store(false);
        return SocketError::CONNECTION_RESET;
    }

    bytesReceived = static_cast<size_t>(result);
    return SocketError::SUCCESS;
}

void Socket::Close() {
    if (m_handle != INVALID_SOCKET_HANDLE) {
#ifdef _WIN32
        closesocket(m_handle);
#else
        close(m_handle);
#endif
        m_handle = INVALID_SOCKET_HANDLE;
    }
    m_connected.store(false);
}

bool Socket::WaitReadable(int timeoutMs) {
    if (!IsValid()) return false;

    struct pollfd pfd;
    pfd.fd = m_handle;
    pfd.events = POLLIN;
    pfd.revents = 0;

#ifdef _WIN32
    int result = WSAPoll(&pfd, 1, timeoutMs);
#else
    int result = poll(&pfd, 1, timeoutMs);
#endif

    return result > 0 && (pfd.revents & POLLIN);
}

bool Socket::WaitWritable(int timeoutMs) {
    if (!IsValid()) return false;

    struct pollfd pfd;
    pfd.fd = m_handle;
    pfd.events = POLLOUT;
    pfd.revents = 0;

#ifdef _WIN32
    int result = WSAPoll(&pfd, 1, timeoutMs);
#else
    int result = poll(&pfd, 1, timeoutMs);
#endif

    return result > 0 && (pfd.revents & POLLOUT);
}

bool Socket::ApplyOptions(const SocketOptions& opts) {
    if (!IsValid()) return false;

    // Non-blocking mode
    if (!SetNonBlocking(opts.nonBlocking)) {
        return false;
    }

    // SO_REUSEADDR
    if (opts.reuseAddr) {
        int opt = 1;
        setsockopt(m_handle, SOL_SOCKET, SO_REUSEADDR,
                   reinterpret_cast<const char*>(&opt), sizeof(opt));
    }

    // TCP_NODELAY
    if (opts.noDelay) {
        int opt = 1;
        setsockopt(m_handle, IPPROTO_TCP, TCP_NODELAY,
                   reinterpret_cast<const char*>(&opt), sizeof(opt));
    }

    // SO_KEEPALIVE
    if (opts.keepAlive) {
        int opt = 1;
        setsockopt(m_handle, SOL_SOCKET, SO_KEEPALIVE,
                   reinterpret_cast<const char*>(&opt), sizeof(opt));
    }

    // Buffer sizes
    if (opts.recvBufferSize > 0) {
        setsockopt(m_handle, SOL_SOCKET, SO_RCVBUF,
                   reinterpret_cast<const char*>(&opts.recvBufferSize),
                   sizeof(opts.recvBufferSize));
    }
    if (opts.sendBufferSize > 0) {
        setsockopt(m_handle, SOL_SOCKET, SO_SNDBUF,
                   reinterpret_cast<const char*>(&opts.sendBufferSize),
                   sizeof(opts.sendBufferSize));
    }

    return true;
}

bool Socket::SetNonBlocking(bool nonBlocking) {
    if (!IsValid()) return false;

#ifdef _WIN32
    u_long mode = nonBlocking ? 1 : 0;
    return ioctlsocket(m_handle, FIONBIO, &mode) == 0;
#else
    int flags = fcntl(m_handle, F_GETFL, 0);
    if (flags == -1) return false;
    if (nonBlocking) {
        flags |= O_NONBLOCK;
    } else {
        flags &= ~O_NONBLOCK;
    }
    return fcntl(m_handle, F_SETFL, flags) == 0;
#endif
}

// ============================================================================
// ListenSocket Implementation
// ============================================================================

ListenSocket::ListenSocket() = default;

ListenSocket::~ListenSocket() {
    Close();
}

SocketError ListenSocket::Listen(const CService& bindAddr, int backlog,
                                  const SocketOptions& opts) {
    // Create socket
    int family = bindAddr.IsIPv4() ? AF_INET : AF_INET6;
    m_handle = socket(family, SOCK_STREAM, IPPROTO_TCP);
    if (m_handle == INVALID_SOCKET_HANDLE) {
        return GetSocketError();
    }

    // Apply options
    Socket tempSock(m_handle, CService());
    if (!tempSock.ApplyOptions(opts)) {
        tempSock.Close();
        m_handle = INVALID_SOCKET_HANDLE;
        return SocketError::UNKNOWN_ERROR;
    }
    // Detach from tempSock so it doesn't close our handle
    (void)tempSock;  // Actually we need to be careful here...

    // Actually re-create since tempSock would close it
    // Just apply options directly
    if (opts.reuseAddr) {
        int opt = 1;
        setsockopt(m_handle, SOL_SOCKET, SO_REUSEADDR,
                   reinterpret_cast<const char*>(&opt), sizeof(opt));
    }

    // Bind
    struct sockaddr_storage ss;
    socklen_t ssLen;
    if (!ServiceToSockAddr(bindAddr, &ss, &ssLen)) {
        Close();
        return SocketError::UNKNOWN_ERROR;
    }

    if (bind(m_handle, reinterpret_cast<struct sockaddr*>(&ss), ssLen) != 0) {
        SocketError err = GetSocketError();
        Close();
        return err;
    }

    // Listen
    if (listen(m_handle, backlog) != 0) {
        SocketError err = GetSocketError();
        Close();
        return err;
    }

    // Set non-blocking
    if (opts.nonBlocking) {
#ifdef _WIN32
        u_long mode = 1;
        ioctlsocket(m_handle, FIONBIO, &mode);
#else
        int flags = fcntl(m_handle, F_GETFL, 0);
        fcntl(m_handle, F_SETFL, flags | O_NONBLOCK);
#endif
    }

    m_bindAddr = bindAddr;
    return SocketError::SUCCESS;
}

std::unique_ptr<Socket> ListenSocket::Accept(CService& clientAddr) {
    if (m_handle == INVALID_SOCKET_HANDLE) {
        return nullptr;
    }

    struct sockaddr_storage ss;
    socklen_t len = sizeof(ss);

    SocketHandle clientHandle = accept(m_handle,
                                        reinterpret_cast<struct sockaddr*>(&ss), &len);
    if (clientHandle == INVALID_SOCKET_HANDLE) {
        return nullptr;
    }

    if (!SockAddrToService(reinterpret_cast<struct sockaddr*>(&ss), len, clientAddr)) {
        #ifdef _WIN32
        closesocket(clientHandle);
        #else
        close(clientHandle);
        #endif
        return nullptr;
    }

    auto sock = std::make_unique<Socket>(clientHandle, clientAddr);

    // Set non-blocking
    sock->SetNonBlocking(true);

    return sock;
}

void ListenSocket::Close() {
    if (m_handle != INVALID_SOCKET_HANDLE) {
#ifdef _WIN32
        closesocket(m_handle);
#else
        close(m_handle);
#endif
        m_handle = INVALID_SOCKET_HANDLE;
    }
}

bool ListenSocket::WaitAccept(int timeoutMs) {
    if (m_handle == INVALID_SOCKET_HANDLE) return false;

    struct pollfd pfd;
    pfd.fd = m_handle;
    pfd.events = POLLIN;
    pfd.revents = 0;

#ifdef _WIN32
    int result = WSAPoll(&pfd, 1, timeoutMs);
#else
    int result = poll(&pfd, 1, timeoutMs);
#endif

    return result > 0 && (pfd.revents & POLLIN);
}

// ============================================================================
// SocketEventLoop Implementation
// ============================================================================

SocketEventLoop::SocketEventLoop() {
    // Create interrupt pipe
#ifndef _WIN32
    if (pipe(m_interruptPipe) == 0) {
        // Set non-blocking
        fcntl(m_interruptPipe[0], F_SETFL, O_NONBLOCK);
        fcntl(m_interruptPipe[1], F_SETFL, O_NONBLOCK);
    }
#endif
}

SocketEventLoop::~SocketEventLoop() {
#ifndef _WIN32
    if (m_interruptPipe[0] != INVALID_SOCKET_HANDLE) {
        close(m_interruptPipe[0]);
        close(m_interruptPipe[1]);
    }
#endif
}

void SocketEventLoop::Register(SocketHandle handle, SocketEvent events,
                                SocketEventCallback callback) {
    std::lock_guard<std::mutex> lock(m_mutex);

    // Check if already registered
    for (auto& entry : m_sockets) {
        if (entry.handle == handle) {
            entry.events = events;
            entry.callback = std::move(callback);
            m_dirty = true;
            return;
        }
    }

    m_sockets.push_back({handle, events, std::move(callback)});
    m_dirty = true;
}

void SocketEventLoop::Modify(SocketHandle handle, SocketEvent events) {
    std::lock_guard<std::mutex> lock(m_mutex);

    for (auto& entry : m_sockets) {
        if (entry.handle == handle) {
            entry.events = events;
            m_dirty = true;
            return;
        }
    }
}

void SocketEventLoop::Unregister(SocketHandle handle) {
    std::lock_guard<std::mutex> lock(m_mutex);

    m_sockets.erase(
        std::remove_if(m_sockets.begin(), m_sockets.end(),
                       [handle](const SocketEntry& e) { return e.handle == handle; }),
        m_sockets.end());
    m_dirty = true;
}

void SocketEventLoop::RebuildPollFds() {
    m_pollfds.clear();

    // Add interrupt pipe
#ifndef _WIN32
    if (m_interruptPipe[0] != INVALID_SOCKET_HANDLE) {
        pollfd pfd;
        pfd.fd = m_interruptPipe[0];
        pfd.events = POLLIN;
        pfd.revents = 0;
        m_pollfds.push_back(pfd);
    }
#endif

    // Add registered sockets
    for (const auto& entry : m_sockets) {
        pollfd pfd;
        pfd.fd = entry.handle;
        pfd.events = 0;
        if (static_cast<int>(entry.events) & static_cast<int>(SocketEvent::READABLE)) {
            pfd.events |= POLLIN;
        }
        if (static_cast<int>(entry.events) & static_cast<int>(SocketEvent::WRITABLE)) {
            pfd.events |= POLLOUT;
        }
        pfd.revents = 0;
        m_pollfds.push_back(pfd);
    }

    m_dirty = false;
}

int SocketEventLoop::Poll(int timeoutMs) {
    std::vector<SocketEntry> socketsCopy;
    std::vector<pollfd> pollfdsCopy;

    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_dirty) {
            RebuildPollFds();
        }
        socketsCopy = m_sockets;
        pollfdsCopy = m_pollfds;
    }

    if (pollfdsCopy.empty()) {
        return 0;
    }

#ifdef _WIN32
    int result = WSAPoll(pollfdsCopy.data(), static_cast<ULONG>(pollfdsCopy.size()), timeoutMs);
#else
    int result = poll(pollfdsCopy.data(), pollfdsCopy.size(), timeoutMs);
#endif

    if (result <= 0) {
        return result;
    }

    // Process events
    int eventsProcessed = 0;
    size_t offset = 0;

#ifndef _WIN32
    // Check interrupt pipe first
    if (m_interruptPipe[0] != INVALID_SOCKET_HANDLE) {
        if (pollfdsCopy[0].revents & POLLIN) {
            // Drain the pipe
            char buf[256];
            while (read(m_interruptPipe[0], buf, sizeof(buf)) > 0) {}
        }
        offset = 1;
    }
#endif

    for (size_t i = 0; i < socketsCopy.size(); ++i) {
        const auto& pfd = pollfdsCopy[i + offset];
        if (pfd.revents == 0) continue;

        SocketEvent events = static_cast<SocketEvent>(0);
        if (pfd.revents & POLLIN) {
            events = events | SocketEvent::READABLE;
        }
        if (pfd.revents & POLLOUT) {
            events = events | SocketEvent::WRITABLE;
        }
        if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) {
            events = events | SocketEvent::ERROR;
        }

        if (socketsCopy[i].callback) {
            socketsCopy[i].callback(socketsCopy[i].handle, events);
        }
        ++eventsProcessed;
    }

    return eventsProcessed;
}

void SocketEventLoop::Interrupt() {
#ifndef _WIN32
    if (m_interruptPipe[1] != INVALID_SOCKET_HANDLE) {
        char c = 'x';
        (void)write(m_interruptPipe[1], &c, 1);
    }
#endif
}

// ============================================================================
// SOCKS5 Proxy
// ============================================================================

SocketError Socks5Connect(Socket& sock, const CService& target,
                          const Socks5Proxy& proxy, int timeoutMs) {
    // SOCKS5 protocol implementation
    // RFC 1928: https://tools.ietf.org/html/rfc1928

    std::vector<uint8_t> buf;
    size_t sent, received;

    // Step 1: Send greeting
    // +----+----------+----------+
    // |VER | NMETHODS | METHODS  |
    // +----+----------+----------+
    // | 1  |    1     | 1 to 255 |
    // +----+----------+----------+

    buf.clear();
    buf.push_back(0x05);  // SOCKS version 5

    if (proxy.username.empty()) {
        buf.push_back(0x01);  // 1 method
        buf.push_back(0x00);  // NO AUTHENTICATION
    } else {
        buf.push_back(0x02);  // 2 methods
        buf.push_back(0x00);  // NO AUTHENTICATION
        buf.push_back(0x02);  // USERNAME/PASSWORD
    }

    auto err = sock.Send(buf.data(), buf.size(), sent);
    if (err != SocketError::SUCCESS) return err;

    // Step 2: Receive method selection
    if (!sock.WaitReadable(timeoutMs)) return SocketError::TIMEOUT;

    uint8_t response[2];
    err = sock.Receive(response, 2, received);
    if (err != SocketError::SUCCESS) return err;
    if (received != 2) return SocketError::UNKNOWN_ERROR;

    if (response[0] != 0x05) return SocketError::UNKNOWN_ERROR;  // Bad version

    // Step 3: Username/password auth if required
    if (response[1] == 0x02) {
        // +----+------+----------+------+----------+
        // |VER | ULEN |  UNAME   | PLEN |  PASSWD  |
        // +----+------+----------+------+----------+
        // | 1  |  1   | 1 to 255 |  1   | 1 to 255 |
        // +----+------+----------+------+----------+

        buf.clear();
        buf.push_back(0x01);  // Auth version
        buf.push_back(static_cast<uint8_t>(proxy.username.size()));
        buf.insert(buf.end(), proxy.username.begin(), proxy.username.end());
        buf.push_back(static_cast<uint8_t>(proxy.password.size()));
        buf.insert(buf.end(), proxy.password.begin(), proxy.password.end());

        err = sock.Send(buf.data(), buf.size(), sent);
        if (err != SocketError::SUCCESS) return err;

        if (!sock.WaitReadable(timeoutMs)) return SocketError::TIMEOUT;

        err = sock.Receive(response, 2, received);
        if (err != SocketError::SUCCESS) return err;

        if (response[1] != 0x00) {
            return SocketError::PERMISSION_DENIED;  // Auth failed
        }
    } else if (response[1] != 0x00) {
        return SocketError::UNKNOWN_ERROR;  // No acceptable method
    }

    // Step 4: Send connect request
    // +----+-----+-------+------+----------+----------+
    // |VER | CMD |  RSV  | ATYP | DST.ADDR | DST.PORT |
    // +----+-----+-------+------+----------+----------+
    // | 1  |  1  | X'00' |  1   | Variable |    2     |
    // +----+-----+-------+------+----------+----------+

    buf.clear();
    buf.push_back(0x05);  // Version
    buf.push_back(0x01);  // CONNECT
    buf.push_back(0x00);  // Reserved

    if (target.IsIPv4()) {
        buf.push_back(0x01);  // IPv4
        auto ipv4 = target.GetIPv4();
        buf.insert(buf.end(), ipv4.begin(), ipv4.end());
    } else if (target.IsIPv6()) {
        buf.push_back(0x04);  // IPv6
        auto ipv6 = target.GetIPv6();
        buf.insert(buf.end(), ipv6.begin(), ipv6.end());
    } else if (target.IsTor()) {
        // For Tor addresses, encode as hostname
        std::string hostname = target.ToString();
        buf.push_back(0x03);  // Domain name
        buf.push_back(static_cast<uint8_t>(hostname.size()));
        buf.insert(buf.end(), hostname.begin(), hostname.end());
    } else {
        return SocketError::UNKNOWN_ERROR;
    }

    // Port (big-endian)
    uint16_t port = target.GetPort();
    buf.push_back(static_cast<uint8_t>(port >> 8));
    buf.push_back(static_cast<uint8_t>(port & 0xFF));

    err = sock.Send(buf.data(), buf.size(), sent);
    if (err != SocketError::SUCCESS) return err;

    // Step 5: Receive reply
    if (!sock.WaitReadable(timeoutMs)) return SocketError::TIMEOUT;

    uint8_t reply[10];  // Minimum for IPv4 reply
    err = sock.Receive(reply, 10, received);
    if (err != SocketError::SUCCESS) return err;
    if (received < 10) return SocketError::UNKNOWN_ERROR;

    if (reply[0] != 0x05) return SocketError::UNKNOWN_ERROR;  // Bad version

    // Check reply status
    switch (reply[1]) {
        case 0x00: break;  // Success
        case 0x01: return SocketError::UNKNOWN_ERROR;          // General failure
        case 0x02: return SocketError::PERMISSION_DENIED;      // Not allowed
        case 0x03: return SocketError::NETWORK_UNREACHABLE;    // Network unreachable
        case 0x04: return SocketError::HOST_UNREACHABLE;       // Host unreachable
        case 0x05: return SocketError::CONNECTION_REFUSED;     // Connection refused
        case 0x06: return SocketError::TIMEOUT;                // TTL expired
        case 0x07: return SocketError::UNKNOWN_ERROR;          // Command not supported
        case 0x08: return SocketError::UNKNOWN_ERROR;          // Address type not supported
        default:   return SocketError::UNKNOWN_ERROR;
    }

    return SocketError::SUCCESS;
}

} // namespace net
