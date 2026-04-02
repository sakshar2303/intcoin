# Fuzz Testing Guide

This document describes INTcoin's fuzz testing infrastructure for automated edge case discovery.

## Overview

Fuzz testing (fuzzing) automatically generates random inputs to find crashes, hangs, and assertion failures. INTcoin uses libFuzzer-compatible targets for continuous security testing.

## Architecture

```
┌─────────────────────────────────────────────────────────────┐
│                      libFuzzer Engine                        │
│         (generates inputs, tracks coverage)                  │
└─────────────────────────────────────────────────────────────┘
                              ↓
┌─────────────────────────────────────────────────────────────┐
│                   FuzzedDataProvider                         │
│        (structured data extraction from raw bytes)          │
└─────────────────────────────────────────────────────────────┘
                              ↓
┌─────────────────────────────────────────────────────────────┐
│                      Fuzz Targets                            │
│      (FUZZ_TARGET macros defining what to test)             │
└─────────────────────────────────────────────────────────────┘
```

## Building Fuzz Targets

### Requirements

- Clang compiler (required for libFuzzer)
- CMake 3.16+
- liboqs, Boost, LevelDB

### Build Commands

```bash
# Create fuzz build directory
mkdir build-fuzz && cd build-fuzz

# Configure with fuzzing enabled
cmake -DENABLE_FUZZING=ON \
      -DCMAKE_CXX_COMPILER=clang++ \
      -DCMAKE_C_COMPILER=clang \
      ..

# Build all fuzz targets
cmake --build .

# Build specific target
cmake --build . --target fuzz_signature
cmake --build . --target fuzz_deserialize
```

### Build with Sanitizers (Recommended)

```bash
cmake -DENABLE_FUZZING=ON \
      -DCMAKE_CXX_COMPILER=clang++ \
      -DCMAKE_CXX_FLAGS="-fsanitize=fuzzer,address,undefined" \
      ..
```

Sanitizers detect:
- **AddressSanitizer (ASan)**: Buffer overflows, use-after-free
- **UndefinedBehaviorSanitizer (UBSan)**: Integer overflow, null pointer dereference
- **MemorySanitizer (MSan)**: Uninitialized memory reads

## Available Fuzz Targets

### Signature Targets (`fuzz_signature`)

| Target | Description |
|--------|-------------|
| `signature_verify` | Test signature verification with random signatures/messages |
| `signature_safety` | Test safety validation (zero detection, pattern detection) |
| `keygen_from_seed` | Test key generation from various seed inputs |
| `constant_time_compare` | Verify constant-time comparison properties |

### Deserialization Targets (`fuzz_deserialize`)

| Target | Description |
|--------|-------------|
| `deserialize_tx` | Test transaction deserialization |
| `deserialize_block_header` | Test block header parsing |
| `deserialize_script` | Test script parsing and type detection |
| `deserialize_compactsize` | Test CompactSize integer decoding |
| `deserialize_outpoint` | Test OutPoint parsing |
| `memory_safety` | Test memory safety utilities |

## Running Fuzz Tests

### Basic Usage

```bash
# Run with default settings
./bin/fuzz_signature

# Run specific target (if multiple in one binary)
./bin/fuzz_signature -runs=100000

# Run with corpus directory
./bin/fuzz_signature corpus/signature/
```

### Common Options

```bash
# Limit input size
./bin/fuzz_signature -max_len=10000

# Run for fixed time (seconds)
./bin/fuzz_signature -max_total_time=3600

# Parallel fuzzing
./bin/fuzz_signature -jobs=4 -workers=4

# Only run specific iterations
./bin/fuzz_signature -runs=1000000

# Print new coverage
./bin/fuzz_signature -print_pcs=1
```

### Corpus Management

A corpus is a collection of interesting inputs that trigger different code paths.

```bash
# Create corpus directory
mkdir -p corpus/signature

# Run and save interesting inputs
./bin/fuzz_signature corpus/signature/

# Minimize corpus (remove redundant inputs)
./bin/fuzz_signature -merge=1 corpus/signature-min corpus/signature

# Use minimized corpus
./bin/fuzz_signature corpus/signature-min/
```

### Reproducing Crashes

```bash
# Crashes are saved to current directory as crash-<hash>
# Reproduce:
./bin/fuzz_signature crash-abc123

# Get more details
./bin/fuzz_signature -print_final_stats=1 crash-abc123
```

## Writing Fuzz Targets

### Basic Target

```cpp
#include <test/fuzz/fuzz.h>

FUZZ_TARGET(my_target) {
    // fdp is a FuzzedDataProvider initialized with fuzz data

    // Consume raw bytes
    auto data = fdp.ConsumeBytes(100);
    auto remaining = fdp.ConsumeRemainingBytes();

    // Consume typed values
    auto value = fdp.ConsumeIntegral<uint32_t>();
    auto range = fdp.ConsumeIntegralInRange<int>(0, 100);
    auto flag = fdp.ConsumeBool();

    // Test the code
    MyFunction(data, value);
}
```

