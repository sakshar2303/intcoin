# INTcoin RPC Reference

This document provides a comprehensive reference for all JSON-RPC commands available in INTcoin.

## Connection

```bash
# Default connection
intcoin-cli <command> [params]

# With authentication
intcoin-cli -rpcuser=user -rpcpassword=pass <command>

# Remote connection
intcoin-cli -rpcconnect=192.168.1.100 -rpcport=2211 <command>

# Testnet
intcoin-cli -testnet <command>
```

---

## Blockchain Commands

### getblockchaininfo

Returns information about the current state of the blockchain.

```bash
intcoin-cli getblockchaininfo
```

**Returns:**
```json
{
  "chain": "main",
  "blocks": 12345,
  "headers": 12345,
  "bestblockhash": "0000000...",
  "difficulty": 1.234,
  "time": 1704067200,
  "mediantime": 1704066000,
  "chainwork": 123456789,
  "verificationprogress": 1.0,
  "initialblockdownload": false,
  "pruned": false
}
```

### getbestblockhash

Returns the hash of the best (tip) block.

```bash
intcoin-cli getbestblockhash
```

### getblockcount

Returns the current block height.

```bash
intcoin-cli getblockcount
```

### getblockhash

Returns the block hash at a given height.

```bash
intcoin-cli getblockhash 1000
```

### getblock

Returns block data for a given block hash.

```bash
# JSON format (default)
intcoin-cli getblock "blockhash"

# Raw hex format
intcoin-cli getblock "blockhash" 0

# With full transaction data
intcoin-cli getblock "blockhash" 2
```

### getblockheader

Returns block header data for a given block hash.

```bash
# JSON format (default)
intcoin-cli getblockheader "blockhash"

# Raw hex format
intcoin-cli getblockheader "blockhash" false
```

### getchaintips

Returns information about all known chain tips.

```bash
intcoin-cli getchaintips
```

### getdifficulty

Returns the current proof-of-work difficulty.

```bash
intcoin-cli getdifficulty
```

### gettxout

Returns details about an unspent transaction output.

```bash
intcoin-cli gettxout "txid" 0
```

### gettxoutsetinfo

Returns statistics about the UTXO set.

```bash
intcoin-cli gettxoutsetinfo
```

---

## Network Commands

### getnetworkinfo

Returns network-related information.

```bash
intcoin-cli getnetworkinfo
```

### getpeerinfo

Returns information about connected peers.

```bash
intcoin-cli getpeerinfo
```

### getconnectioncount

Returns the number of connected peers.

```bash
intcoin-cli getconnectioncount
```

### addnode

Attempts to add or remove a node from the connection list.

```bash
# Add a node
intcoin-cli addnode "192.168.1.100:2210" "add"

# Remove a node
intcoin-cli addnode "192.168.1.100:2210" "remove"

# Try connecting once
intcoin-cli addnode "192.168.1.100:2210" "onetry"
```

### disconnectnode

Disconnects from a specified peer.

```bash
intcoin-cli disconnectnode "192.168.1.100:2210"
```

### ping

Requests all peers to ping.

```bash
intcoin-cli ping
```

### setban

Add or remove an IP from the ban list.

```bash
# Ban an IP
intcoin-cli setban "192.168.1.100" "add"

# Unban an IP
intcoin-cli setban "192.168.1.100" "remove"
```

### listbanned

List all banned IPs.

```bash
intcoin-cli listbanned
```

### clearbanned

Clear all banned IPs.

```bash
intcoin-cli clearbanned
```

---

## Wallet Commands

### getnewaddress

Generates a new INTcoin address.

```bash
# Generate address
intcoin-cli getnewaddress

# Generate with label
intcoin-cli getnewaddress "myaddress"
```

**Returns:** `"int1q..."`

### getaddressinfo

Returns information about an address.

```bash
intcoin-cli getaddressinfo "int1q..."
```

**Returns:**
```json
{
  "address": "int1q...",
  "scriptPubKey": "76a914...",
  "ismine": true,
  "iswatchonly": false,
  "isscript": false,
  "type": "pubkeyhash",
  "label": "myaddress",
  "purpose": "receive"
}
```

### listaddresses

Lists all addresses in the wallet.

```bash
intcoin-cli listaddresses
```

### getbalance

Returns the wallet balance.

```bash
# Default (1 confirmation)
intcoin-cli getbalance

# With minimum confirmations
intcoin-cli getbalance 6
```

### getunconfirmedbalance

