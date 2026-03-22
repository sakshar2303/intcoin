# Storage API Reference

This document describes the storage APIs for block persistence, UTXO management, and database operations.

## Table of Contents

1. [Database Interface](#database-interface)
2. [Block Storage](#block-storage)
3. [UTXO Set](#utxo-set)
4. [Coins View](#coins-view)
5. [Chainstate](#chainstate)
6. [Pruning](#pruning)

---

## Database Interface

**Header:** `<storage/database.h>`

### `storage::Database`

Abstract database interface (LevelDB implementation).

```cpp
class Database {
public:
    // Open database
    bool Open(const fs::path& path, const DBOptions& options);

    // Close database
    void Close();

    // Basic operations
    bool Read(const std::string& key, std::string& value);
    bool Write(const std::string& key, const std::string& value);
    bool Exists(const std::string& key);
    bool Delete(const std::string& key);

    // Batch operations
    std::unique_ptr<Batch> CreateBatch();
    bool WriteBatch(const Batch& batch, bool sync = false);

    // Iteration
    std::unique_ptr<Iterator> NewIterator();

    // Obfuscation
    std::vector<uint8_t> GetObfuscationKey() const;

    // Format version
    uint32_t GetFormatVersion() const;
};

// Create database instance
std::unique_ptr<Database> CreateDatabase(const std::string& type);
```

### `storage::DBOptions`

```cpp
struct DBOptions {
    size_t cache_size = 100 * 1024 * 1024;  // 100 MB
    bool create_if_missing = true;
    bool error_if_exists = false;
    bool obfuscate = true;
    std::vector<uint8_t> obfuscation_key;
};
```

### `storage::Batch`

```cpp
class Batch {
public:
    void Write(const std::string& key, const std::string& value);
    void Delete(const std::string& key);
    void Clear();
    size_t Size() const;
};
```

**Example:**

```cpp
auto db = storage::CreateDatabase("leveldb");
storage::DBOptions opts;
opts.cache_size = 256 * 1024 * 1024;  // 256 MB
opts.obfuscate = true;

db->Open(datadir / "chainstate", opts);

// Single write
db->Write("key", "value");

// Batch write (atomic)
auto batch = db->CreateBatch();
batch->Write("key1", "value1");
batch->Write("key2", "value2");
batch->Delete("old_key");
db->WriteBatch(*batch, true);  // sync = true
```

---

## Block Storage

**Header:** `<storage/blockstore.h>`

### `storage::BlockStore`

Persistent storage for blocks and block index.

```cpp
class BlockStore {
public:
    // Initialize store
    bool Init(const fs::path& datadir);

    // Write block to disk
    bool WriteBlock(const CBlock& block, const CDiskBlockPos& pos);

    // Read block from disk
    bool ReadBlock(const CDiskBlockPos& pos, CBlock& block);

    // Write block undo data
    bool WriteBlockUndo(const CBlockUndo& undo, const CDiskBlockPos& pos);

    // Read block undo data
    bool ReadBlockUndo(const CDiskBlockPos& pos, CBlockUndo& undo);

    // Block index operations
    bool WriteBlockIndex(const CDiskBlockIndex& index);
    bool ReadBlockIndex(const uint256& hash, CDiskBlockIndex& index);
    bool LoadBlockIndex(std::map<uint256, CBlockIndex*>& mapBlockIndex);

    // File management
    bool AllocateFile(int nFile, size_t nSize);
    fs::path GetBlockFilePath(int nFile) const;
    BlockFileInfo GetFileInfo(int nFile) const;

    // Pruning
    void SetPruneTarget(uint64_t nPruneTarget);
    int32_t PruneBlockFiles(int32_t pruneHeight, int32_t minToKeep);
    bool IsPruned(int nFile) const;
};
```

### `storage::CDiskBlockPos`

```cpp
struct CDiskBlockPos {
    int nFile;
    unsigned int nPos;

    bool IsNull() const;

    SERIALIZE_METHODS(CDiskBlockPos, obj) {
        READWRITE(VARINT(obj.nFile), VARINT(obj.nPos));
    }
};
```

### `storage::BlockFileInfo`

```cpp
struct BlockFileInfo {
    unsigned int nBlocks;      // Number of blocks
    unsigned int nSize;        // Size of block data
    unsigned int nUndoSize;    // Size of undo data
    int32_t nHeightFirst;      // Lowest height in file
    int32_t nHeightLast;       // Highest height in file
    int64_t nTimeFirst;        // Earliest block time
    int64_t nTimeLast;         // Latest block time
    int64_t nLastAccess;       // Last access timestamp

    bool CanPrune(int32_t pruneHeight) const;
};
```

**Example:**

```cpp
storage::BlockStore store;
store.Init(datadir);

// Write block
CDiskBlockPos pos;
pos.nFile = store.GetLastBlockFile();
pos.nPos = store.GetBlockFileSize(pos.nFile);
store.WriteBlock(block, pos);

// Read block
CBlock loadedBlock;
store.ReadBlock(pos, loadedBlock);
```

---

## UTXO Set

**Header:** `<storage/utxoset.h>`

### `storage::UTXOSet`

Unspent transaction output set.

```cpp
class UTXOSet {
public:
    // Initialize (use memory DB for testing)
    bool Open(const fs::path& path, bool useMemoryDb = false);
    void Close();

    // Coin operations
    bool GetCoin(const COutPoint& outpoint, Coin& coin) const;
    bool HaveCoin(const COutPoint& outpoint) const;
    bool AddCoin(const COutPoint& outpoint, const Coin& coin);
    bool SpendCoin(const COutPoint& outpoint, Coin* moveto = nullptr);

    // Batch operations
    bool ApplyBlock(const CBlock& block, int height);
    bool DisconnectBlock(const CBlock& block, const CBlockUndo& undo);

    // Statistics
    size_t GetCoinCount() const;
    CAmount GetTotalAmount() const;
    uint256 GetBestBlock() const;
    void SetBestBlock(const uint256& hash);
};
```

### `storage::Coin`

```cpp
struct Coin {
    CTxOut out;           // The output
    uint32_t nHeight;     // Height at which coin was created
    bool fCoinBase;       // Is this a coinbase output?

    bool IsSpent() const;
    CAmount GetAmount() const;

    SERIALIZE_METHODS(Coin, obj) {
        READWRITE(obj.out, VARINT(obj.nHeight), obj.fCoinBase);
    }
};
```

**Example:**

```cpp
storage::UTXOSet utxos;
utxos.Open(datadir / "chainstate");

// Check if UTXO exists
COutPoint outpoint(txid, 0);
if (utxos.HaveCoin(outpoint)) {
    Coin coin;
    utxos.GetCoin(outpoint, coin);
    CAmount value = coin.GetAmount();
}

// Spend UTXO
Coin spentCoin;
utxos.SpendCoin(outpoint, &spentCoin);
```

---

## Coins View

**Header:** `<storage/coinsview.h>`

### `storage::CCoinsView`

Abstract view interface for UTXO access.

```cpp
class CCoinsView {
public:
    virtual bool GetCoin(const COutPoint& outpoint, Coin& coin) const = 0;
    virtual bool HaveCoin(const COutPoint& outpoint) const = 0;
    virtual uint256 GetBestBlock() const = 0;
    virtual size_t EstimateSize() const = 0;
};
```

### `storage::CCoinsViewCache`

In-memory cache layer over base view.

```cpp
class CCoinsViewCache : public CCoinsView {
public:
    explicit CCoinsViewCache(CCoinsView* base);

    // Read operations (from cache or base)
    bool GetCoin(const COutPoint& outpoint, Coin& coin) const override;
    bool HaveCoin(const COutPoint& outpoint) const override;

    // Write operations (to cache)
    void AddCoin(const COutPoint& outpoint, Coin&& coin, bool possible_overwrite);
    bool SpendCoin(const COutPoint& outpoint, Coin* moveto = nullptr);

    // Cache management
    bool Flush();                      // Write dirty entries to base
    void Uncache(const COutPoint& outpoint);  // Remove clean entry
    size_t GetCacheSize() const;
    size_t GetDirtyCount() const;
    bool HasUnflushedData() const;

    // Value calculations
    CAmount GetValueIn(const CTransaction& tx) const;
};
```

**Example:**

```cpp
storage::CCoinsViewCache cache(&utxoSet);

// Add new coin (from transaction output)
Coin newCoin(txout, height, false);
cache.AddCoin(COutPoint(txid, 0), std::move(newCoin), false);

// Spend coin
cache.SpendCoin(COutPoint(prevTxid, prevOut));

// Calculate transaction fees
CAmount fee = cache.GetValueIn(tx) - tx.GetValueOut();

// Flush changes to persistent storage
cache.Flush();
```

---

## Chainstate

**Header:** `<storage/chainstate.h>`

### `storage::ChainState`

Active chain state management.

```cpp
class ChainState {
public:
    // Initialize
    bool Init(const fs::path& datadir, const Consensus::Params& params);

    // Chain access
    CBlockIndex* GetTip() const;
    int GetHeight() const;
    uint256 GetBestBlockHash() const;

    // Block processing
    bool AcceptBlock(const CBlock& block, CBlockIndex** ppindex);
    bool ActivateBestChain(BlockValidationState& state);
    bool DisconnectTip(BlockValidationState& state);

    // Reorg handling
    bool InvalidateBlock(const uint256& hash);
    bool ReconsiderBlock(const uint256& hash);

    // UTXO access
    CCoinsViewCache& CoinsTip();
    const CCoinsViewCache& CoinsTip() const;

    // Validation
    bool CheckBlock(const CBlock& block, BlockValidationState& state);
    bool ContextualCheckBlock(const CBlock& block, BlockValidationState& state,
                              const CBlockIndex* pindexPrev);
};
```

**Example:**

```cpp
storage::ChainState chainstate;
chainstate.Init(datadir, params);

// Process new block
CBlockIndex* pindex = nullptr;
if (chainstate.AcceptBlock(block, &pindex)) {
    BlockValidationState state;
    chainstate.ActivateBestChain(state);
}

// Get UTXO
const auto& utxos = chainstate.CoinsTip();
Coin coin;
if (utxos.GetCoin(outpoint, coin)) {
    // Process UTXO
}
```

---

## Undo Data

**Header:** `<storage/undo.h>`

### `storage::BlockUndo`

Block undo data for disconnecting blocks.

```cpp
struct TxUndo {
    std::vector<Coin> vprevout;  // Spent outputs
};

struct BlockUndo {
    std::vector<TxUndo> vtxundo;  // Undo data for each tx

    // Get checksum for integrity verification
    uint256 GetChecksum() const;

    SERIALIZE_METHODS(BlockUndo, obj) {
        READWRITE(obj.vtxundo);
    }
};
```

### `storage::UndoDataWrapper`

Wrapper with version and checksum.

```cpp
struct UndoDataWrapper {
    static constexpr uint32_t VERSION_INITIAL = 1;
    static constexpr uint32_t VERSION_WITH_CHECKSUM = 2;

    uint32_t version;
    BlockUndo undo;
    uint256 checksum;

    SERIALIZE_METHODS(UndoDataWrapper, obj) {
        READWRITE(obj.version, obj.undo);
        if (obj.version >= VERSION_WITH_CHECKSUM) {
            READWRITE(obj.checksum);
        }
    }
};
```

---

## Pruning

**Header:** `<storage/pruning.h>`

### Pruning Functions

```cpp
namespace storage {

// Calculate pruneable size
uint64_t GetPrunableSize(const BlockStore& store, int32_t pruneHeight);

// Get pruneable files
std::vector<int> GetPrunableFiles(const BlockStore& store, int32_t pruneHeight);

// Prune blocks (keeps minToKeep blocks for reorg safety)
int32_t PruneBlockFiles(BlockStore& store, int32_t pruneHeight, int32_t minToKeep = 288);

// Check if block data is available
bool HaveBlockData(const BlockStore& store, const CBlockIndex* pindex);

// Calculate total block storage size
uint64_t GetBlockStorageSize(const BlockStore& store);

} // namespace storage
```

**Configuration:**

```ini
# Enable pruning (size in MB)
prune=1000

# Minimum blocks to keep (for reorg safety)
# Default: 288 (about 2 days)
```

**Example:**

```cpp
// Set prune target to 1 GB
store.SetPruneTarget(1024 * 1024 * 1024);

// Get prunable files below height 10000
auto files = storage::GetPrunableFiles(store, 10000);
uint64_t prunableSize = storage::GetPrunableSize(store, 10000);

// Prune, keeping 288 blocks for reorg safety
int32_t pruned = store.PruneBlockFiles(10000, 288);
LogPrintf("Pruned %d block files\n", pruned);
```

---

## Database Obfuscation

All database values are XOR-obfuscated with a random key for privacy:

```cpp
// Enable obfuscation (default)
storage::DBOptions opts;
opts.obfuscate = true;

auto db = storage::CreateDatabase("leveldb");
db->Open(path, opts);

// Key is auto-generated and stored in database
auto key = db->GetObfuscationKey();  // 8 random bytes

// Or provide a specific key
opts.obfuscation_key = {0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08};
```

The obfuscation key is stored in the database and automatically loaded on reopen.

---

## Format Versioning

Databases include format version for upgrade support:

```cpp
uint32_t version = db->GetFormatVersion();
if (version < storage::DB_FORMAT_VERSION) {
    // Perform database migration
    MigrateDatabase(db, version, storage::DB_FORMAT_VERSION);
}
```

Current versions:
- `DB_FORMAT_VERSION = 1` - Initial format
- `WALLET_DB_VERSION = 1` - Wallet database
- `ADDRDB_FORMAT_VERSION = 1` - Address database
