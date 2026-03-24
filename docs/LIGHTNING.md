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

# Integration tests
./tests/functional/lightning_channel.py
./tests/functional/lightning_payment.py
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
lightning.port=9735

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
| Mainnet | 2210 | 9735 |
| Testnet | 12210 | 19735 |
| Signet | 22210 | 29735 |
| Regtest | 32210 | 39735 |

## See Also

- [Architecture](ARCHITECTURE.md) - System architecture
- [Wallet](WALLET.md) - Wallet integration
- [RPC](RPC.md) - Base RPC reference
- [Consensus](CONSENSUS.md) - On-chain rules
