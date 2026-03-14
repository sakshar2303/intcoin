# INTcoin Mining Documentation

**Version**: 1.5.4
**Last Updated**: February 28, 2026
**Status**: Production

This document describes the mining system for INTcoin, including solo mining, pool operation, and the CPU miner implementation.

## What's New in v1.5.3

- **P2P Security Hardening**: Enhanced peer management and DoS protection
- **Critical Chain Sync Fixes**: Improved consensus validation and orphan handling
- **56 Comprehensive Tests**: Full test coverage across all modules
- **191 RPC Methods**: Complete API for mining operations and management

---

## Table of Contents

- [Overview](#overview)
- [Mining Algorithm](#mining-algorithm)
- [Architecture](#architecture)
- [Solo Mining](#solo-mining)
- [Pool Operator Guide](#pool-operator-guide)
- [Configuration](#configuration)
- [Performance](#performance)
- [Troubleshooting](#troubleshooting)

---

## Overview

INTcoin uses **RandomX** as its Proof-of-Work (PoW) algorithm, providing ASIC-resistant mining that favors CPUs with large caches and efficient random code execution.

**Key Features**:
- ✅ CPU-optimized (RandomX)
- ✅ ASIC-resistant
- ✅ Multi-threaded mining
- ✅ Solo mining support
- ✅ Real-time statistics

**Note**: GPU mining is not supported. RandomX is specifically designed to be CPU-optimal and GPU-resistant, making GPU mining unprofitable compared to CPU mining.

**Network Parameters**:
- **Block Time**: 2 minutes (120 seconds)
- **Initial Reward**: 105,113,636 INT
- **Halving Interval**: 1,051,200 blocks (~4 years)
- **Difficulty Adjustment**: Digishield V5 (every block)
- **Max Supply**: 221 Trillion INT

---

## Mining Algorithm

### RandomX

RandomX is a proof-of-work algorithm optimized for general-purpose CPUs. It uses:

- **Random code execution**: Generates random programs for each hash
- **Large dataset**: 2+ GB dataset for light mode, 8+ GB for fast mode
- **Memory-hard**: Requires significant RAM to operate efficiently
- **Cache-friendly**: Benefits from large CPU caches (L3)

**Advantages**:
- ASIC-resistant (economically unfeasible to build ASICs)
- Decentralized mining (anyone with a CPU can mine)
- Fair distribution
- Energy-efficient compared to SHA-256

**System Requirements**:
- **Minimum**: 4 GB RAM, 2-core CPU (RandomX dataset requires 2 GB alone)
- **Recommended**: 8 GB RAM, 4+ core CPU
- **Optimal**: 16 GB+ RAM, 8+ core CPU with large L3 cache

---

## Architecture

### Components

```
┌─────────────────────────────────────────────────┐
│              Mining Manager                      │
│  - Coordinates mining threads                    │
│  - Manages jobs and results                     │
│  - Statistics tracking                          │
└──────────────┬──────────────────────────────────┘
               │
    ┌──────────┴──────────┐
    │                     │
┌───▼────┐           ┌───▼────┐
│ Thread │           │ Thread │
│   1    │    ...    │   N    │
└────────┘           └────────┘
```

### Miner Thread

Each thread:
1. Receives mining job (block template)
2. Tries range of nonces
3. Computes RandomX hash for each nonce
4. Checks if hash meets difficulty target
5. Reports results (block found or hashes done)

### Mining Manager

Responsibilities:
- Initialize RandomX cache/dataset
- Create and manage worker threads
- Distribute jobs to threads
- Collect and report statistics
- Handle block/share submissions

---

## Solo Mining

Solo mining means mining directly to your own wallet without a pool.

### Prerequisites

1. **Running Node**: `intcoind` must be running
2. **Mining Address**: Valid INT address to receive rewards
3. **RPC Access**: RPC credentials for intcoind

### Start Solo Mining

```bash
# Method 1: Using standalone miner (recommended)
./intcoin-miner \\
    --solo \\
    --address=int1qyouraddress... \\
    --rpc-user=myuser \\
    --rpc-password=mypass \\
    --threads=4

# Method 2: Using getblocktemplate RPC directly
./intcoin-cli -rpcuser=myuser -rpcpassword=mypass \\
    getblocktemplate '{"rules":["segwit"]}'

# The miner uses getblocktemplate internally to fetch work
# and submitblock to submit solved blocks
```

### Configuration

Create `miner.conf`:

```conf
# Solo Mining Configuration
mining-address=int1qyouraddress...
threads=4
daemon-host=127.0.0.1
daemon-port=2211
rpc-user=myuser
rpc-password=mypass
update-interval=5
```

### Solo Mining Rewards

- Block reward goes directly to your address
- No pool fees
- Variance: May take longer to find blocks
- Full reward when block is found

**Example**:
```
Block 1234 found!
Reward: 105,113,636 INT
Address: int1qyouraddress...
Time: 2025-12-03 14:30:00
```

---

## Pool Operator Guide

INTcoin provides two options for pool operators:

1. **Built-in Pool Server** (v1.4.6+) - Integrated Stratum server with PPLNS/PPS support
2. **External Pool Software** - Use NOMP, MPOS, or custom software via GetBlockTemplate RPC

### Built-in Pool Server (Recommended)

INTcoin v1.4.6 includes a complete built-in pool server with:

- **Stratum V1/V2 Protocol** - Accept connections from any standard miner
- **Worker Management** - Track miners, shares, and hashrates
- **VarDiff** - Automatic difficulty adjustment per worker
- **PPLNS/PPS Payouts** - Configurable payout schemes
- **Block Maturity Tracking** - 100-confirmation requirement enforced
- **RPC Management** - Full pool control via RPC methods

#### Starting the Pool Server

```bash
# Start daemon with built-in pool server
./intcoind -poolserver \
    -poolport=3333 \
    -pooladdress=int1qyourpooladdress... \
    -poolfee=1.0 \
    -poolscheme=pplns

# Or via configuration file (~/.intcoin/intcoin.conf)
poolserver=1
poolport=3333
pooladdress=int1qyourpooladdress...
poolfee=1.0
poolscheme=pplns
```

#### Pool Configuration Options

| Option | Description | Default |
|--------|-------------|---------|
| `-poolserver` | Enable built-in pool server | false |
| `-poolport` | Stratum V1 port | 3333 |
| `-poolportv2` | Stratum V2 port (0=disabled) | 3334 |
| `-pooladdress` | Pool payout address | Required |
| `-poolfee` | Pool fee percentage | 1.0 |
| `-poolscheme` | Payout scheme (pps/pplns/solo) | pplns |
| `-poolpplnswindow` | PPLNS window size (shares) | 10000 |
| `-poolminpayout` | Minimum payout (INT) | 1000 |
| `-poolpayoutinterval` | Payout interval (seconds) | 3600 |
| `-poolmaxworkers` | Maximum total workers | 10000 |
| `-poolworkertimeout` | Worker timeout (seconds) | 300 |

#### Pool Management RPC

```bash
# Get pool statistics
./intcoin-cli pool_getinfo

# List all workers
./intcoin-cli pool_getworkers

# Get specific worker stats
./intcoin-cli pool_getworker "miner01"

# List pending blocks (waiting for maturity)
./intcoin-cli pool_getpendingblocks

# Trigger manual payout processing
./intcoin-cli pool_triggerpayout
```

#### Miner Connection

Miners connect using standard Stratum protocol:

```bash
# Using intcoin-miner
./intcoin-miner \
    --pool \
    --pool-host=pool.example.com \
    --pool-port=3333 \
    --pool-user=int1qyouraddress.worker1 \
    --pool-password=x \
    --threads=4

# Using any Stratum-compatible miner
# URL: stratum+tcp://pool.example.com:3333
# User: int1qyouraddress.worker1
# Pass: x
```

---

### External Pool Software

Alternatively, pool operators can use external pool software that connects to INTcoin via RPC.

#### Architecture

```
┌─────────────────────────────────────────────────────────────────┐
│                        Pool Infrastructure                       │
├─────────────────────────────────────────────────────────────────┤
│  ┌──────────────┐    ┌──────────────┐    ┌──────────────┐      │
│  │   Stratum    │◄──►│  Pool Server │◄──►│   Database   │      │
│  │   Miners     │    │  (NOMP/MPOS) │    │  (Workers)   │      │
│  └──────────────┘    └──────┬───────┘    └──────────────┘      │
│                             │                                    │
│                    JSON-RPC │                                    │
│                             ▼                                    │
│                      ┌──────────────┐                           │
│                      │   intcoind   │                           │
│                      │  (Full Node) │                           │
│                      └──────────────┘                           │
└─────────────────────────────────────────────────────────────────┘
```

### GetBlockTemplate RPC (BIP22/23)

The primary interface for pool operators. Returns a block template for mining.

**Request**:
```bash
./intcoin-cli getblocktemplate '{"rules":["segwit"]}'
```

**Response**:
```json
{
  "version": 1,
  "previousblockhash": "0000000000000123abc...",
  "transactions": [
    {
      "data": "01000000...",
      "txid": "abc123...",
      "hash": "abc123...",
      "fee": 1000,
      "sigops": 1,
      "weight": 400
    }
  ],
  "coinbaseaux": {},
  "coinbasevalue": 10511363600000000,
  "target": "00000000ffff0000000000000000000000000000000000000000000000000000",
  "mintime": 1708300000,
  "mutable": ["time", "transactions", "prevblock"],
  "noncerange": "00000000ffffffff",
  "sigoplimit": 80000,
  "sizelimit": 4000000,
  "curtime": 1708300100,
  "bits": "1d00ffff",
  "height": 12345
}
```

**Key Fields**:
| Field | Description |
|-------|-------------|
| `previousblockhash` | Hash of previous block (hex) |
| `transactions` | Array of transactions to include |
| `coinbasevalue` | Block reward + fees in ints (1 INT = 100,000,000 ints) |
| `target` | Mining target (256-bit, hex) |
| `bits` | Compact difficulty target |
| `height` | Block height being mined |
| `curtime` | Current timestamp |

### submitblock RPC

Submit a solved block to the network.

**Request**:
```bash
./intcoin-cli submitblock "0100000000000000..."
```

**Response**:
- `null` on success (block accepted)
- Error string on failure (e.g., "inconclusive", "rejected", "bad-txnmrklroot")

**Example Integration**:
```python
import requests
import json

def get_block_template(rpc_url, rpc_user, rpc_pass):
    payload = {
        "jsonrpc": "2.0",
        "id": "pool",
        "method": "getblocktemplate",
        "params": [{"rules": ["segwit"]}]
    }
    response = requests.post(rpc_url,
                            json=payload,
                            auth=(rpc_user, rpc_pass))
    return response.json()["result"]

def submit_block(rpc_url, rpc_user, rpc_pass, block_hex):
    payload = {
        "jsonrpc": "2.0",
        "id": "pool",
        "method": "submitblock",
        "params": [block_hex]
    }
    response = requests.post(rpc_url,
                            json=payload,
                            auth=(rpc_user, rpc_pass))
    result = response.json()["result"]
    return result is None  # None = success
```

### Coinbase Transaction

Pool operators must construct the coinbase transaction:

1. **Version**: 4 bytes, little-endian (use version 2)
2. **Input Count**: 1 (varint)
3. **Coinbase Input**:
   - Prevout hash: 32 zero bytes
   - Prevout index: 0xFFFFFFFF
   - Script: Block height (BIP34) + extranonce + pool tag
   - Sequence: 0xFFFFFFFF
4. **Output Count**: 1+ (reward + pool fee splits)
5. **Outputs**: Standard P2PKH/P2SH outputs
6. **Locktime**: 0

**Coinbase Script Example**:
```
[height] [extranonce1] [extranonce2] [pool_tag]
```

### Pool Software Compatibility

INTcoin supports both built-in and external pool software:

| Software | Status | Notes |
|----------|--------|-------|
| **Built-in** | ✅ Recommended | Native pool server with PPLNS/PPS (v1.4.6+) |
| **NOMP** | ✅ Compatible | Node-open-mining-portal, most popular |
| **MPOS** | ✅ Compatible | Mining Portal Open Source (PHP) |
| **Yiimp** | ✅ Compatible | Multi-algo pool software |
| **CK Pool** | ✅ Compatible | High-performance C pool |
| **Custom** | ✅ Compatible | Any BIP22/23 compatible software |

### NOMP Configuration Example

```javascript
// coins/intcoin.json
{
    "name": "INTcoin",
    "symbol": "INT",
    "algorithm": "randomx",
    "peerMagic": "c0c0c0c0",
    "peerMagicTestnet": "c1c1c1c1",

    "mainnet": {
        "bech32": "int",
        "pubKeyHash": "00",
        "scriptHash": "05"
    },
    "testnet": {
        "bech32": "intc",
        "pubKeyHash": "6f",
        "scriptHash": "c4"
    }
}
```

```javascript
// pool_configs/intcoin.json
{
    "enabled": true,
    "coin": "intcoin.json",

    "address": "int1qyourpooladdress...",

    "rewardRecipients": {
        "int1qpoolowner...": 1.0
    },

    "paymentProcessing": {
        "enabled": true,
        "paymentInterval": 120,
        "minimumPayment": 1000,
        "daemon": {
            "host": "127.0.0.1",
            "port": 2211,
            "user": "poolrpc",
            "password": "poolpassword"
        }
    },

    "ports": {
        "3333": {
            "diff": 1,
            "varDiff": {
                "minDiff": 0.1,
                "maxDiff": 16,
                "targetTime": 15,
                "retargetTime": 90,
                "variancePercent": 30
            }
        },
        "3334": {
            "diff": 16,
            "varDiff": {
                "minDiff": 8,
                "maxDiff": 512,
                "targetTime": 15,
                "retargetTime": 90,
                "variancePercent": 30
            }
        }
    }
}
```

### Payout Schemes

Pool operators must implement their own payout tracking:

| Scheme | Description | Risk |
|--------|-------------|------|
| **PPS** | Pay Per Share - fixed rate per share | Pool bears variance |
| **PPLNS** | Pay Per Last N Shares - proportional | Miners bear variance |
| **SOLO** | Full block reward to finder | Highest variance |

### Block Maturity

INTcoin blocks require **100 confirmations** before coinbase outputs are spendable:

```bash
# Check if block is mature
./intcoin-cli getblock "blockhash" | grep confirmations
# Must be >= 100 to spend coinbase
```

Pool operators should track block maturity before crediting payouts.

### Additional RPC Methods for Pools

| Method | Description |
|--------|-------------|
| `getmininginfo` | Network hashrate, difficulty, block height |
| `getnetworkhashps` | Estimated network hash rate |
| `getblockchaininfo` | Chain state, sync status |
| `validateaddress` | Verify worker payout addresses |
| `sendmany` | Batch payouts to multiple addresses |
| `estimatesmartfee` | Fee estimation for payouts |

### Stratum Protocol Notes

INTcoin miners support Stratum V1 and V2:

**Stratum V1** (standard):
- Compatible with existing infrastructure
- Plain TCP or TLS
- Standard `mining.subscribe`, `mining.authorize`, `mining.notify`

**Stratum V2** (enhanced):
- Kyber1024 post-quantum encrypted transport
- Noise_NX protocol for key exchange
- Binary protocol (more efficient)
- Job declaration protocol support

**Note**: INTcoin provides Stratum *client* implementations. Pool operators must run their own Stratum *server* (e.g., via NOMP, CK Pool, or custom implementation).

### Monitoring

Track pool health via RPC:

```bash
# Network state
./intcoin-cli getmininginfo

# Recent blocks (for orphan detection)
./intcoin-cli getblockchaininfo

# Mempool (for transaction selection)
./intcoin-cli getmempoolinfo
```

---

## Configuration

### Mining Config Options

| Option | Description | Default |
|--------|-------------|---------|
| `-t, --threads` | Number of threads | Auto-detect |
| `-a, --address` | Mining address | Required (solo) |
| `--testnet` | Use testnet | false |
| `--daemon-host` | intcoind host | 127.0.0.1 |
| `--daemon-port` | intcoind RPC port | 2211 |
| `--rpc-user` | RPC username | - |
| `--rpc-password` | RPC password | - |
| `--affinity` | CPU affinity | false |
| `--batch-size` | Nonces per batch | 100 |
| `--update-interval` | Stats interval (sec) | 5 |

### Thread Configuration

**Auto-detect** (recommended):
```bash
./intcoin-miner -a int1qaddr...
# Uses all available CPU threads
```

**Manual**:
```bash
./intcoin-miner -a int1qaddr... -t 4
# Uses exactly 4 threads
```

**Optimal thread count**:
- Desktop: All cores (8-16 threads typical)
- Server: All cores (may be 32-128 threads)
- Laptop: Half cores (to prevent overheating)
- Shared system: Leave 1-2 cores free

### CPU Affinity

Binding threads to specific CPU cores can improve performance:

```bash
./intcoin-miner -a int1qaddr... --affinity
```

**Benefits**:
- Better cache utilization
- Reduced context switching
- More consistent hashrate

---

## Performance

### Hashrate Expectations

**CPU Performance** (approximate):

| CPU | Cores | Cache | Hashrate |
|-----|-------|-------|----------|
| Intel i5-10400 | 6 | 12 MB | 1.2-1.5 KH/s |
| Intel i7-10700K | 8 | 16 MB | 2.0-2.5 KH/s |
| AMD Ryzen 5 5600X | 6 | 32 MB | 3.5-4.5 KH/s |
| AMD Ryzen 7 5800X | 8 | 32 MB | 5.0-6.5 KH/s |
| AMD Ryzen 9 5950X | 16 | 64 MB | 10-13 KH/s |
| AMD EPYC 7763 | 64 | 256 MB | 40-50 KH/s |

**Factors affecting hashrate**:
- CPU architecture (newer = better)
- Cache size (larger L3 = much better)
- RAM speed (DDR4-3200+ recommended)
- Thermal throttling (good cooling essential)
- Background processes (close unnecessary apps)

### Optimization Tips

**1. Hardware**:
- Enable XMP/DOCP for faster RAM
- Ensure good cooling (CPUs run hot while mining)
- Use performance power plan (not balanced/power saver)
- Consider undervolting for efficiency

**2. Software**:
- Close unnecessary applications
- Use performance mode in BIOS
- Update CPU microcode/BIOS

**3. Mining Config**:
```bash
# Optimal configuration example
./intcoin-miner \\
    -a int1qaddr... \\
    -t 16 \\              # All cores
    --affinity \\        # CPU affinity
    --batch-size=500 \\  # Larger batches
    --update-interval=30 # Less frequent updates
```

### Power Consumption

Mining is CPU-intensive and consumes significant power:

| System | Power Draw | Cost/Day (USD) |
|--------|------------|----------------|
| Desktop (100W) | 2.4 kWh | $0.30-0.50 |
| Workstation (250W) | 6.0 kWh | $0.75-1.25 |
| Server (500W) | 12.0 kWh | $1.50-2.50 |

*Assumes $0.12/kWh electricity cost*

**Calculate profitability**:
```
Daily Revenue = (Your Hashrate / Network Hashrate) × Daily Blocks × Block Reward
Daily Profit = Daily Revenue - Power Cost
```

---

## Troubleshooting

### Low Hashrate

**Problem**: Hashrate lower than expected

**Solutions**:
1. Check CPU temperature (thermal throttling)
2. Close background applications
3. Verify correct number of threads
4. Enable CPU affinity
5. Update BIOS/microcode
6. Check RAM speed (enable XMP)

### Miner Crashes

**Problem**: Miner stops unexpectedly

**Solutions**:
1. Check RAM (RandomX needs 2-8 GB)
2. Verify intcoind is running (solo mining)
3. Check RPC credentials
4. Review error logs
5. Ensure stable power supply

### Connection Issues

**Problem**: Cannot connect to daemon

**Solutions**:
1. Verify hostname/IP address
2. Check port number (2211 for daemon RPC, 2210 for P2P)
3. Verify firewall settings
4. Test with telnet/nc
5. Check RPC credentials

### NAT/Network Issues

**Problem**: Node not accepting inbound P2P connections

**Solutions**:
1. Enable UPnP in `intcoin.conf`: `upnp=1`
2. Check UPnP status: `./intcoin-cli getportmapping`
3. Manually forward port 2210 (mainnet) or 12210 (testnet) on your router

**Problem**: Dynamic IP causes reconnection issues

**Solutions**:
1. Enable STUN-based IP monitoring:
   ```bash
   ./intcoin-cli setipmonitor '{"stun_enabled": true, "auto_reconnect": true}'
   ```
2. Check current external IP: `./intcoin-cli getexternalip`
3. View IP change statistics: `./intcoin-cli getipchangestats`

See [MINER_GUIDE.md](MINER_GUIDE.md#nat-and-port-forwarding-v159) for detailed NAT configuration.

---

## Statistics

### Real-time Stats

The miner displays:

```
========================================
[Mining] Hashrate: 5.23 KH/s | Blocks: 0 | Uptime: 3600s
========================================
```

**Metrics**:
- **Hashrate**: Current hash rate
- **Blocks**: Blocks found (solo mining)
- **Hashes**: Total hashes computed
- **Accepted/Rejected**: Share acceptance rate
- **Uptime**: Total mining time

### Final Statistics

When stopping:

```
========================================
Mining Statistics:
========================================
Total Hashes: 18,828,000
Blocks Found: 1
Shares Submitted: 1,234
Shares Accepted: 1,220
Shares Rejected: 14
Average Hashrate: 5.23 KH/s
Uptime: 3600 seconds
========================================
```

---

## P2P Mining Mode

The standalone miner supports direct P2P connection to network nodes without requiring a local `intcoind` instance.

### Starting P2P Mode

```bash
# Connect to mainnet node
./intcoin-miner -p2p -connect=51.155.97.192:2210 -address=<addr> -threads=4

# Connect to testnet node
./intcoin-miner -p2p -connect=51.155.97.192:12210 -address=<addr> -threads=4 -testnet
```

### P2P Client Configuration

```cpp
mining::P2PClientConfig config;
config.host = "51.155.97.192";
config.port = 2210;
config.testnet = false;  // Set to true for testnet
config.useV2Transport = true;  // Encrypted Kyber1024 transport
```

### Block Subsidy Calculation

The P2P client automatically calculates the correct block subsidy using consensus parameters:

```cpp
// CreateP2PBlockTemplate uses proper consensus params
std::optional<P2PBlockTemplate> tmpl = CreateP2PBlockTemplate(client, coinbaseScript);

// Internally:
// - Mainnet: uses Consensus::MainnetParams().GetBlockSubsidy(height)
// - Testnet: uses Consensus::TestnetParams().GetBlockSubsidy(height)
```

The subsidy follows the halving schedule defined in consensus parameters. The `IsTestnet()` method determines which parameters to use:

```cpp
if (client.IsTestnet()) {
    params = Consensus::TestnetParams();
} else {
    params = Consensus::MainnetParams();
}
CAmount subsidy = params.GetBlockSubsidy(height);
```

### P2P Mode Features

- **No local daemon required** - Connect directly to any full node
- **V2 encrypted transport** - Kyber1024 post-quantum handshake
- **Automatic header sync** - Tracks chain tip for new work
- **Direct block submission** - Submit solved blocks immediately
- **Proper consensus validation** - Uses correct subsidy for network

---

## Implementation Status

**Current Status**: ✅ 100% Complete - Production Ready

**Completed** ✅:
- Mining header (mining.h) with full API
- Multi-threaded mining manager architecture
- Mining statistics tracking
- Standalone miner executable (intcoin-miner.cpp)
- **GetBlockTemplate RPC** - Block template generation with coinbase creation
- **Solo Mining** - Direct mining to daemon using getblocktemplate/submitblock
- CMake build integration
- Documentation

**Ready for Deployment**:
- ✅ Solo miners can mine blocks to their addresses
- ✅ Block rewards distributed correctly
- ✅ Variable difficulty working

---

## See Also

- [CONSENSUS.md](CONSENSUS.md) - RandomX and difficulty adjustment
- [RPC.md](RPC.md) - RPC API for mining commands

---

**Last Updated**: February 28, 2026
**Status**: Complete - v1.5.3 Production Ready with 57 tests and 192 RPC methods
