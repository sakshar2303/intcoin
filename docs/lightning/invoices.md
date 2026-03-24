# Lightning Invoices

Creating and paying invoices in the INTcoin Lightning Network.

## What is an Invoice?

An invoice is a payment request that contains:

- Amount to pay (optional)
- Payment hash (cryptographic identifier)
- Description of what you're paying for
- Expiry time
- Routing hints for private channels
- Payee's node information

## Invoice Format

INTcoin Lightning invoices use Bech32 encoding:

```
int[amount][multiplier]1[data][checksum]
```

### Network Prefixes

| Network | Prefix | Example |
|---------|--------|---------|
| Mainnet | `int` | `int100m1p...` |
| Testnet | `tint` | `tint100m1p...` |
| Signet | `sint` | `sint100m1p...` |
| Regtest | `rint` | `rint100m1p...` |

### Amount Multipliers

| Multiplier | Suffix | Value |
|------------|--------|-------|
| Milli-INT | `m` | 0.001 INT |
| Micro-INT | `u` | 0.000001 INT |
| Nano-INT | `n` | 0.000000001 INT |

Examples:
- `int1` - 1 INT
- `int100m` - 0.1 INT (100 milli-INT)
- `int1000u` - 0.001 INT (1000 micro-INT)
- `int` (no amount) - Any amount accepted

## Creating Invoices

### Basic Invoice

```bash
# Create invoice for 10 INT (100,000,000 mint)
intcoin-cli lightning createinvoice 100000000 "Coffee payment"
```

Response:
```json
{
  "invoice": "int100m1pxyz789abc...",
  "payment_hash": "abc123def456...",
  "payment_secret": "xyz789...",
  "expires_at": 1711238400
}
```

### Invoice with Custom Expiry

```bash
# Create invoice expiring in 24 hours (86400 seconds)
intcoin-cli lightning createinvoice 100000000 "Dinner payment" 86400
```

### Zero-Amount Invoice

Accept any amount:

```bash
intcoin-cli lightning createinvoice 0 "Donation"
```

### Invoice with Routing Hints

For private channels, routing hints are automatically added when creating invoices.

## Paying Invoices

### Decode First (Recommended)

Always check invoice details before paying:

```bash
intcoin-cli lightning decodeinvoice "int100m1pxyz..."
```

Response:
```json
{
  "network": "mainnet",
  "amount_mint": 100000000,
  "payment_hash": "abc123...",
  "description": "Coffee payment",
  "payee": "03def456...",
  "timestamp": 1711234800,
  "expiry": 3600,
  "min_final_cltv_expiry": 40,
  "routing_hints": [
    {
      "node_id": "03aaa...",
      "short_channel_id": "123456x1x0",
      "fee_base_mint": 1000,
      "fee_proportional_millionths": 1,
      "cltv_expiry_delta": 40
    }
  ]
}
```

### Pay the Invoice

```bash
intcoin-cli lightning payinvoice "int100m1pxyz..."
```

### Pay with Fee Limit

```bash
# Max 1 INT in routing fees
intcoin-cli lightning payinvoice "int100m1pxyz..." 10000000
```

### Pay with Timeout

```bash
# 120 second timeout
intcoin-cli lightning payinvoice "int100m1pxyz..." 0 120
```

## Invoice States

| State | Description |
|-------|-------------|
| `pending` | Invoice created, awaiting payment |
| `paid` | Payment received |
| `expired` | Invoice expired without payment |
| `cancelled` | Invoice cancelled manually |

Check status:
```bash
intcoin-cli lightning listinvoices
```

## Payment Workflow

```
┌─────────────────────────────────────────────────────────────────┐
│                      Payment Flow                                │
├─────────────────────────────────────────────────────────────────┤
│                                                                  │
│  1. Payee creates invoice                                       │
│     └── Generates payment_hash = SHA256(preimage)               │
│         Stores preimage secretly                                │
│                                                                  │
│  2. Payee shares invoice                                        │
│     └── QR code, text, NFC, etc.                               │
│                                                                  │
│  3. Payer decodes invoice                                       │
│     └── Verifies amount, description, expiry                   │
│                                                                  │
│  4. Payer finds route to payee                                  │
│     └── Using routing hints if needed                          │
│                                                                  │
│  5. Payer sends payment (HTLCs)                                 │
│     └── Each hop locked to payment_hash                        │
│                                                                  │
│  6. Payee reveals preimage                                      │
│     └── Claims payment, settles HTLCs backward                 │
│                                                                  │
│  7. Payment complete                                            │
│     └── Payer has preimage as receipt                          │
│                                                                  │
└─────────────────────────────────────────────────────────────────┘
```

