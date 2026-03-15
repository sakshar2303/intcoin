# Security Audit - March 2026

This document describes security issues identified during a comprehensive architecture review of the INTcoin codebase, along with the fixes applied.

## Audit Scope

Full codebase scan covering:
- Memory safety (buffer overflows, use-after-free)
- Cryptographic issues (timing side-channels, weak randomness)
- Concurrency bugs (data races, deadlocks)
- Input validation (bounds checks, integer overflow)
- DoS vulnerabilities (unbounded allocations, algorithmic complexity)
- Network security (protocol parsing, message limits)
- Consensus safety (validation bypasses)

## Summary

| Severity | Found | Fixed | Already Safe |
|----------|-------|-------|--------------|
| CRITICAL | 0 | - | - |
| HIGH | 2 | 1 | 1 |
| MEDIUM | 7 | 0 | 7 |
| LOW | 3 | 1 | 2 |

## HIGH Severity Issues

### Issue #2: Network Transport memcpy Bounds (ALREADY SAFE)

**File**: `src/net/transport.cpp:72-99`

**Analysis**: The code checks `data.size() < MESSAGE_HEADER_SIZE` at line 60 before any memcpy operations. MESSAGE_HEADER_SIZE is 24 bytes (defined in protocol.h). All memcpy operations access offsets 0, 4, 16, and 20, all within the validated 24-byte range.

**Status**: No fix needed - bounds are properly validated.

### Issue #4: Per-Peer Header Rate Limiting (FIXED)

**File**: `src/node/netprocessing.h`, `src/node/netprocessing.cpp`

**Issue**: The header chain eviction (O(n) operation) could be exploited for CPU exhaustion by continuously sending valid headers without per-peer rate limiting.

**Risk**: DoS attack causing high CPU usage from header processing.

**Fix**: Added `HeaderRateLimiter` using token bucket algorithm:

```cpp
struct HeaderRateLimiter {
    static constexpr double MAX_HEADERS_PER_SECOND = 2000.0;
    static constexpr double BUCKET_SIZE = 10000.0;  // Allow burst during IBD

    bool TryConsume(size_t count);
    bool WouldExceed(size_t count) const;
    void Reset();
};
```

Rate limiting applied in `ProcessHeadersMessage()`:

```cpp
if (!it->second.headerRateLimiter.TryConsume(count)) {
    Misbehaving(peerId, PENALTY_RATE_LIMIT);
    return false;
}
```

**Design rationale**:
- Burst of 10000 headers allowed for IBD (5 getheaders responses)
- Refill at 2000 headers/second (one response per second sustained)
- Legitimate sync unaffected; attacks throttled

**Test coverage**: `net_security_tests.cpp`
- `header_rate_limiter_allows_burst`
- `header_rate_limiter_refills`
- `header_rate_limiter_would_exceed`
- `header_rate_limiter_reset`
- `header_rate_limiter_constants`

## MEDIUM Severity Issues (All Already Safe)

### Issue #1: Compact Block Short ID Bounds

**File**: `src/sync/compactblock.cpp:37`

**Analysis**: The expression `len - (len % 8)` cannot underflow because `len % 8` is always less than or equal to `len`. The SipHash implementation correctly handles remaining bytes via the switch statement (lines 53-62).

**Status**: No fix needed.

### Issue #3: Signed/Unsigned in Difficulty Loop

**File**: `src/sync/headerchain.cpp:45`

**Analysis**: The loop `for (int i = 0; i < nSize - 3; i++)` is inside an `else` block where `nSize > 3` is guaranteed (the `if (nSize <= 3)` at line 39 handles the other case). Therefore `nSize - 3` is always positive.

**Status**: No fix needed.

### Issue #5: Block Template Fee Validation

**File**: `src/mining/block_template.cpp:243-274`

**Analysis**: Lines 268-274 already implement proper MoneyRange() checks:
- Line 249: Skip negative fees
- Line 268: Validate both total and entry are in range
- Line 272: Validate sum doesn't overflow

**Status**: No fix needed.

### Issue #6: Bloom Filter Bit Bounds

**File**: `src/net/bloom.cpp:135-136`

