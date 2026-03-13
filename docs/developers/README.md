# INTcoin Developer Documentation

## Architecture Overview

INTcoin is a modular cryptocurrency implementation using post-quantum cryptography.

### Layer Architecture

```
┌─────────────────────────────────────────────────────────────────┐
│                        APPLICATION LAYER                        │
│                    (Wallet, GUI, RPC, Miner)                    │
└───────────────────────────┬─────────────────────────────────────┘
                            │
┌───────────────────────────▼─────────────────────────────────────┐
│                        PROTOCOL LAYER                           │
│                  (P2P, Mempool, Validation)                     │
└───────────────────────────┬─────────────────────────────────────┘
                            │
┌───────────────────────────▼─────────────────────────────────────┐
│                        CONSENSUS LAYER                          │
│              (RandomX PoW, Digishield, Scripts)                 │
└───────────────────────────┬─────────────────────────────────────┘
                            │
┌───────────────────────────▼─────────────────────────────────────┐
│                     CRYPTOGRAPHIC LAYER                         │
│           (Dilithium5, Kyber1024, SHA3-256, ChaCha20)          │
└─────────────────────────────────────────────────────────────────┘
```

## Cryptographic Primitives

INTcoin uses exclusively post-quantum algorithms:

| Component | Algorithm | Security Level |
|-----------|-----------|----------------|
| Signatures | ML-DSA-87 (Dilithium5) | NIST Level 5 (128-bit PQ) |
| Key Exchange | Kyber1024 | NIST Level 5 (128-bit PQ) |
| Hashing | SHA3-256 | 128-bit collision resistance |
| AEAD | ChaCha20-Poly1305 | 256-bit key |

### Key Sizes

```cpp
// ML-DSA-87 (formerly Dilithium5)
constexpr size_t DILITHIUM5_PUBKEY_SIZE = 2592;
constexpr size_t DILITHIUM5_SECRETKEY_SIZE = 4896;
constexpr size_t DILITHIUM5_SIGNATURE_SIZE = 4627;

// Kyber1024
constexpr size_t KYBER1024_PUBKEY_SIZE = 1568;
constexpr size_t KYBER1024_SECRETKEY_SIZE = 3168;
constexpr size_t KYBER1024_CIPHERTEXT_SIZE = 1568;
constexpr size_t KYBER1024_SHARED_SECRET_SIZE = 32;
```

## Building from Source

### Prerequisites

- C++20 compiler (GCC 11+, Clang 14+, MSVC 2022)
- CMake 3.20+
- liboqs 0.15.0+
- Boost 1.75+
- Qt 6.2+ (for GUI)

### Build Steps

```bash
# Install dependencies
./contrib/install-deps.sh

# Configure
cmake -B build -DCMAKE_BUILD_TYPE=Release

# Build
cmake --build build -j$(nproc)

# Run tests
ctest --test-dir build

# Install
cmake --install build
```

### Build Options

| Option | Default | Description |
|--------|---------|-------------|
| `-DBUILD_GUI=ON` | ON | Build Qt GUI |
| `-DBUILD_TESTS=ON` | ON | Build unit tests |
| `-DBUILD_MINER=ON` | ON | Build standalone miner |
| `-DENABLE_WALLET=ON` | ON | Enable wallet functionality |

## Project Structure

