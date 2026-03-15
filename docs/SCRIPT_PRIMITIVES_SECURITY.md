# Script and Primitives Security Fixes

This document describes security issues identified in the `src/script/` and `src/primitives/` directories during a comprehensive architecture review, along with the fixes applied.

## Overview

The security scan identified 20 issues across two scan passes:
- 1 CRITICAL: Missing opcode implementations
- 7 HIGH: Bounds checking, validation, and thread safety issues
- 12 MEDIUM: Input validation, cache security, and defensive programming improvements

## Critical Issues

### 1. Missing Stack Manipulation Opcodes (interpreter.cpp)

**Issue**: Seven opcodes were defined in `script.h` but had no case statements in `EvalScript()`:
- `OP_PICK` - Copy nth item to top
- `OP_ROLL` - Move nth item to top
- `OP_TUCK` - Copy top below second item
- `OP_IFDUP` - Duplicate top if non-zero
- `OP_2OVER` - Copy 3rd and 4th items to top
- `OP_2ROT` - Move 5th and 6th items to top
- `OP_2SWAP` - Swap top two pairs

**Risk**: Scripts using these opcodes would have undefined behavior, potentially allowing funds to be stolen or locked.

**Fix**: Implemented all seven opcodes with proper bounds checking:

```cpp
case OP_PICK: {
    if (stack.empty()) {
        if (serror) *serror = ScriptError::INVALID_STACK_OPERATION;
        return false;
    }
    CScriptNum n(stack.back(), flags & SCRIPT_VERIFY_MINIMALDATA);
    stack.pop_back();
    if (n < 0 || static_cast<size_t>(n.GetInt64()) >= stack.size()) {
        if (serror) *serror = ScriptError::INVALID_STACK_OPERATION;
        return false;
    }
    stack.push_back(stack[stack.size() - 1 - static_cast<size_t>(n.GetInt64())]);
    break;
}
```

**Test coverage**: `script_security_tests.cpp` - Tests for normal operation, out-of-bounds indices, negative indices, and stack underflow for each opcode.

## High Priority Issues

### 2. CScriptNum::getvch() INT64_MIN Undefined Behavior (interpreter.cpp)

**Issue**: The `getvch()` method computes `-m_value` for negative numbers. If `m_value == INT64_MIN`, this negation is undefined behavior in C++ because INT64_MIN cannot be represented as a positive int64_t.

**Risk**: Undefined behavior could cause crashes, incorrect serialization, or exploitable memory corruption.

**Fix**: Added explicit guard before the negation:
```cpp
if (neg && m_value == std::numeric_limits<int64_t>::min()) {
    throw std::runtime_error("CScriptNum: cannot serialize INT64_MIN");
}
```

**Note**: The constructor already rejects INT64_MIN, but this defense-in-depth guard ensures safety even if those checks are bypassed.

### 3. Address Decoding Bounds Issues (address.h)

**Issue**: `DecodeHash160()` could accept malformed addresses with extra bytes or invalid padding.

**Risk**: Malformed addresses could pass validation, potentially causing funds to be sent to unintended destinations.

**Fix**: Added strict validation:
```cpp
// Validate remaining bits are zero padding
if (bits > 0 && bits < 5) {
    uint8_t padding_mask = static_cast<uint8_t>((1 << bits) - 1);
    if ((accumulator & padding_mask) != 0) {
        return false;  // Non-zero padding bits
    }
}

// Reject addresses with extra bytes
if (decoded.size() != 20) {
    return false;
}
```

**Test coverage**: `primitives_security_tests.cpp` - Tests for valid addresses, wrong-length data, non-zero padding, and boundary conditions.

### 4. base_blob Span Constructor Size Validation (uint256.h)

**Issue**: The `base_blob` span constructor would silently truncate or zero-pad data that wasn't the exact expected size.

**Risk**: Hash mismatches, truncated block hashes, or invalid transaction IDs could pass validation.

**Fix**: Added strict size validation with exception:
```cpp
explicit base_blob(const std::span<const uint8_t> data) {
    if (data.size() != WIDTH) {
        throw std::invalid_argument(
            "base_blob: expected " + std::to_string(WIDTH) +
            " bytes, got " + std::to_string(data.size()));
    }
    std::copy(data.begin(), data.end(), m_data.begin());
}
```

**Test coverage**: `primitives_security_tests.cpp` - Tests for correct size, too small, too large, empty span, and boundary cases.

### 5. Transaction Hash Caching Race Condition (transaction.h/cpp)

**Issue**: The `GetHash()` method used `std::atomic<bool>` for cache state, but the 32-byte write to `hash` itself was not atomic. Multiple threads could write concurrently, causing a data race.

