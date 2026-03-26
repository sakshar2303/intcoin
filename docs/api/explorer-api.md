# Block Explorer REST API

**Version**: 1.1.0
**Last Updated**: March 26, 2026

This document describes the REST API provided by the INTcoin block explorer.

## Overview

The block explorer provides a REST API for querying blockchain data and a web interface for browsing the blockchain. All API endpoints are read-only (GET requests only).

**Base URL**: `http://localhost:2280/api/v1/`

**Web Interface**: `http://localhost:2280/`

## Authentication

No authentication is required for public API endpoints.

## Response Format

All responses are JSON formatted:

```json
{
  "field1": "value1",
  "field2": 123
}
```

Error responses include error code and message:

```json
{
  "error": "Invalid address",
  "code": 400
}
```

## Web Pages

The explorer provides the following HTML pages:

| Path | Description |
|------|-------------|
| `/` | Home page with network statistics |
| `/blocks` | Paginated list of recent blocks |
| `/blocks?page=2&limit=25` | Blocks with pagination |
| `/block/{hash\|height}` | Block details with transactions |
| `/tx/{txid}` | Transaction details with inputs/outputs |
| `/address/{address}` | Address balance and transaction history |
| `/mempool` | Current mempool transactions |
| `/richlist` | Top addresses by balance |
| `/search?q={query}` | Search for blocks, transactions, addresses |

## API Endpoints

### Status

#### GET /api/v1/status

Get explorer server status.

**Response**:
```json
{
  "status": "running",
  "initialized": true
}
```

### Network Statistics

#### GET /api/v1/stats

Get current network statistics.

**Response**:
```json
{
  "block_height": 12345,
  "best_block_hash": "0001c971e15558a084d0cd7e1b6c1f63331e45c5b0d2ccb1ae341d797ac5ce88",
  "difficulty": 1.23456789,
  "mempool_size": 150,
  "mempool_bytes": 450000,
  "total_supply": 10000000000
}
```

#### GET /api/v1/supply

Get circulating supply information.

**Response**:
```json
{
  "total_supply": 221000000000000,
  "circulating_supply": 5000000000,
  "block_height": 12345,
  "block_reward": 50000000
}
```

### Blocks

#### GET /api/v1/blocks

Get paginated list of recent blocks.

**Query Parameters**:
- `page` (optional) - Page number (default: 1)
- `limit` (optional) - Blocks per page (default: 25, max: 100)

**Response**:
```json
{
  "blocks": [
    {
      "hash": "0001c971e15558a084d0cd7e1b6c1f63331e45c5b0d2ccb1ae341d797ac5ce88",
      "height": 12345,
      "timestamp": 1711497600,
      "tx_count": 5,
      "size": 1234
    }
  ],
  "page": 1,
  "limit": 25,
  "total": 12345
}
```

#### GET /api/v1/block/{id}

Get block information by hash or height.

**Parameters**:
- `id` - Block hash (64 hex characters) or height (integer)

**Response**:
```json
{
  "hash": "0001c971e15558a084d0cd7e1b6c1f63331e45c5b0d2ccb1ae341d797ac5ce88",
  "height": 12345,
  "version": 1,
  "prev_block": "0001abcd...",
  "merkle_root": "e29823550de87f1b1ebf0f4a4042e4136b4db872d9d1e3bf5b5ae41cbf36b228",
  "timestamp": 1711497600,
  "bits": 520093696,
  "nonce": 37746,
  "tx_count": 5,
  "size": 1234,
  "weight": 4936,
  "difficulty": 1.0,
  "confirmations": 100
}
```

**Error Response** (block not found):
```json
{
  "error": "Block not found",
  "code": 404
}
```

#### GET /api/v1/block/{id}/txs

Get transactions in a block.

**Parameters**:
- `id` - Block hash (64 hex characters) or height (integer)

**Response**:
```json
{
  "txs": [
    {
      "txid": "e29823550de87f1b1ebf0f4a4042e4136b4db872d9d1e3bf5b5ae41cbf36b228",
      "is_coinbase": true,
      "vin_count": 1,
      "vout_count": 1,
      "value": 50000000
    }
  ],
  "count": 5
}
```

### Transactions

#### GET /api/v1/tx/{txid}

Get transaction details.

**Parameters**:
- `txid` - Transaction ID (64 hex characters)

**Validation**:
- Must be exactly 64 characters
- Must contain only hexadecimal characters (0-9, a-f)

**Response**:
```json
{
  "txid": "e29823550de87f1b1ebf0f4a4042e4136b4db872d9d1e3bf5b5ae41cbf36b228",
  "block_hash": "0001c971...",
  "block_height": 12345,
  "confirmations": 100,
  "timestamp": 1711497600,
  "size": 250,
  "is_coinbase": false,
  "vin": [
    {
      "txid": "prev_txid...",
      "vout": 0,
      "value": 100000000
    }
  ],
  "vout": [
    {
      "value": 50000000,
      "n": 0,
      "address": "int1qr7vy6sqrl8y22..."
    }
  ],
  "fee": 1000
}
```

**Error Response** (invalid txid):
```json
{
  "error": "Invalid transaction ID",
  "code": 400
}
```