```
src/
├── crypto/                 # Cryptographic layer
│   ├── interface/          # Abstract interfaces
│   │   ├── signature.h     # ISignatureScheme
│   │   ├── kem.h           # IKeyEncapsulation
│   │   ├── hash.h          # IHashFunction, IHMAC, IHKDF
│   │   ├── aead.h          # IAEAD, IForwardSecretAEAD
│   │   ├── random.h        # RNG functions
│   │   └── types.h         # Common types
│   ├── impl/               # Implementations
│   │   ├── dilithium5/     # Dilithium5 signature
│   │   ├── kyber1024/      # Kyber1024 KEM
│   │   ├── sha3/           # SHA3-256, HMAC, HKDF
│   │   └── chacha20poly1305/
│   ├── crypto.h            # Main include
│   └── engine.cpp          # Runtime initialization
│
├── primitives/             # Core data structures
│   ├── transaction.h       # CTransaction, CTxIn, CTxOut
│   └── block.h             # CBlock, CBlockHeader
│
├── script/                 # Script engine
│   ├── script.h            # Opcodes, CScript, TxoutType
│   ├── interpreter.h/cpp   # EvalScript, VerifyScript, CScriptNum
│   └── sign.h/cpp          # SigningProvider, transaction signing
│
├── consensus/              # Consensus rules
│   └── params.h            # Consensus parameters
│
├── pow/                    # Proof-of-work
│   ├── randomx/            # RandomX implementation
│   └── digishield/         # Difficulty adjustment
│
├── net/                    # P2P networking
│   ├── net.cpp             # Connection management
│   └── v2transport.cpp     # Encrypted transport
│
├── wallet/                 # Wallet functionality
│   ├── wallet.cpp          # CWallet
│   └── scriptpubkeyman.cpp # Key management
│
└── qt/                     # GUI application
```

## Using the Crypto Layer

### Initialization

```cpp
#include <crypto/crypto.h>

int main() {
    // Initialize crypto subsystem (required once)
    crypto::Initialize();

    // ... use crypto functions ...

    // Cleanup
    crypto::Shutdown();
}
```

### Signing Transactions

```cpp
#include <crypto/crypto.h>

void SignTransaction(CMutableTransaction& tx, const CKey& key) {
    auto& sig_scheme = crypto::GetSignatureScheme();

    // Hash the transaction
    auto hasher = crypto::GetHasher();
    hasher->Update(tx.Serialize());
    auto hash = hasher->Finalize();

    // Sign
    crypto::SignatureBytes signature;
    auto err = sig_scheme.Sign(
        crypto::ByteSpan{key.data(), key.size()},
        crypto::ByteSpan{hash.data(), hash.size()},
        signature
    );

    if (err != crypto::CryptoError::OK) {
        throw std::runtime_error(crypto::CryptoErrorString(err));
    }

    // Add to witness
    tx.vin[0].scriptWitness.stack.push_back(signature);
}
```

### V2 Transport Handshake

```cpp
#include <crypto/crypto.h>

class V2Handshake {
    crypto::SecretKeyBytes m_our_sk;
    crypto::PublicKeyBytes m_our_pk;
    crypto::SharedSecretBytes m_shared_secret;

public:
    void Initialize() {
        auto& kem = crypto::GetKEM();
        kem.GenerateKeyPair(m_our_sk, m_our_pk);
    }

    const crypto::PublicKeyBytes& GetPublicKey() const {
        return m_our_pk;
    }

    void ProcessPeerKey(crypto::ByteSpan peer_pk) {
        auto& kem = crypto::GetKEM();

        crypto::CiphertextBytes ciphertext;
        kem.Encapsulate(peer_pk, ciphertext, m_shared_secret);

        // Send ciphertext to peer...
    }

    void ProcessPeerCiphertext(crypto::ByteSpan peer_ct) {
        auto& kem = crypto::GetKEM();
        kem.Decapsulate(m_our_sk, peer_ct, m_shared_secret);
    }
};
```

### Hashing

```cpp
#include <crypto/crypto.h>

// One-shot hash
auto hash = crypto::Hash256(data);

// Streaming hash
auto hasher = crypto::GetHasher();
hasher->Init();
hasher->Update(chunk1);
hasher->Update(chunk2);
auto result = hasher->Finalize();

// Address hash (20 bytes)
auto addr_hash = crypto::Hash160(pubkey_bytes);
```

### AEAD Encryption

