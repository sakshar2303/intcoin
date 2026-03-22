# Sync API Reference

This document describes the block synchronization APIs for header sync, block download, IBD (Initial Block Download), and peer coordination.

## Table of Contents

1. [Sync Manager](#sync-manager)
2. [Header Chain](#header-chain)
3. [IBD State](#ibd-state)
4. [Orphan Pool](#orphan-pool)
5. [Compact Blocks](#compact-blocks)
6. [Stale Tip Detection](#stale-tip-detection)
7. [Peer Scoring](#peer-scoring)

---

## Sync Manager

**Header:** `<sync/syncmanager.h>`

### `blocksync::SyncManager`

Coordinates block synchronization with peers.

```cpp
class SyncManager {
public:
    // Initialize
    void Initialize(const Consensus::Params& params);

    // Process incoming data
    void ProcessHeaders(NodeId peer, const std::vector<CBlockHeader>& headers);
    void ProcessBlock(NodeId peer, const CBlock& block);

    // Request management
    void RequestHeaders(NodeId peer, const uint256& locator);
    void RequestBlocks(NodeId peer, const std::vector<uint256>& hashes);

    // Peer management
    void RegisterPeer(NodeId peer);
    void UnregisterPeer(NodeId peer);

    // Announcement modes
    void RecordPeerPrefersHeaders(NodeId peer);
    void RecordSentSendHeaders(NodeId peer);
    bool ShouldAnnounceViaHeaders(NodeId peer) const;

    // Get sync state
    bool IsSyncing() const;
    int GetSyncProgress() const;  // 0-100
    std::vector<NodeId> GetSyncPeers() const;

    // Checkpoint integration
    void SetCheckpointCallback(std::function<bool(const uint256&, int)> callback);
    void SetHighestCheckpointCallback(std::function<int()> callback);
};
```

**Example:**

```cpp
blocksync::SyncManager syncMan;
syncMan.Initialize(params);

// Register peer
syncMan.RegisterPeer(peerId);

// Process headers from peer
syncMan.ProcessHeaders(peerId, headers);

// Request missing blocks
auto missing = syncMan.GetMissingBlocks(10);
syncMan.RequestBlocks(peerId, missing);
```

---

## Header Chain

**Header:** `<sync/headerchain.h>`

### `blocksync::HeaderChain`

Manages chain of block headers.

```cpp
class HeaderChain {
public:
    // Add headers
    bool AddHeaders(const std::vector<CBlockHeader>& headers,
                    HeaderValidationState& state);

    // Get header
    const CBlockIndex* GetHeader(const uint256& hash) const;
    const CBlockIndex* GetHeaderByHeight(int height) const;

    // Get tip
    const CBlockIndex* GetTip() const;
    int GetHeight() const;

    // Build locator for getheaders
    CBlockLocator GetLocator(const CBlockIndex* pindex = nullptr) const;

    // Find common ancestor
    const CBlockIndex* FindFork(const CBlockIndex* pindex) const;

    // Validation
    bool IsHeaderValid(const CBlockHeader& header,
                       const CBlockIndex* pindexPrev) const;
};
```

### `blocksync::CBlockLocator`

```cpp
struct CBlockLocator {
    std::vector<uint256> vHave;  // Block hashes (exponential backoff)

    bool IsNull() const;

    SERIALIZE_METHODS(CBlockLocator, obj) {
        READWRITE(obj.vHave);
    }
};
```

**Example:**

```cpp
blocksync::HeaderChain headerChain;

// Add headers from peer
HeaderValidationState state;
if (!headerChain.AddHeaders(headers, state)) {
    LogPrintf("Invalid headers: %s\n", state.ToString());
    return;
}

// Get locator for requesting more headers
auto locator = headerChain.GetLocator();
```

---

## IBD State

**Header:** `<sync/ibd.h>`

### `blocksync::IBDState`

Track Initial Block Download state.

```cpp
class IBDState {
public:
    // Check if in IBD
    bool IsActive() const;

    // Update state
    void UpdateTip(int height, int64_t blockTime, arith_uint256 chainWork);
    void UpdateBestPeerHeight(int peerHeight);
    void SetHeadersSynced(bool synced);

    // Get stats
    struct Stats {
        double progress;      // 0.0 to 1.0
        int64_t tipAge;       // Seconds since tip timestamp
        int blocksRemaining;  // Estimated blocks to sync
        bool headersSynced;   // Headers caught up with peers
    };
    Stats GetStats() const;
};

// Global IBD state
IBDState& GetIBDState();

// Convenience function
bool IsInitialBlockDownload();
```

**IBD Exit Conditions:**
1. Chain tip is recent (< 24 hours old)
2. Chain work meets minimum threshold
3. Headers synced with peers

**Example:**

```cpp
// Check IBD state
if (blocksync::IsInitialBlockDownload()) {
    // Don't relay transactions
    // Don't request mempool
    return;
}

// Get progress
auto& ibd = blocksync::GetIBDState();
auto stats = ibd.GetStats();
LogPrintf("Sync progress: %.1f%% (%d blocks remaining)\n",
    stats.progress * 100, stats.blocksRemaining);
```

---

## Orphan Pool

**Header:** `<sync/orphan.h>`

### `blocksync::OrphanPool`

Store blocks that arrive before their parent.

```cpp
class OrphanPool {
public:
    // Add orphan block
    bool AddOrphan(const CBlock& block, NodeId fromPeer);

    // Check if orphan exists
    bool HasOrphan(const uint256& hash) const;

    // Get orphans waiting for parent
    std::vector<OrphanBlock> GetOrphansForParent(const uint256& parentHash) const;

    // Remove orphan
    void RemoveOrphan(const uint256& hash);

    // Remove orphans from disconnected peer
    void RemoveOrphansForPeer(NodeId peer);

    // Expire old orphans (> 20 minutes)
    void ExpireOldOrphans();

    // Get count
    size_t Size() const;
};

struct OrphanBlock {
    CBlock block;
    NodeId fromPeer;
    int64_t nTimeReceived;
};
```

**Example:**

```cpp
blocksync::OrphanPool orphanPool;

// Block arrived before parent
if (!HaveBlock(block.hashPrevBlock)) {
    orphanPool.AddOrphan(block, peerId);
    RequestBlock(peerId, block.hashPrevBlock);
    return;
}

// Parent arrived - process waiting orphans
auto orphans = orphanPool.GetOrphansForParent(parentHash);
for (const auto& orphan : orphans) {
    ProcessBlock(orphan.block);
    orphanPool.RemoveOrphan(orphan.block.GetHash());
}

// Periodic cleanup
orphanPool.ExpireOldOrphans();
```

---

## Headers Presync

**Header:** `<sync/presync.h>`

### `blocksync::HeadersPresync`

DoS protection during header sync.

```cpp
class HeadersPresync {
public:
    // Initialize with minimum work requirement
    void Initialize(const arith_uint256& minWork, const uint256& genesisHash);

    // Process header during presync
    enum class PresyncResult {
        CONTINUE,         // Keep processing
        PRESYNC_COMPLETE, // Sufficient work - transition to full sync
        INVALID_HEADER,   // Invalid header - disconnect peer
        MEMORY_LIMIT      // Too many headers without sufficient work
    };

    PresyncResult ProcessHeader(const CBlockHeader& header);

    // Check state
    bool IsComplete() const;
    arith_uint256 GetAccumulatedWork() const;
    size_t GetHeaderCount() const;
};
```

**Example:**

```cpp
blocksync::HeadersPresync presync;
presync.Initialize(params.nMinimumChainWork, params.hashGenesisBlock);

for (const auto& header : headers) {
    auto result = presync.ProcessHeader(header);
    if (result == blocksync::PresyncResult::PRESYNC_COMPLETE) {
        // Transition to full header validation
        break;
    } else if (result == blocksync::PresyncResult::INVALID_HEADER) {
        DisconnectPeer(peerId);
        break;
    } else if (result == blocksync::PresyncResult::MEMORY_LIMIT) {
        // 100K headers without sufficient work
        DisconnectPeer(peerId);
        break;
    }
}
```

---

## Compact Blocks

**Header:** `<sync/compactblock.h>`

### `blocksync::CompactBlock`

Efficient block relay using short transaction IDs (IIP-152).

```cpp
struct CompactBlock {
    CBlockHeader header;
    uint64_t nonce;
    std::vector<uint64_t> shortids;     // Short tx IDs (6 bytes each)
    std::vector<PrefilledTransaction> prefilledtxn;  // Full txs (coinbase)

    uint256 GetHash() const;
};

struct PrefilledTransaction {
    uint32_t index;
    CTransactionRef tx;
};

// Create compact block from full block
CompactBlock CreateCompactBlock(const CBlock& block, uint64_t nonce);
```

### `blocksync::CompactBlockReconstructor`

```cpp
class CompactBlockReconstructor {
public:
    // Initialize from compact block + mempool
    void InitFromCompactBlock(const CompactBlock& cmpct,
                              const mempool::TxMempool* mempool);

    // Add missing transactions (from blocktxn message)
    void AddMissingTransactions(const std::vector<CTransactionRef>& txs);

    // Check if complete
    bool IsComplete() const;

    // Get reconstructed block
    CBlock GetBlock() const;

    // Get missing transaction indices
    std::vector<uint32_t> GetMissingIndexes() const;
};
```

**Example:**

```cpp
// Receive compact block
blocksync::CompactBlockReconstructor reconstructor;
reconstructor.InitFromCompactBlock(cmpct, &mempool);

if (reconstructor.IsComplete()) {
    // All transactions found in mempool
    auto block = reconstructor.GetBlock();
    ProcessBlock(block);
} else {
    // Request missing transactions
    auto missing = reconstructor.GetMissingIndexes();
    SendBlockTransactionsRequest(peerId, cmpct.GetHash(), missing);
}
```

---

## Stale Tip Detection

**Header:** `<sync/staletip.h>`

### `blocksync::StaleTipDetector`

Detect when sync has stalled.

```cpp
class StaleTipDetector {
public:
    // Update state
    void UpdateTip(int height, int64_t blockTime);
    void UpdateBestPeerHeight(int peerHeight);
    void SetIBDActive(bool active);

    // Check for stale tip
    enum class StaleTipReason {
        NOT_STALE,        // Tip is fresh
        TIP_TOO_OLD,      // No new blocks in 30 min (5 min during IBD)
        PEER_TIPS_AHEAD,  // Peers report 6+ blocks ahead
        NO_PROGRESS       // IBD stuck with no progress
    };

    StaleTipReason CheckStaleTip() const;

    // Quick check
    bool IsStale() const;
};

// Global instance
StaleTipDetector& GetStaleTipDetector();
```

**Example:**

```cpp
auto& detector = blocksync::GetStaleTipDetector();

// Update on new block
detector.UpdateTip(height, blockTime);

// Periodic check
auto reason = detector.CheckStaleTip();
if (reason == blocksync::StaleTipReason::TIP_TOO_OLD) {
    // Request headers from all peers
    for (auto peer : GetPeers()) {
        RequestHeaders(peer);
    }
} else if (reason == blocksync::StaleTipReason::PEER_TIPS_AHEAD) {
    // We're behind - find better sync peers
    SelectNewSyncPeers();
}
```

---

## Peer Scoring

**Header:** `<sync/peerscore.h>`

### `blocksync::PeerSyncScorer`

Track peer performance for sync peer selection.

```cpp
class PeerSyncScorer {
public:
    // Register/unregister peer
    void RegisterPeer(NodeId peer);
    void UnregisterPeer(NodeId peer);

    // Record performance
    void RecordHeadersReceived(NodeId peer, size_t count,
                                std::chrono::milliseconds latency, bool valid);
    void RecordBlockReceived(NodeId peer, size_t bytes,
                              std::chrono::milliseconds latency, bool valid);
    void RecordStall(NodeId peer);

    // Set capabilities
    void SetSupportsCompactBlocks(NodeId peer, bool supports);
    void SetHighBandwidthMode(NodeId peer, bool hb);

    // Get best peers
    std::vector<NodeId> GetBestHeaderPeers(size_t count) const;
    std::vector<NodeId> GetBestBlockPeers(size_t count) const;

    // Get peer score (0-100)
    int GetScore(NodeId peer) const;
};
```

**Scoring Factors:**
- Header/block validity: +points for valid, -points for invalid
- Latency: Lower latency = higher score
- Bandwidth: Higher throughput = higher score
- Stalls: Penalty for stalling
- Compact blocks: Bonus for support

**Example:**

```cpp
blocksync::PeerSyncScorer scorer;

// Record successful header fetch
auto start = std::chrono::steady_clock::now();
// ... receive headers ...
auto latency = std::chrono::duration_cast<std::chrono::milliseconds>(
    std::chrono::steady_clock::now() - start);

scorer.RecordHeadersReceived(peerId, headers.size(), latency, true);

// Get best peers for block download
auto bestPeers = scorer.GetBestBlockPeers(8);
for (auto peer : bestPeers) {
    RequestBlocks(peer, blocksToFetch);
}
```

---

## P2P Messages

### Headers Sync

```cpp
// Request headers starting from locator
MSG_GETHEADERS  // Send: locator, stop hash

// Response with headers
MSG_HEADERS     // Receive: vector<CBlockHeader>
```

### Block Download

```cpp
// Request specific blocks
MSG_GETDATA     // Send: vector<CInv> with MSG_BLOCK type

// Response with block
MSG_BLOCK       // Receive: CBlock
```

### Compact Blocks

```cpp
// Send compact block
MSG_CMPCTBLOCK  // Send: CompactBlock

// Request missing transactions
MSG_GETBLOCKTXN // Send: BlockTransactionsRequest

// Response with transactions
MSG_BLOCKTXN    // Receive: BlockTransactions
```

### Announcement Preferences

```cpp
// Request header announcements instead of inv
MSG_SENDHEADERS // Send: (no payload)

// High-bandwidth compact block mode
MSG_SENDCMPCT   // Send: announce=1, version=1
```

---

## Configuration

```ini
# Maximum headers to request at once
maxheaders=2000

# Maximum blocks in flight per peer
maxblocksinflightperpeer=16

# Compact block version
compactblockversion=1

# High bandwidth compact block relay
highbandwidthrelay=1
```
