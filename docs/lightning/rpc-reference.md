# Lightning RPC Reference

Complete reference for Lightning Network RPC commands.

## Overview

All Lightning commands are prefixed with `lightning`:

```bash
intcoin-cli lightning <command> [params]
```

## Node Information

### getinfo

Get Lightning node information.

```bash
intcoin-cli lightning getinfo
```

Response:
```json
{
  "node_id": "02abc123def456...",
  "alias": "MyNode",
  "color": "00d4ff",
  "num_peers": 5,
  "num_active_channels": 3,
  "num_inactive_channels": 1,
  "num_pending_channels": 0,
  "synced_to_chain": true,
  "synced_to_graph": true,
  "block_height": 12345,
  "network": "mainnet"
}
```

### getnodestats

Get detailed node statistics.

```bash
intcoin-cli lightning getnodestats
```

Response:
```json
{
  "uptime_seconds": 86400,
  "total_capacity_mint": 5000000000,
  "local_balance_mint": 2500000000,
  "remote_balance_mint": 2500000000,
  "payments_sent": 150,
  "payments_received": 200,
  "payments_forwarded": 500,
  "fees_earned_mint": 50000
}
```

## Peer Management

### connect

Connect to a Lightning peer.

```bash
intcoin-cli lightning connect <node_id>@<host>:<port>
```

Parameters:
- `node_id` - Peer's public key
- `host` - IP address or hostname
- `port` - Lightning port (default: 2216)

Example:
```bash
intcoin-cli lightning connect 03def456...@192.168.1.100:2216
```

### disconnect

Disconnect from a peer.

```bash
intcoin-cli lightning disconnect <node_id>
```

### listpeers

List connected peers.

```bash
intcoin-cli lightning listpeers
```

Response:
```json
{
  "peers": [
    {
      "node_id": "03def456...",
      "address": "192.168.1.100:2216",
      "connected": true,
      "inbound": false,
      "features": "0x0809aabb",
      "bytes_sent": 12345,
      "bytes_recv": 54321
    }
  ]
}
```

## Channel Management

### openchannel

Open a new channel.

```bash
intcoin-cli lightning openchannel <node_id> <amount> [push_amount] [private]
```

Parameters:
- `node_id` - Peer's public key
- `amount` - Channel capacity in base units
- `push_amount` - Initial amount to push to peer (optional)
- `private` - Create private channel (optional, default: false)

Example:
```bash
intcoin-cli lightning openchannel 03def456... 1000000 100000 false
```

Response:
```json
{
  "channel_id": "abc123...",
  "funding_txid": "def456...",
  "channel_pending": true
}
```

### closechannel

Close a channel.

```bash
intcoin-cli lightning closechannel <channel_id> [force]
```

Parameters:
- `channel_id` - Channel identifier
- `force` - Force close (optional, default: false)

### listchannels

List all channels.

```bash
intcoin-cli lightning listchannels
```

Response:
```json
{
  "channels": [
    {
      "channel_id": "abc123...",
      "short_channel_id": "123456x1x0",
      "node_id": "03def456...",
      "state": "NORMAL",
      "capacity_mint": 1000000000,
      "local_balance_mint": 500000000,
      "remote_balance_mint": 500000000,
      "pending_htlcs": 0,
      "private": false,
      "active": true
    }
  ]
}
```

### pendingchannels

List pending channels.

```bash
intcoin-cli lightning pendingchannels
```

Response:
```json
{
  "pending_open": [
    {
      "channel_id": "xyz789...",
      "funding_txid": "abc...",
      "confirmations": 1,
      "required_confirmations": 3
    }
  ],
  "pending_close": [],
  "pending_force_close": []
}
```

### channelbalance

Get total channel balance.

```bash
intcoin-cli lightning channelbalance
```

Response:
```json
{
  "local_balance_mint": 2500000000,
  "remote_balance_mint": 2500000000,
  "pending_open_balance_mint": 1000000000,
  "unsettled_balance_mint": 0
}
```

## Invoices

### createinvoice

Create a new invoice.

```bash
intcoin-cli lightning createinvoice <amount_mint> <description> [expiry]
```

Parameters:
- `amount_mint` - Amount in mint (0 for any amount)
- `description` - Payment description
- `expiry` - Expiry in seconds (default: 3600)

Example:
```bash
intcoin-cli lightning createinvoice 1000000 "Coffee payment" 7200
```

Response:
```json
{
  "invoice": "int1m1p...",
  "payment_hash": "abc123...",
  "payment_secret": "def456...",
  "expires_at": 1711238400
}
```

### decodeinvoice

Decode an invoice.

```bash
intcoin-cli lightning decodeinvoice <invoice>
```

Response:
```json
{
  "network": "mainnet",
  "amount_mint": 1000000,
  "payment_hash": "abc123...",
  "description": "Coffee payment",
  "payee": "03def456...",
  "timestamp": 1711234800,
  "expiry": 3600,
  "routing_hints": []
}
```

