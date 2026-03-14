# INTcoin Advanced Consensus Features

This document describes the advanced consensus features implemented in INTcoin v1.8.0+.

## Table of Contents

1. [BIP 68 Sequence Locks](#bip-68-sequence-locks)
2. [BIP 65 OP_CHECKLOCKTIMEVERIFY](#bip-65-op_checklocktimeverify)
3. [BIP 112 OP_CHECKSEQUENCEVERIFY](#bip-112-op_checksequenceverify)
4. [AssumeUTXO](#assumeutxo)
5. [Compact Block Filters (BIP 157/158)](#compact-block-filters-bip-157158)
6. [Digishield V5](#digishield-v5)

---

## BIP 68 Sequence Locks

**File**: `src/consensus/sequence.h`, `src/consensus/sequence.cpp`

BIP 68 enables relative timelocks using the `nSequence` field of transaction inputs. This allows outputs to be locked for a specific number of blocks or time period after they are confirmed.

### nSequence Encoding

When the disable flag (bit 31) is NOT set:

| Bits | Field | Description |
|------|-------|-------------|
| 31 | Disable | If set, relative locktime is disabled for this input |
| 22 | Type | 0 = block height, 1 = time (512-second units) |
| 0-15 | Value | Lock value (blocks or 512-second intervals) |

### Usage

```cpp
#include <consensus/sequence.h>

// Calculate sequence locks for a transaction
Consensus::SequenceLock lock = Consensus::CalculateSequenceLocks(
    tx, flags, prevHeights, tip);

// Check if locks are satisfied
if (lock.IsSatisfied(blockHeight, medianTimePast)) {
    // Transaction can be included
}
```

### Constants

```cpp
namespace SequenceLockConstants {
    constexpr uint32_t DISABLE_FLAG = (1U << 31);
    constexpr uint32_t TYPE_FLAG = (1U << 22);
    constexpr uint32_t VALUE_MASK = 0x0000FFFF;
    constexpr int64_t TIME_GRANULARITY = 512;  // seconds
    constexpr int32_t MAX_RELATIVE_LOCK_BLOCKS = 65535;
    constexpr int64_t MAX_RELATIVE_LOCK_TIME = 65535 * 512;  // ~388 days
}
```

---

## BIP 65 OP_CHECKLOCKTIMEVERIFY

**File**: `src/script/interpreter.cpp`

OP_CHECKLOCKTIMEVERIFY (CLTV) enables absolute timelocks in scripts. It verifies that a transaction's nLockTime meets a minimum threshold.

### Script Usage

```
<locktime> OP_CHECKLOCKTIMEVERIFY OP_DROP <pubkey> OP_CHECKSIG
```

### Implementation

```cpp
case OP_CHECKLOCKTIMEVERIFY: {
    if (!(flags & SCRIPT_VERIFY_CHECKLOCKTIMEVERIFY)) {
        break;  // Treat as NOP if not enabled
    }
    if (stack.empty()) {
        return set_error(serror, ScriptError::INVALID_STACK_OPERATION);
    }

    CScriptNum nLockTime(stack.back(), true, 5);
    if (nLockTime < 0) {
        return set_error(serror, ScriptError::NEGATIVE_LOCKTIME);
    }

    if (!checker.CheckLockTime(nLockTime.GetInt64())) {
        return set_error(serror, ScriptError::UNSATISFIED_LOCKTIME);
    }
    break;
}
```

---

## BIP 112 OP_CHECKSEQUENCEVERIFY

**File**: `src/script/interpreter.cpp`

OP_CHECKSEQUENCEVERIFY (CSV) enables relative timelocks in scripts. It verifies that an input's sequence number meets a minimum relative lock requirement.

### Script Usage

```
<sequence> OP_CHECKSEQUENCEVERIFY OP_DROP <pubkey> OP_CHECKSIG
```

### Relationship with BIP 68

- BIP 68 defines the encoding of relative locks in nSequence
- BIP 112 provides the script opcode to enforce relative locks
- Both must be enabled together for relative timelocks to work

---

## AssumeUTXO

**File**: `src/storage/utxo.h`, `src/storage/utxo.cpp`, `src/storage/chainstate.cpp`

AssumeUTXO allows fast initial sync by loading a pre-computed UTXO set snapshot at a known block height, then validating the full chain in background.

### Snapshot Format

```cpp
struct UTXOSnapshotMetadata {
    static constexpr uint32_t SNAPSHOT_MAGIC = 0x494E5455;  // "INTU"
    static constexpr uint32_t SNAPSHOT_VERSION = 1;

    uint32_t magic;
    uint32_t version;
    int32_t height;             // Block height of snapshot
    uint256 blockhash;          // Block hash at height
    uint256 utxoSetHash;        // Hash of serialized UTXO set
    uint64_t nCoins;            // Number of UTXOs
    uint64_t nTxs;              // Cumulative transaction count
};
```

### Usage

```cpp
// Dump current UTXO set to snapshot
UTXOSnapshotMetadata metadata;
auto result = storage::DumpUTXOSnapshot(utxoSet, path, metadata);

// Load snapshot
UTXOSnapshotMetadata loadedMeta;
auto result = storage::LoadUTXOSnapshot(utxoSet, path, loadedMeta, true);

// Verify against consensus params
const auto* assumeData = params.GetAssumeUTXO(height);
if (assumeData && chainState.VerifyAssumeUTXO(height, *assumeData)) {
    // Snapshot matches known good state
}
```

### Consensus Parameters

```cpp
struct Params {
    struct AssumeUTXOData {
        int32_t height;
        uint256 blockhash;
        uint256 utxoSetHash;
        uint64_t nCoins;
        uint64_t nTxs;
    };

    std::vector<AssumeUTXOData> assumeutxo;

    const AssumeUTXOData* GetAssumeUTXO(int32_t height) const;
};
```

---

## Compact Block Filters (BIP 157/158)

**File**: `src/blockfilter/blockfilter.h`, `src/blockfilter/blockfilter.cpp`

Compact block filters enable light clients to efficiently determine if a block contains transactions relevant to them without downloading full blocks.

### Filter Types

| Type | ID | Description |
|------|----|-----------  |
| Basic | 0x00 | Contains scriptPubKeys from outputs and spent inputs |

### Golomb-Rice Coded Sets (GCS)

Filters use GCS for compact probabilistic set representation:

- **M** = 784931 (false positive rate = 1/M per element)
- **P** = 19 (Golomb-Rice parameter)

### Usage

```cpp
#include <blockfilter/blockfilter.h>

// Create filter for a block
std::vector<CScript> undoData;  // Spent scriptPubKeys
BlockFilter filter(FilterType::BASIC, block, undoData);

// Match an element
std::vector<uint8_t> scriptData(script.begin(), script.end());
if (filter.Match(scriptData)) {
    // Block may contain relevant transaction
}

// Match any of multiple elements
std::set<std::vector<uint8_t>> watchedScripts;
if (filter.MatchAny(watchedScripts)) {
    // At least one watched script may be in block
}

// Serialize for network
std::vector<uint8_t> data = filter.Serialize();

// Compute filter header chain
uint256 prevHeader = previousFilter.ComputeHeader(prevPrevHeader);
uint256 header = filter.ComputeHeader(prevHeader);
```

### Block Filter Index

```cpp
BlockFilterIndex index(FilterType::BASIC);

// Add filters as blocks are processed
index.AddFilter(height, filter);

// Get filter header at height (for verification)
uint256 header = index.GetFilterHeader(height);

// Rewind on reorg
index.Rewind(newTipHeight);
```

### False Positive Rate

With M = 784931:
- Single element query: ~0.000127% false positive rate
- Typical wallet (100 addresses): ~1.27% chance of false positive per block

---

## Digishield V5

**File**: `src/pow/difficulty.h`, `src/pow/difficulty.cpp`

Digishield V5 is an enhanced difficulty adjustment algorithm with improved stability and attack resistance.

### Improvements Over V3

| Feature | V3 | V5 |
|---------|----|----|
| Averaging | Simple average | Weighted average (exponential decay) |
| Bounds | Symmetric | Asymmetric (faster up than down) |
| Damping | 75/25 fixed | 75/25 with asymmetric limits |

### Weighted Averaging

Recent blocks have more influence on adjustment:

```
Weight(i) = decay^i  where i=0 is most recent, decay=0.85

WeightedTimespan = sum(interval[i] * weight[i])
```

### Asymmetric Bounds

- **Max increase**: 16% per adjustment (protects against hash attacks)
- **Max decrease**: 8% per adjustment (smooth hashrate decline)

### Usage

```cpp
// V5 difficulty calculation
uint32_t newBits = mining::GetNextWorkRequiredV5(
    pindexLast, nHeight, params, getBlockHeader);

// Weighted timespan
int64_t weighted = mining::CalculateWeightedTimespan(blockTimes, 0.85);

// Asymmetric damping
int64_t adjusted = mining::ApplyAsymmetricDamping(
    actualTimespan, targetTimespan,
    16,  // maxIncreasePercent
    8    // maxDecreasePercent
);

// Median timestamp (for timestamp manipulation resistance)
int64_t median = mining::MedianTimestamp(timestamps, 3);
```

### Configuration

The algorithm uses consensus parameters:

```cpp
struct Params {
    int64_t nPowTargetSpacing;           // Target block time (120s)
    int64_t nDigishieldAveragingWindow;  // Blocks to average (17)
    int64_t nDigishieldMaxAdjustDown;    // Max decrease % (32)
    int64_t nDigishieldMaxAdjustUp;      // Max increase % (16)
};
```

---

## Network Protocol Messages

### getcfilters / cfilter (BIP 157)

Request and receive compact filters:

```
getcfilters: filter_type (1 byte) | start_height (4 bytes) | stop_hash (32 bytes)
cfilter: filter_type (1 byte) | block_hash (32 bytes) | filter_data (variable)
```

### getcfheaders / cfheaders (BIP 157)

Request and receive filter headers:

```
getcfheaders: filter_type (1 byte) | start_height (4 bytes) | stop_hash (32 bytes)
cfheaders: filter_type (1 byte) | stop_hash (32 bytes) | prev_header (32 bytes) | filter_hashes (variable)
```

---

## Test Coverage

Run consensus v2 tests:

```bash
./bin/test_intcoin --run_test=blockfilter_tests
./bin/test_intcoin --run_test=consensus_tests/sequence_lock_*
./bin/test_intcoin --run_test=consensus_tests/digishield_v5_*
```

---

## References

- [BIP 65](https://github.com/bitcoin/bips/blob/master/bip-0065.mediawiki) - OP_CHECKLOCKTIMEVERIFY
- [BIP 68](https://github.com/bitcoin/bips/blob/master/bip-0068.mediawiki) - Relative lock-time using consensus-enforced sequence numbers
- [BIP 112](https://github.com/bitcoin/bips/blob/master/bip-0112.mediawiki) - OP_CHECKSEQUENCEVERIFY
- [BIP 157](https://github.com/bitcoin/bips/blob/master/bip-0157.mediawiki) - Client Side Block Filtering
- [BIP 158](https://github.com/bitcoin/bips/blob/master/bip-0158.mediawiki) - Compact Block Filters for Light Clients
