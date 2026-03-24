# Lightning Payments

Sending and receiving payments on the INTcoin Lightning Network.

## Payment Types

### Invoice Payments

Standard payment using a Lightning invoice:

```bash
# Pay an invoice
intcoin-cli lightning payinvoice "int100m1p..."
```

The invoice contains:
- Amount
- Payment hash
- Recipient information
- Routing hints

### Keysend (Spontaneous Payments)

Send payment without an invoice:

```bash
# Send 1 INT to a node
intcoin-cli lightning keysend 03def456... 10000000
```

The payer:
1. Generates random preimage
2. Computes payment hash
3. Includes encrypted preimage in onion
4. Recipient learns preimage from payment

### Multi-Part Payments (MPP)

Split large payments across multiple paths:

```
┌─────────────────────────────────────────────────────────────────┐
│                    Multi-Part Payment                            │
├─────────────────────────────────────────────────────────────────┤
│                                                                  │
│  Total: 100 INT                                                 │
│                                                                  │
│  ┌─────────┐     Path 1: 40 INT      ┌─────────┐              │
│  │         │ ─────────────────────────>│         │              │
│  │  Payer  │     Path 2: 35 INT      │  Payee  │              │
│  │         │ ─────────────────────────>│         │              │
│  │         │     Path 3: 25 INT      │         │              │
│  │         │ ─────────────────────────>│         │              │
│  └─────────┘                          └─────────┘              │
│                                                                  │
│  All parts share same payment_hash and payment_secret           │
│  Recipient claims all or nothing (atomic)                       │
│                                                                  │
└─────────────────────────────────────────────────────────────────┘
```

MPP happens automatically when:
- Single path insufficient
- Invoice includes payment_secret

## Sending Payments

### Basic Payment

```bash
intcoin-cli lightning payinvoice "int100m1p..."
```

### With Fee Limit

```bash
# Maximum 0.5 INT (5,000,000 mint) in fees
intcoin-cli lightning payinvoice "int100m1p..." 5000000
```

### With Timeout

```bash
# Timeout after 120 seconds
intcoin-cli lightning payinvoice "int100m1p..." 0 120
```

### Check Payment Status

```bash
intcoin-cli lightning trackpayment <payment_hash>
```

Response:
```json
{
  "status": "in_flight",
  "attempts": [
    {
      "route": ["03aaa...", "03bbb...", "03ccc..."],
      "status": "pending",
      "attempt_time": 1711234800
    }
  ]
}
```

## Receiving Payments

### Create Invoice

```bash
intcoin-cli lightning createinvoice 10000000 "Product purchase"
```

### Monitor for Payment

```bash
# Check invoice status
intcoin-cli lightning lookupinvoice <payment_hash>
```

Or subscribe to events:
```bash
intcoin-cli lightning subscribeinvoices
```

### Automatic Notification

Configure webhook or callback for incoming payments.

## Payment Flow

```
┌────────────────────────────────────────────────────────────────┐
│                    Payment Lifecycle                            │
├────────────────────────────────────────────────────────────────┤
│                                                                 │
│  1. INITIATED                                                  │
│     └── Payment command received                               │
│                                                                 │
│  2. ROUTING                                                    │
│     └── Finding path to destination                            │
│                                                                 │
│  3. IN_FLIGHT                                                  │
│     └── HTLCs created along route                              │
│                                                                 │
│  4. SUCCEEDED or FAILED                                        │
│     └── Preimage received or timeout/error                     │
│                                                                 │
└────────────────────────────────────────────────────────────────┘
```

## Payment Status

| Status | Description |
|--------|-------------|
| `pending` | Payment initiated |
| `in_flight` | HTLCs active on route |
| `succeeded` | Preimage received |
| `failed` | All attempts failed |

## Routing

### How Routing Works

1. Build network graph from gossip
2. Find path from sender to receiver
3. Calculate fees and time locks
4. Create onion-encrypted packet
5. Forward through each hop

### Query Routes

```bash
intcoin-cli lightning queryroutes <node_id> <amount_mint>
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
          "amount_mint": 10100000,
          "fee_mint": 100000,
          "cltv_expiry": 544
        },
        {
          "node_id": "03bbb...",
          "channel_id": "789012x2x0",
          "amount_mint": 10000000,
          "fee_mint": 0,
          "cltv_expiry": 504
        }
      ],
      "total_fees_mint": 100000,
      "total_cltv_delta": 80
    }
  ]
}
```