Returns the unconfirmed balance.

```bash
intcoin-cli getunconfirmedbalance
```

### listunspent

Lists unspent transaction outputs.

```bash
# Default
intcoin-cli listunspent

# With confirmation range
intcoin-cli listunspent 6 9999999
```

**Returns:**
```json
[
  {
    "txid": "abc123...",
    "vout": 0,
    "amount": 10.0,
    "confirmations": 100,
    "spendable": true,
    "solvable": true,
    "safe": true
  }
]
```

### sendtoaddress

Sends INT to an address.

```bash
# Basic send
intcoin-cli sendtoaddress "int1q..." 10.0

# With comment
intcoin-cli sendtoaddress "int1q..." 10.0 "payment for goods"

# Subtract fee from amount
intcoin-cli sendtoaddress "int1q..." 10.0 "" true
```

**Returns:** `"txid"`

### sendmany

Sends to multiple addresses in a single transaction.

```bash
intcoin-cli sendmany '{"int1q...": 10.0, "int1q...": 5.0}'
```

### gettransaction

Gets detailed information about a wallet transaction.

```bash
intcoin-cli gettransaction "txid"
```

**Returns:**
```json
{
  "txid": "abc123...",
  "confirmations": 10,
  "blockhash": "def456...",
  "blockheight": 1000,
  "time": 1704067200,
  "amount": -10.0,
  "fee": -0.0001
}
```

### listtransactions

Lists wallet transactions.

```bash
# Default (last 10)
intcoin-cli listtransactions

# Specify count and skip
intcoin-cli listtransactions 20 0
```

### signmessage

Signs a message with a private key.

```bash
intcoin-cli signmessage "int1q..." "Hello, World!"
```

**Returns:** Base64-encoded signature

### verifymessage

Verifies a signed message.

```bash
intcoin-cli verifymessage "int1q..." "signature" "Hello, World!"
```

**Returns:** `true` or `false`

### dumpprivkey

Exports the private key for an address.

```bash
intcoin-cli dumpprivkey "int1q..."
```

**Returns:** Hex-encoded private key

**Note:** For Dilithium5, this exports only the secret key. The public key must be stored separately.

### getwalletinfo

Returns wallet state information.

```bash
intcoin-cli getwalletinfo
```

**Returns:**
```json
{
  "walletname": "default",
  "walletversion": 1,
  "balance": 100.0,
  "unconfirmed_balance": 0.0,
  "immature_balance": 0.0,
  "txcount": 50,
  "keypoolsize": 100,
  "unlocked_until": 0,
  "paytxfee": 0.0001,
  "private_keys_enabled": true
}
```

---

## Raw Transaction Commands

### getrawtransaction

Gets raw transaction data.

```bash
# Hex format
intcoin-cli getrawtransaction "txid"

# JSON format
intcoin-cli getrawtransaction "txid" true
```

### decoderawtransaction

Decodes a raw transaction hex string.

```bash
intcoin-cli decoderawtransaction "hex"
```

### decodescript

Decodes a script hex string.

```bash
intcoin-cli decodescript "hex"
```

### createrawtransaction

Creates a raw transaction.

```bash
intcoin-cli createrawtransaction '[{"txid":"...", "vout":0}]' '{"int1q...": 10.0}'
```

### signrawtransactionwithkey

Signs a raw transaction with provided keys.

```bash
# Keys must be in format "secretkey_hex:pubkey_hex" for Dilithium5
intcoin-cli signrawtransactionwithkey "hex" '["sk:pk"]'
```

**Returns:**
```json
{
  "hex": "signed_tx_hex",
  "complete": true
}
```

### sendrawtransaction

Submits a raw transaction to the network.

```bash
intcoin-cli sendrawtransaction "hex"
```

**Returns:** `"txid"`

### testmempoolaccept

Tests if a transaction would be accepted to the mempool.

```bash
intcoin-cli testmempoolaccept '["hex"]'
```

---

## Mempool Commands

### getmempoolinfo

Returns mempool state information.

```bash
intcoin-cli getmempoolinfo
```

**Returns:**
```json
{
  "loaded": true,
  "size": 100,
  "bytes": 250000,
  "usage": 1000000,
  "total_fee": 0.01,
  "maxmempool": 314572800,
  "mempoolminfee": 0.00001,
  "minrelaytxfee": 0.00001,
  "fullrbf": true
}
```

### getrawmempool

Returns all transaction IDs in the mempool.

