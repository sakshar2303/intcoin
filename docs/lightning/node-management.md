# Lightning Node Management

Operating and maintaining an INTcoin Lightning node.

## Starting Your Node

### Basic Startup

```bash
intcoind -daemon -lightning=1
```

### With Configuration File

```ini
# ~/.intcoin/intcoin.conf
lightning=1
lightning.alias=MyNode
lightning.listen=1
lightning.port=9735
```

Then:
```bash
intcoind -daemon
```

### Verify Lightning is Running

```bash
intcoin-cli lightning getinfo
```

## Node Information

### Get Node Status

```bash
intcoin-cli lightning getinfo
```

Response:
```json
{
  "node_id": "03abc123...",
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

### Get Detailed Stats

```bash
intcoin-cli lightning getnodestats
```

## Peer Management

### Connect to Peer

```bash
intcoin-cli lightning connect <node_id>@<host>:<port>
```

### List Connected Peers

```bash
intcoin-cli lightning listpeers
```

### Disconnect Peer

```bash
intcoin-cli lightning disconnect <node_id>
```

## Channel Operations

See [Channel Management](channel-management.md) for detailed guide.

Quick reference:

```bash
# Open channel
intcoin-cli lightning openchannel <node_id> <amount>

# Close channel
intcoin-cli lightning closechannel <channel_id>

# List channels
intcoin-cli lightning listchannels

# Get balance
intcoin-cli lightning channelbalance
```

## Monitoring

### Real-Time Logs

```bash
tail -f ~/.intcoin/debug.log | grep lightning
```

### Channel Activity

```bash
# List recent forwards
intcoin-cli lightning listforwards settled

# Get fee income
intcoin-cli lightning feeinfo
```

### Network Graph

```bash
intcoin-cli lightning describegraph
```

## Performance Tuning

### Database Cache

```ini
lightning.dbcache=256  # MB, default 100
```

### Connection Limits

```ini
lightning.maxconnections=125
```

### Thread Pool

```ini
lightning.threads=4  # Worker threads
```

## Security Hardening

### Restrict RPC Access

```ini
rpcallowip=127.0.0.1
rpcbind=127.0.0.1
```

### Firewall Configuration

```bash
# Allow Lightning P2P
ufw allow 9735/tcp

# Allow local RPC only
ufw allow from 127.0.0.1 to any port 2211
```

### Tor Integration

```ini
lightning.tor=1
lightning.torproxy=127.0.0.1:9050
lightning.torhiddenservice=1
lightning.onlytor=1  # Tor-only mode
```

## Health Checks

### Automated Monitoring Script

```bash
#!/bin/bash
# health-check.sh

# Check node is responding
if ! intcoin-cli lightning getinfo > /dev/null 2>&1; then
    echo "ALERT: Lightning node not responding"
    exit 1
fi

# Check sync status
SYNCED=$(intcoin-cli lightning getinfo | jq -r '.synced_to_chain')
if [ "$SYNCED" != "true" ]; then
    echo "WARNING: Node not synced to chain"
fi

# Check for inactive channels
INACTIVE=$(intcoin-cli lightning listchannels | jq '[.channels[] | select(.active == false)] | length')
if [ "$INACTIVE" -gt 0 ]; then
    echo "WARNING: $INACTIVE inactive channels"
fi

echo "Health check passed"
```

### Prometheus Metrics

Enable metrics endpoint:

```ini
lightning.prometheus=1
lightning.prometheusport=9100
```

Metrics available:
- `lightning_channels_active`
- `lightning_channels_pending`
- `lightning_balance_local_mint`
- `lightning_balance_remote_mint`
- `lightning_payments_sent_total`
- `lightning_payments_received_total`
- `lightning_fees_earned_mint`

## Maintenance Tasks

### Daily

- Check logs for errors
- Verify all channels active
- Monitor disk space

### Weekly

- Export channel backups
- Review fee income
- Check watchtower status

### Monthly

- Full database backup
- Test recovery procedure
- Review channel balance distribution
- Update node software if needed

## Upgrading

### Preparation

```bash
# Backup first
intcoin-cli stop
cp -r ~/.intcoin/lightning/ /backup/lightning-pre-upgrade/
```

### Upgrade Process

```bash
# Stop node
intcoin-cli stop

# Install new version
# (method depends on installation type)

# Start with new version
intcoind -daemon
```

### Verify Upgrade

```bash
intcoin-cli lightning getinfo
# Check version and channel status
```

## Troubleshooting

### Node Won't Start

Check logs:
```bash
tail -100 ~/.intcoin/debug.log
```

Common issues:
- Port already in use
- Database corruption
- Insufficient disk space

### Channels Inactive

```bash
# Check peer connectivity
intcoin-cli lightning listpeers

# Try reconnecting
intcoin-cli lightning connect <node_id>@<host>:<port>
```

### High Memory Usage

Reduce cache sizes:
```ini
lightning.dbcache=64
```

### Slow Performance

- Increase database cache
- Check disk I/O
- Consider SSD upgrade

## Resource Requirements

### Minimum

- CPU: 2 cores
- RAM: 2 GB
- Storage: 10 GB
- Network: 10 Mbps

### Recommended (Routing Node)

- CPU: 4+ cores
- RAM: 8 GB
- Storage: 100 GB SSD
- Network: 100 Mbps

### Large Routing Node

- CPU: 8+ cores
- RAM: 16 GB
- Storage: 500 GB NVMe
- Network: 1 Gbps

## Logging

### Log Levels

```ini
lightning.debug=channel,htlc,routing,peer
```

Categories:
- `channel` - Channel state changes
- `htlc` - HTLC operations
- `routing` - Pathfinding
- `peer` - Peer connections
- `gossip` - Network gossip
- `invoice` - Invoice creation/payment
- `watchtower` - Watchtower operations

### Log Rotation

```ini
lightning.logsize=100  # MB before rotation
lightning.logkeep=7    # Days to keep
```

## Multiple Node Setup

For advanced operators:

```bash
# Node 1
intcoind -datadir=/node1 -lightning.port=9735

# Node 2
intcoind -datadir=/node2 -lightning.port=9736
```

Each node needs:
- Separate data directory
- Different ports
- Separate wallet

## Disaster Recovery

See [Backup & Recovery](backup-recovery.md) for full guide.

Quick reference:

```bash
# Export backup
intcoin-cli lightning exportchannelbackup > backup.json

# Emergency recovery
intcoin-cli lightning importchannelbackup "$(cat backup.json)"
```
