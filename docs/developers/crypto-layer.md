# Cryptographic Layer Architecture

## Design Principles

The crypto layer follows these principles:

1. **Interface-based**: All algorithms implement abstract interfaces
2. **No classical fallbacks**: Post-quantum algorithms only
3. **Secure by default**: Automatic memory wiping, constant-time operations
4. **Thread-safe**: Singleton instances are thread-safe; hash/cipher instances are not

## Interface Hierarchy

```
ISignatureScheme         IKeyEncapsulation       IHashFunction
      │                        │                       │
      ▼                        ▼                       ▼
Dilithium5Signature      Kyber1024KEM              SHA3_256
                                                       │
                                                  HMAC_SHA3_256
                                                       │
                                                  HKDF_SHA3_256


IAEAD                    IForwardSecretAEAD
  │                            │
  ▼                            ▼
ChaCha20Poly1305         FSChaCha20Poly1305
```

## Signature Scheme (ISignatureScheme)

### Interface

```cpp
class ISignatureScheme {
public:
    virtual std::string Name() const = 0;
    virtual size_t PublicKeySize() const = 0;
    virtual size_t SecretKeySize() const = 0;
    virtual size_t SignatureSize() const = 0;

    virtual CryptoError GenerateKeyPair(SecretKeyBytes& sk, PublicKeyBytes& pk) const = 0;
    virtual CryptoError Sign(ByteSpan sk, ByteSpan message, SignatureBytes& sig) const = 0;
    virtual CryptoError Verify(ByteSpan pk, ByteSpan message, ByteSpan sig) const = 0;
    virtual CryptoError DerivePublicKey(ByteSpan sk, PublicKeyBytes& pk) const = 0;
    virtual bool ValidatePublicKey(ByteSpan pk) const = 0;
    virtual bool ValidateSignature(ByteSpan sig) const = 0;
};
```

### ML-DSA-87 Implementation (formerly Dilithium5)

ML-DSA-87 provides NIST Level 5 security (equivalent to AES-256 against quantum attacks).
This is the NIST-standardized version of Dilithium5.

**Key characteristics:**
- Lattice-based (Module-LWE problem)
- Randomized signing (uses internal randomness for security)
- Large keys but reasonable signature size
- Public key: 2592 bytes, Secret key: 4896 bytes, Signature: 4627 bytes

**Usage:**
```cpp
auto& sig = crypto::GetSignatureScheme();

// Generate keypair
SecretKeyBytes sk;
PublicKeyBytes pk;
sig.GenerateKeyPair(sk, pk);

// Sign
SignatureBytes signature;
sig.Sign(sk, message, signature);

// Verify
CryptoError err = sig.Verify(pk, message, signature);
bool valid = (err == CryptoError::OK);
```

**Performance:**
| Operation | Time |
|-----------|------|
| Key Generation | ~0.3 ms |
| Signing | ~1.0 ms |
| Verification | ~0.3 ms |

## Key Encapsulation (IKeyEncapsulation)

### Interface

```cpp
class IKeyEncapsulation {
public:
    virtual std::string Name() const = 0;
    virtual size_t PublicKeySize() const = 0;
    virtual size_t SecretKeySize() const = 0;
    virtual size_t CiphertextSize() const = 0;
    virtual size_t SharedSecretSize() const = 0;

    virtual CryptoError GenerateKeyPair(SecretKeyBytes& sk, PublicKeyBytes& pk) const = 0;
    virtual CryptoError Encapsulate(ByteSpan pk, CiphertextBytes& ct, SharedSecretBytes& ss) const = 0;
    virtual CryptoError Decapsulate(ByteSpan sk, ByteSpan ct, SharedSecretBytes& ss) const = 0;
    virtual bool ValidatePublicKey(ByteSpan pk) const = 0;
    virtual bool ValidateCiphertext(ByteSpan ct) const = 0;
};
```

### Kyber1024 Implementation

Kyber1024 provides NIST Level 5 security for key exchange.

**Key exchange protocol (V2 Transport):**
```
Initiator                              Responder
    |                                       |
    |  pk_i  (1568 bytes)                   |
    |-------------------------------------->|
    |                                       |
    |  pk_r  (1568 bytes)                   |
    |<--------------------------------------|
    |                                       |
    | ct_i = Encaps(pk_r) -> ss_i          |
    |-------------------------------------->|
    |                                       |
    | ct_r = Encaps(pk_i) -> ss_r          |
    |<--------------------------------------|
    |                                       |
    | ss_r = Decaps(sk_i, ct_r)            | ss_i = Decaps(sk_r, ct_i)
    |                                       |
    | session_key = HKDF(ss_i || ss_r)     | session_key = HKDF(ss_i || ss_r)
```

