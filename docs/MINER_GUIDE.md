# INTcoin Standalone Miner Guide

## Overview

The INTcoin standalone miner is a high-performance CPU miner using RandomX proof-of-work algorithm with advanced features for optimal solo mining performance.

---

## Features

### Core Features
✅ **Multi-threaded mining** - Auto-detects optimal thread count
✅ **Solo mining** - Mine directly to intcoind
✅ **Configuration files** - Easy setup with .conf files
✅ **Enhanced logging** - Detailed logs with timestamps
✅ **Real-time statistics** - Hashrate and block statistics
✅ **CPU affinity** - Pin threads to specific cores
✅ **Benchmark mode** - Test hardware performance

### Performance Features
- **RandomX optimizations** - Hardware-specific tuning
- **Huge pages support** - Improved cache efficiency
- **Batch processing** - Configurable nonce batching
- **Priority control** - CPU priority management

---

## Installation

### Build from Source

```bash
cd intcoin
mkdir build && cd build
cmake ..
make intcoin-miner
```

Binary location: `build/bin/intcoin-miner`

---

## Quick Start

### Solo Mining

```bash
./intcoin-miner \
  --address=int1qxy2kgdygjrsqtzq2n0yrf2493p83kkfjhx0wlh \
  --rpc-user=user \
  --rpc-password=pass \
  --threads=4
```

### Using Configuration File

```bash
# Generate sample config
./intcoin-miner --generate-config miner.conf

# Edit miner.conf with your settings

# Run miner
./intcoin-miner --config=miner.conf
```

---

## Configuration File

### Sample miner.conf

```ini
# INTcoin Miner Configuration

# General Settings
threads=4
address=int1qxy2kgdygjrsqtzq2n0yrf2493p83kkfjhx0wlh
testnet=false
update_interval=5
verbose=false
log_file=miner.log

# Solo Mining
daemon_host=127.0.0.1
daemon_port=2211
rpc_user=user
rpc_password=pass

# Performance
batch_size=100
affinity=true
priority=0
huge_pages=false

# Advanced
benchmark=false
```

---

## Command Line Options

### General Options
```
-h, --help              Show help message
-v, --version           Show version
-c, --config=<file>     Load configuration file
--generate-config       Generate sample config file
-t, --threads=<n>       Number of threads (0=auto)
-a, --address=<addr>    Mining address
--testnet               Use testnet
--verbose               Enable verbose logging
--log=<file>            Log file path
```

### Solo Mining Options
```
--daemon-host=<host>    intcoind RPC host (default: 127.0.0.1)
--daemon-port=<port>    intcoind RPC port (default: 2211)
--rpc-user=<user>       RPC username
--rpc-password=<pass>   RPC password
--retry-delay=<sec>     Retry delay on connection failure (default: 5)
--connect-only          Enable connect-only mode on daemon
```

### Performance Options
```
--affinity              Enable CPU affinity
--batch-size=<n>        Nonces per batch (default: 100)
--priority=<n>          CPU priority (0=normal, 1=below, 2=idle)
--huge-pages            Enable huge pages (requires root)
--update-interval=<n>   Stats update interval in seconds (default: 5)
```

### Advanced Options
```
--benchmark             Benchmark mode (60 seconds)
--benchmark-duration=<n> Benchmark duration in seconds
--max-retries=<n>       Maximum connection retries (default: 3)
--retry-pause=<n>       Pause between retries in seconds (default: 5)
```

---

## Performance Tuning

### Thread Count

**Auto-detect** (recommended):
```bash
--threads=0
```

**Manual (CPU cores minus 1)**:
```bash
# For 8-core CPU
--threads=7
```

### CPU Affinity

Pins threads to specific CPU cores for better cache locality:
```bash
--affinity
```

### Huge Pages

Improves RandomX performance (requires root/administrator):

**Linux**:
```bash
sudo sysctl -w vm.nr_hugepages=3072
sudo ./intcoin-miner --huge-pages ...
```

### NUMA Support (Multi-Socket Servers)

For multi-socket servers with NUMA (Non-Uniform Memory Access) architecture, the miner can optimize thread placement for better memory locality. This is typically only relevant for high-end server hardware with 2+ CPU sockets.

**Installing NUMA support (Linux)**:
```bash
# Debian/Ubuntu
sudo apt install libnuma-dev

# Fedora/RHEL
sudo dnf install numactl-devel

# Then rebuild the miner
cd build && cmake .. && make intcoin-miner
```

