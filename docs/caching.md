# Signature Caching

**Version**: 1.5.18
**Last Updated**: March 16, 2026

This document describes the signature caching system used in INTcoin to optimize Dilithium5 signature verification performance.

---

## Table of Contents

- [Overview](#overview)
- [Why Caching Matters](#why-caching-matters)
- [Cache Architecture](#cache-architecture)
- [Algorithm](#algorithm)
- [Performance Characteristics](#performance-characteristics)
- [Configuration Options](#configuration-options)
- [Usage Examples](#usage-examples)
- [Security Considerations](#security-considerations)
- [Cache Statistics](#cache-statistics)

---

## Overview

INTcoin implements a signature verification cache to avoid redundant cryptographic operations. Since Dilithium5 signatures are computationally expensive to verify (4627 bytes each), caching successful verifications provides significant performance benefits during:

- Block reorgs (same transactions re-validated)
- Mempool re-acceptance after blocks
- RPC calls that re-verify signatures
- Initial Block Download with transaction re-validation

---

## Why Caching Matters

### Dilithium5 Signature Costs

| Operation | Typical Time |
|-----------|--------------|
| Signature Size | 4627 bytes |
| Public Key Size | 2592 bytes |
| Verification Time | ~1-3ms |

Without caching, a node processing a block with 1000 transactions would spend 1-3 seconds just on signature verification. With caching, previously verified signatures return instantly.

### Use Cases

1. **Block Reorgs**: When the chain tip changes, transactions may need re-validation. Cached verifications avoid redundant work.

2. **Mempool Acceptance**: Transactions entering the mempool are verified. If the same transaction is later included in a block, the cached result is used.

3. **RPC Operations**: Commands like `verifymessage` or `getrawtransaction` may trigger signature checks that benefit from caching.

---

## Cache Architecture

### Hash-Based Entries

The cache stores successful verification results keyed by a hash of all verification inputs:

```
CacheKey = SHA3-256(sighash || pubkey || signature)
```

This ensures:
- Unique identification of each verification
- No false positives (all inputs are included)
- Cannot be used to forge signatures for different data

### Data Structures

```cpp
// Cache entry key
struct SignatureCacheEntry {
    uint256 hash;  // SHA3-256 of (sighash || pubkey || sig)
};

// Cache container
class SignatureCache {
    std::unordered_set<SignatureCacheEntry, SignatureCacheHasher> m_cache;
    size_t m_maxSize;      // Maximum entries
    std::shared_mutex m_mutex;  // Thread safety
};
```

### Thread Safety

The cache uses a shared mutex (`std::shared_mutex`) for concurrent access:
- **Read operations** (Contains): Shared lock allows multiple readers
- **Write operations** (Insert): Exclusive lock ensures consistency

---

## Algorithm

### Random Eviction Strategy

When the cache reaches capacity, it uses random eviction:

1. Randomly select 12.5% (1/8) of entries for removal
2. Use `std::mt19937` with `std::random_device` seed
3. Evict selected entries before inserting new ones

This approach:
- Prevents targeted cache pollution attacks
- Amortizes eviction cost over multiple insertions
- Maintains O(1) expected insert time

### Cache Entry Computation

```cpp
SignatureCacheEntry ComputeEntry(
    const uint256& sighash,
    const std::vector<uint8_t>& pubkey,
    const std::vector<uint8_t>& signature)
{
    crypto::SHA3_256 hasher;
    hasher.Init();
    hasher.Update(sighash);       // 32 bytes
    hasher.Update(pubkey);         // 2592 bytes
    hasher.Update(signature);      // 4627 bytes

    SignatureCacheEntry entry;
    hasher.Finalize(entry.hash);
    return entry;
}
```

### Verification Flow

```
┌─────────────────────────────────────────────────────────────┐
│                     CheckSignature()                         │
├─────────────────────────────────────────────────────────────┤
│  1. Compute cache key from (sighash, pubkey, signature)     │
│  2. Check cache for existing entry                          │
│     ├─ HIT: Return true immediately (valid)                 │
│     └─ MISS: Continue to step 3                            │
│  3. Perform actual Dilithium5 verification                  │
│     ├─ VALID: Add to cache, return true                    │
│     └─ INVALID: Do NOT cache, return false                 │
└─────────────────────────────────────────────────────────────┘
```

---

## Performance Characteristics

### Time Complexity

| Operation | Complexity |
|-----------|------------|
| Contains (cache hit) | O(1) average |
| Insert | O(1) average |
| Eviction | O(n/8) amortized |

### Space Complexity

Each cache entry uses approximately 32 bytes (uint256 hash). With default settings:

| Setting | Entries | Memory |
|---------|---------|--------|
| Default | 32,000 | ~1 MB |
| Large | 100,000 | ~3.2 MB |
| Maximum | 1,000,000 | ~32 MB |

### Hit Rates

Typical cache hit rates vary by operation:

| Scenario | Expected Hit Rate |
|----------|-------------------|
| Block validation (new) | 60-80% |
| Block reorg | 90-99% |
| Mempool re-acceptance | 95-99% |
| RPC operations | 10-50% |

---

## Configuration Options

### Initialization

```cpp
#include <script/signature_cache.h>

// Initialize with default size (32,000 entries)
script::InitSignatureCache();

// Initialize with custom size
script::InitSignatureCache(100000);  // 100K entries

// Shutdown and clear
script::ShutdownSignatureCache();
```

### Runtime Configuration

The cache size is set at initialization and cannot be changed at runtime. To resize:

1. Shutdown the existing cache
2. Re-initialize with new size

```cpp
script::ShutdownSignatureCache();
script::InitSignatureCache(newSize);
```

### Configuration via Command Line

```bash
# Set signature cache size (default: 32000)
./intcoind -sigcachesize=100000
```

---

## Usage Examples

### Direct Cache Usage

```cpp
#include <script/signature_cache.h>

// Get global cache instance
script::SignatureCache& cache = script::GetSignatureCache();

// Compute cache entry
auto entry = script::SignatureCache::ComputeEntry(sighash, pubkey, signature);

// Check cache
if (cache.Contains(entry)) {
    // Already verified as valid
    return true;
}

// Perform verification
bool valid = crypto::VerifyDilithium5(pubkey, signature, sighash);

// Cache successful verification
if (valid) {
    cache.Insert(entry);
}

return valid;
```

### Using CachingSignatureChecker

The preferred way to use signature caching is through the `CachingSignatureChecker` class:

```cpp
#include <script/signature_cache.h>

// Create caching checker for a transaction input
script::CachingSignatureChecker checker(&tx, inputIndex, amount);

// CheckSignature automatically uses the cache
bool valid = checker.CheckSignature(signature, pubkey, sighash);
```

### Script Verification with Caching

```cpp
#include <script/interpreter.h>
#include <script/signature_cache.h>

// Verify script with caching
CTransaction tx;
unsigned int inputIndex = 0;
CAmount amount = 1000000;

script::CachingSignatureChecker checker(&tx, inputIndex, amount);
ScriptError error;

bool valid = VerifyScript(
    scriptSig,
    scriptPubKey,
    SCRIPT_VERIFY_P2SH,
    checker,
    &error
);
```

---

## Security Considerations

### What Is Cached

- **Only successful verifications**: Failed verifications are never cached
- **Full verification inputs**: Hash includes sighash, pubkey, and signature
- **No partial matches**: Changing any input produces a different cache key

### Why Failures Are Not Cached

1. **Temporary issues**: Network or memory errors might cause temporary failures
2. **DoS prevention**: Attackers could pollute cache with invalid entries
3. **Expected rarity**: Invalid signatures should be rare in normal operation

### Attack Resistance

| Attack | Protection |
|--------|------------|
| Cache pollution | Random eviction prevents targeted attacks |
| Replay attacks | Cache key includes all verification inputs |
| Timing attacks | Cache hit/miss timing is constant |
| Memory exhaustion | Fixed maximum size with eviction |

---

## Cache Statistics

### Retrieving Statistics

```cpp
script::SignatureCache& cache = script::GetSignatureCache();
auto stats = cache.GetStats();

std::cout << "Cache hits: " << stats.hits << std::endl;
std::cout << "Cache misses: " << stats.misses << std::endl;
std::cout << "Current size: " << stats.size << std::endl;
std::cout << "Maximum size: " << stats.maxSize << std::endl;
std::cout << "Hit rate: " << (100.0 * stats.hits / (stats.hits + stats.misses)) << "%" << std::endl;
```

### RPC Access

```bash
# Get signature cache statistics via RPC
intcoin-cli getmemoryinfo
```

### Interpreting Statistics

| Metric | Healthy Range | Action if Outside |
|--------|---------------|-------------------|
| Hit rate | 50-90% | Increase cache size if low |
| Size/MaxSize | 50-90% | Increase size if consistently full |
| Evictions | Low | Increase size if frequent |

---

## Implementation Files

- `/src/script/signature_cache.h` - Cache interface and CachingSignatureChecker
- `/src/script/signature_cache.cpp` - Cache implementation
- `/src/script/interpreter.h` - TransactionSignatureChecker base class

---

## See Also

- [CRYPTOGRAPHY.md](CRYPTOGRAPHY.md) - Dilithium5 signature details
- [CONSENSUS.md](CONSENSUS.md) - Transaction validation rules
- [IBD_OPTIMIZATION.md](IBD_OPTIMIZATION.md) - Initial Block Download optimizations
