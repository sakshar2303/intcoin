# INTcoin Mempool Documentation

**Version**: 1.6.0
**Last Updated**: March 14, 2026

This document describes the INTcoin transaction memory pool (mempool) implementation, including the Replace-By-Fee (RBF) policy.

---

## Overview

The mempool temporarily stores unconfirmed transactions before they are included in blocks. INTcoin's mempool implementation provides:

- Priority-based transaction ordering
- Replace-By-Fee (RBF) support with full BIP 125 compliance
- Orphan transaction handling
- Fee estimation
- Persistence across restarts (enhanced in v1.5.14, v1.5.15, v1.5.16)
- Address indexing for pending transactions
- Transaction deduplication via recent rejects filter (v1.5.3)
- Read-write locking for improved concurrency (v1.5.3)
- Thread-safe persistence with proper synchronization (v1.5.14)
- Dependency tracking with proper cleanup on expiry (v1.5.15)
- Complete state reconstruction on restore (v1.5.15)
- Enhanced restore logging for truncation and data corruption (v1.5.16)

---

## Replace-By-Fee (RBF) Policy

INTcoin implements an RBF policy compatible with BIP 125 principles, with some enhancements for usability.

### Key Differences from Bitcoin's BIP 125

| Feature | Bitcoin (BIP 125) | INTcoin |
|---------|-------------------|---------|
| Opt-in signaling | Required (nSequence < 0xFFFFFFFE) | Not required - all transactions replaceable |
| Minimum fee increment | Incremental relay fee | max(1 INTS, existing_fee / 10) |
| Descendant limit | Max 100 descendants | No descendant restrictions |
| Package RBF | Limited | Full package replacement |

### RBF Rules

#### Rule 1: Conflict Detection
A transaction is considered conflicting if it spends **any** of the same UTXOs (outpoints) as an existing mempool transaction.

```cpp
// Example: Transaction A spends UTXO #1
// New Transaction B also spends UTXO #1
// B conflicts with A and can replace it if fee requirements are met
```

#### Rule 2: Fee Requirements
The replacement transaction must pay a fee **strictly greater** than the total fees of all conflicting transactions, plus a minimum increment:

```
required_fee = total_conflicting_fees + max(1, total_conflicting_fees / 10)
```

**Example:**
- Existing transaction: 1,000 INTS fee
- Minimum increment: max(1, 1000/10) = 100 INTS
- Required fee for replacement: 1,000 + 100 = 1,100 INTS

This prevents fee-sniping attacks where an attacker could replace transactions with trivially small fee increases.

#### Rule 3: No New Unconfirmed Inputs (v1.5.3)
The replacement transaction cannot introduce new unconfirmed inputs (BIP 125 Rule 3):
- The replacement must not spend outputs from mempool transactions that the original didn't also spend
- This prevents ancestor chain growth attacks
- Exception: spending outputs from the conflicting transactions themselves is allowed

```cpp
// Example: Original tx spends mempool tx A
// Replacement tx cannot add mempool tx B as a new unconfirmed input
// Replacement CAN spend outputs from conflicting transactions being replaced
```

#### Rule 4: No Second-Level RBF (v1.5.3)
A transaction that was itself a replacement cannot be replaced again:
- Prevents infinite replacement chains (DoS protection)
- Once a transaction replaces another, it becomes "final" for replacement purposes
- The replaced transactions are tracked in `replaced_txs_` set

#### Rule 5: Atomic Replacement
When RBF succeeds:
1. All conflicting transactions are removed atomically
2. Spent outpoints from evicted transactions are released
3. Address indexes are updated
4. The new transaction is added with full fee tracking
5. The new transaction is marked as a replacement (for Rule 4)

#### Rule 6: No Opt-In Required
Unlike Bitcoin's BIP 125, INTcoin allows RBF for **all transactions** by default:
- Simplifies wallet implementation
- Improves user experience (stuck transactions can always be bumped)
- No complex nSequence signaling required

#### Rule 7: Overflow Protection
All fee calculations use checked arithmetic to prevent overflow:
- Conflicting fee accumulation is overflow-protected
- Required fee calculation uses safe uint64_t arithmetic
- Transactions causing overflow are rejected

