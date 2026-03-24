# Lightning Network: Getting Started

This guide walks you through setting up an INTcoin Lightning node and making your first payment.

## Prerequisites

- INTcoin Core fully synced
- Wallet with funds (at least 20 INT recommended)
- Stable internet connection

## Step 1: Enable Lightning

Add to your `intcoin.conf`:

```ini
# Enable Lightning
lightning=1

# Lightning node settings
lightning.alias=MyNode
lightning.color=00d4ff

# Listen for Lightning connections
lightning.listen=1
lightning.port=9735
```

Restart intcoind:

```bash
intcoind -daemon
```

## Step 2: Get Node Info

Check your Lightning node status:

```bash
intcoin-cli lightning getinfo
```

Output:
```json
{
  "node_id": "02abc123...",
  "alias": "MyNode",
  "color": "00d4ff",
  "num_peers": 0,
  "num_active_channels": 0,
  "num_pending_channels": 0,
  "synced_to_chain": true,
  "block_height": 12345
}
```

Your `node_id` is your Lightning identity (Dilithium5 public key).

## Step 3: Connect to a Peer

Connect to another Lightning node:

```bash
intcoin-cli lightning connect 03def456...@192.168.1.100:9735
```

Verify connection:

```bash
intcoin-cli lightning listpeers
```

## Step 4: Open a Channel

Open a channel with 100 INT capacity:

```bash
intcoin-cli lightning openchannel 03def456... 1000000
```

Parameters:
- `03def456...` - Peer's node ID
- `1000000` - Channel capacity in base units (100 INT)

The channel requires 3 confirmations (default) before it's ready.

Check channel status:

```bash
intcoin-cli lightning listchannels
```

## Step 5: Create an Invoice

Create an invoice to receive payment:

```bash
intcoin-cli lightning createinvoice 100000 "Test payment"
```

Parameters:
- `100000` - Amount in mint (0.01 INT)
- `"Test payment"` - Description

Output:
```json
{
  "invoice": "int1m1pxyz...",
  "payment_hash": "abc123...",
  "expires_at": 1711238400
}
```

Share the invoice string with the payer.

## Step 6: Pay an Invoice

Pay someone else's invoice:

```bash
intcoin-cli lightning payinvoice "int100m1p..."
```

Check payment status:

```bash
intcoin-cli lightning listpayments
```

## Step 7: Check Balance

View channel balances:

```bash
intcoin-cli lightning channelbalance
```

Output:
```json
{
  "local_balance_mint": 90000000,
  "remote_balance_mint": 10000000,
  "pending_open_balance_mint": 0
}
```

## Common Operations

### Close a Channel

Cooperative close (recommended):

```bash
intcoin-cli lightning closechannel <channel_id>
```

Force close (if peer unresponsive):

```bash
intcoin-cli lightning closechannel <channel_id> true
```

### Send Keysend (No Invoice)

Send without an invoice:

```bash
intcoin-cli lightning keysend 03def456... 50000
```

### Decode an Invoice

View invoice details before paying:

```bash
intcoin-cli lightning decodeinvoice "int100m1p..."
```

## Troubleshooting

### Channel Not Opening

- Ensure you have enough funds (capacity + fees)
- Check peer is online: `lightning listpeers`
- Wait for confirmations: `lightning pendingchannels`

### Payment Failed

- Check route exists: `lightning queryroutes <node_id> <amount>`
- Verify invoice not expired
- Ensure sufficient channel balance

### Node Not Syncing

- Check on-chain sync: `getblockchaininfo`
- Verify Lightning enabled: `lightning getinfo`
- Check logs: `tail -f ~/.intcoin/debug.log`

## Next Steps

- [Channel Management](channel-management.md) - Advanced channel operations
- [Routing](routing.md) - Understanding payment routing
- [Watchtowers](watchtowers.md) - Protect your channels offline
- [Configuration](configuration.md) - Full configuration reference
