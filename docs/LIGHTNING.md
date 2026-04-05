# Lightning Network

INTcoin Lightning Network is a second-layer payment protocol enabling instant, low-fee, quantum-resistant transactions.

## Overview

Lightning enables off-chain payments through a network of bidirectional payment channels. Payments are routed through multiple hops using Hash Time-Locked Contracts (HTLCs).

**Key Features:**
- Sub-second payment confirmation
- Minimal routing fees (< 0.1 INT typical)
- Millions of transactions per second
- Privacy-preserving onion routing
- Post-quantum security (ML-DSA-87 signatures)

## Implementation Status

The INTcoin Lightning Network implementation includes the following completed components:

### Core Components (Complete)
- **Channel State Machine** - Full BOLT#2 compliant channel lifecycle
- **HTLC Management** - Add, fulfill, fail HTLCs with proper state tracking
- **Commitment Transactions** - Dilithium5-signed commitment tx building
- **Invoice Protocol** - BOLT#11 invoice encoding/decoding with `int`/`tint` prefixes
- **Onion Routing** - Post-quantum onion packet construction and processing
- **Gossip Sync** - Network graph synchronization

### Channel Management (Complete)
- **Channel Reestablishment** - BOLT#2 data loss protection with retransmission
  - Retransmit `commitment_signed` when needed
  - Retransmit `revoke_and_ack` when needed
  - Data loss detection and recovery
- **Error Handling** - Force-close channels on protocol errors
- **Funding Confirmation** - Transition to NORMAL state after sufficient depth

### Payment Routing (Complete)
- **Pathfinding** - Dijkstra-based routing with fee/capacity scoring
- **Mission Control** - Track payment failures for routing feedback
  - Record channel/node failures from onion errors
  - Deprioritize problematic paths for future payments
- **Multi-Path Payments** - Split payments across multiple routes

### Chain Monitoring (Complete)
- **Breach Detection** - Monitor for revoked commitment broadcasts
  - Real-time mempool monitoring for early breach detection
  - Automatic penalty transaction building and broadcast
- **Deadline Tracking** - HTLC timeout and success deadlines
  - Urgency levels: LOW (>144 blocks), MEDIUM (36-144), HIGH (6-36), CRITICAL (<6)
  - Automatic sweep scheduling for critical deadlines via SweepManager
  - Automatic broadcast of pending sweep transactions
  - Automatic fee bumping (URGENT target) for stuck sweeps approaching deadline
  - Early warning logging for HIGH urgency deadlines
  - Warning events for missed deadlines
- **Fee Bumping** - CPFP via anchor outputs for stuck transactions

### Watchtower Integration (Complete)
- **Client Mode** - Delegate breach monitoring to external watchtowers
- **State Encryption** - Encrypted state updates for privacy

### In Progress
- Qt wallet GUI integration
- BOLT#12 offers (partially implemented)
- Splicing (channel resizing)

## Architecture

```
┌─────────────────────────────────────────────────────────────────┐
│                     Lightning Architecture                       │
├─────────────────────────────────────────────────────────────────┤
│                                                                  │
│  ┌─────────────────────────────────────────────────────────┐   │
│  │                    Lightning Node                        │   │
│  │  ┌───────────┐  ┌───────────┐  ┌───────────┐           │   │
│  │  │  Channel  │  │   HTLC    │  │  Invoice  │           │   │
│  │  │  Manager  │  │  Manager  │  │  Manager  │           │   │
│  │  └───────────┘  └───────────┘  └───────────┘           │   │
│  │  ┌───────────┐  ┌───────────┐  ┌───────────┐           │   │
│  │  │  Router   │  │  Gossip   │  │ Watchtower│           │   │
│  │  │           │  │   Sync    │  │  Client   │           │   │
│  │  └───────────┘  └───────────┘  └───────────┘           │   │
│  └─────────────────────────────────────────────────────────┘   │
│                              │                                   │
│                              ▼                                   │
│  ┌─────────────────────────────────────────────────────────┐   │
│  │                   INTcoin Node (Layer 1)                 │   │
│  │  ┌───────────┐  ┌───────────┐  ┌───────────┐           │   │
│  │  │ Blockchain│  │  Mempool  │  │  Wallet   │           │   │
│  │  └───────────┘  └───────────┘  └───────────┘           │   │
│  └─────────────────────────────────────────────────────────┘   │
│                                                                  │
└─────────────────────────────────────────────────────────────────┘
```

## Source Modules

