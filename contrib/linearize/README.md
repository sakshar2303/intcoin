# Blockchain Linearization Tools

Tools for creating a linearized (sequential) dump of the INTcoin blockchain.
Useful for bootstrapping new nodes, archival, or analysis.

## Overview

The pipeline has two stages:

1. **linearize-hashes.py** -- Fetches block hashes from a running node via RPC.
2. **linearize-data.py** -- Fetches full block data and writes a linearized file.

## Output format

The linearized file contains blocks written sequentially, each prefixed with:

| Field | Size | Description |
|-------|------|-------------|
| Magic | 4 bytes | Network magic bytes |
| Size | 4 bytes | Block size (little-endian uint32) |
| Block | variable | Raw serialized block data |

Magic bytes by network:

| Network | Magic |
|---------|-------|
| Mainnet | `0x49 0x4e 0x54 0x01` |
| Testnet | `0x49 0x4e 0x54 0x02` |
| Signet | `0x49 0x4e 0x54 0x03` |
| Regtest | `0x49 0x4e 0x54 0x04` |

## Usage

### Step 1: Fetch block hashes

```bash
python3 linearize-hashes.py \
    --rpcconnect=127.0.0.1 \
    --rpcport=2211 \
    --rpcuser=intcoinrpc \
    --rpcpassword=yourpassword \
    > hashes.txt
```

Options:

- `--max-height N` -- Stop at height N (default: current chain tip)
- `--start-height N` -- Start from height N (default: 0)

### Step 2: Create linearized blockchain file

```bash
python3 linearize-data.py \
    --output blockchain.dat \
    --rpcconnect=127.0.0.1 \
    --rpcport=2211 \
    --rpcuser=intcoinrpc \
    --rpcpassword=yourpassword \
    < hashes.txt
```

Options:

- `--testnet` -- Use testnet magic bytes
- `--signet` -- Use signet magic bytes
- `--regtest` -- Use regtest magic bytes

### Full pipeline (single command)

```bash
python3 linearize-hashes.py --rpcpassword=pass \
    | python3 linearize-data.py --output blockchain.dat --rpcpassword=pass
```

### Testnet example

```bash
python3 linearize-hashes.py \
    --rpcport=12211 \
    --rpcpassword=yourpassword \
    > hashes_testnet.txt

python3 linearize-data.py \
    --output testnet.dat \
    --testnet \
    --rpcport=12211 \
    --rpcpassword=yourpassword \
    < hashes_testnet.txt
```

## Requirements

- Python 3.6+
- A running INTcoin node with RPC enabled
- No external dependencies (uses only the Python standard library)
