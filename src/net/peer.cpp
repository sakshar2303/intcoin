// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <net/peer.h>

#include <crypto/crypto.h>
#include <crypto/interface/random.h>
#include <util/logging.h>

#include <chrono>
#include <sstream>

namespace net {

// ============================================================================
// Time utilities
// ============================================================================

int64_t GetTime()
{
    return std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

int64_t GetTimeMicros()
{
    return std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::high_resolution_clock::now().time_since_epoch()).count();
}

uint64_t GetRandNonce()
{
    std::array<uint8_t, 8> buf;
    crypto::GetStrongRandomBytes(crypto::MutableByteSpan{buf.data(), buf.size()});

    uint64_t nonce = 0;
    for (size_t i = 0; i < 8; ++i) {
        nonce |= static_cast<uint64_t>(buf[i]) << (i * 8);
    }

    // Ensure non-zero
    if (nonce == 0) nonce = 1;
    return nonce;
}

// ============================================================================
// Peer implementation
// ============================================================================

Peer::Peer(PeerId id, const CAddress& addr, PeerDirection direction,
           std::unique_ptr<ITransport> transport)
    : m_id{id}
    , m_addr{addr}
    , m_direction{direction}
    , m_transport{std::move(transport)}
{
    m_stats.nConnectTime = GetTime();
}

Peer::~Peer() = default;

Peer::Peer(Peer&& other) noexcept
    : m_id{other.m_id}
    , m_addr{std::move(other.m_addr)}
    , m_direction{other.m_direction}
    , m_state{other.m_state.load()}
    , m_disconnectReason{other.m_disconnectReason.load()}
    , m_transport{std::move(other.m_transport)}
    , m_stats{std::move(other.m_stats)}
    , m_recvBuffer{std::move(other.m_recvBuffer)}
{
    std::lock_guard<std::mutex> lock(other.m_sendMutex);
    m_sendQueue = std::move(other.m_sendQueue);
}

Peer& Peer::operator=(Peer&& other) noexcept
{
    if (this != &other) {
        m_id = other.m_id;
        m_addr = std::move(other.m_addr);
        m_direction = other.m_direction;
        m_state.store(other.m_state.load());
        m_disconnectReason.store(other.m_disconnectReason.load());
        m_transport = std::move(other.m_transport);
        m_stats = std::move(other.m_stats);
        m_recvBuffer = std::move(other.m_recvBuffer);

        std::lock_guard<std::mutex> lock(other.m_sendMutex);
        std::lock_guard<std::mutex> lock2(m_sendMutex);
        m_sendQueue = std::move(other.m_sendQueue);
    }
    return *this;
}

PeerState Peer::GetState() const
{
    return m_state.load();
}

// Helper to convert PeerState to string for logging
static const char* PeerStateToString(PeerState state) {
    switch (state) {
        case PeerState::DISCONNECTED: return "DISCONNECTED";
        case PeerState::CONNECTING: return "CONNECTING";
        case PeerState::CONNECTED: return "CONNECTED";
        case PeerState::HANDSHAKING: return "HANDSHAKING";
        case PeerState::READY: return "READY";
        case PeerState::DISCONNECTING: return "DISCONNECTING";
        default: return "UNKNOWN";
    }
}

// Helper to convert DisconnectReason to string for logging
static const char* DisconnectReasonToStr(DisconnectReason reason) {
    switch (reason) {
        case DisconnectReason::NONE: return "NONE";
        case DisconnectReason::REQUESTED: return "REQUESTED";
        case DisconnectReason::PEER_REQUESTED: return "PEER_REQUESTED";
        case DisconnectReason::TIMEOUT_EXPIRED: return "TIMEOUT_EXPIRED";
        case DisconnectReason::PROTOCOL_ERROR: return "PROTOCOL_ERROR";
        case DisconnectReason::HANDSHAKE_FAILED: return "HANDSHAKE_FAILED";
        case DisconnectReason::MISBEHAVING: return "MISBEHAVING";
        case DisconnectReason::DUPLICATE_CONN: return "DUPLICATE_CONN";
        case DisconnectReason::TOO_MANY_CONNECTIONS: return "TOO_MANY_CONNECTIONS";
        case DisconnectReason::BANNED: return "BANNED";
        case DisconnectReason::SOCK_ERROR: return "SOCK_ERROR";
        case DisconnectReason::NETWORK_ERROR: return "NETWORK_ERROR";
        case DisconnectReason::CONNECTION_FAILED: return "CONNECTION_FAILED";
        case DisconnectReason::PEER_DISCONNECTED: return "PEER_DISCONNECTED";
        default: return "UNKNOWN";
    }
}

void Peer::SetState(PeerState state)
{
    PeerState oldState = m_state.load();
    m_state.store(state);

    if (oldState != state) {
        logging::GetLogger().Debug(logging::Category::NET, "peer.cpp:SetState",
            "Peer " + std::to_string(m_id) + " (" + m_addr.ToString() + ") state: " +
            PeerStateToString(oldState) + " -> " + PeerStateToString(state));
    }
}

bool Peer::IsConnected() const
{
    auto state = m_state.load();
    return state == PeerState::CONNECTED ||
           state == PeerState::HANDSHAKING ||
           state == PeerState::READY;
}

bool Peer::IsReady() const
{
    return m_state.load() == PeerState::READY;
}

void Peer::RequestDisconnect(DisconnectReason reason)
{
    DisconnectReason oldReason = m_disconnectReason.load();
    m_disconnectReason.store(reason);
    m_state.store(PeerState::DISCONNECTING);

    logging::GetLogger().Debug(logging::Category::NET, "peer.cpp:RequestDisconnect",
        "Peer " + std::to_string(m_id) + " (" + m_addr.ToString() + ") disconnect requested: " +
        DisconnectReasonToStr(reason) + " (was: " + DisconnectReasonToStr(oldReason) + ")");
}

bool Peer::ShouldDisconnect() const
{
    return m_state.load() == PeerState::DISCONNECTING ||
           m_disconnectReason.load() != DisconnectReason::NONE;
}

DisconnectReason Peer::GetDisconnectReason() const
{
    return m_disconnectReason.load();
}

void Peer::UpdateLastSend()
{
    m_stats.nLastSend = GetTime();
}

void Peer::UpdateLastRecv()
{
    m_stats.nLastRecv = GetTime();
}

bool Peer::QueueMessage(CNetMessage msg)
{
    std::lock_guard<std::mutex> lock(m_sendMutex);

    // Calculate message size (header + payload)
    size_t msgSize = MESSAGE_HEADER_SIZE + msg.payload.size();

    // Check if adding this message would exceed the limit
    if (m_sendQueueBytes + msgSize > MAX_SEND_QUEUE_SIZE) {
        logging::GetLogger().Debug(logging::Category::NET, "peer.cpp:QueueMessage",
            "Peer " + std::to_string(m_id) + " send queue full: queueBytes=" +
            std::to_string(m_sendQueueBytes) + " msgSize=" + std::to_string(msgSize) +
            " limit=" + std::to_string(MAX_SEND_QUEUE_SIZE));
        return false;  // Queue full, reject message
    }

    std::string cmdName = msg.header.GetCommand();
    logging::GetLogger().Debug(logging::Category::NET, "peer.cpp:QueueMessage",
        "Peer " + std::to_string(m_id) + " queued '" + cmdName + "' msg: size=" +
        std::to_string(msgSize) + " queueDepth=" + std::to_string(m_sendQueue.size() + 1) +
        " queueBytes=" + std::to_string(m_sendQueueBytes + msgSize));

    m_sendQueueBytes += msgSize;
    m_sendQueue.push(std::move(msg));
    return true;
}

bool Peer::HasMessagesToSend() const
{
    std::lock_guard<std::mutex> lock(m_sendMutex);
    return !m_sendQueue.empty();
}

std::optional<CNetMessage> Peer::GetNextMessage()
{
    std::lock_guard<std::mutex> lock(m_sendMutex);
    if (m_sendQueue.empty()) {
        return std::nullopt;
    }

    auto msg = std::move(m_sendQueue.front());
    m_sendQueue.pop();

    // Update tracked bytes
    size_t msgSize = MESSAGE_HEADER_SIZE + msg.payload.size();
    if (m_sendQueueBytes >= msgSize) {
        m_sendQueueBytes -= msgSize;
    } else {
        m_sendQueueBytes = 0;  // Safety: should never happen
    }

    return msg;
}

size_t Peer::GetSendQueueSize() const
{
    std::lock_guard<std::mutex> lock(m_sendMutex);
    return m_sendQueue.size();
}

size_t Peer::GetSendQueueBytes() const
{
    std::lock_guard<std::mutex> lock(m_sendMutex);
    return m_sendQueueBytes;
}

bool Peer::QueuePartialSend(const std::vector<uint8_t>& data, size_t offset)
{
    if (offset >= data.size()) {
        return true;  // Nothing to queue
    }

    std::lock_guard<std::mutex> lock(m_sendMutex);

    // Check size limit
    size_t remainingBytes = data.size() - offset;
    if (m_pendingSendBuffer.size() - m_pendingSendOffset + remainingBytes > MAX_SEND_QUEUE_SIZE) {
        return false;  // Would exceed limit
    }

    // Compact pending buffer if there's consumed data at the front
    if (m_pendingSendOffset > 0) {
        m_pendingSendBuffer.erase(m_pendingSendBuffer.begin(),
                                   m_pendingSendBuffer.begin() + m_pendingSendOffset);
        m_pendingSendOffset = 0;
    }

    // Append remaining bytes
    m_pendingSendBuffer.insert(m_pendingSendBuffer.end(),
                                data.begin() + offset, data.end());
    return true;
}

bool Peer::HasPendingSendData() const
{
    std::lock_guard<std::mutex> lock(m_sendMutex);
    return m_pendingSendBuffer.size() > m_pendingSendOffset;
}

const uint8_t* Peer::GetPendingSendData() const
{
    // Note: Caller must hold appropriate lock or ensure single-threaded access
    if (m_pendingSendBuffer.empty() || m_pendingSendOffset >= m_pendingSendBuffer.size()) {
        return nullptr;
    }
    return m_pendingSendBuffer.data() + m_pendingSendOffset;
}

size_t Peer::GetPendingSendSize() const
{
    std::lock_guard<std::mutex> lock(m_sendMutex);
    if (m_pendingSendOffset >= m_pendingSendBuffer.size()) {
        return 0;
    }
    return m_pendingSendBuffer.size() - m_pendingSendOffset;
}

void Peer::ConsumePendingSendData(size_t bytes)
{
    std::lock_guard<std::mutex> lock(m_sendMutex);

    m_pendingSendOffset += bytes;

    // If all data consumed, clear the buffer
    if (m_pendingSendOffset >= m_pendingSendBuffer.size()) {
        m_pendingSendBuffer.clear();
        m_pendingSendOffset = 0;
    }
}

bool Peer::AppendRecvData(const uint8_t* data, size_t len)
{
    // Calculate current logical size (unprocessed data)
    size_t currentSize = m_recvBuffer.size() - m_recvBufferOffset;

    // Check if adding this data would exceed the limit
    if (currentSize + len > MAX_RECV_BUFFER_SIZE) {
        logging::GetLogger().Debug(logging::Category::NET, "peer.cpp:AppendRecvData",
            "Peer " + std::to_string(m_id) + " recv buffer overflow: currentSize=" +
            std::to_string(currentSize) + " newLen=" + std::to_string(len) +
            " limit=" + std::to_string(MAX_RECV_BUFFER_SIZE));
        return false;  // Buffer would overflow, reject data
    }

    m_recvBuffer.insert(m_recvBuffer.end(), data, data + len);
    m_stats.nBytesRecv += len;
    return true;
}

void Peer::ConsumeRecvData(size_t len)
{
    size_t available = m_recvBuffer.size() - m_recvBufferOffset;

    if (len >= available) {
        // Consumed all data, reset buffer
        m_recvBuffer.clear();
        m_recvBufferOffset = 0;
    } else {
        // Advance offset (O(1) operation)
        m_recvBufferOffset += len;

        // Compact buffer if offset exceeds threshold to prevent unbounded growth
        // This amortizes the O(n) erase cost over many operations
        if (m_recvBufferOffset >= RECV_BUFFER_COMPACT_THRESHOLD) {
            m_recvBuffer.erase(m_recvBuffer.begin(),
                               m_recvBuffer.begin() + m_recvBufferOffset);
            m_recvBufferOffset = 0;
        }
    }
}

void Peer::SetVersionInfo(int32_t version, uint64_t services,
                          const std::string& subVer, int32_t height, bool relay)
{
    m_stats.nVersion = version;
    m_stats.nServices = services;
    m_stats.strSubVer = subVer;
    m_stats.nStartingHeight = height;
    m_stats.fRelay = relay;
}

void Peer::SendPing(uint64_t nonce)
{
    m_stats.nPingNonce = nonce;
    m_stats.nLastPing = GetTimeMicros();
}

bool Peer::ProcessPong(uint64_t nonce)
{
    if (nonce != m_stats.nPingNonce) {
        return false;
    }

    int64_t now = GetTimeMicros();
    m_stats.nPingTime = now - m_stats.nLastPing;
    m_stats.nLastPong = now;

    // Update min ping time
    if (m_stats.nMinPingTime == 0 || m_stats.nPingTime < m_stats.nMinPingTime) {
        m_stats.nMinPingTime = m_stats.nPingTime;
    }

    m_stats.nPingNonce = 0;
    return true;
}

std::string Peer::ToString() const
{
    std::ostringstream ss;
    ss << "peer=" << m_id
       << " addr=" << m_addr.ToString()
       << " " << (IsInbound() ? "inbound" : "outbound")
       << " version=" << m_stats.nVersion
       << " services=0x" << std::hex << m_stats.nServices << std::dec
       << " height=" << m_stats.nStartingHeight;

    if (!m_stats.strSubVer.empty()) {
        ss << " subver=" << m_stats.strSubVer;
    }

    return ss.str();
}

// ============================================================================
// Handshake state management
// ============================================================================

void Peer::StartHandshake()
{
    int64_t now = GetTime();
    m_handshakeState.handshakeStartTime.store(now);
    SetState(PeerState::HANDSHAKING);

    logging::GetLogger().Debug(logging::Category::NET, "peer.cpp:StartHandshake",
        "Peer " + std::to_string(m_id) + " (" + m_addr.ToString() + ") handshake started at t=" +
        std::to_string(now));
}

void Peer::MarkVersionSent()
{
    int64_t now = GetTime();
    m_handshakeState.versionSent.store(true);
    m_handshakeState.versionSentTime.store(now);

    // Initialize handshake start time if not set (compare_exchange for atomicity)
    int64_t expected = 0;
    m_handshakeState.handshakeStartTime.compare_exchange_strong(expected, now);

    logging::GetLogger().Debug(logging::Category::NET, "peer.cpp:MarkVersionSent",
        "Peer " + std::to_string(m_id) + " (" + m_addr.ToString() + ") VERSION sent");
}

void Peer::MarkVersionReceived()
{
    m_handshakeState.versionReceived.store(true);
    m_handshakeState.versionRecvTime.store(GetTime());

    logging::GetLogger().Debug(logging::Category::NET, "peer.cpp:MarkVersionReceived",
        "Peer " + std::to_string(m_id) + " (" + m_addr.ToString() + ") VERSION received");
}

void Peer::MarkVerackSent()
{
    m_handshakeState.verackSent.store(true);

    logging::GetLogger().Debug(logging::Category::NET, "peer.cpp:MarkVerackSent",
        "Peer " + std::to_string(m_id) + " (" + m_addr.ToString() + ") VERACK sent");
}

void Peer::MarkVerackReceived()
{
    m_handshakeState.verackReceived.store(true);

    logging::GetLogger().Debug(logging::Category::NET, "peer.cpp:MarkVerackReceived",
        "Peer " + std::to_string(m_id) + " (" + m_addr.ToString() + ") VERACK received");

    // If handshake is now complete, transition to READY state
    if (m_handshakeState.IsComplete()) {
        logging::GetLogger().Debug(logging::Category::NET, "peer.cpp:MarkVerackReceived",
            "Peer " + std::to_string(m_id) + " (" + m_addr.ToString() +
            ") protocol handshake complete - transitioning to READY");
        SetState(PeerState::READY);
    }
}

bool Peer::IsHandshakeTimedOut(int64_t timeoutSeconds) const
{
    return m_handshakeState.IsTimedOut(GetTime(), timeoutSeconds);
}

// ============================================================================
// PeerManager implementation
// ============================================================================

PeerId PeerManager::GeneratePeerId()
{
    return m_nextId.fetch_add(1);
}

bool PeerManager::AddPeer(std::unique_ptr<Peer> peer)
{
    if (!peer) return false;

    std::lock_guard<std::mutex> lock(m_mutex);

    PeerId id = peer->GetId();
    if (m_peers.count(id) > 0) {
        return false;
    }

    m_peers[id] = std::move(peer);
    return true;
}

std::unique_ptr<Peer> PeerManager::RemovePeer(PeerId id)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_peers.find(id);
    if (it == m_peers.end()) {
        return nullptr;
    }

