# Lightning Routing

Understanding how payments find their path in the INTcoin Lightning Network.

## Overview

Lightning payments are routed through a network of interconnected channels. Each hop along the route forwards the payment to the next node until it reaches the destination.

```
┌─────────────────────────────────────────────────────────────────┐
│                    Payment Route                                 │
├─────────────────────────────────────────────────────────────────┤
│                                                                  │
│  ┌───────┐  Channel  ┌───────┐  Channel  ┌───────┐            │
│  │ Alice │──────────>│  Bob  │──────────>│ Carol │            │
│  │(payer)│    A→B    │       │    B→C    │(payee)│            │
│  └───────┘           └───────┘           └───────┘            │
│                                                                  │
│  Alice sends 10 INT to Carol:                                   │
│  - Alice sends 10.01 INT to Bob (includes Bob's fee)           │
│  - Bob sends 10 INT to Carol                                    │
│  - Carol reveals preimage, settles backward                    │
│                                                                  │
└─────────────────────────────────────────────────────────────────┘
```

## Network Graph

The Lightning network is a graph of nodes and channels:

### Nodes

Each node has:
- **Node ID**: Dilithium5 public key (2592 bytes)
- **Alias**: Human-readable name
- **Addresses**: How to connect (IP, Tor, etc.)
- **Features**: Supported protocol features

### Channels

Each channel has:
- **Short Channel ID**: Block:TxIndex:OutputIndex
- **Capacity**: Total locked funds
- **Fee Policy**: Base fee + proportional fee
- **Time Lock Delta**: CLTV blocks to add per hop

### Gossip Protocol

Network information spreads via gossip:

```
node_announcement  →  Node info (alias, addresses, features)
channel_announcement  →  New channel exists
channel_update  →  Fee policy and availability
```

View the graph:
```bash
intcoin-cli lightning describegraph
```

## Pathfinding

### Algorithm

INTcoin Lightning uses Dijkstra's algorithm with custom costs:

```
cost = (fee_weight × fee)
     + (cltv_weight × cltv_delta)
     + (capacity_weight × utilization_risk)
     + (reliability_weight × failure_probability)
```

### Query Routes

```bash
intcoin-cli lightning queryroutes <node_id> <amount_mint> [max_routes]
```

Example:
```bash
intcoin-cli lightning queryroutes 03def456... 100000000 3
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
          "amount_mint": 100500000,
          "fee_mint": 500000,
          "cltv_expiry": 144
        },
        {
          "node_id": "03def456...",
          "channel_id": "789012x2x0",
          "amount_mint": 100000000,
          "fee_mint": 0,
          "cltv_expiry": 40
        }
      ],
      "total_fees_mint": 500000,
      "total_cltv_delta": 104
    }
  ]
}
```

## Fees

### Fee Structure

Each forwarding node charges:
- **Base Fee**: Fixed amount per payment
- **Proportional Fee**: Percentage of amount (in millionths)

```
fee = base_fee + (amount × fee_rate / 1,000,000)
```

Example:
- Base fee: 1000 mint (0.1 INT)
- Fee rate: 100 millionths (0.01%)
- Amount: 100 INT (1,000,000,000 mint)

```
fee = 1000 + (1,000,000,000 × 100 / 1,000,000)
    = 1000 + 100,000
    = 101,000 mint (10.1 INT)
```

### Set Your Fee Policy

```bash
intcoin-cli lightning updatechannel <channel_id> <base_fee_mint> <fee_rate>
```

Or in config:
```ini
lightning.basefee=1000       # 0.1 INT base
lightning.feerate=1          # 0.0001% proportional
```

### View Channel Fees

```bash
intcoin-cli lightning getchannelinfo <short_channel_id>
```

## Time Locks (CLTV)

Each hop adds a time lock delta for safety:

```
┌─────────────────────────────────────────────────────────────────┐
│                    Time Lock Progression                         │
├─────────────────────────────────────────────────────────────────┤
│                                                                  │
│  Current block: 10000                                           │
│                                                                  │
│  Alice → Bob → Carol → Dave                                     │
│                                                                  │
│  Dave (final):   CLTV = 10040  (min_final_cltv = 40)           │
│  Carol:          CLTV = 10080  (+ Carol's delta = 40)          │
│  Bob:            CLTV = 10120  (+ Bob's delta = 40)            │
│  Alice:          CLTV = 10120  (same as Bob)                   │
│                                                                  │
│  Total CLTV: 120 blocks                                         │
│                                                                  │
└─────────────────────────────────────────────────────────────────┘
```

