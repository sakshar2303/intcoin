# Lightning CLI Reference

Command-line interface for INTcoin Lightning operations.

## Overview

All Lightning commands are accessed via `intcoin-cli lightning`:

```bash
intcoin-cli lightning <command> [arguments]
```

Or as a separate binary:

```bash
intcoin-lightning-cli <command> [arguments]
```

## Command Categories

### Node

| Command | Description |
|---------|-------------|
| `getinfo` | Get node information |
| `getnodestats` | Get detailed statistics |
| `stop` | Stop Lightning subsystem |

### Peers

| Command | Description |
|---------|-------------|
| `connect <node_id>@<host>:<port>` | Connect to peer |
| `disconnect <node_id>` | Disconnect from peer |
| `listpeers` | List connected peers |

### Channels

| Command | Description |
|---------|-------------|
| `openchannel <node_id> <amount> [push] [private]` | Open channel |
| `closechannel <channel_id> [force]` | Close channel |
| `listchannels` | List all channels |
| `pendingchannels` | List pending channels |
| `channelbalance` | Get channel balance summary |
| `getchannel <channel_id>` | Get channel details |
| `updatechannel <channel_id> <base_fee> <fee_rate>` | Update channel fees |

### Invoices

| Command | Description |
|---------|-------------|
| `createinvoice <amount_mint> <description> [expiry]` | Create invoice |
| `decodeinvoice <invoice>` | Decode invoice |
| `listinvoices [pending_only]` | List invoices |
| `lookupinvoice <payment_hash>` | Look up invoice |
| `cancelinvoice <payment_hash>` | Cancel unpaid invoice |

### Payments

| Command | Description |
|---------|-------------|
| `payinvoice <invoice> [max_fee] [timeout]` | Pay invoice |
| `keysend <node_id> <amount_mint>` | Send without invoice |
| `listpayments [include_failed]` | List payments |
| `trackpayment <payment_hash>` | Track payment status |

### Routing

| Command | Description |
|---------|-------------|
| `queryroutes <node_id> <amount_mint>` | Find routes |
| `getnodeinfo <node_id>` | Get node info |
| `getchannelinfo <short_channel_id>` | Get channel info |
| `describegraph` | Describe network graph |

### Forwarding

| Command | Description |
|---------|-------------|
| `listforwards [status]` | List forwarded payments |
| `feeinfo` | Get fee income statistics |

### Watchtower

| Command | Description |
|---------|-------------|
| `registertower <address>` | Register with watchtower |
| `listtowers` | List watchtowers |
| `towerstatus <tower_id>` | Get tower status |
| `removetower <tower_id>` | Remove watchtower |

### Backup

| Command | Description |
|---------|-------------|
| `exportchannelbackup [channel_id]` | Export backup |
| `importchannelbackup <backup>` | Import backup |

## Command Reference

### getinfo

Get Lightning node information.

```bash
intcoin-cli lightning getinfo
```

**Response:**
```json
{
  "node_id": "03abc123...",
  "alias": "MyNode",
  "color": "00d4ff",
  "num_peers": 5,
  "num_active_channels": 3,
  "synced_to_chain": true,
  "block_height": 12345
}
```

### openchannel

Open a new payment channel.

```bash
intcoin-cli lightning openchannel <node_id> <amount> [push_amount] [private]
```

**Arguments:**
- `node_id` - Peer's public key (required)
- `amount` - Channel capacity in base units (required)
- `push_amount` - Initial amount for peer (optional, default: 0)
- `private` - Private channel flag (optional, default: false)

**Examples:**
```bash
# Open 100 INT public channel
intcoin-cli lightning openchannel 03def456... 1000000

# Open with 10 INT pushed to peer
intcoin-cli lightning openchannel 03def456... 1000000 100000

# Open private channel
intcoin-cli lightning openchannel 03def456... 1000000 0 true
```

### closechannel

Close a payment channel.

```bash
intcoin-cli lightning closechannel <channel_id> [force]
```

**Arguments:**
- `channel_id` - Channel identifier (required)
- `force` - Force close flag (optional, default: false)

**Examples:**
```bash
# Cooperative close
intcoin-cli lightning closechannel abc123...

# Force close
intcoin-cli lightning closechannel abc123... true
```

### createinvoice

Create a Lightning invoice.

```bash
intcoin-cli lightning createinvoice <amount_mint> <description> [expiry]
```

**Arguments:**
- `amount_mint` - Amount in mint (required, 0 for any amount)
- `description` - Payment description (required)
- `expiry` - Expiry in seconds (optional, default: 3600)

**Examples:**
```bash
# Create 10 INT invoice
intcoin-cli lightning createinvoice 100000000 "Coffee payment"

# Create with 24-hour expiry
intcoin-cli lightning createinvoice 100000000 "Invoice" 86400

# Create open amount invoice
intcoin-cli lightning createinvoice 0 "Donation"
```