    auto peer = std::move(it->second);
    m_peers.erase(it);
    return peer;
}

Peer* PeerManager::GetPeer(PeerId id)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_peers.find(id);
    if (it == m_peers.end()) {
        return nullptr;
    }

    return it->second.get();
}

const Peer* PeerManager::GetPeer(PeerId id) const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_peers.find(id);
    if (it == m_peers.end()) {
        return nullptr;
    }

    return it->second.get();
}

Peer* PeerManager::GetPeerByAddress(const CService& addr)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    for (auto& [id, peer] : m_peers) {
        // Compare as CService (IP + port)
        if (peer->GetAddress().ToString() == addr.ToString()) {
            return peer.get();
        }
    }

    return nullptr;
}

bool PeerManager::IsConnected(const CService& addr) const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    for (const auto& [id, peer] : m_peers) {
        if (peer->GetAddress().ToString() == addr.ToString() &&
            peer->IsConnected()) {
            return true;
        }
    }

    return false;
}

std::vector<PeerId> PeerManager::GetPeerIds() const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    std::vector<PeerId> ids;
    ids.reserve(m_peers.size());

    for (const auto& [id, peer] : m_peers) {
        ids.push_back(id);
    }

    return ids;
}

size_t PeerManager::GetPeerCount() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_peers.size();
}

