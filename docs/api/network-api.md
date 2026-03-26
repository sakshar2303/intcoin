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

### Address Size Constants

| Constant | Value | Description |
|----------|-------|-------------|
| `ADDR_IPV4_SIZE` | 4 | IPv4 address size |
| `ADDR_IPV6_SIZE` | 16 | IPv6 address size |
| `ADDR_TORV3_SIZE` | 32 | Tor v3 address size (ed25519 pubkey) |
| `ADDR_I2P_SIZE` | 32 | I2P address size (b32 hash) |
| `ADDR_CJDNS_SIZE` | 16 | CJDNS address size |
| `ADDR_INTERNAL_SIZE` | 10 | Internal address size |
| `CJDNS_PREFIX` | 0xFC | CJDNS address prefix |

### Address Encoding Prefixes

| Constant | Description |
|----------|-------------|
| `IPV4_IN_IPV6_PREFIX` | 12-byte prefix for IPv4-mapped IPv6 (::ffff:x.x.x.x) |
| `TORV2_IN_IPV6_PREFIX` | 6-byte prefix for deprecated Tor v2 addresses |
| `INTERNAL_IN_IPV6_PREFIX` | 6-byte prefix for internal addresses |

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
    explicit CNetAddr(const struct in_addr& ipv4Addr);  // From native IPv4
    explicit CNetAddr(const struct in6_addr& ipv6Addr, uint32_t scope = 0);  // From native IPv6

    // Type queries
    Network GetNetwork() const;
    bool IsValid() const;
    bool IsRoutable() const;
    bool IsLocal() const;

    // RFC classification (IPv4)
    bool IsRFC1918() const;  // Private IPv4 (10/8, 172.16/12, 192.168/16)
    bool IsRFC2544() const;  // Benchmarking (198.18.0.0/15)
    bool IsRFC3927() const;  // Link-local (169.254.0.0/16)
    bool IsRFC5737() const;  // Documentation (192.0.2.0/24, 198.51.100.0/24, 203.0.113.0/24)
    bool IsRFC6598() const;  // Shared address space / CGN (100.64.0.0/10)

    // RFC classification (IPv6)
    bool IsRFC3849() const;  // Documentation (2001:db8::/32)
    bool IsRFC3964() const;  // 6to4 tunneling (2002::/16)
    bool IsRFC4380() const;  // Teredo tunneling (2001:0000::/32)
    bool IsRFC4843() const;  // ORCHID deprecated (2001:10::/28)
    bool IsRFC4862() const;  // SLAAC / link-local (fe80::/10)
    bool IsRFC6052() const;  // NAT64 well-known prefix (64:ff9b::/96)
    bool IsRFC6145() const;  // IPv4-translated (::ffff:0:0:0/96)
    bool IsRFC7343() const;  // ORCHIDv2 (2001:20::/28)

    // IPv6 tunneling detection
    bool Is6to4() const;       // 2002::/16 prefix
    bool IsTeredo() const;     // 2001:0000::/32 prefix
    bool IsNAT64() const;      // 64:ff9b::/96 prefix
    bool HasLinkedIPv4() const; // Any tunneling mechanism

    // Extract tunneled IPv4 address
    std::array<uint8_t, 4> GetTunneledIPv4() const;

    // Network type checks
    bool IsIPv4() const;
    bool IsIPv6() const;
    bool IsTor() const;
    bool IsI2P() const;
    bool IsCJDNS() const;
    bool IsInternal() const;       // Internal address (DNS seed tracking)

    // Privacy and relay checks
    bool IsPrivacyNet() const;     // True for Tor or I2P
    bool IsRelayable() const;      // True if should be relayed to peers
    bool HasCJDNSPrefix() const;   // True if starts with 0xFC

    // Internal address creation (for DNS seed tracking)
    bool SetInternal(const std::string& name);

    // Socket address family
    sa_family_t GetSAFamily() const;  // AF_INET, AF_INET6, or AF_UNSPEC

    // Reachability scoring for routing decisions
    Reachability GetReachabilityFrom(const CNetAddr& source) const;

    // Network group key for eclipse attack prevention
    std::vector<uint8_t> GetGroup() const;

    // BIP155 (ADDRv2) serialization
    BIP155Network GetBIP155Network() const;
    void SerializeV1(std::vector<uint8_t>& data) const;
    void SerializeV2(std::vector<uint8_t>& data) const;
    bool UnserializeV1(const std::vector<uint8_t>& data);
    bool UnserializeV2(const std::vector<uint8_t>& data, size_t& consumed);

    // IPv6 scope ID (for link-local addresses)
    void SetScopeId(uint32_t scopeId);
    uint32_t GetScopeId() const;

    // Conversion
    std::string ToString() const;
    std::vector<uint8_t> GetAddrBytes() const;
    uint32_t GetIPv4() const;  // Host byte order

    // Copy from another address
    void SetIP(const CNetAddr& ip);

    // Legacy IPv6 format parsing (ADDRv1 compatibility)
    void SetLegacyIPv6(const std::array<uint8_t, 16>& ipv6);

    // Native socket type extraction
    bool GetInAddr(struct in_addr* pipv4Addr) const;   // Get as native IPv4
    bool GetIn6Addr(struct in6_addr* pipv6Addr) const; // Get as native IPv6

    // Linked IPv4 (for tunneling protocols)
    uint32_t GetLinkedIPv4Raw() const;  // Network byte order
};
```

### Reachability Enum

Network reachability scoring for routing decisions:

```cpp
enum class Reachability {
    UNREACHABLE = 0,    // Cannot route to this address
    IPV4 = 1,           // IPv4 only
    IPV6_WEAK = 2,      // IPv6 via protocol translation
    IPV4_BEHIND_CGN = 3, // IPv4 behind carrier-grade NAT (RFC6598)
    IPV6_TUNNELED = 4,  // IPv6 via tunnel (6to4, Teredo, NAT64)
    IPV6 = 5,           // Native IPv6
    PRIVATE_NET = 6,    // Private network (TOR, I2P)
};

