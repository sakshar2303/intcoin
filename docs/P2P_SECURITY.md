# P2P Network Security

This document describes the security mechanisms in INTcoin's P2P network layer, including DoS protections, rate limiting, and misbehavior handling.

## Overview

The P2P layer implements multiple defense mechanisms to protect against:
- Denial of Service (DoS) attacks
- Resource exhaustion
- Protocol abuse
- Eclipse attacks
- Memory exhaustion
- Integer overflow exploits

## Misbehavior Scoring System

Peers are tracked with a cumulative misbehavior score. When the score reaches 100, the peer is disconnected and banned.

### Penalty Constants

| Constant | Value | Usage |
|----------|-------|-------|
| `PENALTY_MALFORMED_MESSAGE` | 20 | Unparseable/corrupted messages |
| `PENALTY_INVALID_DATA` | 20 | Invalid blocks/transactions/headers |
| `PENALTY_PROTOCOL_VIOLATION` | 10 | Breaking protocol rules |
| `PENALTY_RATE_LIMIT` | 10 | Exceeding rate limits |
| `PENALTY_DUPLICATE_DATA` | 10 | Sending duplicate data |
| `PENALTY_SUSPICIOUS` | 5 | Unusual but not clearly malicious |
| `PENALTY_UNSOLICITED` | 5 | Unsolicited response messages |
| `PENALTY_WRONG_NONCE` | 2 | Ping/pong nonce mismatch |
| `PENALTY_MINOR` | 1 | Minor infractions (accumulate) |

**Examples:**
- 5 malformed messages = disconnect (5 x 20 = 100)
- 10 protocol violations = disconnect (10 x 10 = 100)
- 100 minor infractions = disconnect (100 x 1 = 100)

## Rate Limiting

### GETADDR Token Bucket

Prevents address scraping attacks by limiting GETADDR requests per peer.

```cpp
struct AddrRateLimiter {
    static constexpr double REFILL_RATE = 1.0 / 1200.0;  // 1 token per 20 min
    static constexpr double MAX_TOKENS = 2.0;            // Max burst of 2

    bool TryConsume();  // Returns false if rate limited
};
```

- Each peer can send 2 GETADDR requests immediately (burst)
- Tokens refill at 1 per 20 minutes
- Exceeding limit: +10 misbehavior points

### Message Size Limits

| Limit | Value | Purpose |
|-------|-------|---------|
| `MAX_INV_ITEMS` | 50,000 | Max items in INV/GETDATA |
| `MAX_HEADERS_RESULTS` | 2,000 | Max headers per message |
| `MAX_ADDR_TO_SEND` | 1,000 | Max addresses in ADDR |
| `MAX_LOCATOR_SIZE` | 100 | Max hashes in locator |
| `MAX_BLOCKTXN_RESPONSE_SIZE` | 4 MB | Max BLOCKTXN response |

## Memory Protection

### Bloom Filter Validation (BIP 37)

Before loading a bloom filter, the payload is validated:

1. **CompactSize pre-validation**: Check encoded size before allocation
2. **Maximum size enforcement**: 36 KB max filter size
3. **Hash function limit**: Max 50 hash functions

This prevents memory exhaustion from malicious FILTERLOAD messages.

### Orphan Pool Limits

| Limit | Value | Purpose |
|-------|-------|---------|
| `MAX_ORPHAN_TXS` | 100 | Max orphan transactions |
| `ORPHAN_TX_EXPIRE_TIME` | 10 min | Orphan expiration |
| `MAX_ORPHAN_CHAIN_DEPTH` | 100 | Max recursive processing |

**Forced Eviction:** When the orphan pool is full, random eviction occurs to prevent permanent deadlock from non-expiring orphans.

### Recursion Depth Limits

Block and transaction orphan processing uses iterative algorithms instead of recursion to prevent stack overflow from deep orphan chains:

```cpp
// Iterative orphan processing prevents stack overflow
std::vector<uint256> workQueue;
constexpr size_t MAX_ORPHAN_CHAIN_DEPTH = 100;

while (!workQueue.empty() && processed < MAX_ORPHAN_CHAIN_DEPTH) {
    // Process orphans iteratively
}
```

## Integer Overflow Protection

### Fee Filter Validation (BIP 133)

Fee rates are bounded to prevent overflow in fee calculations:

```cpp
// max_safe_rate = INT64_MAX / MAX_STANDARD_TX_SIZE
constexpr int64_t MAX_FEE_RATE = std::numeric_limits<int64_t>::max() / 400000;

if (minFeeRate < 0 || minFeeRate > MAX_FEE_RATE) {
    Misbehaving(peerId, 10);
}
```

This ensures `fee = rate * tx_size / 1000` never overflows.

## Protocol Validation

### ADDR Message Validation

Each address in ADDR messages is validated:
- Minimum/maximum size bounds per address
- Port != 0 check
- Bytes consumed tracking

### Locator Validation

Block locators (GETHEADERS/GETBLOCKS) are validated:
- No duplicate hashes (penalized)
- Null hashes skipped
- Maximum 100 entries

### INV Type Validation