### Routing Fees

Fees accumulate at each hop:

```
Amount: 10 INT
Route: A → B → C → D

Hop A→B: base 1000 + 0.01% = 1000 + 1000 = 2000 mint fee
Hop B→C: base 500 + 0.01% = 500 + 1000 = 1500 mint fee
Hop C→D: (final hop, no fee)

Total fees: 3500 mint = 0.35 INT
```

## HTLC (Hash Time-Locked Contracts)

Each hop in a payment uses an HTLC:

```
┌─────────────────────────────────────────────────────────────────┐
│                         HTLC                                     │
├─────────────────────────────────────────────────────────────────┤
│                                                                  │
│  Condition 1 (Hash Lock):                                       │
│    "Pay to B if B reveals preimage where SHA256(preimage) = H"  │
│                                                                  │
│  Condition 2 (Time Lock):                                       │
│    "After block 12345, A can reclaim funds"                     │
│                                                                  │
│  Amount: 10 INT                                                 │
│  Payment Hash: H = abc123...                                    │
│  CLTV Expiry: Block 12345                                       │
│                                                                  │
└─────────────────────────────────────────────────────────────────┘
```

### HTLC Resolution

**Success**: Recipient reveals preimage
- Preimage propagates backward
- Each hop claims payment
- Sender receives preimage as receipt

**Failure**: Timeout or error
- HTLCs expire
- Funds return to sender
- Error message propagates back

## Payment Errors

### Common Failures

| Error | Cause | Solution |
|-------|-------|----------|
| `NO_ROUTE` | No path to destination | Check connectivity |
| `INSUFFICIENT_FUNDS` | Not enough channel balance | Rebalance or open channels |
| `FEE_INSUFFICIENT` | Fee too low for route | Increase fee limit |
| `CLTV_EXPIRY_TOO_FAR` | Time lock too long | Try different route |
| `TEMPORARY_CHANNEL_FAILURE` | Channel unavailable | Retry later |
| `UNKNOWN_NEXT_PEER` | Route broken | Try different route |

### Handling Failures

```bash
# Check payment attempts
intcoin-cli lightning trackpayment <payment_hash>
```

Response includes failure details:
```json
{
  "attempts": [
    {
      "route": ["03aaa...", "03bbb..."],
      "status": "failed",
      "failure_reason": "TEMPORARY_CHANNEL_FAILURE",
      "failure_source_index": 1
    }
  ]
}
```

## Payment Probes

Test if payment would succeed without sending:

```bash
intcoin-cli lightning queryroutes <node_id> <amount_mint>
```

This queries routes but doesn't send payment.

## Privacy

### Onion Routing

Each hop only knows:
- Previous hop
- Next hop
- Amount to forward
- Time lock

No hop sees the full path.

### Payment Correlation

To prevent correlation:
- Use different amounts when possible
- Avoid predictable timing
- Use private channels with routing hints

## Best Practices

### For Senders

1. **Decode invoice first**: Verify amount and recipient
2. **Set fee limits**: Prevent excessive fees
3. **Retry on failure**: Transient errors are common
4. **Keep preimage**: It's your proof of payment

### For Receivers

1. **Fresh invoices**: One per transaction
2. **Monitor expiry**: Cancel expired invoices
3. **Adequate inbound**: Ensure channels can receive
4. **Backup state**: Protect channel data

### Performance Tips

1. **Multiple channels**: More routing options
2. **Well-connected peers**: Better pathfinding
3. **Adequate capacity**: Handle expected volumes
4. **Monitor success rate**: Adjust if needed

## Advanced Features

### AMP (Atomic Multi-Path)

Alternative MPP with spontaneous payments:

- No invoice required
- Multiple independent payments
- Atomically settles at receiver

### Route Blinding

Hide receiver identity:

- Receiver provides blinded path
- Payer can't determine final node
- Enhanced privacy for merchants

### Trampoline Routing

Delegate pathfinding to intermediate nodes:

- Useful for mobile/light clients
- Reduces local computation
- Trade-off: some privacy loss
