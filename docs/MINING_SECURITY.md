# Mining Security

This document describes the security mechanisms in INTcoin's mining module, including thread safety, cryptographic protections, and DoS mitigations.

## Overview

The mining module (`src/mining/` and `src/pow/`) implements critical security protections:
- Thread-safe statistics with atomic operations
- Cryptographically secure nonce generation
- Memory-bounded header storage
- Deterministic difficulty calculations
- Input sanitization

## Thread Safety

### Atomic Mining Statistics

Mining statistics are accessed from multiple threads simultaneously. To prevent data races:

```cpp
struct MiningStats {
    std::atomic<uint64_t> nHashesComputed{0};
    std::atomic<uint64_t> nBlocksFound{0};
    std::atomic<uint64_t> nBlocksSubmitted{0};
    std::atomic<uint64_t> nBlocksAccepted{0};
    // ...
};
```

**Why atomics?** Without atomic operations, concurrent increments from multiple mining threads cause lost updates and undefined behavior. The `fetch_add` operation guarantees that every hash is counted.

### Hash Rate Tracking

Hash rate calculation uses instance members instead of static variables:

```cpp
class Miner {
    // Instance members for thread-safe hash rate tracking
    std::chrono::steady_clock::time_point m_lastHashRateUpdate;
    std::atomic<uint64_t> m_lastHashCount{0};
    std::mutex m_hashRateMutex;
};
```

**Why instance members?** Static variables are shared across all instances and threads, causing data races when multiple Miner instances exist or when called from multiple mining threads.

## Cryptographic Security

### P2P Client Nonce Generation

The P2P mining client uses cryptographically secure random nonces:

```cpp
// SECURITY: Use CSPRNG, not mt19937
m_localNonce = crypto::GetRandomUInt64();
```

**Why CSPRNG?** The self-connection detection nonce must be unpredictable. Using `std::mt19937` (Mersenne Twister) would allow attackers to predict nonces and potentially forge self-connection detection responses.

## DoS Protection

### P2P Client Header Storage Limit

The P2P client limits stored headers to prevent memory exhaustion:

```cpp
static constexpr size_t MAX_STORED_HEADERS = 50000;

void HandleHeaders(...) {
    if (m_headers.size() + headers.size() > MAX_STORED_HEADERS) {
        // Evict oldest headers to make room
    }
}
```

**Limit rationale:**
- 50,000 headers at ~80 bytes each = ~4MB
- Reasonable for a lightweight mining client
- Prevents malicious peers from consuming unlimited memory

## Consensus Safety

### Fixed-Point Difficulty Calculations

The weighted timespan calculation uses integer arithmetic:

```cpp
int64_t CalculateWeightedTimespan(
    const std::vector<int64_t>& blockTimes,
    int64_t decayFactorScaled)  // 8500 = 0.85
{
    constexpr int64_t SCALE = 10000;
    int64_t weightScaled = SCALE;  // Represents 1.0

    // All arithmetic is integer-only
    weightedSum += (interval * weightScaled) / SCALE;
    weightScaled = (weightScaled * decayFactorScaled) / SCALE;
}
```

**Why fixed-point?** Floating-point arithmetic can produce different results on different platforms:
- x86 vs ARM FPU differences
- Different rounding modes
- Extended precision on some architectures

Using integer arithmetic ensures all nodes compute identical difficulty adjustments, preventing consensus splits.

### Decay Factor Encoding

| Scaled Value | Decimal Value | Description |
|--------------|---------------|-------------|
| 10000 | 1.00 | No decay |
| 9500 | 0.95 | Slow decay |
| 8500 | 0.85 | Default (V5) |
| 5000 | 0.50 | Fast decay |

## Input Validation

### Coinbase Message Sanitization

Coinbase messages are sanitized to printable ASCII:

```cpp
for (char& c : msg) {
    // Allow printable ASCII (0x20-0x7E)
    if (c < 0x20 || c > 0x7E) {
        c = ' ';  // Replace with space
    }
}
```

**Why sanitize?** Non-printable characters could:
- Confuse block explorers
- Break tools that parse coinbase data
- Potentially inject control characters

### ExtraNonce Error Handling

The `TryDeserialize` function distinguishes errors from intentional zeros:

```cpp
// OLD: Returns zeroed nonce - can't distinguish from error
static ExtraNonce Deserialize(const std::vector<uint8_t>& data);

// NEW: Returns nullopt on error
static std::optional<ExtraNonce> TryDeserialize(const std::vector<uint8_t>& data);
```

**Usage:**
```cpp
auto result = ExtraNonce::TryDeserialize(data);
if (!result) {
    // Handle error - data was too short
} else if (result->nonce1 == 0 && result->nonce2 == 0) {
    // This is a valid zero nonce, not an error
}
```

## Resource Limits

| Resource | Limit | Purpose |
|----------|-------|---------|
| `MAX_STORED_HEADERS` | 50,000 | Prevent memory exhaustion in P2P client |
| `RECV_BUFFER_SIZE` | 64 KB | Limit network receive buffer |
| Coinbase message | 79 bytes | Leave room for height + extra nonce |

## Security Testing

The mining security tests validate:

1. **Atomic statistics**: Concurrent increments don't lose updates
2. **TryDeserialize**: Distinguishes errors from valid zeros
3. **Message sanitization**: Non-printable chars are replaced
4. **Fixed-point determinism**: Same input always produces same output
5. **Edge cases**: Empty inputs, invalid decay factors, negative intervals

Run the security tests:
```bash
./bin/test_intcoin --run_test=mining_tests/mining_security_tests
./bin/test_intcoin --run_test=mining_tests/difficulty_security_tests
```

## See Also

- [Node Security](NODE_SECURITY.md) - Node module security
- [P2P Security](P2P_SECURITY.md) - Network layer security
- [Consensus](CONSENSUS.md) - Consensus rules