### listinvoices

List created invoices.

```bash
intcoin-cli lightning listinvoices [pending_only]
```

Response:
```json
{
  "invoices": [
    {
      "payment_hash": "abc123...",
      "invoice": "int1m1p...",
      "amount_mint": 1000000,
      "description": "Coffee payment",
      "status": "paid",
      "creation_time": 1711234800,
      "settle_time": 1711235000,
      "preimage": "xyz789..."
    }
  ]
}
```

### cancelinvoice

Cancel an unpaid invoice.

```bash
intcoin-cli lightning cancelinvoice <payment_hash>
```

## Payments

### payinvoice

Pay an invoice.

```bash
intcoin-cli lightning payinvoice <invoice> [max_fee_mint] [timeout]
```

Parameters:
- `invoice` - Invoice to pay
- `max_fee_mint` - Maximum fee willing to pay (optional)
- `timeout` - Timeout in seconds (optional, default: 60)

Response:
```json
{
  "payment_hash": "abc123...",
  "preimage": "xyz789...",
  "amount_mint": 1000000,
  "fee_mint": 100,
  "status": "succeeded",
  "path": ["03aaa...", "03bbb...", "03ccc..."]
}
```

### keysend

Send payment without invoice.

```bash
intcoin-cli lightning keysend <node_id> <amount_mint> [max_fee_mint]
```

### listpayments

List sent payments.

```bash
intcoin-cli lightning listpayments [include_failed]
```

Response:
```json
{
  "payments": [
    {
      "payment_hash": "abc123...",
      "amount_mint": 1000000,
      "fee_mint": 100,
      "status": "succeeded",
      "creation_time": 1711234800,
      "path": ["03aaa...", "03bbb..."],
      "preimage": "xyz789..."
    }
  ]
}
```

### trackpayment

Track a payment's status.

```bash
intcoin-cli lightning trackpayment <payment_hash>
```

## Routing

### queryroutes

Find routes to a node.

```bash
intcoin-cli lightning queryroutes <node_id> <amount_mint> [max_routes]
```

Response:
```json
{
  "routes": [
    {
      "hops": [
        {
          "node_id": "03aaa...",
          "channel_id": "123456x1x0",
          "amount_mint": 1001000,
          "fee_mint": 1000,
          "cltv_expiry": 144
        }
      ],
      "total_fees_mint": 1500,
      "total_cltv_delta": 184
    }
  ]
}
```

### getnodeinfo

Get information about a node.

```bash
intcoin-cli lightning getnodeinfo <node_id>
```

Response:
```json
{
  "node_id": "03def456...",
  "alias": "BigNode",
  "color": "7c3aed",
  "addresses": ["203.0.113.50:2216"],
  "features": "0x0809aabb",
  "last_update": 1711234800,
  "num_channels": 50,
  "total_capacity_mint": 50000000000
}
```

### getchannelinfo

Get information about a channel.

```bash
intcoin-cli lightning getchannelinfo <short_channel_id>
```

### describegraph

Describe the network graph.

```bash
intcoin-cli lightning describegraph
```

Response:
```json
{
  "num_nodes": 1234,
  "num_channels": 5678,
  "total_capacity_mint": 999999999999
}
```

## Forwarding

### listforwards

List forwarded payments.

```bash
intcoin-cli lightning listforwards [status]
```

Parameters:
- `status` - Filter by status: settled, failed, pending (optional)

Response:
```json
{
  "forwards": [
    {
      "in_channel": "123456x1x0",
      "out_channel": "789012x2x0",
      "in_amount_mint": 1001000,
      "out_amount_mint": 1000000,
      "fee_mint": 1000,
      "status": "settled",
      "timestamp": 1711234800
    }
  ]
}
```

### feeinfo

Get fee income statistics.

```bash
intcoin-cli lightning feeinfo
```

Response:
```json
{
  "day_fee_mint": 50000,
  "week_fee_mint": 300000,
  "month_fee_mint": 1200000,
  "total_fee_mint": 5000000
}
```

## Watchtower

### registertower

Register with a watchtower.

```bash
intcoin-cli lightning registertower <tower_address>
```

### listtowers

List registered watchtowers.

```bash
intcoin-cli lightning listtowers
```

### towerstatus

Get watchtower status.

```bash
intcoin-cli lightning towerstatus <tower_id>
```

## Backup & Recovery

### exportchannelbackup

Export channel backup.

```bash
intcoin-cli lightning exportchannelbackup [channel_id]
```

### importchannelbackup

Import channel backup for recovery.

```bash
intcoin-cli lightning importchannelbackup <backup_data>
```

## BOLT 12 Offers

INTcoin Lightning supports BOLT 12 offers for reusable payment requests.

### ln_createoffer

