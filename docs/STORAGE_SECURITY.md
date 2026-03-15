# Storage Module Security

This document describes the security measures implemented in the INTcoin storage module (`src/storage/`).

## Overview

The storage module handles persistent blockchain data including blocks, undo data, UTXO set, and chain state. These components are critical infrastructure that must be resistant to corruption, DoS attacks, and malicious data.

## Components

### Database Layer (`db.h/cpp`)

The database layer provides key-value storage with memory and LevelDB backends.

#### Security Measures

**1. Memory Database Size Limits (DoS Prevention)**

```cpp
static constexpr size_t MAX_MEMORY_DB_SIZE = 512 * 1024 * 1024;    // 512 MiB
static constexpr size_t MAX_BATCH_SIZE = 64 * 1024 * 1024;         // 64 MiB
static constexpr size_t MAX_MEMORY_DB_ENTRIES = 10000000;          // 10 million
```

- **Risk**: Unbounded in-memory data growth could exhaust memory
- **Protection**: Hard limits on total size and entry count
- **Impact**: Prevents OOM from malicious or runaway operations

**2. Batch Size Limits**

```cpp
void MemoryBatch::Put(std::span<const uint8_t> key, std::span<const uint8_t> value) {
    size_t opSize = key.size() + value.size() + sizeof(Operation::Type);
    if (m_totalSize + opSize > MAX_BATCH_SIZE) {
        return;  // Silently reject
    }
    // ... add operation
}
```

- **Risk**: Large batch operations could exhaust memory
- **Protection**: 64MB limit per batch, operations rejected when full
- **Behavior**: Silent rejection matches LevelDB behavior

### Block Storage (`blockstore.h/cpp`)

Stores blocks in flat files with database index.

#### Security Measures

**1. Undo Data Size Limit**

```cpp
static constexpr size_t MAX_UNDO_DATA_SIZE = 4 * 1024 * 1024;  // 4 MiB
```

- **Risk**: Oversized undo files could exhaust memory during reorgs
- **Protection**: 4MB limit (vs previous 128MB)
- **Rationale**: Even maximum blocks produce <4MB undo data

**2. File Number Validation**

```cpp
static constexpr int32_t MAX_BLOCK_FILE_NUMBER = 1000000;

// In WriteUndo/ReadUndo:
if (locOpt->nFile < 0 || locOpt->nFile > MAX_BLOCK_FILE_NUMBER) {
    return false;
}
```

- **Risk**: Corrupted file numbers could cause path traversal
- **Protection**: Reject file numbers outside valid range
- **Coverage**: Both write and read operations validate

**3. File Position Overflow Protection**

```cpp
// In WriteUndo (matching WriteBlock):
auto tellResult = file.tellp();
if (static_cast<uint64_t>(tellResult) > std::numeric_limits<uint32_t>::max()) {
    return false;  // File too large for 32-bit position
}
uint32_t undoPos = static_cast<uint32_t>(tellResult);
```

- **Risk**: Position overflow could cause truncated location storage
- **Protection**: Explicit bounds check before narrowing cast
- **Consistency**: Same protection as WriteBlock

### UTXO Set (`utxo.h/cpp`)

Stores unspent transaction outputs.

#### Security Measures

**1. Coin Height Serialization Overflow**

```cpp
// Old (vulnerable):
constexpr int32_t MAX_SAFE_HEIGHT = static_cast<int32_t>(0x7FFFFFFF);  // INT32_MAX

// New (safe):
constexpr int32_t MAX_SAFE_HEIGHT = static_cast<int32_t>(0x3FFFFFFF);  // ~1 billion
```

- **Risk**: `height << 1` overflows if height > INT32_MAX/2
- **Protection**: Cap at INT32_MAX/2 (~1 billion blocks)
- **Impact**: Still supports ~2000 years of blocks

**2. Snapshot Coin Data Validation**

```cpp
constexpr uint32_t MAX_SNAPSHOT_COIN_SIZE = 64 * 1024;  // 64 KB

if (dataLen > MAX_SNAPSHOT_COIN_SIZE) {
    return SnapshotResult::READ_FAILED;
}
```

- **Risk**: Malicious snapshot with huge dataLen causes OOM
- **Protection**: 64KB limit per coin entry
- **Rationale**: Normal coins are <1KB, 64KB is generous upper bound

### Chain State (`chainstate.h/cpp`)

Manages chain tip and block index.

#### Security Measures

**1. Block Index Height Validation (Loading)**

