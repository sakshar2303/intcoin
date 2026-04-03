# INTcoin

[![Build and Test](https://github.com/INT-devs/intcoin/actions/workflows/build-and-test.yml/badge.svg)](https://github.com/INT-devs/intcoin/actions/workflows/build-and-test.yml)
[![Security Scan](https://github.com/INT-devs/intcoin/actions/workflows/security-scan.yml/badge.svg)](https://github.com/INT-devs/intcoin/actions/workflows/security-scan.yml)
[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](https://opensource.org/licenses/MIT)

**INTcoin** is a post-quantum cryptocurrency designed for the future. Built with NIST-standardized post-quantum cryptography, it provides security against both classical and quantum computer attacks.

## Key Features

### Post-Quantum Security
- **ML-DSA-87 Signatures** (Dilithium5) - NIST Level 5 security, quantum-resistant
- **ML-KEM-1024 Key Exchange** (Kyber1024) - Post-quantum encrypted P2P transport
- **SHA3-256 Hashing** - Block identification, merkle roots, address derivation

### Network & Consensus
- **RandomX Proof-of-Work** - ASIC-resistant, CPU-optimized mining (mandatory, no fallback)
- **V2 Encrypted Transport** - All P2P connections use post-quantum encryption with forward secrecy
- **Signet Support** - Controlled test network with block signing authority (BIP 325)
- **2-minute Block Time** - Balanced confirmations with 6-block finality
- **221 Trillion INT Supply** - 4 decimal places (10,000 base units per INT)

### Wallet & Transactions
- **HD Wallets** - BIP44-style hierarchical deterministic key derivation (SHA3-based)
- **Partially Signed Transactions (PST)** - Multi-party signing, hardware wallet support
- **Smart Coin Selection** - Branch-and-Bound, Single Random Draw, CoinGrinder, Knapsack
- **Replace-By-Fee (RBF)** - Bump stuck transactions with higher fees
- **Descriptor Wallets** - Output descriptor-based key management

### Layer 2 & Privacy
- **Lightning Network** - Instant, low-fee payments via payment channels
- **Tor Support** - Connect via Tor hidden services for privacy
- **I2P Support** - Native I2P SAM protocol integration
- **CJDNS Support** - Mesh networking via fc00::/8 addresses

### Infrastructure
- **Block Explorer** - Built-in web-based explorer with testnet/signet faucet
- **REST Interface** - Lightweight read-only HTTP API
- **ZMQ Notifications** - Real-time block and transaction event streaming
- **Prometheus Metrics** - Embedded monitoring endpoint (port 9090)

## Coin Specifications

| Property | Value |
|----------|-------|
| PoW Algorithm | RandomX (ASIC-resistant) |
| Block Time | 2 minutes (120 seconds) |
| Block Reward | 105,113,636 INT (halving every ~4 years) |
| Halving Interval | 1,051,200 blocks |
| Max Supply | 221 trillion INT |
| Decimals | 4 (1 INT = 10,000 base units) |
| Signature | ML-DSA-87 (Dilithium5) |
| Address Prefix | `int1q` (P2PKH), `int1s` (P2SH) |
| BIP44 Coin Type | 2210 |

## Network

### Ports

| Network | P2P Port | RPC Port | Lightning | Explorer |
|---------|----------|----------|-----------|----------|
| Mainnet | 2210     | 2211     | 2216      | 2280     |
| Testnet | 12210    | 12211    | 12216     | 12280    |
| Signet  | 22210    | 22211    | 22216     | 22280    |
| Regtest | 32210    | 32211    | —         | 32280    |

### Address Prefixes

| Network | P2PKH | P2SH | HRP |
|---------|-------|------|-----|
| Mainnet | `int1q` | `int1s` | int |
| Testnet | `tint1q` | `tint1s` | tint |
| Signet  | `sint1q` | `sint1s` | sint |
| Regtest | `rint1q` | `rint1s` | rint |

### Seed Nodes

**DNS Seeds:**
- `seed1.international-coin.org`
- `seed2.international-coin.org`
- `seed3.international-coin.org`

**Tor Hidden Services (Mainnet):**
- `x6sdsy7vfr2fllvsv44izjamzdnl6vxqx4l3gopye6rgirny6kb3hrqd.onion:2210`
- `2hjferbjbcva7xpph5ypu5hbwo4nk34gxk5r3rrl65qbxopl4vvfikid.onion:2210`
- `xaxvkklqb64opv6ypi264ypb6gphklzkddaezqnrkpjru2vp4gueriid.onion:2210`

## Supported Platforms

INTcoin is built and tested on the following platforms:

| Platform | Architecture | Qt Wallet |
|----------|--------------|-----------|
| Ubuntu 24.04 LTS | x86_64 | Yes |
| Debian 13 (Trixie) | x86_64 | Yes |
| Fedora 43 | x86_64 | Yes |
| Alpine Linux | x86_64 (musl) | No |
| Arch Linux | x86_64 | No |
| macOS | ARM64 | Yes |
| Windows 10/11 | x86_64 | Yes |
| FreeBSD 14 | x86_64 | No |
| OpenBSD 7.6 | x86_64 | No |
| NetBSD 10 | x86_64 | No |
| DragonFlyBSD 6.4 | x86_64 | No |
| Linux (RISC-V) | riscv64 | No |

## Building

### Prerequisites

- CMake 3.20+
- C++23/C23 compiler (GCC 13+, Clang 16+, Apple Clang 15+, MSVC 2022)
- Git

### Build Dependencies

```bash
cd depends
make -j$(nproc)
cd ..
```

### Build INTcoin

```bash
cmake -B build --toolchain depends/$(depends/config.guess)/toolchain.cmake
cmake --build build -j$(nproc)
```

### Build with Qt GUI

```bash
# Install Qt6 via system package manager first
cmake -B build --toolchain depends/$(depends/config.guess)/toolchain.cmake -DBUILD_WALLET_QT=ON
cmake --build build -j$(nproc)
```

### Run Tests

```bash
cd build
ctest --output-on-failure
```

## Executables

| Binary | Description |
|--------|-------------|
| `intcoind` | Full node daemon — validates blocks, relays transactions |
| `intcoin-cli` | RPC command-line client for interacting with intcoind |
| `intcoin-miner` | Standalone CPU miner (RPC or P2P mode) |
| `intcoin-wallet` | Offline wallet tool (create, info, dump, salvage) |
| `intcoin-qt` | GUI wallet with embedded node (requires Qt6) |

## Quick Start

### Running a Full Node

```bash
./intcoind                    # Mainnet
./intcoind -testnet           # Testnet
./intcoind -signet            # Signet
./intcoind -regtest           # Regtest
```

### Configuration File

Create `intcoin.conf` in your data directory:

```ini
server=1
rpcuser=yourusername
rpcpassword=yourpassword
txindex=1
explorer=1

# Privacy (optional)
proxy=127.0.0.1:9050
i2psam=127.0.0.1:7656

# Monitoring (optional)
metrics=1

[test]
faucet=1

[signet]
faucet=1
```

### Mining

```bash
# RPC mode (requires running intcoind)
./intcoin-miner -address=<your_address> -threads=4

# P2P mode (standalone, no intcoind required)
./intcoin-miner -p2p -connect=seed1.international-coin.org:2210 \
    -address=<your_address> -threads=4

# Benchmark hashrate
./intcoin-miner -benchmark
```

### Using the CLI

```bash
./intcoin-cli getblockchaininfo
./intcoin-cli getbalance
./intcoin-cli getnewaddress "my label"
./intcoin-cli sendtoaddress <address> <amount>
./intcoin-cli listtransactions
```

## Lightning Network

INTcoin includes a Lightning Network implementation for instant, low-fee payments.

```bash
./intcoin-cli ln_connect <pubkey>@<host>:<port>
./intcoin-cli ln_openchannel <pubkey> <amount>
./intcoin-cli ln_createinvoice <amount> "description"
./intcoin-cli ln_payinvoice <bolt11_invoice>
./intcoin-cli ln_listchannels
```

## Project Structure

```
src/
├── crypto/           # Post-quantum cryptography (ML-DSA-87, Kyber1024, SHA3)
├── primitives/       # Core types (uint256, CTransaction, CBlock)
├── script/           # Script interpreter with OP_CHECKSIG_DILITHIUM
├── consensus/        # Consensus rules, validation, fork protection
├── pow/              # RandomX proof-of-work
├── mempool/          # Transaction memory pool with CPFP support
├── net/              # P2P networking (transport, Tor, I2P, CJDNS)
├── storage/          # LevelDB persistence (blocks, UTXO, chainstate)
├── sync/             # Block synchronization (IBD, headers-first, compact blocks)
├── blockfilter/      # BIP 157/158 block filters
├── index/            # Optional indexes (txindex, coinstatsindex)
├── node/             # Full node integration and net processing
├── wallet/           # HD wallet, coin selection, fee estimation
├── pst/              # Partially Signed Transactions
├── mining/           # Block template generation, mining infrastructure
├── rpc/              # JSON-RPC server (110+ commands)
├── lightning/        # Lightning Network (channels, onion routing, invoices)
├── explorer/         # Block explorer with faucet
├── metrics/          # Prometheus metrics endpoint
├── zmq/              # ZeroMQ notification interface
├── institutional/    # Institutional custody features (RBAC, audit, policies)
├── signet/           # Signet block signing validation
└── qt/               # Qt6 GUI wallet
```

## Security

- **Post-Quantum Cryptography**: All signatures use ML-DSA-87 (Dilithium5), NIST Level 5
- **Encrypted Transport**: All P2P connections use ML-KEM-1024 + ChaCha20-Poly1305
- **Fork Protection**: Checkpoint validation and reorg depth limits (100 blocks)
- **Eclipse Attack Resistance**: Network diversity requirements and ASMAP support

### Responsible Disclosure

Found a security vulnerability? Please email security@international-coin.org.

## Documentation

- [Wiki](https://github.com/INT-devs/intcoin/wiki) - Comprehensive guides and references
- [IIPs](https://github.com/INT-devs/IIPs) - INTcoin Improvement Proposals
- [Roadmap](ROADMAP.md) - Project development roadmap
- [Developer Guide](docs/DEVELOPER_GUIDE.md) - Architecture and contribution guide
- [Monitoring](docs/MONITORING.md) - Prometheus metrics setup

## Resources

- **Website**: [international-coin.org](https://international-coin.org)
- **Explorer**: [explorer.international-coin.org](https://explorer.international-coin.org)
- **Faucet**: [faucet.international-coin.org](https://faucet.international-coin.org)
- **GitHub**: [github.com/INT-devs/intcoin](https://github.com/INT-devs/intcoin)
- **Discord**: [discord.gg/Y7dX4Ps2Ha](https://discord.gg/Y7dX4Ps2Ha)
- **Telegram**: [t.me/INTcoin_official](https://t.me/INTcoin_official)
- **X/Twitter**: [@INTcoin_team](https://x.com/INTcoin_team)

## Contributing

We welcome contributions! Please see [CONTRIBUTING.md](CONTRIBUTING.md) for guidelines.

## License

MIT License - see [LICENSE](LICENSE)
