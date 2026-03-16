# INTcoin

[![Build and Test](https://github.com/INT-devs/intcoin/actions/workflows/build-and-test.yml/badge.svg)](https://github.com/INT-devs/intcoin/actions/workflows/build-and-test.yml)
[![Security Scan](https://github.com/INT-devs/intcoin/actions/workflows/security-scan.yml/badge.svg)](https://github.com/INT-devs/intcoin/actions/workflows/security-scan.yml)
[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](https://opensource.org/licenses/MIT)

Post-quantum cryptocurrency using ML-DSA-87 signatures, Kyber1024 key exchange, SHA3-256 hashing, and RandomX proof-of-work.

## Features

- **Post-Quantum Security**: ML-DSA-87 (Dilithium5, NIST Level 5) signatures
- **Secure Key Exchange**: Kyber1024 (ML-KEM-1024) for encrypted P2P transport
- **Modern Hashing**: SHA3-256 (Keccak) for all cryptographic hashes
- **ASIC-Resistant Mining**: RandomX CPU-optimized proof-of-work
- **Encrypted P2P**: V2 transport protocol with forward secrecy
- **HD Wallets**: BIP44-style hierarchical deterministic wallets
- **PST Support**: Partially Signed Transactions for multisig and hardware wallets
- **Smart Coin Selection**: Branch-and-Bound, Single Random Draw, and CoinGrinder algorithms
- **Fee Estimation**: Dynamic fee estimation with RBF (Replace-By-Fee) support
- **Block Explorer**: Built-in web-based block explorer
- **Lightning Network**: Layer 2 payment channels (experimental)
- **Cross-Chain**: Atomic swaps with other chains

## Network

| Network | P2P Port | RPC Port | Explorer |
|---------|----------|----------|----------|
| Mainnet | 2210     | 2211     | 2280     |
| Testnet | 12210    | 12211    | 12280    |

## Building

### Install Dependencies

```bash
# Builds all dependencies from source (~15 min)
./scripts/install-deps.sh

# Check status
./scripts/install-deps.sh --check

# See all options
./scripts/install-deps.sh --help
```

### Build

```bash
mkdir -p build && cd build
cmake .. -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$HOME/.intcoin-deps"
cmake --build . -j$(nproc)
```

### Run Tests

```bash
./bin/test_intcoin
```

## Executables

| Binary | Description |
|--------|-------------|
| `intcoind` | Full node daemon |
| `intcoin-cli` | RPC command-line client |
| `intcoin-miner` | Standalone CPU miner |
| `intcoin-qt` | GUI wallet (requires Qt6) |

### Running the Daemon

```bash
./bin/intcoind -datadir=/path/to/data
./bin/intcoind -testnet
```

### Mining

```bash
# RPC mode (requires intcoind)
./bin/intcoin-miner -address=<your_address> -threads=4

# P2P mode (standalone, no intcoind required)
./bin/intcoin-miner -p2p -connect=seed.international-coin.org:2210 -address=<your_address> -threads=4

# Benchmark
./bin/intcoin-miner -benchmark
```

## Project Structure

```
src/
├── crypto/          # Post-quantum cryptography (ML-DSA-87, Kyber1024, SHA3)
├── primitives/      # Core types (uint256, CTransaction, CBlock)
├── script/          # Script interpreter with OP_CHECKSIG_DILITHIUM
├── consensus/       # Consensus rules and validation
├── pow/             # RandomX proof-of-work
├── mempool/         # Transaction memory pool
├── net/             # P2P networking with V2 encrypted transport
├── storage/         # LevelDB persistence (blocks, UTXO set, chainstate)
├── sync/            # Block synchronization (IBD, headers-first)
├── node/            # Full node integration
├── wallet/          # HD wallet with BIP39 mnemonics and coin selection
├── pst/             # Partially Signed Transactions
├── mining/          # Block template and miner
├── rpc/             # JSON-RPC server
├── explorer/        # Block explorer HTTP server
└── qt/              # Qt6 GUI (optional)
```

## Documentation

- [docs/developers/](docs/developers/) - Developer documentation
- [docs/](docs/) - Additional documentation

## Resources

- Website: [international-coin.org](https://international-coin.org)
- Explorer: [explorer.international-coin.org](https://explorer.international-coin.org)
- Discord: [discord.gg/Y7dX4Ps2Ha](https://discord.gg/Y7dX4Ps2Ha)
- Telegram: [t.me/INTcoin_official](https://t.me/INTcoin_official)
- X/Twitter: [@INTcoin_team](https://x.com/INTcoin_team)

## License

MIT License - see [LICENSE](LICENSE)
