# Sync Module Security

This document describes the security measures implemented in the INTcoin block synchronization module (`src/sync/`).

## Overview

The sync module handles header-first block synchronization, which is critical infrastructure that must be resistant to DoS attacks and malicious peers. This document covers the security protections implemented in each component.

## Components

### HeaderChain (`headerchain.h/cpp`)

The header chain stores block headers and tracks chain work.

#### Security Measures

**1. Bounded Storage (DoS Prevention)**

```cpp
static constexpr size_t MAX_HEADER_CHAIN_SIZE = 500000;
```

- **Risk**: Malicious peers could send unlimited headers to exhaust memory
- **Protection**: Hard limit of 500,000 headers (~100MB at 200 bytes per CBlockIndex)
- **Eviction**: When limit is reached, oldest headers (furthest from tip) are evicted first
- **Coverage**: Approximately 2 years of blocks at 2-minute intervals

**2. Height Validation**

```cpp
static constexpr int MAX_REASONABLE_HEIGHT = 10000000;
```

- **Risk**: Integer overflow if height approaches INT_MAX
- **Protection**: Reject headers claiming heights above 10 million
- **Rationale**: At 2-minute blocks, this represents ~38 years of chain growth

**3. Proper Work Calculation**

- **Risk**: Incorrect work calculation could affect chain selection
- **Fix**: Delegates to `mining::GetBlockProof()` instead of approximation
- **Impact**: Ensures accurate fork selection decisions

**4. Time Validation**

- Uses `std::chrono::system_clock` for absolute timestamp comparisons
- Prevents accepting blocks with timestamps too far in the future

### OrphanPool (`orphanpool.h/cpp`)

Stores blocks that arrive before their parent block.

#### Security Measures

**1. Block Size Limit**

```cpp
static constexpr size_t MAX_ORPHAN_BLOCK_SIZE = 4 * 1024 * 1024;  // 4MB
```

- **Risk**: Oversized orphan blocks could exhaust memory
- **Protection**: Blocks larger than 4MB are rejected
- **Rationale**: With MAX_ORPHAN_BLOCKS=100, maximum pool size is 400MB

**2. Count Limit**

```cpp
static constexpr size_t MAX_ORPHAN_BLOCKS = 100;
```

- **Protection**: Maximum 100 orphan blocks stored
- **Eviction**: Oldest orphan (by receive time) is evicted when full

**3. Age-Based Expiration**

```cpp
static constexpr auto MAX_ORPHAN_AGE = std::chrono::minutes(20);
```

- **Protection**: Orphans older than 20 minutes are automatically expired
- **Prevents**: Memory being held indefinitely for orphans that will never connect

### SyncManager (`syncman.h/cpp`)

Coordinates header-first block synchronization.

#### Security Measures

**1. Peer Height Validation**

```cpp
if (height < 0 || height > MAX_REASONABLE_HEIGHT) {
    return;  // Reject peer
}
```

- **Risk**: Peers claiming invalid heights could cause integer issues
- **Protection**: Reject peers with negative or unreasonably high heights

**2. Integer Overflow Protection**

```cpp
size_t startIndex = static_cast<size_t>(m_lastBlockHeight) + 1;
if (startIndex > chain.size()) {
    return toRequest;  // Safe exit
}
```

- **Risk**: Adding 1 to m_lastBlockHeight could overflow
- **Protection**: Bounds checking before loop iteration

**3. Lock Ordering Documentation**

```
LOCK ORDERING:
1. SyncManager::m_mutex (outer lock)
2. HeaderChain::m_mutex (inner lock, acquired via HeaderChain methods)
```

- **Risk**: Deadlock from inconsistent lock ordering
- **Protection**: Documented lock hierarchy that must be followed

### IBDState (`ibd.h/cpp`)

Tracks Initial Block Download state.

#### Security Measures

**1. No Re-entry After Completion**

```cpp
if (m_ever_completed) {
    return;  // Never re-enter IBD
}
```

- **Risk**: Re-entering IBD during reorgs could cause inconsistent behavior
- **Protection**: Once IBD exits, it never re-enters regardless of conditions
- **Benefit**: Prevents flip-flopping during temporary chain tip changes

**2. Meyers Singleton Pattern**

```cpp
IBDState& GetIBDState() {
    static IBDState instance;
    return instance;
}
```

