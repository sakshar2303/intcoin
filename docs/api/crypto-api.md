# Crypto API Reference

## Namespace: `crypto`

All cryptographic functions are in the `crypto` namespace.

---

## Initialization

### `CryptoError Initialize()`

Initialize the cryptographic subsystem. Must be called once before using any crypto functions.

**Returns:** `CryptoError::OK` on success.

**Example:**
```cpp
if (crypto::Initialize() != crypto::CryptoError::OK) {
    std::cerr << "Failed to initialize crypto\n";
    exit(1);
}
```

---

### `void Shutdown()`

Clean up the cryptographic subsystem. Securely wipes cached keys.

---

### `bool IsInitialized()`

Check if the crypto subsystem is initialized.

**Returns:** `true` if initialized.

---

### `const char* GetVersion()`

Get version string for the crypto library.

**Returns:** Version string, e.g., `"INTcoin Crypto 1.0.0 (Dilithium5 + Kyber1024 + SHA3-256)"`

---

## Accessors

### `ISignatureScheme& GetSignatureScheme()`

Get the singleton Dilithium5 signature scheme.

**Returns:** Reference to signature scheme.

**Thread Safety:** Thread-safe.

---

### `IKeyEncapsulation& GetKEM()`

Get the singleton Kyber1024 KEM.

**Returns:** Reference to KEM.

**Thread Safety:** Thread-safe.

---

### `std::unique_ptr<IHashFunction> GetHasher()`

Create a new SHA3-256 hasher instance.

**Returns:** New hasher (caller owns).

**Thread Safety:** Each instance is NOT thread-safe; create separate instances for concurrent use.

---

### `std::unique_ptr<IAEAD> GetAEAD()`

Create a new ChaCha20-Poly1305 AEAD instance.

**Returns:** New AEAD cipher (caller owns).

---

## Convenience Functions

### `HashBytes Hash256(ByteSpan data)`

Compute SHA3-256 hash in one call.

**Parameters:**
- `data`: Input bytes

**Returns:** 32-byte hash

---

### `std::array<uint8_t, 20> Hash160(ByteSpan data)`

Compute truncated hash for addresses (first 20 bytes of SHA3-256).

**Parameters:**
- `data`: Input bytes

**Returns:** 20-byte hash

---

## Interface: ISignatureScheme

Digital signature operations.

### Methods

#### `std::string Name() const`

**Returns:** Algorithm name (e.g., `"Dilithium5"`)

---

#### `size_t PublicKeySize() const`

**Returns:** Public key size in bytes (2592 for Dilithium5)

---

#### `size_t SecretKeySize() const`

**Returns:** Secret key size in bytes (4896 for ML-DSA-87/Dilithium5)

---

#### `size_t SignatureSize() const`

**Returns:** Maximum signature size in bytes (4627 for ML-DSA-87/Dilithium5)

---

#### `CryptoError GenerateKeyPair(SecretKeyBytes& sk, PublicKeyBytes& pk) const`

Generate a new keypair.

**Parameters:**
- `sk`: Output secret key (resized automatically)
- `pk`: Output public key (resized automatically)

**Returns:**
- `CryptoError::OK` on success
- `CryptoError::RNG_FAILURE` if random generation fails

---

#### `CryptoError Sign(ByteSpan sk, ByteSpan message, SignatureBytes& sig) const`

Sign a message.

**Parameters:**
- `sk`: Secret key (must be `SecretKeySize()` bytes)
- `message`: Message to sign (any length)
- `sig`: Output signature (resized automatically)

**Returns:**
- `CryptoError::OK` on success
- `CryptoError::INVALID_KEY_SIZE` if secret key wrong size

---

#### `CryptoError Verify(ByteSpan pk, ByteSpan message, ByteSpan sig) const`

Verify a signature.

**Parameters:**
- `pk`: Public key (must be `PublicKeySize()` bytes)
- `message`: Original message
- `sig`: Signature to verify

**Returns:**
- `CryptoError::OK` if valid
- `CryptoError::VERIFICATION_FAILED` if invalid
- `CryptoError::INVALID_KEY_SIZE` if public key wrong size
- `CryptoError::INVALID_SIGNATURE_SIZE` if signature wrong size

