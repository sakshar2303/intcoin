# INTcoin CLI (intcoin-cli)

**Version**: 1.0.0
**Last Updated**: March 3, 2026
**Total Commands**: 193

This document describes the INTcoin command-line interface client.

---

## Overview

`intcoin-cli` is a JSON-RPC client for interacting with the INTcoin daemon (`intcoind`). It supports:

- All standard RPC commands
- Multiple output formats (JSON, compact, raw, table)
- Interactive mode (REPL)
- Batch command execution
- Shell completions (bash, zsh, fish)
- Multi-wallet support
- IPv4 and IPv6 connections

---

## Basic Usage

```bash
# Get blockchain info
intcoin-cli getblockchaininfo

# Get block count
intcoin-cli getblockcount

# Get help for a command
intcoin-cli help sendtoaddress

# Connect to testnet
intcoin-cli -testnet getblockchaininfo

# Use a specific wallet
intcoin-cli -rpcwallet=mywallet getbalance
```

---

## Connection Options

| Option | Description | Default |
|--------|-------------|---------|
| `-rpcconnect=<ip>` | RPC server IP address | 127.0.0.1 |
| `-rpcport=<port>` | RPC server port | Network-specific |
| `-rpcuser=<user>` | RPC username | (from config) |
| `-rpcpassword=<pass>` | RPC password | (from config) |
| `-rpcwallet=<name>` | Wallet name for multi-wallet | (none) |
| `-rpctimeout=<secs>` | Connection timeout in seconds | 30 |
| `-6` | Use IPv6 | false |

### Default Ports

| Network | Default RPC Port |
|---------|-----------------|
| Mainnet | 2211 |
| Testnet | 12211 |
| Regtest | 18443 |
| Signet | 38332 |

---

## Network Selection

| Option | Description |
|--------|-------------|
| `-mainnet` | Use mainnet (default) |
| `-testnet` | Use testnet |
| `-regtest` | Use regtest |
| `-signet` | Use signet |

---

## Output Formats

### JSON (Default)

Pretty-printed JSON with colors in terminal:

```bash
intcoin-cli -json getblockchaininfo
```

Output:
```json
{
  "chain": "main",
  "blocks": 123456,
  "headers": 123456,
  ...
}
```

### Compact JSON

Single-line JSON output:

```bash
intcoin-cli -compact getblockchaininfo
```

Output:
```json
{"chain":"main","blocks":123456,...}
```

### Raw

Raw values only, no JSON formatting. Useful for scripting:

```bash
intcoin-cli -raw getblockcount
```

Output:
```
123456
```

For arrays:
```bash
intcoin-cli -raw listtransactions
```

Output:
```
txid1
txid2
txid3
```

For objects:
```bash
intcoin-cli -raw getwalletinfo
```

Output:
```
walletname=default
balance=10.5
txcount=42
```

### Table

Table format for array results:

```bash
intcoin-cli -table getpeerinfo
```

Output:
```
ID    ADDR              VERSION    SUBVER
----  ----------------  ---------  ---------------
1     192.168.1.100     70003      /INTcoin Core:1.0.0/
2     192.168.1.101     70003      /INTcoin Core:1.0.0/
```

---

## Color Output

| Option | Description |
|--------|-------------|
| `-color` | Enable color output (default if terminal) |
| `-nocolor` | Disable color output |

Colors are automatically disabled when piping to another command.

---

## Input Options

### Read Parameters from Stdin

```bash
echo '["arg1", "arg2"]' | intcoin-cli -stdin sendcommand
```

### Read RPC Password from Stdin

```bash
echo 'mypassword' | intcoin-cli -stdinrpcpass getblockcount
```

### Read Wallet Passphrase from Stdin

```bash
echo 'walletpass' | intcoin-cli -stdinwalletpassphrase walletpassphrase 600
```

### Named Parameters

```bash
intcoin-cli -named sendtoaddress address="int1..." amount=1.5 comment="Payment"
```

---

## Special Modes

### -getinfo

Combined blockchain, network, and wallet information:

```bash
intcoin-cli -getinfo
```

Output includes:
- `chain`, `blocks`, `headers`, `difficulty`
- `version`, `connections`, `connections_in`, `connections_out`
- `balance`, `unconfirmed_balance` (if wallet loaded)