| Module | Location | Description |
|--------|----------|-------------|
| Channel | `src/lightning/channel.h` | Channel state machine |
| HTLC | `src/lightning/htlc.h` | HTLC management |
| Commitment | `src/lightning/commitment.h` | Commitment transactions |
| Invoice | `src/lightning/invoice.h` | Invoice encoding/decoding |
| Router | `src/lightning/router.h` | Pathfinding |
| Node | `src/lightning/node.h` | Lightning node management |
| Peer | `src/lightning/peer.h` | Peer connections |
| Messages | `src/lightning/messages.h` | Protocol messages |
| Onion | `src/lightning/onion.h` | Onion routing |
| Watchtower | `src/lightning/watchtower.h` | Breach protection |
| Gossip | `src/lightning/gossipsync.h` | Network gossip |
| Chain Monitor | `src/lightning/chainmonitor.h` | On-chain monitoring |
| DNS Bootstrap | `src/lightning/dnsbootstrap.h` | Node discovery |
| Offers | `src/lightning/offers.h` | BOLT 12 offers |
| Channel DB | `src/lightning/channeldb.h` | Channel persistence |
| Channel Manager | `src/lightning/channel_manager.h` | Integrated channel operations |
| Breach Detection | `src/lightning/breach_detection.h` | Revoked commitment detection |
| Channel Reestablish | `src/lightning/channel_reestablish.h` | Connection recovery |
| Interactive TX | `src/lightning/interactive_tx.h` | Dual-funded channels and splicing |
| Route Blinding | `src/lightning/route_blinding.h` | Blinded path construction |

## Blinded Paths (BOLT#12)

Blinded paths provide sender anonymity by hiding the final hops of a route. For post-quantum security, INTcoin uses compact 32-byte blinded identifiers instead of full Dilithium public keys (2592 bytes).

### Blinded Node Identifiers

```cpp
// Blinded ID computation (32 bytes instead of 2592-byte Dilithium pubkey)
blinded_id = SHA3-256(shared_secret || SHA3-256(node_pubkey))
```

This approach:
- Is compact and efficient for onion routing
- Is deterministic (same inputs produce same output)
- Is unlinkable to node_pubkey without shared_secret
- Can be verified by the receiving node

### Blinded Hop Structure

```cpp
struct BlindedHop {
    std::array<uint8_t, 32> blinded_node_id;  // Compact blinded identifier
    std::vector<uint8_t> encrypted_recipient_data;
};
```

## Splicing

Splicing allows resizing channels without closing them. The implementation uses interactive transaction construction (dual-funding protocol) with wallet integration for input signing.

### Input Signing Callback

For splice transactions, non-funding inputs are signed via a wallet callback:

```cpp
// Callback to sign splice inputs with wallet keys
using InputSigningCallback = std::function<InputSigningResult(
    const CTransaction& tx,
    size_t input_index,
    const COutPoint& prevout,
    CAmount amount)>;

// Configure the signer
channel.SetSpliceInputSigner([&wallet](auto& tx, auto idx, auto& prevout, auto amount) {
    return wallet.SignInput(tx, idx, prevout, amount);
});
```

## Chain Monitor

The chain monitor (`src/lightning/chainmonitor.h`) handles all on-chain Lightning operations per BOLT#5:

### Deadline Tracking

```cpp
enum class DeadlineType {
    HTLC_TIMEOUT,           // Must claim before CLTV expires
    HTLC_SUCCESS,           // Should claim ASAP with preimage
    COMMITMENT_BROADCAST,   // Force-close commitment must be broadcast
    PENALTY_CLAIM,          // Penalty transaction for breach
    ANCHOR_SPEND,           // CPFP anchor output
    DELAYED_OUTPUT,         // CSV-locked output from commitment
    REVOKED_OUTPUT          // Output from revoked commitment
};

enum class DeadlineUrgency {
    LOW,        // >144 blocks remaining (24+ hours)
    MEDIUM,     // 36-144 blocks (6-24 hours)
    HIGH,       // 6-36 blocks (1-6 hours)
    CRITICAL    // <6 blocks (<1 hour) - triggers automatic sweep & fee bumping
};
```

### Automatic Sweep Broadcasting

The `DeadlineLoop` (runs every 10 seconds) automatically handles critical deadlines:

1. **Sweep scheduling** — When a deadline reaches CRITICAL urgency, a sweep is scheduled via `SweepManager` (deduplicated to prevent double-scheduling)
2. **Auto-broadcast** — Pending sweeps with built transactions are automatically broadcast
3. **Fee bumping** — Already-broadcast sweeps that haven't confirmed get fee-bumped using URGENT or HIGH_PRIORITY fee targets
4. **Early warnings** — HIGH urgency deadlines (6-36 blocks) are logged as warnings

```cpp
// Configure automatic sweeps during node initialization
chainMonitor.SetSweepManager(&sweepManager);
chainMonitor.SetSweepDestination(walletScript);
chainMonitor.SetBroadcastCallback([&](const CTransaction& tx) {
    return node.BroadcastTransaction(tx);
});
```

