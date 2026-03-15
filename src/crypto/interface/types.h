// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_CRYPTO_INTERFACE_TYPES_H
#define INTCOIN_CRYPTO_INTERFACE_TYPES_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace crypto {

// Forward declarations for algorithm-specific sizes
// These are defined by each implementation

// ML-DSA-87 sizes (NIST Level 5, formerly Dilithium5)
// Note: We keep the DILITHIUM5 naming for code compatibility
constexpr size_t DILITHIUM5_PUBKEY_SIZE = 2592;
constexpr size_t DILITHIUM5_SECRETKEY_SIZE = 4896;
constexpr size_t DILITHIUM5_SIGNATURE_SIZE = 4627;

// Kyber1024 sizes (NIST Level 5)
constexpr size_t KYBER1024_PUBKEY_SIZE = 1568;
constexpr size_t KYBER1024_SECRETKEY_SIZE = 3168;
constexpr size_t KYBER1024_CIPHERTEXT_SIZE = 1568;
constexpr size_t KYBER1024_SHARED_SECRET_SIZE = 32;

// SHA3-256 output size
constexpr size_t SHA3_256_OUTPUT_SIZE = 32;

// ChaCha20-Poly1305 sizes
constexpr size_t CHACHA20POLY1305_KEY_SIZE = 32;
constexpr size_t CHACHA20POLY1305_NONCE_SIZE = 12;
constexpr size_t CHACHA20POLY1305_TAG_SIZE = 16;

// Generic type aliases using std::vector for flexibility
using SecretKeyBytes = std::vector<uint8_t>;
using PublicKeyBytes = std::vector<uint8_t>;
using SignatureBytes = std::vector<uint8_t>;
using CiphertextBytes = std::vector<uint8_t>;
using SharedSecretBytes = std::array<uint8_t, 32>;
using HashBytes = std::array<uint8_t, 32>;

// Span types for input parameters (non-owning views)
using ByteSpan = std::span<const uint8_t>;
using MutableByteSpan = std::span<uint8_t>;

// Result type for operations that can fail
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

inline const char* CryptoErrorString(CryptoError err) {
    switch (err) {
        case CryptoError::OK: return "OK";
        case CryptoError::INVALID_KEY_SIZE: return "Invalid key size";
        case CryptoError::INVALID_SIGNATURE_SIZE: return "Invalid signature size";
        case CryptoError::INVALID_CIPHERTEXT_SIZE: return "Invalid ciphertext size";
        case CryptoError::VERIFICATION_FAILED: return "Signature verification failed";
        case CryptoError::DECAPSULATION_FAILED: return "KEM decapsulation failed";
        case CryptoError::DECRYPTION_FAILED: return "Decryption failed";
        case CryptoError::INVALID_TAG: return "Invalid authentication tag";
        case CryptoError::RNG_FAILURE: return "Random number generation failed";
        case CryptoError::NOT_INITIALIZED: return "Crypto subsystem not initialized";
        case CryptoError::INTERNAL_ERROR: return "Internal cryptographic error";
    }
    return "Unknown error";
}

// Secure memory wiping (compiler won't optimize away)
inline void SecureZero(void* ptr, size_t len) {
    volatile uint8_t* p = static_cast<volatile uint8_t*>(ptr);
    while (len--) {
        *p++ = 0;
    }
}

// RAII wrapper for secure memory
template<size_t N>
class SecureArray {
    std::array<uint8_t, N> m_data;

public:
    SecureArray() { m_data.fill(0); }
    ~SecureArray() { SecureZero(m_data.data(), N); }

    // Non-copyable
    SecureArray(const SecureArray&) = delete;
    SecureArray& operator=(const SecureArray&) = delete;

    // Movable
    SecureArray(SecureArray&& other) noexcept : m_data(std::move(other.m_data)) {
        other.m_data.fill(0);
    }
    SecureArray& operator=(SecureArray&& other) noexcept {
        if (this != &other) {
            SecureZero(m_data.data(), N);
            m_data = std::move(other.m_data);
            other.m_data.fill(0);
        }
        return *this;
    }

    uint8_t* data() { return m_data.data(); }
    const uint8_t* data() const { return m_data.data(); }
    constexpr size_t size() const { return N; }
    uint8_t& operator[](size_t i) { return m_data[i]; }
    const uint8_t& operator[](size_t i) const { return m_data[i]; }

    auto begin() { return m_data.begin(); }
    auto end() { return m_data.end(); }
    auto begin() const { return m_data.begin(); }
    auto end() const { return m_data.end(); }
};

// Secure vector for variable-length secrets
class SecureVector {
    std::vector<uint8_t> m_data;

public:
    SecureVector() = default;
    explicit SecureVector(size_t size) : m_data(size, 0) {}
    SecureVector(const uint8_t* data, size_t size) : m_data(data, data + size) {}

    // Iterator-based constructor for flexibility
    template<typename Iterator>
    SecureVector(Iterator begin, Iterator end) : m_data(begin, end) {}

    ~SecureVector() {
        if (!m_data.empty()) {
            SecureZero(m_data.data(), m_data.size());
        }
    }

    // Non-copyable
    SecureVector(const SecureVector&) = delete;
    SecureVector& operator=(const SecureVector&) = delete;

    // Movable
    SecureVector(SecureVector&& other) noexcept : m_data(std::move(other.m_data)) {}
    SecureVector& operator=(SecureVector&& other) noexcept {
        if (this != &other) {
            if (!m_data.empty()) {
                SecureZero(m_data.data(), m_data.size());
            }
            m_data = std::move(other.m_data);
        }
        return *this;
    }

    void resize(size_t size) { m_data.resize(size); }
    uint8_t* data() { return m_data.data(); }
    const uint8_t* data() const { return m_data.data(); }
    size_t size() const { return m_data.size(); }
    bool empty() const { return m_data.empty(); }
    uint8_t& operator[](size_t i) { return m_data[i]; }
    const uint8_t& operator[](size_t i) const { return m_data[i]; }

    auto begin() { return m_data.begin(); }
    auto end() { return m_data.end(); }
    auto begin() const { return m_data.begin(); }
    auto end() const { return m_data.end(); }
};

} // namespace crypto

#endif // INTCOIN_CRYPTO_INTERFACE_TYPES_H
