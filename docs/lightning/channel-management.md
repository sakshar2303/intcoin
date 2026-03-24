# Channel Management

Detailed guide to managing Lightning channels.

## Opening Channels

### Choose a Peer

Consider:
- Node uptime and reliability
- Geographic location (latency)
- Fee policies
- Connectivity (well-connected nodes)
- Reputation

Find nodes:
```bash
intcoin-cli lightning describegraph
intcoin-cli lightning getnodeinfo <node_id>
```

### Connect First

```bash
intcoin-cli lightning connect 03def456...@192.168.1.100:9735
```

### Open Channel

```bash
intcoin-cli lightning openchannel <node_id> <amount> [push_amount] [private]
```

Parameters:
- `node_id` - Peer's public key
- `amount` - Capacity in base units
- `push_amount` - Initial balance for peer (optional)
- `private` - Don't announce channel (optional)

Examples:

```bash
# Open 100 INT public channel
intcoin-cli lightning openchannel 03def456... 1000000

# Open with 10 INT pushed to peer (for inbound capacity)
intcoin-cli lightning openchannel 03def456... 1000000 100000

# Open private channel
intcoin-cli lightning openchannel 03def456... 1000000 0 true
```

### Wait for Confirmations

```bash
intcoin-cli lightning pendingchannels
```

Default: 3 confirmations required.

### Channel is Ready

```bash
intcoin-cli lightning listchannels
```

Status should show `"state": "NORMAL"`.

## Monitoring Channels

### List All Channels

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
      "alias": "PeerNode",
      "state": "NORMAL",
      "capacity_mint": 1000000000,
      "local_balance_mint": 500000000,
      "remote_balance_mint": 500000000,
      "pending_htlcs": 0,
      "commit_fee_mint": 10000,
      "private": false,
      "active": true,
      "initiator": true,
      "uptime": 86400
    }
  ]
}
```

### Channel Balance Summary

```bash
intcoin-cli lightning channelbalance
```

### Specific Channel Details

```bash
intcoin-cli lightning getchannel <channel_id>
```

## Channel Balance Management

### Understanding Balance

```
┌────────────────────────────────────────────────────────────────┐
│                    100 INT Channel                              │
├────────────────────────────────────────────────────────────────┤
│                                                                 │
│  Local (can send): 70 INT    │  Remote (can receive): 30 INT  │
│  ██████████████████████████  │  ██████████                     │
│                                                                 │
│  Reserve: 1 INT each (held back)                               │
│  Usable local: 69 INT                                          │
│  Usable remote: 29 INT                                         │
│                                                                 │
└────────────────────────────────────────────────────────────────┘
```

### Rebalancing Methods

#### 1. Circular Rebalance

Pay yourself through the network:

```bash
# Create invoice to yourself
intcoin-cli lightning createinvoice <amount_mint> "rebalance"

# Pay via specific outbound channel
intcoin-cli lightning payinvoice <invoice> --outgoing_channel=<channel_id>
```

#### 2. Submarine Swap

Exchange on-chain for off-chain:

```bash
# Send on-chain, receive in channel
intcoin-cli lightning submarineswap <amount> receive

