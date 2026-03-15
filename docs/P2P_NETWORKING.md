# P2P Networking Layer

This document describes INTcoin's peer-to-peer networking implementation.

## Overview

INTcoin's P2P layer provides secure, efficient communication between nodes. Key features:

- **Post-quantum encryption** - V2 transport uses Kyber1024 + ChaCha20-Poly1305
- **Eclipse attack resistance** - Network diversity enforcement and address bucketing
- **DoS protection** - Rate limiting, peer scoring, and connection bounds
- **Privacy networks** - Native support for Tor and I2P

## Architecture

```
┌─────────────────────────────────────────────────────────────┐
│                     Application Layer                        │
│              (NetProcessing, Node, Wallet)                   │
└─────────────────────────────────────────────────────────────┘
                              ↓
┌─────────────────────────────────────────────────────────────┐
│                   Connection Manager                         │
│    - Peer lifecycle management                               │
│    - Message routing                                         │
│    - Socket I/O event loop                                   │
└─────────────────────────────────────────────────────────────┘
                              ↓
┌─────────────────────────────────────────────────────────────┐
│                   Transport Layer                            │
│    - V1 (unencrypted) or V2 (post-quantum encrypted)        │
│    - Message framing and checksums                           │
└─────────────────────────────────────────────────────────────┘
                              ↓
┌─────────────────────────────────────────────────────────────┐
│                     Socket Layer                             │
│    - Cross-platform TCP sockets                              │
│    - Non-blocking I/O with poll()                            │
│    - SOCKS5 proxy support                                    │
└─────────────────────────────────────────────────────────────┘
```

## Components

### Connection Manager (`connman.h/cpp`)

Orchestrates all network connections:

```cpp
net::ConnmanOptions options;
options.chainType = net::ChainType::MAINNET;
options.nMaxOutbound = 8;
options.nMaxInbound = 125;
options.fV2Transport = true;

net::ConnectionManager connman(options, &banman);
connman.Start();

// Connect to a peer
PeerId id = connman.Connect(CService("192.168.1.1", 2210));

// Send a message
connman.SendTypedMessage(id, "ping", pingMsg);

// Broadcast to all peers
connman.BroadcastMessage(msg, [](const Peer& p) {
    return p.IsReady();  // Filter function
});
```

### Transport Layer (`transport.h/cpp`)

Two transport versions:

| Version | Encryption | Use Case |
|---------|------------|----------|
| V1 | None (SHA3 checksum) | Testing, regtest |
| V2 | Kyber1024 + ChaCha20-Poly1305 | Production |

V2 handshake:
1. Initiator sends ephemeral Kyber public key (1568 bytes)
2. Responder sends ephemeral Kyber public key (1568 bytes)
3. Initiator sends KEM ciphertext (1568 bytes)
4. Responder sends KEM ciphertext (1568 bytes)
5. Both derive shared session key

### Socket Layer (`socket.h/cpp`)

Cross-platform socket abstraction:

```cpp
// Create and connect
net::Socket sock;
net::SocketError err = sock.Connect(addr, opts);

if (err == net::SocketError::IN_PROGRESS) {
    // Wait for connection
    err = sock.WaitConnect(60000);  // 60 second timeout
}

// Send data
size_t sent;
err = sock.Send(data, size, sent);

// Receive data
size_t received;
err = sock.Receive(buffer, size, received);
```

Event loop for non-blocking I/O:

```cpp
net::SocketEventLoop eventLoop;

eventLoop.Register(handle, net::SocketEvent::READABLE,
    [](SocketHandle h, SocketEvent events) {
        // Handle read event
    });

// Poll for events
eventLoop.Poll(100);  // 100ms timeout
```

### Address Manager (`addrman.h/cpp`)

Stores peer addresses with anti-eclipse properties:

- **NEW table**: 1024 buckets x 64 addresses = 65,536 unconnected addresses
- **TRIED table**: 256 buckets x 64 addresses = 16,384 connected addresses
- Deterministic bucketing based on source IP hash

