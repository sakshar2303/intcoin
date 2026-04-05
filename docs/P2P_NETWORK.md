# P2P Network Documentation

This document describes INTcoin's peer-to-peer network layer, including peer discovery, connection management, and security features.

**Note:** INTcoin's P2P implementation is original code designed for post-quantum security (SHA3-256 hashing, Dilithium5 signatures, Kyber1024 key exchange), not a port from other projects.

**Implementation Status:** This document includes both implemented features and planned enhancements. Features marked with RPC commands that don't exist (e.g., `getdandelioninfo`, `geterlayinfo`, `setportmapping`) are planned for future releases. Core P2P functionality (peer discovery, connection management, V2 encrypted transport) is implemented.

## Overview

INTcoin uses a decentralized P2P network for propagating blocks and transactions. The network layer provides:

- Peer discovery and connection management
- Message serialization and routing
- Ban scoring and reputation tracking
- Geographic diversity enforcement
- Eclipse attack detection
- Privacy network support (Tor/I2P)

## Network Architecture

### Modular Source Organization

The P2P layer is organized into focused modules:

| File | Purpose | Key Classes |
|------|---------|-------------|
| `network.cpp` | Main P2PNode coordinator | `P2PNode`, `Peer` |
| `connman.cpp` | Connection lifecycle management | `CConnman`, `ConnectionLimits` |
| `peer_manager.cpp` | Message processing | `PeerManagerImpl` |
| `discovery.cpp` | Peer discovery | `PeerDiscovery` |
| `net.cpp` | Socket handling | `SocketPoller`, `SocketHandlerThread` |
| `protocol.cpp` | Message serialization | `MessageSerializer` |
| `eviction.cpp` | Peer eviction algorithm | `EvictionManager` |
| `addrman.cpp` | Address management | `AddressManager` |
| `net_transport.cpp` | V2 encrypted transport | `V2Transport` (Kyber1024) |

### Core Components

```
┌─────────────────────────────────────────────────────────────────┐
│                        P2PNode (network.cpp)                     │
│              Main coordinator, peers map, message loop           │
├─────────────────────────────────────────────────────────────────┤
│  ┌──────────────────────────────────────────────────────────┐   │
│  │                    CConnman (connman.cpp)                 │   │
│  │   Connection lifecycle, slot management, reconnection    │   │
│  │   RegisterConnection/UnregisterConnection                │   │
│  │   ThreadOpenConnections, ThreadOpenAddedConnections      │   │
│  └──────────────────────────────────────────────────────────┘   │
│  ┌──────────────────────────────────────────────────────────┐   │
│  │                  PeerManager (peer_manager.cpp)           │   │
│  │   Message processing, protocol state, misbehavior        │   │
│  └──────────────────────────────────────────────────────────┘   │
│  ┌──────────────────────────────────────────────────────────┐   │
│  │                  PeerDiscovery (discovery.cpp)            │   │
│  │   DNS seeds, seed nodes, peers.dat persistence           │   │
│  └──────────────────────────────────────────────────────────┘   │
├─────────────────────────────────────────────────────────────────┤
│  ┌──────────────┐  ┌──────────────┐  ┌──────────────────────┐  │
│  │   Address    │  │   Eclipse    │  │   Health             │  │
│  │   Manager    │  │   Detector   │  │   Monitor            │  │
│  └──────────────┘  └──────────────┘  └──────────────────────┘  │
│  ┌──────────────┐  ┌──────────────┐  ┌──────────────────────┐  │
│  │   Anchor     │  │   Feeler     │  │   Reputation         │  │
│  │   Manager    │  │   Manager    │  │   Manager            │  │
│  └──────────────┘  └──────────────┘  └──────────────────────┘  │
└─────────────────────────────────────────────────────────────────┘
```

### CConnman - Connection Manager

CConnman handles connection lifecycle and slot management:

```cpp
class CConnman {
    // Slot tracking
    void RegisterConnection(uint64_t peer_id, ConnectionType type, const NetworkAddress& addr);
    void UnregisterConnection(uint64_t peer_id);
    bool CanMakeConnection(ConnectionType type) const;

    // Connection counts (atomic)
    size_t GetFullOutboundConnCount() const;
    size_t GetExtraFullOutboundCount() const;

    // Threads
    void ThreadOpenConnections();       // Maintain outbound connections
    void ThreadOpenAddedConnections();  // Manage -addnode connections
};
```

### Connection Types

| Type | Description | Relay |
|------|-------------|-------|
| `OUTBOUND_FULL` | Standard outbound connection | Blocks + Txs |
| `OUTBOUND_BLOCK_RELAY` | Block-only connection | Blocks only |
| `INBOUND` | Incoming connection | Blocks + Txs |
| `FEELER` | Temporary test connection | None |
| `ANCHOR` | Persistent reliable peer | Blocks + Txs |
| `MANUAL` | User-requested connection | Blocks + Txs |

### Connection Limits

- **Maximum Outbound**: 8 connections (6 full-relay + 2 block-relay-only)
- **Maximum Inbound**: 125 connections
- **Maximum Anchors**: 10 peers
- **Maximum Feelers**: 2 concurrent

## P2P Security Features

INTcoin implements comprehensive P2P security mechanisms:

### DNS Fallback Delay

Waits 11 seconds for connections from `peers.dat` before querying DNS seeds:
- Reduces unnecessary DNS queries
- Improves privacy (fewer DNS lookups)
- Prioritizes known-good peers

```cpp
// Constants in network_types.h
constexpr auto DNS_SEED_DELAY = std::chrono::seconds(11);
constexpr size_t MIN_CONNECTIONS_SKIP_DNS = 1;
```

### Address Rate Limiting

Token bucket rate limiter prevents addr flooding attacks:

| Parameter | Value |
|-----------|-------|
| Rate | 0.1 addresses/second |
| Burst | 1000 addresses |
| GETADDR Response | Exempt (one-time) |

```cpp
// Per-peer rate limiter
AddrRateLimiter rate_limiter;
if (!rate_limiter.TryConsume(addr_count)) {
    // Rate limited
}
```

### GETADDR Response Caching

24-hour cache prevents address fingerprinting:

| Parameter | Value |
|-----------|-------|
| Cache Lifetime | 24 hours |
| Max Addresses | 1000 |
| Response | Same for all peers |

All peers receive identical cached responses, preventing attackers from tracking changes in address knowledge.

### Block-Relay-Only Connections

2 dedicated outbound slots relay only blocks (no transactions, no addresses):

| Slot Type | Count | Relay |
|-----------|-------|-------|
| Full Relay | 6 | Blocks + Txs + Addr |
| Block-Relay-Only | 2 | Blocks only |

**INTcoin-specific `disabletx` message**: Sent after handshake to signal block-relay-only mode.

```cpp
// Check slot availability
if (HasBlockRelaySlotAvailable()) {
    AddBlockRelayPeer(address);
}
```

Benefits:
- Obfuscates network topology
- Prevents transaction origin fingerprinting
- Harder for spy nodes to map

### Test-Before-Evict

Prevents address manager poisoning by testing addresses before eviction.

**Activation Status:** Test-before-evict is **automatically activated** when P2PNode starts. The cryptographic bucket key is initialized with secure random bytes and the eviction test callback is configured to perform TCP connection tests.

**How It Works:**
1. When a new address would evict an existing successful address from a bucket
2. Instead of immediate eviction, the existing address is queued for testing
3. A connection test is performed to verify if the address is still reachable
4. Only if the test fails is the address actually evicted

**Automatic Activation:**

P2PNode automatically initializes test-before-evict during startup:

```cpp
// In P2PNode::Impl constructor:
// 1. Generate cryptographic bucket key using platform::SecureRandom64()
// 2. Initialize AddressManager with the key

// In P2PNode::Start():
// 3. Set eviction test callback that performs TCP connection tests

// In P2PNode::ProcessMessages() (every 30 seconds):
// 4. Process pending eviction tests and call ProcessEvictionTestResult()
```

**Manual Activation (for custom implementations):**

```cpp
// Create AddressManager and initialize with secure key
AddressManager address_manager;
std::array<uint8_t, 32> secret_key;
// Fill secret_key with secure random bytes
address_manager.InitializeKey(secret_key);

// Set eviction test callback
address_manager.SetEvictionTestCallback([](const NetworkAddress& addr) {
    // Attempt TCP connection with 5-second timeout
    return TryConnect(addr, std::chrono::seconds(5));
});

// Process pending tests periodically (every 30 seconds)
for (const auto& addr : address_manager.GetPendingEvictionTests()) {
    bool reachable = TestConnection(addr);
    address_manager.ProcessEvictionTestResult(addr, reachable);
}
```

**Implementation Notes:**
- Connection tests use non-blocking sockets with 2-5 second timeouts
- Tests are processed every 30 seconds in the main message loop
- Failed tests result in the address being evicted and the new address taking its place
- Successful tests retain the existing address and discard the new one

**Configuration Constants:**
| Parameter | Value | Description |
|-----------|-------|-------------|
| Max Pending Tests | 10 | Maximum concurrent eviction tests queued |
| Test Timeout | 5 seconds | Recommended connection test timeout |

Benefits:
- Prevents attackers from evicting good addresses by flooding with bad ones
- Maintains high-quality address database
- Reduces eclipse attack surface by preserving known-good peers

### Cryptographic Bucket Placement

Uses SHA3-256 keyed hashing for bucket assignment:

```cpp
// Initialize with secret key at startup
std::array<uint8_t, 32> key;
// ... fill with secure random bytes
address_manager.InitializeKey(key);

// Bucket index is now cryptographically derived
size_t bucket = address_manager.GetBucket(addr, is_new_bucket);
```

| Parameter | Value |
|-----------|-------|
| Hash | SHA3-256 (INTcoin native) |
| Key Size | 32 bytes |
| NEW Buckets | 1024 |
| TRIED Buckets | 256 |
| Bucket Size | 64 addresses |

Benefits:
- Attackers cannot predict bucket placement
- Better eclipse attack resistance
- Uses INTcoin's native SHA3 (not SHA2)

### Address Validation

INTcoin validates addresses at multiple points to prevent invalid or self-referential addresses from persisting:

#### Non-Routable Address Filtering

Addresses are validated using `IsRoutable()` before use:

```cpp
// In DiscoverPeers() - filter when loading from peers.dat
if (!peer.IsRoutable()) {
    LogF(LogLevel::DEBUG, "Skipping non-routable address: %s", peer.ToString().c_str());
    continue;
}

// In SavePeerAddresses() - clean before persisting
all_addresses.erase(
    std::remove_if(all_addresses.begin(), all_addresses.end(),
        [](const NetworkAddress& addr) { return !addr.IsRoutable(); }),
    all_addresses.end());
```

Filtered address types:
| Type | Example | Reason |
|------|---------|--------|
| Bind-Any | `0.0.0.0`, `::` | Invalid destination |
| Loopback | `127.0.0.1`, `::1` | Self-connection |
| Private | `192.168.x.x`, `10.x.x.x` | Not globally routable |
| Link-Local | `169.254.x.x`, `fe80::` | Not routable |

#### Self-Address Filtering

Prevents the node from connecting to itself via NAT reflection:

```cpp
// In RelayAddress() - don't relay own external address
if (impl_->local_address_detected) {
    bool same_ip = std::memcmp(addr.ip.data(), impl_->local_address.ip.data(), 16) == 0;
    if (same_ip && addr.port == impl_->listen_port) {
        return;  // Don't relay self-address
    }
}

// RemoveAddressFromPeers() - remove self-address when detected
static Result<void> RemoveAddressFromPeers(const NetworkAddress& addr_to_remove);
```

