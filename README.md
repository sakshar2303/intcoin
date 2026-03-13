# INTcoin

Post-quantum cryptocurrency using ML-DSA-87 signatures, Kyber1024 key exchange, SHA3-256 hashing, and RandomX proof-of-work.

## Features

- **Post-Quantum Security**: ML-DSA-87 (NIST Level 5) signatures
- **Secure Key Exchange**: Kyber1024 for P2P encryption
- **Modern Hashing**: SHA3-256 (Keccak)
- **ASIC-Resistant Mining**: RandomX CPU mining
- **Encrypted P2P**: V2 transport with forward secrecy

## Building

### Prerequisites

- C++20 compiler (GCC 11+, Clang 14+, MSVC 2022)
- CMake 3.20+
- liboqs 0.15.0+
- Boost 1.75+

### Install Dependencies

```bash
./contrib/install-deps.sh
```

### Build

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)
```

### Run Tests

```bash
ctest --test-dir build
```

## Project Structure

```
src/
├── crypto/                 # Layer 1: Cryptographic primitives
│   ├── interface/          # Abstract interfaces
│   └── impl/               # Implementations (ML-DSA-87, Kyber1024, SHA3, ChaCha20)
├── primitives/             # Layer 2: Core data structures
│   ├── uint256.h           # Fixed-size hash types
│   ├── transaction.h       # Transaction types (CTxIn, CTxOut, CTransaction)
│   └── block.h             # Block types (CBlockHeader, CBlock)
├── util/                   # Serialization utilities
├── script/                 # Script opcodes and parsing
├── test/                   # Unit tests
docs/
├── users/                  # User documentation
├── developers/             # Developer documentation
└── api/                    # API reference
```

## Documentation

- [User Guide](docs/users/README.md)
- [Mining Guide](docs/users/mining.md)
- [Developer Guide](docs/developers/README.md)
- [Crypto API](docs/api/crypto-api.md)
- [Script API](docs/api/script-api.md)

## Resources

- Website: [international-coin.org](https://international-coin.org)
- Discord: [discord.gg/Y7dX4Ps2Ha](https://discord.gg/Y7dX4Ps2Ha)
- GitHub: [github.com/INT-devs/intcoin](https://github.com/INT-devs/intcoin)

## License

MIT License - see [COPYING](COPYING)
