# INTcoin Documentation

## Overview

INTcoin is a post-quantum cryptocurrency using:

- **Dilithium5 (ML-DSA-87)** for digital signatures
- **Kyber1024 (ML-KEM-1024)** for key exchange
- **SHA3-256** for hashing
- **RandomX** for ASIC-resistant proof-of-work

## Documentation Index

### Getting Started

- [Quick Start](QUICK_START.md) - Get up and running in 5 minutes
- [Getting Started](GETTING_STARTED.md) - Complete beginner's guide
- [Building from Source](BUILDING.md) - Build instructions for all platforms
- [Linux Installation](INSTALL_LINUX.md) - Ubuntu/Debian/Fedora setup

### User Guides

- [CLI Guide](CLI.md) - Command-line tools reference
- [Mining Guide](MINING.md) - Mining overview and setup
- [Miner Guide](MINER_GUIDE.md) - Standalone miner usage
- [Wallet Guide](WALLET.md) - Wallet features and usage
- [Qt Wallet](QT_WALLET.md) - Desktop GUI wallet
- [Monitoring](MONITORING.md) - Prometheus metrics endpoint

### Lightning Network

- [Lightning Overview](LIGHTNING.md) - Lightning Network architecture
- [Lightning User Guide](lightning/README.md) - Getting started with Lightning
- [Lightning Configuration](lightning/configuration.md) - Node configuration
- [Lightning RPC](lightning/rpc-reference.md) - Lightning RPC commands
- [Lightning Channels](lightning/channels.md) - Payment channels
- [Lightning Payments](lightning/payments.md) - Sending and receiving
- [Lightning Routing](lightning/routing.md) - Network routing
- [Lightning Watchtowers](lightning/watchtowers.md) - Breach protection

### Technical Documentation

- [Architecture](ARCHITECTURE.md) - Codebase structure and design
- [Consensus](CONSENSUS.md) - Consensus rules and validation
- [Cryptography](CRYPTOGRAPHY.md) - Post-quantum crypto implementation
- [P2P Network](P2P_NETWORK.md) - Networking layer details
- [Mempool](MEMPOOL.md) - Transaction mempool design
- [IBD Optimization](IBD_OPTIMIZATION.md) - Initial block download performance
- [Address Encoding](ADDRESS_ENCODING.md) - Address format specification

### Developer Resources

- [Developer Guide](DEVELOPER_GUIDE.md) - Contributing to INTcoin
- [Code Style](CODE_STYLE.md) - Coding standards and conventions
- [Testing](TESTING.md) - Test framework and writing tests
- [Security & Sanitization](SECURITY_SANITIZATION.md) - Security testing
- [Security Fixes](SECURITY_FIXES.md) - Security improvements and fixes
- [Persistence](PERSISTENCE.md) - Data persistence features
- [Medium Priority Fixes](MEDIUM_PRIORITY_FIXES.md) - Compact blocks, fee filters, and more

### API Reference

- [RPC Reference](RPC.md) - Complete JSON-RPC API documentation

#### Detailed API Documentation

- [Crypto API](api/crypto-api.md) - Post-quantum crypto layer
- [Script API](api/script-api.md) - Script engine and signing
- [Network API](api/network-api.md) - P2P networking
- [Transport API](api/transport-api.md) - V2 encrypted transport
- [Consensus API](api/consensus-api.md) - Validation rules

### Legacy Documentation

These are organized by audience:

- [users/](users/) - User-focused guides
- [developers/](developers/) - Developer documentation

## Quick Links

| Resource | Link |
|----------|------|
| Website | [international-coin.org](https://international-coin.org) |
| Explorer | [explorer.international-coin.org](https://explorer.international-coin.org) |
| GitHub | [github.com/INT-devs/intcoin](https://github.com/INT-devs/intcoin) |
| Discord | [discord.gg/Y7dX4Ps2Ha](https://discord.gg/Y7dX4Ps2Ha) |

## Key Specifications

| Parameter | Value |
|-----------|-------|
| Block Time | 2 minutes |
| Initial Reward | 105,113,636 INT |
| Halving Interval | 1,051,200 blocks (~4 years) |
| Max Supply | 221 trillion INT |
| Address Prefix | `int1q` (mainnet), `tint1q` (testnet), `sint1q` (signet), `rint1q` (regtest) |
| P2P Port | 2210 (mainnet), 12210 (testnet), 22210 (signet), 32210 (regtest) |
| RPC Port | 2211 (mainnet), 12211 (testnet), 22211 (signet), 32211 (regtest) |

## Cryptographic Parameters

| Algorithm | Security | Key Size (Pub/Sec) | Signature/CT Size |
|-----------|----------|-------------------|-------------------|
| ML-DSA-87 (Dilithium5) | NIST L5 | 2592 / 4896 B | 4627 B |
| ML-KEM-1024 (Kyber1024) | NIST L5 | 1568 / 3168 B | 1568 B |
| SHA3-256 | 128-bit | - | 32 B |
| ChaCha20-Poly1305 | 256-bit | 32 B | +16 B tag |

## Source Code Modules

| Module | Description | Documentation |
|--------|-------------|---------------|
| `crypto/` | Post-quantum cryptography | [Cryptography](CRYPTOGRAPHY.md), [Crypto API](api/crypto-api.md) |
| `consensus/` | Validation and consensus | [Consensus](CONSENSUS.md), [Consensus API](api/consensus-api.md) |
| `net/` | P2P networking | [P2P Network](P2P_NETWORK.md), [Network API](api/network-api.md) |
| `wallet/` | HD wallet, signing | [Wallet](WALLET.md) |
| `mining/` | Block mining | [Mining](MINING.md), [Miner Guide](MINER_GUIDE.md) |
| `mempool/` | Transaction pool | [Mempool](MEMPOOL.md) |
| `storage/` | Block/UTXO storage | [Architecture](ARCHITECTURE.md) |
| `sync/` | Block synchronization | [IBD Optimization](IBD_OPTIMIZATION.md) |
| `script/` | Script interpreter | [Script API](api/script-api.md) |
| `rpc/` | JSON-RPC server | [RPC Reference](RPC.md) |
| `node/` | Full node integration | [Architecture](ARCHITECTURE.md) |
| `pow/` | Proof of work | [Mining](MINING.md) |
| `qt/` | Qt GUI wallet | [Qt Wallet](QT_WALLET.md) |
| `primitives/` | Core data types | [Architecture](ARCHITECTURE.md) |
| `explorer/` | Block explorer | [Architecture](ARCHITECTURE.md) |
| `lightning/` | Lightning Network | [Lightning](LIGHTNING.md), [IIP-500](iip/iip-0500.md) |
| `pst/` | Partially Signed Transactions | [IIP-174](iip/iip-0174.md) |
