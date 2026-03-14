# Storage Layer Documentation

This document describes the storage layer architecture in INTcoin, including block storage, UTXO management, chain state, and database interfaces.

## Overview

The storage layer provides persistent storage for blockchain data:

- **Block Store** - Flat files for blocks and undo data, with LevelDB index
- **UTXO Set** - Unspent transaction outputs in LevelDB
- **Chain State** - Current chain tip and block index
- **Database Interface** - Abstract interface supporting LevelDB and in-memory backends

## Architecture

```
┌─────────────────────────────────────────────────────────────┐
│                    ChainStateManager                         │
│  - Manages chain tip and block index                        │
│  - Coordinates reorgs (DisconnectBlock/ConnectBlock)        │
│  - Lock ordering: Acquire BEFORE BlockStore and UTXOSet     │
└─────────────────────────────────────────────────────────────┘
           │                              │
           ▼                              ▼
┌─────────────────────┐       ┌─────────────────────────────┐
│     BlockStore      │       │         UTXOSet             │
│  - blkNNNNN.dat     │       │  - Coin storage (LevelDB)   │
│  - revNNNNN.dat     │       │  - Stats caching            │
│  - Block index DB   │       │  - Snapshot support         │
└─────────────────────┘       └─────────────────────────────┘
           │                              │
           ▼                              ▼
┌─────────────────────────────────────────────────────────────┐
│                      IDatabase                               │
│  - LevelDB (production)                                     │
│  - MemoryDatabase (testing)                                 │
└─────────────────────────────────────────────────────────────┘
```

## Thread Safety

### Lock Ordering

To prevent deadlocks, locks must be acquired in this order:

1. `ChainStateManager::m_mutex` (unique lock for writes, shared for reads)
2. `BlockStore::m_mutex` (unique lock for writes, shared for reads)
3. `UTXOSet::m_mutex` (unique lock for writes, shared for reads)

**Never** acquire a lock higher in this list while holding a lock lower in the list.

### Lock Types

All three classes use `std::shared_mutex`:
- Read operations acquire `std::shared_lock` (multiple readers allowed)
- Write operations acquire `std::unique_lock` (exclusive access)

## Block Storage

### File Layout

Blocks are stored in flat files in the `blocks/` directory:

```
blocks/
├── blk00000.dat    # Block data (up to 128 MiB)
├── blk00001.dat
├── rev00000.dat    # Undo data for blk00000
├── rev00001.dat
└── index/          # LevelDB block index
```

### BlockLocation

Identifies where a block is stored:

```cpp
struct BlockLocation {
    int32_t nFile;    // File number (blkNNNNN.dat)
    uint32_t nPos;    // Byte offset in file
    uint32_t nSize;   // Serialized block size
};
```

### BlockUndo

Stores data needed to disconnect a block during reorg:

```cpp
struct BlockUndo {
    std::vector<std::vector<uint8_t>> vtxundo;  // Serialized spent outputs
};
```

Each entry contains the serialized `Coin` that was spent by a transaction input, allowing the UTXO to be restored during disconnect.

### API

```cpp
class IBlockStore {
    // Store a block, returns location
    bool WriteBlock(const CBlock& block, int32_t height, BlockLocation& location);

    // Read a block by location
    bool ReadBlock(const BlockLocation& location, CBlock& block) const;

    // Store undo data for reorgs
    bool WriteUndo(const uint256& hash, const BlockUndo& undo);

    // Read undo data
    bool ReadUndo(const uint256& hash, BlockUndo& undo) const;

    // Index operations
    bool HasBlock(const uint256& hash) const;
    std::optional<BlockLocation> GetBlockLocation(const uint256& hash) const;
    bool SetBlockLocation(const uint256& hash, const BlockLocation& location);
};
```

### Undo Data Flow

When connecting a block:
1. For each transaction input, serialize the spent UTXO
2. Collect all spent UTXOs in `BlockUndo::vtxundo`
3. Call `WriteUndo()` which stores undo data in `revNNNNN.dat` and saves the location in the index database

