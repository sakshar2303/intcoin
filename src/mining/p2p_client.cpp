// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <mining/p2p_client.h>

#include <consensus/params.h>
#include <crypto/crypto.h>
#include <crypto/interface/random.h>
#include <mining/coinbase.h>
#include <net/params.h>
#include <pow/difficulty.h>
#include <util/serialize.h>

#include <chrono>
#include <cstring>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace mining {

std::string P2PStateToString(P2PState state) {
    switch (state) {
        case P2PState::DISCONNECTED: return "DISCONNECTED";
        case P2PState::CONNECTING: return "CONNECTING";
        case P2PState::VERSION_SENT: return "VERSION_SENT";
        case P2PState::VERACK_RECEIVED: return "VERACK_RECEIVED";
        case P2PState::CONNECTED: return "CONNECTED";
        case P2PState::SYNCING_HEADERS: return "SYNCING_HEADERS";
        case P2PState::READY: return "READY";
        case P2PState::FAILED: return "FAILED";
        default: return "UNKNOWN";
    }
}

// ============================================================================
// P2PClient
// ============================================================================

P2PClient::P2PClient(const P2PClientConfig& config)
    : m_config{config}
{
    // Set network magic
    if (config.testnet) {
        m_magic = net::GetChainParams(net::ChainType::TESTNET).pchMessageStart;
    } else {
        m_magic = net::GetChainParams(net::ChainType::MAINNET).pchMessageStart;
    }

    // SECURITY: Generate cryptographically secure random nonce for self-connection
    // detection. Using a weak PRNG would allow attackers to predict nonces and
    // potentially forge self-connection detection responses.
    m_localNonce = crypto::GetRandomUInt64();

    m_recvBuffer.reserve(RECV_BUFFER_SIZE);
}

P2PClient::~P2PClient()
{
    Disconnect();
}

bool P2PClient::Connect()
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (m_state != P2PState::DISCONNECTED) {
        return false;
    }

    m_state = P2PState::CONNECTING;

    if (!CreateSocket()) {
        m_state = P2PState::FAILED;
        return false;
    }

    // Create V2 transport (post-quantum encrypted - only supported transport)
    m_transport = net::CreateTransport(m_magic, true);

    // Initiate V2 handshake
    std::vector<uint8_t> handshakeData;
    auto result = m_transport->InitiateHandshake(handshakeData);
    if (result != net::TransportResult::SUCCESS) {
        SetError("Failed to initiate V2 handshake");
        CloseSocket();
        m_state = P2PState::FAILED;
        return false;
    }

    // Send our public key
    if (!SendRaw(handshakeData)) {
        SetError("Failed to send V2 handshake data");
        CloseSocket();
        m_state = P2PState::FAILED;
        return false;
    }

    // Process handshake exchanges until established
    while (!m_transport->IsReady()) {
        size_t needed = m_transport->BytesNeeded();
        if (needed == 0) {
            break;
        }

        std::vector<uint8_t> recvData(needed);
        if (!RecvRaw(recvData)) {
            SetError("Failed to receive V2 handshake data");
            CloseSocket();
            m_state = P2PState::FAILED;
            return false;
        }

        size_t consumed = 0;
        std::vector<uint8_t> response;
        result = m_transport->ProcessHandshake(
            crypto::ByteSpan{recvData.data(), recvData.size()},
            consumed, response);

        if (result == net::TransportResult::HANDSHAKE_FAILED ||
            result == net::TransportResult::PROTOCOL_ERROR) {
            SetError("V2 handshake failed");
            CloseSocket();
            m_state = P2PState::FAILED;
            return false;
        }

        // Send response if any
        if (!response.empty()) {
            if (!SendRaw(response)) {
                SetError("Failed to send V2 handshake response");
                CloseSocket();
                m_state = P2PState::FAILED;
                return false;
            }
        }
    }

    // Send version message
    SendVersion();
    m_state = P2PState::VERSION_SENT;

    return true;
}

void P2PClient::Disconnect()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    CloseSocket();
    m_transport.reset();
    m_state = P2PState::DISCONNECTED;
    m_headers.clear();
    m_bestHeight = 0;
    m_bestBlockHash.SetNull();
}

bool P2PClient::IsConnected() const
{
    P2PState state = m_state.load();
    return state == P2PState::CONNECTED ||
           state == P2PState::SYNCING_HEADERS ||
           state == P2PState::READY;
}