std::string ReachabilityToString(Reachability r);
```

### BIP155Network Enum

Network identifiers for ADDRv2 serialization (BIP155):

```cpp
enum class BIP155Network : uint8_t {
    IPV4 = 1,    // 4 bytes
    IPV6 = 2,    // 16 bytes
    TORV2 = 3,   // 10 bytes (deprecated)
    TORV3 = 4,   // 32 bytes
    I2P = 5,     // 32 bytes
    CJDNS = 6,   // 16 bytes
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
    explicit CService(const struct sockaddr_in& addr);   // From native IPv4 socket address
    explicit CService(const struct sockaddr_in6& addr);  // From native IPv6 socket address

    uint16_t GetPort() const;
    void SetPort(uint16_t port);
    std::string ToString() const;  // "1.2.3.4:2210"
    std::string ToStringIPPort() const;

    // Unique key for lookups (includes port)
    std::vector<uint8_t> GetKey() const;

    // sockaddr interoperability
    bool GetSockAddr(sockaddr* paddr, socklen_t* addrlen) const;
    bool SetSockAddr(const sockaddr* paddr);
    bool SetSockAddr(const sockaddr* paddr, socklen_t addrlen);  // With length validation
};
```

### CServiceHash

Hash functor for use with `std::unordered_set` and `std::unordered_map`:

```cpp
class CServiceHash {
public:
    CServiceHash();  // Random salt
    CServiceHash(uint64_t salt_k0, uint64_t salt_k1);  // Explicit salt

    size_t operator()(const CService& addr) const noexcept;
};

// Usage example
std::unordered_set<CService, CServiceHash> connectedPeers;
std::unordered_map<CService, PeerInfo, CServiceHash> peerMap;
```

#### sockaddr Interoperability

Convert between CService and POSIX sockaddr structures:

```cpp
// Convert CService to sockaddr for socket operations
CService service("192.168.1.100", 2210);
sockaddr_storage ss;
socklen_t len = sizeof(ss);
if (service.GetSockAddr(reinterpret_cast<sockaddr*>(&ss), &len)) {
    // Use ss with connect(), bind(), etc.
    connect(sock, reinterpret_cast<sockaddr*>(&ss), len);
}

// Convert sockaddr to CService (e.g., from accept())
sockaddr_storage clientAddr;
socklen_t clientLen = sizeof(clientAddr);
int clientSock = accept(listenSock, reinterpret_cast<sockaddr*>(&clientAddr), &clientLen);

CService clientService;
if (clientService.SetSockAddr(reinterpret_cast<sockaddr*>(&clientAddr))) {
    // clientService now contains the client's address and port
}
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

### Connection Types

```cpp
enum class ConnectionType {
    INBOUND,              // Incoming connection from peer
    OUTBOUND_FULL_RELAY,  // Standard outbound (blocks + transactions)
    BLOCK_RELAY,          // Block-only outbound (no transactions)
    MANUAL,               // User-requested connection (-addnode)
    FEELER,               // Temporary connection to verify address
    ANCHOR,               // Persistent connection for eclipse protection
    ADDR_FETCH,           // Short-lived connection to fetch addresses
    PRIVATE_BROADCAST,    // Privacy network relay for own transactions
};

std::string ConnectionTypeToString(ConnectionType type);
bool SupportsTransactionRelay(ConnectionType type);  // True if relays transactions
bool SupportsAddressRelay(ConnectionType type);      // True if relays addresses
```