Unknown INV types (beyond MSG_TX, MSG_BLOCK, MSG_FILTERED_BLOCK) trigger penalties:
- Small penalty per unknown type
- Prevents probing for future protocol features

### Ping/Pong Nonce Tracking

Pong responses must match the nonce of a pending ping:

```cpp
if (!state.fPingQueued) {
    Misbehaving(peerId, 5);  // Unsolicited pong
}
if (nonce != state.nPingNonceSent) {
    Misbehaving(peerId, 2);  // Wrong nonce
}
```

## Unsupported Feature Rejection

### BIP 157/158 Compact Filters

Since INTcoin doesn't advertise `NODE_COMPACT_FILTERS`, requests for compact filters are penalized:

```cpp
// We don't advertise NODE_COMPACT_FILTERS
// Receiving requests indicates buggy or probing peer
Misbehaving(peerId, 1);  // Minor penalty per request
```

## Thread Safety

### Bloom Filter Const Correctness

The bloom filter provides thread-safe relevance checking:

```cpp
// IsRelevant() is const - no filter modification
bool IsRelevant(const CTransaction& tx) const;

// IsRelevantAndUpdate() modifies filter (requires lock)
bool IsRelevantAndUpdate(const CTransaction& tx);
```

Use `IsRelevant()` for relay filtering where thread-safety is needed.

## Compact Block Response Limiting

GETBLOCKTXN responses are bounded to prevent memory exhaustion:

```cpp
constexpr size_t MAX_BLOCKTXN_RESPONSE_SIZE = 4 * 1024 * 1024;  // 4MB

// Stop adding transactions if response would exceed limit
if (totalSize + txSize > MAX_BLOCKTXN_RESPONSE_SIZE) {
    break;
}
```

### Per-Peer Compact Block Limit

Each peer is limited to 2 concurrent compact block reconstructions:

```cpp
// In PeerState
static constexpr size_t MAX_CMPCT_PER_PEER = 2;
```

This prevents a single peer from reserving all reconstruction slots.

## Pre-Deserialization Validation

### INV/GETDATA Message Validation

Before allocating vectors for INV items:

1. Validate count against MAX_INV_ITEMS (50,000)
2. Validate payload size (count * 36 bytes minimum per CInv)
3. Use `reserve()` instead of `resize()` for safer allocation

### Block Message Validation

Before deserializing block messages:

1. Reject payloads > 8MB
2. Peek at CompactSize-encoded transaction count
3. Reject if count > 100,000 transactions

```cpp
constexpr size_t MAX_BLOCK_PAYLOAD = 8 * 1024 * 1024;
constexpr uint64_t MAX_BLOCK_TRANSACTIONS = 100000;
```

## Inbound Address Rate Limiting

Incoming ADDR messages are rate-limited per peer:

```cpp
// In PeerState
std::chrono::steady_clock::time_point lastAddrReset;
size_t nAddrsReceivedThisMinute{0};
static constexpr size_t MAX_ADDRS_PER_MINUTE = 1000;
```

Resets every minute. Exceeding limit applies misbehavior penalty.

## Orphan Transaction Limits

### Per-Parent Orphan Limit

Maximum 20 orphan transactions waiting for the same parent:

```cpp
constexpr size_t MAX_ORPHANS_PER_PARENT = 20;
```

When exceeded, oldest orphan for that parent is evicted.

### Iterative Orphan Processing

Block and transaction orphan chains are processed iteratively (not recursively) to prevent stack overflow:

```cpp
constexpr size_t MAX_ORPHAN_CHAIN_DEPTH = 100;
std::vector<uint256> workQueue;

while (!workQueue.empty() && processed < MAX_ORPHAN_CHAIN_DEPTH) {
    // Process orphans iteratively
}
```

## Merkle Block Validation

### Height Limit

Merkle tree height is bounded to prevent integer overflow:

```cpp
constexpr size_t MAX_MERKLE_TRANSACTIONS = 100000;
constexpr int MAX_MERKLE_HEIGHT = 20;
```

### Root Verification

`ExtractMatches()` verifies computed merkle root matches header:

```cpp
if (root != header.hashMerkleRoot) {
    vMatch.clear();
    return uint256();  // Invalid proof
}
```

## Headers Presync Limits

During IBD presync, memory is bounded:

```cpp
constexpr size_t MAX_PRESYNC_HEADERS = 10000;  // ~800KB
```

Headers exceeding this limit return `MEMORY_LIMIT` result.

## Socket Buffer Safety

Socket read buffers use thread-local heap allocation instead of stack:

```cpp
// Prevents stack overflow from concurrent reads
static thread_local std::vector<uint8_t> buffer(65536);
```

## Lock Ordering

To prevent deadlocks, locks are acquired in consistent order:

1. `m_relayMutex` - Transaction/block relay sets
2. `m_peersMutex` - Peer state map
3. `m_cmpctMutex` - Compact block reconstruction
4. `m_orphanMutex` - Orphan pools

Never acquire `m_relayMutex` while holding `m_peersMutex`.

## See Also

- [P2P Network](P2P_NETWORK.md) - Main P2P documentation
- [Architecture](ARCHITECTURE.md) - System architecture
- [Consensus](CONSENSUS.md) - Consensus rules