bool P2PClient::IsReady() const
{
    return m_state.load() == P2PState::READY;
}

P2PState P2PClient::GetState() const
{
    return m_state.load();
}

std::optional<CBlockHeader> P2PClient::GetBestHeader() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_headers.empty()) {
        return std::nullopt;
    }
    return m_headers.back();
}

int32_t P2PClient::GetBestHeight() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_bestHeight;
}

uint256 P2PClient::GetBestBlockHash() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_bestBlockHash;
}

uint32_t P2PClient::GetCurrentBits() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_headers.empty()) {
        return 0;
    }
    return m_headers.back().nBits;
}

std::optional<CBlockHeader> P2PClient::GetHeaderByHeight(int32_t height) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_headers.empty() || height < 0 || height > m_bestHeight) {
        return std::nullopt;
    }

    // Calculate the first stored height: m_headers[0] is at this height
    // m_headers stores sequential headers, and m_bestHeight is the tip height
    int32_t firstStoredHeight = m_bestHeight - static_cast<int32_t>(m_headers.size()) + 1;

    if (height < firstStoredHeight) {
        // Header was evicted
        return std::nullopt;
    }

    size_t index = static_cast<size_t>(height - firstStoredHeight);
    if (index >= m_headers.size()) {
        return std::nullopt;
    }

    return m_headers[index];
}

uint32_t P2PClient::GetNextWorkRequired() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_headers.empty()) {
        return 0;
    }

    // Get consensus params based on network
    const Consensus::Params params = m_config.testnet
        ? Consensus::TestnetParams()
        : Consensus::MainnetParams();

    const CBlockHeader& tipHeader = m_headers.back();
    int32_t nextHeight = m_bestHeight + 1;

    // Calculate first stored height for the callback
    int32_t firstStoredHeight = m_bestHeight - static_cast<int32_t>(m_headers.size()) + 1;

    // Create a callback to retrieve headers by height
    auto getHeader = [this, firstStoredHeight](int h) -> CBlockHeader {
        if (h < firstStoredHeight || h > m_bestHeight) {
            // Return empty header if not available
            return CBlockHeader();
        }
        size_t index = static_cast<size_t>(h - firstStoredHeight);
        if (index >= m_headers.size()) {
            return CBlockHeader();
        }
        return m_headers[index];
    };

    return mining::GetNextWorkRequiredV5(&tipHeader, nextHeight, params, getHeader);
}

bool P2PClient::SubmitBlock(const CBlock& block)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!IsConnected()) {
        SetError("Not connected");
        return false;
    }

    // Announce block via INV
    std::vector<net::CInv> inv;
    inv.emplace_back(net::InvType::MSG_BLOCK, block.GetHash());
    SendInv(inv);

    // Send the full block
    SendBlock(block);

    // Track pending block
    m_pendingBlocks.push_back(block.GetHash());

    return true;
}

void P2PClient::SetNewTipCallback(NewTipCallback callback)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_newTipCallback = std::move(callback);
}

void P2PClient::SetBlockAcceptedCallback(BlockAcceptedCallback callback)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_blockAcceptedCallback = std::move(callback);
}

void P2PClient::RequestHeaders()
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!IsConnected()) {
        return;
    }

    m_state = P2PState::SYNCING_HEADERS;

    auto locator = GetBlockLocator();
    SendGetHeaders(locator, uint256());
}

std::string P2PClient::GetPeerInfo() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_config.host + ":" + std::to_string(m_config.port) +
           " [" + P2PStateToString(m_state) + "]";
}

std::string P2PClient::GetLastError() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_lastError;
}

void P2PClient::ProcessIO()
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (m_socket < 0) {
        return;
    }

    // Try to receive messages
    while (true) {
        auto msg = RecvMessage();
        if (!msg) {
            break;
        }
        HandleMessage(*msg);
    }
}

// ============================================================================
// Socket operations
// ============================================================================