---

#### `bool ValidatePublicKey(ByteSpan pk) const`

Check if public key has valid format.

**Parameters:**
- `pk`: Public key to validate

**Returns:** `true` if valid format

---

#### `bool ValidateSignature(ByteSpan sig) const`

Check if signature has valid format.

**Parameters:**
- `sig`: Signature to validate

**Returns:** `true` if valid format

---

## Interface: IKeyEncapsulation

Key encapsulation mechanism operations.

### Methods

#### `std::string Name() const`

**Returns:** Algorithm name (e.g., `"Kyber1024"`)

---

#### `size_t PublicKeySize() const`

**Returns:** Public key size in bytes (1568 for Kyber1024)

---

#### `size_t SecretKeySize() const`

**Returns:** Secret key size in bytes (3168 for Kyber1024)

---

#### `size_t CiphertextSize() const`

**Returns:** Ciphertext size in bytes (1568 for Kyber1024)

---

#### `size_t SharedSecretSize() const`

**Returns:** Shared secret size in bytes (32)

---

#### `CryptoError GenerateKeyPair(SecretKeyBytes& sk, PublicKeyBytes& pk) const`

Generate a new KEM keypair.

**Parameters:**
- `sk`: Output secret key
- `pk`: Output public key

**Returns:** `CryptoError::OK` on success

---

#### `CryptoError Encapsulate(ByteSpan pk, CiphertextBytes& ct, SharedSecretBytes& ss) const`

Encapsulate: generate ciphertext and shared secret from public key.

**Parameters:**
- `pk`: Recipient's public key
- `ct`: Output ciphertext
- `ss`: Output shared secret (32 bytes)

**Returns:**
- `CryptoError::OK` on success
- `CryptoError::INVALID_KEY_SIZE` if public key wrong size

---

#### `CryptoError Decapsulate(ByteSpan sk, ByteSpan ct, SharedSecretBytes& ss) const`

Decapsulate: recover shared secret from ciphertext.

**Parameters:**
- `sk`: Our secret key
- `ct`: Ciphertext from peer
- `ss`: Output shared secret (32 bytes)

**Returns:**
- `CryptoError::OK` on success
- `CryptoError::DECAPSULATION_FAILED` on failure

---

## Interface: IHashFunction

Cryptographic hash function operations.

### Methods

#### `std::string Name() const`

**Returns:** Algorithm name (e.g., `"SHA3-256"`)

---

#### `size_t OutputSize() const`

**Returns:** Hash output size in bytes (32 for SHA3-256)

---

#### `size_t BlockSize() const`

**Returns:** Internal block size in bytes (136 for SHA3-256)

---

#### `void Hash(ByteSpan data, MutableByteSpan output) const`

Compute hash in one shot.

**Parameters:**
- `data`: Input data
- `output`: Output buffer (must be `OutputSize()` bytes)

---

#### `HashBytes Hash(ByteSpan data) const`

Compute hash and return as array.

**Parameters:**
- `data`: Input data

**Returns:** 32-byte hash

---

#### `void Init()`

Initialize for streaming hash. Call before `Update()`.

---

#### `void Update(ByteSpan data)`

Add data to hash computation.

**Parameters:**
- `data`: Data to add

---

#### `void Finalize(MutableByteSpan output)`

Finalize and output hash. Resets instance.

**Parameters:**
- `output`: Output buffer (must be `OutputSize()` bytes)

---

#### `std::unique_ptr<IHashFunction> Clone() const`

Clone hasher with current state.

**Returns:** Clone with identical state

---

## Interface: IAEAD

Authenticated encryption with associated data.

### Methods

#### `std::string Name() const`

**Returns:** Algorithm name (e.g., `"ChaCha20-Poly1305"`)

---

#### `size_t KeySize() const`

**Returns:** Key size in bytes (32)

---

#### `size_t NonceSize() const`

**Returns:** Nonce size in bytes (12)

---

#### `size_t TagSize() const`