```cpp
net::AddrMan addrman;

// Add address from peer relay
addrman.AddAddress(service, sourceAddr);

// Mark successful connection
addrman.Good(service);

// Select address for connection
auto addr = addrman.SelectAddress(50);  // 50% bias toward tried
```

### Peer Scoring (`peerscore.h/cpp`)

Track peer reputation:

| Event | Score Change |
|-------|--------------|
| BLOCK_VALID | +5 |
| TX_VALID | +1 |
| HEADERS_VALID | +2 |
| FAST_RESPONSE | +1 |
| INVALID_BLOCK | -20 |
| INVALID_TX | -5 |
| SLOW_RESPONSE | -2 |
| PROTOCOL_VIOLATION | -10 |
| DOS_ATTEMPT | -50 |

Thresholds:
- Score < 10: Disconnect
- Score < 0: Ban
- Score decays toward 50 at 1 point/hour

### Ban Manager (`banman.h/cpp`)

```cpp
net::BanMan banman;

// Ban a peer
banman.Ban(addr, net::BanReason::NODE_MISBEHAVING);

// Check if banned
if (banman.IsBanned(addr)) {
    // Reject connection
}

// Unban
banman.Unban(addr);
```

### Network Diversity (`netgroup.h/cpp`)

Prevents eclipse attacks:

```cpp
net::NetGroupManager diversity;

// Check if connection allowed (max 2 outbound per group)
if (diversity.AllowConnection(addr, false)) {
    diversity.RecordConnection(addr, false);
}
```

Network groups:
- IPv4: /16 prefix
- IPv6: /32 prefix
- Tor/I2P: Single group each

Default limits:
- `maxOutboundPerGroup`: 2 connections
- `maxInboundPerGroup`: 4 connections

### Node Integration (`node/node.cpp`)

The Node class wires together ConnectionManager and NetProcessing:

```cpp
// Message callback: route messages to NetProcessing
m_connman->SetMessageCallback([this](net::PeerId peerId, const net::CNetMessage& msg) {
    m_netProcessing->ProcessMessage(peerId, msg.GetCommand(), msg.payload);
});

// Connection callback: initialize peer state and start handshake
m_connman->SetConnectionCallback([this](net::PeerId peerId, bool inbound) {
    int height = m_chainState->ActiveTip() ? m_chainState->ActiveTip()->nHeight : 0;
    m_netProcessing->InitializePeer(peerId, height, bestBlock);

    if (!inbound) {
        m_netProcessing->StartOutboundHandshake(peerId);  // Send VERSION
    }
});

// Disconnection callback: cleanup peer state
m_connman->SetDisconnectionCallback([this](net::PeerId peerId, net::DisconnectReason reason) {
    m_netProcessing->FinalizeNode(peerId);
});
```

### Threading Model

P2P networking uses multiple threads:

| Thread | Purpose | Location |
|--------|---------|----------|
| I/O Thread | Socket polling, transport handshake | `ConnectionManager::IOThreadFunc` |
| Message Thread | Sync management, peer maintenance | `Node::MessageProcessingLoop` |
| Worker Threads (2) | Parallel message sending, orphan cleanup | `Node::MessageWorkerLoop` |

The I/O thread handles:
- Socket event polling (poll/epoll)
- Transport handshake (V1/V2)
- Message receive buffer management
- Disconnect detection

The message and worker threads handle:
- Application-level message processing
- Outgoing message queuing
- Periodic maintenance (orphan expiration, fee filter updates)
- Sync state management

## Protocol Messages

### VERSION/VERACK Handshake

The VERSION/VERACK handshake is a dual-acknowledgment protocol that establishes peer connections. Both peers must exchange VERSION and VERACK messages before normal message processing begins.

#### Handshake Flow

```
Peer A (Initiator)                    Peer B (Responder)
    |                                      |
    |  TCP connection established          |
    |                                      |
    |----------- VERSION ----------------->|
    |                                      |
    |<---------- VERSION ------------------|
    |<---------- VERACK --------------------|
    |                                      |
    |----------- VERACK ------------------>|
    |                                      |
    |     Handshake Complete - READY       |
```

#### VERSION Message Fields