size_t PeerManager::GetInboundCount() const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    size_t count = 0;
    for (const auto& [id, peer] : m_peers) {
        if (peer->IsInbound() && peer->IsConnected()) {
            ++count;
        }
    }

    return count;
}

size_t PeerManager::GetOutboundCount() const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    size_t count = 0;
    for (const auto& [id, peer] : m_peers) {
        if (peer->IsOutbound() && peer->IsConnected()) {
            ++count;
        }
    }

    return count;
}

void PeerManager::ForEachPeer(std::function<bool(Peer&)> func)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    for (auto& [id, peer] : m_peers) {
        if (!func(*peer)) {
            break;
        }
    }
}

void PeerManager::ForEachPeer(std::function<bool(const Peer&)> func) const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    for (const auto& [id, peer] : m_peers) {
        if (!func(*peer)) {
            break;
        }
    }
}

std::vector<PeerId> PeerManager::GetPeersWithPendingMessages() const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    std::vector<PeerId> ids;
    for (const auto& [id, peer] : m_peers) {
        if (peer->HasMessagesToSend() && peer->IsReady()) {
            ids.push_back(id);
        }
    }

    return ids;
}

void PeerManager::DisconnectAll(DisconnectReason reason)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    for (auto& [id, peer] : m_peers) {
        peer->RequestDisconnect(reason);
    }
}