bool P2PClient::CreateSocket()
{
    struct addrinfo hints{}, *result;
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;

    std::string portStr = std::to_string(m_config.port);
    int err = getaddrinfo(m_config.host.c_str(), portStr.c_str(), &hints, &result);
    if (err != 0) {
        SetError("Failed to resolve host: " + m_config.host);
        return false;
    }

    m_socket = socket(result->ai_family, result->ai_socktype, result->ai_protocol);
    if (m_socket < 0) {
        freeaddrinfo(result);
        SetError("Failed to create socket");
        return false;
    }

    // Set receive timeout
    struct timeval tv;
    tv.tv_sec = 30;
    tv.tv_usec = 0;
    setsockopt(m_socket, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));

    if (::connect(m_socket, result->ai_addr, result->ai_addrlen) < 0) {
        freeaddrinfo(result);
        CloseSocket();
        SetError("Failed to connect to " + m_config.host + ":" + std::to_string(m_config.port));
        return false;
    }

    freeaddrinfo(result);
    return true;
}

void P2PClient::CloseSocket()
{
    if (m_socket >= 0) {
#ifdef _WIN32
        closesocket(m_socket);
#else
        close(m_socket);
#endif
        m_socket = -1;
    }
}

bool P2PClient::SendRaw(const std::vector<uint8_t>& data)
{
    if (m_socket < 0 || data.empty()) {
        return false;
    }

    size_t sent = 0;
    while (sent < data.size()) {
        ssize_t n = send(m_socket, reinterpret_cast<const char*>(data.data() + sent),
                         data.size() - sent, 0);
        if (n <= 0) {
            return false;
        }
        sent += n;
    }
    return true;
}

bool P2PClient::RecvRaw(std::vector<uint8_t>& data)
{
    if (m_socket < 0 || data.empty()) {
        return false;
    }

    size_t received = 0;
    while (received < data.size()) {
        size_t remaining = data.size() - received;  // Safe: received < data.size() verified by loop condition
        ssize_t n = recv(m_socket, reinterpret_cast<char*>(data.data() + received),
                         remaining, 0);
        if (n <= 0) {
            return false;
        }
        received += n;
    }
    return true;
}

bool P2PClient::SendNetMessage(const net::CNetMessage& msg)
{
    if (!m_transport) {
        return false;
    }

    std::vector<uint8_t> data;
    auto result = m_transport->EncryptMessage(msg, data);
    if (result != net::TransportResult::SUCCESS) {
        return false;
    }

    return SendRaw(data);
}

std::optional<net::CNetMessage> P2PClient::RecvMessage()
{
    if (!m_transport || m_socket < 0) {
        return std::nullopt;
    }

    // Check if data available
    fd_set readfds;
    FD_ZERO(&readfds);
    FD_SET(m_socket, &readfds);

    struct timeval tv;
    tv.tv_sec = 0;
    tv.tv_usec = 100000;  // 100ms timeout

    int ready = select(m_socket + 1, &readfds, nullptr, nullptr, &tv);
    if (ready <= 0) {
        return std::nullopt;
    }

    // Read available data
    std::vector<uint8_t> buffer(4096);
    ssize_t n = recv(m_socket, reinterpret_cast<char*>(buffer.data()),
                     buffer.size(), 0);
    if (n <= 0) {
        return std::nullopt;
    }

    // Append to receive buffer
    m_recvBuffer.insert(m_recvBuffer.end(), buffer.begin(), buffer.begin() + n);

    // Try to decrypt a message
    net::CNetMessage msg;
    size_t consumed = 0;
    auto result = m_transport->DecryptMessage(
        crypto::ByteSpan{m_recvBuffer.data(), m_recvBuffer.size()},
        consumed, msg);

    if (result == net::TransportResult::SUCCESS) {
        // Remove consumed data
        m_recvBuffer.erase(m_recvBuffer.begin(), m_recvBuffer.begin() + consumed);
        return msg;
    }

    return std::nullopt;
}

// ============================================================================
// Message sending
// ============================================================================

void P2PClient::SendVersion()
{
    int64_t nTime = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();

    net::CVersionMessage version;
    version.nVersion = net::PROTOCOL_VERSION;
    version.nServices = net::NODE_NETWORK | net::NODE_PQ;
    version.nTime = nTime;
    version.nNonce = m_localNonce;
    version.strSubVer = m_config.userAgent;
    version.nStartingHeight = m_config.startingHeight;
    version.fRelay = false;  // We don't want TX relay

    auto msg = net::MakeMessage(m_magic, net::msg::VERSION, version);
    SendNetMessage(msg);
}