### -netinfo

Detailed peer connection statistics:

```bash
intcoin-cli -netinfo
```

Output includes:
- Total connections, inbound/outbound breakdown
- Network type distribution (IPv4, IPv6, Tor, I2P)
- Block-relay-only vs full-relay connections

### -addrinfo

Address manager information:

```bash
intcoin-cli -addrinfo
```

Output includes:
- Total addresses known
- Address counts by network type
- Local addresses

### -generate

Generate blocks (regtest/testnet only):

```bash
# Generate 1 block
intcoin-cli -generate

# Generate 10 blocks
intcoin-cli -generate -nblocks=10

# Generate to specific address
intcoin-cli -generate -nblocks=5 -address=int1...
```

---

## Interactive Mode

Start an interactive REPL session:

```bash
intcoin-cli -interactive
# or
intcoin-cli -i
```

Features:
- Command history (saved to `~/.intcoin/.cli_history`)
- Tab completion for commands
- Built-in commands: `help`, `history`, `connect`, `clear`, `quit`

Example session:
```
intcoin> getblockcount
123456
intcoin> help sendtoaddress
sendtoaddress "address" amount ( "comment" "comment_to" ...
intcoin> quit
Goodbye!
```

---

## Batch Mode

Execute multiple commands from a file:

```bash
intcoin-cli -batch commands.txt
```

Or from stdin:
```bash
cat commands.txt | intcoin-cli -batch
```

### Batch File Format

One command per line, `#` for comments:

```bash
# Get blockchain info
getblockchaininfo

# Get network info
getnetworkinfo

# List recent transactions
listtransactions "*" 10
```

---

## Shell Completion

### Bash

Add to `~/.bashrc`:

```bash
eval "$(intcoin-cli --completion bash)"
```

Or save to a file:

```bash
intcoin-cli --completion bash > /etc/bash_completion.d/intcoin-cli
```

### Zsh

Add to `~/.zshrc`:

```zsh
eval "$(intcoin-cli --completion zsh)"
```

### Fish

```fish
intcoin-cli --completion fish > ~/.config/fish/completions/intcoin-cli.fish
```

---

## Configuration

### Config File

Settings can be stored in `intcoin.conf`:

```ini
rpcuser=myuser
rpcpassword=mypassword
rpcconnect=127.0.0.1
rpcport=2211
```

### Config File Location

| Platform | Default Path |
|----------|-------------|
| Linux | `~/.intcoin/intcoin.conf` |
| macOS | `~/Library/Application Support/INTcoin/intcoin.conf` |
| Windows | `%APPDATA%\INTcoin\intcoin.conf` |

Override with `-datadir` or `-conf`:

```bash
intcoin-cli -datadir=/custom/path getblockcount
intcoin-cli -conf=/path/to/custom.conf getblockcount
```

---

## Error Handling

### Connection Errors

```
error: Cannot connect to intcoind at 127.0.0.1:2211
Make sure intcoind is running with RPC enabled.
```

### RPC Errors

```
error (code -28): Loading block index...
```

Common error codes:
| Code | Description |
|------|-------------|
| -1 | Miscellaneous error |
| -4 | Wallet error |
| -5 | Invalid address or key |
| -6 | Insufficient funds |
| -13 | Wallet needs unlock |
| -14 | Incorrect passphrase |
| -18 | Wallet not found |
| -28 | Node in warmup |
| -32601 | Method not found |

---

## Additional Commands

### Testing Commands

#### echo / echojson

Echo back command arguments for testing:

```bash
# Simple echo
intcoin-cli echo "Hello, INTcoin!"

# JSON echo (preserves JSON structure)
intcoin-cli echojson '{"test": "data"}'
```

**Use cases:**
- Testing CLI argument parsing
- Verifying JSON serialization
- Debugging command formatting

---

### Regtest Testing Commands

#### setmocktime

Set the internal time on regtest network:

```bash
# Set mock time to specific Unix timestamp
intcoin-cli setmocktime 1609459200

# Advance time by N seconds (relative)
intcoin-cli setmocktime "$(date +%s) + 3600" | bc
```

