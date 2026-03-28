# Lightning Configuration

Complete reference for Lightning node configuration options.

## Configuration File

Lightning options are set in `intcoin.conf` with the `lightning.` prefix:

```ini
# ~/.intcoin/intcoin.conf

# Enable Lightning
lightning=1

# Node identity
lightning.alias=MyAwesomeNode
lightning.color=00d4ff

# Network
lightning.listen=1
lightning.port=2216
lightning.externalip=203.0.113.50

# Channels
lightning.minchansize=100000
lightning.maxchansize=10000000000
```

## Core Options

### `lightning`

Enable or disable the Lightning subsystem.

```ini
lightning=1  # Enable (default: 0)
```

### `lightning.alias`

Human-readable node name (max 32 bytes UTF-8).

```ini
lightning.alias=MyNode
```

### `lightning.color`

Node color in RGB hex format (shown in explorers).

```ini
lightning.color=00d4ff  # Cyan (default)
```

## Network Options

### `lightning.listen`

Accept incoming Lightning connections.

```ini
lightning.listen=1  # Enable (default: 1)
```

### `lightning.port`

Port for Lightning P2P connections.

```ini
lightning.port=2216  # Mainnet default
```

Network defaults:
- Mainnet: 2216
- Testnet: 12216
- Signet: 22216
- Regtest: 32216

### `lightning.externalip`

Public IP address to announce.

```ini
lightning.externalip=203.0.113.50:2216
```

### `lightning.bind`

Local address to bind to.

```ini
lightning.bind=0.0.0.0:2216
```

### `lightning.maxconnections`

Maximum number of Lightning peers.

```ini
lightning.maxconnections=100  # Default: 125
```

## Tor Configuration

### `lightning.tor`

Enable Tor for Lightning.

```ini
lightning.tor=1
lightning.torproxy=127.0.0.1:9050
lightning.torhiddenservice=1
```

### `lightning.torcontrol`

Tor control port for hidden service creation.

```ini
lightning.torcontrol=127.0.0.1:9051
lightning.torpassword=mypassword
```

## Channel Options

### `lightning.minchansize`

Minimum channel capacity in base units.

```ini
lightning.minchansize=100000  # 10 INT (default)
```

### `lightning.maxchansize`

Maximum channel capacity in base units.

```ini
lightning.maxchansize=10000000000  # 1M INT (default)
```

### `lightning.minconfirmations`

Required confirmations for funding transaction.

```ini
lightning.minconfirmations=3  # Default
```

### `lightning.toselfdelay`

CSV delay for local outputs (in blocks).

```ini
lightning.toselfdelay=144  # ~1 day (default)
```

### `lightning.maxhtlcvalueinflightmint`

Maximum value of pending HTLCs (0 = unlimited).

```ini
lightning.maxhtlcvalueinflightmint=0  # Default: unlimited
```

### `lightning.maxacceptedhtlcs`

Maximum concurrent HTLCs per channel.

```ini
lightning.maxacceptedhtlcs=483  # Default
```

### `lightning.channelreserve`

Channel reserve percentage (basis points).

```ini
lightning.channelreserve=100  # 1% (default)
```

## Fee Options

### `lightning.basefee`

Base fee for forwarding payments (in mint).

```ini
lightning.basefee=1000  # 0.1 INT (default)
```

### `lightning.feerate`

Proportional fee rate (millionths).

```ini
lightning.feerate=1  # 0.0001% (default)
```

Example fee calculation:
```
fee = base_fee + (amount * fee_rate / 1,000,000)
fee = 1000 + (10000000 * 1 / 1000000) = 1010 mint
```

## HTLC Options

### `lightning.minhtlcmint`

Minimum HTLC value in mint.

```ini
lightning.minhtlcmint=1000  # 0.1 INT (default)
```

### `lightning.minfinalcltvexpiry`

Minimum CLTV delta for final hop.

```ini
lightning.minfinalcltvexpiry=40  # ~6.7 hours (default)
```

### `lightning.cltvexpirydelta`

CLTV delta for forwarding.

```ini
lightning.cltvexpirydelta=40  # Default
```

## Watchtower Options

### `lightning.watchtower`

Enable built-in watchtower server.

```ini
lightning.watchtower=1
lightning.watchtowerport=9911
```

### `lightning.watchtowerclient`

Connect to external watchtowers.

```ini
lightning.watchtowerclient=1
lightning.watchtowers=tower1.example.com:9911,tower2.example.com:9911
```

### `lightning.watchtowerreward`

Watchtower reward rate (basis points).

```ini
lightning.watchtowerreward=100  # 1% (default)
```

## Autopilot Options

### `lightning.autopilot`

Enable automatic channel opening.

```ini
lightning.autopilot=1
lightning.autopilotallocation=0.6  # 60% of wallet
lightning.autopilotmaxchannels=5
lightning.autopilotminchannelsize=500000  # 50 INT
```

## Database Options

### `lightning.dbpath`

Custom path for Lightning database.

```ini
lightning.dbpath=/path/to/lightning.db
```

### `lightning.dbcache`

Database cache size in MB.

```ini
lightning.dbcache=100  # Default
```

## Logging

### `lightning.debug`

Enable debug logging categories.

```ini
lightning.debug=channel,htlc,routing
```

Categories:
- `channel` - Channel state changes
- `htlc` - HTLC operations
- `routing` - Pathfinding
- `peer` - Peer connections
- `gossip` - Network gossip
- `invoice` - Invoice creation/payment
- `watchtower` - Watchtower operations

## Example Configurations

### Minimal Node

```ini
lightning=1
```

### Public Routing Node

```ini
lightning=1
lightning.alias=INTRouting
lightning.color=7c3aed
lightning.listen=1
lightning.port=2216
lightning.externalip=203.0.113.50
lightning.basefee=500
lightning.feerate=1
lightning.maxchansize=100000000000
```

### Private Node with Watchtower

```ini
lightning=1
lightning.alias=PrivateNode
lightning.listen=0
lightning.watchtowerclient=1
lightning.watchtowers=tower.international-coin.org:9911
```

### Tor-Only Node

```ini
lightning=1
lightning.alias=TorNode
lightning.tor=1
lightning.torproxy=127.0.0.1:9050
lightning.torhiddenservice=1
lightning.listen=1
lightning.onlytor=1
```

## Command-Line Options

All options can be passed on command line:

```bash
intcoind -lightning=1 \
         -lightning.alias=MyNode \
         -lightning.port=2216 \
         -lightning.basefee=1000
```

## Environment Variables

Options can be set via environment:

```bash
export INTCOIN_LIGHTNING=1
export INTCOIN_LIGHTNING_ALIAS=MyNode
intcoind
```