When the node detects its external IP (via incoming peer's `addrlocal` or `LocalAddressSource`), it:
1. Removes that address from `peers.dat` to prevent reconnection attempts
2. Filters the address from outgoing ADDR relay
3. Rejects the address in incoming ADDR messages

**Root Cause Fixed:** Previously, nodes behind NAT could accumulate self-addresses in `peers.dat` via ADDR relay. These addresses would persist across restarts, causing the node to repeatedly attempt self-connections and reduce effective peer count.

## Peer Discovery

### Discovery Methods

1. **Hardcoded Seeds**: Direct IP addresses for bootstrap
2. **DNS Seeds**: DNS-based peer discovery
3. **Peer Exchange**: ADDR/GETADDR message protocol
4. **Persistent Storage**: peers.dat file

### Seed Nodes

Mainnet seeds:
- 74.208.112.43:2210 (US - Primary)
- 87.106.23.239:2210 (EU - Lightning, Explorer)
- 51.155.97.192:2210 (UK - Secondary)

Tor seeds:
- 2hjferbjbcva7xpph5ypu5hbwo4nk34gxk5r3rrl65qbxopl4vvfikid.onion:2210 (US)
- xaxvkklqb64opv6ypi264ypb6gphklzkddaezqnrkpjru2vp4gueriid.onion:2210 (EU)
- p3puc3fcv45htpdkukywx6fmyqsefl5bmbotnxbzris4qfx7qwtkdqad.onion:2210 (UK)

I2P seeds:
- zjaaysmdklybp5jegvxfftanrjjmgmhsderzbip6uoofjrewf63q.b32.i2p:2210 (US)
- zps4bypv2uwmg6afkuol6r2imlpvrfz43gi3ax4viv76ubh477za.b32.i2p:2210 (EU)
- pily7c47krcenpqdkvbsv223o7tmgujpj6o2t6zgzyzq2nxaw4rq.b32.i2p:2210 (UK)

### Seed Node Relay

Seed nodes are automatically relayed to other peers via GETADDR responses:

1. **Bootstrap Phase**: Seed nodes are added to the address manager with `Source::HARDCODED`
2. **GETADDR Response**: Address manager contents (including seeds) are included in responses
3. **Network Propagation**: New nodes learn about all seeds from any connected peer

**Why This Matters:**
- New nodes don't need to connect to all seeds directly
- Connecting to one seed reveals all infrastructure nodes
- Creates a proper peer mesh with full address propagation
- Improves network resilience if some seeds are temporarily unreachable

```cpp
// Seed nodes added to address manager during bootstrap
for (const auto& seed : seeds) {
    if (seed.IsRoutable()) {
        address_manager.AddAddress(seed, PeerAddressInfo::Source::HARDCODED);
    }
}
```

### DNS Seeds

- seed1.international-coin.org
- seed2.international-coin.org
- seed3.international-coin.org

### Parallel DNS Queries

DNS seeds are queried in parallel using `std::async` for faster bootstrap:

```cpp
// Configuration
struct DNSSeedConfig {
    size_t parallel_queries{3};        // Query up to 3 seeds simultaneously
    std::chrono::seconds query_timeout{10};
    bool prefer_healthy{true};         // Prioritize high-scoring seeds
};

// Parallel query implementation
std::vector<std::future<DNSQueryResult>> futures;
for (const auto& seed : SelectBestDNSSeeds(config.parallel_queries)) {
    futures.push_back(std::async(std::launch::async, [&]() {
        return QueryDNSSeed(seed);
    }));
}
```

**Health-based seed selection:**
- Seeds scored by success rate and response time
- Quarantined seeds skipped (3 consecutive failures)
- Quarantine expires after 30 minutes

### DNS Seed Health Tracking

```cpp
struct DNSSeedInfo {
    std::string hostname;
    uint64_t total_queries;
    uint64_t successful_queries;
    uint64_t addresses_returned;
    std::chrono::milliseconds avg_response_time;
    uint32_t consecutive_failures;
    bool quarantined;

    double GetHealthScore() const;  // 0.0 to 1.0
};
```

**RPC method:**
```bash
$ intcoin-cli getdnsseedinfo
{
  "seeds": [
    {
      "hostname": "seed1.international-coin.org",
      "health_score": 0.95,
      "quarantined": false,
      ...
    }
  ]
}
```

**Health Persistence:**

DNS seed health data is persisted to `~/.intcoin/dnsseed_health.dat`:

| Feature | Description |
|---------|-------------|
| Binary format | Versioned format with magic bytes |
| Auto-save | Every 30 minutes and on shutdown |
| Auto-load | On startup to prioritize healthy seeds |
| Metric storage | All per-seed statistics preserved |

File format (v1):
```
[4 bytes] Magic: "DNSH"
[4 bytes] Version: 1
[4 bytes] Entry count
Per entry:
  [4 bytes] hostname length + hostname
  [8 bytes] total_queries
  [8 bytes] successful_queries
  [8 bytes] addresses_returned
  [8 bytes] avg_response_time_ms
  [4 bytes] consecutive_failures
  [1 byte]  quarantined flag
  [8 bytes] quarantine_until (Unix timestamp)
```

```cpp
// Save/load methods
Result<void> SaveDNSSeedHealth(const std::string& path = "");
Result<void> LoadDNSSeedHealth(const std::string& path = "");
```

### Adaptive Discovery Intervals

Discovery frequency adapts based on peer count:

| Peer Count | Discovery Interval | ADDR Request Interval |
|------------|-------------------|----------------------|
| 0-2 | 30 seconds | 60 seconds |
| 3-8 | 2 minutes | 2 minutes |
| 9-16 | 5 minutes | 5 minutes |
| 17+ | 10 minutes | 5 minutes |

## UPnP/NAT-PMP Port Mapping

Automatic port forwarding for nodes behind NAT routers.

### Configuration

```cpp
struct PortMappingConfig {
    bool enabled{true};                    // Enable automatic port mapping
    bool upnp_enabled{true};               // Try UPnP protocol
    bool natpmp_enabled{true};             // Try NAT-PMP protocol
    uint16_t external_port{0};             // 0 = same as internal
    std::chrono::seconds lease_duration{3600};
    std::chrono::seconds refresh_interval{1800};
};
```

### Protocol Priority

1. **UPnP IGDv2** - Preferred for modern routers
   - IPv6 SSDP discovery (ff02::c on port 1900)
   - WANIPv6FirewallControl for IPv6 pinholes
   - Enhanced status/error reporting

2. **UPnP IGDv1** - Universal Plug and Play (legacy routers)
   - IPv4 SSDP discovery (239.255.255.250:1900)
   - SOAP-based port mapping
   - WANIPConnection service

3. **NAT-PMP** - NAT Port Mapping Protocol (Apple/BSD)
   - UDP to gateway:5351
   - RFC 6886 compliant

### IGDv2 and IPv6 Support

Enhanced UPnP discovery with IGDv2 and IPv6:

```cpp
struct PortMappingConfig {
    // ... existing fields ...
    bool ipv6_enabled{true};      // Try IPv6 pinholes
    bool prefer_igdv2{true};      // Prefer IGDv2 if available
};

struct IGDv2Info {
    std::string control_url;
    bool is_v2{false};
    bool ipv6_firewall{false};    // Has WANIPv6FirewallControl
    std::string firewall_url;
};
```

**IPv6 Pinhole Management:**

```cpp
// Add IPv6 firewall pinhole (returns unique ID)
Result<std::string> AddIPv6Pinhole(
    uint16_t internal_port,
    const std::string& remote_host = "",
    uint16_t remote_port = 0,
    uint32_t lease_seconds = 3600
);

// Remove pinhole by unique ID
Result<void> RemoveIPv6Pinhole(const std::string& unique_id);
```

**Discovery flow:**
1. Try IPv6 SSDP (ff02::c) if ipv6_enabled
2. Try IPv4 SSDP (239.255.255.250)
3. Check for IGDv2 services first if prefer_igdv2
4. Fall back to IGDv1
5. Try NAT-PMP as last resort

### Usage

```cpp
// Initialize port mapping after listen()
auto result = node.InitializePortMapping();
if (result.IsOk()) {
    auto state = result.GetValue();
    std::cout << "Port mapped: " << state.external_ip << ":"
              << state.external_port << " via " << state.protocol << "\n";
}

// Refresh before lease expiry (automatic in main loop)
node.RefreshPortMapping();

// Remove on shutdown
node.RemovePortMapping();
```

### Qt Integration

The Qt wallet's settings page wires directly to the P2P node:

- Check "Map port using UPnP" → Initializes port mapping
- Uncheck → Removes existing mapping
- Error dialog with troubleshooting if mapping fails

### RPC Methods

```bash
# Get current mapping status
$ intcoin-cli getportmapping
{
  "mapping_active": true,
  "protocol": "UPnP",
  "gateway_ip": "192.168.1.1",
  "external_ip": "203.0.113.45",
  "external_port": 2210,
  "internal_port": 2210
}

# Configure port mapping
$ intcoin-cli setportmapping '{"enabled": true, "upnp_enabled": true}'
```

### Failure Handling

After 3 consecutive refresh failures:
1. Mapping marked inactive
2. Warning logged with manual port forwarding instructions
3. Node continues operating (just without inbound)

## Proxy Support

### SOCKS5 Proxy Configuration

Connect to Tor/I2P networks via SOCKS5 proxy:

```cpp
// Configure Tor proxy
ProxyConfig tor_proxy;
tor_proxy.type = ProxyType::SOCKS5;
tor_proxy.host = "127.0.0.1";
tor_proxy.port = 9050;  // Default Tor port
node.SetTorProxy(tor_proxy);

// Configure I2P proxy
ProxyConfig i2p_proxy;
i2p_proxy.type = ProxyType::SOCKS5;
i2p_proxy.host = "127.0.0.1";
i2p_proxy.port = 7656;  // I2P SAM bridge
node.SetI2PProxy(i2p_proxy);
```

### Automatic Proxy Routing

Addresses are automatically routed through appropriate proxy:
- `.onion` addresses → Tor proxy
- `.i2p` addresses → I2P proxy

```cpp
if (node.RequiresProxy(address)) {
    auto result = node.ConnectThroughProxy(address, proxy);
}
```

### SOCKS5 Protocol

Full SOCKS5 implementation with:
- No authentication (`SOCKS5_AUTH_NONE`)
- Username/password authentication (`SOCKS5_AUTH_USERPASS`)
- Domain name addressing (`SOCKS5_ATYP_DOMAIN`)
- Connection timeout handling

## Eclipse Attack Detection

### Overview

Eclipse attacks occur when an attacker controls all of a node's connections, allowing them to isolate the node from the honest network.

### Detection Metrics

1. **Chain Tip Diversity**: Monitor unique chain tips from outbound peers
2. **Stale Tip Detection**: Alert when no new blocks for extended periods
3. **Partition Score**: Calculate likelihood of being partitioned (0.0-1.0)

### Configuration

```cpp
EclipseDetectionConfig config;
config.min_unique_tips = 2;                    // Minimum unique chain tips
config.stale_tip_threshold = std::chrono::seconds(1800);  // 30 minutes
config.check_interval = std::chrono::seconds(300);        // 5 minutes
config.partition_score_threshold = 0.7;        // Alert threshold
config.min_outbound_for_check = 3;             // Minimum outbound peers

node.SetEclipseDetectionConfig(config);
```

### Alert Callbacks

```cpp
node.GetEclipseDetector().SetAlertCallback(
    [](double score, const std::string& reason) {
        LogF(LogLevel::WARNING, "Partition detected (score=%.2f): %s",
             score, reason.c_str());
    }
);
```

### Partition Score Calculation

| Factor | Weight | Condition |
|--------|--------|-----------|
| Low tip diversity | +0.3 | < 2 unique tips with 3+ outbound |
| Stale chain | +0.4 | No blocks for 30+ minutes |
| Same height | +0.3 | All peers at same height for 10+ minutes |

## Outbound Diversity

### Purpose

Prevent Sybil attacks by ensuring outbound connections are distributed across different network segments.

### Diversity Policy

```cpp
OutboundDiversityPolicy policy;
policy.max_peers_per_asn = 2;           // Max 2 peers per ASN
policy.max_peers_per_netgroup = 2;      // Max 2 peers per /16 subnet
policy.min_unique_countries = 3;        // Minimum 3 countries
policy.min_unique_asns = 4;             // Minimum 4 ASNs
policy.enforce_tor_diversity = true;    // Tor as separate "country"
policy.enforce_i2p_diversity = true;    // I2P as separate "country"

node.SetDiversityPolicy(policy);
```

### Diversity Checks

Before connecting to a new peer:

```cpp
if (!node.MeetsDiversityRequirements(address)) {
    // Connection would violate diversity policy
    return;
}
```

### Diversity Statistics

```cpp
auto stats = node.GetDiversityEnforcer().GetDiversityStats(peers, geo_manager);
// stats.unique_asns
// stats.unique_countries
// stats.unique_netgroups
// stats.meets_policy
```

### ASMap Support

ASMap files provide ASN (Autonomous System Number) mapping for IP addresses, enabling more accurate peer diversity than /16 subnet grouping.

**Command Line:**
```bash
./intcoind -asmap=/path/to/asmap.dat
```

**Benefits:**
- More accurate ASN-based peer grouping than /16 subnets
- Better resistance against eclipse attacks from single AS operators
- Compatible with BIP 155 ASMap file format

**RPC Status:**
```bash
./intcoin-cli getnetworkinfo
# Returns: asmap_enabled, asmap_file, asmap_size
```

**ASMap File Sources:**
- Generate from BGP route data using `kartograf` tool
- Download pre-built files from routing data providers

## Transaction Privacy: Dandelion++

Dandelion++ obscures the originating node of transactions to protect sender privacy.

### Protocol Overview

Transactions propagate in two phases:

| Phase | Duration | Behavior |
|-------|----------|----------|
| **Stem** | ~30 seconds | Relay to single peer per hop |
| **Fluff** | Permanent | Broadcast to all peers |

### P2P Enforcement

The TX handler properly routes through Dandelion++:

```cpp
// In HandleTx (network.cpp:9450)
if (p2pnode->GetDandelionManager()) {
    p2pnode->HandleReceivedTransactionDandelion(tx_hash, peer.id);
} else {
    p2pnode->BroadcastTransaction(tx_hash, peer.id);
}
```

**Stem relay implementation:**
```cpp
Result<void> P2PNode::StemRelayTransaction(const uint256& tx_hash, uint64_t peer_id) {
    // Find peer by ID
    // Create INV message with single transaction
    // Send via peer->SendMessage()
    // Track in Dandelion metrics
}
```

### Configuration

```cpp
privacy::DandelionConfig config;
config.fluff_probability = 0.1;      // 10% chance to fluff at each hop
config.epoch_seconds = 600;          // 10 minute epochs
config.stem_timeout_seconds = 30;    // Max stem phase duration
```

### Monitoring

```bash
$ intcoin-cli getdandelioninfo
{
  "enabled": true,
  "stem_relay_active": true,
  "pending_stem_txs": 3,
  "stem_relays_sent": 1247,
  "fluff_broadcasts": 142,
  "stem_enforcement_rate": 0.898,
  "privacy_level": "excellent"
}
```

**Privacy levels:**
| Enforcement Rate | Level |
|------------------|-------|
| ≥90% | Excellent |
| ≥70% | Good |
| ≥50% | Moderate |
| <50% | Low |

### Key Methods

| Method | Description |
|--------|-------------|
| `SetupDandelionIntegration()` | Wire callbacks to P2P layer |
| `StemRelayTransaction()` | Send TX to single stem peer |
| `HandleReceivedTransactionDandelion()` | Route via stem/fluff logic |
| `GetDandelionMetrics()` | Get enforcement statistics |

### Runtime Configuration

Dandelion++ settings can be changed at runtime without restart:

```cpp
// Get current config
DandelionConfig GetConfig() const;

// Update entire configuration
void SetConfig(const DandelionConfig& config);

// Individual setting changes
void SetEnabled(bool enabled);
void SetFluffProbability(double probability);  // 0.0 to 1.0
void SetStemTimeout(int seconds);
```

**RPC method:**

```bash
$ intcoin-cli setdandelionconfig '{"enabled": true, "fluff_probability": 0.15, "stem_timeout_seconds": 45}'
{
  "success": true,
  "enabled": true,
  "fluff_probability": 0.15,
  "stem_timeout_seconds": 45,
  "epoch_seconds": 600
}
```

**Behavior on disable:**
- All pending stem transactions immediately fluffed
- No new transactions enter stem phase
- Can be re-enabled at any time

**Validation:**
- Fluff probability must be 0.0-1.0
- Stem timeout must be positive
- Invalid values rejected with warning

## Transaction Reconciliation: Erlay

Erlay reduces transaction relay bandwidth by ~40% through set reconciliation using minisketch.

### Protocol Overview

Instead of flooding transaction INVs to all peers, Erlay uses efficient set reconciliation:

| Traditional Flooding | Erlay |
|---------------------|-------|
| Send INV to all peers | Batch transactions |
| High bandwidth usage | Send compact sketch |
| O(n×m) messages | O(n) reconciliation rounds |

### Message Types

| Message | Description |
|---------|-------------|
| `SENDRECON` | Negotiate reconciliation support |
| `REQRECON` | Request reconciliation with peer |
| `RECON` | Send minisketch data |
| `RECONCILDIFF` | Request missing transactions |

### Configuration

```cpp
struct ErlayConfig {
    bool enabled{true};                    // Enable Erlay
    std::chrono::seconds reconciliation_interval{2};  // Reconciliation frequency
    size_t q{32};                          // Sketch capacity parameter
};
```

### Usage

```cpp
// Check if peer supports Erlay
if (peer->supports_erlay) {
    // Use reconciliation instead of flooding
    AddToReconciliationSet(tx_hash, peer);
}

// Periodic reconciliation
for (auto& peer : erlay_peers) {
    RequestReconciliation(peer);
}
```

### RPC Methods

```bash
$ intcoin-cli geterlayinfo
{
  "enabled": true,
  "erlay_peers": 5,
  "reconciliations_sent": 1234,
  "reconciliations_received": 1189,
  "txs_saved": 45678,
  "bandwidth_saved_bytes": 2345678
}
```

### Bandwidth Savings

| Network Activity | Flooding Bandwidth | Erlay Bandwidth | Savings |
|-----------------|-------------------|-----------------|---------|
| Low (10 tx/min) | ~50 KB/min | ~30 KB/min | 40% |
| Medium (100 tx/min) | ~500 KB/min | ~200 KB/min | 60% |
| High (1000 tx/min) | ~5 MB/min | ~1.5 MB/min | 70% |

### Fallback

If reconciliation fails (e.g., too many differences), falls back to traditional flooding:

```cpp
if (sketch_decode_failed) {
    // Request full set via INV messages
    FallbackToFlooding(peer, missing_txs);
}
```

## Peer Health Monitoring

### Health Status Levels

| Status | Description | Health Score |
|--------|-------------|--------------|
| `HEALTHY` | Responding normally | 100 |
| `DEGRADED` | Slow responses | 60 |
| `UNHEALTHY` | Significant problems | 25 |
| `UNRESPONSIVE` | Not responding | 0 |

### Configuration

```cpp
HealthMonitorConfig config;
config.probe_interval = std::chrono::seconds(300);        // 5 minutes
config.response_timeout = std::chrono::seconds(30);       // 30 seconds
config.max_consecutive_failures = 3;                      // Failures before unhealthy
config.stale_block_threshold = std::chrono::seconds(3600); // 1 hour
config.auto_disconnect_unhealthy = true;                  // Auto-disconnect
config.probe_with_getheaders = true;                      // Use GETHEADERS probe

node.SetHealthMonitorConfig(config);
```

### Health Monitoring

```cpp
// Run periodic health checks
node.RunHealthChecks();

// Get unhealthy peers
auto unhealthy = node.GetUnhealthyPeers();

// Get specific peer health
auto health = node.GetPeerHealthInfo(peer_id);
```

## Reputation System

### Reputation Scoring

- **Range**: 0-100
- **Default**: 50
- **Good Threshold**: 70+
- **Bad Threshold**: 30-

### Bonuses

| Source | Bonus |
|--------|-------|
| Hardcoded seed | +20 |
| Tried (successful connection) | +10 |

### Reputation-Based Selection

```cpp
// Select address weighted by reputation
auto addr = node.SelectAddressWithReputation();

// Record reputation for address
node.RecordAddressReputation(address, 75);

// Get reputation
int rep = node.GetAddressReputation(address);
```

## Ban System

The ban system operates at the **IP address level only** (not IP:port), ensuring that peers cannot evade bans by changing ports. Bans are persisted to `{datadir}/banlist.json` and survive node restarts.

### Ban Scores

| Violation | Penalty |
|-----------|---------|
| Fork attack attempt | 100 |
| Invalid PoW | 100 |
| Invalid merkle root | 100 |
| Deep reorg attempt (>6 blocks) | 50 |
| Transaction validation failure | 50 |
| Block validation failure | 20 |
| Protocol violation | 10 |
| Wrong network port | 5 |

### Ban Threshold

Default ban threshold is 100 points. When reached, peer is banned for 24 hours.

```cpp
// Automatic ban via misbehavior score
if (misbehaviorTracker.Misbehaving(addr, 100)) {
    banman.Ban(addr, BanReason::NODE_MISBEHAVING);
}

// Manual ban via RPC
// intcoin-cli setban 192.168.1.100 add 86400
```

### Ban Persistence

Bans are automatically saved to `banlist.json` on node shutdown and loaded on startup:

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

### IP-Only Banning

Bans are stored by subnet (IP range), not by IP:port. When checking if a connection should be rejected:

```cpp
// Both inbound and outbound connections are checked against the ban list
// Only the IP address is used - port is ignored
if (banman.IsBanned(addr)) {  // addr can be CNetAddr or CService
    RejectConnection();
}
```

This prevents peers from evading bans by:
- Connecting from a different source port
- Connecting to a different destination port on our node

### Ban Decay

Ban scores decay by 5 points every 5 minutes to allow recovery from transient issues.

### Good Behavior Rewards

Peers can actively reduce their ban score through positive contributions:

| Action | Reward |
|--------|--------|
| Relay valid block | -5 points |
| Relay valid transaction | -1 point |

This complements passive decay by rewarding peers that actively contribute valid data to the network.

### Ban Management RPC

| Command | Description |
|---------|-------------|
| `setban <ip> add [bantime]` | Ban IP address |
| `setban <ip/mask> add [bantime]` | Ban subnet (e.g., 192.168.0.0/24) |
| `setban <ip> remove` | Remove ban |
| `listbanned` | List all bans |
| `clearbanned` | Remove all bans |

## Message Protocol

### Message Types

| Message | Description |
|---------|-------------|
| `VERSION` | Protocol handshake |
| `VERACK` | Version acknowledgment |
| `ADDR` | Peer address announcement |
| `GETADDR` | Request peer addresses |
| `INV` | Inventory announcement |
| `GETDATA` | Request data |
| `BLOCK` | Block data |
| `TX` | Transaction data |
| `HEADERS` | Block headers |
| `GETHEADERS` | Request headers |
| `PING` | Keep-alive |
| `PONG` | Ping response |

### ADDRv2 Support (BIP 155)

Supports extended address types:
- IPv4 (4 bytes)
- IPv6 (16 bytes)
- Tor v3 (32 bytes)
- I2P (32 bytes)
- CJDNS (16 bytes)

## Anchor Peers

### Qualification

Peers qualify as anchors after:
- 1+ hour cumulative uptime
- 95%+ connection success rate

### Benefits

- Automatically reconnected at startup
- Prioritized for block relay
- More resistant to eviction

```cpp
// Get current anchors
auto anchors = node.GetAnchorPeers();

// Connect to anchors at startup
node.ConnectToAnchors();
```

## Feeler Connections

Feeler connections test untried addresses without fully connecting:

```cpp
// Check if feeler should start
if (node.ShouldStartFeeler()) {
    node.StartFeelerConnection();
}

// Feeler stats
auto stats = node.GetFeelerStats();
// stats.attempts, stats.successes, stats.failures
```

## Network Statistics

### Enhanced Stats

```cpp
auto stats = node.GetEnhancedStats();

// Connection counts
stats.outbound_full;
stats.outbound_block_relay;
stats.inbound;
stats.anchor;
stats.feeler;

// Quality metrics
stats.avg_quality_score;
stats.high_quality_peers;  // Score >= 700
stats.low_quality_peers;   // Score < 300

// Address statistics
stats.addresses_in_backoff;
stats.addresses_tried;
stats.addresses_new;

// Diversity
stats.unique_countries;
stats.unique_asns;
```

## Configuration Constants

Located in `include/intcoin/network_types.h`:

```cpp
// Network ports
MAINNET_P2P_PORT = 2210
TESTNET_P2P_PORT = 12210
SIGNET_P2P_PORT = 22210
REGTEST_P2P_PORT = 32210

// Connection limits
MAX_OUTBOUND_CONNECTIONS = 8
MAX_INBOUND_CONNECTIONS = 125

// Timeouts
CONNECTION_TIMEOUT = 30 seconds
PING_INTERVAL = 120 seconds

// Eclipse detection
ECLIPSE_MIN_UNIQUE_TIPS = 2
ECLIPSE_STALE_TIP_THRESHOLD = 1800 seconds
ECLIPSE_PARTITION_THRESHOLD = 0.7

// Diversity
DIVERSITY_MAX_PER_ASN = 2
DIVERSITY_MAX_PER_NETGROUP = 2
DIVERSITY_MIN_COUNTRIES = 3

// Health monitoring
HEALTH_PROBE_INTERVAL = 300 seconds
HEALTH_MAX_CONSECUTIVE_FAILURES = 3

// DoS protection
MAX_RECV_BUFFER_SIZE = MAX_MESSAGE_SIZE + 256  // ~32.3MB
MAX_INV_COUNT = 1000                           // Was 50000
GETHEADERS_MIN_INTERVAL = 2000ms               // Was 500ms
INV_MIN_INTERVAL = 500ms                       // Was 100ms
INV_MAX_PER_SECOND = 5                         // Was 10

// Good behavior rewards
GOOD_BLOCK_REWARD = 5                          // Ban score reduction
GOOD_TX_REWARD = 1                             // Ban score reduction

// Fork detection
MAX_DEEP_LOCATOR_ATTEMPTS = 5                  // Was 3
FORK_RETRY_INTERVAL = 5 minutes                // Was 10 minutes

// Rate limiting (thread-safe with steady_clock)
MEMPOOL_MIN_INTERVAL = 30 seconds              // New: rate limit mempool requests
MAX_RECENT_MESSAGES = 1000                     // Hard cap on per-peer message tracking

// Memory limits
MAX_PENDING_ANNOUNCEMENTS = 10000              // TxOrphanage pending limit
MAX_DANDELION_TRANSACTIONS = 100000            // Dandelion tracking limit

// Eviction
EVICTION_HEADROOM = 3                          // Peers evicted at once under pressure

// Block download
MAX_BLOCKS_IN_TRANSIT_PER_PEER = 16
BLOCK_STALLING_TIMEOUT_BASE = 2 seconds
BLOCK_STALLING_TIMEOUT_MAX = 64 seconds

// Security bounds
MAX_RECV_BUFFER_SIZE = 4 * 1024 * 1024          // 4MB per peer
MAX_FORK_RECORDS = 100                           // Fork detection limit
MAX_ORPHANED_REQUESTS = 1000                     // Orphaned block queue
MAX_NOTFOUND_PER_PEER = 1000                     // NOTFOUND tracking per peer
VERACK_TIMEOUT = 360 seconds                     // Handshake timeout
```

## P2P Security Hardening

INTcoin implements comprehensive security hardening addressing concurrency safety, protocol validation, resource management, and error handling.

### Concurrency Fixes

#### Atomic Peer Version

The peer version field is now atomic to prevent data races:

```cpp
// Before (unsafe)
uint32_t version{0};

// After (thread-safe)
std::atomic<uint32_t> version{0};

// Access pattern
peer.version.store(version, std::memory_order_release);
uint32_t v = peer.version.load(std::memory_order_acquire);
```

#### VERACK Timeout Enforcement

Peers that don't complete handshake within 360 seconds are disconnected:

```cpp
void P2PNode::EnforceVerackTimeouts() {
    auto now = std::chrono::steady_clock::now();
    for (const auto& peer : impl_->peers) {
        if (peer->version_received && !peer->verack_received) {
            auto elapsed = now - peer->version_received_time;
            if (elapsed > Peer::VERACK_TIMEOUT) {
                DisconnectPeer(peer->id);
            }
        }
    }
}
```

### Protocol Validation

#### CompactSize Varint Parser

Full support for 1/2/4/8-byte variable-length integers with validation:

```cpp
struct CompactSizeResult {
    bool success;
    uint64_t value;
    size_t bytes_read;
    std::string error;
};

// Parse with maximum value limit
auto result = ReadCompactSize(payload, pos, 1000);  // Max 1000
if (!result.success) {
    return Result<void>::Error("Invalid: " + result.error);
}
pos += result.bytes_read;
```

**Validation rules:**
- Rejects non-canonical encodings (e.g., using 2 bytes for value < 253)
- Enforces maximum value limits
- Proper bounds checking

#### ADDR/ADDRV2 Hardening

Both handlers now use the CompactSize parser with 1000 address limit:

```cpp
// HandleAddr
auto count_result = ReadCompactSize(payload, pos, 1000);
if (!count_result.success) {
    return Result<void>::Error("Invalid ADDR count: " + count_result.error);
}
```

### Resource Management

#### Receive Buffer Limits

Peers with excessive receive buffers are disconnected:

```cpp
void P2PNode::EnforceRecvBufferLimits() {
    for (const auto& [peer_id, socket] : g_peer_sockets) {
        if (socket->recv_buffer.size() > MAX_RECV_BUFFER_SIZE) {
            DisconnectPeer(peer_id);
        }
    }
}
```

#### Collection Bounds

| Collection | Limit | Action on Overflow |
|------------|-------|-------------------|
| detected_forks | 100 | Remove oldest |
| orphaned_block_requests | 1000 | Drop excess |
| peer_notfound_items | 1000/peer | Clear all |

### NOTFOUND Tracking

Track which items peers have responded NOTFOUND to avoid re-requesting:

```cpp
// Record NOTFOUND response
p2pnode->TrackNotFound(peer_id, block_hash);

// Check before requesting
if (HasNotFound(peer_id, block_hash)) {
    // Skip this peer, try another
}

// Cleanup on disconnect
impl_->peer_notfound_items.erase(peer_id);
```

**Peer selection with NOTFOUND awareness:**

```cpp
auto canRequestFromPeer = [&](const std::shared_ptr<Peer>& peer) {
    size_t notfound_count = 0;
    for (const auto& hash : blocks_to_request) {
        if (HasNotFound(peer->id, hash)) notfound_count++;
    }
    // Skip if peer has NOTFOUND most blocks
    return notfound_count < (blocks_to_request.size() / 2 + 1);
};
```

### Handler Error Logging

Critical handlers now log errors and apply ban score penalties:

```cpp
// New macro for consistent error handling
#define HANDLE_MSG(handler_call, handler_name, peer_id) \
    LogHandlerResult(handler_call, handler_name, peer_id)

// Usage
if (!HANDLE_MSG(MessageHandler::HandleBlock(*peer, payload, blockchain, impl_.get()),
               "HandleBlock", peer->id)) {
    peer->IncreaseBanScore(20);
}
```

| Handler | Penalty on Failure |
|---------|-------------------|
| HandleVersion | Disconnect |
| HandleBlock | +20 ban score |
| HandleTx | +10 ban score |
| HandleHeaders | +20 ban score |

### Input Validation

#### SOCKS5 Field Lengths

```cpp
static Result<int> ConnectSOCKS5(const ProxyConfig& proxy,
                                  const std::string& target_host,
                                  uint16_t target_port) {
    if (target_host.size() > 255) {
        return Result<int>::Error("SOCKS5: hostname too long (max 255 bytes)");
    }
    if (proxy.username.size() > 255 || proxy.password.size() > 255) {
        return Result<int>::Error("SOCKS5: credentials too long");
    }
    // ... connection logic
}
```

#### Fee Filter Range

```cpp
constexpr uint64_t MAX_REASONABLE_FEE_RATE = 100000000000ULL;  // 1000 INT/kB

if (fee_rate > MAX_REASONABLE_FEE_RATE) {
    LogF(LogLevel::WARNING, "Unusually high feefilter: %llu", fee_rate);
    fee_rate = MAX_REASONABLE_FEE_RATE;  // Cap at maximum
}
```

### New Methods Summary

| Method | Description |
|--------|-------------|
| `EnforceVerackTimeouts()` | Disconnect timed-out handshakes |
| `GetPendingHandshakeCount()` | Count incomplete handshakes |
| `EnforceRecvBufferLimits()` | Disconnect large buffer peers |
| `TrackNotFound(peer_id, hash)` | Record NOTFOUND response |
| `HasNotFound(peer_id, hash)` | Check NOTFOUND history |
| `GetPeerNotFoundCount(peer_id)` | Get peer's NOTFOUND count |

## P2P Improvements

### Geo-Aware Peer Selection

INTcoin includes intelligent peer selection prioritizing quality and diversity:

#### Quality Metrics

| Metric | Weight | Description |
|--------|--------|-------------|
| Latency | 40% | Lower ping time = higher score |
| Uptime | 30% | Longer connection duration preferred |
| Block relay | 20% | Recent block senders get bonus |
| Geographic diversity | 10% | Unique regions preferred |

#### Peer Quality Tracking

```cpp
struct PeerQuality {
    double latency_score;      // 0.0-1.0 (lower latency = higher)
    double uptime_score;       // 0.0-1.0 (longer = higher)
    double relay_score;        // 0.0-1.0 (recent blocks = higher)
    double diversity_score;    // 0.0-1.0 (unique region = higher)
    double overall_score;      // Weighted combination
    std::chrono::seconds last_update;
};
```

#### Quality Score Calculation

```cpp
// Calculate overall quality score
void UpdatePeerQuality(Peer& peer) {
    double latency = std::max(0.0, 1.0 - (peer.ping_ms / 1000.0));
    double uptime = std::min(1.0, peer.uptime_hours / 24.0);
    double relay = peer.blocks_relayed_recently > 0 ? 1.0 : 0.0;
    double diversity = peer.unique_region ? 1.0 : 0.5;

    peer.quality.overall_score =
        0.4 * latency + 0.3 * uptime + 0.2 * relay + 0.1 * diversity;
}
```

#### Expiry and Refresh

| Parameter | Value | Description |
|-----------|-------|-------------|
| Quality expiry | 24 hours | Scores expire if not updated |
| Refresh trigger | Block/tx relay | Updates on network activity |
| Expired peer handling | Feeler priority | Expired peers tested first |

### VERACK Handshake Tracking

Strict timeout for VERSION→VERACK handshake prevents stuck connections:

#### Problem

- Connections could remain in "handshaking" state indefinitely
- These ghost connections consumed connection slots
- NAT'd nodes especially affected by half-open connections

#### Solution

| Parameter | Value | Description |
|-----------|-------|-------------|
| Handshake timeout | 360 seconds | Maximum time to receive VERACK |
| Check interval | 60 seconds | How often stuck handshakes are checked |
| Action on timeout | Disconnect | Peer disconnected with "handshake timeout" |

```cpp
// Check every 60 seconds for stuck handshakes
void CheckHandshakeTimeouts() {
    auto now = std::chrono::steady_clock::now();
    for (auto& peer : peers) {
        if (peer->awaiting_verack &&
            now - peer->handshake_start > std::chrono::seconds(360)) {
            DisconnectPeer(peer, "handshake timeout");
        }
    }
}
```

### Robust Peer Discovery

Phased discovery approach with retry logic for reliable bootstrapping:

#### Discovery Phases

| Phase | Source | Delay | Max Retries | Description |
|-------|--------|-------|-------------|-------------|
| 1 | peers.dat | Immediate | - | Cached peers from previous sessions |
| 2 | Hardcoded seeds | 5 seconds | 3 | Direct IP addresses |
| 3 | DNS seeds | 11 seconds | 3 | DNS-based discovery |

#### Connection Validation

- Connections only count as successful after VERACK received
- Failed handshakes don't consume connection slots
- Per-seed retry tracking prevents repeated failures to same endpoint

```cpp
// Track connection attempts per seed
struct SeedAttempt {
    std::string seed;
    uint32_t attempts{0};
    std::chrono::steady_clock::time_point last_attempt;
    static constexpr uint32_t MAX_ATTEMPTS = 3;
};
```

#### Discovery State Machine

```
┌─────────────────┐
│  Load peers.dat │
└────────┬────────┘
         │ Wait 5s if < min_connections
         ▼
┌─────────────────┐
│ Try hardcoded   │◄──── Retry up to 3x
│ seeds           │
└────────┬────────┘
         │ Wait 11s if < min_connections
         ▼
┌─────────────────┐
│ Query DNS seeds │◄──── Retry up to 3x
└────────┬────────┘
         │
         ▼
┌─────────────────┐
│ Normal peer     │
│ exchange        │
└─────────────────┘
```

### Connect-Only Mode

Standalone miners can disable peer discovery and inbound connections:

#### Purpose

Miners connecting to a trusted full node don't need:
- Automatic peer discovery overhead
- Inbound connections from random peers
- Address relay participation

#### Activation

```cpp
// Enable connect-only mode
node.SetConnectOnly(true);

// Check status
bool enabled = node.IsConnectOnly();
ConnectOnlyStatus status = node.GetConnectOnlyStatus();
```

#### Effects

| Feature | When Enabled | When Disabled |
|---------|--------------|---------------|
| Peer discovery | Skipped | Normal |
| Inbound connections | Rejected (socket closed) | Accepted |
| Manual connections | Allowed | Allowed |
| Block/tx relay | Normal | Normal |

#### RPC Methods

```bash
# Enable connect-only mode
./intcoin-cli setconnectonly true

# Check status
./intcoin-cli getconnectonlystatus
# Returns: {"enabled": true, "discovery_disabled": true,
#           "inbound_disabled": true, "manual_connections": 1}
```

### Dynamic IP Change Monitoring

ISPs can rotate dynamic IPs at any time, breaking P2P connections and potentially causing chain forks for miners. INTcoin implements comprehensive IP change detection and recovery.

#### Problem Scenario

```
Before IP change:
  Miner (IP: 1.2.3.4) ←→ Full Node (51.155.97.192)
  Mining normally, blocks propagate

ISP rotates IP:
  Miner (IP: 5.6.7.8) ←✗→ Full Node
  TCP connections broken, miner isolated
  Continues mining on stale tip → CHAIN FORK
```

#### Solution: Multi-Layer Detection

INTcoin uses multiple methods to detect IP changes, with **STUN as primary** and peer consensus as fallback:

| Method | Priority | How It Works | Latency |
|--------|----------|--------------|---------|
| **STUN Protocol** | PRIMARY | Direct UDP query to STUN servers | ~5 seconds |
| **Peer Consensus** | FALLBACK | Monitor IP reports in VERSION messages | ~60 seconds |
| **Connection Verification** | IMMEDIATE | poll() for POLLHUP/POLLERR on sockets | Instant |

**Initial Discovery (at startup):**
```
P2PNode::Start():
  1. Try STUN discovery immediately
  2. If STUN succeeds → external IP known before any peer connections
  3. If STUN fails → fall back to peer consensus (3 peers agreeing)
```

**Ongoing Monitoring (periodic):**
```
Every check interval:
  1. Try STUN discovery
  2. If STUN succeeds → done (skip peer consensus)
  3. If STUN fails → fall back to peer consensus
```

#### STUN Discovery (Primary)

STUN (Session Traversal Utilities for NAT) provides direct external IP discovery:

```cpp
// Discover external IP via STUN
auto result = node.STUNDiscover("stun.l.google.com:19302", 5000);
if (result) {
    auto [ip, port] = *result;
    // ip = "203.0.113.50", port = 12345
}

// Run periodic STUN discovery (configured servers)
bool ip_changed = node.RunSTUNDiscovery();
```

**Default STUN Servers:**
- `stun.l.google.com:19302`
- `stun1.l.google.com:19302`
- `stun.ekiga.net:3478`
- `stun.ideasip.com:3478`

#### Peer Consensus Detection

When connected peers report our external IP in VERSION messages:

```
Initial: 3+ peers report 1.2.3.4 → confirmed as external IP

After IP change:
  Peer A reports 5.6.7.8  (new IP)
  Peer B reports 5.6.7.8  (new IP)
  threshold (2) reached → IP CHANGE DETECTED
```

#### IP Change Recovery Actions

When an IP change is detected:

1. **Reset IP confirmation** - Clear consensus to learn new IP
2. **Update local address** - Set new IP for self-announcement
3. **Fire callbacks** - Notify registered handlers
4. **Auto-reconnect** - Disconnect and reconnect peers (optional)
5. **Re-announce** - Broadcast new address to network (optional)

#### Configuration

```cpp
IPChangeMonitorConfig config;
config.enabled = true;                              // Enable monitoring
config.peer_check_interval = std::chrono::seconds(60);   // Check every 60s
config.stun_check_interval = std::chrono::seconds(300);  // STUN every 5 min
config.stun.enabled = true;                         // Enable STUN
config.auto_reconnect = true;                       // Reconnect on change
config.auto_reannounce = true;                      // Re-announce address
config.ip_change_threshold = 2;                     // Peers reporting different IP

node.SetIPChangeMonitorConfig(config);
```

#### Callback Registration

Register custom handlers for IP change events:

```cpp
auto callback_id = node.RegisterIPChangeCallback(
    [](const std::string& old_ip, const std::string& new_ip, uint16_t port) {
        // Send alert, update firewall rules, etc.
        printf("IP changed: %s -> %s:%u\n", old_ip.c_str(), new_ip.c_str(), port);
    });

// Later, remove callback
node.RemoveIPChangeCallback(callback_id);
```

#### RPC Methods

```bash
# Get current external IP info
./intcoin-cli getexternalip
# Returns: {"ip": "203.0.113.50", "port": 2210, "confirmed": true,
#           "discovery_method": "stun", "peer_reports": 5}

# Force IP change check (peer consensus)
./intcoin-cli checkipchange
# Returns: {"ip_changed": false, "current_ip": "203.0.113.50"}

# Force IP change check via STUN
./intcoin-cli checkipchange true
# Returns: {"method": "stun", "ip_changed": true, "current_ip": "5.6.7.8"}

# Configure IP monitoring
./intcoin-cli setipmonitor '{"enabled": true, "stun_enabled": true, "stun_check_interval": 180}'

# Get IP change statistics
./intcoin-cli getipchangestats
# Returns: {"ip_changes_detected": 2, "stun_checks_performed": 48,
#           "current_ip": "5.6.7.8", "last_ip": "1.2.3.4"}
```

#### Miner Configuration Example

For miners behind NAT with dynamic IP:

```ini
# intcoin.conf
# Connect to trusted node
connect=51.155.97.192:2210

# Enable IP monitoring with aggressive checks
# (auto-configured, can override via RPC)
```

Then via RPC after startup:
```bash
# Enable STUN with frequent checks
./intcoin-cli setipmonitor '{"stun_enabled": true, "stun_check_interval": 60}'

# Monitor for IP changes
watch -n 30 './intcoin-cli getexternalip'
```

#### Why STUN Primary, Peer Consensus Fallback?

| Method | Role | Pros | Cons |
|--------|------|------|------|
| **STUN** | PRIMARY | Fast (5s), proactive, works without peers | Requires UDP, external servers |
| **Peer Consensus** | FALLBACK | No external dependency, passive collection | Slower (~60s), needs connected peers |

**Priority Order:**
1. **STUN is tried first** - fast, proactive detection
2. **If STUN fails** - fall back to peer consensus
3. **Peer data still collected** - VERSION messages always update peer reports

This ensures:
- Fast detection when STUN works (most common case)
- Reliable fallback when STUN is blocked (corporate firewalls, etc.)
- No single point of failure for IP change detection

---

### Smart Recovery System

Intelligent corruption detection with automatic recovery decisions:

#### Corruption Types

| Type | Recovery Action | Description |
|------|-----------------|-------------|
| `DATABASE_OPEN_FAILED` | REINDEX | DB files exist but corrupted |
| `INDEX_CORRUPTED` | REINDEX | Block index data invalid |
| `UTXO_CORRUPTED` | REINDEX | UTXO set inconsistent |
| `BLOCK_FILE_CORRUPTED` | RESYNC | Block files unreadable |
| `BLOCK_FILE_MISSING` | RESYNC | Block files deleted |
| `CHAIN_STATE_CORRUPTED` | REINDEX | Chain state invalid |
| `CHECKSUM_MISMATCH` | REINDEX | Data checksum failure |
| `GENESIS_MISMATCH` | RESYNC | Wrong network genesis |

#### Recovery Decision Logic

```
REINDEX: Block files exist and are readable
         → Rebuild indexes from existing block data
         → Faster than full re-download

RESYNC:  Block files missing or unreadable
         → Full re-download from network required
         → Complete blockchain synchronization
```

#### Auto-Restart

When corruption is detected with auto-restart enabled:

1. Write recovery marker file with corruption type
2. Execute restart with appropriate flag (`-reindex` or `-resync`)
3. On successful init, clear recovery marker

**Platform Support:**
| Platform | Method | Notes |
|----------|--------|-------|
| Linux/macOS | `execv()` | In-place process replacement |
| Windows | `CreateProcess()` | New process spawned |

---

## P2P Improvements

### Thread-Safe Rate Limiting

The rate limiting system is designed for thread safety and clock manipulation resistance:

**Changes:**
| Component | Before | After |
|-----------|--------|-------|
| Clock | `system_clock` | `steady_clock` (immune to NTP jumps) |
| Time storage | `time_point` (non-atomic) | `atomic<int64_t>` nanoseconds |
| Thread safety | Data races possible | Fully atomic operations |

**INV Rate Limiting Fix:**

The previous `IsInvRateLimited()` had a time window boundary exploit where the first message after each second boundary was always allowed. The new implementation uses a proper sliding window:

```cpp
// Atomic sliding window - no boundary exploit
bool IsInvRateLimited() {
    int64_t now_ns = SteadyNowNs();
    int64_t window_start = inv_window_start_ns.load();

    if (now_ns - window_start >= INV_WINDOW_NS) {
        // Start new window, reset counter
        inv_message_count.store(1);
        inv_window_start_ns.store(now_ns);
        return false;
    }

    // Within window: enforce burst limit
    uint32_t count = inv_message_count.fetch_add(1) + 1;
    return count > INV_MAX_PER_SECOND;
}
```

### MEMPOOL Request Rate Limiting

New rate limit prevents DoS via repeated MEMPOOL requests that force full mempool serialization:

| Parameter | Value |
|-----------|-------|
| Minimum interval | 30 seconds |
| Behavior | Silently ignore rate-limited requests |

```cpp
// Rate limit MEMPOOL requests
if (peer->IsMempoolRateLimited()) {
    continue;  // Silently ignore
}
```

### Memory Bound Improvements

Several unbounded data structures now have hard caps:

**TxOrphanage Pending Announcements:**
| Parameter | Value | Enforcement |
|-----------|-------|-------------|
| Global limit | 10,000 txids | Checked BEFORE insertion |
| Per-txid limit | 10 announcers | Enforced at addition |

The previous implementation checked the global limit AFTER insertion, allowing temporary overshoot.

**Dandelion Transaction Tracking:**
| Parameter | Value |
|-----------|-------|
| Hard cap | 100,000 transactions |
| Eviction | LRU by `first_seen` timestamp |

Time-based cleanup alone was insufficient; attackers could flood with short-lived transactions faster than cleanup runs.

**Recent Messages Vector:**
| Parameter | Value |
|-----------|-------|
| Hard cap | 1,000 entries per peer |
| Overflow behavior | Remove oldest 10% |

### Improved Peer Eviction Under Pressure

When at `MAX_INBOUND` capacity, the node now evicts multiple peers to create headroom:

| Parameter | Value | Reason |
|-----------|-------|--------|
| Eviction headroom | 3 peers | Prevents thrashing under sustained attack |

```cpp
// Evict up to 3 peers to create headroom
static constexpr size_t EVICTION_HEADROOM = 3;
for (size_t i = 0; i < EVICTION_HEADROOM; ++i) {
    auto evicted = EvictLowestQualityPeer();
    if (!evicted.has_value()) break;
}
```

The previous single-peer eviction caused thrashing under heavy inbound connection attacks.

### FD_SETSIZE Overflow Protection

Added guards against `select()` undefined behavior when socket file descriptors exceed `FD_SETSIZE` (typically 1024):

| Location | Protection |
|----------|------------|
| Test-Before-Evict | Skip test if test socket fd >= FD_SETSIZE |
| AcceptConnections | Return early if listen socket fd >= FD_SETSIZE |

```cpp
// Guard against FD_SETSIZE overflow
if (test_socket >= FD_SETSIZE) {
    CloseSocket(test_socket);
    return false;  // Skip this eviction test
}
```

On systems with many connections, socket file descriptors can exceed `FD_SETSIZE`. Passing these to `FD_SET()` causes undefined behavior (heap corruption). The fix validates socket fds before any `select()` call.

### User Agent Parsing Bounds Check

Fixed potential integer underflow in user agent string parsing:

```cpp
// Bounds check before subtraction
if (slash_pos != std::string::npos && slash_pos > 0 && slash_pos + 1 < user_agent.size()) {
    std::string name_part = user_agent.substr(1, slash_pos - 1);
    std::string version_part = user_agent.substr(slash_pos + 1);
    // ...
}
```

The previous code could underflow when `slash_pos == 0`, causing incorrect string operations.

### Lock Ordering Documentation

Comprehensive lock ordering hierarchy to prevent deadlocks:

```
Level 1 (outermost): peers_mutex, g_peer_sockets_mutex
Level 2: forks_mutex, pending_forks_mutex, orphans_mutex, blocks_in_flight_global_mutex
Level 3: orphaned_requests_mutex, discouraged_mutex, scheduled_disconnects_mutex
Level 4 (innermost): Per-peer mutexes, discovery_config_mutex
```

**Rules:**
1. Always acquire higher-level locks before lower-level locks
2. Never hold a Level 3+ lock while acquiring Level 1 or 2
3. Minimize lock duration: copy data under lock, process outside

### Stream Desynchronization Recovery

Tracks consecutive checksum errors to detect permanently desynchronized streams:

| Parameter | Value |
|-----------|-------|
| Max consecutive errors | 5 |
| Ban score on desync | 20 |
| Reset on valid message | Counter cleared |

```cpp
// Track consecutive checksum failures
uint32_t error_count = consecutive_checksum_errors.fetch_add(1) + 1;
if (error_count > MAX_CONSECUTIVE_CHECKSUM_ERRORS) {
    // Stream permanently desynchronized - disconnect
    IncreaseBanScore(20);
    return Error("Stream desync: too many consecutive checksum errors");
}

// On successful message
consecutive_checksum_errors.store(0);  // Reset counter
```

This distinguishes transient network glitches (occasional checksum failures) from permanent desynchronization (5+ consecutive failures).

### Atomic Inbound Connection Slot Reservation

Fixed race condition where multiple threads calling `AcceptConnections()` simultaneously could exceed `MAX_INBOUND`:

**Previous (racy):**
```cpp
if (inbound_count.load() >= MAX_INBOUND) return;
// ... accept connection ...
inbound_count++;  // Race: multiple threads could increment
```

**Atomic reservation:**
```cpp
// Atomically reserve a slot using compare_exchange
size_t current = inbound_count.load();
while (true) {
    if (current >= MAX_INBOUND) {
        // Try eviction, then retry
    }
    if (inbound_count.compare_exchange_weak(current, current + 1)) {
        break;  // Slot reserved atomically
    }
}
// ... accept connection ...
// If rejected later (banned, per-IP limit), release slot:
inbound_count.fetch_sub(1);
```

The fix uses `compare_exchange_weak` to atomically increment the counter only if below the limit, preventing concurrent threads from exceeding the maximum.

## P2P Improvements

### DoS Protection Hardening

INTcoin includes significant DoS protection improvements:

**Receive Buffer Sizing:**
| Parameter | Old Value | New Value | Reason |
|-----------|-----------|-----------|--------|
| MAX_RECV_BUFFER_SIZE | 35MB | 32.3MB | Aligned to MAX_MESSAGE_SIZE + 256 bytes |

The receive buffer is now precisely sized to `MAX_MESSAGE_SIZE + 256` bytes for message headers, preventing over-allocation while still accommodating the largest valid messages (32MB blocks with Dilithium5 signatures).

**INV Message Limits:**
| Parameter | Old Value | New Value | Effect |
|-----------|-----------|-----------|--------|
| MAX_INV_COUNT | 50,000 | 1,000 | Reduces max INV size from 1.8MB to 36KB |

This dramatically reduces the memory impact of INV flooding attacks while still allowing efficient inventory announcements.

**Rate Limiting Tightening:**
| Message | Old Interval | New Interval | Effective Rate |
|---------|--------------|--------------|----------------|
| GETHEADERS | 500ms | 2000ms | 0.5/sec (was 2/sec) |
| INV | 100ms | 500ms | 2/sec (was 10/sec) |
| INV_MAX_PER_SECOND | 10 | 5 | Max 5 INV bursts/sec |

**Reconnection Queue Ban Check:**

The reconnection queue (for NAT'd peers) now verifies ban status before reconnecting:

```cpp
// Check if peer was banned while in queue
if (impl_->ban_manager.IsBanned(entry.address.ip)) {
    // Skip reconnection - peer is banned
    continue;
}
```

This prevents a vulnerability where banned peers could bypass bans through the automatic reconnection queue.

**Exponential Backoff:**

Reconnection attempts now use exponential backoff to prevent rapid retry floods:

| Retry | Delay | Cumulative |
|-------|-------|------------|
| 1st | 5 seconds | 5s |
| 2nd | 15 seconds | 20s |
| 3rd | 45 seconds | 65s |
| 4th+ | Give up | N/A |

```cpp
std::chrono::seconds GetBackoffDelay() const {
    switch (retry_count) {
        case 0: return std::chrono::seconds(5);
        case 1: return std::chrono::seconds(15);
        case 2: return std::chrono::seconds(45);
        default: return std::chrono::seconds(60);
    }
}
```

**Storm Detection:**

Rapid disconnect/reconnect cycles are detected and suppressed:

| Parameter | Value |
|-----------|-------|
| Storm threshold | 5 rapid disconnects |
| Detection window | 2 minutes |
| Storm backoff | 5 minutes |

When storm detected:
1. All reconnection attempts for that address are paused
2. 5-minute extended backoff applied
3. Statistics logged for monitoring

```bash
$ intcoin-cli getreconnectionstats
{
  "total_queued": 127,
  "successful": 89,
  "failed": 12,
  "expired": 26,
  "current_queue_size": 3,
  "storms_detected": 2,
  "storm_backoffs": 8
}
```

### Ban Score Recovery (Reputation)

Peers can now recover from minor ban score accumulation through good behavior:

| Action | Reward | Effect |
|--------|--------|--------|
| Relay valid block | 5 points | Decreases ban score |
| Relay valid transaction | 1 point | Decreases ban score |

```cpp
// After validating a relayed block
if (peer.ban_score > 0) {
    peer.DecreaseBanScore(GOOD_BLOCK_REWARD);  // -5 points
}

// After validating a relayed transaction
if (peer.ban_score > 0) {
    peer.DecreaseBanScore(GOOD_TX_REWARD);  // -1 point
}
```

This allows peers that had transient issues (network glitches, brief protocol mismatches) to gradually recover their reputation through continued good participation.

### Fork Detection Tuning

Fork detection parameters have been adjusted to reduce false positives:

| Parameter | Old Value | New Value | Reason |
|-----------|-----------|-----------|--------|
| MAX_DEEP_LOCATOR_ATTEMPTS | 3 | 5 | More tolerance for network delays |
| FORK_RETRY_INTERVAL | 10 minutes | 5 minutes | Faster recovery after peer upgrades |

The increased attempt threshold prevents marking peers as forked during temporary network congestion, while the reduced retry interval allows faster recovery when forked peers upgrade their software.

## P2P Improvements

### TxRequestTracker State Machine

Comprehensive transaction request tracking implementing a state machine for deterministic peer selection:

| State | Description |
|-------|-------------|
| `CANDIDATE_DELAYED` | Waiting for initial delay before eligible |
| `CANDIDATE_READY` | Delay expired, ready to be requested |
| `CANDIDATE_BEST` | Selected as best peer for this tx |
| `REQUESTED` | Request sent, waiting for response |
| `COMPLETED` | Response received or timed out (terminal) |

```cpp
// Record announcement from peer
tracker.ReceivedInv(peer_id, gtxid, is_preferred, reqtime);

// Get transactions ready to request
auto requestable = tracker.GetRequestable(peer_id, now, &expired);

// Mark as requested
tracker.RequestedTx(peer_id, txhash, expiry);

// Mark response received
tracker.ReceivedResponse(peer_id, txhash);
```

**Key Constants:**
| Parameter | Value | Description |
|-----------|-------|-------------|
| TXID_RELAY_DELAY | 2 seconds | Delay for txid when wtxid peers available |
| NONPREF_PEER_TX_DELAY | 2 seconds | Extra delay for inbound peers |
| OVERLOADED_PEER_TX_DELAY | 2 seconds | Extra delay for overloaded peers |
| GETDATA_TX_INTERVAL | 60 seconds | Retry interval after first request |
| MAX_IN_FLIGHT_PER_PEER | 100 | Overload threshold |
| DEFAULT_EXPIRY | 60 seconds | Request timeout |

### GenTxid Unified Transaction Identifiers

Wrapper class distinguishing between TXID and WTXID for transaction relay:

```cpp
// Create transaction identifiers
auto gtxid = GenTxid::Txid(tx_hash);   // Standard TXID
auto gwtxid = GenTxid::Wtxid(wtx_hash); // Witness TXID

// Query identifier type
if (gtxid.IsWtxid()) {
    // Handle witness transaction ID
}

// Get underlying hash
const uint256& hash = gtxid.GetHash();
```

Both identifier types use SHA3-256 hashing for post-quantum security.

### TransportProtocolType

Tracks transport layer version at connection level:

| Type | Description |
|------|-------------|
| `DETECTING` | Protocol version not yet determined |
| `V2` | Encrypted (Kyber1024 + ChaCha20-Poly1305) |

Note: INTcoin only supports V2 (post-quantum encrypted) transport. V1 (unencrypted) is not supported.

```cpp
// Get transport type string for logging
const char* type_str = TransportTypeAsString(peer.transport_type);
// Returns: "detecting" or "v2"
```

### Per-Peer Orphan Weight Limits

DoS protection through per-peer resource tracking:

```cpp
// Check peer weight usage
size_t weight = orphanage.UsageByPeer(peer_id);

// Check if peer at limit
if (orphanage.IsPeerAtWeightLimit(peer_id)) {
    // Reject additional orphans from this peer
}

// Get latency score (higher = more suspicious)
int64_t latency = orphanage.LatencyScoreFromPeer(peer_id);
```

**Configuration:**
| Parameter | Value | Description |
|-----------|-------|-------------|
| max_weight_per_peer | 404KB | Maximum orphan weight per peer |
| max_global_latency_score | 3000 | Global latency threshold |
| max_peer_latency_score | 500 | Per-peer latency threshold |

### Recently Confirmed Transaction Filter

Rolling bloom filter prevents re-downloading confirmed transactions:

```cpp
// Check if recently confirmed
if (tx_download.WasRecentlyConfirmed(txid)) {
    return;  // Skip - already confirmed
}

// Add when block connected
tx_download.AddBlockTxsToRecentlyConfirmed(block_txids);
```

**Parameters:**
| Parameter | Value |
|-----------|-------|
| RECENT_CONFIRMED_FILTER_SIZE | 10,000 entries |
| MAX_CONFIRMED_PER_BLOCK | 2,000 per block |

### Connection Type Awareness in Eviction

Eviction manager considers connection type for protection:

| Connection Type | Eviction Behavior |
|-----------------|-------------------|
| INBOUND | Eligible for eviction |
| OUTBOUND_FULL | Not eligible |
| OUTBOUND_BLOCK_RELAY | Not eligible |
| FEELER | Not eligible |
| ANCHOR | Protected (ANCHOR_CONNECTION flag) |
| MANUAL | Protected (MANUAL_CONNECTION flag) |
| ADDR_FETCH | Higher eviction priority (+50 score) |
| PRIVATE_BROADCAST | Not eligible |

```cpp
// Check eviction eligibility
if (candidate.IsEvictionEligible()) {
    // Only true for INBOUND connections
}
```

### Automatic Fork Recovery

Enables automatic chain synchronization when peers on forked chains upgrade their software:

**Problem**: When peers run incompatible versions, they may fork to a different chain. When they send GETHEADERS, we don't recognize their locator hashes and send 0 headers back. This prevents them from syncing even after upgrading.

**Solution**: Check if the last hash in their locator is genesis. If it matches our genesis, they're on the same network but forked - send headers from height 1 to help them sync.

```cpp
// In HandleGetHeaders - fork recovery logic
if (!found_start && !locator_hashes.empty()) {
    const uint256& last_hash = locator_hashes.back();
    auto genesis = blockchain->GetBlockHeaderByHeight(0);
    if (genesis.IsOk() && genesis.value->GetHash() == last_hash) {
        // Same genesis - send headers from height 1
        found_start = true;
        start_height = 1;
    }
}
```

**Peer Fork Tracking**:

| Field | Type | Description |
|-------|------|-------------|
| `on_fork_` | `atomic<bool>` | Peer is on a different chain |
| `fork_detected_time_` | `steady_clock::time_point` | When fork was detected |
| `MAX_DEEP_LOCATOR_ATTEMPTS` | 5 | Attempts before marking as forked |
| `FORK_RETRY_INTERVAL` | 5 minutes | Time before retrying forked peer |

**Automatic Behaviors**:
1. When deep locator attempts exhausted (5 attempts), mark peer as `on_fork_`
2. Immediately request headers from other non-forked peers
3. After 5 minutes, reset `on_fork_` and retry sync
4. Clear `on_fork_` when valid headers received (peer recovered)

**Logging**:
```
HandleHeaders: peer 5 exceeded deep locator attempts (3), marking as on fork
Peer 5 marked as on fork, trying to sync from other peers
Sent GETHEADERS to peer 7 (fallback from forked peer)
HandleHeaders: peer 5 recovered from fork (received 2000 valid headers)
```

---

## P2P Improvements

### Block Download Limits

Each peer is limited to 16 blocks in transit simultaneously:

```cpp
// Check before requesting blocks
if (peer.GetBlocksInFlightCount() >= MAX_BLOCKS_IN_TRANSIT_PER_PEER) {
    // Defer request until slots available
    return;
}
```

Benefits:
- Prevents memory exhaustion from slow peers
- Encourages parallel download from multiple peers
- Reduces impact of stalled connections

### Block Stalling Detection

Peers that don't deliver blocks within timeout are disconnected:

| Parameter | Value |
|-----------|-------|
| Default Timeout | 2 seconds |
| Maximum Timeout | 64 seconds |
| Backoff | Exponential (doubles on each stall) |

```cpp
// Periodic stall check (every 5 seconds)
uint256 stalled = peer.GetStalledBlock(current_timeout);
if (stalled != uint256{}) {
    DisconnectPeer(peer.id);
    current_timeout *= 2;  // Exponential backoff
}
```

Benefits:
- Faster recovery from stuck downloads
- Automatic reconnection to better peers
- Network conditions adaptation via exponential backoff

### SENDHEADERS Preference

Peers can request headers announcements instead of INV for new blocks:

```cpp
// During handshake (after VERACK)
SendMessage("sendheaders", {});

// When peer sends SENDHEADERS
peer.prefers_headers = true;

// Block announcement
if (peer.prefers_headers) {
    SendMessage("headers", block_header);  // Direct headers
} else {
    SendMessage("inv", block_hash);  // Traditional INV
}
```

Benefits:
- Faster block propagation (no INV/GETHEADERS round-trip)
- Reduced latency for new block announcements
- Compatible with headers-first sync

### Anchor Peer Persistence (Enhanced)

Block-relay-only peers are tracked as anchor candidates:

| Parameter | Value |
|-----------|-------|
| Check Interval | 30 minutes |
| Minimum Uptime | 30 minutes |
| Save Frequency | On candidate update |

```cpp
// Only block-relay-only peers qualify
if (peer.connection_type == OUTBOUND_BLOCK_RELAY) {
    if (uptime >= 30 minutes) {
        anchor_manager.AddCandidate(peer.address, uptime);
        anchor_manager.Save("anchors.dat");
    }
}
```

Benefits:
- Survives unclean shutdowns
- Maintains topology stability
- Prioritizes privacy-preserving connections

### Discourage vs Ban

Two-tier penalty system for misbehaving peers:

| Penalty | Threshold | Duration | Effect |
|---------|-----------|----------|--------|
| Discourage | 50% of ban | 1 hour | Blocks inbound only |
| Ban | 100 points | 24 hours | Blocks all connections |

```cpp
// In CheckAndEnforceBan()
if (ban_score >= ban_threshold) {
    BanPeer(peer);  // Full ban
} else if (ban_score >= ban_threshold / 2) {
    DiscouragePeer(peer);  // Soft penalty
}
```

**Discouraged peers:**
- Cannot connect inbound
- Can still connect outbound (we may need their blocks)
- Automatically expires after 1 hour

**Banned peers:**
- All connections blocked
- Persisted to banlist.json
- Default 24-hour duration

```cpp
// Check discouragement for inbound
if (IsDiscouraged(addr)) {
    CloseSocket(client_sock);
    return;  // Reject inbound
}

// Outbound connections still allowed to discouraged peers
```

Benefits:
- Proportional response to misbehavior
- Preserves block sources for minor offenses
- Automatic recovery for transient issues

### Orphan Transaction Expiration

Orphan transactions are automatically expired every 60 seconds:

| Parameter | Value |
|-----------|-------|
| Check Interval | 60 seconds |
| Expiry Time | 20 minutes |
| Max Orphans | 100 total |
| Max Per Peer | 10 orphans |

```cpp
// In main daemon loop (every 60 seconds)
size_t expired = orphanage.ExpireOldOrphans();
if (expired > 0) {
    LogF(LogLevel::DEBUG, "Expired %zu orphan transactions", expired);
}
```

Benefits:
- Prevents memory growth from unresolvable orphans
- Automatic cleanup of stale transactions
- Per-peer limits prevent DoS

### Ping Timeout Handling

Ping requests that go unanswered are now tracked and handled:

| Parameter | Value |
|-----------|-------|
| Ping Timeout | 30 seconds |
| Unsolicited Pong Limit | 3 before penalty |
| Penalty per Unsolicited | 10 ban score |

```cpp
// Send ping with nonce
peer.last_ping_nonce = GenerateNonce();
peer.last_ping_sent = now;
peer.ping_pending = true;
SendMessage("ping", peer.last_ping_nonce);

// On pong received
if (nonce == peer.last_ping_nonce) {
    peer.ping_pending = false;
    peer.ping_latency = now - peer.last_ping_sent;
} else {
    peer.unsolicited_pongs++;
    if (peer.unsolicited_pongs > 3) {
        AddBanScore(peer, 10);  // Penalty for spoofed pongs
    }
}

// Timeout check
if (peer.HasPingTimedOut()) {
    quality_metrics.ping_failures++;
    DisconnectPeer(peer);
}
```

Benefits:
- Detects unresponsive peers faster
- Prevents pong spoofing attacks
- Quality metrics track ping reliability

### Service Flag Validation

Outbound peers must advertise network services:

| Service | Flag | Description |
|---------|------|-------------|
| NODE_NETWORK | 0x01 | Full blockchain history |
| NODE_NETWORK_LIMITED | 0x0400 | Last 288 blocks (pruned) |

```cpp
// In HandleVersion for outbound connections
constexpr uint64_t NODE_NETWORK = 0x01;
constexpr uint64_t NODE_NETWORK_LIMITED = 0x0400;

if (!peer.inbound) {
    if (!(peer.services & (NODE_NETWORK | NODE_NETWORK_LIMITED))) {
        return Error("Peer has no network services");
    }
}
```

Benefits:
- Prevents connections to non-serving nodes
- Ensures block/transaction availability
- Allows pruned nodes with limited history

### Peers.dat Atomic Writes

Peer database is saved atomically with checksum verification:

| Parameter | Value |
|-----------|-------|
| File Format | Version 2 (with checksum) |
| Checksum | SHA3-256 (32 bytes) |
| Write Method | Temp file + rename |

```cpp
// Writing peers.dat
std::string temp_file = peers_file + ".tmp";
std::ofstream file(temp_file, std::ios::binary);

// Write version header
uint32_t version = 2;
file.write(&version, 4);

// Write addresses
file.write(addr_data, addr_size);

// Append SHA3-256 checksum
auto checksum = SHA3::Hash(all_data);
file.write(checksum.data(), 32);

file.close();

// Atomic rename (replaces existing file)
std::rename(temp_file.c_str(), peers_file.c_str());
```

```cpp
// Reading peers.dat
uint32_t version;
file.read(&version, 4);

if (version == 2) {
    // Verify checksum
    auto computed = SHA3::Hash(data_portion);
    if (computed != stored_checksum) {
        return Error("Checksum mismatch");
    }
}
// Version 1 files loaded without checksum (upgraded on next save)
```

Benefits:
- Survives power failure during write
- Detects corruption on load
- Backward compatible with v1 format

### Connection Cleanup

Socket disconnection now properly cleans up all associated state:

```cpp
void Peer::Disconnect() {
    // Close socket
    platform::CloseSocket(socket);
    socket = INVALID_SOCKET_VALUE;

    // Clear send/receive buffers
    send_buffer.clear();
    send_buffer.shrink_to_fit();  // Release memory
    recv_buffer.clear();
    recv_buffer.shrink_to_fit();

    // Reset flow control
    pause_send = false;
    buffer_timing_active = false;

    // Reset ping state
    ResetPingState();
}
```

Benefits:
- Prevents memory leaks from abandoned buffers
- Cleans up pending ping state
- Releases resources immediately

### GETDATA Transaction Lookup

Transaction lookups in GETDATA responses now use O(1) hash-based lookup:

```cpp
// Before (O(n) - iterates entire mempool for each TX)
auto mempool_txs = mempool.GetAllTransactionsRaw();
for (const auto& tx : mempool_txs) {
    if (tx.GetHash() == inv.hash) { ... }
}

// After (O(1) - direct hash lookup)
auto mempool_result = mempool.GetTransaction(inv.hash);
if (mempool_result.IsOk()) {
    auto tx = mempool_result.value.value();
    // Send transaction
}
```

Benefits:
- Prevents CPU exhaustion from large mempools
- Scales with mempool size
- Reduces attack surface for GETDATA flooding

### Request Rate Limiting

GETDATA and GETHEADERS requests are now rate-limited per peer:

| Message | Minimum Interval | Purpose |
|---------|------------------|---------|
| GETDATA | 100ms | Prevent block/tx request flooding |
| GETHEADERS | 2000ms | Prevent header request flooding |
| INV | 500ms | Prevent inventory flooding |

```cpp
// In Peer class
static constexpr auto GETDATA_MIN_INTERVAL = std::chrono::milliseconds(100);
static constexpr auto GETHEADERS_MIN_INTERVAL = std::chrono::milliseconds(2000);
static constexpr auto INV_MIN_INTERVAL = std::chrono::milliseconds(500);
static constexpr uint32_t INV_MAX_PER_SECOND = 5;

bool IsGetDataRateLimited() {
    auto now = std::chrono::system_clock::now();
    if (now - last_getdata_time < GETDATA_MIN_INTERVAL) {
        return true;  // Rate limited
    }
    last_getdata_time = now;
    return false;
}
```

Benefits:
- Prevents message flooding attacks
- Protects against CPU/disk exhaustion
- Silently ignores (no disconnection for rate-limited messages)

### GETHEADERS Locator Optimization

Block locator lookup now uses O(1) existence check:

```cpp
// Before (loads full block data for each check)
for (const auto& hash : locator_hashes) {
    auto block_result = blockchain->GetBlock(hash);  // Expensive
    if (block_result.IsOk()) { ... }
}

// After (O(1) existence check)
for (const auto& hash : locator_hashes) {
    if (blockchain->HasBlock(hash)) {  // Fast lookup
        // Only load block data when match found
        uint64_t confirmations = blockchain->GetBlockConfirmations(hash);
        ...
    }
}
```

Benefits:
- Faster locator matching (reduces disk I/O)
- Lower CPU usage during header sync
- Better performance under load

### ADDR Varint Decoding

ADDR message count now uses proper varint (CompactSize) decoding:

```cpp
// Read count (varint/CompactSize encoding)
uint16_t count = 0;
uint8_t first_byte = payload[pos++];
if (first_byte < 253) {
    count = first_byte;
} else if (first_byte == 253 && pos + 2 <= payload.size()) {
    count = payload[pos] | (static_cast<uint16_t>(payload[pos + 1]) << 8);
    pos += 2;
} else {
    return Error("Invalid ADDR count encoding");
}
```

Benefits:
- Consistent with other message handlers (GETDATA, INV)
- Handles edge cases for malformed messages
- Future-proofs for potential higher address counts

### GETDATA Response CompactSize Encoding

GETDATA response count now uses proper CompactSize encoding for all sizes:

```cpp
// Proper CompactSize encoding for GETDATA count
size_t count = items_to_request.size();
if (count < 253) {
    getdata_payload.push_back(static_cast<uint8_t>(count));
} else {
    getdata_payload.push_back(253);
    getdata_payload.push_back(count & 0xFF);
    getdata_payload.push_back((count >> 8) & 0xFF);
}
```

Benefits:
- Handles 253-256 item counts correctly
- Prevents malformed GETDATA messages
- Consistent with protocol specification

### Thread-Safe TX Relay Flags

TX relay flags are now atomic to prevent data races:

```cpp
// Thread-safe relay flags
std::atomic<bool> tx_relay_disabled{false};
std::atomic<bool> relay_txs{true};
```

Benefits:
- Prevents undefined behavior from concurrent access
- Safe for multi-threaded P2P operation
- Eliminates potential memory corruption

### TX In-Flight Tracking

Transactions being requested are now tracked to prevent duplicate requests:

```cpp
// In Peer class
std::unordered_set<uint256, uint256_hash> txs_in_flight;
static constexpr size_t MAX_TXS_IN_FLIGHT = 1000;

// Check before requesting
if (!peer.IsTxInFlight(inv.hash)) {
    items_to_request.push_back(inv);
    peer.AddTxInFlight(inv.hash);
}

// Remove when received
peer.RemoveTxInFlight(tx_hash);
```

Benefits:
- Prevents duplicate GETDATA requests for same TX
- Reduces bandwidth waste
- Limits memory usage (max 1000 per peer)
- Auto-cleared on disconnect

### HandleTx Mempool Lookup

HandleTx now uses O(1) hash lookup for duplicate detection:

```cpp
// Before (O(n) - iterates entire mempool)
auto mempool_txs = mempool.GetAllTransactionsRaw();
for (const auto& mempool_tx : mempool_txs) {
    if (mempool_tx.GetHash() == tx_hash) { ... }
}

// After (O(1) - direct hash lookup)
if (mempool.HasTransaction(tx_hash)) {
    return Result<void>::Ok();
}
```

Benefits:
- Prevents CPU exhaustion from large mempools
- Consistent with other mempool lookups
- Better performance under load

## Files

| File | Description |
|------|-------------|
| `include/intcoin/network.h` | Network classes and types |
| `include/intcoin/network_types.h` | Constants and enums |
| `src/network/network.cpp` | Implementation |
| `src/network/dandelion.cpp` | Dandelion++ routing |
| `src/network/event_poller.cpp` | I/O multiplexing |

> **Note**: The event poller infrastructure (epoll/kqueue/WSAPoll) is implemented but not yet integrated into the main network loop. Currently, the network uses `select()` for I/O multiplexing which works correctly but doesn't scale to thousands of connections. Full event poller integration is planned for v2.0 to provide 10-100x better performance for high-peer-count deployments.

## Sync and Validation Improvements

### Stall Detection

Block stall detection now properly resets when blocks arrive:

```cpp
// In ProcessBlock after successful validation
current_height_ = blockchain_->GetBestHeight();

// Reset stall timer - block successfully received
last_block_time_ = std::chrono::system_clock::now();
```

Benefits:
- Prevents false stall detection during active sync
- Correctly identifies actually stalled connections

### Integer Overflow Protection in Header Sync

GetHeadersFromHeight now prevents overflow:

```cpp
// Prevent integer overflow in loop condition
uint64_t end_height = (height > UINT64_MAX - count) ? UINT64_MAX : height + count;
end_height = std::min(end_height, best_header_height_ + 1);

for (uint64_t h = height; h < end_height; h++) {
    // Safe iteration
}
```

Benefits:
- Prevents DoS via malformed header requests
- Safe handling of extreme height values

### Coin Selection Overflow Protection

All coin selection algorithms now check for overflow:

```cpp
// In BranchAndBound::Select
for (const auto& group : positive_groups) {
    if (total_available > UINT64_MAX - group.effective_value) {
        total_available = UINT64_MAX;  // Cap at max
        break;
    }
    total_available += group.effective_value;
}
```

Benefits:
- Prevents fee calculation bypass via overflow
- Safe handling of large UTXO sets

### REST API JSON Escaping

Error messages are now properly escaped:

```cpp
static std::string JsonEscapeForError(const std::string& str) {
    std::string result;
    for (char c : str) {
        switch (c) {
            case '"': result += "\\\""; break;
            case '\\': result += "\\\\"; break;
            // ... other escapes
            default: result += c; break;
        }
    }
    return result;
}

resp.body = "{\"error\":\"" + JsonEscapeForError(message) + "\"}";
```

Benefits:
- Prevents JSON injection in error responses
- Safe handling of user-controlled error messages

### Institutional Wallet Signing

Institutional wallet uses a separate unlocked signing method to prevent deadlock:

```cpp
// Internal method without lock (caller must hold mutex or be safe)
std::optional<DilithiumSignature> SignMessageUnlocked(
    const std::vector<uint8_t>& message) const;

// Public method acquires lock then delegates
std::optional<DilithiumSignature> SignMessage(
    const std::vector<uint8_t>& message) const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return SignMessageUnlocked(message);
}

// In CreateTransaction (already holds mutex):
std::optional<DilithiumSignature> sig_opt = SignMessageUnlocked(request_data);
```

Benefits:
- Prevents deadlock when signing from within locked methods
- Cleaner code without complex unique_lock patterns
- Safe for approval workflows

### Hardware Wallet Path Validation

Derivation paths are now fully validated:

```cpp
// BIP44 purpose must be 44
if (path.purpose != 44) return std::nullopt;

// Coin type must be 2210 (mainnet) or 12210 (testnet)
if (path.coin_type != 2210 && path.coin_type != 12210) return std::nullopt;

// Account must be < 2^31 (hardened bit reserved)
if (path.account > 0x7FFFFFFF) return std::nullopt;

// Change must be 0 (external) or 1 (internal)
if (path.change > 1) return std::nullopt;
```

Benefits:
- Rejects invalid derivation paths
- Prevents key derivation errors
- Enforces BIP44 compliance

## Additional Security Improvements

### Headers Sync Bounds Checking

ValidateHeader now includes array bounds verification:

```cpp
} else {
    size_t offset = exponent - 3;
    // Bounds check: ensure we don't write past uint256 (32 bytes)
    if (offset + 2 >= 32) {
        return false;
    }
    target[offset] = mantissa & 0xFF;
    // ...
}
```

Benefits:
- Prevents out-of-bounds array access
- Consistent exponent validation between ValidateHeader and CalculateWork

### Search Algorithm Overflow Protection

BranchAndBound::Search now checks for overflow before accumulation:

```cpp
// Try including this group - check for overflow first
if (state.current_value > UINT64_MAX - current_group.txout.value ||
    state.current_fee > UINT64_MAX - current_group.fee) {
    return false;  // Overflow would occur, skip this branch
}
state.current_value += current_group.txout.value;
state.current_fee += current_group.fee;
```

Benefits:
- Prevents silent overflow during coin selection search
- Safe handling of large value accumulation

### SelectionResult Overflow Protection

AddOutput now saturates instead of wrapping:

```cpp
void AddOutput(const OutputGroup& group) {
    selected.push_back(group);
    // Overflow protection: saturate at UINT64_MAX
    if (total_value > UINT64_MAX - group.txout.value) {
        total_value = UINT64_MAX;
    } else {
        total_value += group.txout.value;
    }
    // ... same for total_fee
}
```

Benefits:
- Prevents wrap-around in aggregate calculations
- Safe across all coin selection algorithms

### Package Fee Overflow Protection

Package fee calculations now check for overflow:

```cpp
uint64_t Package::GetTotalFees(FeeLookup fee_lookup) const {
    uint64_t total = 0;
    for (const auto& tx : txs_) {
        uint64_t fee = fee_lookup(tx);
        if (total > UINT64_MAX - fee) {
            return UINT64_MAX;
        }
        total += fee;
    }
    return total;
}
```

Benefits:
- Safe fee calculation for large packages
- Prevents RBF validation bypass

### Audit Log JSON Escaping

All audit log string fields are now escaped:

```cpp
ss << "\"actor_id\":\"" << util::EscapeJson(actor_id) << "\",";
ss << "\"description\":\"" << util::EscapeJson(description) << "\",";
// ... all string fields
```

Benefits:
- Prevents JSON injection in audit logs
- Maintains log integrity
- Safe handling of user-controlled data

### SignMessage Deadlock Prevention

Institutional wallet signing uses an unlocked internal method:

```cpp
std::optional<DilithiumSignature> SignMessageUnlocked(
    const std::vector<uint8_t>& message) const;

std::optional<DilithiumSignature> SignMessage(
    const std::vector<uint8_t>& message) const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return SignMessageUnlocked(message);
}
```

Benefits:
- Prevents deadlock when signing from within locked methods
- Cleaner code without complex unique_lock patterns
- Safe for approval workflows

### HMAC-SHA512 Block Size

HMAC implementation uses correct SHA3-512 rate:

```cpp
// SHA3-512 rate = 576 bits = 72 bytes (capacity = 1024 bits)
constexpr size_t BLOCK_SIZE = 72;
```

Benefits:
- Correct HMAC padding for SHA3-512
- Proper key expansion for keys larger than block size

### CLI String Position Handling

String position arithmetic now validates against `npos`:

```cpp
auto addr_end = peer_info.find("\"", addr_pos + 8);
if (addr_end == std::string::npos || addr_end <= addr_pos + 8) {
    pos++;
    continue;
}
std::string addr = peer_info.substr(addr_pos + 8, addr_end - addr_pos - 8);
```

Benefits:
- Prevents arithmetic wrap when `npos + 1` would overflow
- Safe substring extraction
- Robust JSON parsing in CLI tools

### CLI Wallet Name Validation

Wallet names are validated to prevent path traversal:

```cpp
auto wallet_name = intcoin::sanitize::SanitizeFilename(arg.substr(11));
if (!wallet_name) {
    std::cerr << "Error: Invalid wallet name (contains path traversal characters)\n";
    return 1;
}
rpcwallet = *wallet_name;
```

Benefits:
- Prevents `../` path traversal in `-rpcwallet=` parameter
- Rejects directory separators and null bytes
- Uses centralized sanitization utilities

### Script Interpreter Push Data Bounds

Non-executing branches now validate push data length before advancing:

```cpp
if (opcode >= 0x01 && opcode <= 0x4B) {
    size_t skip = 1 + static_cast<size_t>(opcode);
    if (pc > bytes.size() - skip) {
        pc = bytes.size();
    } else {
        pc += skip;
    }
}
```

Benefits:
- Prevents buffer overread in conditional branches
- Safe handling of truncated scripts
- Consistent with executing branch validation

### RPC Authentication Length Validation

Authorization header parsing now validates length:

```cpp
if (auth.length() < 6 || auth.substr(0, 6) != "Basic ") {
    return HTTPResponse::Unauthorized();
}
```

Benefits:
- Prevents exception from short auth headers
- Consistent error handling for malformed requests

### SSRF Prevention Length Checks

URL and IP validation includes length checks:

```cpp
if (url.length() < 8 || url.substr(0, 8) != "https://") {
    return false;
}
if (host.length() >= 8 && host.substr(0, 8) == "192.168.") {
    return false;
}
```

Benefits:
- Prevents exceptions from short strings
- Safe prefix matching for IP ranges

### Mempool Recursion Depth Limit

Orphan cleanup has recursion protection:

```cpp
Result<void> RemoveTransactionInternal(const uint256& tx_hash, size_t depth = 0) {
    constexpr size_t MAX_RECURSION_DEPTH = 100;
    if (depth > MAX_RECURSION_DEPTH) {
        return Result<void>::Error("Max recursion depth exceeded");
    }
    // ... recursive calls pass depth + 1 ...
}
```

Benefits:
- Prevents stack overflow from deep transaction chains
- Bounded memory usage during cleanup

### Lightning HTLC Atomic Updates

HTLC processing holds lock for entire operation:

```cpp
void HandleUpdateAddHTLC(const PublicKey& peer, const std::vector<uint8_t>& data) {
    std::lock_guard<std::mutex> lock(mutex_);  // Hold for entire operation

    // Check for duplicate HTLC ID
    for (const auto& existing_htlc : channel->pending_htlcs) {
        if (existing_htlc.id == htlc_msg.id) {
            return;  // Duplicate HTLC ID
        }
    }

    // Check balance BEFORE adding
    if (channel->remote_balance < amount_sat) {
        return;
    }

    // Add HTLC and update balance atomically
    channel->pending_htlcs.push_back(htlc);
    channel->remote_balance -= amount_sat;
}
```

Benefits:
- Prevents race conditions in concurrent HTLC updates
- Validates HTLC ID uniqueness
- Atomic balance check and update

### Wallet Thread-Safety

Wallet auto-lock uses atomic flag for thread-safe checking:

```cpp
std::atomic<bool> is_locked{true};  // Thread-safe lock state

// Auto-lock thread safely reads without mutex
if (!is_locked.load() && lock_timeout_seconds > 0) {
    // Check elapsed time and auto-lock if needed
}
```

Benefits:
- Eliminates TOCTOU race condition in auto-lock
- Safe concurrent access from multiple threads

### PST Multisig Signature Detection

PST analysis properly detects multisig requirements:

```cpp
// Check for multisig in redeem_script or witness_script
if (multisig_script && multisig_script->bytes.size() >= 4) {
    constexpr uint8_t OP_CHECKMULTISIG = 0xAE;
    constexpr uint8_t OP_CHECKMULTISIG_PQ = 0xC2;
    constexpr uint8_t OP_1 = 0x51;
    constexpr uint8_t OP_16 = 0x60;

    uint8_t last_byte = data.back();
    if (last_byte == OP_CHECKMULTISIG || last_byte == OP_CHECKMULTISIG_PQ) {
        uint8_t m_op = data[0];
        if (m_op >= OP_1 && m_op <= OP_16) {
            result.signatures_needed = m_op - OP_1 + 1;
        }
    }
}
```

Benefits:
- Correctly tracks M-of-N signature requirements
- Works with both classic and post-quantum multisig

### Ring Signature Secure Random Selection

Decoy selection uses secure random instead of predictable PRNG:

```cpp
// Generate secure random bytes for each selection
auto rand_bytes = RandomGenerator::GetRandomBytes(8);
uint64_t rand_val = 0;
for (int i = 0; i < 8; ++i) {
    rand_val = (rand_val << 8) | rand_bytes[i];
}

// Apply gamma-like weighting for realistic distribution
double uniform = static_cast<double>(rand_val) / static_cast<double>(UINT64_MAX);
double weighted = -std::log(1.0 - uniform * 0.95) * 0.3;
```

Benefits:
- Prevents predictable decoy selection patterns
- Maintains realistic output age distribution
- Stronger privacy guarantees

### Explorer XSS Prevention

Block explorer uses proper HTML escaping for all dynamic content:

```javascript
tbody.innerHTML = blocks.slice(0, 10).map(b => {
    const safeHash = escapeHtml(b.hash);
    return `
    <tr>
        <td><a href="/block/${safeHash}">${formatNumber(b.height)}</a></td>
        <td><a href="/block/${safeHash}">${truncateHash(safeHash)}</a></td>
        <td>${Number(b.tx_count)}</td>
    </tr>`;
}).join('');
```

Benefits:
- Prevents XSS through escaped HTML entities
- Numeric coercion for integer values

### REST Output Index Validation

REST API validates output indices before casting:

```cpp
unsigned long parsed = std::stoul(segment.substr(dash_pos + 1));
if (parsed > UINT32_MAX) {
    return RESTResponse::BadRequest("Output index too large");
}
n = static_cast<uint32_t>(parsed);
```

Benefits:
- Prevents silent truncation of large values
- Clear error message for invalid indices

### HMAC-SHA3-256 Block Size

Webhook signatures use correct SHA3-256 block size:

```cpp
// SHA3-256 block size is 136 bytes (1088-bit rate / 8)
constexpr size_t BLOCK_SIZE = 136;
std::vector<uint8_t> key_padded(BLOCK_SIZE, 0);
```

Benefits:
- Correct HMAC implementation per SHA3 specification
- Cross-platform compatibility

### CLI String Parsing Safety

JSON response parsing validates find() results before arithmetic:

```cpp
// Safe: check npos BEFORE adding
auto quote_pos = addr_response.find("\"", addr_pos + 9);
if (quote_pos != std::string::npos) {
    auto start = quote_pos + 1;  // Safe: only add after npos check
    auto end = addr_response.find("\"", start);
    if (end != std::string::npos && end > start) {
        address = addr_response.substr(start, end - start);
    }
}
```

Benefits:
- Prevents integer underflow from npos + 1
- Validates bounds before substring operations

### Daemon Path Traversal Prevention

Wallet names are sanitized to prevent directory traversal:

```cpp
auto sanitized = sanitize::SanitizeFilename(arg.substr(8));
if (sanitized.has_value()) {
    wallet_name = sanitized.value();
} else {
    std::cerr << "Warning: Invalid wallet name ignored\n";
}
```

Benefits:
- Blocks `../` and absolute paths in wallet names
- Consistent with CLI sanitization

### Miner JSON Parsing Safety

The standalone miner now handles malformed JSON responses safely:

```cpp
static uint64_t GetJsonUint64(const std::string& json, const std::string& key) {
    std::string search = "\"" + key + "\":";
    size_t start = json.find(search);
    if (start == std::string::npos) return 0;
    start += search.length();
    if (start >= json.length()) return 0;
    try {
        return std::stoull(json.substr(start));
    } catch (const std::exception&) {
        return 0;
    }
}
```

Benefits:
- Prevents crashes on malformed RPC responses
- Safe handling of truncated JSON
- Returns 0 instead of throwing on parse errors

### Miner Argument Validation

All numeric argument parsing now has exception handling:

```cpp
else if ((arg == "-t" || arg == "-threads") && i + 1 < argc) {
    try {
        config.thread_count = std::stoi(argv[++i]);
    } catch (const std::exception&) {
        std::cerr << "ERROR: Invalid thread count\n";
        return 1;
    }
}
```

Benefits:
- Prevents crashes from invalid command-line arguments
- Consistent error handling across all numeric options
- Clear error messages for user

## Network Monitoring RPC Methods

INTcoin provides comprehensive RPC methods for network monitoring and diagnostics:

### Connection Information

| Method | Description |
|--------|-------------|
| `getnetworkinfo` | Network state: version, protocol, connections |
| `getpeerinfo` | Detailed info for each connected peer |
| `getconnectioncount` | Number of active connections |
| `getaddednodeinfo` | Info about manually added nodes |

### Traffic Statistics

| Method | Description |
|--------|-------------|
| `getnettotals` | Total bytes sent/received, upload targets |
| `getaddrmaninfo` | Address manager stats by network type (IPv4/IPv6/Tor/I2P) |

### Security & Diagnostics

| Method | Description |
|--------|-------------|
| `getrawaddrman` | Debug address manager state (dumps new/tried tables) |
| `getpeerbanscores` | Ban scores for all connected peers |
| `getforkinfo` | Detected chain forks from peers |
| `getpqcinfo` | Post-quantum crypto adoption stats (Dilithium5/Kyber1024) |
| `getreconnectionstats` | Reconnection queue statistics |
| `getreconnectionqueue` | Current reconnection queue entries |
| `getconnectionstats` | Connection failure and disconnect statistics |
| `listbanned` | List all banned IPs/subnets |

### Node Management

| Method | Description |
|--------|-------------|
| `addnode` | Add/remove/onetry node connections |
| `disconnectnode` | Disconnect from a peer |
| `setban` | Add/remove IP ban |
| `clearbanned` | Clear all bans |
| `setnetworkactive` | Enable/disable P2P networking |
| `sendmsgtopeer` | Send P2P message to specific peer (debugging) |

### Debug Address Manager

The `getrawaddrman` RPC method provides raw inspection of the address manager's internal state for debugging and network analysis:

```bash
intcoin-cli getrawaddrman
```

**Output structure:**
```json
{
  "new_table": [
    {
      "address": "192.168.1.42:2210",
      "network": "ipv4",
      "services": 13
    },
    ...
  ],
  "tried_table": [
    {
      "address": "87.106.23.239:2210",
      "network": "ipv4",
      "services": 13
    },
    ...
  ],
  "total_addresses": 156
}
```

**Fields:**
- `new_table` - Newly discovered addresses not yet successfully connected
- `tried_table` - Addresses with confirmed successful connections
- `address` - IP:port pair in standard notation
- `network` - Network type: `ipv4`, `ipv6`, `onion`, `i2p`, `cjdns`
- `services` - Service flags (combined flags as integer)

**Use cases:**
- Verify address manager state after restart
- Debug peer discovery issues
- Analyze network topology
- Check address pool diversity
- Trace address propagation

### Send Message to Peer

The `sendmsgtopeer` RPC method enables sending raw P2P protocol messages to a specific peer for testing and debugging:

```bash
intcoin-cli sendmsgtopeer <peer_id> "<msg_type>" "<msg_hex>"
```

**Parameters:**
- `peer_id` (integer, required) - The peer ID from `getpeerinfo`
- `msg_type` (string, required) - Message type to send (see table below)
- `msg_hex` (string, required) - Message payload in hex format

**Supported message types:**
| Type | Description |
|------|-------------|
| `ping` | Ping request (expects pong response) |
| `pong` | Pong response |
| `getaddr` | Request peer addresses |
| `mempool` | Request unconfirmed transactions |
| `getblocks` | Request block data |
| `getheaders` | Request block headers |

**Returns:**
- `true` if message was successfully sent
- `false` if message failed or peer not found

**Example - Send ping to peer:**
```bash
# First get peer ID from getpeerinfo
intcoin-cli getpeerinfo | grep '"id"'

# Send ping (ping frame is just 8 bytes of nonce)
intcoin-cli sendmsgtopeer 5 "ping" "0102030405060708"
```

**Security considerations:**
- Only whitelisted message types are allowed (prevents protocol abuse)
- Message validation occurs on send
- Invalid hex payload is rejected
- Requires running node with peer connections
- Use for network diagnostics only

**Use cases:**
- Test P2P message handling
- Diagnose peer communication issues
- Verify protocol compliance
- Stress test message processing
- Debug network protocol changes

### Example: Network Health Check

```bash
# Get connection overview
intcoin-cli getnetworkinfo

# Check traffic stats
intcoin-cli getnettotals

# View address manager distribution
intcoin-cli getaddrmaninfo

# Check for peers with high ban scores
intcoin-cli getpeerbanscores

# Monitor reconnection queue (for NAT'd peers)
intcoin-cli getreconnectionstats

# Get detailed connection failure statistics
intcoin-cli getconnectionstats
```

## Connection Failure Diagnostics

INTcoin provides detailed connection failure tracking for troubleshooting network connectivity issues.

### Connection Failure Reasons

| Reason | Description |
|--------|-------------|
| `BACKOFF` | Peer is in exponential backoff period after failed attempts |
| `BANNED` | Peer is in the ban list |
| `LOOPBACK` | Attempted connection to loopback/localhost address |
| `SELF_CONNECTION` | Would result in connecting to ourselves |
| `DIVERSITY_VIOLATION` | NetGroup/ASN diversity requirements not met |
| `SOCKET_CREATE_FAILED` | Failed to create socket (fd limit, memory) |
| `CONNECT_FAILED` | connect() returned error |
| `CONNECTION_TIMEOUT` | Connection timed out (5 second limit) |
| `FD_LIMIT` | File descriptor >= FD_SETSIZE |
| `REFUSED` | Connection actively refused by remote |
| `UNREACHABLE` | Network/host unreachable |
| `RESET` | Connection reset by peer during connect |

### Disconnect Reasons

| Reason | Description |
|--------|-------------|
| `TIMEOUT_NO_VERSION` | No VERSION message within 60 seconds |
| `TIMEOUT_NO_VERACK` | No VERACK message within 360 seconds |
| `TIMEOUT_IDLE` | No messages received for 10 minutes |
| `TIMEOUT_PING` | No PONG response to PING |
| `BUFFER_OVERFLOW` | Send/receive buffer exceeded limits |
| `BAN_SCORE_EXCEEDED` | Peer ban score exceeded threshold |
| `WRONG_NETWORK_MAGIC` | Wrong network (mainnet vs testnet) |
| `BLOCK_STALL` | Block download stalled |
| `SELF_CONNECTION_NONCE` | Self-connection detected via VERSION nonce |
| `CONNECTION_LOST` | Connection closed by remote (graceful) |
| `CONNECTION_RESET` | TCP RST received |
| `PROTOCOL_ERROR` | Protocol violation during handshake |

### Log Severity Levels

Connection failures are logged at appropriate severity levels:

| Level | Reasons |
|-------|---------|
| DEBUG | Backoff, loopback, diversity (expected/benign) |
| INFO | Banned, self-connection, refused, timeout, unreachable |
| WARNING | Reset, socket errors, FD limit (potential issues) |

### RPC Method

```bash
$ intcoin-cli getconnectionstats
{
  "connection_failures": {
    "total_attempts": 150,
    "successful": 120,
    "failed": 30,
    "success_rate": 0.8,
    "by_reason": {
      "backoff": 5,
      "banned": 2,
      "timeout": 8,
      "refused": 10,
      ...
    }
  },
  "disconnects": {
    "total": 45,
    "by_reason": {
      "timeout_idle": 10,
      "connection_lost": 15,
      "block_stall": 5,
      ...
    }
  }
}
```

### Troubleshooting Guide

**High `refused` count:**
- Remote peers may have firewalls blocking port 2210
- Stale addresses in address book - wait for refresh
- DNS seeds returning offline nodes

**High `timeout` count:**
- Network latency issues
- Remote peers with slow handshake
- Firewall dropping SYN packets (no RST response)

**High `self_connection` count:**
- NAT/routing misconfiguration
- Address book contains own external IP
- Should resolve automatically after detection

**High `diversity_violation` count:**
- Already connected to peers from same netgroup
- Normal during initial sync with limited seeds
- Improves as peer diversity increases

**High `block_stall` count:**
- Normal during IBD with slow peers
- Consider adjusting stall timeout
- Monitor which peers are being disconnected

## Headers Sync Optimization

INTcoin implements memory-optimized header synchronization with enhanced security:

### Bit-Compressed Commitments

Instead of storing full 32-byte header hashes during presync (which would use 4.8 MB per peer at 150K commitments), INTcoin uses bit-compressed storage:

```cpp
class CompressedCommitments {
    static constexpr size_t BITS_PER_COMMITMENT = 48;  // 6 bytes
    std::vector<uint8_t> data_;  // Bitstream storage
    size_t count_ = 0;

    void Add(const uint256& hash);           // Store low 48 bits
    bool Matches(size_t index, const uint256& hash) const;  // Verify
};
```

**Memory savings:**
- Before: 32 bytes × 150,000 = **4.8 MB per peer**
- After: 6 bytes × 150,000 = **900 KB per peer**
- **~5x memory reduction**

### Random Commit Offset

To prevent prediction attacks where an adversary knows which headers will be requested first during redownload, INTcoin randomizes the starting position:

```cpp
// In TransitionState() when entering REDOWNLOAD:
if (!state.offset_initialized && state.commitment_count > 0) {
    state.commit_offset = platform::SecureRandom64() % state.commitment_count;
    state.offset_initialized = true;
}

// During verification:
size_t actual_index = state.GetCommitmentIndex(state.redownload_position);
if (!state.commitments.Matches(actual_index, hash)) {
    return ProcessResult::COMMITMENT_MISMATCH;
}
```

**Security benefits:**
- Attacker cannot predict which headers will be requested first
- Prevents pre-computation of malicious header responses
- Uses cryptographically secure randomness

## Full Package Relay

INTcoin extends package relay beyond the basic 1-parent-1-child (1p1c) topology:

### Multi-Transaction Packages

The `submitpackage` RPC now accepts 1-25 transactions:

```bash
# Submit 5-transaction package
intcoin-cli submitpackage '["<hex_tx1>", "<hex_tx2>", "<hex_tx3>", "<hex_tx4>", "<hex_tx5>"]'
```

**Package validation rules:**
- Maximum 25 transactions per package
- Maximum 404KB total package weight
- Transactions must be in topological order (parents before children)
- Combined feerate must meet minimum relay fee
- Atomic acceptance (all or none)

### Package Structure

```cpp
struct MultiTxPackage {
    std::vector<PackageEntry> transactions;  // Up to 25 txs

    uint64_t GetPackageFee() const;      // Combined fees
    uint64_t GetPackageSize() const;     // Combined size
    uint64_t GetPackageFeerate() const;  // fee * 1000 / size
};
```

### Use Cases

1. **Complex CPFP**: Multiple low-fee parents with one high-fee child
2. **Lightning channels**: Commitment transactions with anchor outputs
3. **Multi-party protocols**: Multi-party signing workflows
4. **Fee bumping**: Multiple dependent transactions bumped together

### Backward Compatibility

Two-transaction packages use the optimized legacy 1p1c path for efficiency.

## See Also

- [P2P Security](P2P_SECURITY.md) - DoS protection, rate limiting, misbehavior scoring
- [Architecture](ARCHITECTURE.md) - System architecture overview
- [RPC](RPC.md) - Network RPC methods