**Analysis**: The filter size is bounded by `MAX_BLOOM_FILTER_SIZE` (36000 bytes). The calculation `vData.size() * 8` cannot overflow (36000 * 8 = 288000 fits in uint32_t). The modulo operation ensures `index < nFilterBits`, and `index >> 3 < vData.size()` is guaranteed by the relationship between nFilterBits and vData.size().

**Status**: No fix needed.

### Issue #7: Orphan Pool Iterator Safety

**File**: `src/sync/orphanpool.cpp:63-67`

**Analysis**: The code copies values rather than references, and the lock is properly held during iteration. Thread safety is correctly implemented.

**Status**: No fix needed.

### Issue #8: Chain Height Contiguity

**File**: `src/storage/chainstate.cpp:81-86`

**Analysis**: Height validation already exists at lines 81-86 with MAX_BLOCK_HEIGHT check. The chain structure is maintained by pprev links, ensuring contiguity by construction.

**Status**: No fix needed.

### Issue #9: Ping/Pong TOCTOU

**File**: `src/node/netprocessing.cpp:1055-1066`

**Analysis**: The lock (`m_peersMutex`) is held during the entire check-and-use sequence, preventing TOCTOU races.

**Status**: No fix needed - properly protected by lock.

## LOW Severity Issues

### Issue #10: Signal Handler Safety (FIXED)

**File**: `src/intcoind.cpp`

**Issue**: The global `g_node` pointer was a raw pointer accessed from a signal handler, which is technically undefined behavior.

**Fix**: Changed to `std::atomic<node::Node*>` with proper memory ordering:

```cpp
std::atomic<bool> g_shutdown_requested{false};
std::atomic<node::Node*> g_node{nullptr};

void SignalHandler(int signum) {
    if (signum == SIGINT || signum == SIGTERM) {
        g_shutdown_requested.store(true, std::memory_order_release);
        node::Node* nodePtr = g_node.load(std::memory_order_acquire);
        if (nodePtr) {
            nodePtr->Stop();
        }
    }
}
```

### Issue #11: Bloom Filter Size Validation (ALREADY SAFE)

**File**: `src/node/netprocessing.cpp:2392-2410`

**Analysis**: The code properly pre-validates CompactSize before deserialization (lines 2392-2411) and double-checks after deserialization (line 2430).

**Status**: No fix needed.

### Issue #12: Stream Fail State (ALREADY SAFE)

**File**: `src/util/serialize.h`

**Analysis**: The DataStream class throws exceptions on read failures, which are caught by the message processing exception handlers throughout the codebase.

**Status**: No fix needed.

## Positive Security Findings

The audit found excellent security practices throughout the codebase:

1. **Overflow Protection**: MoneyRange() checks before all amount accumulations
2. **Integer Safety**: INT64_MIN negation guard in CScriptNum
3. **Cryptographic Cleansing**: SecureZero() used for sensitive data
4. **Rate Limiting**: Token bucket DoS protection for transactions and addresses
5. **Memory Limits**: Bounded pools for orphans, headers, mempool
6. **Thread Safety**: Proper use of std::atomic, std::lock_guard, std::shared_lock
7. **TOCTOU Prevention**: Locks held during check-and-use sequences
8. **Input Validation**: Strict bounds checking on network input

## Test Files

### net_security_tests.cpp (additions)

- `header_rate_limiter_allows_burst` - Initial burst within bucket size
- `header_rate_limiter_refills` - Token refill over time
- `header_rate_limiter_would_exceed` - Pre-check without consumption
- `header_rate_limiter_reset` - Reset restores full bucket
- `header_rate_limiter_constants` - Verify reasonable limits

## Running Security Tests

```bash
# Run all security tests
./bin/test_intcoin --run_test=net_security_tests
./bin/test_intcoin --run_test=script_security_tests
./bin/test_intcoin --run_test=primitives_security_tests

# Run specific rate limiter tests
./bin/test_intcoin --run_test=net_security_tests/header_rate_limiter*
```

## References

- Previous security documentation: `docs/SCRIPT_PRIMITIVES_SECURITY.md`
- BIP173 Bech32 checksum implementation
- Conditional depth limit (MAX_CONDITIONAL_DEPTH = 100)
- Thread-safe hash caching with std::call_once