# Send from channel, receive on-chain
intcoin-cli lightning submarineswap <amount> send
```

#### 3. Open with Push

When opening new channel, push amount to peer:

```bash
intcoin-cli lightning openchannel <node_id> 1000000 500000
```

Creates 100 INT channel with 50/50 balance.

## Closing Channels

### Cooperative Close (Recommended)

Both parties agree on final balance:

```bash
intcoin-cli lightning closechannel <channel_id>
```

- Single on-chain transaction
- Funds available immediately
- Lowest fees

### Force Close

When peer is unresponsive:

```bash
intcoin-cli lightning closechannel <channel_id> true
```

- Broadcasts your commitment transaction
- Your funds time-locked (to_self_delay)
- Use only when necessary

### Check Pending Closes

```bash
intcoin-cli lightning pendingchannels
```

Response:
```json
{
  "pending_force_close": [
    {
      "channel_id": "xyz789...",
      "closing_txid": "abc...",
      "blocks_until_maturity": 100,
      "recovered_balance_mint": 500000000
    }
  ]
}
```

## Channel Fees

### View Current Fees

```bash
intcoin-cli lightning listchannels
# Check fee_base_mint and fee_rate fields
```

### Update Channel Fees

```bash
intcoin-cli lightning updatechannel <channel_id> <base_fee_mint> <fee_rate>
```

Example:
```bash
# Set 0.1 INT base fee, 0.01% proportional
intcoin-cli lightning updatechannel abc123... 1000 100
```

### Update All Channels

```bash
intcoin-cli lightning updateallchannels <base_fee_mint> <fee_rate>
```

### Fee Strategies

| Goal | Base Fee | Rate |
|------|----------|------|
| Attract traffic | Low (100) | Low (1) |
| Earn fees | Medium (1000) | Medium (10) |
| Discourage traffic | High (10000) | High (1000) |
| Balance channel | Asymmetric | Asymmetric |

## Channel Policies

### Set Minimum HTLC

```bash
intcoin-cli lightning updatechannel <channel_id> --min_htlc=1000
```

### Set Maximum HTLC

```bash
intcoin-cli lightning updatechannel <channel_id> --max_htlc=100000000
```

### Disable Channel

Temporarily stop routing:

```bash
intcoin-cli lightning updatechannel <channel_id> --disabled=true
```

## Troubleshooting

### Channel Stuck Pending

Check funding transaction:
```bash
intcoin-cli lightning pendingchannels
intcoin-cli getrawtransaction <funding_txid>
```

Solutions:
- Wait for confirmations
- Bump fee if stuck in mempool
- Contact peer to abandon mutually

### Channel Inactive

Peer may be offline:
```bash
intcoin-cli lightning listpeers
```

Try reconnecting:
```bash
intcoin-cli lightning connect <node_id>@<host>:<port>
```

### Stuck HTLCs

```bash
intcoin-cli lightning listhtlcs <channel_id>
```

Wait for expiry or contact peer.

### Force Close Recovery

After force close:

1. Wait for time lock (check `blocks_until_maturity`)
2. Funds sweep automatically when mature
3. Check pending channels for status

## Best Practices

### Channel Sizing

| Use Case | Size |
|----------|------|
| Personal spending | 10-50 INT |
| Small business | 50-200 INT |
| Routing node | 100-1000 INT |
| Large routing | 1000+ INT |

### Number of Channels

| Type | Recommended |
|------|-------------|
| End user | 2-5 |
| Small routing | 5-20 |
| Large routing | 20-100+ |

### Channel Partners

Prioritize:
1. Well-connected nodes
2. High uptime peers
3. Diverse network positions
4. Reliable operators

### Monitoring Routine

Daily:
- Check all channels active
- Review pending HTLCs
- Monitor balance distribution

Weekly:
- Analyze fee income
- Identify underperforming channels
- Consider rebalancing

Monthly:
- Review channel partners
- Close unproductive channels
- Open new strategic channels

## Advanced Operations

### Batch Channel Opens

Open multiple channels in one transaction:

```bash
intcoin-cli lightning openchannelbatch '[
  {"node_id": "03aaa...", "amount": 1000000},
  {"node_id": "03bbb...", "amount": 500000},
  {"node_id": "03ccc...", "amount": 500000}
]'
```

### Channel Backup After Changes

Always backup after channel operations:

```bash
intcoin-cli lightning exportchannelbackup > backup_$(date +%Y%m%d).json
```

### Anchor Outputs

Modern channels use anchor outputs for fee bumping:

```ini
lightning.anchors=1  # Enable anchor outputs
```

Benefits:
- Can bump commitment tx fee
- Better force close handling
- Recommended for new channels
