# Lightning Backup & Recovery

Protecting your Lightning funds and recovering from failures.

## Overview

Lightning channels are stateful - losing state can mean losing funds. This guide covers:

1. What needs backing up
2. Backup strategies
3. Recovery procedures
4. Best practices

## What to Backup

### Critical Data

| Data | Location | Importance |
|------|----------|------------|
| Wallet seed | Memory/paper | **Critical** - Base of all keys |
| Channel database | `~/.intcoin/lightning/` | **Critical** - Current state |
| Static channel backups | Export manually | Important - Emergency recovery |
| Watchtower registrations | Automatic | Important - Offline protection |

### Wallet Seed

The HD seed generates all keys:

```bash
# Display seed (one-time at wallet creation)
# Store this securely - it's shown only once!
```

The seed alone **cannot** recover channel funds - you also need channel state.

### Channel Database

Contains:
- All channel states
- HTLC data
- Revocation secrets
- Commitment transactions

Location: `~/.intcoin/lightning/channel.db`

### Static Channel Backups (SCB)

Encrypted backup of channel information:
- Funding outpoints
- Remote node pubkeys
- Other recovery data

Used for **emergency** close via counterparty's help.

## Backup Methods

### Method 1: Database Backup

Simple copy of the Lightning database:

```bash
# Stop Lightning (to ensure consistency)
intcoin-cli stop

# Copy database
cp -r ~/.intcoin/lightning/ /backup/lightning-$(date +%Y%m%d)/

# Restart
intcoind -daemon
```

**Important**: Must stop node to avoid corruption.

### Method 2: Static Channel Backup

Export SCB while running:

```bash
intcoin-cli lightning exportchannelbackup
```

Response:
```json
{
  "single_chan_backups": {
    "chan_backups": [
      {
        "channel_id": "abc123...",
        "backup": "base64encodeddata..."
      }
    ]
  },
  "multi_chan_backup": "base64encodedmultibackup..."
}
```

Save the `multi_chan_backup` securely.

### Method 3: Automated Backups

Configure automatic backups:

```ini
# intcoin.conf
lightning.backuppath=/secure/backup/path/
lightning.backupinterval=3600  # Every hour
```

Or use a hook script:

```bash
#!/bin/bash
# backup-hook.sh - Called on channel state changes

BACKUP_DIR="/secure/backup/"
DATE=$(date +%Y%m%d_%H%M%S)

intcoin-cli lightning exportchannelbackup > "${BACKUP_DIR}/scb_${DATE}.json"
```

### Method 4: Watchtower + SCB

Combine for maximum protection:

1. Register with watchtowers (handles breaches)
2. Maintain SCB backups (handles data loss)
3. Both together = comprehensive protection

## Recovery Procedures

### Scenario 1: Full Database Available

If you have a clean database backup:

```bash
# Stop node
intcoin-cli stop

# Restore database
rm -rf ~/.intcoin/lightning/
cp -r /backup/lightning-YYYYMMDD/ ~/.intcoin/lightning/

# Start node
intcoind -daemon
```

Channels should resume normally.

### Scenario 2: SCB Only (Emergency)

When only static channel backup is available:

```bash
# Import the backup
intcoin-cli lightning importchannelbackup "base64encodedbackup..."
```

This triggers **emergency close** of all channels:
1. Node contacts each counterparty
2. Requests they force-close channels
3. Funds return after time lock

**Warning**: This is destructive - all channels close.

### Scenario 3: Seed Only (Worst Case)

If you only have the wallet seed:

1. Restore wallet from seed
2. On-chain funds are recovered
3. Lightning funds **cannot** be recovered without SCB
4. If counterparties are honest and contactable, they may help

**Prevention**: Always maintain SCB backups!

### Scenario 4: Corrupted Database

Signs of corruption:
- Node won't start
- Channel errors in log
- Missing transactions

Recovery steps:

```bash
# Try repair first
intcoind -lightning.repairdb

# If repair fails, use SCB
intcoin-cli lightning importchannelbackup "..."
```

## Best Practices

### Backup Frequency

| Event | Action |
|-------|--------|
| New channel opened | Export SCB immediately |
| Channel closed | Update SCB |
| Large payment | Consider SCB update |
| Daily | Automated backup |

### Storage Locations

Use multiple independent locations:

1. **Local encrypted drive**
2. **Cloud storage** (encrypted)
3. **Physical backup** (USB in safe)
4. **Geographic distribution**

### Encryption

Always encrypt backups:

```bash
# Encrypt with GPG
gpg --encrypt --recipient your@email.com backup.json

# Encrypt with age
age --encrypt -r age1... backup.json > backup.json.age
```

### Testing

Regularly test recovery:

1. Restore to separate machine
2. Verify data integrity
3. Test SCB import on testnet
4. Document recovery steps

## Watchtower Integration

Watchtowers complement backups:

| Scenario | Backup | Watchtower |
|----------|--------|------------|
| Breach while offline | ❌ Can't help | ✅ Broadcasts penalty |
| Data loss | ✅ Restores channels | ❌ Can't help |
| Both together | Full protection | Full protection |

Setup:
```bash
intcoin-cli lightning registertower tower.example.com:9911
```

## Common Mistakes

### 1. Not Backing Up After Changes

Every channel open/close changes state. Update backups.

### 2. Hot Backup While Running

Database copy while node running = potential corruption.

### 3. Single Backup Location

One location fails = total loss. Use multiple.

### 4. Unencrypted Backups

Channel data is sensitive. Always encrypt.

### 5. Untested Recovery

Test recovery before you need it.

## Recovery Checklist

When disaster strikes:

- [ ] Stop panicking
- [ ] Identify what data is available
- [ ] Choose appropriate recovery path
- [ ] Stop node if running
- [ ] Make copy of current state (even if corrupt)
- [ ] Attempt recovery
- [ ] Verify funds recovered
- [ ] Update backup strategy

## Monitoring

Set up alerts for:

```bash
# Check backup age
find /backup -name "*.json" -mtime +1

# Verify backup size
ls -la /backup/latest.json

# Test decryption
gpg --decrypt /backup/latest.json.gpg > /dev/null
```

## Summary

| Priority | Action | Frequency |
|----------|--------|-----------|
| 1 | Store seed securely | Once |
| 2 | Register watchtowers | Once per tower |
| 3 | SCB backup | Every state change |
| 4 | Full database backup | Daily |
| 5 | Test recovery | Monthly |

Your funds' safety depends on following these practices consistently.
