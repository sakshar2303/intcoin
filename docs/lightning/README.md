# INTcoin Lightning Network

The Lightning Network is a second-layer payment protocol for INTcoin enabling instant, low-fee transactions with quantum-resistant security.

## Overview

Lightning enables:

- **Instant Payments**: Sub-second confirmation
- **Low Fees**: Minimal routing fees (< 0.1 INT typical)
- **High Throughput**: Millions of transactions per second
- **Privacy**: Only channel opens/closes appear on-chain
- **Quantum Resistance**: ML-DSA-87 (Dilithium5) signatures

## Documentation

### Getting Started

- [Quick Start Guide](getting-started.md) - Set up your first Lightning node
- [Configuration](configuration.md) - Node configuration options
- [CLI Reference](cli-reference.md) - Command-line interface

### Concepts

- [Channels](channels.md) - Understanding payment channels
- [Payments](payments.md) - Sending and receiving payments
- [Invoices](invoices.md) - Creating and paying invoices
- [Routing](routing.md) - How payments find their path

### Operations

- [Node Management](node-management.md) - Running a Lightning node
- [Channel Management](channel-management.md) - Opening and closing channels
- [Watchtowers](watchtowers.md) - Protecting channels when offline
- [Backup & Recovery](backup-recovery.md) - Securing your funds

### RPC Reference

- [RPC Commands](rpc-reference.md) - Full RPC API documentation

### Development

- [Developer Guide](developer-guide.md) - Building Lightning applications

### Specifications

- [IIP-500](../iip/iip-0500.md) - Lightning Network Overview
- [IIP-501](../iip/iip-0501.md) - Lightning Channels
- [IIP-502](../iip/iip-0502.md) - HTLC Operations
- [IIP-503](../iip/iip-0503.md) - Invoices and Payments
- [IIP-504](../iip/iip-0504.md) - Routing
- [IIP-505](../iip/iip-0505.md) - Watchtowers

### Protocol Details

- [IIP-403](../iip/iip-0403.md) - Lightning Key Derivation
- [IIP-404](../iip/iip-0404.md) - Onion Routing
- [IIP-405](../iip/iip-0405.md) - On-Chain Transaction Handling
- [IIP-407](../iip/iip-0407.md) - Gossip Protocol
- [IIP-410](../iip/iip-0410.md) - DNS Node Discovery
- [IIP-411](../iip/iip-0411.md) - Invoice Protocol
- [IIP-412](../iip/iip-0412.md) - Offers Protocol (BOLT #12)
- [IIP-413](../iip/iip-0413.md) - Channel Reestablishment
- [IIP-414](../iip/iip-0414.md) - Post-Quantum Route Blinding
- [IIP-415](../iip/iip-0415.md) - Channel Splicing
- [IIP-416](../iip/iip-0416.md) - Dual-Funding
- [IIP-417](../iip/iip-0417.md) - Zero-Conf Channels and SCID Aliases
- [IIP-418](../iip/iip-0418.md) - Trampoline Routing
- [IIP-419](../iip/iip-0419.md) - Payment Metadata

## Terminology

| Term | Definition |
|------|------------|
| **INT** | Base currency unit (1 INT = 10,000 base units) |
| **Base Unit** | Smallest on-chain unit (0.0001 INT) |
| **Mint** | Milli-INT, Lightning's precision unit (1 INT = 10,000,000 mint) |
| **Channel** | Bidirectional payment channel between two nodes |
| **HTLC** | Hash Time-Locked Contract for conditional payments |
| **Invoice** | Payment request with amount, description, and payment hash |

## Quick Example

```bash
# Start Lightning node
intcoind -lightning

# Create an invoice for 10 INT
intcoin-cli lightning createinvoice 100000000 "Payment for coffee"

# Pay an invoice
intcoin-cli lightning payinvoice "int100m1p..."

# Check channel balance
intcoin-cli lightning listchannels
```

## Network Ports

| Network | P2P Port | Lightning Port |
|---------|----------|----------------|
| Mainnet | 2210 | 2216 |
| Testnet | 12210 | 12216 |
| Signet | 22210 | 22216 |
| Regtest | 32210 | 32216 |

## Resources

- [INTcoin Website](https://international-coin.org)
- [Discord](https://discord.gg/Y7dX4Ps2Ha)
- [GitHub](https://github.com/INT-devs/intcoin)