| Field | Size | Description |
|-------|------|-------------|
| nVersion | 4 bytes | Protocol version (currently 70016) |
| nServices | 8 bytes | Service flags (NODE_NETWORK, NODE_PQ) |
| nTime | 8 bytes | Unix timestamp |
| addrTo | 26 bytes | Recipient's address |
| addrFrom | 26 bytes | Sender's address |
| nNonce | 8 bytes | Random nonce (for self-connection detection) |
| strSubVer | var | User agent string |
| nStartingHeight | 4 bytes | Sender's best block height |
| fRelay | 1 byte | Transaction relay flag |

#### Handshake State Machine

Each peer tracks handshake progress with atomic flags:

```cpp
struct HandshakeState {
    std::atomic<bool> versionSent{false};
    std::atomic<bool> verackSent{false};
    std::atomic<bool> versionReceived{false};
    std::atomic<bool> verackReceived{false};
    std::atomic<int64_t> handshakeStartTime{0};
};

// Handshake is complete when all four flags are true
bool IsComplete() const {
    return versionSent && verackSent && versionReceived && verackReceived;
}
```

#### Peer States

| State | Description |
|-------|-------------|
| DISCONNECTED | No connection |
| CONNECTING | TCP connection in progress |
| CONNECTED | TCP established, handshake pending |
| HANDSHAKING | VERSION/VERACK exchange in progress |
| READY | Handshake complete, normal operation |
| DISCONNECTING | Disconnect in progress |

#### Protocol Validation

During VERSION processing:

1. **Protocol version check**: Reject if `nVersion < MIN_PEER_PROTO_VERSION` (70015)
2. **Self-connection detection**: Reject if `nNonce == ourNonce`
3. **Service validation**: Require `NODE_NETWORK` flag
4. **Duplicate detection**: Reject duplicate VERSION messages

During VERACK processing:

1. **State validation**: Reject if we haven't sent VERSION yet
2. **Duplicate detection**: Reject duplicate VERACK messages
3. **State transition**: Move to READY if handshake now complete

#### Timeouts

| Timeout | Duration | Action |
|---------|----------|--------|
| Handshake | 60 seconds | Disconnect if handshake incomplete |
| No data | 90 seconds | Disconnect if no messages received |

#### Pre-Handshake Message Rejection

Messages other than VERSION and VERACK are rejected until handshake completes:

```cpp
// In ProcessMessage:
if (!peer->IsHandshakeComplete()) {
    if (command != "version" && command != "verack") {
        Misbehaving(peerId, 10);
        return false;
    }
}
```

#### Service Flags

| Flag | Value | Description |
|------|-------|-------------|
| NODE_NETWORK | 1 | Full node (required) |
| NODE_BLOOM | 4 | Bloom filter support |
| NODE_WITNESS | 8 | Witness data support |
| NODE_CF | 64 | Compact filters support |
| NODE_PQ | 256 | Post-quantum transport support |

#### Handshake Summary

| Message | Direction | Description |
|---------|-----------|-------------|
| `version` | Both | Exchange version info, services, height |
| `verack` | Both | Acknowledge version |

### Address Discovery

| Message | Direction | Description |
|---------|-----------|-------------|
| `getaddr` | Out | Request addresses |
| `addr` | In | List of known peers (up to 1000) |
| `addrv2` | In | Extended addresses (Tor v3, I2P) |

### Inventory

| Message | Direction | Description |
|---------|-----------|-------------|
| `inv` | Both | Announce available items |
| `getdata` | Out | Request specific items |
| `notfound` | In | Items not available |

### Blocks

| Message | Direction | Description |
|---------|-----------|-------------|
| `getblocks` | Out | Request block locator |
| `getheaders` | Out | Request headers |
| `headers` | In | Block headers (up to 2000) |
| `block` | In | Full block |

### Compact Blocks (BIP152)

| Message | Direction | Description |
|---------|-----------|-------------|
| `sendcmpct` | Both | Announce compact block support |
| `cmpctblock` | In | Compact block |
| `getblocktxn` | Out | Request missing transactions |
| `blocktxn` | In | Missing transactions |

### Transactions

| Message | Direction | Description |
|---------|-----------|-------------|
| `tx` | Both | Transaction |
| `mempool` | Out | Request mempool contents |