### Fee Bumping

The chain monitor automatically bumps fees for time-sensitive transactions:

```cpp
// Fee bump strategies
enum class FeeBumpStrategy {
    NONE,           // No fee bumping needed
    CPFP_ANCHOR,    // Child-pays-for-parent via anchor output (default)
    RBF,            // Replace-by-fee if supported
    CPFP_OUTPUT     // CPFP via any spendable output
};

// Critical deadlines trigger automatic CPFP
if (urgency == DeadlineUrgency::CRITICAL) {
    auto bump = chainMonitor.RequestFeeBump(txid, FeeTarget::URGENT);
    // Broadcasts CPFP transaction via anchor output
}
```

### Breach Detection

```cpp
// Detected when revoked commitment is broadcast
struct DetectedBreach {
    ChannelId channel_id;
    uint64_t commitment_number;
    uint256 breaching_txid;
    CAmount recoverable_amount;
    std::vector<uint32_t> claimable_outputs;
    uint256 per_commitment_secret;  // For penalty tx signing
};

// Mempool monitoring for early detection
auto breach = breachDetector.ProcessMempoolTx(tx);
if (breach) {
    // Build and broadcast penalty immediately
    auto penaltyTx = breachDetector.BuildPenaltyTx(*breach, tx, script, 50000);
    broadcast(penaltyTx);
}
```

## Channel Manager

The integrated channel manager (`src/lightning/channel_manager.h`) coordinates all channel operations:

### Channel Reestablishment

Per BOLT#2, when reconnecting to a peer:

```cpp
// Process peer's channel_reestablish message
ReestablishActions actions;
auto result = ChannelReestablisher::ProcessReestablish(channel, remote_data, actions);

// Handle retransmission needs
if (actions.retransmit_commitment_signed) {
    // Retransmit our last commitment_signed
    sendMessage(peer, CommitmentSignedMessage{...});
}
if (actions.retransmit_revoke_and_ack) {
    // Retransmit our last revoke_and_ack
    sendMessage(peer, RevokeAndAckMessage{...});
}
```

### Payment Secret Validation

For received HTLCs on the final hop:

```cpp
// Decode onion and validate payment secret
if (hopPayload.IsFinalHop() && hopPayload.payment_secret.has_value()) {
    if (hopPayload.payment_secret.value() != expectedSecret) {
        return ChannelResult::INVALID_HTLC;
    }
}
```

## Terminology

INTcoin Lightning uses specific terminology:

| Term | Description |
|------|-------------|
| **INT** | Base currency unit (1 INT = 10,000 base units) |
| **Base Unit** | Smallest on-chain unit (0.0001 INT) |
| **Mint** | Milli-INT, Lightning precision (1 INT = 10,000,000 mint) |
| **Channel** | Bidirectional payment channel |
| **HTLC** | Hash Time-Locked Contract |
| **Commitment** | Off-chain transaction representing channel state |

## Key Differences from Bitcoin Lightning

### Post-Quantum Cryptography

INTcoin Lightning uses ML-DSA-87 (Dilithium5):

| Component | Size |
|-----------|------|
| Node ID (pubkey) | 2,592 bytes |
| Signature | 4,627 bytes |
| Commitment tx | ~10 KB (with HTLCs) |

### Monetary Units

- **Mint** instead of millisatoshi (msat)
- **Base units** instead of satoshi
- 1 INT = 10,000,000 mint = 10,000 base units

### Invoice Prefixes

| Network | Prefix |
|---------|--------|
| Mainnet | `int` |
| Testnet | `tint` |
| Signet | `sint` |
| Regtest | `rint` |

## Channel Lifecycle

```cpp
enum class ChannelState {
    NONE,                    // Initial
    INIT_SENT,              // open_channel sent
    INIT_RECEIVED,          // open_channel received
    ACCEPT_SENT,            // accept_channel sent
    ACCEPT_RECEIVED,        // accept_channel received
    FUNDING_CREATED,        // Funding tx created
    FUNDING_SIGNED,         // Both signed funding
    AWAITING_FUNDING_DEPTH, // Waiting confirmations
    NORMAL,                 // Operational
    SHUTDOWN_SENT,          // Closing initiated
    SHUTDOWN_RECEIVED,      // Peer closing
    CLOSING_NEGOTIATION,    // Negotiating close
    CLOSING_SIGNED,         // Close tx signed
    CLOSED,                 // Cooperative close
    FORCE_CLOSED,           // Unilateral close
    BREACHED,               // Revoked state detected
    ABANDONED               // Channel abandoned
};
```

## HTLC Operations

