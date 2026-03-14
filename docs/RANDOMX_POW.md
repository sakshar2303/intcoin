# RandomX Proof-of-Work Implementation

This document describes INTcoin's RandomX proof-of-work implementation.

## Overview

RandomX is a proof-of-work algorithm designed for CPU mining fairness. It uses random code execution and memory-hard computations to resist ASIC and GPU optimization, promoting decentralized mining.

## Key Features

- **Memory-hard**: Requires 2GB+ RAM for efficient mining
- **CPU-friendly**: Optimized for x86 and ARM architectures
- **Epoch-based**: Dataset changes every 2048 blocks to prevent optimization
- **Light mode**: 256MB cache-only mode for low-memory validation

## Architecture

### IProofOfWork Interface

All PoW algorithms implement the `IProofOfWork` interface:

```cpp
class IProofOfWork {
public:
    virtual std::string Name() const = 0;
    virtual bool Initialize(const std::string& epochKey) = 0;
    virtual void Shutdown() = 0;
    virtual bool IsInitialized() const = 0;
    virtual uint256 Hash(const CBlockHeader& header) const = 0;
    virtual uint256 HashBytes(const uint8_t* data, size_t len) const = 0;
    virtual bool CheckProof(const CBlockHeader& header) const = 0;
    virtual bool Mine(CBlockHeader& header, uint32_t startNonce, uint32_t maxNonce) const = 0;

    // Optional safe variants with explicit error handling
    virtual std::optional<uint256> HashSafe(const CBlockHeader& header) const;
    virtual std::optional<uint256> HashBytesSafe(const uint8_t* data, size_t len) const;
};
```

### RandomXPoW Class

The `RandomXPoW` class provides the RandomX implementation:

```cpp
mining::RandomXPoW pow;

// Configure light mode (256MB) for validation
pow.SetLightMode(true);

// Initialize with epoch key
pow.Initialize(mining::GetEpochKey(blockHeight));

// Check if using SHA3 fallback (librandomx not available)
if (pow.IsUsingFallback()) {
    // Using SHA3-256 fallback
}

// Hash block header
uint256 hash = pow.Hash(header);

// Verify proof of work
bool valid = pow.CheckProof(header);

// Mine a block
bool found = pow.Mine(header, startNonce, maxNonce);

pow.Shutdown();
```

### Global PoW Instance

For convenience, a global PoW instance is available:

```cpp
// Initialize at startup
mining::InitializePoW(epochKey, true);  // true = use RandomX

// Access anywhere
auto& pow = mining::GetPoW();
bool valid = pow.CheckProof(header);

// Shutdown at exit
mining::ShutdownPoW();
```

## Epoch System

RandomX uses epochs to periodically change the dataset, preventing ASIC optimization:

- **Epoch duration**: 2048 blocks
- **Epoch key**: Derived from `"INTcoin-RandomX-Epoch-N"` where N is the epoch number
- **Dataset regeneration**: ~1 minute on modern CPUs

```cpp
// Get epoch for a block height
int epoch = mining::GetEpoch(height);  // height / 2048

// Get epoch key string
std::string key = mining::GetEpochKey(height);
```

## Memory Modes

### Full Mode (Mining)

- **Memory**: ~2GB dataset
- **Speed**: Maximum hash rate
- **Use case**: Mining

```cpp
mining::RandomXPoW pow;
pow.SetLightMode(false);  // Full dataset
pow.Initialize(epochKey);
```

### Light Mode (Validation)

- **Memory**: ~256MB cache
- **Speed**: Slower but sufficient for validation
- **Use case**: Full nodes with limited RAM

```cpp
mining::RandomXPoW pow;
pow.SetLightMode(true);  // Cache only
pow.Initialize(epochKey);
```

## Fallback Mechanism

When librandomx is not available (not installed or initialization fails), the implementation automatically falls back to SHA3-256:

```cpp
mining::RandomXPoW pow;
pow.Initialize(epochKey);

if (pow.IsUsingFallback()) {
    // Using SHA3-256 - suitable for testing but not ASIC-resistant
}
```

This allows the node to function in environments without RandomX while maintaining compatibility with the network when RandomX is available.

## CMake Configuration

RandomX support is detected at build time:

```cmake
# Enable/disable RandomX
option(USE_RANDOMX "Enable RandomX proof-of-work" ON)

# Detection
find_library(RANDOMX_LIB randomx)
find_path(RANDOMX_INCLUDE randomx.h)

if(RANDOMX_LIB AND RANDOMX_INCLUDE)
    target_compile_definitions(intcoin_pow PRIVATE HAVE_RANDOMX)
endif()
```

Build output shows RandomX status:
```
-- RandomX found: /usr/local/lib/librandomx.a
-- Use RandomX: ON
```

## Performance

Typical hash rates on modern hardware:

| Hardware | Mode | Hash Rate |
|----------|------|-----------|
| Intel i7-12700K | Full | ~5 KH/s |
| AMD Ryzen 9 5900X | Full | ~6 KH/s |
| Apple M2 | Full | ~4 KH/s |
| Low-end validation | Light | ~500 H/s |

## Security Considerations

1. **Dataset Integrity**: The dataset is derived deterministically from the epoch key. All nodes compute the same dataset.

2. **Memory Requirements**: The 2GB minimum discourages ASIC development.

3. **Epoch Transitions**: The 2048-block epoch ensures regular dataset changes.

4. **Fallback Security**: SHA3-256 fallback is NOT ASIC-resistant. Production nodes should have librandomx installed.

## API Reference

### mining::RandomXPoW

| Method | Description |
|--------|-------------|
| `Initialize(epochKey)` | Initialize with epoch key |
| `Shutdown()` | Release resources |
| `IsInitialized()` | Check if ready |
| `IsUsingFallback()` | Check if using SHA3 fallback |
| `SetLightMode(bool)` | Set light/full mode before init |
| `IsLightMode()` | Check current mode |
| `GetEpochKey()` | Get current epoch key |
| `Hash(header)` | Hash block header |
| `HashBytes(data, len)` | Hash raw bytes |
| `CheckProof(header)` | Verify PoW |
| `Mine(header, start, max)` | Find valid nonce |

### Global Functions

| Function | Description |
|----------|-------------|
| `GetPoW()` | Get global PoW instance |
| `InitializePoW(key, useRandomX)` | Initialize global instance |
| `ShutdownPoW()` | Shutdown global instance |
| `GetEpochKey(height)` | Get epoch key for height |
| `GetEpoch(height)` | Get epoch number for height |