**Verify NUMA is enabled**:
```bash
# Check build output for "Found libnuma"
cmake .. 2>&1 | grep -i numa
```

**When NUMA support is enabled**:
- Miner detects NUMA topology automatically
- Threads are distributed across NUMA nodes
- Memory allocation is NUMA-aware for better cache locality

**When to use NUMA**:
- Multi-socket servers (2+ physical CPUs)
- AMD EPYC or Intel Xeon servers
- Typically 5-15% performance improvement on NUMA systems

**Note**: Most desktop/consumer CPUs are single-socket and don't benefit from NUMA support. The miner works correctly without libnuma - it simply treats the system as a single NUMA node.

### Priority Settings

```bash
--priority=0  # Normal priority (default)
--priority=1  # Below normal (less CPU impact)
--priority=2  # Idle priority (background mining)
```

### Batch Size

Larger batch sizes reduce overhead but increase latency:
```bash
--batch-size=100  # Default, good balance
--batch-size=1000 # Better for high-end CPUs
--batch-size=10   # Better for low-end CPUs
```

---

## Benchmarking

Test your hardware performance:

```bash
./intcoin-miner --benchmark --threads=4

# Or via config
benchmark=true
benchmark_duration=60
```

Output example:
```
========================================
Benchmark Results
========================================
Duration: 60 seconds
Threads: 4
Total Hashes: 3,600,000
Average Hashrate: 60.00 KH/s
Peak Hashrate: 62.45 KH/s
========================================
```

---

## Monitoring

### Real-time Statistics

The miner displays periodic updates:

```
[2025-12-23 15:30:45.123] [INFO]    Hashrate: 58.32 KH/s | Avg: 57.89 KH/s | Total: 3.45M hashes
[2025-12-23 15:30:50.456] [INFO]    Share accepted | Total: 42/45 (93.3%)
```

### Log Files

Enable logging to file:
```bash
--log=miner.log
```

Log format:
```
[2025-12-23 15:30:45.123] [INFO]    Starting miner...
[2025-12-23 15:30:45.456] [INFO]    Connected to daemon
[2025-12-23 15:30:45.789] [DEBUG]   New job: abc123 | Height: 12345
[2025-12-23 15:31:12.345] [INFO]    Share accepted | Total: 1/1 (100.0%)
```

---

## Troubleshooting

### Connection Issues

**Problem**: "Failed to connect to daemon"
```bash
# Check if intcoind is running
./intcoind getinfo

# Check RPC credentials
./intcoind getinfo --rpcuser=user --rpcpassword=pass
```

### Performance Issues

**Low hashrate**:
1. Enable CPU affinity: `--affinity`
2. Enable huge pages: `--huge-pages`
3. Adjust thread count: `--threads=<optimal>`
4. Increase batch size: `--batch-size=1000`

**Block not accepted**:
1. Check network connection to daemon
2. Verify daemon is synced
3. Check for stale blocks

### Error Messages

**"Invalid mining address"**
- Verify address format starts with `int1q` (mainnet) or `tint1q` (testnet)
- Check address checksum

**"Unauthorized"**
- Verify RPC credentials
- Check intcoind RPC settings

**"Job timeout"**
- Daemon may be busy
- Check network connection
- Verify daemon is responding

---

## NAT and Port Forwarding

Most home miners operate behind a NAT router with a dynamically assigned IP address. INTcoin includes automatic solutions for these scenarios.

### Automatic Port Forwarding (UPnP/NAT-PMP)

INTcoin can automatically configure your router to forward the P2P port:

**Enable in configuration** (`intcoin.conf`):
```ini
# Enable automatic port mapping
upnp=1
```

**Or via RPC**:
```bash
# Enable UPnP and NAT-PMP port mapping
./intcoin-cli setportmapping '{"enabled": true, "upnp_enabled": true, "natpmp_enabled": true}'

# Check status
./intcoin-cli getportmapping
```

**Supported protocols**:
- **UPnP IGDv2** - Modern routers (preferred)
- **UPnP IGDv1** - Legacy routers
- **NAT-PMP** - Apple AirPort, BSD-based routers

### Manual Port Forwarding

If automatic port forwarding doesn't work, configure your router manually:

| Port | Protocol | Purpose |
|------|----------|---------|
| 2210 | TCP | P2P (mainnet) |
| 2211 | TCP | RPC (mainnet, local only) |
| 12210 | TCP | P2P (testnet) |
| 12211 | TCP | RPC (testnet, local only) |