**Use cases:**
- Simulate time-based features (timelocks, expiries)
- Test block timestamps
- Create deterministic test scenarios

#### mockscheduler

Control the mock scheduler for regtest block generation:

```bash
# Get current scheduler status
intcoin-cli mockscheduler

# Advance scheduler by N seconds
intcoin-cli mockscheduler advance 3600
```

**Use cases:**
- Testing time-dependent transaction validation
- Simulating network delays
- Testing relative timelocks

---

### Wallet Configuration Commands

#### setwalletflag

Set wallet-level flags and configuration:

```bash
# Enable avoid_reuse flag
intcoin-cli setwalletflag avoid_reuse true

# Disable blank wallet flag
intcoin-cli setwalletflag blank_wallet false

# Check flag status
intcoin-cli getwalletinfo | grep "avoid_reuse"
```

**Available flags:**
- `avoid_reuse` - Never reuse addresses
- `blank_wallet` - Wallet initialized without keys
- `key_origin_tracking` - Track key origin metadata

#### migratewallet

Migrate wallet to newer format or update wallet metadata:

```bash
# Migrate legacy wallet to descriptor format
intcoin-cli migratewallet

# Migrate specific wallet
intcoin-cli -rpcwallet=mylegacy migratewallet
```

**Use cases:**
- Upgrade legacy wallets to descriptor-based format
- Consolidate wallet metadata
- Enable new wallet features

---

### Query and Debug Commands

#### gettxospender

Query which transaction spends a specific UTXO:

```bash
# Get spender of output at index 0 of txid
intcoin-cli gettxospender "txid" 0

# Check if output is spent
intcoin-cli gettxospender "txid" 1

# Returns spender txid or null if unspent
```

**Output:**
```json
{
  "spender": "spending_txid",
  "index": 0
}
```

#### getmempoolfeeratediagram

Get mempool fee rate distribution for visualization:

```bash
# Get fee rate distribution
intcoin-cli getmempoolfeeratediagram

# Get with specific bucket size
intcoin-cli getmempoolfeeratediagram "0.001"
```

**Output includes:**
- Fee rate buckets (in INT/byte)
- Transaction counts per bucket
- Cumulative sizes
- Percentile information

**Use cases:**
- Visualize mempool fee rates
- Choose appropriate fee rates
- Monitor network congestion

#### getrawaddrman

Debug output from address manager:

```bash
# Get raw address manager state
intcoin-cli getrawaddrman

# Includes network group distribution, bucket contents
```

**Output includes:**
- Total addresses by network type
- Bucket allocation
- Address age and reliability
- Network group diversity

**Use cases:**
- Debugging peer discovery
- Verifying address manager state
- Analyzing network topology

---

### P2P Messaging Commands

#### sendmsgtopeer

Send raw protocol message to specific peer:

```bash
# Send custom message to peer
intcoin-cli sendmsgtopeer "peer_id" "message_type" "payload"

# Example: send PING to peer 5
intcoin-cli sendmsgtopeer 5 "ping" ""

# Send GETADDR to discover new peers
intcoin-cli sendmsgtopeer 2 "getaddr" ""
```

**Parameters:**
- `peer_id` - Numeric peer ID from `getpeerinfo`
- `message_type` - Protocol message type (e.g., ping, pong, addr, inv)
- `payload` - Hex-encoded message payload

**Use cases:**
- Testing P2P protocol implementation
- Debugging peer behavior
- Network testing and development

---

### PST Processing Commands

#### descriptorprocesspst

Process Partially Signed Transaction with output descriptor:

```bash
# Decode and analyze PST
intcoin-cli descriptorprocesspst "descriptor" "pst_base64"

# Sign PST with descriptor keys
intcoin-cli descriptorprocesspst "descriptor" "pst_base64" "sign"

# Finalize PST
intcoin-cli descriptorprocesspst "descriptor" "pst_base64" "finalize"
```

**Descriptor types supported:**
- `dil5(KEY)` - Dilithium5 single-key
- `multi(K, KEY, KEY, ...)` - K-of-N multisig
- `sortedmulti(K, KEY, ...)` - Sorted multisig
- `sh(EXPR)` - Script hash wrapped

