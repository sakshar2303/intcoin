# Node Security

This document describes the security mechanisms in INTcoin's node module, including thread safety, resource limits, and attack mitigations.

## Overview

The node module (`src/node/`) implements critical security protections:
- Thread-safe lock ordering
- Resource exhaustion prevention
- Transaction fee validation
- Reorg safety mechanisms
- Cryptographically secure randomness

## Lock Ordering

To prevent deadlocks, locks are acquired in consistent order:

```
m_relayMutex     (transaction/block relay sets)
    m_peersMutex     (peer state map)
        m_cmpctMutex     (compact block reconstruction)
            m_orphanMutex    (orphan pools)
```

**Rule:** Never acquire a higher-priority lock while holding a lower-priority one.

### External Lock Calls

When calling into external modules (mempool, chainstate), release internal locks first:

```cpp
// GOOD: Copy state, release lock, then call external
int64_t minFeeFilter = 0;
{
    std::lock_guard<std::mutex> lock(m_peersMutex);
    minFeeFilter = peer.minFeeFilter;
}
// Now safe to call mempool methods
m_mempool->GetEntry(txid);

// BAD: Holding lock while calling external
std::lock_guard<std::mutex> lock(m_peersMutex);
m_mempool->GetEntry(txid);  // Could deadlock!
```

## Resource Limits

### Per-Peer Limits

| Resource | Limit | Purpose |
|----------|-------|---------|
| `MAX_KNOWN_TXS_PER_PEER` | 10,000 | Bounded tx inventory tracking |
| `MAX_KNOWN_BLOCKS_PER_PEER` | 1,000 | Bounded block inventory tracking |
| `MAX_REQUESTED_TXS_PER_PEER` | 1,000 | Limit outstanding tx requests |
| `MAX_REQUESTED_BLOCKS_PER_PEER` | 128 | Limit outstanding block requests |
| `MAX_ADDRS_PER_MINUTE` | 1,000 | Inbound ADDR rate limiting |
| `MAX_CMPCT_PER_PEER` | 2 | Compact block reconstruction limit |

### Global Limits

| Resource | Limit | Purpose |
|----------|-------|---------|
| `MAX_INV_ITEMS` | 50,000 | Max items in INV/GETDATA messages |
| `MAX_HEADERS_RESULTS` | 2,000 | Max headers per message |
| `MAX_ORPHAN_TXS` | 100 | Orphan transaction pool size |
| `MAX_STANDARD_TX_SIZE` | 400,000 | Max standard tx size (400KB) |

### BoundedSet

The `BoundedSet` class provides memory-bounded tracking with FIFO eviction:

```cpp
BoundedSet<uint256> knownTxs{10000};  // Max 10K entries
knownTxs.insert(txid);  // Auto-evicts oldest if full
knownTxs.erase(txid);   // O(log n) lazy cleanup
```

**Implementation:** Uses lazy cleanup during eviction to achieve O(log n) erase operations instead of O(n).

## Transaction Fee Validation

### AcceptTransaction

When accepting transactions to mempool:

1. **Input Resolution:** All inputs must be found in UTXO set or mempool
2. **Overflow Protection:** Input/output sums checked for overflow
3. **Fee Calculation:** Fee = sum(inputs) - sum(outputs)
4. **Rejection:** Transaction rejected if inputs cannot be resolved

```cpp
// Check all inputs before adding to mempool
for (const auto& txin : tx->vin) {
    if (!utxoSet.GetCoin(txin.prevout) && !mempool->Exists(txin.prevout.hash)) {
        error = "Cannot determine fee: some inputs not found";
        return false;
    }
}
```

### ReturnTransactionsToMempool

During block disconnect (reorg):

1. Inputs are restored to UTXO set first
2. Fee is calculated from restored inputs
3. In-block parent transactions are checked
4. Transaction added to mempool with correct fee

This prevents transactions from being returned with fee=0.

## Undo Data Validation

The `DisconnectBlock` function validates undo data before use:

```cpp
// Validate undo data structure
if (undo.vtxundo.size() < nonCoinbaseTxCount) {
    error = "Undo data incomplete";
    return false;
}

// Validate each entry before deserialization
try {
    DataStream ss(undoData);
    for (size_t j = 0; j < tx.vin.size(); ++j) {
        if (ss.empty()) {
            error = "Undo data truncated";
            return false;
        }
        storage::Coin coin;
        ss >> coin;
        utxoSet.AddCoin(tx.vin[j].prevout, std::move(coin), true);
    }
} catch (const std::exception& e) {
    error = "Failed to deserialize undo data";
    return false;
}
```

## Cryptographic Randomness

### Ping/Pong Nonces

Uses cryptographically secure random nonces:

```cpp
#include <crypto/interface/random.h>

uint64_t GetRandNonce() {
    return crypto::GetRandomUInt64();  // OS-entropy backed CSRNG
}
```

**Why:** Prevents nonce prediction attacks where an attacker could forge valid pong responses.

