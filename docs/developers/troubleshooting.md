# Developer Troubleshooting Guide

Common issues and solutions when developing INTcoin.

## Build Issues

### "liboqs not found"

```
CMake Error: Could not find liboqs
```

**Solution**: Build dependencies first:
```bash
cd depends
make -j$(nproc)
cd ..
cmake -B build --toolchain depends/$(depends/config.guess)/toolchain.cmake
```

### "Qt6 not found"

```
CMake Error: Could not find Qt6
```

**Solution**: Install Qt6 via system package manager:
```bash
# macOS
brew install qt@6

# Ubuntu/Debian
sudo apt install qt6-base-dev qt6-tools-dev

# Then rebuild
cmake -B build --toolchain depends/$(depends/config.guess)/toolchain.cmake
```

### Linker Errors with Crypto

```
undefined reference to `OQS_SIG_dilithium_5_keypair'
```

**Solution**: Ensure liboqs was built with ML-DSA-87 support:
```bash
cd depends
make clean
make -j$(nproc) LIBOQS_ENABLE_ML_DSA=1
```

### "RandomX initialization failed"

```
RandomX: Failed to allocate memory
```

**Solution**: RandomX needs large pages or sufficient memory:
```bash
# Linux: Enable large pages
sudo sysctl -w vm.nr_hugepages=1280

# Or disable large pages in code (slower)
./intcoind -randomx-no-large-pages
```

## Test Failures

### "Wallet not available" in tests

```
test_intcoin: Wallet not available
```

**Solution**: Initialize crypto before wallet tests:
```cpp
struct WalletTestFixture {
    WalletTestFixture() {
        crypto::Initialize();
    }
    ~WalletTestFixture() {
        crypto::Shutdown();
    }
};

BOOST_FIXTURE_TEST_SUITE(wallet_tests, WalletTestFixture)
```

### "bad-txns-undersize" in tests

IIP-53 requires transactions > 64 bytes. Add padding:
```cpp
// Add padding to scriptSig for test transactions
mtx.vin[0].scriptSig = CScript() << std::vector<uint8_t>(10, 0x00);
```

### Tests hang on P2P

**Solution**: Use regtest mode with no network:
```cpp
NodeConfig config;
config.network = net::ChainType::REGTEST;
config.listen = false;
config.discover = false;
```

## Runtime Issues

### Node won't start

```
Error: Cannot obtain a lock on data directory
```

**Solution**: Another instance is running, or stale lock file:
```bash
# Check for running processes
ps aux | grep intcoind

# Remove stale lock (if no process running)
rm ~/.intcoin/.lock
```

### "Corrupted block database"

```
Error: Corrupted block database detected
```

**Solution**: Reindex the blockchain:
```bash
./intcoind -reindex
```

Or start fresh:
```bash
rm -rf ~/.intcoin/blocks ~/.intcoin/chainstate
./intcoind
```

### High memory usage

**Solutions**:
1. Reduce dbcache:
```bash
./intcoind -dbcache=100  # MB
```

2. Enable pruning:
```bash
./intcoind -prune=1000  # MB
```

3. Limit connections:
```bash
./intcoind -maxconnections=20
```

### Slow sync

**Solutions**:
1. Increase dbcache:
```bash
./intcoind -dbcache=4000  # 4GB
```

2. Add seed nodes:
```bash
./intcoind -addnode=51.155.97.192:2210
```

3. Check for network issues:
```bash
./intcoin-cli getpeerinfo | grep "bytesrecv"
```

## Debugging

### Enable debug logging

```bash
# All categories
./intcoind -debug=1

# Specific categories
./intcoind -debug=net -debug=mempool -debug=validation

# Log to file
./intcoind -debuglogfile=/tmp/debug.log
```

### Debug with GDB

```bash
# Compile with debug symbols
cmake -B build -DCMAKE_BUILD_TYPE=Debug --toolchain ...
cmake --build build

# Run with GDB
gdb --args ./build/bin/intcoind -regtest -debug=1

# In GDB
(gdb) break CheckTransaction
(gdb) run
(gdb) bt  # backtrace on crash
```

### Debug with LLDB (macOS)

```bash
lldb -- ./build/bin/intcoind -regtest
(lldb) breakpoint set -n CheckTransaction
(lldb) run
(lldb) bt
```

### Memory debugging

```bash
# Valgrind (Linux)
valgrind --leak-check=full ./build/bin/test_intcoin

# AddressSanitizer
cmake -B build -DCMAKE_CXX_FLAGS="-fsanitize=address" ...
cmake --build build
./build/bin/test_intcoin
```

## Common Coding Mistakes

### Forgetting to lock mutex

```cpp
// WRONG - race condition
int value = m_value;

// CORRECT
LOCK(m_mutex);
int value = m_value;
```

### Using wrong hash function

```cpp
// WRONG - Bitcoin uses SHA256, INTcoin uses SHA3-256
uint256 hash = Hash(data);  // This uses SHA3-256, which is correct

// Make sure you're using the right one
#include <crypto/sha3.h>
uint256 hash = crypto::SHA3_256(data);
```

### Incorrect signature verification

```cpp
// WRONG - ECDSA patterns don't work
if (pubkey.Verify(hash, sig)) { ... }

// CORRECT - Use Dilithium5 verification
wallet::CPubKey pubkey;
pubkey.Set(pubkeyData);
if (pubkey.Verify(hash, sig)) { ... }  // Uses Dilithium5 internally
```

### Serialization size mismatch

```cpp
// WRONG - Assuming fixed size
std::vector<uint8_t> sig(72);  // ECDSA size

// CORRECT - Use actual Dilithium5 size
std::vector<uint8_t> sig(4627);  // SIGNATURE_SIZE
```

### Integer overflow in amounts

```cpp
// WRONG - Can overflow
int64_t total = amount1 + amount2;

// CORRECT - Check with MoneyRange
if (!MoneyRange(amount1) || !MoneyRange(amount2)) {
    return false;
}
int64_t total = amount1 + amount2;
if (!MoneyRange(total)) {
    return false;
}
```

## RPC Debugging

### Test RPC locally

```bash
# Start daemon
./intcoind -regtest -rpcuser=test -rpcpassword=test

# Test command
curl --user test:test --data-binary \
  '{"jsonrpc":"1.0","method":"getblockchaininfo","params":[]}' \
  -H 'content-type: text/plain;' \
  http://127.0.0.1:12211/
```

### Debug RPC handler

```cpp
UniValue mycommand(const JSONRPCRequest& request) {
    // Add debug output
    LogPrintf("mycommand called with %d params\n", request.params.size());

    // Check parameter types
    if (!request.params[0].isStr()) {
        LogPrintf("param[0] is not string, type=%d\n", request.params[0].type());
    }

    // ...
}
```

## Git Workflow Issues

### Submodule not initialized

```
fatal: No submodule mapping found in .gitmodules
```

**Solution**:
```bash
git submodule update --init --recursive
```

### Merge conflicts in generated files

**Solution**: Regenerate after merge:
```bash
git checkout --theirs depends/packages/*.mk
cd depends && make clean && make
```

## Getting Help

1. Check existing issues: https://github.com/INT-devs/intcoin/issues
2. Search Discord: https://discord.gg/Y7dX4Ps2Ha
3. Read the source code - it's well documented
4. Ask in #development channel on Discord