```cpp
#include <crypto/crypto.h>

void EncryptMessage(
    crypto::ByteSpan key,
    crypto::ByteSpan nonce,
    crypto::ByteSpan plaintext,
    std::vector<uint8_t>& output
) {
    auto aead = crypto::GetAEAD();

    output.resize(plaintext.size() + aead->TagSize());

    aead->Encrypt(
        key, nonce,
        crypto::ByteSpan{},  // No AAD
        plaintext,
        crypto::MutableByteSpan{output.data(), output.size()}
    );
}
```

## Using the Script Engine

### Creating Standard Scripts

```cpp
#include <script/sign.h>

// P2PK (Pay to Public Key)
std::vector<uint8_t> pubkey = ...;  // 2592-byte ML-DSA-87 pubkey
CScript p2pk = GetP2PKScript(pubkey);

// P2PKH (Pay to Public Key Hash)
auto pkHash = crypto::Hash160(crypto::ByteSpan{pubkey.data(), pubkey.size()});
std::vector<uint8_t> pkHashVec(pkHash.begin(), pkHash.end());
CScript p2pkh = GetP2PKHScript(pkHashVec);

// OP_RETURN data carrier
std::vector<uint8_t> data = {...};
CScript nullData = GetNullDataScript(data);
```

### Signing Transactions

```cpp
#include <script/sign.h>
#include <crypto/crypto.h>

// Generate key pair
auto& sig_scheme = crypto::GetSignatureScheme();
crypto::SecretKeyBytes sk;
crypto::PublicKeyBytes pk;
sig_scheme.GenerateKeyPair(sk, pk);

// Set up signing provider
BasicSigningProvider provider;
provider.AddKey(pk, sk);

// Create and sign transaction
CMutableTransaction mtx;
mtx.vin.emplace_back(prevTxHash, 0);
mtx.vout.emplace_back(amount, scriptPubKey);

std::vector<CTxOut> prevOutputs = {...};
SignTransaction(provider, mtx, prevOutputs, SIGHASH_ALL);
```

### Verifying Scripts

```cpp
#include <script/interpreter.h>

// Set up signature checker
TransactionSignatureChecker checker(&tx, nIn, amount);

// Verify
ScriptError err;
bool valid = VerifyScript(
    scriptSig,
    scriptPubKey,
    SCRIPT_VERIFY_STANDARD,
    checker,
    &err
);

if (!valid) {
    std::cerr << "Script error: " << ScriptErrorString(err) << "\n";
}
```

### Computing Signature Hashes

```cpp
#include <script/interpreter.h>

CScript scriptCode = ...;  // Script being signed
uint256 sighash = SignatureHash(
    scriptCode,
    tx,
    nIn,              // Input index
    SIGHASH_ALL,      // Hash type
    amount            // Input value
);
```

## Testing

### Running Unit Tests

```bash
# All tests
ctest --test-dir build

# Specific test suite
./build/bin/test_intcoin --run_test=crypto_tests

# With verbose output
./build/bin/test_intcoin --log_level=all
```

### Writing Tests

```cpp
#include <boost/test/unit_test.hpp>
#include <crypto/crypto.h>

BOOST_AUTO_TEST_SUITE(crypto_tests)

BOOST_AUTO_TEST_CASE(dilithium5_sign_verify) {
    crypto::Initialize();

    auto& sig = crypto::GetSignatureScheme();

    crypto::SecretKeyBytes sk;
    crypto::PublicKeyBytes pk;
    sig.GenerateKeyPair(sk, pk);

    std::vector<uint8_t> message = {1, 2, 3, 4, 5};
    crypto::SignatureBytes signature;

    auto err = sig.Sign(sk, message, signature);
    BOOST_CHECK(err == crypto::CryptoError::OK);

    err = sig.Verify(pk, message, signature);
    BOOST_CHECK(err == crypto::CryptoError::OK);
}

BOOST_AUTO_TEST_SUITE_END()
```

## Contributing

1. Fork the repository
2. Create a feature branch
3. Write tests for new functionality
4. Ensure all tests pass
5. Submit a pull request

See [CONTRIBUTING.md](../../CONTRIBUTING.md) for detailed guidelines.
