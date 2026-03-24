# Lightning Channels

Understanding payment channels in the INTcoin Lightning Network.

## What is a Channel?

A payment channel is a bilateral payment relationship between two Lightning nodes. It's created by locking funds in an on-chain transaction, then enabling unlimited off-chain payments between the parties.

```
┌─────────────────────────────────────────────────────────────────┐
│                      Payment Channel                             │
├─────────────────────────────────────────────────────────────────┤
│                                                                  │
│  ┌─────────────┐                          ┌─────────────┐       │
│  │    Alice    │◀────────────────────────▶│     Bob     │       │
│  │             │                          │             │       │
│  │  50 INT     │    Channel Capacity      │  50 INT     │       │
│  │  (local)    │       100 INT           │  (remote)   │       │
│  └─────────────┘                          └─────────────┘       │
│                                                                  │
│  On-chain: 100 INT locked in 2-of-2 multisig                   │
│  Off-chain: Balance updated with each payment                   │
│                                                                  │
└─────────────────────────────────────────────────────────────────┘
```

## Channel Lifecycle

### 1. Opening

Creating a channel involves:

1. **Connect to Peer**: Establish network connection
2. **Negotiate Parameters**: Agree on channel terms
3. **Create Funding Transaction**: Lock funds in 2-of-2 multisig
4. **Wait for Confirmations**: Default 3 confirmations
5. **Exchange Ready Messages**: Channel becomes operational

```bash
# Connect to peer
intcoin-cli lightning connect 03def456...@192.168.1.100:9735

# Open 100 INT channel
intcoin-cli lightning openchannel 03def456... 1000000
```

### 2. Normal Operation

Once open, the channel supports:

- Sending payments
- Receiving payments
- Forwarding payments (routing)

Each payment updates the balance without touching the blockchain.

### 3. Closing

Channels close in two ways:

**Cooperative Close** (preferred):
```bash
intcoin-cli lightning closechannel <channel_id>
```
- Both parties agree on final balance
- Single on-chain transaction
- Immediate access to funds

**Force Close** (when peer unresponsive):
```bash
intcoin-cli lightning closechannel <channel_id> true
```
- Broadcast latest commitment transaction
- Your funds time-locked (to_self_delay)
- Use only when necessary

## Channel Parameters

### Capacity

Total funds locked in the channel.

- **Minimum**: 10 INT (100,000 base units)
- **Maximum**: 1,000,000 INT (10,000,000,000 base units)

### Channel Reserve

Each party must maintain a reserve (default 1% of capacity). This incentivizes honest behavior by ensuring both parties have funds at risk.

```
Channel Capacity: 100 INT
Reserve: 1 INT each

Alice can send: up to 49 INT (50 - 1 reserve)
Bob can send: up to 49 INT (50 - 1 reserve)
```

### Dust Limit

Minimum output value (546 base units = 0.0546 INT). Outputs below this are considered uneconomical.

### to_self_delay

Time lock on your outputs in force-close (default: 144 blocks ≈ 1 day). Gives counterparty time to detect breaches.

## Channel States

| State | Description |
|-------|-------------|
| `NONE` | Initial state |
| `INIT_SENT` | Opening message sent |
| `INIT_RECEIVED` | Opening message received |
| `AWAITING_FUNDING_DEPTH` | Waiting for confirmations |
| `NORMAL` | Operational |
| `SHUTDOWN_SENT` | Closing initiated |
| `CLOSING_NEGOTIATION` | Negotiating final transaction |
| `CLOSED` | Cooperative close complete |
| `FORCE_CLOSED` | Unilateral close |
| `BREACHED` | Counterparty cheated (penalty claimed) |

Check state:
```bash
intcoin-cli lightning listchannels
```

## Balance Management

### Inbound vs Outbound Capacity

- **Outbound (Local)**: Your side of the channel - you can send
- **Inbound (Remote)**: Their side - you can receive

```
┌─────────────────────────────────────────────────┐
│                   100 INT Channel                │
├─────────────────────────────────────────────────┤
│  Outbound: 70 INT  │  Inbound: 30 INT          │
│  ████████████████  │  ██████                    │
│  (can send 70)     │  (can receive 30)         │
└─────────────────────────────────────────────────┘
```

### Rebalancing

If you need more inbound capacity:

1. **Submarine Swap**: Swap on-chain for off-chain
2. **Circular Rebalance**: Pay yourself through the network
3. **Close and Reopen**: Close channel, open with push amount

```bash
# Open with push amount (gives peer initial balance)
intcoin-cli lightning openchannel 03def456... 1000000 500000
```

## Channel Types

### Public Channels

- Announced to network via gossip
- Can route payments for others
- Listed in network graph

```bash
intcoin-cli lightning openchannel 03def456... 1000000 0 false
```

### Private Channels

- Not announced to network
- Only for direct payments
- Improved privacy

```bash
intcoin-cli lightning openchannel 03def456... 1000000 0 true
```

Private channels can still receive payments via routing hints in invoices.

## Multi-Channel Strategy

### For Receiving Payments

- Open channels with well-connected nodes
- Request inbound capacity (push amount from peer)
- Use multiple channels for redundancy

### For Sending Payments

- Connect to major routing nodes
- Maintain sufficient outbound capacity
- Diversify across multiple channels

### For Routing (Earning Fees)

- High capacity channels
- Connect to both ends of network
- Competitive fee rates

## Commitment Transactions

Each channel state has two commitment transactions (one per party):

```
┌────────────────────────────────────────────────┐
│           Alice's Commitment Transaction        │
├────────────────────────────────────────────────┤
│ Input:  Funding output (2-of-2 multisig)       │
│                                                 │
│ Outputs:                                        │
│   - To Alice (delayed): 50 INT + CSV 144       │
│   - To Bob (immediate): 50 INT                 │
│   - HTLC outputs (if any pending)              │
└────────────────────────────────────────────────┘
```

Alice's version has her output time-locked (so Bob can claim if she cheats).
Bob's version has his output time-locked.

## Security

### Revocation

When channel state updates, old states are "revoked" by exchanging secrets. If someone broadcasts an old state, the counterparty can claim ALL funds as penalty.

### Watchtowers

If you're offline, a watchtower can detect breaches and broadcast penalty transactions on your behalf.

```bash
intcoin-cli lightning registertower tower.example.com:9911
```

### Backup

Always backup channel state:

```bash
intcoin-cli lightning exportchannelbackup
```

Store backups securely. They enable recovery if you lose your node data.

## Troubleshooting

### Channel Stuck in Pending

- Wait for required confirmations
- Check funding transaction: `intcoin-cli getrawtransaction <txid>`
- Verify mempool status: `intcoin-cli getmempoolentry <txid>`

### Cannot Send/Receive

- Check balance: `intcoin-cli lightning channelbalance`
- Verify channel active: `intcoin-cli lightning listchannels`
- Check HTLC limits haven't been reached

### Force Close Recovery

After force close, your funds are time-locked:

```bash
# Check pending force closes
intcoin-cli lightning pendingchannels
```

Wait for `to_self_delay` blocks (default: 144) before funds are spendable.

## Best Practices

1. **Start Small**: Test with small amounts first
2. **Multiple Channels**: Don't rely on single channel
3. **Regular Backups**: Export backups after each channel change
4. **Monitor Channels**: Watch for inactive peers
5. **Use Watchtowers**: Protect against offline attacks
6. **Maintain Reserves**: Keep on-chain funds for fees