- **Risk**: Static initialization order fiasco (SIOF)
- **Protection**: Function-local static ensures thread-safe initialization
- **Standard**: C++11 guarantees thread-safe initialization of function-local statics

**3. Proper Time Handling**

- Uses `std::chrono::system_clock` for absolute timestamps (tip age)
- Uses `std::chrono::steady_clock` for duration measurements (IBD duration)
- **Rationale**: System clock for "what time is it", steady clock for "how long has it been"

### HeadersPresync (`headerspresync.h/cpp`)

Anti-DoS protection during initial header sync.

#### Security Measures

**1. Memory Limit**

```cpp
constexpr size_t MAX_PRESYNC_HEADERS = 10000;
```

- **Risk**: Low-difficulty header chains could exhaust memory
- **Protection**: Only 10,000 minimal headers stored during presync (~800KB)
- **Process**: Full headers only stored after sufficient work is demonstrated

**2. Work Threshold**

- Requires peers to demonstrate sufficient proof-of-work before accepting full headers
- Prevents memory exhaustion from spam chains with trivial difficulty

### StaleTipDetector (`staletip.h/cpp`)

Detects when block sync has stalled.

#### Security Measures

**1. Consistent Time Usage**

- Uses `std::chrono::steady_clock` for duration measurements
- Not affected by system time changes

**2. IBD-Aware Thresholds**

```cpp
constexpr int64_t MAX_TIP_AGE_IBD = 5 * 60;      // 5 minutes during IBD
constexpr int64_t MAX_TIP_AGE_NORMAL = 30 * 60;  // 30 minutes after IBD
```

- Tighter detection during IBD to catch stuck downloads quickly

## Testing

Security tests are located in `src/test/sync_tests.cpp` in the `sync_security_tests` suite:

```bash
./bin/test_intcoin --run_test=sync_security_tests
```

### Test Coverage

| Test | Description |
|------|-------------|
| `header_chain_size_limit` | Verifies MAX_HEADER_CHAIN_SIZE constant |
| `orphan_block_size_limit` | Tests block size validation |
| `peer_height_validation` | Tests rejection of invalid peer heights |
| `ibd_no_reentry_after_completion` | Verifies IBD doesn't re-enter |
| `ibd_singleton_pattern` | Confirms Meyers singleton |
| `orphan_pool_max_count` | Tests count limit and eviction |
| `headers_presync_memory_limit` | Verifies presync memory limit |
| `stale_tip_detector_time_consistency` | Tests time tracking |

## Configuration Constants

| Constant | Value | Purpose |
|----------|-------|---------|
| `MAX_HEADER_CHAIN_SIZE` | 500,000 | Max stored headers |
| `MAX_REASONABLE_HEIGHT` | 10,000,000 | Max valid peer height |
| `MAX_ORPHAN_BLOCKS` | 100 | Max orphan blocks |
| `MAX_ORPHAN_BLOCK_SIZE` | 4MB | Max single orphan size |
| `MAX_ORPHAN_AGE` | 20 min | Orphan expiration time |
| `MAX_PRESYNC_HEADERS` | 10,000 | Presync memory limit |
| `MAX_TIP_AGE_IBD` | 5 min | Stale tip threshold (IBD) |
| `MAX_TIP_AGE_NORMAL` | 30 min | Stale tip threshold (normal) |

## Implementation Guidelines

### Adding New Sync Features

1. **Memory Bounds**: Always add explicit limits to unbounded data structures
2. **Input Validation**: Validate all peer-provided data before use
3. **Time Handling**: Use `steady_clock` for durations, `system_clock` for timestamps
4. **Lock Order**: Document and follow the established lock hierarchy
5. **Integer Safety**: Check for overflow before arithmetic on height/size values

### Code Review Checklist

- [ ] Does the change add unbounded storage? If so, add limits
- [ ] Are peer-provided heights/sizes validated?
- [ ] Is time handling using the correct clock type?
- [ ] Does nested locking follow documented order?
- [ ] Are there potential integer overflow scenarios?

## Related Documentation

- [MINING_SECURITY.md](MINING_SECURITY.md) - Mining module security
- [P2P_SECURITY.md](P2P_SECURITY.md) - P2P networking security
- [NODE_SECURITY.md](NODE_SECURITY.md) - Node module security
- [CONSENSUS.md](CONSENSUS.md) - Consensus rules and validation
