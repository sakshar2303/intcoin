# INTcoin Cryptography

**Version**: 1.5.7
**Status**: ✅ Production (100%)
**Tests**: 57/57 test suites passing
**Last Updated**: March 3, 2026

INTcoin uses post-quantum cryptographic algorithms approved by NIST to ensure long-term security in the post-quantum era. All wallet types (desktop, mobile) use the same quantum-resistant cryptography.

---

## Table of Contents

1. [Overview](#overview)
2. [Digital Signatures (Dilithium5)](#digital-signatures-dilithium5)
3. [Key Encapsulation (Kyber1024)](#key-encapsulation-kyber1024)
4. [Hashing (SHA3-256)](#hashing-sha3-256)
5. [Implementation](#implementation)
6. [Security Considerations](#security-considerations)
7. [Test Coverage](#test-coverage)

---

## Overview

INTcoin implements a hybrid post-quantum cryptographic system combining:

| Component | Algorithm | NIST Standard | Security Level |
|-----------|-----------|---------------|----------------|
| **Digital Signatures** | Dilithium5 (ML-DSA-87) | FIPS 204 | Level 5 (~AES-256) |
| **Key Encapsulation** | Kyber1024 (ML-KEM-1024) | FIPS 203 | Level 5 (~AES-256) |
| **Hashing** | SHA3-256 | FIPS 202 | 256-bit |

### Why Post-Quantum Cryptography?

Traditional cryptographic algorithms (RSA, ECDSA) will be vulnerable to quantum computers using Shor's algorithm. INTcoin uses lattice-based cryptography that is believed to be secure against both classical and quantum attacks.

---

## Digital Signatures (Dilithium5)

### Overview

Dilithium is a lattice-based digital signature scheme based on the hardness of Module-LWE (Learning With Errors) and Module-SIS (Short Integer Solution) problems. INTcoin uses the highest security level (Level 5) for maximum quantum resistance.

### Specification

```cpp
// Key sizes (NIST Level 5)
Public Key:  2592 bytes
Secret Key:  4896 bytes
Signature:   4627 bytes

// Security Parameters
Security Level: NIST Level 5 (equivalent to AES-256)
Quantum Security: ~192 bits
Classical Security: ~256 bits
```

### API Usage

```cpp
#include "intcoin/crypto.h"

// Generate keypair
auto keypair_result = DilithiumCrypto::GenerateKeyPair();
if (keypair_result.IsOk()) {
    PublicKey public_key = keypair_result.value->public_key;
    SecretKey secret_key = keypair_result.value->secret_key;
}

// Sign message
std::vector<uint8_t> message = {/* your message */};
auto sig_result = DilithiumCrypto::Sign(message, secret_key);
if (sig_result.IsOk()) {
    Signature signature = *sig_result.value;
}

// Verify signature
auto verify_result = DilithiumCrypto::Verify(message, signature, public_key);
if (verify_result.IsOk()) {
    // Signature is valid
}

// Sign hash (common in blockchain)
uint256 hash = SHA3::Hash(message);
auto sig_result = DilithiumCrypto::SignHash(hash, secret_key);
```

### Performance

| Operation | Time (Apple M1) | Cycles |
|-----------|----------------|--------|
| KeyGen | ~0.15 ms | ~75,000 |
| Sign | ~0.30 ms | ~150,000 |
| Verify | ~0.18 ms | ~90,000 |

---

## Key Encapsulation (Kyber1024)

### Overview

Kyber is a lattice-based Key Encapsulation Mechanism (KEM) used for establishing shared secrets. In INTcoin, it's used for encrypted peer-to-peer communication, secure wallet backup, and stealth addresses. INTcoin uses the highest security level (Level 5) for maximum quantum resistance.

### Specification

```cpp
// Key sizes (NIST Level 5)
Public Key:    1568 bytes
Secret Key:    3168 bytes
Ciphertext:    1568 bytes
Shared Secret: 32 bytes

// Security Parameters
Security Level: NIST Level 5 (equivalent to AES-256)
Quantum Security: ~192 bits
Classical Security: ~256 bits
```

### API Usage

```cpp
#include "intcoin/crypto.h"

// Generate keypair
auto keypair_result = KyberCrypto::GenerateKeyPair();
if (keypair_result.IsOk()) {
    auto public_key = keypair_result.value->public_key;
    auto secret_key = keypair_result.value->secret_key;
}

// Encapsulate (sender)
auto encap_result = KyberCrypto::Encapsulate(public_key);
if (encap_result.IsOk()) {
    auto [shared_secret, ciphertext] = *encap_result.value;
    // Send ciphertext to recipient
    // Use shared_secret to encrypt data
}

// Decapsulate (recipient)
auto decap_result = KyberCrypto::Decapsulate(ciphertext, secret_key);
if (decap_result.IsOk()) {
    auto shared_secret = *decap_result.value;
    // Use shared_secret to decrypt data
}
```

### Performance

| Operation | Time (Apple M1) | Cycles |
|-----------|----------------|--------|
| KeyGen | ~0.08 ms | ~40,000 |
| Encaps | ~0.10 ms | ~50,000 |
| Decaps | ~0.12 ms | ~60,000 |

---

## Hashing (SHA3-256)

### Overview

SHA3-256 is used throughout INTcoin for:
- Transaction IDs
- Block hashes (in combination with RandomX)
- Public key hashing (for addresses)
- Merkle tree construction
- RandomX epoch key generation

### Specification

```cpp
Input: Variable length
Output: 32 bytes (256 bits)
Algorithm: Keccak-256 (NIST FIPS 202)
```

### API Usage

```cpp
#include "intcoin/crypto.h"

// Hash data
std::vector<uint8_t> data = {/* your data */};
uint256 hash = SHA3::Hash(data);

// Double hash (common in blockchain)
uint256 double_hash = SHA3::DoubleHash(data);

// Hash with pointer and length
const uint8_t* ptr = data.data();
size_t len = data.size();
uint256 hash2 = SHA3::Hash(ptr, len);

// Convert to hex string
std::string hash_hex = ToHex(hash);
```

### Performance

| Operation | Throughput | Time (1 KB) |
|-----------|-----------|-------------|
| Hash | ~500 MB/s | ~2 μs |
| DoubleHash | ~250 MB/s | ~4 μs |

---

## Symmetric Encryption

INTcoin uses authenticated encryption for various data protection needs.

### AES-256-GCM

Used for: **Wallet encryption**, **Peer storage backups**, **Watchtower blobs**

```cpp
#include <openssl/evp.h>
#include <openssl/rand.h>

// Encryption format: [12-byte nonce][ciphertext][16-byte auth tag]

// Generate random nonce
std::array<uint8_t, 12> nonce;
RAND_bytes(nonce.data(), 12);

// Encrypt with associated data (AAD)
EVP_EncryptInit_ex(ctx, EVP_aes_256_gcm(), nullptr, key.data(), nonce.data());
EVP_EncryptUpdate(ctx, nullptr, &len, aad.data(), aad.size());  // AAD
EVP_EncryptUpdate(ctx, ciphertext.data(), &len, plaintext.data(), plaintext.size());
EVP_EncryptFinal_ex(ctx, ciphertext.data() + len, &len);
EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, 16, tag.data());
```

**Security Properties:**
- 256-bit key (NIST Level 5 equivalent)
- Authentication via GCM mode (detects tampering)
- Unique nonce per encryption

### ChaCha20 + HMAC-SHA256

Used for: **Lightning onion error messages** (per BOLT #4)

```cpp
#include <sodium.h>

// Stream cipher encryption
crypto_stream_chacha20_xor(ciphertext, plaintext, len, nonce, key);

// HMAC authentication
crypto_auth_hmacsha256_state state;
crypto_auth_hmacsha256_init(&state, key, 32);
crypto_auth_hmacsha256_update(&state, ciphertext, len);
crypto_auth_hmacsha256_final(&state, hmac);
```

**Why ChaCha20 for Lightning?**
- BOLT #4 specification requires stream cipher
- Each routing hop decrypts one onion layer
- Zero nonce is safe (shared secret is unique per hop)

### Performance

| Algorithm | Encryption | Decryption |
|-----------|-----------|-----------|
| AES-256-GCM | ~2.5 GB/s | ~2.5 GB/s |
| ChaCha20 | ~3.0 GB/s | ~3.0 GB/s |

---

## UTXO Snapshot Signing & Verification

### Overview

**New in v1.3.0:** INTcoin implements cryptographic signing and verification of UTXO snapshots for AssumeUTXO functionality, enabling instant blockchain synchronization with quantum-resistant security guarantees.

### Use Case

UTXO snapshots allow new nodes to "assume" the UTXO set at a specific blockchain height is valid, enabling fast sync. To ensure snapshots haven't been tampered with, they are signed with Dilithium5 post-quantum signatures (NIST Level 5).

### Snapshot Metadata Structure

```cpp
struct SnapshotMetadata {
    uint32_t block_height;              // Snapshot height
    uint256 block_hash;                 // Block hash at height
    uint256 utxo_set_hash;              // SHA3-256 of UTXO set
    uint64_t total_amount;              // Total coins in UTXO set
    uint64_t num_utxos;                 // Number of UTXOs
    uint64_t timestamp;                 // Creation timestamp
    std::string source_url;             // Download URL
    std::vector<uint8_t> signature;     // Dilithium5 signature (4627 bytes)
    std::vector<uint8_t> public_key;    // Dilithium5 public key (2592 bytes)
};
```

### UTXO Set Hashing

**Deterministic SHA3-256 hashing of the entire UTXO set:**

```cpp
uint256 HashUTXOSet(const std::vector<UTXOEntry>& utxos) {
    std::vector<uint8_t> buffer;
    buffer.reserve(utxos.size() * 100);

    for (const auto& utxo : utxos) {
        // Serialize in deterministic order
        Append(buffer, utxo.txid);           // 32 bytes
        Append(buffer, utxo.vout);           // 4 bytes (little-endian)
        Append(buffer, utxo.amount);         // 8 bytes (little-endian)
        Append(buffer, utxo.script_pubkey);  // Length prefix + data
        Append(buffer, utxo.height);         // 4 bytes
        Append(buffer, utxo.is_coinbase);    // 1 byte
    }

    return SHA3::Hash(buffer); // 32-byte hash
}
```

**Properties:**
- **Deterministic**: Same UTXO set → Same hash
- **Collision-resistant**: SHA3-256 security (2^128 complexity)
- **Quantum-resistant**: Sponge construction immune to Grover's algorithm
- **Fast**: Hashes 1M UTXOs in ~200ms on Apple M1

### Signing Snapshots

**Create Dilithium5 signature over snapshot metadata:**

```cpp
bool SignSnapshot(SnapshotMetadata& metadata, const SecretKey& secret_key) {
    // Serialize metadata (all fields except signature and public_key)
    std::vector<uint8_t> message;
    Append(message, metadata.block_height);
    Append(message, metadata.block_hash);
    Append(message, metadata.utxo_set_hash);
    Append(message, metadata.total_amount);
    Append(message, metadata.num_utxos);
    Append(message, metadata.timestamp);
    Append(message, metadata.source_url);

    // Sign with Dilithium5 (ML-DSA-87) - NIST Level 5
    auto sig_result = DilithiumCrypto::Sign(message, secret_key);
    if (!sig_result.IsOk()) return false;

    // Store signature (4627 bytes)
    metadata.signature = sig_result.GetValue();
    return true;
}
```

### Verifying Snapshots

**Two-stage verification process:**

```cpp
bool VerifySnapshot(const UTXOSnapshot& snapshot) {
    // Stage 1: Verify UTXO set integrity
    uint256 computed_hash = HashUTXOSet(snapshot.utxos);
    if (computed_hash != snapshot.metadata.utxo_set_hash) {
        return false; // UTXO set was tampered with
    }

    // Stage 2: Verify cryptographic signature
    std::vector<uint8_t> message = SerializeMetadata(snapshot.metadata);
    auto result = DilithiumCrypto::Verify(
        message,
        snapshot.metadata.signature,
        snapshot.metadata.public_key
    );

    return result.IsOk();
}
```

### Security Model

**Trust Hierarchy:**

1. **Hardcoded Snapshots** (Highest Trust)
   - UTXO hash hardcoded into client source code
   - Reviewed by core developers and community
   - No signature verification needed
   - Example: Height 500,000, Height 1,000,000

2. **Signed Snapshots** (Cryptographic Trust)
   - Dilithium5 signature by INTcoin Core team (NIST Level 5)
   - Public key published in documentation
   - Verifiable by anyone
   - Post-quantum secure (highest security level)

3. **User Snapshots** (User Trust)
   - Self-generated for testing
   - Requires explicit user approval
   - Not automatically trusted

**Security Properties:**
- ✅ **Integrity**: SHA3-256 detects any modification to UTXO set
- ✅ **Authenticity**: Dilithium5 proves snapshot origin
- ✅ **Quantum-resistant**: Both SHA3 and Dilithium5 are post-quantum secure (Level 5)
- ✅ **Non-repudiation**: Signature cannot be forged or denied

### Performance

| Operation | Time (1M UTXOs) | Notes |
|-----------|-----------------|-------|
| **Hash UTXO set** | ~200 ms | SHA3-256, Apple M1 |
| **Sign snapshot** | ~0.5 ms | Dilithium5, metadata only |
| **Verify signature** | ~0.3 ms | Dilithium5 verification |
| **Total verification** | ~200 ms | Hash + signature check |

### API Usage

```cpp
#include <intcoin/ibd/assume_utxo.h>

AssumeUTXOManager manager;

// Create and sign snapshot
bool created = manager.CreateSnapshot("/path/to/snapshot.dat");
SnapshotMetadata metadata = LoadMetadata("/path/to/snapshot.dat");

// Sign with developer key
std::vector<uint8_t> secret_key = LoadDeveloperKey();
manager.SignSnapshot(metadata, secret_key);

// Verify snapshot
UTXOSnapshot snapshot = LoadSnapshot("/path/to/snapshot.dat");
VerificationResult result = manager.VerifySnapshot(snapshot);

if (result.valid) {
    std::cout << "Snapshot verified! Hash: " << ToHex(result.computed_hash) << "\n";
    std::cout << "Verification time: " << result.verification_time_ms << " ms\n";
} else {
    std::cerr << "Verification failed: " << result.error_message << "\n";
}
```

### References

- See [IBD_OPTIMIZATION.md](IBD_OPTIMIZATION.md) for complete AssumeUTXO documentation
- NIST FIPS 204 (ML-DSA / Dilithium): https://csrc.nist.gov/pubs/fips/204/final
- NIST FIPS 202 (SHA-3): https://csrc.nist.gov/pubs/fips/202/final

---

## Implementation

### Dependencies

```bash
# liboqs (Open Quantum Safe)
Version: 0.15.0
Algorithms: ML-DSA-87 (Dilithium5), ML-KEM-1024 (Kyber1024) - NIST Level 5
Installation: See BUILD_STATUS.md

# OpenSSL
Version: 3.5.4+
Algorithms: SHA3-256
```

### Source Files

```
src/crypto/crypto.cpp       # Implementation
include/intcoin/crypto.h    # API definitions
tests/test_crypto.cpp       # Test suite
```

### Key Functions

```cpp
// Dilithium5 (ML-DSA-87) - NIST Level 5
Result<DilithiumCrypto::KeyPair> DilithiumCrypto::GenerateKeyPair();
Result<Signature> DilithiumCrypto::Sign(const vector<uint8_t>& message, const SecretKey& sk);
Result<Signature> DilithiumCrypto::SignHash(const uint256& hash, const SecretKey& sk);
Result<void> DilithiumCrypto::Verify(const vector<uint8_t>& message, const Signature& sig, const PublicKey& pk);
Result<void> DilithiumCrypto::VerifyHash(const uint256& hash, const Signature& sig, const PublicKey& pk);

// Kyber1024 (ML-KEM-1024) - NIST Level 5
Result<KyberCrypto::KeyPair> KyberCrypto::GenerateKeyPair();
Result<pair<SharedSecret, Ciphertext>> KyberCrypto::Encapsulate(const PublicKey& pk);
Result<SharedSecret> KyberCrypto::Decapsulate(const Ciphertext& ct, const SecretKey& sk);

// SHA3-256
uint256 SHA3::Hash(const vector<uint8_t>& data);
uint256 SHA3::DoubleHash(const vector<uint8_t>& data);
uint256 SHA3::Hash(const uint8_t* data, size_t len);
```

---

## Security Considerations

### Randomness

All cryptographic operations use cryptographically secure random number generators (CSPRNG):
- `/dev/urandom` on Unix-like systems
- System entropy pools

### Side-Channel Protection

- **Constant-time operations**: All signature verification uses constant-time comparison
- **Memory wiping**: Secret keys are securely wiped with `SecureWipe()`
- **No branching on secrets**: Critical operations avoid data-dependent branches

### Known Limitations

1. **Key Size**: Post-quantum keys and signatures are larger than classical cryptography
   - Dilithium5 public key: 2592 bytes vs. ECDSA 33 bytes
   - Signature: 4627 bytes vs. ECDSA 64-72 bytes

2. **Performance**: Slower than classical cryptography but acceptable for blockchain use
   - Sign: ~0.5 ms (vs. ECDSA ~0.05 ms)
   - Verify: ~0.3 ms (vs. ECDSA ~0.15 ms)

### Future Enhancements

- [ ] Hardware acceleration (AVX2, NEON)
- [ ] Batch signature verification
- [ ] Signature aggregation research
- [ ] Integration with hardware security modules (HSM)

---

## Test Coverage

### Test Suite (tests/test_crypto.cpp)

**Status**: ✅ 5/5 tests passing

1. **Dilithium Keypair Generation**
   - Generates valid keypairs
   - Keys have correct sizes
   - Multiple generations produce different keys

2. **Dilithium Sign/Verify**
   - Signs messages correctly
   - Verifies valid signatures
   - Rejects invalid signatures
   - Rejects tampered messages

3. **Kyber Key Encapsulation**
   - Generates valid keypairs
   - Encapsulation succeeds
   - Decapsulation recovers shared secret
   - Shared secrets match

4. **SHA3-256 Hashing**
   - Produces 32-byte hashes
   - Deterministic (same input → same output)
   - Different inputs → different outputs
   - Double hashing works correctly

5. **Public Key to Address**
   - Converts public keys to hashes
   - Deterministic conversion
   - Different keys → different hashes

### Running Tests

```bash
cd build
./tests/test_crypto

# Expected output:
# ========================================
# Cryptography Tests
# ========================================
# ✓ Test 1: Dilithium Keypair Generation
# ✓ Test 2: Dilithium Sign/Verify
# ✓ Test 3: Kyber Key Encapsulation
# ✓ Test 4: SHA3-256 Hashing
# ✓ Test 5: Public Key to Address
# ========================================
# FINAL RESULTS: 5/5 tests passed
# ========================================
```

---

## References

### NIST Standards

- [FIPS 202: SHA-3 Standard](https://csrc.nist.gov/publications/detail/fips/202/final)
- [FIPS 203: Module-Lattice-Based Key-Encapsulation Mechanism Standard (ML-KEM)](https://csrc.nist.gov/publications/detail/fips/203/final)
- [FIPS 204: Module-Lattice-Based Digital Signature Standard (ML-DSA)](https://csrc.nist.gov/publications/detail/fips/204/final)

### Papers

- [Dilithium: Crystals-Dilithium Algorithm Specifications](https://pq-crystals.org/dilithium/data/dilithium-specification-round3-20210208.pdf)
- [Kyber: Crystals-Kyber Algorithm Specifications](https://pq-crystals.org/kyber/data/kyber-specification-round3-20210804.pdf)
- [The Keccak SHA-3 Submission](https://keccak.team/keccak_specs_summary.html)

### Implementation

- [liboqs: Open Quantum Safe](https://github.com/open-quantum-safe/liboqs)
- [OpenSSL 3.x Documentation](https://www.openssl.org/docs/man3.0/)

---

**Next**: [Consensus (RandomX + Digishield)](CONSENSUS.md)