```cpp
// HTLC structure
struct HTLC {
    uint64_t id;
    HtlcDirection direction;  // OFFERED or RECEIVED
    HtlcState state;
    CAmount amount_mint;
    uint256 payment_hash;
    uint32_t cltv_expiry;
    std::optional<uint256> preimage;
};

// HTLC states
enum class HtlcState {
    LOCAL_PROPOSED,
    REMOTE_PROPOSED,
    COMMITTED,
    FULFILLED_LOCAL,
    FULFILLED_REMOTE,
    FAILED_LOCAL,
    FAILED_REMOTE,
    FINALIZED
};
```

## Development Guide

### Adding Lightning RPC Methods

```cpp
// 1. Declare in lightning/node.h
util::Result<QString> GetNewAddress(const QString& label);

// 2. Register in rpc/lightning_rpc.cpp
server.RegisterMethod({
    "lightning.createinvoice",
    "Create a Lightning invoice",
    {"amount_mint", "description", "expiry"},
    true,  // requires_wallet
    [&node](const JSONValue& params) {
        return node.CreateInvoice(
            params[0].GetInt64(),
            params[1].GetString(),
            params[2].GetInt()
        );
    }
});

// 3. Add test in test/lightning_rpc_tests.cpp
```

### Adding Protocol Messages

```cpp
// 1. Define in lightning/messages.h
struct UpdateAddHtlc {
    uint256 channel_id;
    uint64_t id;
    uint64_t amount_mint;
    uint256 payment_hash;
    uint32_t cltv_expiry;
    std::vector<uint8_t> onion_routing_packet;

    SERIALIZE_METHODS(UpdateAddHtlc, obj) {
        READWRITE(obj.channel_id, obj.id, obj.amount_mint,
                  obj.payment_hash, obj.cltv_expiry,
                  obj.onion_routing_packet);
    }
};

// 2. Handle in lightning/peer.cpp
void Peer::HandleUpdateAddHtlc(const UpdateAddHtlc& msg);
```

### Testing Lightning

```bash
# Run Lightning tests
./bin/test_intcoin --run_test=lightning_tests

# Specific test
./bin/test_intcoin --run_test=lightning_tests/channel_open_test

# Note: Lightning functional tests are planned but not yet implemented
```

## Configuration

```ini
# Enable Lightning
lightning=1

# Node identity
lightning.alias=DevNode
lightning.color=00d4ff

# Network
lightning.listen=1
lightning.port=2216

# Channels
lightning.minchansize=100000      # 10 INT min
lightning.maxchansize=10000000000 # 1M INT max
lightning.toselfdelay=144         # ~1 day CSV

# Fees
lightning.basefee=1000            # 0.1 INT base
lightning.feerate=1               # 0.0001% proportional

# Debug
lightning.debug=channel,htlc,routing
```

## IIP Specifications

| IIP | Title |
|-----|-------|
| [IIP-500](iip/iip-0500.md) | Lightning Network Overview |
| [IIP-501](iip/iip-0501.md) | Lightning Channels |
| [IIP-502](iip/iip-0502.md) | HTLC Operations |
| [IIP-503](iip/iip-0503.md) | Invoices and Payments |
| [IIP-504](iip/iip-0504.md) | Routing |
| [IIP-505](iip/iip-0505.md) | Watchtowers |
| [IIP-199](iip/iip-0199.md) | Hash Time-Locked Contracts |
| [IIP-403](iip/iip-0403.md) | Key Derivation |
| [IIP-404](iip/iip-0404.md) | Onion Routing |
| [IIP-405](iip/iip-0405.md) | On-Chain Handling |
| [IIP-407](iip/iip-0407.md) | Gossip Protocol |
| [IIP-411](iip/iip-0411.md) | Invoice Protocol |
| [IIP-412](iip/iip-0412.md) | Offers Protocol |

## User Documentation

- [Getting Started](lightning/getting-started.md) - Quick start guide
- [Configuration](lightning/configuration.md) - Full config reference
- [RPC Reference](lightning/rpc-reference.md) - RPC commands
- [CLI Reference](lightning/cli-reference.md) - CLI usage
- [Channels](lightning/channels.md) - Channel concepts
- [Payments](lightning/payments.md) - Payment operations
- [Routing](lightning/routing.md) - Network routing
- [Watchtowers](lightning/watchtowers.md) - Breach protection
- [Backup & Recovery](lightning/backup-recovery.md) - Securing funds

## Network Ports

| Network | Base Layer | Lightning |
|---------|------------|-----------|
| Mainnet | 2210 | 2216 |
| Testnet | 12210 | 12216 |
| Signet | 22210 | 22216 |
| Regtest | 32210 | 32216 |

## See Also

- [Architecture](ARCHITECTURE.md) - System architecture
- [Wallet](WALLET.md) - Wallet integration
- [RPC](RPC.md) - Base RPC reference
- [Consensus](CONSENSUS.md) - On-chain rules