**Output:**
- Parsed PST structure
- Signature status
- Missing signatures count
- Finalized transaction (if complete)

**Use cases:**
- Hardware wallet workflows
- Multisig coordination
- Custody solutions

---

### Signer Management Commands

#### enumeratesigners

List all available signers (keys, hardware wallets, etc.):

```bash
# List all signers in default wallet
intcoin-cli enumeratesigners

# List signers in specific wallet
intcoin-cli -rpcwallet=multisig enumeratesigners
```

**Output includes:**
- Signer fingerprints
- Signer types (local, hardware)
- Available keys per signer
- Hardware device info (if applicable)

**Example output:**
```json
[
  {
    "fingerprint": "3c6cfe8f",
    "type": "local",
    "keys": 5,
    "path": "m/44'/2210'/0'"
  },
  {
    "fingerprint": "a1b2c3d4",
    "type": "hardware",
    "hardware_type": "Trezor",
    "keys": 2
  }
]
```

**Use cases:**
- Enumerate available signing keys
- Manage hardware wallets
- Create multisig wallets
- Debug signing workflows

---

## Examples

### Wallet Operations

```bash
# Create new address
intcoin-cli getnewaddress "mylabel"

# Get balance
intcoin-cli getbalance

# Send transaction
intcoin-cli sendtoaddress "int1..." 1.5

# List unspent outputs
intcoin-cli listunspent

# Bump fee (RBF)
intcoin-cli bumpfee "txid"
```

### Blockchain Queries

```bash
# Get block by height
intcoin-cli getblockhash 100
intcoin-cli getblock "blockhash"

# Get transaction
intcoin-cli getrawtransaction "txid" true

# Get mempool
intcoin-cli getrawmempool true
```

### Network Operations

```bash
# Get peer info
intcoin-cli getpeerinfo

# Add node
intcoin-cli addnode "192.168.1.100:2210" "add"

# Ban peer
intcoin-cli setban "192.168.1.100" "add" 86400
```

### Scripting Examples

```bash
# Get block count as raw number
BLOCKS=$(intcoin-cli -raw getblockcount)
echo "Current height: $BLOCKS"

# Process peer list
intcoin-cli -raw getpeerinfo | while read addr; do
    echo "Peer: $addr"
done

# Batch check multiple blocks
for i in {1..10}; do
    intcoin-cli getblockhash $i
done
```

---

## Troubleshooting

### Cannot Connect

1. Check if intcoind is running: `ps aux | grep intcoind`
2. Check RPC is enabled in `intcoin.conf`: `server=1`
3. Check firewall settings
4. Verify RPC credentials

### Authentication Failed

1. Check `rpcuser` and `rpcpassword` in config
2. Use `-stdinrpcpass` instead of command-line password
3. Verify no whitespace in credentials

### Command Not Found

1. Check command spelling: `intcoin-cli help`
2. Some commands require wallet: use `-rpcwallet=`
3. Some commands are network-specific (e.g., `generate` on regtest)

---

## Security Notes

1. **Never use `-rpcpassword` on the command line** - it's visible in process lists
2. Use `-stdinrpcpass` or config file for passwords
3. RPC should only be accessible locally by default
4. Use firewall rules if exposing RPC externally

---

## intcoin-wallet (Standalone Wallet Tool)

`intcoin-wallet` is a standalone CLI tool for offline wallet operations. It does not require a running intcoind.

```bash
# Create a new wallet
intcoin-wallet create [-datadir=<dir>] [-wallet=<name>]

# Display wallet info
intcoin-wallet info [-datadir=<dir>] [-wallet=<name>]

# Dump wallet contents
intcoin-wallet dump [-datadir=<dir>] [-wallet=<name>] [-dumpfile=<file>]

# Attempt to salvage a corrupted wallet
intcoin-wallet salvage [-datadir=<dir>] [-wallet=<name>]
```

---

## Related Documentation

- [RPC.md](RPC.md) - Complete RPC reference
- [WALLET.md](WALLET.md) - Wallet operations
- [P2P_NETWORK.md](P2P_NETWORK.md) - Network configuration
- [QT_WALLET.md](QT_WALLET.md) - Qt wallet guide