### Why Time Locks Matter

- Protection against stuck payments
- Each hop needs time to claim funds
- Longer routes need more time

### Maximum CLTV

Default maximum: 2016 blocks (~2 weeks)

```ini
lightning.maxcltvexpiry=2016
```

## Onion Routing

Payments are wrapped in layers of encryption:

```
┌─────────────────────────────────────────────────────────────────┐
│                    Onion Encryption                              │
├─────────────────────────────────────────────────────────────────┤
│                                                                  │
│  Alice constructs onion:                                        │
│  ┌─────────────────────────────────────────────────────────┐   │
│  │ Layer 3 (for Dave): { amount, cltv, final_destination } │   │
│  ├─────────────────────────────────────────────────────────┤   │
│  │ Layer 2 (for Carol): { amount, cltv, next=Dave }        │   │
│  ├─────────────────────────────────────────────────────────┤   │
│  │ Layer 1 (for Bob): { amount, cltv, next=Carol }         │   │
│  └─────────────────────────────────────────────────────────┘   │
│                                                                  │
│  Each node only decrypts their layer, sees next hop only       │
│                                                                  │
└─────────────────────────────────────────────────────────────────┘
```

Each hop only knows:
- Previous node (who sent to them)
- Next node (where to forward)
- Amount and time lock for next hop

## Multi-Path Payments (MPP)

Split large payments across multiple routes:

```
┌─────────────────────────────────────────────────────────────────┐
│                    Multi-Path Payment                            │
├─────────────────────────────────────────────────────────────────┤
│                                                                  │
│                        ┌────────┐                               │
│                   ──────>│  Bob  │──────                        │
│                  /       └────────┘      \    40 INT            │
│  ┌───────┐     /                          \     ┌───────┐      │
│  │ Alice │────                              ────>│ Dave  │      │
│  └───────┘     \                          /     └───────┘      │
│                  \       ┌────────┐      /    60 INT            │
│                   ──────>│ Carol │──────                        │
│                          └────────┘                              │
│                                                                  │
│  Total: 100 INT (split into 40 + 60)                           │
│                                                                  │
└─────────────────────────────────────────────────────────────────┘
```

### When MPP is Used

- Single path has insufficient capacity
- Large payment amount
- Better reliability through redundancy

### Payment Secret

MPP requires `payment_secret` in invoice to prevent probing:
- All parts must have matching secret
- Recipient only settles when total received
- Atomic: all parts settle or none do

## Routing Node Operation

### Become a Routing Node

1. Open channels to well-connected nodes
2. Maintain high uptime
3. Set competitive fees
4. Balance channels regularly

### Monitor Forwarding

```bash
intcoin-cli lightning listforwards settled
```

### Fee Income

```bash
intcoin-cli lightning feeinfo
```

Response:
```json
{
  "day_fee_mint": 50000,
  "week_fee_mint": 300000,
  "month_fee_mint": 1200000
}
```

## Troubleshooting Routes

### No Route Found

Possible causes:
- Destination offline
- Insufficient capacity
- All routes exceed fee/CLTV limits

Solutions:
- Increase fee limit
- Open direct channel to destination
- Wait for network to update

### Route Too Expensive

```bash
# Check available routes and their fees
intcoin-cli lightning queryroutes <node_id> <amount_mint> 10
```

Consider:
- Different routing nodes
- Opening direct channel
- Waiting for better routes

### Payment Timeout

- Route may be stale
- Retry with fresh route
- Some node in path may be slow

## Privacy Considerations

### Source/Destination Privacy

- Source is hidden from intermediate hops
- Destination is hidden from all except payer
- Route length is obscured (fixed onion size)

### Route Selection Privacy

To avoid leaking info:
- Don't always use cheapest route
- Add random final CLTV offset
- Use private channels when appropriate

### Route Blinding (Future)

Allows receiver to hide their identity:
- Receiver provides blinded path
- Payer can't determine final node
- Enhanced privacy for merchants
