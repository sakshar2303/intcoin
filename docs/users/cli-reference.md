# INTcoin CLI Reference

## intcoind - Full Node Daemon

The daemon runs a full INTcoin node, managing the blockchain, P2P network, and RPC server.

### Usage

```bash
./intcoind [options]
```

### Options

| Option | Description | Default |
|--------|-------------|---------|
| `-datadir=<dir>` | Data directory path | Platform default |
| `-testnet` | Use testnet | mainnet |
| `-regtest` | Use regression test network | mainnet |
| `-signet` | Use signet | mainnet |
| `-port=<port>` | P2P listen port | 2210 |
| `-rpcport=<port>` | RPC listen port | 2211 |
| `-rpcuser=<user>` | RPC username | - |
| `-rpcpassword=<pass>` | RPC password | - |
| `-maxconnections=<n>` | Maximum connections | 125 |
| `-debug` | Enable debug output | off |
| `-help` | Show help | - |
| `-version` | Show version | - |

### Examples

```bash
# Run mainnet daemon
./intcoind

# Run testnet daemon
./intcoind -testnet

# Run with custom data directory
./intcoind -datadir=/mnt/blockchain/intcoin

# Run with specific RPC credentials
./intcoind -rpcuser=myuser -rpcpassword=mypass
```

### Default Data Directories

- **Linux**: `~/.intcoin/`
- **macOS**: `~/Library/Application Support/INTcoin/`
- **Windows**: `%APPDATA%\INTcoin\`

Testnet data is stored in a `testnet/` subdirectory.

---

## intcoin-cli - RPC Client

Command-line client for interacting with intcoind via JSON-RPC.

### Usage

```bash
./intcoin-cli [options] <command> [params]
```

### Options

| Option | Description | Default |
|--------|-------------|---------|
| `-rpcconnect=<ip>` | RPC server IP | 127.0.0.1 |
| `-rpcport=<port>` | RPC port | 2211 |
| `-rpcuser=<user>` | RPC username | - |
| `-rpcpassword=<pass>` | RPC password | - |
| `-testnet` | Use testnet defaults | mainnet |
| `-regtest` | Use regtest defaults | mainnet |
| `-signet` | Use signet defaults | mainnet |
| `-help` | Show help | - |

### Blockchain Commands

```bash
# Get blockchain information
intcoin-cli getblockchaininfo

# Get current block height
intcoin-cli getblockcount

# Get best block hash
intcoin-cli getbestblockhash

# Get block by hash
intcoin-cli getblock <blockhash>

# Get block hash at height
intcoin-cli getblockhash <height>
```

### Network Commands

```bash
# Get network information
intcoin-cli getnetworkinfo

# Get connected peer information
intcoin-cli getpeerinfo

# Add a node
intcoin-cli addnode <ip:port> add
```

### Mempool Commands

```bash
# Get mempool information
intcoin-cli getmempoolinfo

# Get all mempool transaction IDs
intcoin-cli getrawmempool
```

### Transaction Commands

```bash
# Get raw transaction
intcoin-cli getrawtransaction <txid>

# Submit raw transaction
intcoin-cli sendrawtransaction <hex>
```

### Control Commands

```bash
# Stop the daemon
intcoin-cli stop

# Get help
intcoin-cli help
intcoin-cli help <command>
```

### Examples

```bash
# Connect to remote node
intcoin-cli -rpcconnect=192.168.1.100 -rpcport=2211 getblockcount

# Testnet with authentication
intcoin-cli -testnet -rpcuser=user -rpcpassword=pass getblockchaininfo

# Get block details
intcoin-cli getblock $(intcoin-cli getbestblockhash)
```

---

## intcoin-miner - Standalone Miner

Standalone miner that connects to intcoind via RPC to get block templates.

### Usage

```bash
./intcoin-miner [options]
```

### Options

| Option | Description | Default |
|--------|-------------|---------|
| `-address=<addr>` | Mining reward address | Required |
| `-threads=<n>` | Mining threads | 1 |
| `-rpcconnect=<ip>` | RPC server IP | 127.0.0.1 |
| `-rpcport=<port>` | RPC port | 2211 |
| `-rpcuser=<user>` | RPC username | - |
| `-rpcpassword=<pass>` | RPC password | - |
| `-testnet` | Use testnet | mainnet |
| `-regtest` | Use regtest | mainnet |
| `-benchmark` | Run hashrate benchmark | off |
| `-help` | Show help | - |

### Examples

```bash
# Mine with 4 threads
./intcoin-miner -address=int1q... -threads=4

# Mine on testnet
./intcoin-miner -testnet -address=tint1q... -threads=2

# Connect to remote node
./intcoin-miner -address=int1q... -rpcconnect=192.168.1.100 -rpcport=2211

# Run benchmark
./intcoin-miner -benchmark -threads=4
```

### Requirements

- Running intcoind with RPC enabled
- Valid INTcoin address for rewards
- Sufficient CPU and RAM for hashing

### Output

The miner displays periodic status:
```
Hash rate: 1500.00 H/s | Hashes: 45000000 | Blocks: 0
```

When a block is found:
```
Block found by thread 2!
  Hash: 00000000abc123...
  Nonce: 12345678
  Block submitted successfully!
```

---

## Network Ports

| Network | P2P Port | RPC Port |
|---------|----------|----------|
| Mainnet | 2210 | 2211 |
| Testnet | 12210 | 12211 |
| Regtest | 22210 | 22211 |
| Signet | 32210 | 32211 |