| Type | Direction | TX Relay | Addr Relay | Purpose |
|------|-----------|----------|------------|---------|
| `INBOUND` | In | Yes | Yes | Accept incoming connections |
| `OUTBOUND_FULL_RELAY` | Out | Yes | Yes | Standard outbound |
| `BLOCK_RELAY` | Out | No | No | Privacy (no tx fingerprinting) |
| `MANUAL` | Out | Yes | No | User-specified nodes |
| `FEELER` | Out | No | No | Address verification |
| `ANCHOR` | Out | No | No | Eclipse attack protection |
| `ADDR_FETCH` | Out | No | Yes | Fetch addresses from seeds |
| `PRIVATE_BROADCAST` | Out | Own only | No | Relay own txs via Tor/I2P |

### Transport Protocol Type

Protocol version detection and selection:

```cpp
enum class TransportProtocolType : uint8_t {
    DETECTING,  // Initial state, protocol not yet determined
    V1,         // Plaintext protocol (unencrypted)
    V2,         // Encrypted protocol (Kyber1024 + ChaCha20)
};

std::string TransportTypeToString(TransportProtocolType type);
```

### Connection Limits

| Constant | Value | Description |
|----------|-------|-------------|
| `MAX_OUTBOUND_CONNECTIONS` | 8 | Outbound peer limit |
| `MAX_OUTBOUND_FULL_RELAY` | 6 | Full relay outbound limit |
| `MAX_BLOCK_RELAY_ONLY` | 2 | Block-only outbound limit |
| `MAX_INBOUND_CONNECTIONS` | 125 | Inbound peer limit |
| `MAX_CONNECTIONS` | 133 | Total limit |
| `MAX_FEELER` | 2 | Concurrent feeler limit |
| `MAX_ANCHOR` | 10 | Anchor connection limit |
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

The ban system works at the **IP address level only**, not IP:port. This ensures that a peer connecting from different ports is still blocked if their IP is banned. Bans are persisted to `banlist.json` in the data directory.

### BanReason

```cpp
enum class BanReason {
    UNKNOWN = 0,
    MANUAL,           // Manually banned by user via RPC
    NODE_MISBEHAVING, // Protocol violation or misbehavior
    INVALID_BLOCK,    // Sent invalid block
    INVALID_TX,       // Sent invalid transaction
    DOS_ATTACK,       // Suspected DoS attack
};
```

### BanEntry

```cpp
struct BanEntry {
    int64_t nBanUntil;       // Unix timestamp (0 = permanent)
    int64_t nCreateTime;     // When ban was created
    BanReason banReason;     // Reason for the ban

    bool IsExpired(int64_t now) const;
};
```

### BanMan

Subnet-based ban management. Bans are stored by `CSubNet`, allowing both individual IP bans (/32 for IPv4, /128 for IPv6) and subnet bans.

```cpp
class BanMan {
public:
    // Ban by IP address (creates /32 or /128 subnet internally)
    void Ban(const CNetAddr& addr, BanReason reason, int64_t duration = DEFAULT_MISBEHAVING_BANTIME);

    // Ban by subnet (e.g., 192.168.0.0/24)
    void Ban(const CSubNet& subnet, BanReason reason, int64_t duration = DEFAULT_MISBEHAVING_BANTIME);

    // Unban
    bool Unban(const CNetAddr& addr);
    bool Unban(const CSubNet& subnet);

    // Check ban status
    bool IsBanned(const CNetAddr& addr) const;
    bool IsBanned(const CSubNet& subnet) const;
    bool GetBanEntry(const CNetAddr& addr, BanEntry& entry) const;

    // Management
    std::map<CSubNet, BanEntry> GetBanned() const;
    void ClearBanned();
    void SweepBanned();  // Remove expired bans

    // Dirty flag for persistence
    bool IsDirty() const;
    void ClearDirty();
};
```

### Ban Persistence

**Header:** `<net/addrdb.h>`

Bans are persisted to `{datadir}/banlist.json` for durability across restarts.

```cpp
class CBanDB {
public:
    explicit CBanDB(const std::filesystem::path& ban_list_path);

    // Write bans to disk
    bool Write(const banmap_t& banSet);

    // Read bans from disk
    bool Read(banmap_t& banSet);
};
```

**banlist.json Format:**

