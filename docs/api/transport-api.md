# Layer 6: Connection & Transport API Reference

This document describes the connection and transport layer APIs for INTcoin, including post-quantum encrypted transport, peer management, and connection orchestration.

## Table of Contents

1. [Transport Layer](#transport-layer)
2. [Peer Management](#peer-management)
3. [Connection Manager](#connection-manager)

---

## Transport Layer

**Header:** `<net/transport.h>`

### Transport Versions

```cpp
enum class TransportVersion {
    V1 = 1,  // Unencrypted (legacy, for testing only)
    V2 = 2,  // Post-quantum encrypted (Kyber1024 + ChaCha20-Poly1305)
};
```

### Transport States

```cpp
enum class TransportState {
    AWAITING_KEY,           // Waiting for peer's ephemeral public key
    KEY_SENT,               // Sent our ephemeral public key
    AWAITING_CIPHERTEXT,    // Waiting for peer's KEM ciphertext
    CIPHERTEXT_SENT,        // Sent KEM ciphertext
    ESTABLISHED,            // Session keys derived, ready for encryption
    FAILED,                 // Handshake failed
};
```

### Transport Results

```cpp
enum class TransportResult {
    SUCCESS,
    NEED_MORE_DATA,         // Need more bytes to complete operation
    INVALID_STATE,          // Operation not valid in current state
    HANDSHAKE_FAILED,       // Handshake failed
    DECRYPTION_FAILED,      // Message decryption failed
    MESSAGE_TOO_LARGE,      // Message exceeds maximum size
    PROTOCOL_ERROR,         // Protocol violation
};
```

### ITransport Interface

Abstract transport interface for sending/receiving messages.

```cpp
class ITransport {
public:
    virtual TransportVersion Version() const = 0;
    virtual TransportState State() const = 0;
    virtual bool IsReady() const = 0;
    virtual std::array<uint8_t, 32> GetSessionId() const = 0;

    virtual TransportResult ProcessHandshake(
        crypto::ByteSpan data,
        size_t& bytesConsumed,
        std::vector<uint8_t>& response) = 0;

    virtual TransportResult InitiateHandshake(std::vector<uint8_t>& data) = 0;

    virtual TransportResult EncryptMessage(
        const CNetMessage& msg,
        std::vector<uint8_t>& data) = 0;

    virtual TransportResult DecryptMessage(
        crypto::ByteSpan data,
        size_t& bytesConsumed,
        CNetMessage& msg) = 0;

    virtual size_t BytesNeeded() const = 0;
};
```

### V1Transport

Unencrypted legacy transport (for testing/regtest).

```cpp
class V1Transport : public ITransport {
public:
    explicit V1Transport(const std::array<uint8_t, 4>& magic);
};
```

### V2Transport

Post-quantum encrypted transport using Kyber1024 + ChaCha20-Poly1305.

```cpp
class V2Transport : public ITransport {
public:
    V2Transport(const std::array<uint8_t, 4>& magic, bool initiator);

    const crypto::PublicKeyBytes& GetPeerPublicKey() const;
};
```

**V2 Handshake Flow:**

```
Initiator (client):                    Responder (server):
1. Generate ephemeral keypair
2. Send public key (1568 bytes)  -->
                                       3. Generate ephemeral keypair
                                       4. Send public key (1568 bytes)
                                  <--
5. Encapsulate to server's pk
6. Send ciphertext (1568 bytes)  -->
                                       7. Decapsulate ciphertext
                                       8. Encapsulate to client's pk
                                       9. Send ciphertext (1568 bytes)
                                  <--
10. Decapsulate ciphertext
11. Derive session keys from both shared secrets
```

### Factory Function

```cpp
std::unique_ptr<ITransport> CreateTransport(
    const std::array<uint8_t, 4>& magic,
    bool v2,
    bool initiator);
```

### Transport Constants

| Constant | Value | Description |
|----------|-------|-------------|
| `V2_PUBKEY_SIZE` | 1568 | Kyber1024 public key size |
| `V2_CIPHERTEXT_SIZE` | 1568 | Kyber1024 ciphertext size |
| `V2_TAG_SIZE` | 16 | ChaCha20-Poly1305 tag size |
| `V2_OVERHEAD` | 19 | Per-message overhead (3 + 16 bytes) |
| `V2_MAX_CONTENTS` | 4 MB | Maximum decrypted message size |

---

## Peer Management

**Header:** `<net/peer.h>`

### Peer States

```cpp
enum class PeerState {
    DISCONNECTED,       // Not connected
    CONNECTING,         // TCP connection in progress
    CONNECTED,          // TCP connected, handshake pending
    HANDSHAKING,        // Protocol handshake in progress
    READY,              // Fully connected and ready
    DISCONNECTING,      // Disconnect in progress
};
```

### Connection Direction

```cpp
enum class ConnectionDirection {
    INBOUND,            // Peer connected to us
    OUTBOUND,           // We connected to peer
};
```

### Disconnect Reasons

```cpp
enum class DisconnectReason {
    NONE,
    REQUESTED,          // We requested disconnect
    PEER_REQUESTED,     // Peer requested disconnect
    TIMEOUT,            // Connection timed out
    PROTOCOL_ERROR,     // Protocol violation
    HANDSHAKE_FAILED,   // Handshake failed
    MISBEHAVING,        // Peer misbehaved
    DUPLICATE,          // Duplicate connection
    TOO_MANY_CONNECTIONS,
    BANNED,
    SOCKET_ERROR,
};
```

### PeerStats

Statistics for a peer connection.

```cpp
struct PeerStats {
    uint64_t nBytesSent{0};
    uint64_t nBytesRecv{0};
    uint64_t nMessagesSent{0};
    uint64_t nMessagesRecv{0};
    int64_t nConnectTime{0};
    int64_t nLastSend{0};
    int64_t nLastRecv{0};
    int64_t nLastPing{0};
    int64_t nLastPong{0};
    int64_t nPingTime{0};           // Microseconds
    int64_t nMinPingTime{0};
    uint64_t nPingNonce{0};
    int32_t nVersion{0};
    uint64_t nServices{0};
    std::string strSubVer;
    int32_t nStartingHeight{0};
    bool fRelay{true};
};
```

### Peer

Represents a connection to a peer.

```cpp
class Peer {
public:
    Peer(PeerId id, const CAddress& addr, ConnectionDirection direction,
         std::unique_ptr<ITransport> transport);

    // Identification
    PeerId GetId() const;
    const CAddress& GetAddress() const;
    ConnectionDirection GetDirection() const;
    bool IsInbound() const;
    bool IsOutbound() const;

    // State
    PeerState GetState() const;
    void SetState(PeerState state);
    bool IsConnected() const;
    bool IsReady() const;

    // Disconnect
    void RequestDisconnect(DisconnectReason reason);
    bool ShouldDisconnect() const;
    DisconnectReason GetDisconnectReason() const;

    // Transport
    ITransport& GetTransport();
    TransportVersion GetTransportVersion() const;

    // Statistics
    const PeerStats& GetStats() const;

    // Message queue
    void QueueMessage(CNetMessage msg);
    bool HasMessagesToSend() const;
    std::optional<CNetMessage> GetNextMessage();

    // Version info
    void SetVersionInfo(int32_t version, uint64_t services,
                        const std::string& subVer, int32_t height, bool relay);
    bool HasVersionInfo() const;

    // Ping management
    void SendPing(uint64_t nonce);
    bool HasOutstandingPing() const;
    bool ProcessPong(uint64_t nonce);
    int64_t GetPingTime() const;

    // Service flags
    bool HasService(ServiceFlags flag) const;
    bool SupportsPostQuantum() const;

    std::string ToString() const;
};
```

### PeerManager

Tracks all connected peers.

```cpp
class PeerManager {
public:
    PeerId GeneratePeerId();
    bool AddPeer(std::unique_ptr<Peer> peer);
    std::unique_ptr<Peer> RemovePeer(PeerId id);
    Peer* GetPeer(PeerId id);
    Peer* GetPeerByAddress(const CService& addr);
    bool IsConnected(const CService& addr) const;

    std::vector<PeerId> GetPeerIds() const;
    size_t GetPeerCount() const;
    size_t GetInboundCount() const;
    size_t GetOutboundCount() const;

    void ForEachPeer(std::function<bool(Peer&)> func);
    std::vector<PeerId> GetPeersWithPendingMessages() const;
    void DisconnectAll(DisconnectReason reason);
};
```

### Time Utilities

```cpp
int64_t GetTime();           // Unix timestamp in seconds
int64_t GetTimeMicros();     // Microseconds
uint64_t GetRandNonce();     // Random nonce for ping/pong
```

---

## Connection Manager

**Header:** `<net/connman.h>`

### ConnmanOptions

Configuration options for the connection manager.

```cpp
struct ConnmanOptions {
    ChainType chainType{ChainType::MAINNET};
    int nMaxOutbound{MAX_OUTBOUND_CONNECTIONS};  // 8
    int nMaxInbound{MAX_INBOUND_CONNECTIONS};    // 125
    bool fV2Transport{true};   // Prefer V2 encrypted transport
    bool fListen{true};
    uint16_t nListenPort{0};   // 0 = use default for chain
    int64_t nConnectTimeout{CONNECTION_TIMEOUT};
    int64_t nPingInterval{PING_INTERVAL};
    std::vector<CService> vSeedNodes;
    std::vector<CService> vBindAddrs;
    std::vector<CSubNet> vWhitelist;
};
```

### ConnmanStats

Connection manager statistics.

```cpp
struct ConnmanStats {
    size_t nPeers{0};
    size_t nInbound{0};
    size_t nOutbound{0};
    uint64_t nTotalBytesSent{0};
    uint64_t nTotalBytesRecv{0};
    int64_t nStartTime{0};
};
```

### Callbacks

```cpp
using ConnectionCallback = std::function<void(PeerId, bool inbound)>;
using DisconnectionCallback = std::function<void(PeerId, DisconnectReason)>;
using MessageCallback = std::function<void(PeerId, const CNetMessage&)>;
```

### ConnectionManager

Orchestrates all network connections.

```cpp
class ConnectionManager {
public:
    ConnectionManager(const ConnmanOptions& options, BanMan* banman = nullptr);

    // Lifecycle
    bool Start();
    void Stop();
    bool IsRunning() const;

    // Chain parameters
    const ChainParams& GetChainParams() const;

    // Connection management
    PeerId Connect(const CService& addr);
    void Disconnect(PeerId id, DisconnectReason reason = DisconnectReason::REQUESTED);
    void DisconnectAll();

    // Peer access
    Peer* GetPeer(PeerId id);
    std::vector<PeerId> GetPeerIds() const;
    size_t GetPeerCount() const;
    ConnmanStats GetStats() const;

    // Messaging
    bool SendMessage(PeerId id, CNetMessage msg);
    void BroadcastMessage(const CNetMessage& msg,
                          std::function<bool(const Peer&)> filter = nullptr);

    template<typename T>
    bool SendTypedMessage(PeerId id, std::string_view command, const T& payload);

    // Callbacks
    void SetConnectionCallback(ConnectionCallback callback);
    void SetDisconnectionCallback(DisconnectionCallback callback);
    void SetMessageCallback(MessageCallback callback);

    // I/O processing
    void ProcessIO();
    size_t ProcessPeerMessages(PeerId id);

    // Address management
    void AddAddressToTry(const CAddress& addr);
    std::vector<CAddress> GetAddresses(size_t maxCount) const;

    // Misbehavior
    bool IsWhitelisted(const CNetAddr& addr) const;
    bool Misbehaving(PeerId id, int score, const std::string& reason);

    // Info
    uint16_t GetListenPort() const;
    bool IsListening() const;
    uint64_t GetLocalNonce() const;
};
```

---

## Example Usage

### Creating a V2 Encrypted Connection

```cpp
#include <net/transport.h>
#include <net/params.h>

using namespace net;

// Get network magic bytes
auto params = MainnetNetParams();

// Create transports for both sides
auto initiator = CreateTransport(params.pchMessageStart, true /* v2 */, true /* initiator */);
auto responder = CreateTransport(params.pchMessageStart, true /* v2 */, false /* initiator */);

// Initiator starts handshake
std::vector<uint8_t> data;
initiator->InitiateHandshake(data);

// Exchange handshake messages...
size_t consumed;
std::vector<uint8_t> response;
responder->ProcessHandshake(crypto::ByteSpan{data}, consumed, response);
initiator->ProcessHandshake(crypto::ByteSpan{response}, consumed, data);
responder->ProcessHandshake(crypto::ByteSpan{data}, consumed, response);
initiator->ProcessHandshake(crypto::ByteSpan{response}, consumed, data);

// Both transports are now ready
assert(initiator->IsReady() && responder->IsReady());

// Session IDs match (can be displayed for verification)
assert(initiator->GetSessionId() == responder->GetSessionId());

// Send encrypted message
CNetMessage msg(params.pchMessageStart, "ping", {0x01, 0x02, 0x03, 0x04});
std::vector<uint8_t> encrypted;
initiator->EncryptMessage(msg, encrypted);

// Decrypt on other side
CNetMessage decrypted;
responder->DecryptMessage(crypto::ByteSpan{encrypted}, consumed, decrypted);
```

### Managing Peers

```cpp
#include <net/peer.h>
#include <net/connman.h>

using namespace net;

// Create connection manager
ConnmanOptions options;
options.chainType = ChainType::MAINNET;
options.fV2Transport = true;

ConnectionManager connman(options);

// Set callbacks
connman.SetConnectionCallback([](PeerId id, bool inbound) {
    std::cout << "Peer " << id << " connected ("
              << (inbound ? "inbound" : "outbound") << ")\n";
});

connman.SetMessageCallback([](PeerId id, const CNetMessage& msg) {
    std::cout << "Received " << msg.GetCommand() << " from peer " << id << "\n";
});

// Start
connman.Start();

// Connect to peer
PeerId peerId = connman.Connect(CService("192.168.1.100", 2210));
if (peerId >= 0) {
    // Send a message
    CPingMessage ping(GetRandNonce());
    connman.SendTypedMessage(peerId, msg::PING, ping);
}

// Process I/O (call regularly)
connman.ProcessIO();

// Stop
connman.Stop();
```

---

## Test Coverage

Layer 6 includes 3 test suites:

| Suite | Tests | Description |
|-------|-------|-------------|
| `transport_tests` | 10 | V1/V2 transport, handshake, encryption |
| `peer_tests` | 9 | Peer state, messaging, ping/pong |
| `connman_tests` | 8 | Connection manager, stats, callbacks |

Run tests:
```bash
ctest --test-dir build -L transport
```

---

## Security Considerations

### V2 Transport Security

1. **Post-Quantum Key Exchange**: Uses Kyber1024 (NIST Level 5) for key encapsulation, providing security against quantum computer attacks.

2. **Forward Secrecy**: Ephemeral keypairs are generated for each connection. Compromising one session's keys doesn't reveal other sessions.

3. **Mutual Authentication**: Both parties encapsulate to each other's public keys, providing mutual key confirmation.

4. **Authenticated Encryption**: Messages are encrypted with ChaCha20-Poly1305 (AEAD), providing both confidentiality and integrity.

5. **Key Ratcheting**: The FSChaCha20Poly1305 cipher ratchets keys forward after every 224 messages, providing additional forward secrecy.

### Session ID Verification

The session ID (32-byte hash of both shared secrets) can be displayed to users for manual verification over an out-of-band channel, similar to Signal's safety numbers.