```cpp
// In LoadBlockIndex:
if (pindex->nHeight < -1 || pindex->nHeight > Consensus::MAX_BLOCK_HEIGHT) {
    // Skip corrupted entry
    iter->Next();
    continue;
}
```

- **Risk**: Corrupted database with invalid heights causes crash/OOM
- **Protection**: Validate heights during database load
- **Behavior**: Skip invalid entries, continue loading valid ones

**2. SetTip Height Validation**

```cpp
// In CChain::SetTip:
if (pindex->nHeight < 0 || pindex->nHeight > Consensus::MAX_BLOCK_HEIGHT) {
    m_chain.clear();
    return;
}
```

- **Risk**: Invalid height causes OOM in vector resize
- **Protection**: Validate before resize, clear chain on error
- **Safety**: Already existed, documented here for completeness

## Testing

Security tests are located in `src/test/storage_tests.cpp` in the `storage_security_tests` suite:

```bash
./bin/test_intcoin --run_test=storage_security_tests
```

### Test Coverage

| Test | Description |
|------|-------------|
| `undo_position_overflow_protection` | Verifies MAX_BLOCK_FILE_NUMBER constant |
| `snapshot_rejects_oversized_coin_data` | Tests 64KB coin data limit in snapshots |
| `undo_data_size_limit` | Verifies MAX_UNDO_DATA_SIZE = 4MB |
| `memory_batch_size_limit` | Tests 64MB batch size limit |
| `memory_database_entry_limit` | Verifies entry count limits |
| `memory_database_size_tracking` | Tests size tracking on add/delete |
| `block_index_height_validation` | Tests SetTip rejects invalid heights |
| `block_index_negative_height_validation` | Tests negative height rejection |
| `coin_height_shift_no_overflow` | Tests fixed MAX_SAFE_HEIGHT |
| `undo_file_number_validation` | Verifies MAX_BLOCK_FILE_NUMBER |
| `blockstore_undo_security` | Integration test for undo operations |

## Configuration Constants

| Constant | Value | Purpose |
|----------|-------|---------|
| `MAX_MEMORY_DB_SIZE` | 512 MiB | Max in-memory database size |
| `MAX_BATCH_SIZE` | 64 MiB | Max batch operation size |
| `MAX_MEMORY_DB_ENTRIES` | 10 million | Max database entry count |
| `MAX_UNDO_DATA_SIZE` | 4 MiB | Max undo data per block |
| `MAX_BLOCK_FILE_NUMBER` | 1,000,000 | Max block file number |
| `MAX_SNAPSHOT_COIN_SIZE` | 64 KB | Max coin data in snapshot |
| `MAX_SAFE_HEIGHT` | ~1 billion | Max height for serialization |

## Implementation Guidelines

### Adding New Storage Features

1. **Size Limits**: Always add explicit limits to dynamic allocations
2. **Input Validation**: Validate all data read from files/database
3. **Overflow Checks**: Check arithmetic before narrowing casts
4. **File Paths**: Validate file numbers before constructing paths
5. **Error Handling**: Return errors rather than crashing on bad data

### Code Review Checklist

- [ ] Does the change add unbounded allocations? Add limits
- [ ] Are file positions/sizes validated before cast?
- [ ] Are database values validated after deserialization?
- [ ] Are file numbers validated before path construction?
- [ ] Is error handling correct (no silent data loss)?

## Attack Vectors Mitigated

### DoS via Memory Exhaustion

- **Vector**: Attacker sends data causing unbounded memory allocation
- **Mitigations**:
  - Memory database size limits
  - Batch size limits
  - Undo data size limits
  - Snapshot coin data limits

### Corruption Recovery

- **Vector**: Corrupted database causes crash on startup
- **Mitigations**:
  - Height validation during load
  - Skip invalid entries, continue loading
  - Graceful degradation

### Integer Overflow

- **Vector**: Large values cause overflow in calculations
- **Mitigations**:
  - Bounds check before narrowing casts
  - Height shift overflow protection
  - File position overflow protection

### Path Traversal

- **Vector**: Corrupted file numbers create unexpected paths
- **Mitigations**:
  - File number range validation
  - Explicit bounds checking

## Related Documentation

- [STORAGE.md](STORAGE.md) - Storage layer architecture
- [SYNC_SECURITY.md](SYNC_SECURITY.md) - Sync module security
- [CONSENSUS.md](CONSENSUS.md) - Consensus rules and validation