```json
{
  "banned_nets": [
    {
      "subnet": "192.168.1.100/32",
      "ban_until": 1711584000,
      "create_time": 1711497600,
      "reason": "misbehaving"
    }
  ]
}
```

### MisbehaviorTracker

Score-based misbehavior tracking. When a peer's score exceeds the threshold, they are automatically banned.

```cpp
class MisbehaviorTracker {
public:
    static constexpr int BAN_THRESHOLD = 100;

    // Returns true if ban threshold exceeded
    bool Misbehaving(const CNetAddr& addr, int howmuch);

    int GetScore(const CNetAddr& addr) const;
    void ClearScore(const CNetAddr& addr);
    void ClearAll();
};
```

### Ban Constants

| Constant | Value | Description |
|----------|-------|-------------|
| `DEFAULT_MISBEHAVING_BANTIME` | 24 hours | Auto-ban duration for misbehavior |
| `DEFAULT_MANUAL_BANTIME` | 1 year | Default ban duration for manual bans |
| `BAN_THRESHOLD` | 100 | Score to trigger auto-ban |

### RPC Commands

| Command | Description |
|---------|-------------|
| `setban <ip/subnet> add [bantime]` | Ban an IP or subnet |
| `setban <ip/subnet> remove` | Unban an IP or subnet |
| `listbanned` | List all banned IPs/subnets |
| `clearbanned` | Clear all bans |

### Important: IP-Only Banning

When a `CService` (IP:port) is passed to ban functions, only the IP portion is used:

```cpp
// These are equivalent - port is ignored
banman.Ban(CService("192.168.1.1", 2210), BanReason::MANUAL);
banman.Ban(CService("192.168.1.1", 8080), BanReason::MANUAL);
banman.Ban(CNetAddr("192.168.1.1"), BanReason::MANUAL);
```

This ensures that peers cannot evade bans by simply changing their port.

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

## Connection Manager

**Header:** `<net/connman.h>`

The connection manager handles peer connections, address book, and network-level operations.

### ConnectionManager Class

```cpp
class ConnectionManager {
public:
    ConnectionManager(const ConnmanOptions& options);

    // Lifecycle
    bool Start();
    void Stop();
    bool IsRunning() const;

    // Connection type management
    size_t GetConnectionCount(ConnectionType type) const;
    size_t GetFeelerCount() const;
    size_t GetAnchorCount() const;
    bool IsFeelerConnection(PeerId id) const;
    bool CanStartFeeler() const;

    // Anchor connections (eclipse protection)
    void AddAnchorAddress(const CService& addr);
    std::vector<CService> GetAnchorAddresses() const;
    size_t LoadAnchors();
    bool SaveAnchors() const;

    // Local address discovery
    void AddLocalAddress(const CService& addr, LocalAddressScore score);
    std::vector<LocalAddress> GetLocalAddresses() const;
    std::optional<CService> GetBestLocalAddress(const CNetAddr& peer) const;

    // Peer-reported external IP consensus
    void RecordPeerReportedAddress(const CService& addr, PeerId fromPeer);

    // Proxy settings
    void SetProxy(Network net, const ProxySettings& proxy);
    std::optional<ProxySettings> GetProxy(Network net) const;

    // Upload rate limiting
    void SetMaxUploadTarget(uint64_t bytesPerDay);
    uint64_t GetMaxUploadTarget() const;
    void RecordBytesSent(uint64_t bytes);
    void RecordBytesRecv(uint64_t bytes);
    uint64_t GetTotalBytesSent() const;
    uint64_t GetTotalBytesRecv() const;

    // Peer persistence
    size_t LoadPeers();
    bool SavePeers() const;

    // Statistics
    ConnmanStats GetStats() const;

    // Per-network connection counts
    size_t GetNetworkConnectionCount(Network network) const;

    // Address response caching (privacy protection)
    std::vector<CAddress> GetCachedAddrResponse(const Peer& peer);
    void ClearAddrResponseCaches();

    // Extra block-relay peer management
    bool ShouldTryAnotherOutboundPeer() const;
    void SetTryAnotherOutboundPeer(bool flag);
    bool ShouldStartExtraBlockRelayPeers() const;
    void EnableExtraBlockRelayPeers();

    // Reconnection queue (V1 fallback)
    void QueueReconnection(const CAddress& addr, ConnectionType type, bool useV2);
    void ProcessReconnections();

    // Message capture (debugging)
    void SetCaptureMessages(bool capture);
    bool IsCaptureMessages() const;

    // RAII node iteration
    class NodesSnapshot {
    public:
        explicit NodesSnapshot(const ConnectionManager& connman, bool shuffle = false);
        const std::vector<PeerId>& Nodes() const;
        size_t size() const;
        bool empty() const;
    };

    // Extended node counting
    size_t GetNodeCount(ConnectionDirection direction) const;
    void GetNodeStats(std::vector<CNodeStats>& vstats) const;

    // Disconnect operations
    bool DisconnectNode(const std::string& node);
    size_t DisconnectNode(const CSubNet& subnet);
    size_t DisconnectNode(const CNetAddr& addr);

    // Service flags management
    uint64_t GetLocalServices() const;
    void AddLocalServices(uint64_t services);
    void RemoveLocalServices(uint64_t services);

    // Self-connection detection
    bool CheckIncomingNonce(uint64_t nonce) const;

    // Deterministic randomization
    std::pair<uint64_t, uint64_t> GetDeterministicRandomizer(uint64_t id) const;

    // Node iteration with callback
    bool ForNode(PeerId id, std::function<bool(Peer*)> func);
    void ForEachNode(std::function<void(Peer*)> func);

    // Upload target management
    uint64_t GetMaxOutboundTarget() const;
    bool OutboundTargetReached(bool historicalBlockServingLimit) const;
    uint64_t GetOutboundTargetBytesLeft() const;
    int64_t GetMaxOutboundTimeLeftInCycle() const;

    // Message handler
    void WakeMessageHandler();
    bool ShouldRunInactivityChecks(PeerId id) const;

    // Network connection analysis
    bool MultipleManualOrFullOutboundConns(Network net) const;

    // Added node management
    bool AddNode(const AddedNodeParams& params);
    bool AddedNodesContain(const CAddress& addr) const;
    std::vector<AddedNodeInfo> GetAddedNodeInfo(bool include_connected = true) const;

    // Connection management
    bool AddConnection(const std::string& address, ConnectionType conn_type,
                       bool use_v2transport = true);

    // Outbound counting
    size_t GetFullOutboundConnCount() const;
    size_t GetExtraFullOutboundCount() const;
    size_t GetExtraBlockRelayCount() const;
};
```