void P2PClient::SendVerack()
{
    net::CNetMessage msg(m_magic, net::msg::VERACK, {});
    SendNetMessage(msg);
}

void P2PClient::SendGetHeaders(const std::vector<uint256>& locator, const uint256& hashStop)
{
    net::CGetHeadersMessage getHeaders;
    getHeaders.locator.vHave = locator;
    getHeaders.hashStop = hashStop;

    auto msg = net::MakeMessage(m_magic, net::msg::GETHEADERS, getHeaders);
    SendNetMessage(msg);
}

void P2PClient::SendInv(const std::vector<net::CInv>& inv)
{
    net::CInvMessage invMsg;
    invMsg.vInv = inv;

    auto msg = net::MakeMessage(m_magic, net::msg::INV, invMsg);
    SendNetMessage(msg);
}

void P2PClient::SendBlock(const CBlock& block)
{
    auto msg = net::MakeMessage(m_magic, net::msg::BLOCK, block);
    SendNetMessage(msg);
}

void P2PClient::SendPong(uint64_t nonce)
{
    net::CPongMessage pong(nonce);
    auto msg = net::MakeMessage(m_magic, net::msg::PONG, pong);
    SendNetMessage(msg);
}

// ============================================================================
// Message handling
// ============================================================================

void P2PClient::HandleMessage(const net::CNetMessage& msg)
{
    std::string command = msg.GetCommand();

    if (command == net::msg::VERSION) {
        HandleVersion(msg.payload);
    } else if (command == net::msg::VERACK) {
        HandleVerack();
    } else if (command == net::msg::HEADERS) {
        HandleHeaders(msg.payload);
    } else if (command == net::msg::INV) {
        HandleInv(msg.payload);
    } else if (command == net::msg::PING) {
        HandlePing(msg.payload);
    } else if (command == net::msg::REJECT) {
        HandleReject(msg.payload);
    }
    // Ignore other messages
}

void P2PClient::HandleVersion(const std::vector<uint8_t>& payload)
{
    VectorReader reader(payload, 0);
    net::CVersionMessage version;
    version.Unserialize(reader);

    // Check for self-connection
    if (version.nNonce == m_localNonce) {
        SetError("Self-connection detected");
        m_state = P2PState::FAILED;
        return;
    }

    // Send verack
    SendVerack();
}

void P2PClient::HandleVerack()
{
    if (m_state == P2PState::VERSION_SENT) {
        m_state = P2PState::CONNECTED;

        // Request headers
        RequestHeaders();
    }
}

void P2PClient::HandleHeaders(const std::vector<uint8_t>& payload)
{
    VectorReader reader(payload, 0);
    net::CHeadersMessage headers;
    headers.Unserialize(reader);

    if (headers.vHeaders.empty()) {
        // No more headers, we're synced
        m_state = P2PState::READY;
        return;
    }

    // SECURITY: Check header storage limit to prevent memory exhaustion attacks.
    // A malicious peer could send unlimited headers to consume memory.
    if (m_headers.size() + headers.vHeaders.size() > MAX_STORED_HEADERS) {
        // Evict oldest headers to make room for new ones
        // Keep the most recent headers as they are more useful for mining
        size_t toEvict = (m_headers.size() + headers.vHeaders.size()) - MAX_STORED_HEADERS;
        if (toEvict > 0 && toEvict < m_headers.size()) {
            m_headers.erase(m_headers.begin(), m_headers.begin() + toEvict);
        }
    }

    // Append headers
    for (const auto& header : headers.vHeaders) {
        // Double-check we don't exceed limit
        if (m_headers.size() >= MAX_STORED_HEADERS) {
            // Evict oldest header
            m_headers.erase(m_headers.begin());
        }
        m_headers.push_back(header);
        m_bestHeight++;
        m_bestBlockHash = header.GetHash();
    }

    // Notify callback
    if (m_newTipCallback && !m_headers.empty()) {
        m_newTipCallback(m_headers.back(), m_bestHeight);
    }

    // Request more if we got a full batch
    if (headers.vHeaders.size() == net::CHeadersMessage::MAX_HEADERS) {
        auto locator = GetBlockLocator();
        SendGetHeaders(locator, uint256());
    } else {
        // Sync complete
        m_state = P2PState::READY;
    }
}

