# INTcoin Security Architecture

This document describes the security hardening measures implemented in INTcoin's consensus layer.

## Overview

INTcoin implements multiple layers of defense against:

1. **Cryptographic attacks** - Signature edge cases, malformed keys
2. **Memory corruption** - Buffer overflows, integer overflows
3. **Resource exhaustion** - DoS attacks, spam transactions
4. **Protocol abuse** - Invalid blocks, malicious peers

## Signature Safety (Dilithium5/ML-DSA-87)

### Background

Dilithium5 (ML-DSA-87) is a post-quantum signature scheme new to production cryptocurrency use. Unlike well-studied ECDSA, edge cases may exist that haven't been discovered through years of real-world deployment.

### Validation Layers

```
┌─────────────────────────────────────────────────────────────┐
│                    Application Layer                         │
│              (script verification, tx signing)               │
└─────────────────────────────────────────────────────────────┘
                              ↓
┌─────────────────────────────────────────────────────────────┐
│                   Safety Validation Layer                    │
│     SafeValidateSignature(), SafeValidatePublicKey()        │
│     - Size checks                                            │
│     - Zero-value detection                                   │
│     - Entropy analysis                                       │
│     - Suspicious pattern detection                           │
└─────────────────────────────────────────────────────────────┘
                              ↓
┌─────────────────────────────────────────────────────────────┐
│                   liboqs Verification                        │
│               OQS_SIG_dilithium_5_verify()                  │
└─────────────────────────────────────────────────────────────┘
```

### Safety Checks

| Check | Purpose | Detection |
|-------|---------|-----------|
| Size validation | Reject malformed data | Signature must be exactly 4627 bytes |
| Zero signature | Detect uninitialized memory | All-zeros check (constant-time) |
| Zero public key | Detect invalid keys | All-zeros check (constant-time) |
| Entropy analysis | Detect test/dummy data | Sample byte uniqueness |
| Pattern detection | Detect debug heap fills | 0xCC, 0xCD, 0xDD, 0xFE patterns |
| Structure validation | Detect corruption | Compare signature regions |

### Usage

```cpp
#include <crypto/signature_safety.h>

// Before passing to liboqs
auto result = crypto::SafeValidateSignature(sig_bytes);
if (result != crypto::SignatureSafetyResult::SAFE) {
    LogWarning("Signature rejected: %s", crypto::SafetyResultToString(result));
    return false;
}

// Similarly for public keys
result = crypto::SafeValidatePublicKey(pubkey_bytes);
```

### Constant-Time Operations

All safety checks use constant-time algorithms to prevent timing attacks:

```cpp
// Constant-time comparison (no early exit)
bool ConstantTimeCompare(ByteSpan a, ByteSpan b);

// Constant-time zero check
bool IsAllZeros(ByteSpan data);

// Secure memory clearing (not optimized away)
void SecureZeroMemory(MutableByteSpan data);
```

### Rate Limiting

Signature verification is rate-limited to prevent CPU exhaustion:

```cpp
auto& limiter = crypto::GetSignatureRateLimiter();
if (!limiter.TryAcquire()) {
    // Rate limited - reject or queue
    return false;
}

// Proceed with verification
```

Default limits: 1000 verifications/second with burst of 100.

## Memory Safety

### Integer Overflow Protection

```cpp
#include <util/memory_safety.h>

int64_t a = GetUserInput();
int64_t b = GetOtherInput();
int64_t result;

// Safe addition with overflow detection
if (!memory_safety::SafeAdd(a, b, result)) {
    return error("integer overflow");
}

// Safe multiplication
if (!memory_safety::SafeMultiply(a, b, result)) {
    return error("integer overflow");
}

// Safe type casting
uint32_t narrow;
if (!memory_safety::SafeCast(result, narrow)) {
    return error("value truncation");
}
```

### Buffer Operations

```cpp
// Safe memcpy with bounds checking
if (!memory_safety::SafeMemcpy(dest, dest_size, src, copy_size)) {
    return error("buffer overflow");
}

// Safe memmove (handles overlap)
if (!memory_safety::SafeMemmove(dest, dest_size, src, move_size)) {
    return error("buffer overflow");
}

// Safe memset
if (!memory_safety::SafeMemset(dest, dest_size, value, set_size)) {
    return error("buffer overflow");
}
```

### Deserialization Limits

Hard limits prevent memory exhaustion during deserialization:

