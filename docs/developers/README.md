# INTcoin Developer Documentation

Quick reference for developers contributing to INTcoin.

## Quick Start

```bash
# Clone and build
git clone https://github.com/INT-devs/intcoin.git
cd intcoin

# Build dependencies (~20-40 min first time)
cd depends && make -j$(nproc) && cd ..

# Configure and build
cmake -B build --toolchain depends/$(depends/config.guess)/toolchain.cmake
cmake --build build -j$(nproc)

# Run tests
./build/bin/test_intcoin

# Run specific test suite
./build/bin/test_intcoin --run_test=wallet_tests
```

## Architecture Overview

```
┌─────────────────────────────────────────────────────────────────┐
│                        APPLICATION LAYER                        │
│                    (Qt Wallet, CLI, RPC, Miner)                 │
└───────────────────────────┬─────────────────────────────────────┘
                            │
┌───────────────────────────▼─────────────────────────────────────┐
│                         NODE LAYER                              │
│              (NetProcessing, Mempool, BlockSync)                │
└───────────────────────────┬─────────────────────────────────────┘
                            │
┌───────────────────────────▼─────────────────────────────────────┐
│                        CONSENSUS LAYER                          │
│              (Validation, RandomX PoW, Scripts)                 │
└───────────────────────────┬─────────────────────────────────────┘
                            │
┌───────────────────────────▼─────────────────────────────────────┐
│                     CRYPTOGRAPHIC LAYER                         │
│           (Dilithium5, Kyber1024, SHA3-256, ChaCha20)          │
└─────────────────────────────────────────────────────────────────┘
```

## Key Constants

```cpp
// Monetary
constexpr int64_t COIN = 10000;              // 4 decimal places
constexpr int64_t MAX_MONEY = 2210000000000000000LL;  // 221 trillion INT

// Network
constexpr uint16_t MAINNET_PORT = 2210;
constexpr uint16_t TESTNET_PORT = 12210;
constexpr uint32_t PROTOCOL_VERSION = 70003;

// Cryptographic sizes (ML-DSA-87 / Dilithium5)
constexpr size_t PUBKEY_SIZE = 2592;
constexpr size_t SECRETKEY_SIZE = 4896;
constexpr size_t SIGNATURE_SIZE = 4627;

// Kyber1024
constexpr size_t KYBER_PUBKEY_SIZE = 1568;
constexpr size_t KYBER_CIPHERTEXT_SIZE = 1568;
```

## Project Structure

```
src/
├── crypto/          # Post-quantum cryptography (liboqs wrappers)
├── primitives/      # Core types: uint256, CTransaction, CBlock
├── script/          # Script interpreter (OP_CHECKSIG_DILITHIUM)
├── consensus/       # Validation rules, difficulty adjustment
├── pow/             # RandomX proof-of-work
├── mempool/         # Transaction memory pool
├── net/             # P2P networking, V2 transport
├── storage/         # LevelDB persistence (blocks, UTXO, chainstate)
├── wallet/          # HD wallet, key management
├── rpc/             # JSON-RPC server
├── node/            # Full node integration
├── sync/            # Block synchronization
├── mining/          # Block template generation
├── pst/             # Partially Signed Transactions
├── qt/              # Qt GUI wallet
└── test/            # Unit tests
```

## Common Development Tasks

### Adding a New RPC Command

1. Declare in `src/rpc/server.h`:
```cpp
UniValue mycommand(const JSONRPCRequest& request);
```

2. Implement in appropriate `src/rpc/*.cpp`:
```cpp
UniValue mycommand(const JSONRPCRequest& request) {
    RPCHelpMan{"mycommand",
        "Description here",
        {/* args */},
        RPCResult{RPCResult::Type::OBJ, "", "", {/* fields */}},
        RPCExamples{"intcoin-cli mycommand"},
    }.Check(request);

    // Implementation
    return result;
}
```

3. Register in `src/rpc/register.h`

### Adding a New Consensus Rule

1. Define validation in `src/consensus/validation.cpp`
2. Add to `CheckTransaction()` or `ContextualCheckBlock()`
3. Add test cases in `src/test/consensus_tests.cpp`
4. Document in `docs/CONSENSUS.md`

### Adding a P2P Message

1. Define message in `src/net/protocol.h`:
```cpp
static constexpr const char* MSG_MYTYPE = "mytype";
```

2. Handle in `src/node/netprocessing.cpp`:
```cpp
void ProcessMessage(CNode& peer, const std::string& msg_type, DataStream& vRecv) {
    if (msg_type == MSG_MYTYPE) {
        // Handle message
    }
}
```

### Working with Transactions

