# Getting Started with INTcoin

**Version**: 1.6.0
**Last Updated**: March 17, 2026
**Status**: Production Ready
**RPC Methods**: 192 | **Test Suites**: 57 (100% passing)

Welcome to INTcoin! This guide will help you get started with building, installing, and using INTcoin.

## Table of Contents

1. [System Requirements](#system-requirements)
2. [Building INTcoin](#building-intcoin)
3. [Installing INTcoin](#installing-intcoin)
4. [First Run](#first-run)
5. [Basic Usage](#basic-usage)
6. [Next Steps](#next-steps)

---

## System Requirements

### Minimum Requirements

- **CPU**: Dual-core processor (2.0 GHz or faster)
- **RAM**: 4 GB
- **Storage**: 50 GB free space
- **Network**: Broadband internet connection

### Recommended Requirements

- **CPU**: Quad-core processor (3.0 GHz or faster)
- **RAM**: 8 GB or more
- **Storage**: 100 GB+ SSD
- **Network**: Stable broadband connection

### Supported Operating Systems

✅ **Linux** (Ubuntu 20.04+, Debian 11+, Fedora 35+, Alpine 3.21+, Arch Linux)
✅ **FreeBSD** (14.0+), **OpenBSD** (7.6+), **NetBSD** (10+), **DragonFlyBSD** (6.4+)
✅ **macOS** (12.0 Monterey or later)
✅ **Linux RISC-V 64** (cross-compiled)

---

## Building INTcoin

### Prerequisites

Install minimal build tools for your platform:

#### Linux (Ubuntu/Debian)

```bash
sudo apt update
sudo apt install -y build-essential cmake git autoconf automake libtool
```

#### Fedora / CentOS

```bash
sudo dnf install -y gcc-c++ cmake make git autoconf automake libtool
```

#### FreeBSD

```bash
sudo pkg install cmake git autoconf automake libtool gmake
```

#### macOS

```bash
brew install cmake automake libtool
```

### Clone Repository

```bash
git clone https://github.com/INT-devs/intcoin.git
cd intcoin
```

### Build Dependencies

INTcoin uses a `depends` system for reproducible, statically-linked builds:

```bash
cd depends
make -j$(nproc)       # Linux
gmake -j$(sysctl -n hw.ncpu)  # FreeBSD
make -j$(sysctl -n hw.ncpu)   # macOS
cd ..
```

**First build**: ~20-40 minutes (dependencies downloaded and compiled)
**Subsequent builds**: Fast (dependencies cached in `depends/<host>/`)

### Build INTcoin

```bash
# Configure with depends toolchain
cmake -B build --toolchain depends/$(depends/config.guess)/toolchain.cmake

# Build
cmake --build build -j$(nproc)       # Linux
cmake --build build -j$(sysctl -n hw.ncpu)  # FreeBSD/macOS
```

### Verify Build

```bash
# Check binaries were created
ls -lh bin/

# Should see:
# - intcoind (daemon)
# - intcoin-cli (command-line interface)
# - intcoin-miner (standalone miner)
# - intcoin-qt (GUI wallet)
# - intcoin-wallet (wallet utility)
```

---

## Installing INTcoin

### Linux Installation

```bash
# Install to /usr/local
sudo make install

# Or install to custom location
cmake .. -DCMAKE_INSTALL_PREFIX=/opt/intcoin
make install
```

### FreeBSD Installation

```bash
# Install to /usr/local
sudo make install

# Create rc.d service script
sudo cp contrib/init/intcoind.freebsd /usr/local/etc/rc.d/intcoind
sudo chmod +x /usr/local/etc/rc.d/intcoind

# Enable service
sudo sysrc intcoind_enable="YES"
```

### Manual Installation

If you prefer not to use `make install`:

```bash
# Copy binaries
sudo cp bin/* /usr/local/bin/

# Create data directory
mkdir -p ~/.intcoin

# Set permissions
chmod 700 ~/.intcoin
```

---

## First Run

### Starting the Daemon

```bash
# Start INTcoin daemon
intcoind -daemon

# Check status
intcoin-cli getblockchaininfo
```

**First sync**: The initial blockchain sync will take several hours depending on your connection and system performance.

### Configuration

Create a configuration file at `~/.intcoin/intcoin.conf`:

```ini
# Server options
server=1
daemon=1
listen=1

# RPC settings
rpcuser=your_username
rpcpassword=your_secure_password
rpcallowip=127.0.0.1

# Network settings
maxconnections=50

# NAT/Port forwarding (automatic)
upnp=1  # Enable UPnP port mapping

# Mining (optional)
gen=0  # Set to 1 to enable mining

# Lightning Network (optional)
lightning=1
lightningdir=~/.intcoin/lightning
```

**Important**: Replace `your_username` and `your_secure_password` with secure credentials.

### Network Configuration (NAT/Firewall)

If you're behind a NAT router and want to accept inbound connections:

**Automatic (recommended)**:
INTcoin can automatically configure port forwarding via UPnP:
```ini
# In intcoin.conf
upnp=1
```

**Manual port forwarding**:
Forward TCP port **2210** (mainnet) or **12210** (testnet) to your machine.

**Dynamic IP**:
If your ISP assigns a changing IP address, enable STUN monitoring after startup:
```bash
./intcoin-cli setipmonitor '{"enabled": true, "stun_enabled": true, "auto_reconnect": true}'
```

See [MINER_GUIDE.md](MINER_GUIDE.md#nat-and-port-forwarding-v159) for detailed NAT configuration.

### Generating a Wallet

```bash
# Create new wallet
intcoin-cli createwallet "mywallet"

# Get receiving address
intcoin-cli getnewaddress

# Check balance
intcoin-cli getbalance
```

---

## Basic Usage

### Command-Line Interface

#### Check Node Status

```bash
# Get blockchain info
intcoin-cli getblockchaininfo

# Get network info
intcoin-cli getnetworkinfo

# Get peer connections
intcoin-cli getpeerinfo
```

#### Wallet Operations

```bash
# List wallets
intcoin-cli listwallets

# Get new address
intcoin-cli getnewaddress

# Send coins
intcoin-cli sendtoaddress "INT_ADDRESS" 10.5

# List transactions
intcoin-cli listtransactions

# Get balance
intcoin-cli getbalance
```

#### Mining

```bash
# Start mining (use standalone miner)
intcoin-miner --address=int1qyouraddress... --threads=4

# Get mining info
intcoin-cli getmininginfo
```

### GUI Wallet (intcoin-qt)

Launch the GUI wallet:

```bash
# Standalone mode (embedded node)
intcoin-qt

# RPC mode (connect to external intcoind)
intcoin-qt --rpc --rpcconnect=192.168.1.100 --rpcport=2211
```

**Features**:
- Visual wallet management
- Transaction history with filtering and export
- Address book for contacts
- Built-in mining controls
- QR code generation
- Desktop notifications
- Crash reporting and debugging tools

See [QT_WALLET.md](QT_WALLET.md) for detailed GUI wallet documentation.

---

## Next Steps

### Learn More

- **[User Guide](USER_GUIDE.md)** - Comprehensive usage documentation
- **[Lightning Network Guide](LIGHTNING_GUIDE.md)** - Using Lightning payments
- **[Mining Guide](MINING_GUIDE.md)** - Solo mining guide
- **[API Documentation](API_REFERENCE.md)** - RPC API reference

### Key Features

#### Lightning Network V2

INTcoin includes advanced Lightning Network features:

- **Multi-Path Payments (MPP)** - Split large payments across multiple routes
- **Atomic Multi-Path (AMP)** - Enhanced privacy and reliability
- **Watchtower Service** - 24/7 channel breach protection
- **Submarine Swaps** - Trustless on-chain ↔ Lightning exchanges

See [LIGHTNING_V2.md](LIGHTNING_V2.md) for technical details.

#### Advanced IBD

Fast initial blockchain sync with:

- **Parallel Validation** - Multi-threaded block processing
- **AssumeUTXO** - Skip historical validation with signed snapshots
- **Optimized Consensus** - RandomX PoW + Digishield difficulty

#### Desktop Wallet Features

- **QR Code Support** - Generate and scan QR codes for addresses
- **Hardware Wallets** - Ledger and Trezor integration
- **PDF Invoices** - Professional invoice generation
- **Built-in Mining** - Solo mining support

### Community

- **Website**: https://international-coin.org
- **GitHub**: https://github.com/INT-devs/intcoin
- **Discord**: https://discord.gg/Y7dX4Ps2Ha
- **Twitter**: @intcoin_project

### Support

If you need help:

1. Check the [FAQ](FAQ.md)
2. Read the [User Guide](USER_GUIDE.md)
3. Search [GitHub Issues](https://github.com/INT-devs/intcoin/issues)
4. Ask on [Discord](https://discord.gg/Y7dX4Ps2Ha)
5. Create a [GitHub Issue](https://github.com/INT-devs/intcoin/issues/new)

---

## Quick Reference

### Essential Commands

```bash
# Daemon
intcoind -daemon                  # Start daemon
intcoin-cli stop                  # Stop daemon
intcoin-cli help                  # List all commands
intcoin-cli help <command>        # Get help for specific command

# Wallet
intcoin-cli createwallet "name"   # Create wallet
intcoin-cli loadwallet "name"     # Load wallet
intcoin-cli getbalance            # Check balance
intcoin-cli getnewaddress         # Get receiving address
intcoin-cli sendtoaddress <addr> <amount>  # Send coins

# Blockchain
intcoin-cli getblockchaininfo     # Chain status
intcoin-cli getblockcount         # Current height
intcoin-cli getblock <hash>       # Get block details
intcoin-cli gettxout <txid> <n>   # Get UTXO

# Network
intcoin-cli getnetworkinfo        # Network status
intcoin-cli getpeerinfo           # Connected peers
intcoin-cli addnode <node> add    # Connect to peer

# Mining
intcoin-miner -a int1q... -t 4   # Start mining
intcoin-cli getmininginfo         # Mining status
intcoin-cli getblocktemplate      # Get block template
```

### File Locations

| File/Directory | Linux/FreeBSD | macOS | Description |
|----------------|---------------|-------|-------------|
| Data directory | `~/.intcoin` | `~/Library/Application Support/INTcoin` | Blockchain data |
| Config file | `~/.intcoin/intcoin.conf` | `~/Library/Application Support/INTcoin/intcoin.conf` | Configuration |
| Wallet | `~/.intcoin/wallets/` | `~/Library/Application Support/INTcoin/wallets/` | Wallet files |
| Debug log | `~/.intcoin/debug.log` | `~/Library/Application Support/INTcoin/debug.log` | Debug output |
| Lightning | `~/.intcoin/lightning/` | `~/Library/Application Support/INTcoin/lightning/` | LN channels |

### Port Numbers

| Service | Port | Protocol | Description |
|---------|------|----------|-------------|
| P2P Network | 2210 | TCP | Node-to-node communication |
| RPC | 2211 | TCP | JSON-RPC API |
| Lightning | 2216 | TCP | Lightning Network protocol |
| Watchtower | 2217 | TCP | Watchtower service |

---

## Testnet

INTcoin provides a public testnet for developers and users to test features without risking real funds.

### Connecting to Testnet

```bash
# Start daemon on testnet
intcoind -testnet -daemon

# Or with the GUI wallet
intcoin-qt -testnet
```

Testnet uses different ports (12210 for P2P, 12211 for RPC) and addresses start with `tint1q` instead of `int1q`.

### Getting Testnet Coins

Use the faucet RPC method to get free testnet coins:

```bash
intcoin-cli -testnet sendfaucet "tint1qyouraddress..."
```

### Testnet Policy

**Important**: The INTcoin testnet may be reset at any time without notice. When a reset occurs:

- All testnet coins become worthless
- The blockchain starts fresh from a new genesis block
- Wallets must resync from scratch

**Testnet coins have no monetary value. Do not purchase or sell testnet coins.**

This policy ensures testnet remains a useful development environment and prevents artificial scarcity.

---

**Welcome to INTcoin!**

For detailed usage information, continue to the [User Guide](USER_GUIDE.md).