### CNodeStats Structure

Per-node statistics for RPC and monitoring:

```cpp
struct CNodeStats {
    PeerId nodeid;
    std::string addrName;
    CService addrLocal;
    CService addr;
    ConnectionDirection direction;
    int64_t nTimeConnected;
    int64_t nLastSend;
    int64_t nLastRecv;
    uint64_t nBytesSent;
    uint64_t nBytesRecv;
    int nVersion;
    std::string strSubVer;
    bool fInbound;
    int nStartingHeight;
};
```

### AddedNodeParams and AddedNodeInfo

Manual node management structures:

```cpp
struct AddedNodeParams {
    std::string strAddedNode;   // Address string
    bool m_use_v2transport;     // Use V2 transport
};

struct AddedNodeInfo {
    AddedNodeParams m_params;   // Original parameters
    CService resolvedAddress;   // Resolved IP:port
    bool fConnected;            // Currently connected
    bool fInbound;              // Connection direction
    std::string strNetworkType; // Network type string
};
```

### Extended Node Counting

Count nodes by connection direction:

```cpp
// Count by direction
size_t inbound = connman.GetNodeCount(ConnectionDirection::IN);
size_t outbound = connman.GetNodeCount(ConnectionDirection::OUT);
size_t total = connman.GetNodeCount(ConnectionDirection::BOTH);

// Get detailed per-node stats
std::vector<CNodeStats> stats;
connman.GetNodeStats(stats);
for (const auto& s : stats) {
    // Process each node's statistics
}
```

### Service Flags Management

Atomic service flag operations:

```cpp
// Get current local services
uint64_t services = connman.GetLocalServices();

// Add NODE_PQ service
connman.AddLocalServices(NODE_PQ);

// Remove a service (rare)
connman.RemoveLocalServices(NODE_BLOOM);
```

### Self-Connection Detection

Prevent self-connections via nonce matching:

```cpp
// During VERSION handshake, check remote nonce
if (connman.CheckIncomingNonce(remotePeer.nonce)) {
    // This is a self-connection, disconnect
    peer.Disconnect(DisconnectReason::DUPLICATE_CONN);
}
```

### Deterministic Randomization

Generate deterministic random values for peer selection:

```cpp
// Get randomizer for relay decisions
auto [r1, r2] = connman.GetDeterministicRandomizer(RANDOMIZER_ID_RELAY);

// Use for consistent peer selection
uint64_t selected = (r1 ^ peer.GetId()) % numPeers;
```

### Node Iteration

Iterate over connected nodes with callbacks:

```cpp
// Execute function for specific node
bool found = connman.ForNode(peerId, [](Peer* peer) {
    peer->QueueMessage(pingMsg);
    return true;
});

// Execute function for all nodes
connman.ForEachNode([&](Peer* peer) {
    if (peer->IsReady()) {
        peer->QueueMessage(addrMsg);
    }
});
```

### Upload Target Management

Manage bandwidth limiting for historical block serving:

```cpp
// Check if upload target reached
if (connman.OutboundTargetReached(true)) {
    // Don't serve historical blocks
}

// Get remaining allowance
uint64_t remaining = connman.GetOutboundTargetBytesLeft();

// Get time left in cycle
int64_t timeLeft = connman.GetMaxOutboundTimeLeftInCycle();
```

### Outbound Connection Counting

Count different types of outbound connections:

```cpp
// Full outbound connections (OUTBOUND_FULL_RELAY + MANUAL)
size_t fullOutbound = connman.GetFullOutboundConnCount();

// Extra connections beyond target
size_t extraFull = connman.GetExtraFullOutboundCount();
size_t extraBlockRelay = connman.GetExtraBlockRelayCount();
```

### Global Helper Functions

Network-level utility functions:

```cpp
// Discover local addresses
Discover(connman);

// Get default listen port for chain type
uint16_t port = GetListenPort(ChainType::MAINNET);  // 2210
uint16_t tport = GetListenPort(ChainType::TESTNET); // 12210

// Clear local address list
ClearLocal(connman);

// Add local address with score
AddLocal(connman, CService("192.168.1.100", 2210), LocalAddressScore::IF);
```

### ConnectionManager Constants

```cpp
// Health check interval for AS-map
static constexpr int64_t ASMAP_HEALTH_CHECK_INTERVAL = 24 * 60 * 60;

// File descriptors for message capture
static constexpr int NUM_FDS_MESSAGE_CAPTURE = 1;

// Whitelist defaults
static constexpr bool DEFAULT_WHITELISTRELAY = true;
static constexpr bool DEFAULT_WHITELISTFORCERELAY = false;

// Upload target cycle (24 hours)
static constexpr int64_t UPLOAD_TARGET_CYCLE_SECONDS = 24 * 60 * 60;
```

### Address Response Caching

Prevents timing attacks by caching address responses:

```cpp
struct CachedAddrResponse {
    std::vector<CAddress> m_addrs_response_cache;
    int64_t m_cache_entry_expiration;  // Unix timestamp
};

// Cache expires after 24 hours
static constexpr int64_t ADDR_RESPONSE_CACHE_EXPIRY = 24 * 60 * 60;
```

### LocalAddressScore Enum

Priority scoring for local address discovery:

```cpp
enum class LocalAddressScore : uint8_t {
    NONE = 0,    // Not a valid local address
    IF = 1,      // Found on network interface
    BIND = 2,    // Explicitly bound
    UPNP = 3,    // Discovered via UPnP
    NAT_PMP = 3, // Discovered via NAT-PMP
    HTTP = 3,    // Discovered via HTTP service
    MANUAL = 4,  // User-configured
};
```

### ConnmanStats Structure

Extended statistics including connection type breakdown:

```cpp
struct ConnmanStats {
    // Basic counts
    size_t nPeers;
    size_t nInbound;
    size_t nOutbound;
    int64_t nStartTime;

    // Connection type breakdown
    size_t nOutboundFullRelay;
    size_t nBlockRelayOnly;
    size_t nFeeler;
    size_t nAnchor;
    size_t nManual;

    // Network diversity
    size_t nNetworkGroups;
    double fDiversityScore;  // 0.0 to 1.0

    // Memory usage
    size_t nSendBufferBytes;
    size_t nRecvBufferBytes;

    // Traffic
    uint64_t nTotalBytesSent;
    uint64_t nTotalBytesRecv;
};
```

### Feeler Connections

Feeler connections verify addresses in the address book:

```cpp
// Check if feeler slot is available
if (connman.CanStartFeeler()) {
    // Select untried address from new table
    auto addr = addrman.SelectAddress(0);  // 0% bias = new table
    if (addr) {
        connman.StartFeeler(*addr);
    }
}

// Feeler completes after VERSION/VERACK
// - Success: Mark address as "tried" (Good)
// - Failure: Remove from address book
```

### Anchor Connections

Anchor connections persist across restarts for eclipse attack protection:

```cpp
// At startup, load anchor addresses
size_t loaded = connman.LoadAnchors();

// Connect to anchors before other outbound
for (const auto& anchor : connman.GetAnchorAddresses()) {
    connman.Connect(anchor, ConnectionType::ANCHOR);
}

// At shutdown, save successful block-relay peers as anchors
connman.SaveAnchors();
```

