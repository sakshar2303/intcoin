# Layer 5: P2P Network API Reference

This document describes the network layer APIs for INTcoin, including protocol handling, network addressing, message serialization, and ban management.

## Table of Contents

1. [Protocol Constants](#protocol-constants)
2. [Network Addresses](#network-addresses)
3. [Message Types](#message-types)
4. [Network Parameters](#network-parameters)
5. [Ban Management](#ban-management)
6. [Self-Connection Detection](#self-connection-detection)
7. [V2 Transport](#v2-transport-post-quantum-encrypted)

---

## Protocol Constants

**Header:** `<net/protocol.h>`

### Version Constants

| Constant | Value | Description |
|----------|-------|-------------|
| `PROTOCOL_VERSION` | 70003 | Current protocol version |
| `MIN_PEER_PROTO_VERSION` | 70001 | Minimum acceptable peer version |
| `PQ_HANDSHAKE_VERSION` | 70002 | Post-quantum handshake required |
| `COMPACT_BLOCKS_VERSION` | 70003 | Compact blocks introduced |

### Message Size Constants

| Constant | Value | Description |
|----------|-------|-------------|
| `MESSAGE_HEADER_SIZE` | 24 | Header size in bytes |
| `MESSAGE_COMMAND_SIZE` | 12 | Command string length |
| `MAX_MESSAGE_SIZE` | 32 MB | Maximum payload size |

### Service Flags

```cpp
enum ServiceFlags : uint64_t {
    NODE_NONE = 0,
    NODE_NETWORK = (1 << 0),        // Full node
    NODE_BLOOM = (1 << 2),          // Bloom filtering
    NODE_COMPACT_FILTERS = (1 << 6), // Compact filters (BIP157)
    NODE_NETWORK_LIMITED = (1 << 10), // Pruned node
    NODE_PQ = (1 << 24),            // Post-quantum support
};
```

#### `HasService`
```cpp
inline bool HasService(uint64_t nServices, ServiceFlags flag);
```
Check if a service flag is set.

### CMessageHeader

Network message header (24 bytes).

```cpp
class CMessageHeader {
public:
    std::array<uint8_t, 4> pchMagic;    // Network magic bytes
    std::array<char, 12> pchCommand;    // Command (null-padded)
    uint32_t nPayloadLength;            // Payload size
    std::array<uint8_t, 4> pchChecksum; // SHA3-256 checksum

    std::string GetCommand() const;
    bool IsValid(const std::array<uint8_t, 4>& expectedMagic) const;
    bool IsOversized() const;
};
```

### Inventory Types

```cpp
enum class InvType : uint32_t {
    ERROR = 0,
    MSG_TX = 1,
    MSG_BLOCK = 2,
    MSG_FILTERED_BLOCK = 3,
    MSG_CMPCT_BLOCK = 4,
};
```

### CInv

Inventory vector identifying an object by type and hash.

```cpp
class CInv {
public:
    InvType type;
    uint256 hash;

    std::string ToString() const;
    std::string GetCommand() const;
    bool IsKnownType() const;
};
```

### Message Commands

Defined in `net::msg` namespace:

| Command | Description |
|---------|-------------|
| `VERSION` | Protocol handshake |
| `VERACK` | Version acknowledgment |
| `PQHANDSHAKE` | Post-quantum key exchange |
| `ADDR` / `ADDRV2` | Peer addresses |
| `INV` / `GETDATA` | Inventory exchange |
| `BLOCK` / `TX` | Block and transaction data |
| `PING` / `PONG` | Connection keepalive |
| `HEADERS` / `GETHEADERS` | Block headers |
| `FEEFILTER` | Minimum fee for relay |
| `SENDCMPCT` | Compact blocks negotiation |

### Checksum Functions

```cpp
std::array<uint8_t, 4> ComputeChecksum(const uint8_t* data, size_t len);
std::array<uint8_t, 4> ComputeChecksum(const std::vector<uint8_t>& data);
```
Compute message checksum (first 4 bytes of SHA3-256).

---

## Network Addresses

**Header:** `<net/netaddress.h>`

### Network Types

```cpp
enum class Network {
    UNROUTABLE,
    IPV4,
    IPV6,
    ONION,    // Tor v3 (.onion)
    I2P,      // I2P (.b32.i2p)
    CJDNS,    // CJDNS (fc00::/8)
};
```

### CNetAddr

IP address (IPv4, IPv6, Tor, I2P, CJDNS).

```cpp
class CNetAddr {
public:
    // Constructors
    CNetAddr();
    explicit CNetAddr(const std::string& strIp);
    explicit CNetAddr(const std::array<uint8_t, 4>& ipv4Addr);
    explicit CNetAddr(const std::array<uint8_t, 16>& ipv6Addr);

    // Type queries
    Network GetNetwork() const;
    bool IsValid() const;
    bool IsRoutable() const;
    bool IsLocal() const;

    // RFC classification
    bool IsRFC1918() const;  // Private IPv4 (10/8, 172.16/12, 192.168/16)
    bool IsRFC6145() const;  // IPv4-translated (::ffff:0:0:0/96)
    bool IsRFC4843() const;  // ORCHID (2001:10::/28)

    // Network type checks
    bool IsIPv4() const;
    bool IsIPv6() const;
    bool IsTor() const;
    bool IsI2P() const;
    bool IsCJDNS() const;

    // Conversion
    std::string ToString() const;
    std::vector<uint8_t> GetAddrBytes() const;
    uint32_t GetIPv4() const;  // Host byte order
};
```

### CService

Network address with port (CNetAddr + port).

```cpp
class CService : public CNetAddr {
public:
    CService();
    CService(const CNetAddr& addr, uint16_t port);
    explicit CService(const std::string& strAddrPort);
    CService(const std::string& strAddr, uint16_t port);

    uint16_t GetPort() const;
    void SetPort(uint16_t port);
    std::string ToString() const;  // "1.2.3.4:2210"
    std::string ToStringIPPort() const;
};
```

### CAddress

Full network address with services and timestamp.

```cpp
class CAddress : public CService {
public:
    uint64_t nServices{0};
    int64_t nTime{0};

    CAddress();
    CAddress(const CService& service, uint64_t services, int64_t time = 0);

    bool IsReachable() const;
};
```

### CSubNet

Network subnet for matching and banning.

```cpp
class CSubNet {
public:
    CSubNet();
    CSubNet(const CNetAddr& addr);  // Single address (/32 or /128)
    CSubNet(const CNetAddr& addr, uint8_t mask);
    CSubNet(const CNetAddr& addr, const CNetAddr& mask);
    explicit CSubNet(const std::string& strSubnet);  // "1.2.3.0/24"

    bool Match(const CNetAddr& addr) const;
    bool IsValid() const;
    std::string ToString() const;
};
```

---

## Message Types

**Header:** `<net/netmessage.h>`

### CVersionMessage

Initial handshake message.

```cpp
class CVersionMessage {
public:
    int32_t nVersion{PROTOCOL_VERSION};
    uint64_t nServices{NODE_NETWORK | NODE_PQ};
    int64_t nTime{0};
    CAddress addrTo;
    CAddress addrFrom;
    uint64_t nNonce{0};
    std::string strSubVer;
    int32_t nStartingHeight{0};
    bool fRelay{true};
};
```

### Peer and HandshakeState

**Header:** `<net/peer.h>`

Peer connection state and VERSION/VERACK handshake tracking.

#### PeerState

```cpp
enum class PeerState {
    DISCONNECTED,     // Not connected
    CONNECTING,       // TCP connection in progress
    CONNECTED,        // TCP connected, handshake pending
    HANDSHAKING,      // Protocol handshake in progress
    READY,            // Fully connected and ready
    DISCONNECTING,    // Disconnect in progress
};
```

#### HandshakeState

Thread-safe tracking of VERSION/VERACK dual-acknowledgment handshake:

```cpp
struct HandshakeState {
    std::atomic<bool> versionSent{false};
    std::atomic<bool> verackSent{false};
    std::atomic<bool> versionReceived{false};
    std::atomic<bool> verackReceived{false};
    std::atomic<int64_t> handshakeStartTime{0};
    std::atomic<int64_t> versionSentTime{0};
    std::atomic<int64_t> versionRecvTime{0};

    // Handshake complete when all four flags are true
    bool IsComplete() const;

    // Check if waiting for peer's VERSION or VERACK
    bool IsWaitingForPeer() const;

    // Check if handshake exceeded timeout (default 60s)
    bool IsTimedOut(int64_t nowSeconds, int64_t timeoutSeconds = 60) const;

    // Reset all state
    void Reset();
};
```

#### Peer Class

```cpp
class Peer {
public:
    // Handshake state management
    void StartHandshake();
    void MarkVersionSent();
    void MarkVersionReceived();
    void MarkVerackSent();
    void MarkVerackReceived();
    bool IsHandshakeComplete() const;
    bool IsHandshakeTimedOut(int64_t timeoutSeconds = 60) const;
    HandshakeState& GetHandshakeState();

    // State queries
    PeerState GetState() const;
    void SetState(PeerState state);
    bool IsReady() const;  // Returns true when state == READY
};
```

#### Handshake Protocol Flow

1. **TCP Established**: Peer state transitions to `CONNECTED`
2. **Send VERSION**: Call `MarkVersionSent()`, state becomes `HANDSHAKING`
3. **Receive VERSION**: Call `MarkVersionReceived()`, send VERACK
4. **Receive VERACK**: Call `MarkVerackReceived()`, if complete state becomes `READY`

```cpp
// Example: Processing VERSION message
void OnVersionReceived(Peer* peer, const CVersionMessage& msg) {
    if (peer->GetHandshakeState().versionReceived) {
        // Duplicate VERSION - protocol violation
        Misbehaving(peer->GetId(), 10);
        return;
    }

    // Validate version
    if (msg.nVersion < MIN_PEER_PROTO_VERSION) {
        peer->RequestDisconnect(DisconnectReason::PROTOCOL_ERROR);
        return;
    }

    // Self-connection check
    if (msg.nNonce == GetSelfConnectionDetector().GetLocalNonce()) {
        peer->RequestDisconnect(DisconnectReason::DUPLICATE);
        return;
    }

    peer->SetVersionInfo(msg.nVersion, msg.nServices, ...);
    peer->MarkVersionReceived();  // Mark received

    SendVerack(peer->GetId());    // Send acknowledgment
}

// Example: Processing VERACK message
void OnVerackReceived(Peer* peer) {
    if (!peer->GetHandshakeState().versionSent) {
        // VERACK before we sent VERSION - protocol violation
        Misbehaving(peer->GetId(), 20);
        return;
    }

    peer->MarkVerackReceived();  // May complete handshake

    if (peer->IsHandshakeComplete()) {
        // Peer is now READY - can send/receive data messages
        RequestHeaders(peer->GetId());
    }
}
```

### CAddrMessage

List of known peers.

```cpp
class CAddrMessage {
public:
    std::vector<CAddress> vAddr;
    static constexpr size_t MAX_ADDR_TO_SEND = 1000;
};
```

### CBlockLocator

Block locator for sync.

```cpp
class CBlockLocator {
public:
    std::vector<uint256> vHave;

    bool IsNull() const;
    void SetNull();
};
```

### CInvMessage

Inventory announcement/request.

```cpp
class CInvMessage {
public:
    std::vector<CInv> vInv;
    static constexpr size_t MAX_INV_SIZE = 50000;
};
```

### CHeadersMessage

Block headers response.

```cpp
class CHeadersMessage {
public:
    std::vector<CBlockHeader> vHeaders;
    static constexpr size_t MAX_HEADERS = 2000;
};
```

### CPingMessage / CPongMessage

Connection keepalive.

```cpp
class CPingMessage {
public:
    uint64_t nNonce{0};
};

class CPongMessage {
public:
    uint64_t nNonce{0};
};
```

### CNetMessage

Complete network message with header and payload.

```cpp
class CNetMessage {
public:
    CMessageHeader header;
    std::vector<uint8_t> payload;

    bool IsComplete() const;
    bool VerifyChecksum() const;
    std::string GetCommand() const;
    std::vector<uint8_t> Serialize() const;
};
```

### MakeMessage

Build a network message from a serializable object.

```cpp
template<typename T>
CNetMessage MakeMessage(const std::array<uint8_t, 4>& magic,
                        std::string_view command,
                        const T& obj);
```

---

## Network Parameters

**Header:** `<net/params.h>`

### ChainType

```cpp
enum class ChainType {
    MAINNET,
    TESTNET,
    SIGNET,
    REGTEST,
};
```

### ChainParams

Network configuration.

```cpp
struct ChainParams {
    ChainType chainType;
    std::string networkName;
    std::array<uint8_t, 4> pchMessageStart;  // Magic bytes
    uint16_t nDefaultPort;
    uint16_t nRPCPort;
    std::vector<std::string> vSeeds;         // DNS seeds
    std::vector<CService> vFixedSeeds;       // Hardcoded IPs
    std::string bech32_hrp;
    uint256 nMinimumChainWork;
    uint256 hashAssumeValid;
};
```

### Network Defaults

| Network | Magic | P2P Port | RPC Port | Bech32 |
|---------|-------|----------|----------|--------|
| Mainnet | `INT\x01` | 2210 | 2211 | `int` |
| Testnet | `INT\x02` | 12210 | 12211 | `tint` |
| Signet | `INT\x03` | 22210 | 22211 | `sint` |
| Regtest | `INT\x04` | 32210 | 32211 | `rint` |

### Connection Limits

| Constant | Value | Description |
|----------|-------|-------------|
| `MAX_OUTBOUND_CONNECTIONS` | 8 | Outbound peer limit |
| `MAX_INBOUND_CONNECTIONS` | 125 | Inbound peer limit |
| `MAX_CONNECTIONS` | 133 | Total limit |
| `CONNECTION_TIMEOUT` | 60s | Connection timeout |
| `PING_TIMEOUT` | 20min | Ping response timeout |
| `PING_INTERVAL` | 2min | Ping send interval |

### Parameter Functions

```cpp
ChainParams MainnetNetParams();
ChainParams TestnetNetParams();
ChainParams SignetNetParams();
ChainParams RegtestNetParams();

const ChainParams& GetChainParams(ChainType type);
const ChainParams& GetActiveChainParams();
void SelectChain(ChainType type);

std::string GetUserAgent();  // "/INTcoin Core:1.0.0/"
```

---

## Ban Management

**Header:** `<net/banman.h>`

### BanReason

```cpp
enum class BanReason {
    UNKNOWN,
    NODE_MISBEHAVING,
    INVALID_BLOCK,
    INVALID_TRANSACTION,
    MANUAL,
};
```

### BanEntry

```cpp
struct BanEntry {
    int64_t nBanUntil;       // Unix timestamp
    int64_t nCreateTime;
    BanReason banReason;
};
```

### BanMan

Subnet-based ban management.

```cpp
class BanMan {
public:
    void Ban(const CNetAddr& addr, BanReason reason, int64_t duration = DEFAULT_MISBEHAVING_BANTIME);
    void Ban(const CSubNet& subnet, BanReason reason, int64_t duration = DEFAULT_MISBEHAVING_BANTIME);
    void Unban(const CNetAddr& addr);
    void Unban(const CSubNet& subnet);
    bool IsBanned(const CNetAddr& addr) const;
    bool IsBanned(const CSubNet& subnet) const;
    bool GetBanEntry(const CNetAddr& addr, BanEntry& entry) const;
    void ClearBanned();
    void GetBanned(std::map<CSubNet, BanEntry>& banMap) const;
    void SweepBanned();  // Remove expired bans
};
```

### MisbehaviorTracker

Score-based misbehavior tracking.

```cpp
class MisbehaviorTracker {
public:
    static constexpr int DEFAULT_BANSCORE_THRESHOLD = 100;

    void Misbehaving(const CNetAddr& addr, int howmuch, const std::string& reason = "");
    int GetMisbehaviorScore(const CNetAddr& addr) const;
    void ClearMisbehavior(const CNetAddr& addr);
    std::vector<CNetAddr> GetOffenders() const;
};
```

### Ban Constants

| Constant | Value | Description |
|----------|-------|-------------|
| `DEFAULT_MISBEHAVING_BANTIME` | 24 hours | Default ban duration |
| `DEFAULT_BANSCORE_THRESHOLD` | 100 | Score to trigger auto-ban |

---

## Self-Connection Detection

**Header:** `<net/selfconn.h>`

Prevents wasteful and potentially problematic connections to ourselves.

### SelfConnectReason

```cpp
enum class SelfConnectReason {
    NOT_SELF,       // Not a self-connection
    LOOPBACK_IPV4,  // 127.0.0.0/8 loopback
    LOOPBACK_IPV6,  // ::1 loopback
    LOCAL_BIND,     // One of our bound listening addresses
    SAME_NONCE,     // Same connection nonce (detected during handshake)
};
```

### SelfConnectionDetector

```cpp
class SelfConnectionDetector {
public:
    SelfConnectionDetector();  // Generates random nonce

    // Local nonce for VERSION messages
    uint64_t GetLocalNonce() const;

    // Local address management
    void AddLocalAddress(const CService& addr);
    void AddLocalAddresses(const std::vector<CService>& addrs);
    void RemoveLocalAddress(const CService& addr);
    void ClearLocalAddresses();
    std::vector<CService> GetLocalAddresses() const;

    // Detection
    static bool IsLoopback(const CNetAddr& addr);
    SelfConnectReason IsSelfConnection(const CService& addr) const;
    bool ShouldReject(const CService& addr) const;
    bool IsOurNonce(uint64_t nonce) const;

    // Nonce tracking (for cycle detection through proxies)
    void RecordSeenNonce(uint64_t nonce);
    bool HaveSeenNonce(uint64_t nonce) const;
    void ClearSeenNonces();

    // Statistics
    struct Stats {
        uint64_t rejectedLoopback;
        uint64_t rejectedLocal;
        uint64_t rejectedNonce;
        size_t localAddressCount;
        size_t seenNonceCount;
    };
    Stats GetStats() const;
    void ResetStats();
};
```

### Global Instance

```cpp
SelfConnectionDetector& GetSelfConnectionDetector();
```

### Detection Methods

| Method | Detection |
|--------|-----------|
| Loopback IPv4 | 127.0.0.0/8 addresses with our listening port |
| Loopback IPv6 | ::1 address with our listening port |
| Local Bind | Exact match of our bound IP:port combinations |
| External IP | Our discovered public IP (NAT-PMP, UPnP, or peer-reported) |
| Nonce Match | VERSION message contains our random nonce |

### External IP Discovery

External IPs can be detected through multiple sources:

```cpp
enum class ExternalIPSource {
    UNKNOWN,
    NAT_PMP,        // Via NAT-PMP/PCP (RFC 6886)
    UPNP,           // Via UPnP
    PEER_REPORTED,  // Peers tell us what IP they see
    HTTP_SERVICE,   // External HTTP service query
    MANUAL,         // User-configured
};
```

**NAT-PMP Integration:**
```cpp
#include <net/natpmp.h>
#include <net/selfconn.h>

net::NatPmpClient natpmp(config);
if (natpmp.Initialize() == net::NatPmpResult::SUCCESS) {
    std::string externalIP;
    if (natpmp.GetExternalAddress(externalIP) == net::NatPmpResult::SUCCESS) {
        net::CNetAddr addr;
        addr.SetFromString(externalIP);
        net::GetSelfConnectionDetector().AddExternalAddress(addr, net::ExternalIPSource::NAT_PMP);
    }
}
```

**Peer-Reported Consensus:**
```cpp
// In VERSION message handler - peers report our IP in addrFrom
void OnVersionMessage(const CVersionMessage& msg) {
    // Peer tells us what address they see us as
    CNetAddr ourAddr = msg.addrTo;  // The address they connected to

    // Record the report - after MIN_PEER_CONSENSUS (3) matching reports,
    // this becomes our confirmed external IP
    auto& detector = net::GetSelfConnectionDetector();
    if (detector.RecordPeerReportedAddress(ourAddr)) {
        // Reached consensus - now self-connections to this IP will be blocked
    }
}
```

### Example Usage

```cpp
#include <net/selfconn.h>

auto& detector = net::GetSelfConnectionDetector();

// At startup, register our listening addresses
detector.AddLocalAddress(CService("0.0.0.0", 2210));
detector.AddLocalAddress(CService("::", 2210));

// Before connecting to a peer
CService target("127.0.0.1", 2210);
if (detector.ShouldReject(target)) {
    // Don't connect - it's ourselves
    auto reason = detector.IsSelfConnection(target);
    // reason == SelfConnectReason::LOOPBACK_IPV4
}

// During VERSION message processing
uint64_t remoteNonce = versionMsg.nNonce;
if (detector.IsOurNonce(remoteNonce)) {
    // Disconnect - connected to ourselves
}

// Include our nonce in outgoing VERSION
versionMsg.nNonce = detector.GetLocalNonce();
```

---

## Example Usage

### Creating a Version Message

```cpp
#include <net/netmessage.h>
#include <net/params.h>

using namespace net;

CVersionMessage version;
version.nVersion = PROTOCOL_VERSION;
version.nServices = NODE_NETWORK | NODE_PQ;
version.nTime = time(nullptr);
version.addrTo = CAddress(CService("192.168.1.1", 2210), NODE_NETWORK);
version.strSubVer = GetUserAgent();
version.nStartingHeight = 100000;

auto params = MainnetNetParams();
CNetMessage msg = MakeMessage(params.pchMessageStart, msg::VERSION, version);
std::vector<uint8_t> wire = msg.Serialize();
```

### Parsing Network Addresses

```cpp
#include <net/netaddress.h>

// IPv4
CService svc("192.168.1.1:2210");
assert(svc.IsIPv4());
assert(svc.GetPort() == 2210);

// IPv6
CNetAddr ipv6("2001:db8::1");
assert(ipv6.IsIPv6());

// Tor
CNetAddr onion("expyuzz4wqqyqhjn.onion");
assert(onion.IsTor());

// Subnet matching
CSubNet subnet("192.168.0.0/16");
assert(subnet.Match(CNetAddr("192.168.1.1")));
assert(!subnet.Match(CNetAddr("10.0.0.1")));
```

### Tracking Misbehavior

```cpp
#include <net/banman.h>

MisbehaviorTracker tracker;
BanMan banman;

CNetAddr peer("192.168.1.100");

// Peer sends invalid data
tracker.Misbehaving(peer, 20, "invalid header");
tracker.Misbehaving(peer, 50, "invalid block");

// Check if threshold reached
if (tracker.GetMisbehaviorScore(peer) >= 100) {
    banman.Ban(peer, BanReason::NODE_MISBEHAVING);
}

// Check ban status
if (banman.IsBanned(peer)) {
    // Disconnect and refuse connections
}
```

---

## V2 Transport (Post-Quantum Encrypted)

**Header:** `<net/transport.h>`

INTcoin supports V2 encrypted transport using Kyber1024 key encapsulation and ChaCha20-Poly1305 AEAD for post-quantum secure P2P communication.

### Transport Versions

```cpp
enum class TransportVersion {
    V1,  // Unencrypted legacy
    V2,  // Post-quantum encrypted (Kyber1024 + ChaCha20-Poly1305)
};
```

### Transport States

```cpp
enum class TransportState {
    AWAITING_KEY,       // Waiting for peer's public key
    KEY_SENT,           // Our public key sent
    AWAITING_CIPHERTEXT,// Waiting for peer's ciphertext
    CIPHERTEXT_SENT,    // Our ciphertext sent
    ESTABLISHED,        // Handshake complete, encrypted channel ready
    FAILED,             // Handshake failed
};
```

### Transport Constants

| Constant | Value | Description |
|----------|-------|-------------|
| `V2_PUBKEY_SIZE` | 1568 | Kyber1024 public key size |
| `V2_CIPHERTEXT_SIZE` | 1568 | Kyber1024 ciphertext size |
| `V2_TAG_SIZE` | 16 | ChaCha20-Poly1305 authentication tag |
| `V2_MAX_CONTENTS` | 16 MB | Maximum encrypted message size |

### V2 Handshake Protocol

The V2 handshake uses a mutual Kyber1024 key encapsulation:

```
Initiator                              Responder
    |                                       |
    |  pk_i  (1568 bytes)                   |
    |-------------------------------------->|
    |                                       |
    |  pk_r  (1568 bytes)                   |
    |<--------------------------------------|
    |                                       |
    | ct_i = Encaps(pk_r) -> ss_i          |
    |-------------------------------------->|
    |                                       |
    | ct_r = Encaps(pk_i) -> ss_r          |
    |<--------------------------------------|
    |                                       |
    | ss_r = Decaps(sk_i, ct_r)            | ss_i = Decaps(sk_r, ct_i)
    |                                       |
    | session_key = HKDF(ss_i || ss_r)     | session_key = HKDF(ss_i || ss_r)
```

Both parties derive identical session keys from both shared secrets, providing mutual authentication and forward secrecy.

### ITransport Interface

```cpp
class ITransport {
public:
    virtual TransportVersion Version() const = 0;
    virtual TransportState State() const = 0;
    virtual bool IsReady() const = 0;

    // Handshake
    virtual TransportResult InitiateHandshake(std::vector<uint8_t>& data) = 0;
    virtual TransportResult ProcessHandshake(
        crypto::ByteSpan data,
        size_t& bytesConsumed,
        std::vector<uint8_t>& response) = 0;

    // Message encryption/decryption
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

### TransportResult

```cpp
enum class TransportResult {
    SUCCESS,
    NEED_MORE_DATA,
    MESSAGE_TOO_LARGE,
    PROTOCOL_ERROR,
    HANDSHAKE_FAILED,
    DECRYPTION_FAILED,
    INVALID_STATE,
};
```

### V2Transport Class

Post-quantum encrypted transport using Kyber1024 + ChaCha20-Poly1305.

```cpp
class V2Transport : public ITransport {
public:
    V2Transport(const std::array<uint8_t, 4>& magic, bool initiator);

    // Session verification
    std::array<uint8_t, 32> GetSessionId() const;
};
```

### Creating Transports

```cpp
std::unique_ptr<ITransport> CreateTransport(
    const std::array<uint8_t, 4>& magic,
    bool v2,        // true for V2 encrypted, false for V1
    bool initiator  // true for outbound connection
);
```

### V2 Message Format

Encrypted messages use this wire format:

```
[3 bytes: encrypted length][16 bytes: tag][ciphertext][16 bytes: tag]
```

The length is encrypted separately to prevent length-based traffic analysis.

### Example: V2 Handshake

```cpp
#include <net/transport.h>
#include <crypto/crypto.h>

crypto::Initialize();

std::array<uint8_t, 4> magic = {0x49, 0x4e, 0x54, 0x01};

// Create transports
auto initiator = std::make_unique<net::V2Transport>(magic, true);
auto responder = std::make_unique<net::V2Transport>(magic, false);

// Step 1: Initiator sends public key
std::vector<uint8_t> initiatorPubKey;
initiator->InitiateHandshake(initiatorPubKey);
// Send initiatorPubKey to responder...

// Step 2: Responder processes, sends its public key
size_t consumed;
std::vector<uint8_t> responderPubKey;
responder->ProcessHandshake(
    crypto::ByteSpan{initiatorPubKey.data(), initiatorPubKey.size()},
    consumed, responderPubKey);
// Send responderPubKey to initiator...

// Step 3: Initiator processes, sends ciphertext
std::vector<uint8_t> initiatorCT;
initiator->ProcessHandshake(
    crypto::ByteSpan{responderPubKey.data(), responderPubKey.size()},
    consumed, initiatorCT);
// Send initiatorCT to responder...

// Step 4: Responder processes, sends ciphertext, completes
std::vector<uint8_t> responderCT;
responder->ProcessHandshake(
    crypto::ByteSpan{initiatorCT.data(), initiatorCT.size()},
    consumed, responderCT);
assert(responder->IsReady());
// Send responderCT to initiator...

// Step 5: Initiator processes, completes
std::vector<uint8_t> empty;
initiator->ProcessHandshake(
    crypto::ByteSpan{responderCT.data(), responderCT.size()},
    consumed, empty);
assert(initiator->IsReady());

// Verify both have same session ID
assert(initiator->GetSessionId() == responder->GetSessionId());

// Now encrypt/decrypt messages
net::CNetMessage msg(magic, "ping", {0x01, 0x02, 0x03, 0x04});
std::vector<uint8_t> encrypted;
initiator->EncryptMessage(msg, encrypted);

net::CNetMessage decrypted;
responder->DecryptMessage(
    crypto::ByteSpan{encrypted.data(), encrypted.size()},
    consumed, decrypted);
assert(decrypted.GetCommand() == "ping");
```

### Security Properties

| Property | V1 | V2 |
|----------|----|----|
| Confidentiality | None | ChaCha20-Poly1305 |
| Integrity | SHA3 checksum | AEAD tag |
| Authentication | None | Mutual (Kyber KEM) |
| Forward Secrecy | None | Yes (ephemeral keys) |
| Quantum Resistance | None | NIST Level 5 |

---

## Test Coverage

Layer 5/6 includes 8 test suites:

| Suite | Tests | Description |
|-------|-------|-------------|
| `protocol_tests` | 10 | Protocol version, headers, checksums |
| `netaddress_tests` | 12 | Address parsing, types, subnets |
| `netmessage_tests` | 8 | Message construction, serialization |
| `netparams_tests` | 6 | Network parameters for all chains |
| `banman_tests` | 8 | Ban/unban, misbehavior tracking |
| `selfconn_tests` | 20 | Self-connection, loopback, nonces, external IP |
| `transport_tests` | 8 | V1/V2 transport, Kyber handshake, encryption |
| `peer_tests` | 10 | Peer state, queues, version negotiation |
| `connman_tests` | 7 | Connection manager, whitelisting |

Run tests:
```bash
ctest --test-dir build -L net
```
