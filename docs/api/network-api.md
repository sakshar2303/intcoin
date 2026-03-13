# Layer 5: P2P Network API Reference

This document describes the network layer APIs for INTcoin, including protocol handling, network addressing, message serialization, and ban management.

## Table of Contents

1. [Protocol Constants](#protocol-constants)
2. [Network Addresses](#network-addresses)
3. [Message Types](#message-types)
4. [Network Parameters](#network-parameters)
5. [Ban Management](#ban-management)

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

## Test Coverage

Layer 5 includes 5 test suites:

| Suite | Tests | Description |
|-------|-------|-------------|
| `protocol_tests` | 10 | Protocol version, headers, checksums |
| `netaddress_tests` | 12 | Address parsing, types, subnets |
| `netmessage_tests` | 8 | Message construction, serialization |
| `netparams_tests` | 6 | Network parameters for all chains |
| `banman_tests` | 8 | Ban/unban, misbehavior tracking |

Run tests:
```bash
ctest --test-dir build -L net
```
