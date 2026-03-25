# INTcoin

[![Build and Test](https://github.com/INT-devs/intcoin/actions/workflows/build-and-test.yml/badge.svg)](https://github.com/INT-devs/intcoin/actions/workflows/build-and-test.yml)
[![Security Scan](https://github.com/INT-devs/intcoin/actions/workflows/security-scan.yml/badge.svg)](https://github.com/INT-devs/intcoin/actions/workflows/security-scan.yml)
[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](https://opensource.org/licenses/MIT)

**INTcoin** is a post-quantum cryptocurrency designed for the future. Built with NIST-standardized post-quantum cryptography, it provides security against both classical and quantum computer attacks.

## Key Features

### Post-Quantum Security
- **ML-DSA-87 Signatures** (Dilithium5) - NIST Level 5 security, quantum-resistant
- **ML-KEM-1024 Key Exchange** (Kyber1024) - Post-quantum encrypted P2P transport
- **SHA3-256 Hashing** - Modern Keccak-based hashing throughout

### Network & Consensus
- **RandomX Proof-of-Work** - ASIC-resistant, CPU-optimized mining
- **V2 Encrypted Transport** - All P2P connections use post-quantum encryption with forward secrecy
- **2-minute Block Time** - Balanced confirmations with 6-block finality
- **221 Trillion INT Supply** - 4 decimal places (10,000 base units per INT)

### Wallet & Transactions
- **HD Wallets** - BIP44-style hierarchical deterministic key derivation
- **Partially Signed Transactions (PST)** - Multi-party signing, hardware wallet support
- **Smart Coin Selection** - Branch-and-Bound, Single Random Draw, CoinGrinder algorithms
- **Replace-By-Fee (RBF)** - Bump stuck transactions with higher fees

### Layer 2 & Privacy
- **Lightning Network** - Instant, low-fee payments via payment channels
- **Tor Support** - Connect via Tor hidden services for privacy
- **I2P Support** - Native I2P SAM protocol integration
- **CJDNS Support** - Mesh networking via fc00::/8 addresses

### Infrastructure
- **Block Explorer** - Built-in web-based explorer on port 2280
- **Cross-Chain Atomic Swaps** - Trustless exchange with other cryptocurrencies
- **Metrics & Monitoring** - Prometheus-compatible metrics endpoint

## Coin Specifications

| Property | Value |
|----------|-------|
| Algorithm | RandomX (CPU-optimized) |
| Block Time | 2 minutes (120 seconds) |
| Block Reward | 105,113,636 INT (halving every ~4 years) |
| Halving Interval | 1,051,200 blocks |
| Max Supply | 221 trillion INT |
| Decimals | 4 (1 INT = 10,000 base units) |
| Signature | ML-DSA-87 (Dilithium5) |
| Address Prefix | `int1` (Bech32m) |
| BIP44 Coin Type | 2210 |

## Network

### Ports

| Network | P2P Port | RPC Port | Lightning | Explorer |
|---------|----------|----------|-----------|----------|
| Mainnet | 2210     | 2211     | 2216      | 2280     |
| Testnet | 12210    | 12211    | 12216     | 12280    |
| Signet  | 32210    | 32211    | 32216     | 32280    |

### Seed Nodes

**DNS Seeds:**
- `seed1.international-coin.org`
- `seed2.international-coin.org`
- `seed3.international-coin.org`

**Tor Hidden Services (Mainnet):**
- `x6sdsy7vfr2fllvsv44izjamzdnl6vxqx4l3gopye6rgirny6kb3hrqd.onion:2210`
- `2hjferbjbcva7xpph5ypu5hbwo4nk34gxk5r3rrl65qbxopl4vvfikid.onion:2210`
- `xaxvkklqb64opv6ypi264ypb6gphklzkddaezqnrkpjru2vp4gueriid.onion:2210`

## Building

### Prerequisites

- CMake 3.20+
- C++23/C23 compiler:
  - GCC 13+ (GCC 15+ recommended for full C++23)
  - Clang 16+ (Clang 18+ recommended)
  - Apple Clang 15+ (Xcode 15+, 16+ recommended)
  - MSVC 2022 17.5+ (17.10+ recommended)
- Git

For full C++23 compliance, the install script can build GCC 15 from source:

```bash
./scripts/install-deps.sh
```

### Build Dependencies

```bash
# Build all dependencies (~15 min first time)
cd depends
make -j$(nproc)
cd ..
```

Or build GCC 15 via the depends system:

```bash
cd depends
make gcc
source $(./config.guess)/activate.sh
cd ..
```

### Build INTcoin

```bash
# Configure with dependency toolchain
cmake -B build --toolchain depends/$(depends/config.guess)/toolchain.cmake

# Build all targets
cmake --build build -j$(nproc)

# Or build specific targets
cmake --build build --target intcoind intcoin-cli intcoin-miner
```

### Build with Qt GUI

```bash
# Install Qt6 via system package manager first
# Ubuntu/Debian: apt install qt6-base-dev qt6-tools-dev
# macOS: brew install qt@6
# Then build with Qt enabled
cmake -B build --toolchain depends/$(depends/config.guess)/toolchain.cmake -DBUILD_QT=ON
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
| `intcoind` | Full node daemon - validates blocks, relays transactions |
| `intcoin-cli` | RPC command-line client for interacting with intcoind |
| `intcoin-miner` | Standalone CPU miner (RPC or P2P mode) |
| `intcoin-qt` | GUI wallet with embedded node (requires Qt6) |
| `intcoin-faucet` | Testnet faucet server |
| `wallet-tool` | Offline wallet management utility |

## Quick Start

### Running a Full Node

```bash
# Mainnet
./bin/intcoind

# Testnet
./bin/intcoind -testnet

# With custom data directory
./bin/intcoind -datadir=/path/to/data

# Enable debug logging
./bin/intcoind -debug
```

### Configuration File

Create `intcoin.conf` in your data directory:

```ini
# Network
port=2210
rpcport=2211
rpcuser=yourusername
rpcpassword=yourpassword

# Connections
maxconnections=125
addnode=seed1.international-coin.org

# Privacy (optional)
proxy=127.0.0.1:9050      # Tor SOCKS5 proxy
onlynet=onion             # Tor-only mode
i2psam=127.0.0.1:7656     # I2P SAM proxy

# Mining (optional)
miningaddress=int1q...

# Testnet section
[test]
port=12210
rpcport=12211
```

### Mining

```bash
# RPC mode (requires running intcoind)
./bin/intcoin-miner -address=<your_address> -threads=4

# P2P mode (standalone, no intcoind required)
./bin/intcoin-miner -p2p -connect=seed1.international-coin.org:2210 \
    -address=<your_address> -threads=4

# Benchmark hashrate
./bin/intcoin-miner -benchmark
```

### Using the CLI

```bash
# Get blockchain info
./bin/intcoin-cli getblockchaininfo

# Get wallet balance
./bin/intcoin-cli getbalance

# Generate new address
./bin/intcoin-cli getnewaddress "my label"

# Send coins
./bin/intcoin-cli sendtoaddress <address> <amount>

# List transactions
./bin/intcoin-cli listtransactions
```

## Lightning Network

INTcoin includes an experimental Lightning Network implementation for instant, low-fee payments.

### Lightning Ports

| Network | Lightning P2P | Lightning RPC |
|---------|---------------|---------------|
| Mainnet | 2216          | 2217          |
| Testnet | 12216         | 12217         |

### Lightning Commands

```bash
# Connect to a Lightning peer
./bin/intcoin-cli ln_connect <pubkey>@<host>:<port>

# Open a channel
./bin/intcoin-cli ln_openchannel <pubkey> <amount_sat>

# Create an invoice
./bin/intcoin-cli ln_createinvoice <amount_sat> "description"

# Pay an invoice
./bin/intcoin-cli ln_payinvoice <bolt11_invoice>

# Check channel balances
./bin/intcoin-cli ln_listchannels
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
├── net/              # P2P networking
│   ├── transport/    # V2 encrypted transport (Kyber + ChaCha20-Poly1305)
│   ├── tor/          # Tor control protocol integration
│   ├── i2p/          # I2P SAM protocol integration
│   └── cjdns/        # CJDNS mesh network support
├── storage/          # LevelDB persistence (blocks, UTXO, chainstate)
├── sync/             # Block synchronization (IBD, headers-first, compact blocks)
├── index/            # Optional indexes (txindex, blockfilter)
├── node/             # Full node integration and net processing
├── wallet/           # HD wallet, coin selection, fee estimation
├── pst/              # Partially Signed Transactions
├── mining/           # Block template generation, mining infrastructure
├── rpc/              # JSON-RPC server
├── lightning/        # Lightning Network implementation
│   ├── channel/      # Payment channel management
│   ├── onion/        # Onion routing (Sphinx)
│   ├── invoice/      # BOLT 11 invoice handling
│   └── watchtower/   # Channel monitoring
├── explorer/         # Block explorer HTTP/WebSocket server
├── cli/              # Command-line interface
└── qt/               # Qt6 GUI wallet
```

## Security

INTcoin is built with security as a primary concern:

- **Post-Quantum Cryptography**: All signatures use ML-DSA-87 (Dilithium5), providing NIST Level 5 security against quantum attacks
- **Encrypted Transport**: All P2P connections use ML-KEM-1024 key exchange with ChaCha20-Poly1305 encryption
- **Fork Protection**: Checkpoint validation and reorg depth limits prevent chain reorganization attacks
- **Eclipse Attack Resistance**: Network diversity requirements and ASMAP support

### Responsible Disclosure

Found a security vulnerability? Please email security@international-coin.org. Do not open public issues for security vulnerabilities.

## Documentation

- [Developer Guide](docs/DEVELOPER_GUIDE.md) - Architecture and contribution guide
- [Lightning Network](docs/LIGHTNING.md) - Lightning implementation details
- [Storage Layer](docs/STORAGE.md) - Database and persistence
- [IIP Proposals](docs/iip/) - INTcoin Improvement Proposals

## Resources

- **Website**: [international-coin.org](https://international-coin.org)
- **Explorer**: [explorer.international-coin.org](https://explorer.international-coin.org)
- **GitHub**: [github.com/INT-devs/intcoin](https://github.com/INT-devs/intcoin)
- **Discord**: [discord.gg/Y7dX4Ps2Ha](https://discord.gg/Y7dX4Ps2Ha)
- **Telegram**: [t.me/INTcoin_official](https://t.me/INTcoin_official)
- **X/Twitter**: [@INTcoin_team](https://x.com/INTcoin_team)

## Contributing

We welcome contributions! Please see [CONTRIBUTING.md](CONTRIBUTING.md) for guidelines.

## License

MIT License - see [LICENSE](LICENSE)