```cpp
namespace memory_safety::DeserializationLimits {
    constexpr size_t MAX_VECTOR_SIZE = 4'000'000;      // 4MB
    constexpr size_t MAX_SCRIPT_SIZE = 10'000;         // 10KB
    constexpr size_t MAX_BLOCK_SIZE = 4'000'000;       // 4MB
    constexpr size_t MAX_TX_SIZE = 400'000;            // 400KB
    constexpr size_t MAX_MESSAGE_SIZE = 32'000'000;    // 32MB
    constexpr size_t MAX_HEADERS_RESULTS = 2'000;
    constexpr size_t MAX_INV_SIZE = 50'000;
}
```

### Secure Memory Allocation

For sensitive data (private keys, seeds):

```cpp
// SecureVector zeros memory on destruction
memory_safety::SecureVector<uint8_t> privateKey(4896);

// Data is automatically zeroed when vector is destroyed
// or when clear() is called
```

## DoS Protection

### Resource Limits

```cpp
namespace consensus::ResourceLimits {
    constexpr size_t MAX_BLOCK_SIZE = 4'000'000;
    constexpr size_t MAX_BLOCK_SIGOPS = 80'000;
    constexpr size_t MAX_TX_SIGOPS = 4'000;
    constexpr size_t MAX_SCRIPT_SIZE = 10'000;
    constexpr size_t MAX_STACK_SIZE = 1'000;
    constexpr size_t MAX_OPS_PER_SCRIPT = 201;
    constexpr size_t MAX_PUBKEYS_PER_MULTISIG = 20;
    constexpr uint64_t MAX_MONEY = 2'210'000'000'000'000'000ULL;
    constexpr size_t MAX_ORPHAN_TRANSACTIONS = 100;
    constexpr size_t MAX_HEADERS_BATCH = 2'000;
}
```

### Peer Misbehavior Tracking

```cpp
auto& dos = consensus::GetDoSProtection();

// Record misbehavior
dos.RecordMisbehavior(peerId, consensus::DoSCategory::INVALID_BLOCK, 20);

// Check if peer should be disconnected
if (dos.ShouldDisconnect(peerId)) {
    DisconnectPeer(peerId);
}

// Check if peer should be banned
if (dos.ShouldBan(peerId)) {
    BanPeer(peerId, BanDuration::Hours24);
}
```

### DoS Categories and Penalties

| Category | Default Penalty | Description |
|----------|-----------------|-------------|
| INVALID_BLOCK | 100 (ban) | Invalid block submitted |
| INVALID_TX | 10 | Invalid transaction |
| INVALID_HEADER | 20 | Invalid block header |
| SPAM_TX | 5 | Rapid transaction submission |
| SPAM_ADDR | 2 | Excessive ADDR messages |
| SPAM_INV | 3 | Excessive INV messages |
| RESOURCE_EXHAUSTION | 50 | Memory/CPU exhaustion attempt |
| PROTOCOL_VIOLATION | 25 | P2P protocol violation |

### Rate Limiting

```cpp
consensus::RateLimiter txLimiter(100, 10);  // 100/sec, burst 10

if (!txLimiter.TryAcquire()) {
    // Rate limited
    return;
}
```

### Validation Cost Tracking

Track CPU cost of validation to prevent asymmetric attacks:

```cpp
consensus::ValidationCostTracker tracker;

// Add validation costs
tracker.AddSigopCost(numSigops);
tracker.AddHashCost(numBytes);
tracker.AddScriptCost(scriptSize, numOps);

// Check limits
if (tracker.ExceedsLimit()) {
    return error("validation cost exceeded");
}

// Get total cost
uint64_t cost = tracker.GetTotalCost();
```

### RAII Validation Guard

```cpp
{
    consensus::ValidationGuard guard(peerId);

    // If validation fails or throws, misbehavior is recorded
    if (!ValidateBlock(block)) {
        guard.RecordFailure(consensus::DoSCategory::INVALID_BLOCK, 100);
        return false;
    }

    // Success - no penalty recorded
}
```

## Fuzz Testing

### Infrastructure

INTcoin includes libFuzzer-compatible fuzz targets for automated edge case discovery.

### Available Targets