## Payment Hash and Preimage

The payment hash is a cryptographic commitment:

```
preimage (32 bytes, secret) → SHA256 → payment_hash (in invoice)
```

- **Preimage**: Only the payee knows this initially
- **Payment Hash**: Public, included in invoice
- When payee reveals preimage, they prove receipt

The preimage serves as a cryptographic receipt.

## Routing Hints

For private channels, invoices include routing hints:

```json
{
  "routing_hints": [
    {
      "node_id": "03aaa...",           // Entry point node
      "short_channel_id": "123456x1x0", // Private channel
      "fee_base_mint": 1000,           // Base fee
      "fee_proportional_millionths": 1, // Proportional fee
      "cltv_expiry_delta": 40          // Time lock delta
    }
  ]
}
```

This tells payers: "To reach me, route through node `03aaa...` via channel `123456x1x0`."

## Multi-Part Payments (MPP)

Large payments can be split across multiple paths:

```bash
# Payment automatically splits if needed
intcoin-cli lightning payinvoice "int10000m1p..."
```

Requirements:
- Invoice must include payment_secret (default in modern invoices)
- Payer node supports MPP
- Multiple routes available

## Keysend (No Invoice)

Send spontaneous payments without an invoice:

```bash
intcoin-cli lightning keysend <node_id> <amount_mint>
```

The payer generates the preimage and includes it encrypted in the payment.

## Managing Invoices

### List All Invoices

```bash
intcoin-cli lightning listinvoices
```

### List Only Pending

```bash
intcoin-cli lightning listinvoices true
```

### Cancel Invoice

```bash
intcoin-cli lightning cancelinvoice <payment_hash>
```

### Check Specific Invoice

```bash
intcoin-cli lightning lookupinvoice <payment_hash>
```

## Best Practices

### For Merchants

1. **Generate fresh invoices**: One invoice per transaction
2. **Set reasonable expiry**: 1 hour for online, longer for offline
3. **Include clear descriptions**: Help customers verify payments
4. **Monitor for payment**: Webhook or polling

### For Payers

1. **Always decode first**: Verify amount and recipient
2. **Check expiry**: Don't pay expired invoices
3. **Set fee limits**: Prevent excessive routing fees
4. **Keep preimage**: It's your receipt

### Security

1. **Never reuse payment hashes**: Each invoice must be unique
2. **Protect preimages**: Don't reveal until HTLC is set up
3. **Verify payee**: Ensure you're paying the right node
4. **Check amounts**: Invoice amount should match expected

## Common Issues

### "Invoice Expired"

Invoice expiry has passed. Request a new invoice.

### "No Route Found"

- Payee may be offline
- Insufficient capacity in network
- Try increasing fee limit

### "Payment Already Paid"

Invoice was already settled. Request new invoice if needed.

### "Insufficient Balance"

Not enough outbound capacity in channels. Open new channels or rebalance.

## Examples

### E-commerce Integration

```python
# Generate invoice
invoice = lightning_rpc("createinvoice", {
    "amount_mint": order.total * 10000000,  # Convert INT to mint
    "description": f"Order #{order.id}"
})

# Display to customer
show_qr(invoice["invoice"])

# Poll for payment
while True:
    status = lightning_rpc("lookupinvoice", {
        "payment_hash": invoice["payment_hash"]
    })
    if status["status"] == "paid":
        fulfill_order(order)
        break
    sleep(1)
```

### Donation Page

```bash
# Zero-amount invoice for donations
intcoin-cli lightning createinvoice 0 "Donation to MyProject" 604800
```

Accepts any amount, expires in 1 week.
