# Lightning Watchtowers

Protecting your channels when you're offline.

## Overview

A watchtower is a third-party service that monitors the blockchain for channel breaches and broadcasts penalty transactions on your behalf.

### Why Watchtowers?

Lightning security relies on monitoring for old (revoked) commitment transactions. If your counterparty broadcasts a revoked state while you're offline, they could steal your funds.

Watchtowers solve this by:
1. Storing encrypted breach remedy data
2. Monitoring blockchain 24/7
3. Automatically broadcasting penalty transactions

## How It Works

```
┌─────────────────────────────────────────────────────────────────┐
│                    Watchtower Flow                               │
├─────────────────────────────────────────────────────────────────┤
│                                                                  │
│  Normal Operation:                                              │
│  ┌────────┐                              ┌────────────┐        │
│  │  Your  │  1. State update (encrypted) │ Watchtower │        │
│  │  Node  │ ─────────────────────────────>│   Server   │        │
│  └────────┘                              └────────────┘        │
│                                                                  │
│  When Breach Detected:                                          │
│  ┌────────────┐  Revoked commitment  ┌────────────────────┐    │
│  │ Blockchain │◀────────────────────│ Malicious Peer     │    │
│  └────────────┘                      └────────────────────┘    │
│        │                                                         │
│        │  Detects breach                                        │
│        ▼                                                         │
│  ┌────────────┐                                                 │
│  │ Watchtower │─── Broadcasts penalty tx ───>┌────────────┐   │
│  └────────────┘                              │ Blockchain │   │
│                                              └────────────┘   │
│        │                                                         │
│        └── All funds go to you (minus watchtower reward)       │
│                                                                  │
└─────────────────────────────────────────────────────────────────┘
```

## Privacy-Preserving Design

Watchtowers use encrypted blobs:

1. **Locator**: Derived from revoked txid (watchtower can't correlate to channels)
2. **Encrypted Blob**: Contains penalty tx, only decryptable if breach occurs

```
Locator = truncate(SHA256(SHA256(txid) || txid), 16)
Key = SHA256(txid)
Blob = ChaCha20-Poly1305(Key, penalty_tx)
```

The watchtower:
- Cannot read channel balances
- Cannot identify your channels
- Only decrypts if exact txid appears on-chain

## Using Watchtowers

### Register with a Watchtower

```bash
intcoin-cli lightning registertower tower.example.com:9911
```

Or in configuration:
```ini
lightning.watchtowerclient=1
lightning.watchtowers=tower1.example.com:9911,tower2.example.com:9911
```

### List Registered Watchtowers

```bash
intcoin-cli lightning listtowers
```

Response:
```json
{
  "towers": [
    {
      "id": 0,
      "address": "tower1.example.com:9911",
      "sessions": 1,
      "active_sessions": 1,
      "pending_queue_length": 0,
      "last_update": 1711234800
    }
  ]
}
```

### Check Tower Status

```bash
intcoin-cli lightning towerstatus 0
```

Response:
```json
{
  "address": "tower1.example.com:9911",
  "connected": true,
  "sessions": [
    {
      "session_id": 12345,
      "max_updates": 1000,
      "updates_used": 150,
      "reward_rate_bps": 100
    }
  ]
}
```

### Remove a Watchtower

```bash
intcoin-cli lightning removetower 0
```

## Running a Watchtower

### Enable Watchtower Server

```ini
# intcoin.conf
lightning.watchtower=1
lightning.watchtowerport=9911
lightning.watchtowermaxsessions=10000
lightning.watchtowermaxupdates=1000
```

### Watchtower Server Commands

```bash
# Get server info
intcoin-cli lightning watchtowerinfo

# List sessions
intcoin-cli lightning watchtowerlistsessions

# Get session details
intcoin-cli lightning watchtowergetsession 12345
```

### Storage Requirements

Each state update: ~300 bytes
Per channel (1000 states): ~300 KB
10,000 channels: ~3 GB

## Watchtower Rewards

Watchtowers can charge for their service:

### Fee Structure

```
Reward = breach_amount * reward_rate_bps / 10000
```

Example:
- Breach amount: 100 INT
- Reward rate: 100 bps (1%)
- Watchtower reward: 1 INT

### Configuration

Client side:
```ini
lightning.watchtowerreward=100  # Max 1% reward
```

Server side:
```ini
lightning.watchtowerminreward=1000  # Minimum 0.1 INT
```

## Multi-Tower Strategy

Use multiple independent watchtowers:

```ini
lightning.watchtowers=tower1.example.com:9911
lightning.watchtowers=tower2.example.com:9911
lightning.watchtowers=tower3.example.com:9911
```

Benefits:
- Redundancy (one tower offline doesn't matter)
- Privacy (each tower sees partial data)
- Competitive fees

## Backup Integration

Watchtower data should complement regular backups:

```bash
# Export channel backups
intcoin-cli lightning exportchannelbackup

# Watchtower only handles breach remedy
# Regular backups needed for channel recovery
```

## Security Considerations

### Trust Model

Watchtowers can:
- Fail to respond (use multiple towers)
- Go offline (use multiple towers)
- See breach transactions

Watchtowers cannot:
- Steal your funds (they only have penalty tx)
- Learn channel balances (encrypted blobs)
- Correlate channels (privacy-preserving locators)

### Best Practices

1. **Multiple towers**: Use 2-3 independent towers
2. **Geographic diversity**: Different jurisdictions
3. **Regular updates**: Ensure state changes are uploaded
4. **Monitor connectivity**: Check tower status periodically
5. **Verify rewards**: Understand fee structure

## Troubleshooting

### Tower Not Connecting

```bash
# Check network connectivity
intcoin-cli lightning towerstatus 0

# Verify tower address
intcoin-cli lightning gettowerinfo tower.example.com:9911
```

### Updates Failing

```bash
# Check pending queue
intcoin-cli lightning towerstatus 0

# View error logs
grep "watchtower" ~/.intcoin/debug.log
```

### Session Full

When max_updates reached:

```bash
# Tower will create new session automatically
# Or manually: remove and re-register
intcoin-cli lightning removetower 0
intcoin-cli lightning registertower tower.example.com:9911
```

## Public Watchtowers

Community-operated watchtowers for INTcoin:

| Address | Location | Fee |
|---------|----------|-----|
| tower.international-coin.org:9911 | EU | 1% |
| tower-us.international-coin.org:9911 | US | 1% |
| tower-asia.international-coin.org:9911 | Asia | 1% |

Always verify tower operators before trusting them with breach remedy.

## Self-Hosted Watchtower

For maximum security, run your own watchtower on a separate server:

```bash
# On watchtower server
intcoind -lightning=1 \
         -lightning.watchtower=1 \
         -lightning.watchtowerport=9911

# On your main node
intcoind -lightning=1 \
         -lightning.watchtowerclient=1 \
         -lightning.watchtowers=watchtower.mydomain.com:9911
```

Benefits:
- Full control
- No trust in third parties
- No fees

Drawbacks:
- Additional infrastructure
- Must maintain uptime
- Single point of failure (use backup towers too)