```cpp
#include <primitives/transaction.h>

// Create transaction
CMutableTransaction mtx;
mtx.vin.emplace_back(COutPoint(prevTxid, 0), CScript());
mtx.vout.emplace_back(amount, scriptPubKey);

// Sign (requires wallet)
wallet::CKey key;
uint256 sighash = SignatureHash(scriptCode, mtx, 0, SIGHASH_ALL, amount);
std::vector<uint8_t> sig = key.Sign(sighash);

// Finalize
CTransaction tx(mtx);
```

### Working with Keys

```cpp
#include <wallet/key.h>

// Generate new key pair
wallet::CKey key;
key.MakeNewKey();

// Get public key
wallet::CPubKey pubkey = key.GetPubKey();

// Sign message
std::vector<uint8_t> sig = key.Sign(hash);

// Verify signature
bool valid = pubkey.Verify(hash, sig);
```

## Testing

### Unit Tests

```bash
# Run all tests
./build/bin/test_intcoin

# Run specific suite
./build/bin/test_intcoin --run_test=crypto_tests

# Run with verbose output
./build/bin/test_intcoin --log_level=all
```

### Test Labels

```bash
# Run by label
ctest -L wallet
ctest -L crypto
ctest -L consensus
```

### Writing Tests

```cpp
#include <boost/test/unit_test.hpp>

BOOST_AUTO_TEST_SUITE(my_tests)

BOOST_AUTO_TEST_CASE(test_something) {
    // Arrange
    int expected = 42;

    // Act
    int result = MyFunction();

    // Assert
    BOOST_CHECK_EQUAL(result, expected);
}

BOOST_AUTO_TEST_SUITE_END()
```

## Code Style

- **Naming**: `CamelCase` for types, `snake_case` for variables/functions
- **Prefixes**: `m_` for members, `g_` for globals, `s_` for statics
- **Includes**: Project headers first, then system headers
- **Const**: Use `const` and `constexpr` wherever possible
- **Smart pointers**: Prefer `unique_ptr`, use `shared_ptr` sparingly

See [CODE_STYLE.md](../CODE_STYLE.md) for complete guidelines.

## Debugging

### Logging

```cpp
#include <util/logging.h>

LogPrintf("Message with value: %d\n", value);
LogPrint(BCLog::NET, "Network message: %s\n", msg);
```

### Debug Categories

```bash
./intcoind -debug=net      # Network messages
./intcoind -debug=mempool  # Mempool operations
./intcoind -debug=rpc      # RPC calls
./intcoind -debug=1        # All debug output
```

### GDB

```bash
# Debug daemon
gdb --args ./build/bin/intcoind -regtest -debug=1

# Debug tests
gdb --args ./build/bin/test_intcoin --run_test=specific_test
```

## Documentation Index

### Core Documentation

| Document | Description |
|----------|-------------|
| [ARCHITECTURE.md](../ARCHITECTURE.md) | System architecture deep dive |
| [CONSENSUS.md](../CONSENSUS.md) | Consensus rules and validation |
| [CRYPTOGRAPHY.md](../CRYPTOGRAPHY.md) | Post-quantum crypto details |
| [P2P_NETWORK.md](../P2P_NETWORK.md) | P2P protocol specification |
| [WALLET.md](../WALLET.md) | Wallet implementation |
| [STORAGE.md](../STORAGE.md) | Database and persistence |
| [MEMPOOL.md](../MEMPOOL.md) | Transaction pool |
| [MINING.md](../MINING.md) | Mining and block assembly |

### Development Guides

| Document | Description |
|----------|-------------|
| [BUILDING.md](../BUILDING.md) | Build instructions |
| [TESTING.md](../TESTING.md) | Testing guide |
| [CODE_STYLE.md](../CODE_STYLE.md) | Coding standards |
| [RPC.md](../RPC.md) | RPC command reference |
| [LOGGING.md](../LOGGING.md) | Logging system |

### Security

| Document | Description |
|----------|-------------|
| [SECURITY.md](../SECURITY.md) | Security overview |
| [P2P_SECURITY.md](../P2P_SECURITY.md) | Network security |
| [STORAGE_SECURITY.md](../STORAGE_SECURITY.md) | Storage security |

### Specifications

| Document | Description |
|----------|-------------|
| [IIP Index](../iip/README.md) | INTcoin Improvement Proposals |
| [ADDRESS_ENCODING.md](../ADDRESS_ENCODING.md) | Address format (Bech32) |

## API Reference

See [api/](../api/) for detailed API documentation:

- [crypto-api.md](../api/crypto-api.md) - Cryptographic functions
- [network-api.md](../api/network-api.md) - P2P networking
- [consensus-api.md](../api/consensus-api.md) - Consensus validation
- [script-api.md](../api/script-api.md) - Script interpreter

## Getting Help

- **GitHub Issues**: https://github.com/INT-devs/intcoin/issues
- **Discord**: https://discord.gg/Y7dX4Ps2Ha
- **Security Issues**: security@international-coin.org