**Usage:**
```cpp
auto& kem = crypto::GetKEM();

// Initiator
SecretKeyBytes sk_i;
PublicKeyBytes pk_i;
kem.GenerateKeyPair(sk_i, pk_i);
// Send pk_i

// Responder (after receiving pk_i)
SecretKeyBytes sk_r;
PublicKeyBytes pk_r;
kem.GenerateKeyPair(sk_r, pk_r);

CiphertextBytes ct;
SharedSecretBytes ss;
kem.Encapsulate(pk_i, ct, ss);
// Send pk_r and ct
```

## Hash Functions (IHashFunction)

### Interface

```cpp
class IHashFunction {
public:
    virtual std::string Name() const = 0;
    virtual size_t OutputSize() const = 0;
    virtual size_t BlockSize() const = 0;

    // One-shot
    virtual void Hash(ByteSpan data, MutableByteSpan output) const = 0;

    // Streaming
    virtual void Init() = 0;
    virtual void Update(ByteSpan data) = 0;
    virtual void Finalize(MutableByteSpan output) = 0;

    virtual std::unique_ptr<IHashFunction> Clone() const = 0;
};
```

### SHA3-256 Implementation

SHA3-256 (Keccak) is the primary hash function.

**Properties:**
- 256-bit output
- 136-byte block size (rate)
- No length extension attacks (unlike SHA-2)

**Usage:**
```cpp
// One-shot
auto hash = crypto::Hash256(data);

// Streaming
auto hasher = crypto::GetHasher();
hasher->Init();
hasher->Update(chunk1);
hasher->Update(chunk2);
auto result = hasher->Finalize();

// Clone for intermediate hash
auto checkpoint = hasher->Clone();
// ... add more data to hasher ...
// checkpoint still has original state
```

### HMAC and HKDF

```cpp
// HMAC
auto hmac = crypto::CreateHMAC_SHA3_256();
hmac->Init(key);
hmac->Update(data);
auto mac = hmac->Finalize();

// HKDF (key derivation)
auto hkdf = crypto::CreateHKDF_SHA3_256();
std::array<uint8_t, 32> derived_key;
hkdf->DeriveKey(
    salt,    // Optional salt
    ikm,     // Input keying material
    info,    // Context string
    crypto::MutableByteSpan{derived_key.data(), 32}
);
```

## AEAD (IAEAD)

### Interface

```cpp
class IAEAD {
public:
    virtual std::string Name() const = 0;
    virtual size_t KeySize() const = 0;
    virtual size_t NonceSize() const = 0;
    virtual size_t TagSize() const = 0;

    virtual CryptoError Encrypt(ByteSpan key, ByteSpan nonce, ByteSpan aad,
                                ByteSpan plaintext, MutableByteSpan output) const = 0;
    virtual CryptoError Decrypt(ByteSpan key, ByteSpan nonce, ByteSpan aad,
                                ByteSpan ciphertext, MutableByteSpan output) const = 0;
};
```

### ChaCha20-Poly1305 Implementation

RFC 8439 construction for authenticated encryption.

**CRITICAL**: Never reuse a nonce with the same key!

```cpp
auto aead = crypto::GetAEAD();

// Encrypt
std::vector<uint8_t> ciphertext(plaintext.size() + aead->TagSize());
aead->Encrypt(key, nonce, aad, plaintext, ciphertext);

// Decrypt
std::vector<uint8_t> decrypted(ciphertext.size() - aead->TagSize());
auto err = aead->Decrypt(key, nonce, aad, ciphertext, decrypted);
if (err != CryptoError::OK) {
    // Authentication failed - ciphertext was tampered
}
```

### Forward-Secret AEAD (FSChaCha20Poly1305)

For V2 transport, automatically ratchets key after every 224 messages.

```cpp
auto fs = crypto::CreateFSChaCha20Poly1305();
fs->Initialize(session_key);

// Encrypt (nonce derived from internal counter)
std::vector<uint8_t> ciphertext(plaintext.size() + fs->TagSize());
fs->Encrypt(aad, plaintext, ciphertext);

// Key is automatically ratcheted after 224 messages
```

