# INTcoin Documentation

## Overview

INTcoin is a post-quantum cryptocurrency using:

- **Dilithium5** for digital signatures
- **Kyber1024** for key exchange
- **SHA3-256** for hashing
- **RandomX** for proof-of-work

## Documentation Index

### For Users

- [Getting Started](users/README.md) - Installation, wallet setup, basic usage
- [Mining Guide](users/mining.md) - CPU mining with RandomX
- [CLI Reference](users/cli-reference.md) - intcoind, intcoin-cli, intcoin-miner options
- [RPC Reference](users/rpc-reference.md) - Complete JSON-RPC command reference

### For Developers

- [Developer Guide](developers/README.md) - Architecture, building, contributing
- [Crypto Layer](developers/crypto-layer.md) - Post-quantum cryptography implementation

### API Reference

- [Crypto API](api/crypto-api.md) - Complete crypto layer API documentation
- [Script API](api/script-api.md) - Script engine and transaction signing
- [Network API](api/network-api.md) - P2P networking and transport
- [Consensus API](api/consensus-api.md) - Validation and consensus rules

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
| Address Prefix | `int1q` (mainnet) |
| P2P Port | 2210 |
| RPC Port | 2211 |

## Cryptographic Parameters

| Algorithm | Security | Key Size (Pub/Sec) | Signature/CT Size |
|-----------|----------|-------------------|-------------------|
| ML-DSA-87 (Dilithium5) | NIST L5 | 2592 / 4896 B | 4627 B |
| Kyber1024 | NIST L5 | 1568 / 3168 B | 1568 B |
| SHA3-256 | 128-bit | - | 32 B |