**Router configuration steps**:
1. Access your router's admin interface (usually `192.168.1.1` or `192.168.0.1`)
2. Find "Port Forwarding" or "NAT" settings
3. Add a rule: External port `2210` → Internal IP (your miner) port `2210` (TCP)
4. Save and apply

### Dynamic IP Monitoring (STUN)

If your ISP assigns a dynamic IP that changes periodically, INTcoin can automatically detect changes and reconnect:

**Check your external IP**:
```bash
./intcoin-cli getexternalip
# Returns: {"ip": "1.2.3.4", "port": 2210, "discovery_method": "stun", "confirmed": true}
```

**Enable automatic IP monitoring**:
```bash
# Enable STUN-based IP monitoring with 60-second checks
./intcoin-cli setipmonitor '{
  "enabled": true,
  "stun_enabled": true,
  "stun_check_interval": 60,
  "auto_reconnect": true,
  "auto_reannounce": true
}'
```

**Monitor IP change statistics**:
```bash
./intcoin-cli getipchangestats
# Returns: {"ip_changes_detected": 2, "stun_checks_performed": 48,
#           "stun_checks_failed": 0, "current_ip": "1.2.3.4"}
```

**Force an immediate IP check**:
```bash
./intcoin-cli checkipchange true  # true = use STUN
```

### Configuration Options

Add to `intcoin.conf`:
```ini
# UPnP/NAT-PMP automatic port mapping
upnp=1

# Manual external IP (if known and static)
# externalip=1.2.3.4

# STUN servers for IP discovery (defaults are usually sufficient)
# stunserver=stun.l.google.com:19302

# Enable IP change monitoring (recommended for dynamic IP)
# Configured via setipmonitor RPC after startup
```

### Troubleshooting NAT Issues

**Problem**: "Node not accepting inbound connections"
1. Check if port 2210 is open: `./intcoin-cli getnetworkinfo` (look for `localaddresses`)
2. Verify UPnP status: `./intcoin-cli getportmapping`
3. Test port externally: https://www.yougetsignal.com/tools/open-ports/

**Problem**: "IP changes cause mining downtime"
1. Enable STUN monitoring with short intervals
2. Use connect-only mode to a trusted node (see below)

**Problem**: "UPnP not working"
1. Check if router supports UPnP (usually in router admin panel)
2. Enable UPnP on router if disabled
3. Try NAT-PMP: `./intcoin-cli setportmapping '{"natpmp_enabled": true}'`
4. Fall back to manual port forwarding

**Problem**: "Mining on local network only"
- For miners connecting to a local full node, NAT configuration is not needed
- Use `daemon_host=192.168.x.x` pointing to your local full node

---

## Connect-Only Mode

### Overview

Connect-only mode is designed for standalone miners connecting to a trusted full node. When enabled, the daemon:
- Disables automatic peer discovery (no DNS/seed queries)
- Closes the listen socket (no inbound connections)
- Maintains only manual outbound connections

This reduces overhead for miners who only need to submit blocks to a specific trusted node.

### Enabling Connect-Only Mode

#### Via RPC

```bash
# Connect to your trusted node first
./intcoin-cli addnode "51.155.97.192:2210" "add"

# Enable connect-only mode
./intcoin-cli setconnectonly true

# Verify status
./intcoin-cli getconnectonlystatus
```

#### Via Configuration

Add to your `intcoin.conf`:
```ini
# Connect to trusted node only
connect=51.155.97.192:2210

# The setconnectonly RPC can then be called after startup
```

### Use Cases

**Standalone Miner Setup:**
1. Run `intcoind` connected to your trusted full node
2. Enable connect-only mode to reduce network overhead
3. Run `intcoin-miner` pointing to local daemon
4. Blocks submitted to your trusted node for propagation

**Benefits:**
- Reduced CPU/memory usage (no peer discovery overhead)
- No inbound connection handling
- Simplified firewall rules (no incoming ports needed)
- Focused connection to trusted infrastructure

### Security Considerations

- Only use connect-only mode when connecting to your own trusted node
- Ensure your trusted node is well-connected to the network
- Monitor your trusted node's connection health
- Consider running multiple trusted nodes for redundancy

---

## Security

### Best Practices