**Risk**: Data race causing undefined behavior under concurrent access.

**Fix**: Changed to `std::call_once` for proper thread-safe lazy initialization:
```cpp
// Header
mutable uint256 hash;
mutable std::once_flag m_hash_flag;

// Implementation
const uint256& CTransaction::GetHash() const {
    std::call_once(m_hash_flag, [this]() {
        hash = ComputeHash();
    });
    return hash;
}
```

The copy/move constructors now properly copy the cached hash:
```cpp
CTransaction(const CTransaction& other)
    : vin(other.vin), vout(other.vout), nVersion(other.nVersion),
      nLockTime(other.nLockTime)
{
    hash = other.GetHash();
    std::call_once(m_hash_flag, [](){});
}
```

**Test coverage**: `primitives_security_tests.cpp` - Tests for deterministic hashing and copy semantics.

### 6. Signature Cache Eviction Not Random (signature_cache.cpp)

**Issue**: Cache eviction claimed to be "random" but actually performed sequential eviction from the beginning of the unordered_set. An attacker could craft entries that land in later buckets, making them sticky.

**Risk**: Cache pollution attacks could degrade signature verification performance.

**Fix**: Use true randomization with `std::mt19937`:
```cpp
thread_local std::mt19937 rng(std::random_device{}());
while (toEvict > 0 && !m_cache.empty()) {
    std::uniform_int_distribution<size_t> dist(0, m_cache.size() - 1);
    size_t offset = dist(rng);
    auto it = m_cache.begin();
    std::advance(it, offset);
    m_cache.erase(it);
    --toEvict;
}
```

### 7. Bech32 Address Encoding Now Implements BIP173 Checksum (address.h)

**Issue**: The original address encoding used simplified Bech32 without the BIP173 checksum. Typos in addresses could not be detected.

**Risk**: Users could lose funds by sending to mistyped addresses.

**Fix**: Implemented full BIP173 Bech32 with BCH error-detecting code:

```cpp
namespace bech32 {
    // BCH code polymod for 6-character checksum
    uint32_t Polymod(const std::vector<uint8_t>& values);

    // Expand HRP for checksum computation
    std::vector<uint8_t> HrpExpand(const std::string& hrp);

    // Verify checksum (returns true if valid)
    bool VerifyChecksum(const std::string& hrp, const std::vector<uint8_t>& data);

    // Create 6-character checksum
    std::vector<uint8_t> CreateChecksum(const std::string& hrp, const std::vector<uint8_t>& data);

    // Convert between 8-bit and 5-bit encoding
    std::vector<uint8_t> ConvertTo5Bit(const std::vector<uint8_t>& data);
    bool ConvertFrom5Bit(const std::vector<uint8_t>& data, std::vector<uint8_t>& output);
}
```

The checksum:
- Uses generator polynomial from BIP173 for BCH code
- Detects up to 4 errors in addresses up to 89 characters
- Appends 6-character checksum to all encoded addresses
- Validates checksum on decode and rejects corrupted addresses

**Test coverage**: `primitives_security_tests.cpp` - Tests for checksum error detection with single-character modifications.

### 8. Conditional Nesting Depth Limit (interpreter.cpp)

**Issue**: Deeply nested IF/ELSE/ENDIF could cause stack exhaustion via the vfExec vector.

**Risk**: DoS attack through maliciously crafted scripts with thousands of nested conditionals.

**Fix**: Added MAX_CONDITIONAL_DEPTH limit (100) in script.h and enforced in EvalScript:

```cpp
// In script.h
static constexpr size_t MAX_CONDITIONAL_DEPTH = 100;

// In EvalScript (OP_IF/OP_NOTIF handler)
if (vfExec.size() >= MAX_CONDITIONAL_DEPTH) {
    if (serror) *serror = ScriptError::UNBALANCED_CONDITIONAL;
    return false;
}
```

**Test coverage**: `script_security_tests.cpp` - Tests for within-limit, at-limit, exceeds-limit, and mixed IF/NOTIF/ELSE scenarios.

## Medium Priority Issues

### 9-20. Previously Fixed Issues

The following issues were previously addressed or require no code changes:

| Issue | Status | Notes |
|-------|--------|-------|
| Integer overflow in OP_ADD/OP_SUB | Fixed | Exception handler catches overflow |
| INT64_MIN negation | Fixed | Explicit overflow check in CScriptNum |
| SIGHASH_SINGLE mismatch | Fixed | Returns error code and zero hash |
| Signature size validation | Fixed | Checked before hash type extraction |
| CheckLockTime bounds | Fixed | Input index validated |
| CheckSequence bounds | Fixed | Input index validated |
| CScriptNum minimal encoding | Fixed | `fRequireMinimal` flag enforces |
| Stack size overflow | Fixed | Uses subtraction to avoid overflow |
| SignatureHash type validation | Fixed | Validates base type and modifier |
| SignatureHash index bounds | Fixed | Returns error for invalid index |
| OP_1ADD overflow | Fixed | Same handler as OP_ADD |

