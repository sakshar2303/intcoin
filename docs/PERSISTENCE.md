# Persistence Features

This document describes persistent storage features in INTcoin Core.

## AddNode Persistence

### Overview

Manually added nodes via `addnode` RPC are now persisted across restarts. Previously, added nodes were lost when the daemon restarted.

### File Format

Added nodes are stored in `addednodes.txt` in the data directory, one address per line:

```
192.168.1.100:2210
node.example.com:2210
[2001:db8::1]:2210
```

### API

**ConnectionManager Methods** (`src/net/connman.h`):

```cpp
// Add a node to connect to
bool AddNode(const std::string& addr);

// Remove a previously added node
bool RemoveNode(const std::string& addr);

// Get list of all added nodes
std::vector<std::string> GetAddedNodes() const;

// Save added nodes to file
bool SaveAddedNodes(const std::filesystem::path& path) const;

// Load added nodes from file
size_t LoadAddedNodes(const std::filesystem::path& path);
```

### RPC Commands

**addnode**

```bash
# Add a node
intcoin-cli addnode "192.168.1.100:2210" "add"

# Remove a node
intcoin-cli addnode "192.168.1.100:2210" "remove"

# One-time connect (not persisted)
intcoin-cli addnode "192.168.1.100:2210" "onetry"
```

**getaddednodeinfo**

```bash
intcoin-cli getaddednodeinfo
```

Returns:
```json
[
  {
    "addednode": "192.168.1.100:2210",
    "connected": true,
    "addresses": [
      {
        "address": "192.168.1.100:2210",
        "connected": "outbound"
      }
    ]
  }
]
```

### Thread Safety

All methods are thread-safe, protected by mutex:

```cpp
class ConnectionManager {
    mutable std::mutex m_addedNodes_mutex;
    std::set<std::string> m_addedNodes;
};
```

### Testing

See `src/test/net_tests.cpp`:
- `addnode_add_remove`
- `addnode_multiple_nodes`
- `addnode_save_load`
- `addnode_load_nonexistent`
- `addnode_save_empty`

---

## Ban List Persistence

### Overview

IP bans are persisted to disk and survive node restarts. This ensures that misbehaving peers remain banned even after restarting the node.

### File Format

Bans are stored in JSON format in `banlist.json`:

```json
{
  "banned_nets": [
    {
      "subnet": "192.168.1.100/32",
      "ban_until": 1711584000,
      "create_time": 1711497600,
      "reason": "misbehaving"
    },
    {
      "subnet": "10.0.0.0/16",
      "ban_until": 0,
      "create_time": 1711500000,
      "reason": "manual"
    }
  ]
}
```

**Fields**:
- `subnet`: IP address with CIDR prefix (/32 for single IP, /128 for IPv6)
- `ban_until`: Unix timestamp when ban expires (0 = permanent)
- `create_time`: Unix timestamp when ban was created
- `reason`: Ban reason string (manual, misbehaving, invalid-block, invalid-tx, dos-attack)

### API

**CBanDB** (`src/net/addrdb.h`):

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

**BanMan** (`src/net/banman.h`):

```cpp
class BanMan {
public:
    // Ban operations
    void Ban(const CNetAddr& addr, BanReason reason, int64_t duration);
    void Ban(const CSubNet& subnet, BanReason reason, int64_t duration);
    bool Unban(const CNetAddr& addr);
    bool Unban(const CSubNet& subnet);

    // Query operations
    bool IsBanned(const CNetAddr& addr) const;
    std::map<CSubNet, BanEntry> GetBanned() const;

    // Dirty tracking for persistence
    bool IsDirty() const;
    void ClearDirty();
};
```

### Default Paths

- **Mainnet**: `~/.intcoin/banlist.json`
- **Testnet**: `~/.intcoin/testnet/banlist.json`
- **Regtest**: `~/.intcoin/regtest/banlist.json`

### Integration

On startup (in `Node::InitNetwork()`):
```cpp
m_banman = std::make_unique<net::BanMan>();
m_bandb = std::make_unique<net::CBanDB>(datadir / "banlist");

net::banmap_t bans;
if (m_bandb->Read(bans)) {
    for (const auto& [subnet, entry] : bans) {
        if (!entry.IsExpired(now)) {
            m_banman->Ban(subnet, entry.banReason, duration);
        }
    }
}

m_connman = std::make_unique<net::ConnectionManager>(options, m_banman.get());
```

On shutdown (in `Node::Shutdown()`):
```cpp
if (m_banman && m_bandb) {
    auto bans = m_banman->GetBanned();
    if (!bans.empty()) {
        m_bandb->Write(bans);
    }
}
```

### IP-Only Banning

**Important**: Bans operate on IP addresses only, not IP:port combinations. This ensures peers cannot evade bans by changing ports:

```cpp
// These all result in the same ban (192.168.1.100/32)
banman.Ban(CService("192.168.1.100", 2210), reason);
banman.Ban(CService("192.168.1.100", 8080), reason);
banman.Ban(CNetAddr("192.168.1.100"), reason);
```

### RPC Commands