// ============================================================================
// Peer rate limiting
// ============================================================================

// Rate window duration (1 second)
static constexpr int64_t RATE_WINDOW_SECONDS = 1;

// Seconds per day for ADDR rate limiting
static constexpr int64_t SECONDS_PER_DAY = 24 * 60 * 60;

bool Peer::IsSendThrottled(int64_t now) const
{
    if (m_stats.rateLimits.nMaxSendBytesPerSec == 0) {
        return false;  // Unlimited
    }

    const auto& state = m_stats.rateState;
    if (state.fSendThrottled && now < state.nThrottledUntil) {
        return true;
    }

    return false;
}

bool Peer::IsRecvThrottled(int64_t now) const
{
    if (m_stats.rateLimits.nMaxRecvBytesPerSec == 0) {
        return false;  // Unlimited
    }

    const auto& state = m_stats.rateState;
    if (state.fRecvThrottled && now < state.nThrottledUntil) {
        return true;
    }

    return false;
}

bool Peer::RecordBytesSent(uint64_t bytes, int64_t now)
{
    auto& state = m_stats.rateState;

    // Reset window if expired
    if (now - state.nWindowStart >= RATE_WINDOW_SECONDS) {
        state.ResetWindow(now);
    }

    state.nBytesSentInWindow += bytes;

    // Check limit
    if (m_stats.rateLimits.nMaxSendBytesPerSec > 0) {
        if (state.nBytesSentInWindow > m_stats.rateLimits.nMaxSendBytesPerSec) {
            state.fSendThrottled = true;
            state.nThrottledUntil = state.nWindowStart + RATE_WINDOW_SECONDS;

            logging::GetLogger().Debug(logging::Category::NET, "peer.cpp:RecordBytesSent",
                "Peer " + std::to_string(m_id) + " send throttled: bytes=" +
                std::to_string(state.nBytesSentInWindow) + " limit=" +
                std::to_string(m_stats.rateLimits.nMaxSendBytesPerSec));
            return false;
        }
    }

    state.fSendThrottled = false;
    return true;
}