### Implementation Details

**Location**: `src/mempool/mempool.cpp`, `AddTransaction()` method (lines 321-409)

```cpp
// Pseudocode for RBF logic
for each input in new_transaction:
    if input.outpoint is already spent by existing_tx:
        add existing_tx to conflicting_set

if conflicting_set is not empty:
    total_existing_fee = sum of fees of all conflicting transactions
    min_increment = max(1, total_existing_fee / 10)
    required_fee = total_existing_fee + min_increment

    if new_tx_fee < required_fee:
        reject("RBF rejected: insufficient fee")

    // RBF accepted - evict all conflicting transactions
    for each conflicting_tx:
        remove from mempool
        release spent outpoints
        update address indexes
```

### Error Messages

| Error | Meaning |
|-------|---------|
| `RBF rejected: new fee X does not meet minimum required Y` | Fee too low for replacement |
| `RBF rejected: replacement introduces new unconfirmed input (BIP 125 Rule 3)` | Replacement adds new mempool ancestor |
| `RBF rejected: conflicting transaction is itself a replacement (second-level RBF not allowed)` | Attempting to replace a replacement |
| `RBF rejected: would evict N transactions, exceeds limit` | Too many descendants would be evicted |
| `RBF rejected: conflicting transaction does not signal replaceability (BIP 125)` | Original tx doesn't signal RBF |
| `RBF required fee overflow` | Fee calculation would overflow uint64_t |
| `Conflicting fee accumulation overflow` | Total conflicting fees would overflow |
| `Output value overflow in RBF check` | Output value sum would overflow |
| `Transaction recently rejected` | Transaction was recently rejected (deduplication) |

---

## Transaction Priority

Transactions are organized into priority levels:

| Priority | Value | Use Case | Default Limit |
|----------|-------|----------|---------------|
| LOW | 0 | Standard transactions | 10,000 |
| NORMAL | 1 | Normal priority | 20,000 |
| HIGH | 2 | High fee transactions | 5,000 |
| HTLC | 3 | Atomic swaps, Lightning | 2,000 |
| CRITICAL | 4 | System transactions | 500 |

---

## Orphan Transactions

Transactions whose parent transactions are not yet in the mempool or blockchain are stored as orphans:

- **Maximum orphans**: 100 transactions
- **Per-peer limit**: 10 orphans per peer (DoS protection)
- **Timeout**: 10 minutes (orphans are pruned if parents don't arrive)
- **Processing**: When a parent arrives, all orphans depending on it are re-evaluated

---

## Fee Estimation

The mempool provides fee estimation for different priority levels:

```cpp
// Get recommended fee for a 250-byte transaction
auto fee_result = mempool.EstimateFee(TxPriority::NORMAL, 250);
```

Additionally, an ML-based fee estimator is available:
- Uses gradient boosting for prediction
- Considers mempool size, time of day, recent blocks
- Provides confidence intervals

---

## Configuration

```cpp
MempoolConfig config;
config.max_size_mb = 300;           // Max 300 MB
config.min_relay_fee_per_kb = 1000; // 1000 INTS per KB minimum
config.max_orphan_tx = 100;         // Max 100 orphans
config.expiry_hours = 72;           // Expire after 72 hours
config.persist_on_shutdown = true;  // Save to disk on shutdown
```

---

## Persistence

The mempool can persist across daemon restarts:

- **File**: `mempool.dat` in the data directory
- **Format**: Custom binary serialization with magic bytes (v2 format in v1.5.14)
- **On shutdown**: Automatically persists if `persist_on_shutdown = true`
- **On startup**: Automatically restores from disk with validation

### Persistence Format (v1.5.14)

The v2 persistence format includes enhanced error handling and validation:

| Field | Size | Description |
|-------|------|-------------|
| Magic | 4 bytes | `0x494E5450` ("INTP") - format validation |
| Version | 4 bytes | Format version (2) |
| Count | 4 bytes | Number of entries |
| Entries | variable | Serialized transactions with metadata |

**Backwards Compatibility**: The restore function automatically detects and reads v1 (legacy) format files.

### Thread Safety

Persistence operations are thread-safe (v1.5.14):

- `Persist()` acquires `std::shared_lock` (allows concurrent reads during save)
- `Restore()` acquires `std::unique_lock` (exclusive access during load)

### Error Handling (v1.5.14)

Enhanced error handling for robust persistence:

| Check | Description |
|-------|-------------|
| I/O errors | All file operations checked with `file.fail()` |
| EOF detection | Stops gracefully on unexpected end-of-file |
| Size validation | Transaction size capped at 4MB |
| Count validation | Entry count capped at 100,000 |
| Partial writes | Header updated with actual count on partial write |

### Logging Improvements (v1.5.16)

Enhanced logging for restore issues:

| Scenario | Log Level | Message |
|----------|-----------|---------|
| Invalid priority value | WARNING | `Invalid priority %u at entry %u, defaulting to NORMAL` |
| Count truncation | WARNING | `Truncating restore from %u to %u (%u transactions will be lost)` |
| Header seek failure | WARNING | `Failed to seek in persist file to fix header` |
| Header write failure | WARNING | `Failed to write corrected count to persist header` |

These logs help diagnose:
- Data corruption in persist file (invalid priority values)
- Very large mempools being truncated on restore
- Disk I/O issues when updating persist file headers

### Validation on Restore

After restoring, the blockchain startup validates mempool entries:

1. Checks if transaction already confirmed (removes if so)
2. Verifies UTXO availability for all inputs
3. Removes transactions spending non-existent UTXOs
4. Logs restoration statistics

### State Reconstruction (v1.5.15)

On restore, the mempool now fully reconstructs internal state:

| State | Description |
|-------|-------------|
| `spent_outpoints_` | Maps outpoints to spending transaction keys |
| `depends_on` | Set of parent transactions in mempool for each tx |
| `depended_by` | Set of child transactions in mempool for each tx |
| Address index | Maps addresses to pending transactions |

This ensures correct behavior for:
- Double-spend detection after restart
- Ancestor/descendant limits (TRUC/V3 policy)
- CPFP (Child Pays For Parent) fee calculations
- Package relay validation

---

## Address Indexing

The mempool maintains indexes for pending transaction lookups:

- `GetMempoolTxsForAddress(address)` - Get pending transactions for an address
- `GetPendingBalanceDelta(address)` - Get pending balance change for an address

These require a blockchain reference to be set via `SetBlockchain()`.

---

## Statistics

```cpp
MempoolStats stats = mempool.GetStats();
// stats.total_transactions - Total transactions in mempool
// stats.total_size_bytes - Total size in bytes
// stats.total_fees - Total fees in INTS
// stats.avg_fee_per_byte - Average fee rate
// stats.orphan_count - Number of orphan transactions
```

---

## Thread Safety

The mempool implementation is fully thread-safe:
- Uses `std::shared_mutex` for read-write locking (v1.5.3)
  - Read operations (`GetTransaction`, `GetStats`, etc.) use `shared_lock` for concurrent reads
  - Write operations (`AddTransaction`, `RemoveTransaction`) use `unique_lock` for exclusive access
- UTXO lookups use the blockchain's thread-safe interface
- Atomic operations for counters

---

## Transaction Deduplication (v1.5.3)

The mempool implements a recent rejects filter to avoid re-validating transactions that were recently rejected:

- **Filter size**: Up to 120,000 entries
- **Eviction**: When full, approximately 10% of entries are evicted
- **Clearing**: Filter is cleared when a new block arrives (reorg may make rejected txs valid)
- **Purpose**: Saves CPU by skipping validation for known-bad transactions

```cpp
// When a transaction is rejected, it's added to recent_rejects_
// Future attempts to add the same transaction are quickly rejected
if (recent_rejects_.count(tx_key) > 0) {
    return Result<void>::Error("Transaction recently rejected");
}
```

---

## RPC Methods

### getmempoolfeeratediagram

Get mempool fee rate distribution as a cumulative fee diagram.

**Returns**: Array of fee rate data points showing cumulative transaction weight and fees.

**Response Format**:
```json
[
  {
    "weight": 1000,
    "fee": 50000
  },
  {
    "weight": 2500,
    "fee": 125000
  },
  ...
]
```

**Description**:
- `weight`: Cumulative transaction weight in vBytes from lowest fee rate upward
- `fee`: Cumulative fees in INTS for transactions up to this weight threshold
- Useful for visualizing mempool fee distribution and predicting confirmation times
- Can be used to create fee rate histograms or estimate fees for different confirmation targets

**Example**:
```bash
intcoin-cli getmempoolfeeratediagram
```

This visualization helps users understand:
- Fee pressure in the mempool
- Expected confirmation times at different fee rates
- Optimal fee selection for their transaction urgency

---

## P2P Mempool Message Handling

When a peer sends a `MEMPOOL` P2P message, the node responds with `INV` messages for all transactions in the mempool. This is implemented via the `GetAllTxIds()` method.

### GetAllTxIds Method

```cpp
/**
 * Get all transaction IDs in the mempool.
 *
 * Used for MEMPOOL message response to send INV of all known transactions.
 * Sorted by entry time (oldest first) to prioritize propagation of
 * transactions that have been waiting longest.
 *
 * @param max_count Maximum number of txids to return (0 = all)
 * @return Vector of transaction IDs
 */
std::vector<uint256> GetAllTxIds(size_t max_count = 0) const;
```

### Usage Example

```cpp
// Process incoming MEMPOOL message
bool NetProcessing::ProcessMemPoolMessage(uint64_t peerId) {
    if (!m_mempool) return false;

    // Get up to 50,000 transaction IDs (protocol limit)
    constexpr size_t MAX_MEMPOOL_INV = 50000;
    std::vector<uint256> txids = m_mempool->GetAllTxIds(MAX_MEMPOOL_INV);

    if (txids.empty()) {
        return true;  // Nothing to send
    }

    // Build INV message
    std::vector<net::CInv> inv;
    inv.reserve(txids.size());
    for (const uint256& txid : txids) {
        inv.emplace_back(net::InvType::MSG_TX, txid);
    }

    // Send INV to requesting peer
    SendInv(peerId, inv);
    return true;
}
```

### Protocol Notes

- Maximum 50,000 transaction IDs per response (protocol limit)
- Transactions sorted by entry time (oldest first) when limit applies
- Response is sent as one or more `INV` messages
- Bloom filter peers receive filtered subset

---

## Performance Optimizations (v1.6.0)

### Cached Transaction Size

Transaction size is now computed once at entry construction and cached:

```cpp
// Before: O(n) serialization on every call
size_t GetTxSize() const {
    return ::GetSerializeSize(*m_tx);  // Expensive!
}

// After: O(1) cached lookup
size_t GetTxSize() const { return m_txSize; }  // Computed once in constructor
```

**Impact**: Block template generation and fee estimation are significantly faster with large mempools.

### Cached Fee Rate

Fee rate is cached and automatically updated when fees change:

```cpp
// Computed at construction, updated on UpdateFee()
double GetFeeRate() const { return m_feeRate; }
```

This benefits comparators used for mempool ordering, which are called O(n log n) times during set operations.

### O(1) Lookups in Block Template

Block template generation now uses `unordered_set` instead of `set`:

```cpp
// Before: O(log n) per lookup
std::set<uint256> included;

// After: O(1) per lookup
std::unordered_set<uint256, Uint256Hasher> included;
```

For a 2000-transaction block template, this reduces lookup time from O(2000 × log 2000) = O(22000) to O(2000).

### Hash Table Optimization Summary

| Component | Before | After | Impact |
|-----------|--------|-------|--------|
| Transaction size | O(n) serialize | O(1) lookup | High |
| Fee rate | O(n) serialize | O(1) lookup | High |
| Block template | O(log n) set | O(1) hash | Medium |
| Ancestor BFS | O(log n) set | O(1) hash | Medium |

---

## Related Files

| File | Description |
|------|-------------|
| `include/intcoin/mempool.h` | Mempool interface and types |
| `src/mempool/mempool.cpp` | Mempool implementation |
| `src/mempool/mempool_analytics.cpp` | Fee estimation and analytics |
| `tests/test_mempool.cpp` | Mempool unit tests |
| `tests/test_mempool_analytics.cpp` | Analytics tests |