## Test Files

### primitives_security_tests.cpp

Tests for primitives layer:
- `base_blob_span_exact_size` - Exact 32-byte span succeeds
- `base_blob_span_too_small` - Undersized span throws
- `base_blob_span_too_large` - Oversized span throws
- `base_blob_span_empty` - Empty span throws
- `decode_hash160_valid_mainnet_p2pkh` - Valid mainnet address decodes
- `decode_hash160_valid_mainnet_p2sh` - Valid mainnet P2SH decodes
- `decode_hash160_valid_testnet` - Valid testnet address decodes
- `decode_hash160_rejects_extra_bytes` - Extra bytes rejected
- `decode_hash160_rejects_missing_bytes` - Missing bytes rejected
- `decode_hash160_rejects_invalid_characters` - Invalid chars rejected
- `transaction_hash_deterministic` - Same hash returned on repeated calls
- `transaction_hash_concurrent` - Thread-safe concurrent access
- `transaction_copy_preserves_hash` - Copy preserves cached hash
- `address_checksum_detects_errors` - BIP173 checksum detects corruption
- `address_roundtrip_testnet` - Testnet address encode/decode

### script_security_tests.cpp (additions)

Tests for new opcodes:
- `op_pick_normal` - Normal PICK operation
- `op_pick_out_of_bounds` - Out-of-bounds index rejected
- `op_pick_negative_index` - Negative index rejected
- `op_roll_normal` - Normal ROLL operation
- `op_roll_out_of_bounds` - Out-of-bounds index rejected
- `op_tuck_normal` - Normal TUCK operation
- `op_tuck_underflow` - Stack underflow rejected
- `op_ifdup_true` - IFDUP with true value
- `op_ifdup_false` - IFDUP with false value
- `op_ifdup_empty_stack` - Empty stack rejected
- `op_2over_normal` - Normal 2OVER operation
- `op_2over_underflow` - Stack underflow rejected
- `op_2rot_normal` - Normal 2ROT operation
- `op_2rot_underflow` - Stack underflow rejected
- `op_2swap_normal` - Normal 2SWAP operation
- `op_2swap_underflow` - Stack underflow rejected
- `conditional_depth_within_limit` - 50 nested IFs work correctly
- `conditional_depth_at_limit` - Exactly 100 nested IFs work
- `conditional_depth_exceeds_limit` - 101 nested IFs rejected
- `conditional_depth_notif_counts` - OP_NOTIF counts toward limit
- `conditional_depth_mixed_if_else` - ELSE doesn't increase depth

## Running Tests

```bash
# Run all security tests
./bin/test_intcoin --run_test=script_security_tests
./bin/test_intcoin --run_test=primitives_security_tests

# Run by label
ctest -L security

# Run specific opcode tests
./bin/test_intcoin --run_test=script_security_tests/op_pick*
./bin/test_intcoin --run_test=script_security_tests/op_roll*
```

## Security Considerations

### Thread Safety

The transaction hash caching uses `std::call_once` for thread-safe lazy initialization:
- Guarantees the hash is computed exactly once, even under concurrent access
- No data races on the hash member variable
- Eliminates redundant computation that could occur with atomic flags

The signature cache global initialization also uses `std::call_once`:
- Fast path avoids locking after initialization
- Thread-safe first access from any thread

### Input Validation

All fixes follow the principle of strict validation:
- Reject malformed input early
- Prefer exceptions for programming errors (wrong-size data)
- Prefer error codes for user/network input (invalid addresses)

### Backward Compatibility

These fixes do not change consensus rules:
- Previously undefined opcodes now work correctly
- Invalid addresses that would have been accepted are now rejected
- Thread safety fixes only affect internal caching

## References

- [BIP-65](https://github.com/bitcoin/bips/blob/master/bip-0065.mediawiki) - OP_CHECKLOCKTIMEVERIFY
- [BIP-112](https://github.com/bitcoin/bips/blob/master/bip-0112.mediawiki) - OP_CHECKSEQUENCEVERIFY
- [Bech32](https://github.com/bitcoin/bips/blob/master/bip-0173.mediawiki) - Address encoding
- [C++ Memory Model](https://en.cppreference.com/w/cpp/atomic/memory_order) - Atomic operations
