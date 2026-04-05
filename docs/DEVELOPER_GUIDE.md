# INTcoin Developer Guide

**Version**: 1.6.0
**Last Updated**: March 24, 2026
**Status**: Production

This guide provides comprehensive development practices, debugging techniques, and workflow guidance for INTcoin contributors.

---

## Table of Contents

1. [Development Environment](#development-environment)
2. [Code Organization](#code-organization)
3. [Development Workflow](#development-workflow)
4. [Debugging Techniques](#debugging-techniques)
5. [Performance Profiling](#performance-profiling)
6. [Common Development Tasks](#common-development-tasks)
7. [Best Practices](#best-practices)

---

## Development Environment

### Prerequisites

| Tool | Minimum Version | Purpose |
|------|-----------------|---------|
| C++ Compiler | GCC 11+ / Clang 14+ / Apple Clang 14+ | C++20 support |
| CMake | 3.31+ | Build system |
| Git | 2.30+ | Version control |
| Python | 3.10+ | Scripts and testing |

### Recommended IDE Setup

**VS Code**:
```json
// .vscode/settings.json
{
  "C_Cpp.default.cppStandard": "c++20",
  "C_Cpp.default.compileCommands": "${workspaceFolder}/build/compile_commands.json",
  "editor.formatOnSave": true,
  "files.associations": {
    "*.h": "cpp"
  }
}
```

**CLion**:
- Open project root (CMakeLists.txt detected automatically)
- Set C++ standard to C++23 in Settings → Build → CMake
- Enable clang-tidy integration

**JetBrains Fleet / Neovim**:
- Use `compile_commands.json` from build directory
- Configure LSP with clangd

### First Build

```bash
# Clone repository
git clone https://github.com/INT-devs/intcoin.git
cd intcoin

# Build dependencies (~20-40 min first time)
cd depends
make -j$(nproc)
cd ..

# Configure (Debug for development)
cmake -B build --toolchain depends/$(depends/config.guess)/toolchain.cmake \
    -DCMAKE_BUILD_TYPE=Debug -DCMAKE_EXPORT_COMPILE_COMMANDS=ON

# Build (parallel)
cmake --build build -j$(nproc)

# Run tests
./build/bin/test_intcoin
```

### Debug Build Options

```bash
# Debug with sanitizers
cmake -B build --toolchain depends/$(depends/config.guess)/toolchain.cmake \
    -DCMAKE_BUILD_TYPE=Debug -DENABLE_ASAN=ON -DENABLE_UBSAN=ON

# Debug with coverage
cmake -B build --toolchain depends/$(depends/config.guess)/toolchain.cmake \
    -DCMAKE_BUILD_TYPE=Debug -DENABLE_COVERAGE=ON
```

---

## Code Organization

### Directory Structure

```
intcoin/
├── src/                      # Implementation files
│   ├── blockchain/           # Block, transaction, validation
│   │   ├── block.cpp
│   │   ├── transaction.cpp
│   │   └── validation.cpp
│   ├── consensus/            # Consensus rules
│   │   ├── consensus.cpp
│   │   └── difficulty.cpp
│   ├── crypto/               # Cryptographic primitives
│   │   ├── dilithium.cpp     # Post-quantum signatures
│   │   ├── kyber.cpp         # Post-quantum KEM
│   │   └── sha3.cpp          # SHA3-256 hashing
│   ├── lightning/            # Lightning Network
│   │   ├── lightning.cpp     # Core Lightning
│   │   └── v2/               # Lightning v2 features
│   ├── mempool/              # Transaction mempool
│   ├── network/              # P2P networking (modular: connman, discovery, peer_manager)
│   ├── rpc/                  # JSON-RPC server
│   ├── wallet/               # HD wallet
│   ├── daemon/               # intcoind
│   ├── cli/                  # intcoin-cli
│   └── qt/                   # Qt GUI wallet
│
├── include/intcoin/          # Public headers
│   ├── blockchain.h
│   ├── crypto.h
│   ├── network.h
│   └── ...
│
├── tests/                    # Test suites (57 total)
├── docs/                     # Documentation
├── scripts/                  # Build and utility scripts
└── cmake/                    # CMake modules
```

### Header Organization

Each module follows this pattern:

```cpp
// include/intcoin/module.h
#ifndef INTCOIN_MODULE_H
#define INTCOIN_MODULE_H

#include <cstdint>
#include <vector>
// ... standard headers

namespace intcoin {

class ModuleClass {
public:
    // Public interface
    Result<Value> DoSomething();

private:
    class Impl;  // PIMPL for ABI stability
    std::unique_ptr<Impl> pimpl_;
};

}  // namespace intcoin

#endif  // INTCOIN_MODULE_H
```

### Namespaces

| Namespace | Purpose |
|-----------|---------|
| `intcoin` | Core functionality |
| `intcoin::lightning` | Lightning Network |
| `intcoin::lightning::v2` | Lightning v2 features |
| `intcoin::wallet` | Wallet operations |
| `intcoin::rpc` | RPC server |
| `intcoin::network` | P2P networking |

---

## Development Workflow

### Feature Development

1. **Create feature branch**:
   ```bash
   git checkout main
   git pull origin main
   git checkout -b feature/your-feature-name
   ```

2. **Develop incrementally**:
   - Write tests first (TDD encouraged)
   - Implement feature
   - Update documentation
   - Run tests frequently

3. **Commit guidelines**:
   ```bash
   # Good commit message
   git commit -m "Add multi-path payment splitting for Lightning

   - Implement MPP splitting algorithm in intl_router.cpp
   - Add unit tests for edge cases
   - Update LIGHTNING.md documentation"
   ```

4. **Submit PR**:
   ```bash
   git push origin feature/your-feature-name
   # Create PR on GitHub
   ```

### Running Tests

```bash
# All tests
cd build && ctest --output-on-failure

# Specific test suite
./tests/test_crypto

# Specific test case (if using Google Test)
./tests/test_crypto --gtest_filter="Dilithium5Test.SignVerify"

# Verbose output
ctest -V

# Parallel testing
ctest -j$(nproc)
```

### Code Formatting

```bash
# Format single file
clang-format -i src/module/file.cpp

# Format all changed files
git diff --name-only | xargs clang-format -i

# Check formatting (CI uses this)
clang-format --dry-run --Werror src/**/*.cpp
```

---

## Debugging Techniques

### GDB Debugging

```bash
# Build with debug symbols
cmake .. -DCMAKE_BUILD_TYPE=Debug
make -j$(nproc)

# Run with GDB
gdb ./bin/intcoind

# Common GDB commands
(gdb) break intcoin::Blockchain::AddBlock
(gdb) run -testnet
(gdb) bt          # backtrace
(gdb) p variable  # print variable
(gdb) n           # next line
(gdb) s           # step into
(gdb) c           # continue
```

### LLDB Debugging (macOS)

```bash
lldb ./bin/intcoind
(lldb) breakpoint set -n "intcoin::Blockchain::AddBlock"
(lldb) run -testnet
(lldb) bt
(lldb) frame variable
```

### Logging

INTcoin uses a tiered logging system:

```cpp
#include <intcoin/logging.h>

// Log levels
LOG_DEBUG("Detailed debug info: %s", data.c_str());
LOG_INFO("Normal operation: block %d processed", height);
LOG_WARNING("Recoverable issue: peer %s disconnected", peer_id.c_str());
LOG_ERROR("Error condition: %s", error.c_str());

// Category-specific logging
LOG_CATEGORY(BLOCKCHAIN, "Block %d validated", height);
LOG_CATEGORY(NETWORK, "Peer connected: %s", address.c_str());
LOG_CATEGORY(LIGHTNING, "Channel opened: %s", channel_id.c_str());
```

Enable debug logging:
```bash
intcoind -debug=all        # All categories
intcoind -debug=net        # Network only
intcoind -debug=lightning  # Lightning only
```

### Address Sanitizer (ASan)

```bash
# Build with ASan
cmake .. -DCMAKE_BUILD_TYPE=Debug -DENABLE_ASAN=ON
make -j$(nproc)

# Run - ASan will report memory errors
./bin/intcoind -testnet
```

### Undefined Behavior Sanitizer (UBSan)

```bash
cmake .. -DCMAKE_BUILD_TYPE=Debug -DENABLE_UBSAN=ON
make -j$(nproc)
./tests/test_validation
```

### Valgrind (Memory Leaks)

```bash
valgrind --leak-check=full --track-origins=yes ./tests/test_wallet
```

---

## Performance Profiling

### CPU Profiling with perf

```bash
# Record profile
perf record -g ./bin/intcoind -testnet &
sleep 60
kill %1

# View report
perf report
```

### Flame Graphs

```bash
# Generate flame graph
perf record -g ./tests/benchmark_validation
perf script | stackcollapse-perf.pl | flamegraph.pl > flamegraph.svg
```

### Memory Profiling

```bash
# Heap profiling with Valgrind
valgrind --tool=massif ./bin/intcoind -testnet &
sleep 300
kill %1
ms_print massif.out.* > memory_report.txt
```

### Benchmarking

```bash
# Run validation benchmark
./tests/benchmark_validation

# Custom benchmark
./tests/benchmark_validation --iterations=1000 --blocks=100
```

---

## Common Development Tasks

### Adding a New RPC Method

1. **Declare in header** (`include/intcoin/rpc.h`):
   ```cpp
   JSONValue mynewmethod(const JSONValue& params);
   ```

2. **Implement** (`src/rpc/rpc.cpp`):
   ```cpp
   JSONValue RPCServer::mynewmethod(const JSONValue& params) {
       // Validate params
       if (!params.IsArray() || params.Size() < 1) {
           throw std::runtime_error("mynewmethod requires 1 parameter");
       }

       // Implementation
       std::string arg = params[0].GetString();

       // Return result
       std::map<std::string, JSONValue> result;
       result["status"] = JSONValue("success");
       return JSONValue(result);
   }
   ```

3. **Register method** (`RegisterMethods()`):
   ```cpp
   server.RegisterMethod({
       "mynewmethod",
       "Description of what it does",
       {"param1", "param2"},
       false,  // requires_wallet
       [](const JSONValue& params) { return mynewmethod(params); }
   });
   ```

4. **Add test** (`tests/test_rpc.cpp`):
   ```cpp
   TEST(RPCTest, MyNewMethod) {
       // Test implementation
   }
   ```

5. **Document** (`docs/RPC.md`)

### Adding a New P2P Message

1. **Define message type** (`include/intcoin/network_types.h`):
   ```cpp
   enum class MessageType : uint32_t {
       // ... existing types
       MYMESSAGE = 0x1234,
   };
   ```

2. **Implement handler** (`src/network/network.cpp`):
   ```cpp
   void P2PNode::HandleMyMessage(Peer& peer, const std::vector<uint8_t>& payload) {
       // Deserialize and handle
   }
   ```

3. **Add serialization** (`src/network/messages.cpp`)

4. **Add test** (`tests/test_network.cpp`)

### Adding a New Consensus Rule

1. **Define rule** (`include/intcoin/consensus.h`)

2. **Implement validation** (`src/consensus/consensus.cpp`)

3. **Add activation logic** (height or version-based)

4. **Write comprehensive tests** (`tests/test_consensus.cpp`)

5. **Document in** (`docs/CONSENSUS.md`)

### Adding a Lightning Feature

1. **Define types** (`src/lightning/htlc.h` or appropriate header):
   ```cpp
   struct NewFeatureData {
       uint64_t id;
       CAmount amount_mint;  // Use mint (milli-INT), not satoshi
       // ...
   };
   ```

2. **Implement in channel** (`src/lightning/channel.cpp`):
   ```cpp
   ChannelResult Channel::HandleNewFeature(const NewFeatureData& data) {
       // Validate state
       if (m_state != ChannelState::NORMAL) {
           return ChannelResult::INVALID_STATE;
       }
       // Implementation
       return ChannelResult::OK;
   }
   ```

3. **Add protocol message** (`src/lightning/messages.h`):
   ```cpp
   struct NewFeatureMessage {
       uint256 channel_id;
       NewFeatureData data;

       SERIALIZE_METHODS(NewFeatureMessage, obj) {
           READWRITE(obj.channel_id, obj.data);
       }
   };
   ```

4. **Handle in peer** (`src/lightning/peer.cpp`)

5. **Add RPC method** (`src/rpc/lightning_rpc.cpp`)

6. **Write tests** (`src/test/lightning_tests.cpp`)

7. **Document** (`docs/lightning/` and IIP if needed)

**Lightning terminology:**
- Use `mint` (milli-INT) for Lightning amounts, not `msat` or `millisatoshi`
- Use `base units` for on-chain amounts, not `satoshi`
- Use `amount_mint` field names, not `amount_sat` or `amount_msat`

---

## Best Practices

### Error Handling

Use the `Result<T>` pattern:

```cpp
// Return Result<T> for operations that can fail
Result<Block> Blockchain::GetBlock(const uint256& hash) {
    auto it = blocks_.find(hash);
    if (it == blocks_.end()) {
        return Result<Block>::Error("Block not found: " + hash.ToString());
    }
    return Result<Block>::Ok(it->second);
}

// Caller handles result
auto result = blockchain.GetBlock(hash);
if (result.IsOk()) {
    const Block& block = result.GetValue();
    // Use block
} else {
    LOG_ERROR("Failed: %s", result.GetError().c_str());
}
```

### Thread Safety

```cpp
// Use std::shared_mutex for read-heavy data
class Cache {
    mutable std::shared_mutex mutex_;
    std::map<Key, Value> data_;

public:
    Value Get(const Key& key) const {
        std::shared_lock lock(mutex_);  // Concurrent reads
        return data_.at(key);
    }

    void Set(const Key& key, const Value& value) {
        std::unique_lock lock(mutex_);  // Exclusive write
        data_[key] = value;
    }
};
```

### Memory Management

```cpp
// Use RAII and smart pointers
class Resource {
    std::unique_ptr<Impl> pimpl_;  // Automatic cleanup

public:
    Resource() : pimpl_(std::make_unique<Impl>()) {}
    // No manual cleanup needed
};

// For sensitive data, use secure wiping
void ClearSecretKey(std::vector<uint8_t>& key) {
    OPENSSL_cleanse(key.data(), key.size());
    key.clear();
}
```

### Documentation

```cpp
/**
 * Validates a block against consensus rules.
 *
 * Performs the following checks:
 * - Block header validation (PoW, timestamp, version)
 * - Transaction validation (signatures, amounts)
 * - Merkle root verification
 *
 * @param block The block to validate
 * @param prev_block The previous block (for difficulty check)
 * @return Result indicating success or failure reason
 *
 * @note This function is thread-safe.
 * @see ValidateTransaction() for transaction-level validation
 */
Result<void> ValidateBlock(const Block& block, const Block& prev_block);
```

---

## Troubleshooting

### Build Errors

**Missing dependencies**:
```bash
# Rebuild dependencies
cd depends
make clean
make -j$(nproc)
cd ..
```

**CMake cache issues**:
```bash
rm -rf build/
cmake -B build --toolchain depends/$(depends/config.guess)/toolchain.cmake \
    -DCMAKE_BUILD_TYPE=Debug
```

**Linker errors**:
```bash
# Ensure all libraries are linked
cmake .. -DCMAKE_VERBOSE_MAKEFILE=ON
make VERBOSE=1
```

### Test Failures

**Intermittent failures**:
- Check for race conditions
- Run with `-j1` to serialize tests
- Enable sanitizers to catch undefined behavior

**Environment issues**:
```bash
# Run in clean environment
env -i HOME=$HOME PATH=/usr/bin:/bin ./tests/test_wallet
```

---

## See Also

- [ARCHITECTURE.md](ARCHITECTURE.md) - System architecture
- [CODE_STYLE.md](CODE_STYLE.md) - Coding standards
- [TESTING.md](TESTING.md) - Testing guide
- [CONTRIBUTING.md](../CONTRIBUTING.md) - Contribution guidelines
- [API_REFERENCE.md](API_REFERENCE.md) - API documentation
- [LIGHTNING.md](LIGHTNING.md) - Lightning Network development
- [lightning/](lightning/) - Lightning user documentation
- [iip/](iip/) - INTcoin Improvement Proposals

---

**Last Updated**: March 24, 2026
**Maintainer**: INTcoin Development Team
