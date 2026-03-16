# AssumeUTXO Snapshots

**Version**: 1.5.18
**Last Updated**: March 16, 2026

This document describes INTcoin's AssumeUTXO feature, which enables fast initial sync by loading a UTXO set snapshot and validating blocks in the background.

---

## Table of Contents

- [Overview](#overview)
- [How It Works](#how-it-works)
- [Snapshot Format](#snapshot-format)
- [Activation Process](#activation-process)
- [Background Validation](#background-validation)
- [Creating Snapshots](#creating-snapshots)
- [Loading Snapshots](#loading-snapshots)
- [Security Considerations](#security-considerations)
- [Configuration](#configuration)

---

## Overview

AssumeUTXO allows nodes to start with a pre-synced UTXO set snapshot, dramatically reducing initial sync time:

| Sync Method | Time | Security |
|-------------|------|----------|
| Full validation | Hours to days | Full |
| AssumeUTXO | Minutes | Full (after background validation) |
| Headers-only | Seconds | None (SPV-level) |

**Key Principle**: The snapshot is trusted initially, but full validation happens in the background. Once background validation completes, security is identical to full sync.

---

## How It Works

### Traditional Sync

```
┌─────────────────────────────────────────────────────────────┐
│                    Traditional Sync                          │
├─────────────────────────────────────────────────────────────┤
│                                                              │
│  Genesis → Block 1 → Block 2 → ... → Block N → Tip          │
│     ↓         ↓         ↓              ↓        ↓           │
│  Validate  Validate  Validate      Validate  Validate       │
│                                                              │
│  Time: O(N) where N = chain height                          │
└─────────────────────────────────────────────────────────────┘
```

### AssumeUTXO Sync

```
┌─────────────────────────────────────────────────────────────┐
│                    AssumeUTXO Sync                           │
├─────────────────────────────────────────────────────────────┤
│                                                              │
│  PHASE 1: Fast Sync (foreground)                            │
│  ┌─────────────────────────────────────────────────────┐    │
│  │ Load UTXO snapshot at block S                        │    │
│  │ Sync blocks S+1 → Tip                                │    │
│  │ Node is USABLE                                       │    │
│  └─────────────────────────────────────────────────────┘    │
│                                                              │
│  PHASE 2: Background Validation                              │
│  ┌─────────────────────────────────────────────────────┐    │
│  │ Validate Genesis → Block S in background             │    │
│  │ Verify snapshot hash matches validated UTXO set     │    │
│  │ Node achieves FULL SECURITY                         │    │
│  └─────────────────────────────────────────────────────┘    │
│                                                              │
└─────────────────────────────────────────────────────────────┘
```

---

## Snapshot Format

### File Structure

```
┌─────────────────────────────────────────────────────────────┐
│                    Snapshot File Layout                      │
├─────────────────────────────────────────────────────────────┤
│ Offset    │ Size     │ Field                                │
├───────────┼──────────┼──────────────────────────────────────┤
│ 0         │ 4 bytes  │ Magic ("INTU" = 0x494E5455)          │
│ 4         │ 4 bytes  │ Version (1)                          │
│ 8         │ 4 bytes  │ Block height                         │
│ 12        │ 32 bytes │ Block hash at snapshot height        │
│ 44        │ 32 bytes │ UTXO set hash                        │
│ 76        │ 8 bytes  │ Number of UTXOs                      │
│ 84        │ 8 bytes  │ Cumulative transaction count         │
│ 92        │ Variable │ UTXO entries (sorted by outpoint)    │
└─────────────────────────────────────────────────────────────┘
```

### Metadata Structure

```cpp
struct UTXOSnapshotMetadata {
    static constexpr uint32_t SNAPSHOT_MAGIC = 0x494E5455;  // "INTU"
    static constexpr uint32_t SNAPSHOT_VERSION = 1;

    uint32_t magic{SNAPSHOT_MAGIC};
    uint32_t version{SNAPSHOT_VERSION};
    int32_t height{0};              // Block height
    uint256 blockhash;              // Block hash at height
    uint256 utxoSetHash;            // SHA256 of serialized UTXO set
    uint64_t nCoins{0};             // Number of UTXOs
    uint64_t nTxs{0};               // Cumulative transaction count
};
```

### UTXO Entry Format

Each UTXO entry contains:

```cpp
struct SerializedUTXO {
    COutPoint outpoint;  // 36 bytes (32 txid + 4 index)
    Coin coin;           // Variable size
};

// Coin serialization
struct Coin {
    uint32_t heightAndCoinbase;  // Height << 1 | coinbase flag
    CTxOut out;                   // Value + scriptPubKey
};
```

### Hash Calculation

The UTXO set hash is computed deterministically:

```cpp
uint256 CalculateUTXOSetHash(const IUTXOSet& utxoSet) {
    crypto::SHA3_256 hasher;
    hasher.Init();

    // Process UTXOs in deterministic order (sorted by outpoint)
    utxoSet.ForEachCoin([&](const COutPoint& outpoint, const Coin& coin) {
        // Serialize outpoint
        hasher.Update(outpoint.hash);
        uint32_t n = outpoint.n;
        hasher.Update(ByteSpan(reinterpret_cast<uint8_t*>(&n), 4));

        // Serialize coin
        DataStream ss;
        ss << coin;
        hasher.Update(ss.data(), ss.size());

        return true;  // Continue iteration
    });

    return hasher.Finalize();
}
```

---

## Activation Process

### Hardcoded Snapshots

Trusted snapshot parameters are hardcoded in the consensus code:

```cpp
// In consensus/params.h
struct AssumeUTXOData {
    int height;
    uint256 blockhash;
    uint256 utxoSetHash;
    uint64_t nCoins;
    uint64_t nTxs;
};

// In chainparams.cpp
static const std::vector<AssumeUTXOData> MAINNET_ASSUMEUTXO = {
    {
        .height = 840000,
        .blockhash = uint256S("00000..."),
        .utxoSetHash = uint256S("abcde..."),
        .nCoins = 150000000,
        .nTxs = 900000000,
    },
};
```

### Activation Steps

1. **User obtains snapshot file** (trusted source or generated)
2. **Node loads snapshot** via RPC or startup flag
3. **Metadata validated** against hardcoded parameters
4. **UTXO set loaded** into separate database
5. **Node syncs forward** from snapshot height
6. **Background validation** starts from genesis

---

## Background Validation

### Two Chainstates

During AssumeUTXO operation, the node maintains two chainstates:

```
┌─────────────────────────────────────────────────────────────┐
│                    Dual Chainstate                           │
├─────────────────────────────────────────────────────────────┤
│                                                              │
│  Snapshot Chainstate (foreground)                           │
│  ┌─────────────────────────────────────────────────────┐    │
│  │ UTXO set from snapshot                               │    │
│  │ Validates new blocks                                 │    │
│  │ Used for wallet, RPC, mempool                        │    │
│  └─────────────────────────────────────────────────────┘    │
│                                                              │
│  Background Chainstate                                       │
│  ┌─────────────────────────────────────────────────────┐    │
│  │ UTXO set built from genesis                          │    │
│  │ Validates historical blocks                          │    │
│  │ Catches up to snapshot height                        │    │
│  └─────────────────────────────────────────────────────┘    │
│                                                              │
└─────────────────────────────────────────────────────────────┘
```

### Validation Completion

When background validation reaches the snapshot height:

```cpp
void OnBackgroundValidationComplete() {
    // Calculate UTXO hash from validated chainstate
    uint256 validatedHash = CalculateUTXOSetHash(backgroundUtxoSet);

    // Compare with snapshot hash
    if (validatedHash != snapshotMetadata.utxoSetHash) {
        // CRITICAL: Snapshot was invalid!
        LogPrintf("ERROR: AssumeUTXO validation failed!\n");
        LogPrintf("Expected: %s\n", snapshotMetadata.utxoSetHash.ToString());
        LogPrintf("Got: %s\n", validatedHash.ToString());

        // Switch to validated chainstate
        SwitchToValidatedChainstate();
        return;
    }

    // Success! Merge chainstates
    LogPrintf("AssumeUTXO validated successfully!\n");
    MergeChainstates();
}
```

---

## Creating Snapshots

### Via RPC

```bash
# Create snapshot at current height
intcoin-cli dumptxoutset /path/to/snapshot.dat

# Response includes metadata for verification
{
  "coins_written": 75000000,
  "base_hash": "0000000000000000000...",
  "base_height": 840000,
  "path": "/path/to/snapshot.dat"
}
```

### Programmatic Creation

```cpp
#include <storage/utxo.h>

// Create snapshot from current UTXO set
storage::UTXOSnapshotMetadata metadata;
metadata.height = chainman.ActiveHeight();
metadata.blockhash = chainman.ActiveTip()->GetBlockHash();

auto result = storage::DumpUTXOSnapshot(
    utxoSet,
    snapshotPath,
    metadata
);

if (result == storage::SnapshotResult::SUCCESS) {
    LogPrintf("Snapshot created: %s\n", snapshotPath.string());
    LogPrintf("Height: %d\n", metadata.height);
    LogPrintf("Hash: %s\n", metadata.utxoSetHash.ToString());
    LogPrintf("Coins: %llu\n", metadata.nCoins);
}
```

---

## Loading Snapshots

### Via Command Line

```bash
# Load snapshot at startup
intcoind -loadutxosnapshot=/path/to/snapshot.dat
```

### Via RPC

```bash
# Load snapshot on running node
intcoin-cli loadtxoutset /path/to/snapshot.dat

# Response
{
  "coins_loaded": 75000000,
  "tip_hash": "0000000000000000000...",
  "base_height": 840000,
  "path": "/path/to/snapshot.dat"
}
```

### Programmatic Loading

```cpp
#include <storage/utxo.h>

storage::UTXOSnapshotMetadata metadata;
auto result = storage::LoadUTXOSnapshot(
    utxoSet,
    snapshotPath,
    metadata,
    true  // verify hash
);

switch (result) {
    case storage::SnapshotResult::SUCCESS:
        LogPrintf("Snapshot loaded at height %d\n", metadata.height);
        break;
    case storage::SnapshotResult::HASH_MISMATCH:
        LogPrintf("ERROR: Snapshot hash mismatch!\n");
        break;
    case storage::SnapshotResult::INVALID_VERSION:
        LogPrintf("ERROR: Unsupported snapshot version\n");
        break;
    // ... handle other errors
}
```

---

## Security Considerations

### Trust Model

| Phase | Trust Level | Risk |
|-------|-------------|------|
| Snapshot loaded, not validated | Trust snapshot | Full trust in snapshot source |
| Background validation in progress | Partial | Gradually reducing |
| Background validation complete | Full | Identical to full sync |

### Attack Vectors

| Attack | Mitigation |
|--------|------------|
| Malicious snapshot | Hardcoded hash verification |
| Man-in-middle | Download from trusted source |
| Corrupted file | SHA256 integrity check |
| Outdated snapshot | Height/hash verification |

### Verification Steps

1. **Magic number**: Confirms file type
2. **Version**: Ensures compatible format
3. **Block hash**: Matches known block at height
4. **UTXO hash**: Matches hardcoded expectation
5. **Coin count**: Matches metadata
6. **Background validation**: Full verification

### Best Practices

1. **Download from official sources** (international-coin.org)
2. **Verify signatures** on snapshot files
3. **Wait for background validation** for high-value operations
4. **Check validation status** via `getblockchaininfo`

```bash
# Check AssumeUTXO status
intcoin-cli getblockchaininfo

# Look for:
{
  "assumeutxo": {
    "active": true,
    "snapshot_blockhash": "0000...",
    "validated": false,
    "validation_progress": 0.75,
    "background_height": 630000
  }
}
```

---

## Configuration

### Command Line Options

```bash
# Load snapshot at startup
intcoind -loadutxosnapshot=/path/to/snapshot.dat

# Disable AssumeUTXO (force full sync)
intcoind -noassumeutxo

# Set background validation thread priority
intcoind -assumeutxo-validation-threads=2
```

### RPC Commands

| Command | Description |
|---------|-------------|
| `dumptxoutset <path>` | Create snapshot at current height |
| `loadtxoutset <path>` | Load snapshot file |
| `getblockchaininfo` | Check AssumeUTXO status |

---

## Implementation Files

- `/src/storage/utxo.h` - Snapshot structures and functions
- `/src/storage/utxo.cpp` - Snapshot creation and loading
- `/src/storage/chainstate.cpp` - Dual chainstate management
- `/src/consensus/params.h` - Hardcoded snapshot parameters

---

## See Also

- [STORAGE.md](STORAGE.md) - UTXO set storage
- [IBD_OPTIMIZATION.md](IBD_OPTIMIZATION.md) - Sync optimization
- [CONSENSUS.md](CONSENSUS.md) - Validation rules
