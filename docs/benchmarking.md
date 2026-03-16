# Benchmarking Framework

**Version**: 1.5.18
**Last Updated**: March 16, 2026

This document describes INTcoin's benchmarking framework for measuring and optimizing performance-critical operations.

---

## Table of Contents

- [Overview](#overview)
- [Running Benchmarks](#running-benchmarks)
- [Built-in Benchmarks](#built-in-benchmarks)
- [Adding New Benchmarks](#adding-new-benchmarks)
- [Benchmark Best Practices](#benchmark-best-practices)
- [Interpreting Results](#interpreting-results)
- [Performance Profiling](#performance-profiling)
- [Continuous Integration](#continuous-integration)

---

## Overview

INTcoin includes benchmarks for critical operations to:

- **Measure performance** of cryptographic operations
- **Track regressions** across code changes
- **Compare algorithms** for optimization decisions
- **Validate hardware** suitability for mining

---

## Running Benchmarks

### Quick Start

```bash
# Build with benchmarks enabled
cd build
cmake .. -DBUILD_BENCH=ON
cmake --build .

# Run all benchmarks
./bin/bench_intcoin

# Run specific benchmark suite
./bin/bench_intcoin --filter="crypto*"

# Run with detailed output
./bin/bench_intcoin --verbose
```

### Command Line Options

| Option | Description | Example |
|--------|-------------|---------|
| `--filter=PATTERN` | Run benchmarks matching pattern | `--filter="sha3*"` |
| `--iterations=N` | Override default iterations | `--iterations=1000` |
| `--warmup=N` | Warmup iterations before timing | `--warmup=10` |
| `--output=FILE` | Write results to file | `--output=results.json` |
| `--format=FMT` | Output format (text, json, csv) | `--format=json` |
| `--verbose` | Show detailed timing info | `--verbose` |
| `--list` | List available benchmarks | `--list` |

### Mining-Specific Benchmark

```bash
# Run hashrate benchmark
./bin/intcoin-miner -benchmark

# Expected output:
# RandomX initialized successfully
# Testing mining performance...
# Thread 0: 15.2 H/s
# Thread 1: 14.8 H/s
# Thread 2: 15.1 H/s
# Thread 3: 14.9 H/s
# Total hashrate: 60.0 H/s
```

---

## Built-in Benchmarks

### Cryptographic Operations

| Benchmark | Description | Typical Time |
|-----------|-------------|--------------|
| `crypto_sha3_256` | SHA3-256 hash (32 bytes) | ~200 ns |
| `crypto_sha3_256_1kb` | SHA3-256 hash (1 KB) | ~2 us |
| `crypto_dilithium5_keygen` | Key generation | ~50 us |
| `crypto_dilithium5_sign` | Signature creation | ~100 us |
| `crypto_dilithium5_verify` | Signature verification | ~50 us |
| `crypto_chacha20poly1305` | AEAD encrypt (1 KB) | ~3 us |
| `crypto_kyber1024_keygen` | KEM key generation | ~30 us |
| `crypto_kyber1024_encap` | KEM encapsulation | ~40 us |
| `crypto_kyber1024_decap` | KEM decapsulation | ~30 us |

### Consensus Operations

| Benchmark | Description | Typical Time |
|-----------|-------------|--------------|
| `merkle_root_1000` | Merkle root (1000 TXs) | ~5 ms |
| `merkle_path_1000` | Merkle path (1000 TXs) | ~1 ms |
| `block_validation` | Full block validation | ~100 ms |
| `signature_cache_hit` | Cache lookup (hit) | ~100 ns |
| `signature_cache_miss` | Cache lookup (miss) | ~50 us |

### Storage Operations

| Benchmark | Description | Typical Time |
|-----------|-------------|--------------|
| `utxo_get` | UTXO lookup | ~10 us |
| `utxo_add` | UTXO insert | ~15 us |
| `utxo_batch_1000` | Batch write (1000 coins) | ~10 ms |
| `leveldb_write` | Raw LevelDB write | ~5 us |
| `leveldb_read` | Raw LevelDB read | ~3 us |

### Serialization

| Benchmark | Description | Typical Time |
|-----------|-------------|--------------|
| `serialize_tx` | Transaction serialization | ~500 ns |
| `deserialize_tx` | Transaction deserialization | ~600 ns |
| `serialize_block` | Block serialization | ~50 us |
| `serialize_dilithium_pubkey` | 2592-byte pubkey | ~100 ns |

---

## Adding New Benchmarks

### Basic Structure

```cpp
// In src/bench/bench_example.cpp

#include <bench/bench.h>

// Simple benchmark
static void BenchmarkSHA3(benchmark::State& state) {
    std::vector<uint8_t> data(1024);  // 1 KB of data
    std::generate(data.begin(), data.end(), std::rand);

    while (state.KeepRunning()) {
        crypto::SHA3_256 hasher;
        hasher.Update(data);
        auto result = hasher.Finalize();
        benchmark::DoNotOptimize(result);
    }
}

BENCHMARK(BenchmarkSHA3);
```

### Benchmark with Setup

```cpp
static void BenchmarkSignatureVerify(benchmark::State& state) {
    // Setup (not timed)
    crypto::Initialize();
    wallet::CKey key;
    key.MakeNewKey();
    auto pubkey = key.GetPubKey();

    uint256 hash;
    std::fill(hash.begin(), hash.end(), 0x42);

    std::vector<uint8_t> signature;
    key.Sign(hash, signature);

    // Benchmark loop (timed)
    while (state.KeepRunning()) {
        bool valid = pubkey.Verify(hash, signature);
        benchmark::DoNotOptimize(valid);
    }

    // Teardown (not timed)
    crypto::Shutdown();
}

BENCHMARK(BenchmarkSignatureVerify);
```

### Parameterized Benchmark

```cpp
static void BenchmarkHashSize(benchmark::State& state) {
    size_t dataSize = state.range(0);
    std::vector<uint8_t> data(dataSize);

    while (state.KeepRunning()) {
        auto hash = crypto::SHA3_256::Hash(data);
        benchmark::DoNotOptimize(hash);
    }

    // Report throughput
    state.SetBytesProcessed(state.iterations() * dataSize);
}

BENCHMARK(BenchmarkHashSize)
    ->Arg(32)
    ->Arg(256)
    ->Arg(1024)
    ->Arg(65536);
```

### Fixture-Based Benchmark

```cpp
class CryptoFixture : public benchmark::Fixture {
public:
    void SetUp(benchmark::State& state) override {
        crypto::Initialize();
    }

    void TearDown(benchmark::State& state) override {
        crypto::Shutdown();
    }

protected:
    wallet::CKey testKey;
};

BENCHMARK_F(CryptoFixture, SignBenchmark)(benchmark::State& state) {
    testKey.MakeNewKey();
    uint256 hash;

    while (state.KeepRunning()) {
        std::vector<uint8_t> sig;
        testKey.Sign(hash, sig);
        benchmark::DoNotOptimize(sig);
    }
}
```

### Registering Benchmarks

Add to `src/bench/CMakeLists.txt`:

```cmake
add_executable(bench_intcoin
    bench.cpp
    bench_crypto.cpp
    bench_merkle.cpp
    bench_storage.cpp
    bench_example.cpp  # Add your file here
)

target_link_libraries(bench_intcoin
    intcoin_core
    benchmark::benchmark
)
```

---

## Benchmark Best Practices

### Do's

1. **Isolate what you're measuring**
   ```cpp
   // Good: Only measure the hash operation
   while (state.KeepRunning()) {
       auto hash = SHA3_256::Hash(data);
       DoNotOptimize(hash);
   }
   ```

2. **Use DoNotOptimize for results**
   ```cpp
   // Prevent compiler from optimizing away the result
   auto result = ComputeExpensiveThing();
   benchmark::DoNotOptimize(result);
   ```

3. **Report meaningful metrics**
   ```cpp
   state.SetBytesProcessed(state.iterations() * dataSize);
   state.SetItemsProcessed(state.iterations());
   ```

4. **Test multiple sizes**
   ```cpp
   BENCHMARK(MyBench)->Range(8, 8 << 20);  // 8 bytes to 8 MB
   ```

### Don'ts

1. **Don't include setup in timing**
   ```cpp
   // Bad: Setup is timed
   while (state.KeepRunning()) {
       auto key = GenerateKey();  // Slow!
       auto sig = Sign(key, data);
   }

   // Good: Setup outside loop
   auto key = GenerateKey();
   while (state.KeepRunning()) {
       auto sig = Sign(key, data);
   }
   ```

2. **Don't measure I/O in CPU benchmarks**
   ```cpp
   // Bad: File I/O dominates
   while (state.KeepRunning()) {
       WriteToFile(data);
   }
   ```

3. **Don't use small iteration counts**
   ```cpp
   // Bad: Too few iterations for reliable timing
   BENCHMARK(MyBench)->Iterations(10);

   // Good: Let the framework decide
   BENCHMARK(MyBench);
   ```

---

## Interpreting Results

### Output Format

```
-----------------------------------------------------------------
Benchmark                         Time           CPU Iterations
-----------------------------------------------------------------
crypto_sha3_256                  198 ns        195 ns   3584615
crypto_sha3_256_1kb             1892 ns       1876 ns    373134
crypto_dilithium5_keygen       51234 ns      50892 ns     13721
crypto_dilithium5_sign        102456 ns     101234 ns      6912
crypto_dilithium5_verify       48123 ns      47891 ns     14632
```

### Metrics

| Column | Description |
|--------|-------------|
| Time | Wall clock time per iteration |
| CPU | CPU time per iteration |
| Iterations | Number of iterations run |

### Statistical Analysis

```bash
# Run with statistics
./bin/bench_intcoin --benchmark_repetitions=10 --benchmark_report_aggregates_only

# Output includes:
# - Mean
# - Median
# - Standard deviation
# - Min/Max
```

### Comparing Results

```bash
# Save baseline
./bin/bench_intcoin --output=baseline.json

# Make changes...

# Compare against baseline
./bin/bench_intcoin --output=current.json
compare_benchmarks.py baseline.json current.json

# Output:
# crypto_sha3_256:     198 ns -> 195 ns (-1.5%)
# crypto_dilithium5:  102 us -> 98 us  (-3.9%)  # Improvement!
```

---

## Performance Profiling

### CPU Profiling

```bash
# Linux (perf)
perf record ./bin/bench_intcoin --filter="crypto*"
perf report

# macOS (Instruments)
xcrun xctrace record --template "Time Profiler" \
    --output trace.trace \
    --launch ./bin/bench_intcoin

# gperftools
CPUPROFILE=profile.prof ./bin/bench_intcoin
pprof --text ./bin/bench_intcoin profile.prof
```

### Memory Profiling

```bash
# Valgrind (Linux)
valgrind --tool=massif ./bin/bench_intcoin
ms_print massif.out.*

# Heaptrack
heaptrack ./bin/bench_intcoin
heaptrack_gui heaptrack.bench_intcoin.*
```

### Cache Analysis

```bash
# Cache performance
perf stat -e cache-references,cache-misses ./bin/bench_intcoin

# Detailed cache analysis
valgrind --tool=cachegrind ./bin/bench_intcoin
cg_annotate cachegrind.out.*
```

---

## Continuous Integration

### Automated Benchmarking

```yaml
# .github/workflows/benchmark.yml
name: Benchmark

on:
  pull_request:
  push:
    branches: [main]

jobs:
  benchmark:
    runs-on: ubuntu-latest
    steps:
      - uses: actions/checkout@v3

      - name: Build
        run: |
          mkdir build && cd build
          cmake .. -DBUILD_BENCH=ON -DCMAKE_BUILD_TYPE=Release
          make -j$(nproc)

      - name: Run benchmarks
        run: ./build/bin/bench_intcoin --output=results.json

      - name: Compare with baseline
        run: python3 scripts/compare_bench.py baseline.json results.json

      - name: Upload results
        uses: actions/upload-artifact@v3
        with:
          name: benchmark-results
          path: results.json
```

### Regression Detection

```python
# scripts/compare_bench.py
import json
import sys

def compare(baseline_file, current_file, threshold=0.10):
    with open(baseline_file) as f:
        baseline = json.load(f)
    with open(current_file) as f:
        current = json.load(f)

    regressions = []
    for bench_name, base_time in baseline.items():
        curr_time = current.get(bench_name)
        if curr_time:
            change = (curr_time - base_time) / base_time
            if change > threshold:
                regressions.append((bench_name, change))

    if regressions:
        print("Performance regressions detected:")
        for name, change in regressions:
            print(f"  {name}: +{change*100:.1f}%")
        sys.exit(1)

    print("No regressions detected")
    sys.exit(0)
```

---

## Implementation Files

- `/src/bench/bench.h` - Benchmark framework header
- `/src/bench/bench.cpp` - Main benchmark runner
- `/src/bench/bench_crypto.cpp` - Cryptographic benchmarks
- `/src/bench/bench_storage.cpp` - Storage benchmarks
- `/scripts/compare_bench.py` - Benchmark comparison tool

---

## See Also

- [TESTING.md](TESTING.md) - Testing framework
- [DEVELOPER_GUIDE.md](DEVELOPER_GUIDE.md) - Development workflow
- [CRYPTOGRAPHY.md](CRYPTOGRAPHY.md) - Cryptographic operations