### Bloom Filters (BIP37)

| Message | Direction | Description |
|---------|-----------|-------------|
| `filterload` | Out | Set bloom filter |
| `filteradd` | Out | Add to bloom filter |
| `filterclear` | Out | Clear bloom filter |
| `merkleblock` | In | Filtered block |

### Compact Block Filters (BIP157/158)

| Message | Direction | Description |
|---------|-----------|-------------|
| `getcfilters` | Out | Request filters |
| `cfilter` | In | Block filter |
| `getcfheaders` | Out | Request filter headers |
| `cfheaders` | In | Filter headers |
| `getcfcheckpt` | Out | Request checkpoints |
| `cfcheckpt` | In | Filter checkpoints |

### Ping/Pong

| Message | Direction | Description |
|---------|-----------|-------------|
| `ping` | Out | Latency check |
| `pong` | In | Latency response |

### Other

| Message | Direction | Description |
|---------|-----------|-------------|
| `sendheaders` | Out | Prefer headers over inv |
| `feefilter` | Both | Minimum fee rate |
| `reject` | In | Message rejection (deprecated) |
| `notfound` | In | Requested item not available |

## Message Handler Implementation Status

All protocol messages are fully implemented in `NetProcessing`:

| Category | Messages | Status |
|----------|----------|--------|
| Handshake | version, verack | Complete |
| Discovery | getaddr, addr, addrv2 | Complete |
| Inventory | inv, getdata, notfound | Complete |
| Blocks | block, getblocks, getheaders, headers | Complete |
| Compact Blocks | sendcmpct, cmpctblock, getblocktxn, blocktxn | Complete |
| Transactions | tx, mempool | Complete |
| Bloom Filters | filterload, filteradd, filterclear, merkleblock | Complete |
| Compact Filters | getcfilters, cfilter, getcfheaders, cfheaders, getcfcheckpt, cfcheckpt | Complete |
| Fee Filter | feefilter | Complete |
| Other | ping, pong, sendheaders, reject | Complete |

## Fee Filtering (BIP133)

Peers can request not to receive transactions below a fee rate threshold:

```cpp
// Receive fee filter from peer
void ProcessFeeFilterMessage(uint64_t peerId, const std::vector<uint8_t>& payload);

// Send fee filter to peers
void SendFeeFilter(uint64_t peerId, int64_t minFeeRate);

// Check if tx passes peer's fee filter before relaying
bool PassesFeeFilter(uint64_t peerId, const CTransaction& tx);
```

The fee rate is in satoshis per 1000 bytes. Transactions below this rate are not relayed to the peer.

## Reject Messages (BIP61)

While deprecated, reject messages are useful for debugging:

```cpp
// Rejection codes
enum class RejectCode : uint8_t {
    MALFORMED = 0x01,       // Malformed message
    INVALID = 0x10,         // Invalid message
    OBSOLETE = 0x11,        // Obsolete version
    DUPLICATE = 0x12,       // Duplicate transaction/block
    NONSTANDARD = 0x40,     // Non-standard transaction
    DUST = 0x41,            // Output below dust threshold
    INSUFFICIENTFEE = 0x42, // Fee too low
    CHECKPOINT = 0x43       // Checkpoint mismatch
};

// Send rejection
SendReject(peerId, "tx", RejectCode::INSUFFICIENTFEE, "fee too low", txid);
```

## Privacy Networks

### Tor v3

Supports Tor v3 (.onion) addresses:
- 56-character base32 encoded
- Contains: 32-byte public key + 2-byte checksum + version byte
- Fully routable through SOCKS5 proxy

```cpp
net::CNetAddr addr;
addr.SetFromString("xyz...abc.onion");  // 56 chars + .onion
```

### I2P

Supports I2P (.b32.i2p) addresses:
- 52-character base32 encoded
- Contains: 32-byte hash of destination

```cpp
net::CNetAddr addr;
addr.SetFromString("xyz...abc.b32.i2p");  // 52 chars + .b32.i2p
```

## Bloom Filters (SPV)

For lightweight clients:

```cpp
// Create filter for 100 elements, 0.01% FP rate
net::CBloomFilter filter(100, 0.0001, tweak, net::BLOOM_UPDATE_ALL);

// Add address to filter
filter.insert(addressHash);

// Check transaction relevance
if (filter.IsRelevantAndUpdate(tx)) {
    // Transaction matches filter
}
```

## Peer Eviction

When connection limit is reached, select worst peer to evict:

1. Protect 4 peers with lowest latency
2. Protect 4 peers with most recent block/tx
3. Protect 8 longest-connected peers
4. Protect 1 peer per network type (diversity)
5. From remaining, evict lowest-score peer in largest network group

```cpp
std::vector<net::EvictionCandidate> candidates = /* ... */;
int evictPeerId = net::SelectPeerForEviction(candidates);
```

## Connection Limits

| Parameter | Value | Description |
|-----------|-------|-------------|
| MAX_OUTBOUND | 8 | Target outbound connections |
| MAX_INBOUND | 125 | Maximum inbound connections |
| MAX_TOTAL | 133 | Total connection limit |
| CONNECT_TIMEOUT | 60s | Connection timeout |
| PING_INTERVAL | 2min | Ping frequency |
| PING_TIMEOUT | 20min | Ping response timeout |

## Memory Bounds

To prevent memory exhaustion, peer state uses bounded sets with FIFO eviction:

| Set | Max Size | Purpose |
|-----|----------|---------|
| knownTxs | 10,000 | Transactions peer has |
| knownBlocks | 1,000 | Blocks peer has |
| requestedTxs | 1,000 | Transactions we requested |
| requestedBlocks | 128 | Blocks we requested |

```cpp
// BoundedSet template with automatic eviction
template<typename T>
class BoundedSet {
public:
    explicit BoundedSet(size_t maxSize);

    bool insert(const T& value);   // Returns false if duplicate
    bool contains(const T& value); // O(log n) lookup
    void erase(const T& value);    // Properly removes from order tracking
    size_t size() const;
    void clear();
};

// Usage in PeerState
struct PeerState {
    BoundedSet<uint256> knownTxs{MAX_KNOWN_TXS_PER_PEER};
    BoundedSet<uint256> knownBlocks{MAX_KNOWN_BLOCKS_PER_PEER};
    // ...
};
```

The `BoundedSet` ensures that even malicious peers cannot exhaust memory by sending large numbers of inventory announcements.

## DNS Seeds

Mainnet:
- seed.international-coin.org
- seed2.international-coin.org
- seed3.international-coin.org

Testnet:
- testnet-seed.international-coin.org
- testnet-seed2.international-coin.org
- testnet-seed3.international-coin.org

## Hardcoded Seeds

| Location | IP | Port |
|----------|-----|------|
| US | 74.208.112.43 | 2210 |
| EU | 87.106.23.239 | 2210 |
| UK | 51.155.97.192 | 2210 |

## Testing

```bash
# Run all P2P tests
./bin/test_intcoin --run_test=p2p_tests

# Run specific test suite
./bin/test_intcoin --run_test=p2p_tests/bloom_filter_tests
./bin/test_intcoin --run_test=p2p_tests/tor_i2p_tests

# Run by label
ctest -L p2p
```

## Configuration

Command line options:

```bash
intcoind -connect=192.168.1.1:2210  # Connect to specific peer
intcoind -addnode=192.168.1.2:2210  # Add peer to connect list
intcoind -maxconnections=50          # Limit total connections
intcoind -listen=0                   # Disable listening
intcoind -proxy=127.0.0.1:9050       # Use SOCKS5 proxy (Tor)
intcoind -onlynet=onion              # Only connect to Tor
intcoind -nov2transport              # Disable V2 transport
```

## Security Considerations

1. **Always use V2 transport in production** - V1 is unencrypted
2. **Monitor peer scores** - Low scores indicate misbehavior
3. **Check network diversity** - Single group > 50% is a warning
4. **Enable ban persistence** - Bans are saved to disk
5. **Use DNS seeds cautiously** - They can be compromised
6. **Validate all messages** - Malformed messages trigger misbehavior
