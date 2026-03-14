# Block Explorer REST API

**Version**: 1.0.0
**Last Updated**: March 14, 2026

This document describes the REST API provided by the INTcoin block explorer.

## Overview

The block explorer provides a REST API for querying blockchain data. All endpoints are read-only (GET requests only).

**Base URL**: `http://localhost:2280/api/v1/`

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

## Endpoints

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
  "best_block_hash": "00000000...",
  "difficulty": 1.234567,
  "mempool_size": 150,
  "mempool_bytes": 450000,
  "total_supply": 10000000000
}
```

### Blocks

#### GET /api/v1/block/{id}

Get block information by hash or height.

**Parameters**:
- `id` - Block hash (64 hex characters) or height (integer)

**Response**:
```json
{
  "block": "abc123...",
  "status": "lookup_pending"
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
  "txid": "0123456789abcdef...",
  "status": "lookup_pending"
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
  "address": "int1qr7vy6sqrl8y22...",
  "status": "lookup_pending"
}
```

**Error Response** (invalid address):
```json
{
  "error": "Invalid address",
  "code": 400
}
```

## Error Codes

| Code | Description |
|------|-------------|
| 400 | Bad Request - Invalid parameters |
| 404 | Not Found - Unknown endpoint |
| 405 | Method Not Allowed - Only GET supported |

## Security

### Input Validation

All inputs are validated and sanitized:

- **Addresses**: Validated using bech32 decoder with checksum verification
- **Transaction IDs**: Must be exactly 64 hex characters
- **Block IDs**: Validated as either 64-char hex or integer height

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
Content-Security-Policy: default-src 'self'
```

## WebSocket Events (Future)

Real-time updates via WebSocket are planned:

- `new_block` - New block mined
- `new_tx` - New transaction in mempool

## Rate Limiting

Default rate limit: 100 requests per minute per IP.

## Configuration

Explorer configuration in `intcoin.conf`:

```ini
# Explorer settings
explorer=1
explorerport=2280
explorerbind=0.0.0.0
```

## See Also

- [SECURITY.md](../SECURITY.md) - Security architecture
- [P2P_NETWORKING.md](../P2P_NETWORKING.md) - Network protocol