### Nonce Validation

Pong responses are validated:

```cpp
if (!state.fPingQueued) {
    Misbehaving(peerId, 5);  // Unsolicited pong
}
if (nonce != state.nPingNonceSent) {
    Misbehaving(peerId, 2);  // Wrong nonce
}
```

## Rate Limiting

### GETADDR Token Bucket

Prevents address scraping attacks:

```cpp
struct AddrRateLimiter {
    static constexpr double REFILL_RATE = 1.0 / 1200.0;  // 1 token per 20 min
    static constexpr double MAX_TOKENS = 2.0;            // Max burst of 2
};
```

### Transaction Relay

Per-peer transaction relay is rate-limited:

```cpp
struct TxRateLimiter {
    static constexpr double MAX_TX_PER_SECOND = 7.0;
    static constexpr size_t BUCKET_SIZE = 10;  // Max burst
};
```

## Orphan Transaction Security

### Per-Parent Limit

Maximum 20 orphans waiting for same parent:

```cpp
constexpr size_t MAX_ORPHANS_PER_PARENT = 20;

if (parentSet.size() >= MAX_ORPHANS_PER_PARENT) {
    // Evict oldest orphan for this parent
    uint256 evictTxid = *parentSet.begin();
    m_orphanTxs.erase(evictTxid);
}
```

### Forced Eviction

When orphan pool is full, forced random eviction occurs:

```cpp
while (m_orphanTxs.size() >= MAX_ORPHAN_TXS && !m_orphanTxs.empty()) {
    auto evictIt = m_orphanTxs.begin();
    // Remove from parent index
    // Remove from main pool
    m_orphanTxs.erase(evictIt);
}
```

### Iterative Processing

Orphan chains are processed iteratively (not recursively):

```cpp
constexpr size_t MAX_ORPHAN_TX_CHAIN_DEPTH = 100;
std::vector<uint256> workQueue;

while (!workQueue.empty() && processed < MAX_ORPHAN_TX_CHAIN_DEPTH) {
    // Process orphans iteratively
}
```

## Misbehavior Scoring

Peers accumulate misbehavior points. At 100 points, the peer is disconnected:

| Penalty | Points | Usage |
|---------|--------|-------|
| `PENALTY_MALFORMED_MESSAGE` | 20 | Unparseable messages |
| `PENALTY_INVALID_DATA` | 20 | Invalid blocks/tx/headers |
| `PENALTY_PROTOCOL_VIOLATION` | 10 | Breaking protocol rules |
| `PENALTY_RATE_LIMIT` | 10 | Exceeding rate limits |
| `PENALTY_DUPLICATE_DATA` | 10 | Sending duplicates |
| `PENALTY_SUSPICIOUS` | 5 | Unusual but not malicious |
| `PENALTY_UNSOLICITED` | 5 | Unsolicited responses |
| `PENALTY_WRONG_NONCE` | 2 | Ping/pong nonce mismatch |
| `PENALTY_MINOR` | 1 | Minor infractions |

**Examples:**
- 5 malformed messages = disconnect (5 x 20 = 100)
- 10 protocol violations = disconnect (10 x 10 = 100)

## Reorg Protection

### Fork Protection

```cpp
consensus::ForkProtectionConfig config;
config.max_reorg_depth = 100;      // Max blocks to reorg
config.warning_reorg_depth = 6;    // Warning threshold
config.finality_depth = 100;       // Finality depth
config.enforce_checkpoints = true; // Reject checkpoint violations
```

### Checkpoint Validation

Blocks are validated against hardcoded checkpoints:

```cpp
if (!m_forkProtection.CheckAgainstCheckpoints(hash, height)) {
    // Reject block that conflicts with checkpoint
}
```

### Chain Locking

In emergency situations, chain can be locked:

```cpp
m_forkProtection.LockChain();  // Reject all reorgs
m_forkProtection.UnlockChain();
```

## Message Validation

### Pre-Deserialization

Message counts validated before allocation:

```cpp
// SECURITY: Validate count BEFORE any allocation
if (count > MAX_INV_ITEMS) {
    Misbehaving(peerId, 20);
    return false;
}

// Validate payload has enough bytes
constexpr size_t MIN_INV_SIZE = 36;
if (count > 0 && ss.size() < count * MIN_INV_SIZE) {
    Misbehaving(peerId, 20);
    return false;
}
```

### Block Payload

Block messages validated before deserialization:

```cpp
constexpr size_t MAX_BLOCK_PAYLOAD = 8 * 1024 * 1024;  // 8MB
constexpr uint64_t MAX_BLOCK_TRANSACTIONS = 100000;

if (payload.size() > MAX_BLOCK_PAYLOAD) {
    Misbehaving(peerId, 100);
    return false;
}
```

## See Also

- [P2P Security](P2P_SECURITY.md) - P2P network layer security
- [Architecture](ARCHITECTURE.md) - System architecture
- [Consensus](CONSENSUS.md) - Consensus rules