Anchor connections:
- Saved to `anchors.dat` on graceful shutdown
- Loaded and connected to on startup
- Maximum 10 anchor connections
- Provides eclipse attack resistance

### Network Diversity

The connection manager tracks network group diversity:

```cpp
auto stats = connman.GetStats();

// Diversity score: 0.0 (all same group) to 1.0 (perfectly diverse)
if (stats.fDiversityScore < 0.5) {
    // Connections too concentrated in few network groups
    // Prefer addresses from under-represented groups
}

// Number of distinct /16 (IPv4) or /32 (IPv6) prefixes
size_t groups = stats.nNetworkGroups;
```

---

## UPnP Port Mapping

**Header:** `<net/upnp.h>`

UPnP IGD (Internet Gateway Device) support for automatic port forwarding.

### UpnpClient Class

```cpp
UpnpConfig config;
config.enabled = true;
config.discoveryTimeout = 3000;  // 3 seconds
config.leaseDuration = 0;        // Permanent mapping

UpnpClient client(config);
if (client.Initialize() == UpnpResult::SUCCESS) {
    // Get external IP
    std::string extAddr;
    client.GetExternalAddress(extAddr);

    // Add port mapping
    UpnpMapping mapping;
    if (client.AddMapping(2210, 2210, UpnpProtocol::TCP, mapping) == UpnpResult::SUCCESS) {
        // Port mapped successfully
    }

    // Start background renewal
    client.StartRenewalThread();
}
```

### UpnpResult Codes

| Result | Description |
|--------|-------------|
| `SUCCESS` | Operation completed successfully |
| `NO_IGD_FOUND` | No Internet Gateway Device found |
| `IGD_NOT_CONNECTED` | IGD found but not connected to WAN |
| `MAPPING_FAILED` | Port mapping request failed |
| `MAPPING_CONFLICT` | Mapping exists for different host |
| `NO_SUCH_ENTRY` | Mapping doesn't exist (for delete) |

### SSDP Discovery

UPnP uses SSDP (Simple Service Discovery Protocol) to find IGD devices:

- Multicast address: 239.255.255.250:1900
- Search target: `urn:schemas-upnp-org:device:InternetGatewayDevice:1`
- Services: WANIPConnection or WANPPPConnection

---

## Per-Peer Rate Limiting

**Header:** `<net/peer.h>`

Per-peer bandwidth and message rate limiting.

### PeerRateLimits

```cpp
struct PeerRateLimits {
    uint64_t nMaxSendBytesPerSec{0};  // 0 = unlimited
    uint64_t nMaxRecvBytesPerSec{0};  // 0 = unlimited
    uint32_t nMaxAddrPerDay{1000};    // Max ADDR messages per day
    uint32_t nMaxInvPerSec{100};      // Max INV items per second
};
```

### Rate Limiting Methods

```cpp
// Set limits for a peer
peer.SetRateLimits(limits);

// Check if throttled
if (peer.IsSendThrottled(now)) {
    // Skip sending to this peer
}

// Record traffic (returns false if exceeds limit)
if (!peer.RecordBytesSent(bytes, now)) {
    // Peer is over send limit
}

// Rate limit ADDR messages
if (!peer.RecordAddrMessage(count, now)) {
    // ADDR rate limit exceeded - potential DoS
}

// Rate limit INV items
if (!peer.RecordInvItems(count, now)) {
    // INV rate limit exceeded
}
```

### Usage Example

```cpp
// Configure rate limits for historical block serving
PeerRateLimits limits;
limits.nMaxSendBytesPerSec = 512 * 1024;  // 512 KB/s
peer.SetRateLimits(limits);

// In send loop
int64_t now = GetTime();
while (peer.HasMessagesToSend() && !peer.IsSendThrottled(now)) {
    auto msg = peer.GetNextMessage();
    size_t sent = SendMessage(*msg);
    peer.RecordBytesSent(sent, now);
}
```

---

## Local Address Discovery

The connection manager discovers local addresses automatically:

```cpp
// Called at startup
connman.DiscoverLocalAddresses();
```

Discovery sources (in order of priority):
1. **BIND** - Explicitly bound addresses
2. **IF** - Network interface enumeration (getifaddrs)
3. **NAT_PMP** - NAT-PMP external address
4. **UPNP** - UPnP external address
5. **HTTP** - External IP lookup services

---

## Test Coverage

Layer 5/6 includes 54 test suites (~340 test cases):