1. **Use strong RPC passwords**
   ```ini
   rpc_password=veryStrongPassword123!@#
   ```

2. **Restrict RPC access**
   ```bash
   # intcoind configuration
   rpcallowip=127.0.0.1
   rpcbind=127.0.0.1
   ```

3. **Use encrypted connections**
   - The miner uses V2 encrypted transport (Kyber1024 + ChaCha20-Poly1305)

4. **Monitor resource usage**
   ```bash
   # Linux/macOS
   top -p $(pgrep intcoin-miner)
   ```

5. **Keep software updated**
   ```bash
   git pull
   cmake --build build --target intcoin-miner
   ```

---

## Examples

### Home Mining Setup

```ini
# miner.conf
threads=6
address=int1qxy2kgdygjrsqtzq2n0yrf2493p83kkfjhx0wlh
daemon_host=127.0.0.1
daemon_port=2211
rpc_user=user
rpc_password=password
affinity=true
priority=1
update_interval=10
log_file=miner.log
```

### Server Mining Setup

```ini
# server-miner.conf
threads=0  # Auto-detect
address=int1qxy2kgdygjrsqtzq2n0yrf2493p83kkfjhx0wlh
daemon_host=127.0.0.1
daemon_port=2211
rpc_user=user
rpc_password=password
affinity=true
huge_pages=true
batch_size=1000
update_interval=5
verbose=true
log_file=/var/log/intcoin/miner.log
```

### Testnet Mining

```bash
./intcoin-miner \
  --testnet \
  --address=tint1qxy2kgdygjrsqtzq2n0yrf2493p83kkfjhx0wlh \
  --daemon-port=12211 \
  --rpc-user=test \
  --rpc-password=test \
  --threads=2
```

---

## API Reference

### Enhanced Logger API

```cpp
#include "miner_logger.h"

MinerLogger logger("miner.log", true);  // verbose=true

logger.Info("Starting miner");
logger.Debug("Detailed debug info");
logger.Warning("Connection slow");
logger.Error("Failed to connect");

logger.LogHashrate(1000000, 58.3, 57.9);
logger.LogBlockFound(12345, "abc123...", 54321);
```

### Configuration API

```cpp
#include "miner_config.h"

MinerConfig config;

// Load from file
if (!config.LoadFromFile("miner.conf")) {
    std::cerr << "Failed to load config\n";
}

// Generate sample
MinerConfig::GenerateSampleConfig("miner-sample.conf");

// Save current config
config.SaveToFile("miner.conf");
```

---

## Performance Benchmarks

### Hardware Performance (RandomX)

| CPU | Cores | Hashrate | Power | Efficiency |
|-----|-------|----------|-------|------------|
| AMD Ryzen 9 5950X | 16 | ~18 KH/s | 142W | 126 H/W |
| Intel i9-12900K | 16 | ~16 KH/s | 125W | 128 H/W |
| AMD Ryzen 7 5800X | 8 | ~10 KH/s | 105W | 95 H/W |
| Intel i7-11700K | 8 | ~8 KH/s | 125W | 64 H/W |
| AMD Ryzen 5 5600X | 6 | ~7 KH/s | 65W | 108 H/W |

*Note: Actual performance varies based on RAM speed, configuration, and system load*

---

## FAQ

**Q: Can I mine on a laptop?**
A: Yes, but use lower priority and fewer threads to avoid overheating.

**Q: Does GPU mining work?**
A: RandomX is optimized for CPUs. GPUs are not efficient for RandomX.

**Q: What's the minimum hardware requirement?**
A: 4GB RAM, dual-core CPU minimum. 16GB RAM recommended for optimal performance.

**Q: How much can I earn?**
A: Earnings depend on network hashrate, block reward, and your hardware. Use a mining calculator.

**Q: Can I mine to an exchange address?**
A: Not recommended. Use a personal wallet for better security.

**Q: What is solo mining?**
A: Solo mining means mining blocks directly to your own wallet without sharing rewards. You receive the full block reward when you find a block.

---

## Support

- **Documentation**: https://github.com/intcoin/intcoin/tree/main/docs
- **Discord**: https://discord.gg/Y7dX4Ps2Ha
- **Forum**: https://forum.international-coin.org
- **Issue Tracker**: https://github.com/intcoin/intcoin/issues

---

**Last Updated**: March 3, 2026
**Miner Version**: 1.5.7
**Test Suite**: 57 comprehensive tests
**RPC Methods**: 192 total