## V2 Transport Session Keys

The V2 transport derives multiple keys from the Kyber1024 shared secrets:

```cpp
// After both encapsulations complete:
// - initiatorSecret: shared secret from initiator's encapsulation to responder
// - responderSecret: shared secret from responder's encapsulation to initiator

// Session ID (for verification/logging)
auto hasher = crypto::GetHasher();
hasher->Update(initiatorSecret);
hasher->Update(responderSecret);
hasher->Update("session_id");
auto sessionId = hasher->Finalize();

// Send key (direction depends on role)
hasher->Init();
hasher->Update(initiatorSecret);
hasher->Update(responderSecret);
hasher->Update(isInitiator ? "initiator_send" : "responder_send");
auto sendKey = hasher->Finalize();

// Recv key (opposite direction)
hasher->Init();
hasher->Update(initiatorSecret);
hasher->Update(responderSecret);
hasher->Update(isInitiator ? "responder_send" : "initiator_send");
auto recvKey = hasher->Finalize();
```

**Security properties:**
- Both parties derive identical session keys from both shared secrets
- Mutual authentication: both peers contribute randomness
- Forward secrecy: ephemeral keys are discarded after derivation
- Quantum resistance: NIST Level 5 (Kyber1024)

## Secure Memory

### SecureArray

Fixed-size array that wipes memory on destruction:

```cpp
crypto::SecureArray<32> key;
// ... use key ...
// Automatically zeroed when key goes out of scope
```

### SecureVector

Variable-size vector with secure wiping:

```cpp
crypto::SecureVector secret(4896);  // For ML-DSA-87 secret key
// ... use secret ...
// Automatically zeroed on destruction
```

### Manual Wiping

```cpp
uint8_t buffer[64];
// ... use buffer ...
crypto::SecureZero(buffer, sizeof(buffer));
```

## Random Number Generation

```cpp
// Fill buffer with random bytes
std::array<uint8_t, 32> random;
crypto::GetStrongRandomBytes(crypto::MutableByteSpan{random.data(), 32});

// Random integer
uint64_t val = crypto::GetRandomUInt64();

// Random in range [0, max)
uint64_t index = crypto::GetRandomRange(1000);
```

## Error Handling

All crypto operations return `CryptoError`:

```cpp
enum class CryptoError {
    OK = 0,
    INVALID_KEY_SIZE,
    INVALID_SIGNATURE_SIZE,
    INVALID_CIPHERTEXT_SIZE,
    VERIFICATION_FAILED,
    DECAPSULATION_FAILED,
    DECRYPTION_FAILED,
    INVALID_TAG,
    RNG_FAILURE,
    NOT_INITIALIZED,
    INTERNAL_ERROR
};

// Convert to string
const char* msg = crypto::CryptoErrorString(err);
```

## Thread Safety

| Component | Thread Safety |
|-----------|--------------|
| `GetSignatureScheme()` | Thread-safe (singleton) |
| `GetKEM()` | Thread-safe (singleton) |
| `GetHasher()` | Returns new instance (not shared) |
| `GetAEAD()` | Returns new instance (not shared) |
| `GetRandomBytes()` | Thread-safe |
| Individual hash/cipher instances | NOT thread-safe |

**Safe pattern:**
```cpp
void ProcessInParallel(const std::vector<Data>& items) {
    std::for_each(std::execution::par, items.begin(), items.end(),
        [](const Data& item) {
            // Create thread-local hasher
            auto hasher = crypto::GetHasher();
            hasher->Update(item.bytes);
            auto hash = hasher->Finalize();
            // ...
        });
}
```

## Dependencies

The crypto layer depends on:

- **liboqs 0.15.0+**: Provides ML-DSA-87 (Dilithium5) and Kyber1024
- **Standard library**: `<span>`, `<array>`, `<vector>`, `<memory>`
- **OS APIs**: `getrandom()` (Linux), `getentropy()` (macOS), `BCryptGenRandom()` (Windows)

No dependency on OpenSSL, libsodium, or other crypto libraries.

**Note:** liboqs 0.15.0 renamed Dilithium5 to ML-DSA-87 per NIST's final standard. The code uses ML-DSA-87 internally but retains the DILITHIUM5 naming for API compatibility.