| Target | Description |
|--------|-------------|
| `signature_verify` | Fuzz signature verification with random data |
| `signature_safety` | Fuzz safety validation routines |
| `keygen_from_seed` | Fuzz key generation with various seeds |
| `constant_time_compare` | Verify constant-time properties |
| `deserialize_tx` | Fuzz transaction deserialization |
| `deserialize_block_header` | Fuzz block header parsing |
| `deserialize_script` | Fuzz script parsing |
| `deserialize_compactsize` | Fuzz CompactSize decoding |
| `deserialize_outpoint` | Fuzz OutPoint parsing |
| `memory_safety` | Fuzz memory safety utilities |

### Building Fuzz Targets

```bash
mkdir build-fuzz && cd build-fuzz
cmake -DENABLE_FUZZING=ON -DCMAKE_CXX_COMPILER=clang++ ..
cmake --build . --target fuzz_signature
cmake --build . --target fuzz_deserialize
```

### Running Fuzz Tests

```bash
# Run with corpus directory
./bin/fuzz_signature corpus/signature/

# Run with specific options
./bin/fuzz_signature -max_len=10000 -jobs=4 corpus/signature/

# Run for fixed duration
./bin/fuzz_signature -max_total_time=3600 corpus/signature/
```

### Creating Fuzz Targets

```cpp
#include <test/fuzz/fuzz.h>

FUZZ_TARGET(my_target) {
    // fdp is a FuzzedDataProvider
    auto data = fdp.ConsumeBytes(100);
    auto value = fdp.ConsumeIntegral<uint32_t>();

    // Test the code with fuzzed inputs
    MyFunction(data, value);
}
```

### Coverage-Guided Fuzzing

For maximum effectiveness, build with coverage instrumentation:

```bash
cmake -DENABLE_FUZZING=ON \
      -DCMAKE_CXX_FLAGS="-fsanitize=fuzzer,address -fprofile-instr-generate -fcoverage-mapping" \
      ..
```

## Security Testing

### Running Security Tests

```bash
./bin/test_intcoin --run_test=security_tests
```

### Test Categories

- **signature_safety_tests** - Zero signatures, patterns, entropy
- **memory_safety_tests** - Overflow detection, bounds checking
- **dos_protection_tests** - Rate limiting, peer scoring

## Threat Model

### Assumed Attacker Capabilities

1. Can send arbitrary network messages
2. Can submit arbitrary transactions
3. Can mine blocks (with sufficient hashpower)
4. Has knowledge of implementation details
5. Can attempt timing attacks

### Defense Priorities

1. **Consensus integrity** - Never accept invalid blocks/transactions
2. **Node availability** - Resist DoS, continue operating
3. **Resource protection** - Bound memory, CPU, disk usage
4. **Privacy** - Don't leak sensitive information

### Out of Scope

- Physical access attacks
- Compromised dependencies (liboqs, Boost, etc.)
- 51% attacks (protocol limitation)

## Incident Response

### Monitoring

```cpp
// Get signature verification stats
auto stats = crypto::GetVerificationStats();
LogInfo("Signatures: total=%d, failed=%d, rate_limited=%d",
        stats.total, stats.failed, stats.rate_limited);

// Get DoS protection stats
auto dosStats = consensus::GetDoSProtection().GetStats();
LogInfo("DoS: banned=%d, disconnected=%d",
        dosStats.banned_peers, dosStats.disconnected_peers);
```

### Critical Alerts

- Signature verification failure rate > 10%
- Memory usage growth without block height increase
- Peer ban rate spike
- Validation cost exceeding limits

## Security Contacts

Report vulnerabilities to: security@international-coin.org

PGP key available at: https://international-coin.org/security.asc

## HTTP Security (Block Explorer)

### Input Sanitization

The block explorer HTTP server implements comprehensive input sanitization:

```cpp
// URL decoding with validation
std::string decoded = UrlDecode(rawPath);

// Path sanitization prevents directory traversal
std::string safePath = SanitizePath(decoded);  // ".." and "//" removed

// HTML escaping prevents XSS
std::string safeOutput = HtmlEscape(userInput);  // <, >, &, ", ' escaped
```

### Security Headers

All HTTP responses include security headers:

```
X-Content-Type-Options: nosniff
X-Frame-Options: DENY
Content-Security-Policy: default-src 'self'
```

### Request Validation

```cpp
// Requests are validated before processing:
// - Method must be GET (other methods rejected)
// - Path is normalized and sanitized
// - Maximum request size enforced
// - Invalid characters rejected
```

### Address Validation

Address inputs are validated using proper bech32 decoding:

```cpp
bool Explorer::IsValidAddress(const std::string& address) const {
    uint160 hash;
    bool isPubkeyHash;
    // Uses proper bech32 decoder - rejects malformed, wrong prefix,
    // wrong checksum, XSS attempts, etc.
    if (!DecodeHash160(address, hash, isPubkeyHash)) {
        return false;
    }
    return !hash.IsNull();
}
```

This prevents:
- XSS injection via address parameters
- SQL injection attempts
- Path traversal in address lookups
- Invalid bech32 prefix/checksum

## Phase 1 Security Fixes (v1.6.0)

### HexDecode Input Validation

**Location:** `src/rpc/wallet.cpp`

**Issue:** The `HexDecode` function silently ignored invalid hex characters, treating them as zero. This could lead to incorrect data being decoded without any error indication.

**Fix:** The function now returns `std::optional<std::vector<uint8_t>>` and returns `std::nullopt` for:
- Odd-length hex strings
- Invalid hex characters (not 0-9, a-f, A-F)

**Usage:**
```cpp
auto result = HexDecode(hexString);
if (!result) {
    throw JSONRPCError(RPCErrorCode::INVALID_ADDRESS_OR_KEY, "Invalid hex encoding");
}
const std::vector<uint8_t>& data = *result;
```

### Thread-Safe Wallet Context

**Location:** `src/rpc/wallet.cpp`

**Issue:** Global `g_wallet_ctx` pointer was accessed without synchronization, creating a potential TOCTOU (Time-Of-Check-Time-Of-Use) race condition in multi-threaded RPC handling.

**Fix:** Added mutex protection (`g_wallet_ctx_mutex`) to all accesses:
- `SetWalletContext()` acquires lock before writing
- `GetWalletContext()` acquires lock before reading
- `EnsureWalletContext()` acquires lock for validity check

**Thread Safety:** All wallet context operations are now thread-safe.

### BIP39 PBKDF2 Key Derivation

**Location:** `src/wallet/bip39.cpp`

**Issue:** `MnemonicToSeed()` used only 2 SHA3-256 hash operations instead of proper PBKDF2 with 2048 iterations. This made seed derivation vulnerable to brute-force attacks.

**Fix:** Implemented `PBKDF2_HMAC_SHA3_256` with:
- 2048 iterations (per BIP39 specification)
- HMAC-SHA3-256 as the PRF (INTcoin variant for post-quantum alignment)
- Standard BIP39 salt format: "mnemonic" + passphrase
- 64-byte output (512 bits)

**Security Improvement:**
- Old: 2 hash operations (~microseconds to brute-force)
- New: 2048 HMAC iterations (~2048x more expensive)

**Compatibility Note:** Seeds generated with the old implementation are **not compatible** with the new implementation. Users upgrading should:
1. Export their private keys before upgrading
2. Re-import keys after upgrade, or
3. Generate new wallets from their mnemonics

### Test Coverage

New tests added in `src/test/security_tests.cpp`:

**Wallet Context Tests:**
- `context_null_by_default` - Verifies safe default state
- `context_set_get_roundtrip` - Basic functionality
- `context_concurrent_reads` - Thread safety under concurrent reads
- `context_concurrent_set_get` - Thread safety under concurrent reads/writes

**BIP39 PBKDF2 Tests:**
- `pbkdf2_deterministic` - Same input produces same output
- `pbkdf2_passphrase_sensitivity` - Different passphrases produce different seeds
- `pbkdf2_not_trivial_hash` - Output differs from simple hash
- `pbkdf2_produces_64_bytes` - Correct output size
- `pbkdf2_entropy_in_output` - Good entropy distribution
- `pbkdf2_24_word_mnemonic` - Works with 256-bit entropy
- `pbkdf2_unicode_passphrase` - UTF-8 passphrase support

Additional tests in `src/test/wallet_tests.cpp`:
- `bip39_pbkdf2_tests` suite with comprehensive PBKDF2 validation

## Changelog

| Version | Changes |
|---------|---------|
| 1.0.0 | Initial security architecture |
| 1.1.0 | Added signature safety validation |
| 1.2.0 | Added memory safety utilities |
| 1.3.0 | Added DoS protection framework |
| 1.4.0 | Added fuzz testing infrastructure |
| 1.5.0 | Added HTTP sanitization, proper address validation |
| 1.6.0 | HexDecode validation, thread-safe wallet context, BIP39 PBKDF2, performance optimizations |