When disconnecting a block:
1. Call `ReadUndo()` which reads the undo location from the index database, then reads undo data from the file
2. For each spent UTXO (in reverse order), restore it to the UTXO set
3. Remove the block's outputs from the UTXO set

## UTXO Set

### Coin Structure

```cpp
struct Coin {
    CTxOut out;           // Output (value + scriptPubKey)
    int32_t nHeight;      // Block height where output was created
    bool fCoinBase;       // True if from coinbase transaction
};
```

### COutPoint

Uniquely identifies a transaction output:

```cpp
struct COutPoint {
    uint256 hash;    // Transaction hash
    uint32_t n;      // Output index
};
```

### API

```cpp
class IUTXOSet {
    // Add a coin to the set
    bool AddCoin(const COutPoint& outpoint, const Coin& coin);

    // Spend (remove) a coin
    bool SpendCoin(const COutPoint& outpoint, Coin* moveto = nullptr);

    // Get a coin (null if not found)
    std::optional<Coin> GetCoin(const COutPoint& outpoint) const;

    // Check existence
    bool HaveCoin(const COutPoint& outpoint) const;

    // Batch operations
    bool BatchWrite(const std::map<COutPoint, Coin>& coins);

    // Statistics (cached for performance)
    UTXOStats GetStats() const;
};
```

### Stats Caching

Computing UTXO set statistics requires iterating all entries. To avoid this cost on repeated calls, the `UTXOSet` maintains a cached `UTXOStats`:

- Cache is updated incrementally on `AddCoin()` and `SpendCoin()`
- Cache is invalidated on `BatchWrite()` (too complex to update incrementally)
- `GetStats()` recomputes only if cache is invalid

```cpp
struct UTXOStats {
    uint64_t nCoins;          // Total UTXOs
    int64_t nTotalAmount;     // Sum of all values
    uint64_t nBogoSize;       // Estimated memory size
    uint256 hashSerialized;   // Hash of all UTXOs (expensive to compute)
};
```

### Snapshots (AssumeUTXO)

For fast initial sync, the UTXO set can be serialized and loaded:

```cpp
// Dump current UTXO set to file
bool DumpUTXOSnapshot(const std::filesystem::path& path) const;

// Load UTXO set from snapshot
bool LoadUTXOSnapshot(const std::filesystem::path& path);

// Verify snapshot integrity
bool VerifyUTXOSnapshot(const std::filesystem::path& path) const;
```

Snapshot format:
```
[4 bytes] magic (0x55545830 = "UTX0")
[4 bytes] version
[4 bytes] height
[32 bytes] block hash at height
[8 bytes] coin count
[variable] serialized coins (outpoint + coin pairs)
```

## Chain State Manager

### Block Index

Each block has metadata stored in `CBlockIndex`:

```cpp
struct CBlockIndex {
    uint256 hash;
    uint256 hashPrev;
    int32_t nHeight;
    uint32_t nStatus;      // VALID_HEADER, VALID_TREE, VALID_TRANSACTIONS, etc.
    BlockLocation location;
    // ... timestamps, difficulty, etc.
};
```

### Status Flags

```cpp
enum BlockStatus {
    VALID_HEADER      = 1,   // Header is valid
    VALID_TREE        = 2,   // Merkle tree is valid
    VALID_TRANSACTIONS = 3,  // All transactions are valid
    VALID_CHAIN       = 4,   // All ancestors are valid
    VALID_SCRIPTS     = 5,   // Scripts verified
    HAVE_DATA         = 8,   // Block data stored
    HAVE_UNDO         = 16,  // Undo data stored
};
```

### Reorg Handling

When a longer chain is found:

```cpp
// Find the fork point
CBlockIndex* FindFork(CBlockIndex* pindexA, CBlockIndex* pindexB);

// Disconnect blocks from current tip to fork point
bool DisconnectBlock(CBlockIndex* pindex, CCoinsViewCache& view);

// Connect blocks from fork point to new tip
bool ConnectBlock(CBlockIndex* pindex, CCoinsViewCache& view);

// Atomic tip update
bool SetTip(CBlockIndex* pindexNew);
```

Reorg process:
1. Find fork point between current and new chain
2. Disconnect blocks from tip down to fork (restoring spent UTXOs)
3. Connect blocks from fork up to new tip (spending UTXOs)
4. Update chain tip atomically

## Database Interface

### IDatabase

Abstract interface for key-value storage:

```cpp
class IDatabase {
    bool Read(const std::string& key, std::string& value) const;
    bool Write(const std::string& key, const std::string& value);
    bool Erase(const std::string& key);
    bool Exists(const std::string& key) const;

    // Batch operations
    std::unique_ptr<IBatch> NewBatch();
    bool WriteBatch(IBatch& batch);

    // Iteration
    std::unique_ptr<IIterator> NewIterator();
};
```

### Implementations

**LevelDBDatabase** (production):
- Persistent storage using Google LevelDB
- Supports compression (Snappy)
- ACID transactions via WriteBatch

**MemoryDatabase** (testing):
- In-memory `std::map` storage
- No persistence
- Fast for unit tests

### Database Keys

Block index keys:
```
'b' + hash     → BlockIndex serialization
'l' + hash     → BlockLocation
'u' + hash     → Undo location (file:pos)
'f' + filenum  → BlockFileInfo
'L'            → Last block file number
```

UTXO keys:
```
'C' + outpoint → Coin serialization
```

Chain state keys:
```
'B'            → Best block hash
'H'            → Chain height
```

## Error Handling

All storage operations return `bool` for success/failure:

```cpp
if (!m_blockStore->ReadBlock(location, block)) {
    LogError("Failed to read block at file %d pos %u",
             location.nFile, location.nPos);
    return false;
}
```

Common error conditions:
- File I/O errors (disk full, permissions, corruption)
- Database errors (LevelDB corruption, lock contention)
- Serialization errors (invalid data, truncation)
- Missing data (block not found, UTXO spent)

## Performance Considerations

### Block Files

- Files capped at 128 MiB to limit memory mapping overhead
- Pre-allocation in 16 MiB chunks reduces fragmentation
- Sequential writes for new blocks
- Random reads for block retrieval

### UTXO Set

- LevelDB provides efficient key-value lookups
- Bloom filters reduce disk reads for non-existent keys
- Stats caching avoids full iteration
- Batch writes for transaction processing

### Caching

- `CCoinsViewCache` provides in-memory UTXO cache layer
- Block index kept in memory (relatively small)
- File info cached in `BlockStore::m_fileInfoCache`

## Testing

Run storage tests:

```bash
./bin/test_intcoin --run_test=storage_tests
./bin/test_intcoin --run_test=undo_data_tests
./bin/test_intcoin --run_test=stats_caching_tests
./bin/test_intcoin --run_test=reorg_tests
```

Test with memory database (faster, no disk I/O):

```cpp
auto store = std::make_unique<BlockStore>(true);  // useMemoryDb = true
auto utxo = std::make_unique<UTXOSet>(true);      // useMemoryDb = true
```

## Configuration

Storage-related configuration options:

| Option | Default | Description |
|--------|---------|-------------|
| `-datadir` | `~/.intcoin` | Data directory path |
| `-dbcache` | 450 | Database cache size in MiB |
| `-prune` | 0 | Prune old blocks (0 = disabled) |
| `-assumeutxo` | - | Load UTXO snapshot at startup |

## See Also

- [CLAUDE.md](../CLAUDE.md) - Main development guide
- [src/storage/](../src/storage/) - Source code
- [src/test/storage_tests.cpp](../src/test/storage_tests.cpp) - Unit tests