Create a new BOLT 12 offer.

```bash
intcoin-cli ln_createoffer <description> [amount_mint] [expiry_seconds] [issuer]
```

Parameters:
- `description` - Human-readable offer description
- `amount_mint` - Fixed amount in mint (optional, any-amount if omitted)
- `expiry_seconds` - Offer expiry in seconds from now (optional)
- `issuer` - Issuer name (optional)

Example:
```bash
# Create any-amount offer
intcoin-cli ln_createoffer "Coffee tips"

# Create fixed-amount offer (10 INT)
intcoin-cli ln_createoffer "Premium subscription" 100000000

# Create offer with expiry (1 week)
intcoin-cli ln_createoffer "Limited sale" 50000000 604800 "MyStore"
```

Response:
```json
{
  "offer_id": "abc123...",
  "bolt12": "lno1qgs9cz7p...",
  "description": "Coffee tips",
  "active": true
}
```

### ln_decodeoffer

Decode a BOLT 12 offer string.

```bash
intcoin-cli ln_decodeoffer <offer_string>
```

Example:
```bash
intcoin-cli ln_decodeoffer "lno1qgs9cz7p..."
```

Response:
```json
{
  "offer_id": "abc123...",
  "description": "Coffee tips",
  "node_id": "02abc123...",
  "currency": "INT",
  "type": "send_invoice",
  "valid": true
}
```

### ln_listoffers

List all BOLT 12 offers.

```bash
intcoin-cli ln_listoffers [active_only]
```

Parameters:
- `active_only` - Only show non-expired offers (optional, default: false)

Response:
```json
[
  {
    "offer_id": "abc123...",
    "bolt12": "lno1qgs...",
    "description": "Coffee tips",
    "active": true,
    "recurring": false
  }
]
```

### ln_disableoffer

Disable/remove a BOLT 12 offer.

```bash
intcoin-cli ln_disableoffer <offer_id>
```

### ln_fetchinvoice

Fetch an invoice for a BOLT 12 offer.

```bash
intcoin-cli ln_fetchinvoice <offer_string> [amount_mint] [quantity] [payer_note]
```

Parameters:
- `offer_string` - The `lno1...` encoded offer
- `amount_mint` - Amount in mint (required if offer has no fixed amount)
- `quantity` - Quantity for offers with quantity range (optional)
- `payer_note` - Note to include for recipient (optional)

Example:
```bash
# Fetch invoice for fixed-amount offer
intcoin-cli ln_fetchinvoice "lno1qgs..."

# Fetch invoice for any-amount offer
intcoin-cli ln_fetchinvoice "lno1qgs..." 50000000 1 "Great work!"
```

Response:
```json
{
  "invoice": "lni1qgs...",
  "payment_hash": "abc123...",
  "amount_mint": 50000000,
  "description": "Coffee tips",
  "created_at": 1711234567,
  "expires_at": 1711241767
}
```

### ln_payoffer

Pay a BOLT 12 offer (fetches invoice and pays in one step).

```bash
intcoin-cli ln_payoffer <offer_string> [amount_mint] [quantity] [timeout_seconds]
```

Parameters:
- `offer_string` - The `lno1...` encoded offer
- `amount_mint` - Amount in mint (required if offer has no fixed amount)
- `quantity` - Quantity for offers with quantity range (optional)
- `timeout_seconds` - Payment timeout (optional, default: 60)

Example:
```bash
intcoin-cli ln_payoffer "lno1qgs..." 10000000
```

Response:
```json
{
  "offer_id": "abc123...",
  "status": "succeeded",
  "payment_hash": "def456...",
  "preimage": "789abc...",
  "amount_mint": 10000000,
  "fee_mint": 1000
}
```

### ln_decodebolt12invoice

Decode a BOLT 12 invoice string.

```bash
intcoin-cli ln_decodebolt12invoice <invoice_string>
```

Response:
```json
{
  "offer_id": "abc123...",
  "payment_hash": "def456...",
  "amount_mint": 10000000,
  "description": "Coffee tips",
  "node_id": "02abc123...",
  "created_at": 1711234567,
  "relative_expiry": 7200,
  "expired": false,
  "valid": true
}
```

## Debugging

### listhtlcs

List pending HTLCs.

```bash
intcoin-cli lightning listhtlcs [channel_id]
```

### debuglevel

Set debug logging level.

```bash
intcoin-cli lightning debuglevel <level>
```

Levels: `trace`, `debug`, `info`, `warn`, `error`

## Error Codes

| Code | Description |
|------|-------------|
| -1 | Unknown error |
| -2 | Invalid parameters |
| -3 | Insufficient funds |
| -4 | No route found |
| -5 | Invoice expired |
| -6 | Invoice already paid |
| -7 | Payment failed |
| -8 | Channel not found |
| -9 | Peer not connected |
| -10 | Channel closed |
