# Transaction Relay and Request Tracking

**Version**: 1.5.18
**Last Updated**: March 16, 2026

This document describes INTcoin's transaction relay system, including anti-censorship mechanisms, peer selection algorithms, and the transaction request tracker.

---

## Table of Contents

- [Overview](#overview)
- [Anti-Censorship Design](#anti-censorship-design)
- [Transaction Announcement](#transaction-announcement)
- [Request Tracking State Machine](#request-tracking-state-machine)
- [Peer Selection Algorithm](#peer-selection-algorithm)
- [Orphan Transaction Handling](#orphan-transaction-handling)
- [Configuration Options](#configuration-options)
- [Security Considerations](#security-considerations)

---

## Overview

Transaction relay is the process by which unconfirmed transactions propagate across the INTcoin network. A well-designed relay system must:

- **Propagate quickly**: Transactions reach miners promptly
- **Resist censorship**: No single peer can block transactions
- **Minimize bandwidth**: Avoid redundant data transfer
- **Prevent DoS**: Rate limit requests and track abusive peers

---

## Anti-Censorship Design

### The Problem

A malicious peer could:
1. Announce a transaction (INV message)
2. Never send the actual data when requested
3. Other peers don't know to announce it (they think we have it)
4. Transaction is effectively censored

### Multi-Peer Request Strategy

INTcoin requests transactions from multiple peers with randomized delays:

```
Peer A announces TX1 at T=0
├─ Request from Peer A at T=0
├─ Request from Peer B at T=2s (backup)
├─ Request from Peer C at T=4s (backup)
└─ First response wins, others canceled
```

This ensures:
- No single peer can block a transaction
- Faster peers are preferred over time
- Bandwidth overhead is minimal (usually first request succeeds)

### Randomized Request Delays

Request times are randomized to prevent timing analysis:

```cpp
// Base delay + random jitter
int64_t GetRequestDelay(bool isPreferred) {
    int64_t base = isPreferred ? 0 : NONPREF_PEER_TX_DELAY;
    int64_t jitter = GetRand(MAX_GETDATA_RANDOM_DELAY);
    return base + jitter;
}
```

| Peer Type | Base Delay | Jitter |
|-----------|------------|--------|
| Preferred (outbound) | 0s | 0-2s |
| Non-preferred (inbound) | 2s | 0-2s |

---

## Transaction Announcement

### INV Message Flow

```
┌─────────┐         ┌─────────┐
│  Peer   │         │  Node   │
└────┬────┘         └────┬────┘
     │    INV(TX1)       │
     │──────────────────>│
     │                   │ Record announcement
     │                   │ Schedule request
     │   GETDATA(TX1)    │
     │<──────────────────│
     │      TX(TX1)      │
     │──────────────────>│
     │                   │ Validate and relay
```

### Announcement Tracking

For each announced transaction, the node tracks:

```cpp
struct TxAnnouncement {
    uint256 txid;           // Transaction hash
    NodeId peer;            // Announcing peer
    int64_t time;           // Announcement time
    bool isPreferred;       // Outbound peer = preferred
};
```

### Preferred vs Non-Preferred Peers

| Peer Type | Request Priority | Rationale |
|-----------|------------------|-----------|
| Outbound (we connected) | Preferred | We chose them, more trusted |
| Inbound (they connected) | Non-preferred | Could be attacker |
| Block-relay-only | Not used for TX | Reduce fingerprinting |

---

## Request Tracking State Machine

### States

Each transaction-peer pair has a state:

```
┌──────────────┐
│   UNKNOWN    │ ← Initial state
└──────┬───────┘
       │ Receive INV
       ▼
┌──────────────┐
│  ANNOUNCED   │ ← Peer announced TX
└──────┬───────┘
       │ Request timer expires
       ▼
┌──────────────┐
│  REQUESTED   │ ← GETDATA sent
└──────┬───────┘
       │
       ├─── TX received ──────► COMPLETED
       │
       └─── Timeout ──────────► Request from next peer
```

### State Transitions

```cpp
enum class TxRequestState {
    UNKNOWN,     // No knowledge of this TX from this peer
    ANNOUNCED,   // Peer sent INV, request scheduled
    REQUESTED,   // GETDATA sent, waiting for response
    COMPLETED,   // TX received (from any peer)
    EXPIRED,     // Request timed out
};
```

### Timeouts

| Timeout | Duration | Action |
|---------|----------|--------|
| Request delay | 0-4s | Time before first GETDATA |
| Response timeout | 60s | Time to receive TX after GETDATA |
| Orphan expiry | 20min | Remove orphans waiting for parents |

---

## Peer Selection Algorithm

### Scoring Criteria

When multiple peers announce the same transaction:

```cpp
int CalculatePeerScore(NodeId peer, const TxAnnouncement& ann) {
    int score = 0;

    // Prefer outbound peers
    if (IsOutboundPeer(peer)) score += 100;

    // Prefer peers with faster response history
    score += (100 - GetAverageResponseTime(peer) / 10);

    // Penalize peers with recent failures
    score -= GetRecentFailureCount(peer) * 20;

    // Add randomness to prevent deterministic attacks
    score += GetRand(20);

    return score;
}
```

### Selection Process

1. Collect all peers that announced the transaction
2. Calculate score for each peer
3. Sort by score (descending)
4. Request from top peer immediately
5. Schedule backup requests from next peers with delays

### Adaptive Behavior

The system adapts to peer behavior:

```cpp
// Record successful transaction receipt
void OnTxReceived(NodeId peer, int64_t latency) {
    m_peerLatency[peer].AddSample(latency);
    m_peerSuccesses[peer]++;
}

// Record failed transaction receipt
void OnTxTimeout(NodeId peer) {
    m_peerFailures[peer]++;

    // Reduce preference for this peer
    if (m_peerFailures[peer] > 3) {
        MarkPeerUnreliable(peer);
    }
}
```

---

## Orphan Transaction Handling

### What Are Orphan Transactions?

Orphan transactions reference inputs that don't exist in our UTXO set or mempool. This can happen when:

1. Parent transaction hasn't arrived yet
2. Transaction references unknown outputs
3. Network propagation is out of order

### Orphan Pool

```cpp
class TxOrphanage {
    // Map: txid -> orphan transaction
    std::map<uint256, OrphanTx> m_orphans;

    // Map: outpoint -> txids spending it
    std::map<COutPoint, std::set<uint256>> m_outpoint_to_orphans;

    // Per-peer tracking for DoS protection
    std::map<NodeId, std::set<uint256>> m_peer_orphans;

    // Configuration
    static constexpr size_t MAX_ORPHANS = 100;
    static constexpr int64_t ORPHAN_EXPIRY = 20 * 60;  // 20 minutes
};
```

### Orphan Processing Flow

```
┌─────────────────────────────────────────────────────────────┐
│                  Receive Transaction                         │
├─────────────────────────────────────────────────────────────┤
│  1. Check if TX is valid (signatures, script)               │
│     ├─ Invalid: Reject and penalize peer                    │
│     └─ Valid: Continue                                      │
│  2. Check if inputs exist                                   │
│     ├─ Yes: Add to mempool, check for waiting orphans       │
│     └─ No: Add to orphan pool                               │
│  3. If added to mempool, process orphans that spend outputs │
│     └─ Recursively validate orphans                         │
└─────────────────────────────────────────────────────────────┘
```

### DoS Protection for Orphans

| Limit | Value | Purpose |
|-------|-------|---------|
| Max orphans | 100 | Prevent memory exhaustion |
| Max per peer | 5 | Prevent single peer flooding |
| Expiry time | 20 min | Clear stale orphans |
| Max orphan size | 100 KB | Prevent large orphan attacks |

### Parent Request Protocol

When an orphan is received, request its missing parents:

```cpp
void OnOrphanReceived(const CTransaction& tx, NodeId from) {
    // Store orphan
    AddOrphan(tx, from);

    // Request missing parents from same peer
    for (const auto& input : tx.vin) {
        if (!HaveTransaction(input.prevout.hash)) {
            RequestTransaction(input.prevout.hash, from);
        }
    }
}
```

---

## Configuration Options

### Command Line

```bash
# Maximum orphan transactions
intcoind -maxorphantx=100

# Disable transaction relay (blocks only)
intcoind -blocksonly

# Relay transactions even in blocksonly mode for whitelisted peers
intcoind -blocksonly -whitelist=relay@192.168.1.0/24
```

### Mempool Limits

```cpp
struct MempoolLimits {
    size_t max_size{300 * 1024 * 1024};  // 300 MB
    int64_t expiry_time{336 * 3600};     // 14 days
    size_t max_ancestors{25};
    size_t max_descendants{25};
};
```

---

## Security Considerations

### Eclipse Attack Resistance

If all connected peers are malicious, they could:
- Filter which transactions you see
- Filter which transactions you relay

Protections:
1. **Diverse peer selection**: Connect to multiple networks (IPv4, IPv6, Tor, I2P)
2. **Outbound preference**: We choose outbound peers
3. **Anchor connections**: Maintain persistent trusted connections

### Inventory Flooding

Malicious peers could flood INV messages:

```cpp
// Rate limit INV processing
if (m_txRequestTracker.GetPendingCount(peer) > MAX_PENDING_PER_PEER) {
    return;  // Ignore additional INVs
}
```

### Timing Analysis

Request timing could leak information:

| Attack | Protection |
|--------|------------|
| Determine transaction origin | Randomized relay delays |
| Identify nodes interested in TX | Multiple backup requests |
| Measure mempool contents | Rate-limited responses |

### Transaction Malleability

Third parties could modify transaction IDs:

| Protection | Mechanism |
|------------|-----------|
| Witness segregation | Not applicable (no witness in INTcoin) |
| Signature covers inputs | SIGHASH_ALL by default |
| Unique txids | Dilithium signatures are deterministic |

---

## Implementation Files

- `/src/net/protocol.cpp` - P2P message handling
- `/src/mempool/mempool.cpp` - Transaction storage
- `/src/node/netprocessing.cpp` - Request tracking and relay logic

---

## See Also

- [MEMPOOL.md](MEMPOOL.md) - Mempool management
- [P2P_NETWORK.md](P2P_NETWORK.md) - P2P protocol details
- [P2P_SECURITY.md](P2P_SECURITY.md) - Network security
