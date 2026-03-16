# Blockchain Indexing

This document describes the indexing framework in `src/index/` for building custom blockchain indexes.

## BaseIndex: Index Framework

**Header:** `src/index/base.h`
**Implementation:** `src/index/base.cpp`

### Overview

`BaseIndex` provides a framework for building indexes over the blockchain. It handles:
- Background synchronization thread
- LevelDB storage
- Block connection/disconnection events
- Chain reorganization
- Clean shutdown

### Architecture

```
                    +------------------+
                    |      Node        |
                    +--------+---------+
                             |
              BlockConnected / BlockDisconnected
                             |
                    +--------v---------+
                    |    BaseIndex     |
                    |  (Sync Thread)   |
                    +--------+---------+
                             |
                    +--------v---------+
                    |     LevelDB      |
                    +------------------+
```

### Creating a Custom Index

```cpp
#include <index/base.h>

class AddressIndex : public indexing::BaseIndex {
public:
    AddressIndex() = default;
    
protected:
    // Required: Index name for logging
    std::string GetName() const override {
        return "Address Index";
    }
    
    // Optional: Custom database subdirectory
    std::string GetDBName() const override {
        return "addressindex";
    }
    
    // Optional: One-time initialization
    bool CustomInit() override {
        // Load any cached state
        return true;
    }
    
    // Required: Index a block
    bool WriteBlock(const CBlock& block, int height) override {
        for (const auto& tx : block.vtx) {
            for (const auto& output : tx.vout) {
                // Extract address from output script
                std::string addr = ExtractAddress(output.scriptPubKey);
                if (!addr.empty()) {
                    // Store address -> (txid, height) mapping
                    StoreAddressMapping(addr, tx.GetHash(), height);
                }
            }
        }
        return true;
    }
    
    // Required: Handle reorg by reverting to height
    bool Rewind(int height) override {
        // Delete all entries above height
        DeleteEntriesAbove(height);
        return true;
    }
    
    // Optional: Cleanup on shutdown
    void CustomShutdown() override {
        // Flush any pending writes
    }
    
private:
    void StoreAddressMapping(const std::string& addr,
                            const uint256& txid, int height) {
        // Use GetDB() to access the database
        auto* db = GetDB();
        // ... store mapping
    }
    
    void DeleteEntriesAbove(int height) {
        // Delete index entries for reverted blocks
    }
};
```

### Index Lifecycle

```cpp
// Create index
auto index = std::make_unique<AddressIndex>();

// Start index (begins background sync)
if (!index->Start(chainstate, datadir)) {
    // Handle initialization failure
}

// Check sync status
if (index->IsSynced()) {
    // Index is caught up to chain tip
}

// Get sync progress
double progress = index->GetProgress();  // 0.0 to 1.0

// Block notifications (called by node)
index->BlockConnected(block, height);
index->BlockDisconnected(block, height);

// Shutdown
index->Stop();
```

### Index States

```cpp
enum class IndexState {
    INITIALIZING,  // Starting up
    SYNCING,       // Catching up to chain tip
    SYNCED,        // Fully synchronized
    ERROR          // Fatal error occurred
};

// Check state
indexing::IndexState state = index->GetState();
const char* stateStr = indexing::IndexStateToString(state);
```

### Database Access

```cpp
bool MyIndex::WriteBlock(const CBlock& block, int height) {
    storage::IDatabase* db = GetDB();
    
    // Create a batch for atomic writes
    auto batch = db->NewBatch();
    
    // Add writes to batch
    std::vector<uint8_t> key = MakeKey(block.GetHash());
    std::vector<uint8_t> value = SerializeData(block);
    batch->Put(key, value);
    
    // Write batch atomically
    auto err = db->Write(*batch, /*sync=*/false);
    if (err != storage::DBError::OK) {
        LogIndexError("Write failed: " + storage::DBErrorString(err));
        return false;
    }
    
    return true;
}
```

### Handling Reorganizations

```cpp
bool MyIndex::Rewind(int height) {
    // The chain reorganized - blocks above 'height' are no longer valid
    // Delete or mark invalid any index entries for those blocks
    
    auto* db = GetDB();
    auto batch = db->NewBatch();
    
    // Iterate over entries and delete those above height
    auto cursor = db->NewCursor();
    for (cursor->SeekToFirst(); cursor->Valid(); cursor->Next()) {
        auto key = cursor->key();
        int entryHeight = ExtractHeight(key);
        if (entryHeight > height) {
            batch->Delete(key);
        }
    }
    
    auto err = db->Write(*batch, true);  // sync write for safety
    return err == storage::DBError::OK;
}
```

### Index Manager

Register indexes to receive block notifications:

```cpp
class IndexManager : public indexing::IIndexManager {
    std::vector<indexing::BaseIndex*> m_indexes;
    
public:
    void RegisterIndex(indexing::BaseIndex* index) override {
        m_indexes.push_back(index);
    }
    
    void UnregisterIndex(indexing::BaseIndex* index) override {
        auto it = std::find(m_indexes.begin(), m_indexes.end(), index);
        if (it != m_indexes.end()) {
            m_indexes.erase(it);
        }
    }
    
    std::vector<indexing::BaseIndex*> GetIndexes() const override {
        return m_indexes;
    }
    
    // Called by node when a block connects
    void NotifyBlockConnected(const CBlock& block, int height) {
        for (auto* index : m_indexes) {
            index->BlockConnected(block, height);
        }
    }
    
    // Called by node during reorg
    void NotifyBlockDisconnected(const CBlock& block, int height) {
        for (auto* index : m_indexes) {
            index->BlockDisconnected(block, height);
        }
    }
};
```

---

## Common Index Types

### Transaction Index

Maps txid -> (block hash, position in block)

```cpp
class TxIndex : public indexing::BaseIndex {
    std::string GetName() const override { return "Transaction Index"; }
    
    bool WriteBlock(const CBlock& block, int height) override {
        auto* db = GetDB();
        auto batch = db->NewBatch();
        
        for (size_t i = 0; i < block.vtx.size(); i++) {
            const auto& tx = block.vtx[i];
            // Key: txid, Value: (block hash, tx position)
            TxIndexEntry entry{block.GetHash(), static_cast<uint32_t>(i)};
            batch->Put(MakeKey(tx.GetHash()), SerializeEntry(entry));
        }
        
        return db->Write(*batch, false) == storage::DBError::OK;
    }
    
    // ... rest of implementation
};
```

### Block Filter Index (BIP157/BIP158)

Stores compact block filters for light client support.

### Coinstats Index

Tracks UTXO set statistics at each block for faster `gettxoutsetinfo`.

---

## Best Practices

1. **Use batched writes** - Group multiple writes for efficiency
2. **Handle reorgs correctly** - Test with deep reorganizations
3. **Log progress during sync** - Users need feedback
4. **Use sync writes sparingly** - Only for critical state
5. **Implement graceful shutdown** - Save state before exit
6. **Version your data format** - Allow future upgrades