bool Peer::RecordBytesRecv(uint64_t bytes, int64_t now)
{
    auto& state = m_stats.rateState;

    // Reset window if expired
    if (now - state.nWindowStart >= RATE_WINDOW_SECONDS) {
        state.ResetWindow(now);
    }

    state.nBytesRecvInWindow += bytes;

    // Check limit
    if (m_stats.rateLimits.nMaxRecvBytesPerSec > 0) {
        if (state.nBytesRecvInWindow > m_stats.rateLimits.nMaxRecvBytesPerSec) {
            state.fRecvThrottled = true;
            state.nThrottledUntil = state.nWindowStart + RATE_WINDOW_SECONDS;

            logging::GetLogger().Debug(logging::Category::NET, "peer.cpp:RecordBytesRecv",
                "Peer " + std::to_string(m_id) + " recv throttled: bytes=" +
                std::to_string(state.nBytesRecvInWindow) + " limit=" +
                std::to_string(m_stats.rateLimits.nMaxRecvBytesPerSec));
            return false;
        }
    }

    state.fRecvThrottled = false;
    return true;
}

bool Peer::RecordAddrMessage(uint32_t count, int64_t now)
{
    auto& state = m_stats.rateState;

    // Reset day counter if new day
    if (now - state.nAddrDayStart >= SECONDS_PER_DAY) {
        state.nAddrDayStart = now;
        state.nAddrCount = 0;
    }

    state.nAddrCount += count;

    bool withinLimit = state.nAddrCount <= m_stats.rateLimits.nMaxAddrPerDay;
    if (!withinLimit) {
        logging::GetLogger().Debug(logging::Category::NET, "peer.cpp:RecordAddrMessage",
            "Peer " + std::to_string(m_id) + " ADDR rate limit exceeded: count=" +
            std::to_string(state.nAddrCount) + " limit=" +
            std::to_string(m_stats.rateLimits.nMaxAddrPerDay) + "/day");
    }

    return withinLimit;
}

