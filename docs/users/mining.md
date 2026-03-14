# INTcoin Mining Guide

## Overview

INTcoin uses RandomX proof-of-work, specifically designed for CPU mining. This ensures fair distribution as GPUs and ASICs provide no meaningful advantage.

## Requirements

- **CPU**: Any modern x86-64 processor
- **RAM**: Minimum 4GB free (RandomX dataset)
- **OS**: Linux, macOS, or Windows

## Mining Options

### 1. GUI Mining (intcoin-qt)

The simplest way to mine:

1. Start `intcoin-qt`
2. Let the blockchain sync completely
3. Go to the **Mining** tab
4. Enter your receiving address (or use wallet address)
5. Set threads (recommended: leave 1-2 cores free for system)
6. Click **Start Mining**

### 2. Integrated Daemon Mining (intcoind)

Mine while running a full node:

```bash
# Start daemon with mining enabled
./intcoind -gen -genthreads=4

# Or enable via RPC
./intcoin-cli setgenerate true 4
```

Check mining status:
```bash
./intcoin-cli getmininginfo
```

### 3. Standalone Miner (intcoin-miner)

The standalone miner supports two connection modes:

#### RPC Mode (default)

Connect to a running intcoind via RPC:

```bash
./intcoin-miner -address=int1q... -threads=4 \
    -rpcuser=user -rpcpassword=pass
```

RPC mode requires intcoind to be running with RPC enabled.

#### P2P Mode (standalone)

Mine without running intcoind by connecting directly to network peers:

```bash
./intcoin-miner -p2p -connect=51.155.97.192:2210 \
    -address=int1q... -threads=4
```

P2P mode connects to a network node, syncs headers, and mines independently. This is ideal for:
- Dedicated mining machines
- Environments where running a full node is impractical
- Reduced setup complexity

**P2P Mode Features:**
- V2 encrypted transport (Kyber1024 key exchange)
- Automatic header synchronization
- Direct block submission to network
- No intcoind dependency

#### Command-Line Options

**Connection Mode (choose one):**
```
RPC Mode (default):
  -rpcconnect=<ip>     RPC server address (default: 127.0.0.1)
  -rpcport=<port>      RPC port (default: 2211)
  -rpcuser=<user>      RPC username
  -rpcpassword=<pass>  RPC password

P2P Mode:
  -p2p                 Enable P2P mode (no intcoind required)
  -connect=<ip:port>   Node to connect to (required for -p2p)
  -nov2                Disable V2 encrypted transport
```

**General Options:**
```
  -address=<addr>      Mining reward address (required)
  -threads=<n>         Number of mining threads (default: 1)
  -testnet             Mine on testnet
  -regtest             Mine on regtest
  -benchmark           Run hashrate benchmark and exit
```

#### Examples

RPC mode (local intcoind):
```bash
./intcoin-miner -address=int1q... -rpcuser=user -rpcpassword=pass
```

P2P mode (standalone):
```bash
./intcoin-miner -p2p -connect=51.155.97.192:2210 -address=int1q... -threads=4
```

P2P mode with V1 transport:
```bash
./intcoin-miner -p2p -connect=74.208.112.43:2210 -nov2 -address=int1q...
```

Testnet P2P mode:
```bash
./intcoin-miner -testnet -p2p -connect=51.155.97.192:12210 -address=tint1q...
```

## Mining Configuration

### Thread Count

More threads = more hashrate, but also more heat and power usage.

Recommended settings:
- Desktop PC: Leave 2 cores for system
- Dedicated miner: All cores
- Laptop: 50% of cores (thermal concerns)

### Memory Modes

RandomX has different memory modes:

- **Fast mode** (default): Uses 4GB RAM, highest hashrate
- **Light mode**: Uses 256MB RAM, ~50% hashrate

Light mode activates automatically if RAM is insufficient.

## Expected Hashrates

Approximate hashrates per thread:

| CPU | H/s per thread |
|-----|----------------|
| AMD Ryzen 9 5950X | ~1400 |
| AMD Ryzen 7 5800X | ~1300 |
| Intel i9-12900K | ~1100 |
| Intel i7-10700K | ~900 |
| AMD Ryzen 5 3600 | ~800 |
| Intel i5-10400 | ~700 |

Total hashrate = per-thread rate × thread count

## Block Rewards

| Block Height | Reward |
|--------------|--------|
| 0 - 1,051,199 | 105,113,636 INT |
| 1,051,200 - 2,102,399 | 52,556,818 INT |
| 2,102,400 - 3,153,599 | 26,278,409 INT |
| ... | (halves every 1,051,200 blocks) |

Block time target: 2 minutes (120 seconds)

## Pool Mining

Pool mining is supported via Stratum protocol. Configure your miner:

```bash
./intcoin-miner --pool=stratum+tcp://pool.example.com:3333 \
                --user=int1q...your_address \
                --pass=x
```

See pool documentation for specific settings.

## Monitoring

### Via RPC

```bash
# Mining status
./intcoin-cli getmininginfo

# Network hashrate
./intcoin-cli getnetworkhashps

# Block template info
./intcoin-cli getblocktemplate
```

### Miner Output

The standalone miner shows:
```
[Mining] Height: 1234 | Hashrate: 4500 H/s | Hashes: 1000000 | Blocks: 2
```

## Optimization Tips

1. **Disable hyperthreading**: One thread per physical core often performs better
2. **Use huge pages**: Improves RandomX performance significantly
3. **Keep cool**: High temperatures cause CPU throttling
4. **Close other applications**: Free up RAM for the full RandomX dataset

### Enabling Huge Pages

**Linux:**
```bash
sudo sysctl -w vm.nr_hugepages=1280
```

Add to `/etc/sysctl.conf` for persistence:
```
vm.nr_hugepages=1280
```

**Windows:**
1. Run `gpedit.msc`
2. Navigate to: Computer Configuration > Windows Settings > Security Settings > Local Policies > User Rights Assignment
3. Add your user to "Lock pages in memory"
4. Reboot

## Troubleshooting

### "RandomX dataset not initialized"

Ensure you have 4GB+ free RAM. Close other applications or use light mode.

### Low hashrate

1. Check CPU temperature (may be throttling)
2. Ensure huge pages are enabled
3. Check for background processes consuming CPU

### "Block rejected"

Usually means another miner found the block first. This is normal competition.

### Connection issues

1. Check firewall settings
2. Try different seed nodes
3. Ensure port 2210 is accessible

## Security Considerations

- Mining to a hot wallet is convenient but less secure
- For large operations, consider mining to a hardware wallet address
- Monitor your mining address for incoming transactions
