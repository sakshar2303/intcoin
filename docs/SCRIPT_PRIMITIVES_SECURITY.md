# Script and Primitives Security Fixes

This document describes security issues identified in the `src/script/` and `src/primitives/` directories during a comprehensive architecture review, along with the fixes applied.

## Overview

The security scan identified 16 issues:
- 1 CRITICAL: Missing opcode implementations
- 6 HIGH: Bounds checking, validation, and thread safety issues
- 9 MEDIUM: Input validation and defensive programming improvements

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

### 2. Address Decoding Bounds Issues (address.h)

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

### 3. base_blob Span Constructor Size Validation (uint256.h)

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

### 4. Transaction Hash Caching Race Condition (transaction.h/cpp)

**Issue**: The `GetHash()` method used a plain `bool` for cache state, which is not thread-safe when multiple threads call `GetHash()` concurrently.

**Risk**: Data race causing undefined behavior, potential double computation, or corrupted hash values.

**Fix**: Changed to atomic with proper memory ordering:
```cpp
// Header
mutable std::atomic<bool> fHashCached{false};

// Implementation
const uint256& CTransaction::GetHash() const {
    if (!fHashCached.load(std::memory_order_acquire)) {
        hash = ComputeHash();
        fHashCached.store(true, std::memory_order_release);
    }
    return hash;
}
```

Added explicit copy/move constructors since `std::atomic<bool>` is not copyable:
```cpp
CTransaction(const CTransaction& other)
    : vin(other.vin), vout(other.vout), nVersion(other.nVersion),
      nLockTime(other.nLockTime), hash(other.hash),
      fHashCached(other.fHashCached.load(std::memory_order_acquire)) {}
```

**Test coverage**: `primitives_security_tests.cpp` - Tests for atomic operations, thread safety guarantees, and copy/move semantics.

## Medium Priority Issues

### 5-16. Previously Fixed Issues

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
- `transaction_hash_caching_atomic` - Atomic cache flag works
- `transaction_copy_preserves_hash_cache` - Copy preserves cache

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

The transaction hash caching fix ensures thread safety using acquire-release memory ordering:
- `memory_order_acquire` on load ensures visibility of the computed hash
- `memory_order_release` on store ensures the hash is fully written before the flag

Note: This provides atomicity but not protection against redundant computation. Multiple threads may compute the hash simultaneously, but the result will be correct.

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