**Returns:** Authentication tag size in bytes (16)

---

#### `CryptoError Encrypt(ByteSpan key, ByteSpan nonce, ByteSpan aad, ByteSpan plaintext, MutableByteSpan output) const`

Encrypt and authenticate data.

**Parameters:**
- `key`: Encryption key (32 bytes)
- `nonce`: Nonce (12 bytes, MUST be unique per key)
- `aad`: Additional authenticated data (can be empty)
- `plaintext`: Data to encrypt
- `output`: Output buffer (must be `plaintext.size() + TagSize()` bytes)

**Returns:** `CryptoError::OK` on success

---

#### `CryptoError Decrypt(ByteSpan key, ByteSpan nonce, ByteSpan aad, ByteSpan ciphertext, MutableByteSpan output) const`

Decrypt and verify data.

**Parameters:**
- `key`: Decryption key
- `nonce`: Nonce used during encryption
- `aad`: Additional authenticated data (must match encryption)
- `ciphertext`: Ciphertext + tag
- `output`: Output buffer (must be `ciphertext.size() - TagSize()` bytes)

**Returns:**
- `CryptoError::OK` on success
- `CryptoError::INVALID_TAG` if authentication fails

---

## Random Number Generation

### `CryptoError GetRandomBytes(MutableByteSpan output)`

Fill buffer with cryptographically secure random bytes.

**Parameters:**
- `output`: Buffer to fill

**Returns:**
- `CryptoError::OK` on success
- `CryptoError::RNG_FAILURE` on error

---

### `void GetStrongRandomBytes(MutableByteSpan output)`

Fill buffer with random bytes. Asserts on failure.

**Parameters:**
- `output`: Buffer to fill

---

### `uint64_t GetRandomUInt64()`

Get a random 64-bit integer.

**Returns:** Random value

---

### `uint64_t GetRandomRange(uint64_t max)`

Get a random integer in range [0, max).

**Parameters:**
- `max`: Upper bound (exclusive)

**Returns:** Random value in [0, max)

---

### `template<size_t N> std::array<uint8_t, N> GetRandomArray()`

Generate random bytes as fixed-size array.

**Returns:** Array of random bytes

**Example:**
```cpp
auto nonce = crypto::GetRandomArray<12>();
```

---

## Error Codes

```cpp
enum class CryptoError {
    OK = 0,                    // Success
    INVALID_KEY_SIZE,          // Key has wrong size
    INVALID_SIGNATURE_SIZE,    // Signature has wrong size
    INVALID_CIPHERTEXT_SIZE,   // Ciphertext has wrong size
    VERIFICATION_FAILED,       // Signature verification failed
    DECAPSULATION_FAILED,      // KEM decapsulation failed
    DECRYPTION_FAILED,         // AEAD decryption failed
    INVALID_TAG,               // AEAD authentication tag invalid
    RNG_FAILURE,               // Random number generation failed
    NOT_INITIALIZED,           // Crypto subsystem not initialized
    INTERNAL_ERROR             // Internal cryptographic error
};
```

### `const char* CryptoErrorString(CryptoError err)`

Convert error code to human-readable string.

**Parameters:**
- `err`: Error code

**Returns:** Error message string

---

## Type Aliases

```cpp
using SecretKeyBytes = std::vector<uint8_t>;
using PublicKeyBytes = std::vector<uint8_t>;
using SignatureBytes = std::vector<uint8_t>;
using CiphertextBytes = std::vector<uint8_t>;
using SharedSecretBytes = std::array<uint8_t, 32>;
using HashBytes = std::array<uint8_t, 32>;
using ByteSpan = std::span<const uint8_t>;
using MutableByteSpan = std::span<uint8_t>;
```

---

## Constants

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

// SHA3-256
constexpr size_t SHA3_256_OUTPUT_SIZE = 32;

// ChaCha20-Poly1305
constexpr size_t CHACHA20POLY1305_KEY_SIZE = 32;
constexpr size_t CHACHA20POLY1305_NONCE_SIZE = 12;
constexpr size_t CHACHA20POLY1305_TAG_SIZE = 16;
```