```bash
# Ban single IP for 24 hours
intcoin-cli setban "192.168.1.100" "add" 86400

# Ban subnet permanently
intcoin-cli setban "10.0.0.0/16" "add" 0

# Remove ban
intcoin-cli setban "192.168.1.100" "remove"

# List all bans
intcoin-cli listbanned

# Clear all bans
intcoin-cli clearbanned
```

### Testing

See `src/test/net_tests.cpp`:
- `bandb_write_read`
- `bandb_missing_file`
- `banman_ban_unban`
- `banman_subnet_matching`

---

## Mempool Persistence

### Overview

The mempool is now saved to disk on shutdown and restored on startup. This prevents transaction loss during restarts and improves fee estimation accuracy.

### File Format

Binary format with magic number for validation:

```
[4 bytes]  Magic: 0x494E5458 ("INTX")
[4 bytes]  Version: 1
[4 bytes]  Transaction count

For each transaction:
[8 bytes]  Fee (int64_t)
[8 bytes]  Entry time (int64_t)
[4 bytes]  Entry height (int32_t)
[4 bytes]  TX size (uint32_t)
[N bytes]  Serialized transaction
```

### API

**Mempool Methods** (`src/mempool/mempool.h`):

```cpp
// Save mempool to disk
bool SaveToDisk(const std::filesystem::path& path) const;

// Load mempool from disk
// current_height: used to expire old transactions
size_t LoadFromDisk(const std::filesystem::path& path, uint32_t current_height);

// Get default mempool.dat path
static std::filesystem::path GetDefaultPath(const std::filesystem::path& datadir);
```

### Default Paths

- **Mainnet**: `~/.intcoin/mempool.dat`
- **Testnet**: `~/.intcoin/testnet/mempool.dat`
- **Regtest**: `~/.intcoin/regtest/mempool.dat`

### Integration

On shutdown:
```cpp
// In node shutdown
mempool.SaveToDisk(Mempool::GetDefaultPath(datadir));
```

On startup:
```cpp
// After chain sync
size_t loaded = mempool.LoadFromDisk(
    Mempool::GetDefaultPath(datadir),
    chainActive.Height()
);
LogPrintf("Loaded %zu transactions from mempool.dat\n", loaded);
```

### Transaction Validation

When loading, transactions are re-validated:
- Transactions that are now in blocks are skipped
- Transactions that became invalid are rejected
- Expired transactions (based on height) are pruned

### Error Handling

```cpp
bool Mempool::SaveToDisk(const std::filesystem::path& path) const {
    try {
        std::ofstream file(path, std::ios::binary);
        if (!file) {
            LogPrintf("Failed to open mempool file for writing\n");
            return false;
        }
        // ... write data
        return true;
    } catch (const std::ios_base::failure& e) {
        LogPrintf("Mempool save I/O error: %s\n", e.what());
        return false;
    } catch (const std::exception& e) {
        LogPrintf("Mempool save error: %s\n", e.what());
        return false;
    }
}
```

### Testing

See `src/test/mempool_tests.cpp`:
- `save_load_empty`
- `save_load_single_tx`
- `save_load_multiple_txs`
- `load_nonexistent_file`
- `default_path`

---

## Block Filter Persistence (BIP157/158)

### Overview

Compact block filters (BIP157/158) enable light clients to efficiently find relevant transactions without downloading full blocks.

### Implementation

Located in `src/blockfilter/`:
- `blockfilter.h` - Filter types and API
- `blockfilter.cpp` - GCS filter implementation
- `index.h/cpp` - Filter index storage

### Filter Types

- **BASIC** (0x00): Default filter type, covers all scriptPubKeys and transaction outpoints

### API

```cpp
// Create filter for a block
BlockFilter ComputeFilter(BlockFilterType type, const CBlock& block);

// Check if filter potentially matches a set of elements
bool MatchAny(const GCSFilter& filter, const std::vector<Element>& elements);
```

### Storage

Filters are stored in LevelDB under `blocks/filter/`:
- Key: `<filter_type><block_hash>`
- Value: Serialized filter bytes

### Testing

See `src/test/blockfilter_tests.cpp` for comprehensive filter tests.

---

## Header Sync Timeout

### Overview

Header synchronization now enforces timeouts to detect stalled peers.

### Implementation

In `src/sync/syncman.cpp`:

```cpp
void SyncManager::CheckStalls() {
    auto now = std::chrono::steady_clock::now();
    auto elapsed = now - m_lastHeadersRequest;

    if (elapsed > HEADERS_TIMEOUT) {
        // Disconnect stalled peer
        DisconnectPeer(m_headersSyncPeer, DisconnectReason::TIMEOUT_EXPIRED);
        // Try another peer
        RequestHeadersFromNextPeer();
    }
}
```

### Constants

```cpp
// Maximum time to wait for headers response
constexpr auto HEADERS_TIMEOUT = std::chrono::minutes(2);

// Maximum time to wait during IBD
constexpr auto IBD_STALL_TIMEOUT = std::chrono::minutes(5);
```

### Stale Tip Detection

The `StaleTipDetector` monitors sync progress:

```cpp
auto& detector = blocksync::GetStaleTipDetector();
detector.UpdateTip(height, blockTime);

if (detector.IsStale()) {
    // Request headers from all peers
    BroadcastHeadersRequest();
}
```

See `docs/IBD_OPTIMIZATION.md` for more details on sync optimization.