bool Peer::RecordInvItems(uint32_t count, int64_t now)
{
    auto& state = m_stats.rateState;

    // Reset second counter if new second
    if (now != state.nInvSecondStart) {
        state.nInvSecondStart = now;
        state.nInvCount = 0;
    }

    state.nInvCount += count;

    bool withinLimit = state.nInvCount <= m_stats.rateLimits.nMaxInvPerSec;
    if (!withinLimit) {
        logging::GetLogger().Debug(logging::Category::NET, "peer.cpp:RecordInvItems",
            "Peer " + std::to_string(m_id) + " INV rate limit exceeded: count=" +
            std::to_string(state.nInvCount) + " limit=" +
            std::to_string(m_stats.rateLimits.nMaxInvPerSec) + "/sec");
    }

    return withinLimit;
}

uint64_t Peer::GetSendRate() const
{
    const auto& state = m_stats.rateState;
    int64_t now = GetTime();

    if (now == state.nWindowStart) {
        return state.nBytesSentInWindow;
    }

    int64_t elapsed = now - state.nWindowStart;
    if (elapsed <= 0 || elapsed > RATE_WINDOW_SECONDS) {
        return 0;
    }

    return state.nBytesSentInWindow / static_cast<uint64_t>(elapsed);
}

uint64_t Peer::GetRecvRate() const
{
    const auto& state = m_stats.rateState;
    int64_t now = GetTime();

    if (now == state.nWindowStart) {
        return state.nBytesRecvInWindow;
    }

    int64_t elapsed = now - state.nWindowStart;
    if (elapsed <= 0 || elapsed > RATE_WINDOW_SECONDS) {
        return 0;
    }

    return state.nBytesRecvInWindow / static_cast<uint64_t>(elapsed);
}

} // namespace net