void P2PClient::HandleInv(const std::vector<uint8_t>& payload)
{
    VectorReader reader(payload, 0);
    net::CInvMessage inv;
    inv.Unserialize(reader);

    // Look for new block announcements
    for (const auto& item : inv.vInv) {
        if (item.type == net::InvType::MSG_BLOCK) {
            // New block announced, request headers
            auto locator = GetBlockLocator();
            SendGetHeaders(locator, item.hash);
        }
    }
}

void P2PClient::HandlePing(const std::vector<uint8_t>& payload)
{
    VectorReader reader(payload, 0);
    net::CPingMessage ping;
    ping.Unserialize(reader);

    SendPong(ping.nNonce);
}

void P2PClient::HandleReject(const std::vector<uint8_t>& payload)
{
    VectorReader reader(payload, 0);
    net::CRejectMessage reject;
    reject.Unserialize(reader);

    // Check if this is a block rejection
    if (reject.strMessage == "block") {
        // Check if it's one of our submitted blocks
        auto it = std::find(m_pendingBlocks.begin(), m_pendingBlocks.end(), reject.hashData);
        if (it != m_pendingBlocks.end()) {
            m_pendingBlocks.erase(it);

            if (m_blockAcceptedCallback) {
                m_blockAcceptedCallback(reject.hashData, false);
            }
        }
    }

    SetError("Reject: " + reject.strMessage + " - " + reject.strReason);
}

std::vector<uint256> P2PClient::GetBlockLocator() const
{
    std::vector<uint256> locator;

    if (m_headers.empty()) {
        // Start from genesis
        return locator;
    }

    // Add hashes at exponentially decreasing intervals
    int step = 1;
    int index = static_cast<int>(m_headers.size()) - 1;

    while (index >= 0) {
        locator.push_back(m_headers[index].GetHash());

        if (locator.size() >= 10) {
            step *= 2;
        }

        index -= step;
    }

    return locator;
}

void P2PClient::SetError(const std::string& error)
{
    m_lastError = error;
}

// ============================================================================
// Block Template
// ============================================================================

std::optional<P2PBlockTemplate> CreateP2PBlockTemplate(
    const P2PClient& client,
    const CScript& coinbaseScript,
    const std::string& coinbaseMsg)
{
    if (!client.IsReady()) {
        return std::nullopt;
    }

    auto bestHeader = client.GetBestHeader();
    if (!bestHeader) {
        return std::nullopt;
    }

    P2PBlockTemplate tmpl;
    tmpl.height = client.GetBestHeight() + 1;
    // Use GetNextWorkRequired() to compute proper difficulty for the NEXT block
    // (not the tip's nBits which would cause difficulty to never adjust)
    tmpl.nBits = client.GetNextWorkRequired();

    // Build header
    tmpl.header.nVersion = bestHeader->nVersion;
    tmpl.header.hashPrevBlock = bestHeader->GetHash();
    tmpl.header.nTime = static_cast<uint32_t>(
        std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count());
    tmpl.header.nBits = tmpl.nBits;
    tmpl.header.nNonce = 0;

    // Create coinbase transaction
    CMutableTransaction coinbase;
    coinbase.nVersion = 2;

    // Coinbase input
    CTxIn coinbaseIn;
    coinbaseIn.prevout.hash.SetNull();
    coinbaseIn.prevout.n = 0xFFFFFFFF;

    // Height in scriptSig (BIP34)
    CScript scriptSig;
    scriptSig << tmpl.height;
    if (!coinbaseMsg.empty()) {
        scriptSig << std::vector<uint8_t>(coinbaseMsg.begin(), coinbaseMsg.end());
    }
    coinbaseIn.scriptSig = scriptSig;
    coinbase.vin.push_back(coinbaseIn);

    // Coinbase output with proper subsidy from consensus params
    const Consensus::Params& params = client.IsTestnet()
        ? Consensus::TestnetParams()
        : Consensus::MainnetParams();
    CTxOut coinbaseOut;
    coinbaseOut.nValue = params.GetBlockSubsidy(tmpl.height);
    coinbaseOut.scriptPubKey = coinbaseScript;
    coinbase.vout.push_back(coinbaseOut);

    // Store coinbase transaction and compute merkle root
    tmpl.coinbaseTx = MakeTransactionRef(std::move(coinbase));
    tmpl.header.hashMerkleRoot = tmpl.coinbaseTx->GetHash();

    return tmpl;
}

} // namespace mining
