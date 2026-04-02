# Mempool API Reference

This document describes the mempool APIs for transaction pool management, fee estimation, and RBF (Replace-By-Fee) handling.

## Table of Contents

1. [Transaction Pool](#transaction-pool)
2. [Fee Estimation](#fee-estimation)
3. [RBF Handling](#rbf-handling)
4. [Ancestor/Descendant Tracking](#ancestordescendant-tracking)
5. [Persistence](#persistence)

---

## Transaction Pool

**Header:** `<mempool/txmempool.h>`

### `mempool::TxMempool`

Main transaction memory pool.

```cpp
class TxMempool {
public:
    // Add transaction
    util::Result<void> AddTx(const CTransactionRef& tx, int64_t nTime);

    // Remove transaction
    void RemoveTx(const uint256& txid, MemPoolRemovalReason reason);

    // Check if transaction exists
    bool Exists(const uint256& txid) const;

    // Get transaction
    CTransactionRef Get(const uint256& txid) const;

    // Get all transaction IDs
    std::vector<uint256> GetTxids() const;

    // Get pool size
    size_t Size() const;
    size_t GetTotalTxSize() const;
    CAmount GetTotalFee() const;

    // Get minimum fee for acceptance
    CAmount GetMinFee(size_t sizelimit) const;

    // Clear entire mempool
    void Clear();

    // Check mempool limits
    bool CheckLimits(const CTransactionRef& tx) const;
};
```

**Removal Reasons:**

```cpp
enum class MemPoolRemovalReason {
    UNKNOWN,        // Unknown reason
    EXPIRY,         // Expired (14 days default)
    SIZELIMIT,      // Pool size limit reached
    REORG,          // Block reorganization
    BLOCK,          // Included in block
    CONFLICT,       // Conflicts with block transaction
    REPLACED        // Replaced by higher fee (RBF)
};
```

**Example:**

```cpp
mempool::TxMempool pool;

// Add transaction
auto result = pool.AddTx(tx, GetTime());
if (!result) {
    LogPrintf("Mempool reject: %s\n", ErrorString(result));
}

// Query pool
if (pool.Exists(txid)) {
    auto tx = pool.Get(txid);
    // Process transaction
}
```

---

### `mempool::TxEntry`

Entry in the mempool with metadata.

```cpp
struct TxEntry {
    CTransactionRef tx;
    CAmount nFee;
    size_t nTxSize;
    size_t nWeight;
    int64_t nTime;
    int64_t nEntryHeight;

    // Fee rate calculations
    double GetFeeRate() const;        // sat/byte
    size_t GetVirtualSize() const;    // (weight + 3) / 4

    // Ancestor/descendant info
    size_t nCountWithAncestors;
    size_t nSizeWithAncestors;
    CAmount nModFeesWithAncestors;

    size_t nCountWithDescendants;
    size_t nSizeWithDescendants;
    CAmount nModFeesWithDescendants;
};
```

---

## Fee Estimation

**Header:** `<mempool/fees.h>`

### `mempool::FeeEstimator`

Estimate fees for transaction confirmation.

```cpp
class FeeEstimator {
public:
    // Estimate fee for confirmation in N blocks
    CAmount EstimateFee(int confTarget) const;

    // Estimate smart fee (considers mempool state)
    CAmount EstimateSmartFee(int confTarget, int* answerFoundAtTarget = nullptr) const;

    // Get fee percentiles
    std::vector<CAmount> GetFeePercentiles(
        const std::vector<double>& percentiles) const;

    // Record transaction for estimation
    void RecordTx(const uint256& txid, const TxEntry& entry);

    // Record block for estimation
    void RecordBlock(int height, const std::vector<uint256>& txids);

    // Process removed transaction
    void RemoveTx(const uint256& txid);
};
```

**Confirmation Targets:**
- 1 block: High priority (typically 2-5 base units/vB)
- 6 blocks: Normal (1-2 base units/vB)
- 25 blocks: Low priority (1 base unit/vB)
- 144 blocks: Economy (minimum relay fee)

**Example:**

```cpp
mempool::FeeEstimator estimator;

// Get fee for confirmation in 6 blocks
CAmount feePerKB = estimator.EstimateSmartFee(6);
CAmount txFee = (txSize * feePerKB) / 1000;

// Get fee percentiles
auto percentiles = estimator.GetFeePercentiles({0.1, 0.5, 0.9});
// percentiles[0] = 10th percentile (low)
// percentiles[1] = 50th percentile (median)
// percentiles[2] = 90th percentile (high)
```

---

## RBF Handling

**Header:** `<mempool/rbf.h>`

### Replace-By-Fee (IIP-125)

```cpp
namespace mempool::rbf {

// Check if transaction signals RBF
bool SignalsRBF(const CTransaction& tx);

// Check if replacement is valid
util::Result<void> CheckReplacement(
    const TxMempool& pool,
    const CTransactionRef& newTx,
    const std::vector<uint256>& conflictingTxids);

// Get transactions that would be replaced
std::vector<uint256> GetConflicts(
    const TxMempool& pool,
    const CTransactionRef& tx);

} // namespace mempool::rbf
```

**RBF Rules:**
1. Original transaction must signal replaceability (nSequence < 0xfffffffe)
2. Replacement must pay higher fee
3. Replacement must pay for its own bandwidth (incremental relay fee)
4. Replacement cannot introduce new unconfirmed inputs
5. Replacement must not evict more than 100 transactions

**Example:**

```cpp
// Check if transaction can be replaced
if (mempool::rbf::SignalsRBF(*originalTx)) {
    auto conflicts = mempool::rbf::GetConflicts(pool, replacementTx);
    auto result = mempool::rbf::CheckReplacement(pool, replacementTx, conflicts);
    if (result) {
        // Replacement is valid
        for (const auto& conflict : conflicts) {
            pool.RemoveTx(conflict, MemPoolRemovalReason::REPLACED);
        }
        pool.AddTx(replacementTx, GetTime());
    }
}
```

---

## Ancestor/Descendant Tracking

**Header:** `<mempool/txmempool.h>`

### CPFP (Child-Pays-For-Parent)

```cpp
// Get ancestor transactions
std::vector<uint256> TxMempool::GetAncestors(const uint256& txid) const;

// Get descendant transactions
std::vector<uint256> TxMempool::GetDescendants(const uint256& txid) const;

// Calculate ancestor fee rate
double TxMempool::GetAncestorFeeRate(const uint256& txid) const;

// Get cluster for CPFP evaluation (IIP-431)
struct TxCluster {
    std::vector<uint256> txids;
    CAmount totalFee;
    size_t totalSize;
    double clusterFeeRate;
};

TxCluster TxMempool::GetCluster(const uint256& txid) const;
```

**Limits:**
- Max ancestor count: 25
- Max ancestor size: 101 KB
- Max descendant count: 25
- Max descendant size: 101 KB

**Example:**

```cpp
// Check if CPFP makes parent profitable
auto ancestors = pool.GetAncestors(childTxid);
double packageRate = pool.GetAncestorFeeRate(childTxid);

if (packageRate >= minRelayFee) {
    // Package is worth mining as a unit
}
```

---

## Persistence

**Header:** `<mempool/persist.h>`

### Save/Load Mempool

```cpp
// Save mempool to disk
bool TxMempool::SaveToDisk(const fs::path& path) const;

// Load mempool from disk
size_t TxMempool::LoadFromDisk(const fs::path& path, int currentHeight);

// Get mempool info for persistence
struct MempoolInfo {
    size_t size;
    size_t bytes;
    size_t usage;
    CAmount totalFee;
    int64_t minFeePerKB;
    int64_t maxMempool;
    int64_t mempoolMinFee;
};

MempoolInfo TxMempool::GetInfo() const;
```

**Persistence Format:**
- File: `mempool.dat` in data directory
- Format: Serialized transactions with entry metadata
- Loaded on startup, saved on shutdown

**Example:**

```cpp
// In Node::Shutdown()
mempool.SaveToDisk(datadir / "mempool.dat");

// In Node::Start()
size_t loaded = mempool.LoadFromDisk(datadir / "mempool.dat", chainHeight);
LogPrintf("Loaded %d transactions from mempool.dat\n", loaded);
```

---

## Configuration Options

```ini
# Maximum mempool size in MB
maxmempool=300

# Minimum fee rate for relay (base units/vB)
minrelaytxfee=1

# Mempool expiry time (hours)
mempoolexpiry=336

# Persist mempool across restarts
persistmempool=1
```

---

## RPC Commands

### getmempoolinfo

```json
{
    "loaded": true,
    "size": 1234,
    "bytes": 567890,
    "usage": 1234567,
    "total_fee": 0.00123456,
    "maxmempool": 300000000,
    "mempoolminfee": 0.00001000,
    "minrelaytxfee": 0.00001000,
    "incrementalrelayfee": 0.00001000
}
```

### getrawmempool

```bash
# Returns array of txids
intcoin-cli getrawmempool

# Returns detailed info
intcoin-cli getrawmempool true
```

### getmempoolentry

```bash
intcoin-cli getmempoolentry <txid>
```

### estimatesmartfee

```bash
intcoin-cli estimatesmartfee 6
```

Returns:
```json
{
    "feerate": 0.00001000,
    "blocks": 6
}
```