```bash
# Just IDs
intcoin-cli getrawmempool

# With details
intcoin-cli getrawmempool true
```

### getmempoolentry

Returns mempool data for a specific transaction.

```bash
intcoin-cli getmempoolentry "txid"
```

**Returns:**
```json
{
  "vsize": 250,
  "weight": 1000,
  "fee": 0.0001,
  "modifiedfee": 0.0001,
  "time": 1704067200,
  "height": 1000,
  "ancestorcount": 1,
  "ancestorsize": 250,
  "ancestorfees": 0.0001,
  "descendantcount": 1,
  "descendantsize": 250,
  "descendantfees": 0.0001,
  "depends": [],
  "spentby": []
}
```

### getmempoolancestors

Returns all ancestors of a transaction in the mempool.

```bash
intcoin-cli getmempoolancestors "txid"
```

### getmempooldescendants

Returns all descendants of a transaction in the mempool.

```bash
intcoin-cli getmempooldescendants "txid"
```

### estimatesmartfee

Estimates the fee needed for confirmation in a given number of blocks.

```bash
# 6-block confirmation target
intcoin-cli estimatesmartfee 6

# Conservative estimate
intcoin-cli estimatesmartfee 6 "CONSERVATIVE"

# Economical estimate
intcoin-cli estimatesmartfee 6 "ECONOMICAL"
```

**Returns:**
```json
{
  "feerate": 0.00001,
  "blocks": 6
}
```

---

## Mining Commands

### getmininginfo

Returns mining-related information.

```bash
intcoin-cli getmininginfo
```

**Returns:**
```json
{
  "blocks": 12345,
  "currentblockweight": 0,
  "currentblocktx": 0,
  "difficulty": 1.234,
  "networkhashps": 1000000,
  "pooledtx": 100,
  "chain": "main"
}
```

### getnetworkhashps

Estimates network hash rate.

```bash
# Default (120 blocks)
intcoin-cli getnetworkhashps

# Specific block range
intcoin-cli getnetworkhashps 120 -1
```

### getblocktemplate

Returns data needed to construct a block.

```bash
intcoin-cli getblocktemplate
```

**Returns:**
```json
{
  "version": 1,
  "previousblockhash": "abc123...",
  "transactions": [...],
  "coinbasevalue": 5000000000,
  "target": "00000000...",
  "bits": "1f007fff",
  "height": 12346,
  "curtime": 1704067200,
  "mintime": 1704066000,
  "mutable": ["time", "transactions", "prevblock"],
  "noncerange": "00000000ffffffff",
  "sigoplimit": 80000,
  "sizelimit": 4000000,
  "weightlimit": 4000000
}
```

### submitblock

Submits a mined block to the network.

```bash
intcoin-cli submitblock "block_hex"
```

**Returns:** `null` on success, error string on failure

### submitheader

Submits a block header to be checked.

```bash
intcoin-cli submitheader "header_hex"
```

### generatetoaddress

Mines blocks immediately to a specified address (regtest/signet only).

```bash
intcoin-cli generatetoaddress 1 "int1q..."
```

**Returns:** Array of block hashes

### prioritisetransaction

Accepts a transaction at a modified fee priority.

```bash
intcoin-cli prioritisetransaction "txid" 0 10000
```

---

## Control Commands

### help

Get help for a command.

```bash
# List all commands
intcoin-cli help

# Help for specific command
intcoin-cli help getblockchaininfo
```

### stop

Stops the INTcoin daemon.

```bash
intcoin-cli stop
```

### uptime

Returns the daemon uptime in seconds.

```bash
intcoin-cli uptime
```

### getmemoryinfo

Returns memory usage information.

```bash
intcoin-cli getmemoryinfo
```

### logging

Gets or sets log verbosity.

```bash
# Get current settings
intcoin-cli logging

# Enable debug logging
intcoin-cli logging '["all"]'
```

---

## Error Codes

| Code | Description |
|------|-------------|
| -1 | Miscellaneous error |
| -3 | Invalid type |
| -5 | Invalid address or key |
| -6 | Insufficient funds |
| -8 | Invalid parameter |
| -18 | Wallet not loaded |
| -25 | Transaction verification error |
| -26 | Transaction signing error |
| -27 | Transaction already in chain |

---

## Network Ports

| Network | P2P Port | RPC Port |
|---------|----------|----------|
| Mainnet | 2210 | 2211 |
| Testnet | 12210 | 12211 |
| Regtest | 22210 | 22211 |
| Signet | 32210 | 32211 |