### Addresses

#### GET /api/v1/address/{address}

Get address information and balance.

**Parameters**:
- `address` - INTcoin bech32 address (int1q... format)

**Validation**:
- Must be valid bech32 format
- Must have correct prefix (int1q for mainnet, tint1q for testnet)
- Must pass checksum verification

**Response**:
```json
{
  "address": "int1qr7vy6sqrl8y22zl6rzw59v07e6r3k9unuwe3r9v2snz30swzaqw7wwd24y",
  "balance": 100000000,
  "total_received": 200000000,
  "total_sent": 100000000,
  "tx_count": 25,
  "utxo_count": 3
}
```

**Error Response** (invalid address):
```json
{
  "error": "Invalid address",
  "code": 400
}
```

#### GET /api/v1/address/{address}/txs

Get transaction history for an address.

**Parameters**:
- `address` - INTcoin bech32 address

**Query Parameters**:
- `limit` (optional) - Maximum transactions (default: 100)
- `offset` (optional) - Skip first N transactions (default: 0)

**Response**:
```json
{
  "address": "int1qr7vy6sqrl8y22...",
  "txs": [
    {
      "txid": "abc123...",
      "block_height": 12345,
      "timestamp": 1711497600,
      "is_input": false,
      "value": 50000000
    }
  ],
  "count": 25
}
```

#### GET /api/v1/address/{address}/utxos

Get unspent outputs for an address.

**Parameters**:
- `address` - INTcoin bech32 address

**Response**:
```json
{
  "address": "int1qr7vy6sqrl8y22...",
  "utxos": [
    {
      "txid": "abc123...",
      "vout": 0,
      "value": 50000000,
      "block_height": 12345,
      "confirmations": 100
    }
  ],
  "total": 100000000
}
```

### Mempool

#### GET /api/v1/mempool

Get mempool transactions.

**Response**:
```json
{
  "txs": [
    {
      "txid": "abc123...",
      "size": 250,
      "fee": 1000,
      "time": 1711497600,
      "value": 50000000
    }
  ],
  "size": 150,
  "bytes": 450000
}
```

### Rich List

#### GET /api/v1/richlist

Get top addresses by balance.

**Query Parameters**:
- `limit` (optional) - Number of addresses (default: 100, max: 1000)

**Response**:
```json
{
  "addresses": [
    {
      "address": "int1qr7vy6sqrl8y22...",
      "balance": 1000000000000,
      "percentage": 0.45
    }
  ],
  "cached": false
}
```

Note: Results are cached for 60 seconds. `cached: true` indicates cached results.

### Search

#### GET /api/v1/search

Search for blocks, transactions, or addresses.

**Query Parameters**:
- `q` - Search query

**Response**:
```json
{
  "type": "block_height",
  "value": "12345",
  "redirect": "/block/12345"
}
```

**Search Types**:
- `block_height` - Numeric query matching a valid block height
- `block_hash` - 64-character hex matching a block hash
- `transaction` - 64-character hex matching a transaction ID
- `address` - Valid bech32 address format
- `none` - No match found

## Error Codes

| Code | Description |
|------|-------------|
| 400 | Bad Request - Invalid parameters |
| 404 | Not Found - Resource not found |
| 405 | Method Not Allowed - Only GET supported |
| 500 | Internal Server Error |
| 503 | Service Unavailable - Component not initialized |

## Security

### Input Validation

All inputs are validated and sanitized:

- **Addresses**: Validated using bech32 decoder with checksum verification
- **Transaction IDs**: Must be exactly 64 hex characters
- **Block IDs**: Validated as either 64-char hex or integer height
- **Query strings**: URL-decoded and sanitized

### XSS Prevention

All output is HTML-escaped to prevent XSS attacks:
- `<` becomes `&lt;`
- `>` becomes `&gt;`
- `&` becomes `&amp;`
- `"` becomes `&quot;`
- `'` becomes `&#39;`

### Security Headers

All responses include security headers:
```
X-Content-Type-Options: nosniff
X-Frame-Options: DENY
Content-Security-Policy: default-src 'self'; style-src 'self' 'unsafe-inline'
```

## WebSocket Events (Future)

Real-time updates via WebSocket are planned:

- `new_block` - New block mined
- `new_tx` - New transaction in mempool
- `price_update` - Price data update
- `network_stats` - Network statistics update

## Rate Limiting

Default rate limit: 100 requests per minute per IP.

## Configuration

Explorer configuration in `intcoin.conf`:

```ini
# Explorer settings
explorer=1
explorerport=2280
explorerbind=0.0.0.0

# Rich list settings (optional)
explorerrichlistsize=100
```

## Indexing

The explorer uses optional indexes for improved query performance:

### Transaction Index

Enable with `-txindex=1`. Allows fast lookup of any transaction by txid.

### Address Index

Enable with `-addrindex=1`. Allows:
- Address balance queries
- Transaction history by address
- UTXO listing by address

Without these indexes, only limited functionality is available.

## See Also

- [SECURITY.md](../SECURITY.md) - Security architecture
- [P2P_NETWORKING.md](../P2P_NETWORKING.md) - Network protocol
- [RPC.md](../RPC.md) - RPC interface documentation