| Suite | Tests | Description |
|-------|-------|-------------|
| `protocol_tests` | 10 | Protocol version, headers, checksums |
| `netaddress_tests` | 14 | Address parsing, types, subnets |
| `netmessage_tests` | 8 | Message construction, serialization |
| `netparams_tests` | 6 | Network parameters for all chains |
| `banman_tests` | 8 | Ban/unban, misbehavior tracking |
| `transport_tests` | 14 | V1/V2 transport, Kyber handshake, encryption |
| `peer_tests` | 10 | Peer state, queues, version negotiation |
| `connman_tests` | 8 | Connection manager, whitelisting |
| `natpmp_tests` | 12 | NAT-PMP port mapping |
| `peerscore_tests` | 8 | Peer reputation scoring |
| `dnsseeds_tests` | 4 | DNS seed lookup |
| `netgroup_tests` | 6 | Network group diversity |
| `addrman_tests` | 8 | Address manager |
| `selfconn_tests` | 20 | Self-connection, loopback, nonces, external IP |
| `rfc_classification_tests` | 11 | RFC2544, RFC3927, RFC5737, RFC6598, etc. |
| `ipv6_tunneling_tests` | 7 | 6to4, Teredo, NAT64 detection |
| `reachability_tests` | 5 | Network reachability scoring |
| `network_group_key_tests` | 3 | Eclipse prevention grouping |
| `sockaddr_tests` | 5 | POSIX sockaddr interoperability |
| `bip155_tests` | 4 | BIP155 network types |
| `connection_type_tests` | 3 | Connection type classification |
| `feeler_connection_tests` | 1 | Feeler connection management |
| `anchor_connection_tests` | 2 | Anchor persistence |
| `local_address_tests` | 3 | Local address discovery |
| `upload_limit_tests` | 1 | Upload statistics |
| `peer_persistence_tests` | 1 | peers.dat save/load |
| `ipv6_scope_tests` | 2 | Link-local scope ID |
| `connman_stats_extended_tests` | 3 | Extended statistics |
| `privacy_network_tests` | 7 | IsPrivacyNet, IsRelayable |
| `cjdns_prefix_tests` | 3 | HasCJDNSPrefix detection |
| `internal_address_tests` | 4 | SetInternal for DNS seeds |
| `sa_family_tests` | 5 | GetSAFamily socket address family |
| `service_hash_tests` | 5 | CServiceHash unordered container support |
| `service_getkey_tests` | 3 | CService::GetKey with port |
| `address_size_constants_tests` | 7 | Address size constants |
| `new_connection_types_tests` | 5 | ADDR_FETCH, PRIVATE_BROADCAST |
| `transport_protocol_type_tests` | 4 | TransportProtocolType enum |
| `cached_addr_response_tests` | 3 | Address response caching |
| `per_network_count_tests` | 1 | Per-network connection counts |
| `nodes_snapshot_tests` | 2 | NodesSnapshot RAII helper |
| `extra_block_relay_tests` | 4 | Extra block-relay peer flags |
| `message_capture_tests` | 2 | Message capture mode |
| `connman_constants_tests` | 3 | New connection constants |
| `address_prefix_tests` | 3 | IPV4_IN_IPV6_PREFIX, TORV2_IN_IPV6_PREFIX |
| `socket_constructor_tests` | 6 | Socket-based CNetAddr/CService construction |
| `cnetaddr_extended_tests` | 5 | SetIP, SetLegacyIPv6, GetLinkedIPv4Raw |
| `global_helper_tests` | 3 | OnionToString, MaybeFlipIPv6toCJDNS |
| `node_count_direction_tests` | 4 | GetNodeCount by ConnectionDirection |
| `upload_target_tests` | 5 | OutboundTargetReached, BytesLeft, TimeLeftInCycle |
| `service_flags_tests` | 3 | Atomic Add/Remove local services |
| `self_connection_tests` | 4 | CheckIncomingNonce detection |
| `deterministic_randomizer_tests` | 3 | GetDeterministicRandomizer consistency |
| `extra_outbound_count_tests` | 4 | GetExtraFullOutbound/BlockRelayCount |
| `added_node_extended_tests` | 5 | AddedNodeParams, GetAddedNodeInfo |
| `byte_counter_tests` | 3 | GetTotalBytesRecv/Sent tracking |
| `new_constants_tests` | 3 | ASMAP_HEALTH_CHECK_INTERVAL, etc. |
| `upnp_tests` | 6 | UPnP/IGD port mapping |
| `peer_rate_limiting_tests` | 6 | Per-peer bandwidth throttling |
| `local_address_discovery_tests` | 2 | getifaddrs-based discovery |

Run tests:
```bash
ctest --test-dir build -L net
```