### payinvoice

Pay a Lightning invoice.

```bash
intcoin-cli lightning payinvoice <invoice> [max_fee_mint] [timeout]
```

**Arguments:**
- `invoice` - Invoice string (required)
- `max_fee_mint` - Maximum routing fee (optional, default: unlimited)
- `timeout` - Timeout in seconds (optional, default: 60)

**Examples:**
```bash
# Pay invoice
intcoin-cli lightning payinvoice "int100m1p..."

# Pay with fee limit (max 0.5 INT)
intcoin-cli lightning payinvoice "int100m1p..." 5000000

# Pay with timeout
intcoin-cli lightning payinvoice "int100m1p..." 0 120
```

### keysend

Send spontaneous payment without invoice.

```bash
intcoin-cli lightning keysend <node_id> <amount_mint> [max_fee_mint]
```

**Arguments:**
- `node_id` - Destination node ID (required)
- `amount_mint` - Amount in mint (required)
- `max_fee_mint` - Maximum routing fee (optional)

**Example:**
```bash
intcoin-cli lightning keysend 03def456... 10000000
```

### queryroutes

Find routes to a destination.

```bash
intcoin-cli lightning queryroutes <node_id> <amount_mint> [max_routes]
```

**Arguments:**
- `node_id` - Destination node ID (required)
- `amount_mint` - Amount in mint (required)
- `max_routes` - Maximum routes to return (optional, default: 10)

**Example:**
```bash
intcoin-cli lightning queryroutes 03def456... 100000000 5
```

### exportchannelbackup

Export channel backup.

```bash
intcoin-cli lightning exportchannelbackup [channel_id]
```

**Arguments:**
- `channel_id` - Specific channel (optional, exports all if omitted)

**Examples:**
```bash
# Export all channels
intcoin-cli lightning exportchannelbackup > backup.json

# Export specific channel
intcoin-cli lightning exportchannelbackup abc123...
```

### BOLT 12 Offers

| Command | Description |
|---------|-------------|
| `ln_createoffer <desc> [amount] [expiry] [issuer]` | Create offer |
| `ln_decodeoffer <offer>` | Decode offer string |
| `ln_listoffers [active_only]` | List offers |
| `ln_disableoffer <offer_id>` | Disable offer |
| `ln_fetchinvoice <offer> [amount] [qty] [note]` | Fetch invoice for offer |
| `ln_payoffer <offer> [amount] [qty] [timeout]` | Pay offer |
| `ln_decodebolt12invoice <invoice>` | Decode BOLT 12 invoice |

**Examples:**

```bash
# Create any-amount offer for tips
intcoin-cli ln_createoffer "Coffee tips"

# Create fixed-amount offer (10 INT)
intcoin-cli ln_createoffer "Premium tier" 100000000 604800 "MyService"

# Pay an offer
intcoin-cli ln_payoffer "lno1qgs..." 50000000

# Decode offer to inspect
intcoin-cli ln_decodeoffer "lno1qgs..."
```

## Configuration Options

Lightning CLI respects these configuration options:

```ini
# Network
lightning.rpchost=127.0.0.1
lightning.rpcport=9736

# Authentication
rpcuser=user
rpcpassword=password
```

Or via command line:

```bash
intcoin-cli -rpcconnect=192.168.1.100 -rpcport=9736 lightning getinfo
```

## Output Formats

### JSON Output (Default)

```bash
intcoin-cli lightning getinfo
```

### Raw Output

```bash
intcoin-cli -raw lightning getinfo
```

## Error Handling

Commands return JSON with error information on failure:

```json
{
  "error": {
    "code": -4,
    "message": "No route found to destination"
  }
}
```

Exit codes:
- `0` - Success
- `1` - Command error
- `2` - Connection error
- `3` - Invalid arguments

## Scripting Examples

### Check Node Status

```bash
#!/bin/bash
STATUS=$(intcoin-cli lightning getinfo | jq -r '.synced_to_chain')
if [ "$STATUS" == "true" ]; then
    echo "Node synced"
else
    echo "Node not synced"
fi
```

### Create and Display Invoice

```bash
#!/bin/bash
INVOICE=$(intcoin-cli lightning createinvoice $1 "$2")
echo "Invoice: $(echo $INVOICE | jq -r '.invoice')"
echo "Payment Hash: $(echo $INVOICE | jq -r '.payment_hash')"
```

### Monitor Payments

```bash
#!/bin/bash
while true; do
    intcoin-cli lightning listinvoices true | jq '.invoices[] | select(.status == "paid")'
    sleep 10
done
```

## See Also

- [RPC Reference](rpc-reference.md) - Full RPC documentation
- [Configuration](configuration.md) - Configuration options
- [Getting Started](getting-started.md) - Quick start guide
