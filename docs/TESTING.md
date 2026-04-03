# INTcoin Testing Guide

**Version**: 1.0.0
**Last Updated**: March 2026

This document describes the testing framework, test suites, and how to run and write tests for INTcoin.

## Overview

INTcoin uses a comprehensive testing strategy:

- **Unit Tests**: Test individual components in isolation using Boost.Test
- **Integration Tests**: Test component interactions within test suites
- **Functional Tests**: Python-based end-to-end tests via RPC (`test/functional/`)
- **Fuzz Tests**: Random input testing for security hardening

**Test Infrastructure**:
- Single consolidated test executable: `test_intcoin`
- 28 test source files covering all components
- Boost.Test framework with test suites and fixtures
- 13 fuzz target files for security testing

---

## Table of Contents

- [Running Tests](#running-tests)
- [Test Files](#test-files)
- [Test Suites by Module](#test-suites-by-module)
- [Fuzz Testing](#fuzz-testing)
- [Writing Tests](#writing-tests)
- [Debugging Tests](#debugging-tests)
- [Continuous Integration](#continuous-integration)

---

## Running Tests

### Build Tests

```bash
# Build project with tests enabled
cd build
cmake .. -DBUILD_TESTS=ON
cmake --build .
```

### Run All Tests

```bash
# Using CTest
cd build
ctest

# Verbose output
ctest -V

# Parallel execution
ctest -j$(nproc)
```

### Run Test Executable Directly

```bash
# Run all tests
./bin/test_intcoin

# Run specific test suite
./bin/test_intcoin --run_test=crypto_tests
./bin/test_intcoin --run_test=wallet_tests

# Run nested test suite
./bin/test_intcoin --run_test=crypto_tests/dilithium5_tests

# List all tests
./bin/test_intcoin --list_content

# Verbose output
./bin/test_intcoin --log_level=all
```

### Run Tests by Pattern

```bash
# Run tests matching pattern
ctest -R crypto
ctest -R wallet
ctest -R net

# Exclude specific tests
ctest -E pow
```

---

## Test Files

All test files are located in `src/test/` and compiled into a single `test_intcoin` executable.

| File | Description |
|------|-------------|
| `crypto_tests.cpp` | Dilithium5, Kyber1024, SHA3, ChaCha20-Poly1305 |
| `primitives_tests.cpp` | Serialization, transactions, blocks, scripts |
| `merkle_tests.cpp` | Merkle tree construction and verification |
| `script_tests.cpp` | Script interpreter and OP_CHECKSIG_DILITHIUM |
| `consensus_tests.cpp` | Block/TX validation, difficulty, consensus rules |
| `mempool_tests.cpp` | Transaction pool, fees, RBF, CPFP, clusters |
| `net_tests.cpp` | P2P networking, transport, addresses, ban management |
| `sync_tests.cpp` | Block synchronization, IBD, headers-first sync |
| `storage_tests.cpp` | LevelDB, UTXO set, block store, chainstate |
| `rpc_tests.cpp` | JSON-RPC server and client |
| `mining_tests.cpp` | Block templates, coinbase, difficulty |
| `wallet_tests.cpp` | Keys, HD wallet, coin selection, descriptors |
| `paymentcode_tests.cpp` | IIP-47 payment codes |
| `pst_tests.cpp` | Partially Signed Transactions |
| `timelock_recovery_tests.cpp` | BIP-128 timelock recovery |
| `node_tests.cpp` | Full node integration |
| `cli_tests.cpp` | Command-line interface |
| `fork_tests.cpp` | Fork protection and checkpoints |
| `explorer_tests.cpp` | Block explorer HTTP/WebSocket |
| `blockfilter_tests.cpp` | BIP 157/158 compact block filters |
| `pow_tests.cpp` | Proof-of-work validation |
| `versionbits_cache_tests.cpp` | BIP9 version bits |
| `util_tests.cpp` | Logging, checkqueue, cuckoo cache |
| `security_tests.cpp` | Security hardening tests |
| `policy_tests.cpp` | Fee rates and RBF policy |
| `institutional_tests.cpp` | Institutional features (RBAC, audit, policy) |
| `lightning_tests.cpp` | Lightning Network protocol |
| `qt_tests.cpp` | Qt GUI tests (when Qt enabled) |

---

## Test Suites by Module

### Cryptography (`crypto_tests.cpp`)

**Test Suites**:
- `crypto_tests` - Initialization, version checks
- `dilithium5_tests` - ML-DSA-87 signature generation/verification
- `kyber1024_tests` - ML-KEM-1024 key encapsulation
- `sha3_tests` - SHA3-256/512 hashing
- `chacha20poly1305_tests` - Authenticated encryption
- `rng_tests` - Random number generation
- `integration_tests` - Cross-component crypto tests
- `security_tests` - Crypto security edge cases

**Run**:
```bash
./bin/test_intcoin --run_test=crypto_tests
./bin/test_intcoin --run_test=crypto_tests/dilithium5_tests
```

---

### Network (`net_tests.cpp`)

**Test Suites**:
- `protocol_tests` - Message types and serialization
- `netaddress_tests` - IP address handling
- `netmessage_tests` - P2P message encoding
- `netparams_tests` - Network parameters
- `banman_tests` - Ban management
- `transport_tests` - V2 transport (Kyber + ChaCha20)
- `peer_tests` - Peer state management
- `connman_tests` - Connection manager
- `natpmp_tests` - NAT-PMP port mapping
- `pcp_tests` - PCP port mapping
- `peerscore_tests` - Peer scoring
- `dnsseeds_tests` - DNS seed lookup
- `netgroup_tests` - Network grouping
- `addrman_tests` - Address manager
- `selfconn_tests` - Self-connection detection
- `handshake_tests` - V2 handshake protocol
- `asmap_tests` - Autonomous System mapping
- `netbase_tests` - Network base utilities
- `net_permissions_tests` - Whitelist permissions
- `addrdb_tests` - Address database persistence
- `bloom_filter_tests` - BIP37 bloom filters
- `peer_eviction_tests` - Peer eviction logic
- `net_security_tests` - Network security hardening

**Run**:
```bash
./bin/test_intcoin --run_test=net_tests
./bin/test_intcoin --run_test=transport_tests
./bin/test_intcoin --run_test=handshake_tests
```

---

### Wallet (`wallet_tests.cpp`)

**Test Suites**:
- `ckey_tests` - CKey (Dilithium5 keys)
- `cpubkey_tests` - CPubKey handling
- `hdwallet_tests` - HD key derivation
- `destination_tests` - Address destinations
- `walletdb_tests` - Wallet database
- `txbuilder_tests` - Transaction building
- `extkey_tests` - Extended keys (ixprv/ixpub)
- `wallet_security_tests` - Security edge cases
- `wallet_fees_tests` - Fee calculation
- `coincontrol_tests` - UTXO selection control
- `coinselection_tests` - Coin selection algorithms
- `hdchain_tests` - HD derivation paths
- `descriptor_tests` - Output descriptors
- `bsms_tests` - Multisig setup (BSMS)

**Run**:
```bash
./bin/test_intcoin --run_test=wallet_tests
./bin/test_intcoin --run_test=hdwallet_tests
./bin/test_intcoin --run_test=coinselection_tests
```

---

### Consensus (`consensus_tests.cpp`)

**Test Suites**:
- `amount_tests` - Amount handling and overflow
- `consensus_params_tests` - Consensus parameters
- `tx_validation_tests` - Transaction validation
- `block_validation_tests` - Block validation
- `difficulty_tests` - Difficulty adjustment
- `validation_state_tests` - Validation state machine
- `consensus_integration_tests` - Integration tests
- `critical_consensus_tests` - Critical validation paths
- `versionbits_warning_tests` - BIP9 warnings
- `consensus_security_tests` - Security edge cases

**Run**:
```bash
./bin/test_intcoin --run_test=consensus_tests
./bin/test_intcoin --run_test=difficulty_tests
```

---

### Mempool (`mempool_tests.cpp`)

**Test Suites**:
- `basic_tests` - Basic mempool operations
- `fee_sorting_tests` - Fee-based sorting
- `ancestor_tests` - Ancestor/descendant tracking
- `rbf_tests` - Replace-by-fee
- `block_tests` - Block template selection
- `stats_tests` - Mempool statistics
- `limits_tests` - Size and count limits
- `fee_estimation_tests` - Fee estimation
- `persistence_tests` - Mempool persistence
- `cluster_tests` - Transaction clusters
- `cpfp_tests` - Child-pays-for-parent

**Run**:
```bash
./bin/test_intcoin --run_test=mempool_tests
./bin/test_intcoin --run_test=rbf_tests
./bin/test_intcoin --run_test=cluster_tests
```

---

### Storage (`storage_tests.cpp`)

**Test Suites**:
- `db_tests` - Database operations
- `blockstore_tests` - Block storage
- `utxo_tests` - UTXO set management
- `chainstate_tests` - Chain state
- `assumeutxo_tests` - AssumeUTXO snapshots
- `undo_data_tests` - Undo data checksums
- `reorg_tests` - Chain reorganization
- `storage_security_tests` - Security tests
- `storage_enhancement_tests` - Enhanced features

**Run**:
```bash
./bin/test_intcoin --run_test=storage_tests
./bin/test_intcoin --run_test=utxo_tests
```

---

### Synchronization (`sync_tests.cpp`)

**Test Suites**:
- `ibd_tests` - Initial Block Download
- `headerchain_tests` - Header chain sync
- `syncman_tests` - Sync manager
- `orphanpool_tests` - Orphan block pool
- `staletip_tests` - Stale tip detection
- `headerspresync_tests` - Headers presync (DoS protection)
- `compactblock_tests` - Compact block relay
- `peer_sync_scoring_tests` - Peer performance scoring
- `sync_checkpoint_tests` - Checkpoint integration
- `ibd_optimizations_tests` - IBD performance

**Run**:
```bash
./bin/test_intcoin --run_test=sync_tests
./bin/test_intcoin --run_test=ibd_tests
./bin/test_intcoin --run_test=compactblock_tests
```

---

### Mining (`mining_tests.cpp`)

**Test Suites**:
- `coinbase_tests` - Coinbase transaction creation
- `block_template_tests` - Block template generation
- `mining_result_tests` - Mining results
- `template_generator_tests` - Template generation
- `miner_tests` - Mining operations
- `consensus_subsidy_tests` - Block subsidy
- `rpc_rate_limiter_tests` - RPC rate limiting
- `mining_security_tests` - Security tests

**Run**:
```bash
./bin/test_intcoin --run_test=mining_tests
./bin/test_intcoin --run_test=block_template_tests
```

---

### Other Test Files

| Test File | Key Suites |
|-----------|------------|
| `pow_tests.cpp` | `pow_tests` - PoW validation |
| `merkle_tests.cpp` | `merkle_tests` - Merkle tree |
| `script_tests.cpp` | Script interpreter, opcodes |
| `primitives_tests.cpp` | Serialization, TX, blocks |
| `policy_tests.cpp` | `feerate_tests`, `rbf_tests` |
| `pst_tests.cpp` | `pst_tests` - Partially signed TX |
| `lightning_tests.cpp` | Lightning Network protocol |
| `fork_tests.cpp` | `fork_tests` - Fork protection |
| `explorer_tests.cpp` | `explorer_tests` - Block explorer |
| `blockfilter_tests.cpp` | `blockfilter_tests` - BIP 157/158 |
| `security_tests.cpp` | General security hardening |
| `util_tests.cpp` | `logging_tests`, `checkqueue_tests` |
| `qt_tests.cpp` | GUI tests (Qt required) |

---

## Functional Tests

Functional tests are Python-based integration tests in `test/functional/` that exercise the node through its RPC interface:

| Test | Description |
|------|-------------|
| `rpc_blockchain.py` | Blockchain RPC commands |
| `rpc_wallet.py` | Wallet RPC commands |
| `rpc_misc.py` | Miscellaneous RPC commands |
| `p2p_connection.py` | P2P connection handling |
| `p2p_relay.py` | P2P transaction relay |
| `mempool_basic.py` | Mempool operations |
| `mining_basic.py` | Mining operations |
| `soak_test.py` | Long-running stability soak test |
| `stress_test.py` | High-load stress test |

### Running Functional Tests

```bash
# Run all functional tests
python3 test/functional/test_runner.py

# Run a specific test
python3 test/functional/rpc_blockchain.py
```

The test framework is in `test/functional/test_framework/` and provides base classes and utilities for writing functional tests.

---

## Fuzz Testing

Fuzz targets are in `src/test/fuzz/`:

| Target | Description |
|--------|-------------|
| `fuzz.cpp` | Core fuzz test infrastructure |
| `fuzz_deserialize.cpp` | Deserialization fuzzing |
| `fuzz_signature.cpp` | Signature verification fuzzing |
| `addrman.cpp` | Address manager fuzzing |
| `block_deserialize.cpp` | Block deserialization fuzzing |
| `coins.cpp` | Coins/UTXO fuzzing |
| `fee_estimation.cpp` | Fee estimation fuzzing |
| `mempool_accept.cpp` | Mempool acceptance fuzzing |
| `net_address.cpp` | Network address fuzzing |
| `p2p_messages.cpp` | P2P message fuzzing |
| `rpc.cpp` | RPC request fuzzing |
| `script.cpp` | Script evaluation fuzzing |
| `transaction.cpp` | Transaction fuzzing |

### Building Fuzz Targets

```bash
cmake .. -DBUILD_FUZZ=ON -DCMAKE_CXX_FLAGS="-fsanitize=fuzzer,address"
cmake --build .
```

### Running Fuzz Tests

```bash
# Run deserialize fuzzer
./bin/fuzz_deserialize corpus/deserialize/

# Run signature fuzzer
./bin/fuzz_signature corpus/signature/
```

---

## Writing Tests

### Test Template (Boost.Test)

```cpp
// src/test/new_feature_tests.cpp
#include <boost/test/unit_test.hpp>
#include <new_feature.h>

BOOST_AUTO_TEST_SUITE(new_feature_tests)

BOOST_AUTO_TEST_CASE(basic_functionality)
{
    // Setup
    auto feature = CreateFeature();

    // Execute
    auto result = feature.DoSomething();

    // Verify
    BOOST_CHECK(result.IsOk());
    BOOST_CHECK_EQUAL(result.value, expected_value);
}

BOOST_AUTO_TEST_CASE(error_handling)
{
    auto feature = CreateFeature();

    // Test error case
    BOOST_CHECK_THROW(feature.InvalidOperation(), std::runtime_error);
}

BOOST_AUTO_TEST_SUITE_END()
```

### Add Test to CMakeLists.txt

```cmake
# In src/test/CMakeLists.txt, add to TEST_SOURCES:
set(TEST_SOURCES
    # ... existing tests ...
    new_feature_tests.cpp
)
```

### Best Practices

- Use `BOOST_AUTO_TEST_SUITE` to group related tests
- Use `BOOST_CHECK` for non-fatal assertions
- Use `BOOST_REQUIRE` for fatal assertions
- Use fixtures for shared setup/teardown
- Clean up test resources (temp files, etc.)
- Test both success and error paths

---

## Debugging Tests

### Run with Debugger

```bash
# GDB
gdb --args ./bin/test_intcoin --run_test=wallet_tests

# LLDB
lldb ./bin/test_intcoin -- --run_test=wallet_tests
```

### AddressSanitizer (ASan)

```bash
cmake .. -DCMAKE_BUILD_TYPE=Debug -DENABLE_SANITIZERS=ON -DSANITIZER_TYPE=address
cmake --build .
ASAN_OPTIONS=detect_leaks=1 ./bin/test_intcoin
```

### ThreadSanitizer (TSan)

```bash
cmake .. -DCMAKE_BUILD_TYPE=Debug -DENABLE_SANITIZERS=ON -DSANITIZER_TYPE=thread
cmake --build .
TSAN_OPTIONS=halt_on_error=0 ./bin/test_intcoin --run_test=net_tests
```

### UndefinedBehaviorSanitizer (UBSan)

```bash
cmake .. -DCMAKE_BUILD_TYPE=Debug -DENABLE_SANITIZERS=ON -DSANITIZER_TYPE=undefined
cmake --build .
UBSAN_OPTIONS=print_stacktrace=1 ./bin/test_intcoin
```

---

## Continuous Integration

### GitHub Actions

```yaml
test:
  runs-on: ubuntu-latest
  steps:
    - uses: actions/checkout@v4
    - name: Build
      run: |
        cmake -B build -DBUILD_TESTS=ON
        cmake --build build
    - name: Test
      run: ctest --test-dir build -V
```

### Pre-commit Hook

```bash
#!/bin/bash
# .git/hooks/pre-commit
cd build && ctest --output-on-failure || exit 1
```

---

## See Also

- [Building from Source](BUILDING.md)
- [Contributing Guidelines](../CONTRIBUTING.md)
- [Architecture Overview](ARCHITECTURE.md)