### FuzzedDataProvider Methods

| Method | Description |
|--------|-------------|
| `ConsumeBytes(n)` | Consume exactly n bytes |
| `ConsumeRemainingBytes()` | Consume all remaining bytes |
| `ConsumeIntegral<T>()` | Consume integer of type T |
| `ConsumeIntegralInRange<T>(min, max)` | Integer in range [min, max] |
| `ConsumeBool()` | Consume boolean |
| `ConsumeEnum<E>()` | Consume enum value |
| `remaining_bytes()` | Bytes left to consume |

### Best Practices

1. **Handle empty input gracefully**
```cpp
FUZZ_TARGET(example) {
    auto data = fdp.ConsumeRemainingBytes();
    if (data.empty()) return;  // Early exit for empty input
    // ...
}
```

2. **Apply size limits**
```cpp
FUZZ_TARGET(example) {
    auto data = fdp.ConsumeRemainingBytes();
    if (data.size() > MAX_REASONABLE_SIZE) {
        data.resize(MAX_REASONABLE_SIZE);
    }
    // ...
}
```

3. **Catch expected exceptions**
```cpp
FUZZ_TARGET(example) {
    try {
        ParseInput(data);
    } catch (const std::exception&) {
        // Expected for malformed input
    }
}
```

4. **Don't suppress unexpected crashes**
```cpp
// BAD: Hides real bugs
FUZZ_TARGET(bad) {
    try {
        DoSomething();
    } catch (...) {
        // Catches everything including real bugs
    }
}

// GOOD: Only catch expected errors
FUZZ_TARGET(good) {
    try {
        DoSomething();
    } catch (const ParseError&) {
        // Expected
    }
    // Other exceptions will crash as intended
}
```

## Coverage Analysis

### Build with Coverage

```bash
cmake -DENABLE_FUZZING=ON \
      -DCMAKE_CXX_FLAGS="-fsanitize=fuzzer -fprofile-instr-generate -fcoverage-mapping" \
      ..
```

### Generate Coverage Report

```bash
# Run fuzzer to generate profile data
LLVM_PROFILE_FILE="fuzz.profraw" ./bin/fuzz_signature corpus/

# Merge profile data
llvm-profdata merge -sparse fuzz.profraw -o fuzz.profdata

# Generate HTML report
llvm-cov show ./bin/fuzz_signature \
    -instr-profile=fuzz.profdata \
    -format=html > coverage.html
```

## Continuous Fuzzing

### Local Continuous Run

```bash
# Run indefinitely with parallel workers
./bin/fuzz_signature -jobs=0 corpus/signature/
```

### OSS-Fuzz Integration

INTcoin fuzz targets are compatible with Google's OSS-Fuzz infrastructure.

```dockerfile
# Dockerfile for OSS-Fuzz
FROM gcr.io/oss-fuzz-base/base-builder
RUN apt-get update && apt-get install -y cmake liboqs-dev libboost-all-dev
COPY . /src/intcoin
WORKDIR /src/intcoin
```

## Interpreting Results

### Exit Codes

| Code | Meaning |
|------|---------|
| 0 | Normal exit (runs completed) |
| 1 | Crash found |
| 70 | Timeout |
| 77 | OOM (out of memory) |

### Crash Files

Crashes are saved with descriptive names:
- `crash-<hash>` - General crash
- `timeout-<hash>` - Timeout
- `oom-<hash>` - Out of memory

### Common Issues

**High memory usage**: Reduce `-max_len` or add input size limits in target.

**Slow progress**: Ensure corpus has diverse inputs, consider splitting target.

**No new coverage**: Target may be fully explored, or inputs aren't reaching interesting code.

### Additional Fuzz Targets

| File | Description |
|------|-------------|
| `addrman.cpp` | Address manager fuzzing |
| `block_deserialize.cpp` | Block deserialization |
| `coins.cpp` | UTXO/coin handling |
| `fee_estimation.cpp` | Fee estimation logic |
| `mempool_accept.cpp` | Mempool acceptance rules |
| `net_address.cpp` | Network address parsing |
| `p2p_messages.cpp` | P2P protocol messages |
| `rpc.cpp` | RPC request handling |
| `script.cpp` | Script evaluation |
| `transaction.cpp` | Transaction handling |

## Security Targets Priority

| Priority | Target | Risk |
|----------|--------|------|
| Critical | `deserialize_tx` | Consensus-critical parsing |
| Critical | `deserialize_block_header` | Block validation |
| High | `signature_verify` | Signature edge cases |
| High | `deserialize_script` | Script parsing |
| Medium | `memory_safety` | Memory utilities |
| Medium | `keygen_from_seed` | Key derivation |

## Reporting Bugs

If fuzzing discovers a security vulnerability:

1. **Do not** create a public issue
2. Email security@international-coin.org with:
   - Crash file
   - Target name
   - Build configuration
   - Brief description

For non-security bugs, create a GitHub issue with the crash reproducer.
