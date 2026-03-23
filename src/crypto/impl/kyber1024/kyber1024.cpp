// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <crypto/impl/kyber1024/kyber1024.h>
#include <crypto/impl/sha3/sha3.h>
#include <crypto/interface/random.h>

#include <oqs/oqs.h>

#include <array>
#include <cassert>
#include <cstring>
#include <mutex>

namespace crypto {

Kyber1024KEM::Kyber1024KEM() {
    m_oqs_kem = OQS_KEM_new(OQS_KEM_alg_kyber_1024);
    assert(m_oqs_kem != nullptr && "Failed to initialize Kyber1024");

    // Verify sizes match our constants (cast each time to avoid unused variable in release)
    assert(static_cast<OQS_KEM*>(m_oqs_kem)->length_public_key == KYBER1024_PUBKEY_SIZE);
    assert(static_cast<OQS_KEM*>(m_oqs_kem)->length_secret_key == KYBER1024_SECRETKEY_SIZE);
    assert(static_cast<OQS_KEM*>(m_oqs_kem)->length_ciphertext == KYBER1024_CIPHERTEXT_SIZE);
    assert(static_cast<OQS_KEM*>(m_oqs_kem)->length_shared_secret == KYBER1024_SHARED_SECRET_SIZE);
}

Kyber1024KEM::~Kyber1024KEM() {
    if (m_oqs_kem) {
        OQS_KEM_free(static_cast<OQS_KEM*>(m_oqs_kem));
        m_oqs_kem = nullptr;
    }
}

CryptoError Kyber1024KEM::GenerateKeyPair(SecretKeyBytes& sk, PublicKeyBytes& pk) const {
    OQS_KEM* kem = static_cast<OQS_KEM*>(m_oqs_kem);

    pk.resize(kem->length_public_key);
    sk.resize(kem->length_secret_key);

    OQS_STATUS status = OQS_KEM_keypair(kem, pk.data(), sk.data());

    if (status != OQS_SUCCESS) {
        SecureZero(sk.data(), sk.size());
        sk.clear();
        pk.clear();
        return CryptoError::RNG_FAILURE;
    }

    return CryptoError::OK;
}

namespace {

// Thread-local state for deterministic RNG during seeded keypair generation
struct SeededRngState {
    std::array<uint8_t, 64> expandedSeed{};
    size_t offset{0};
    bool active{false};
};

thread_local SeededRngState g_seededRngState;

// Mutex to protect the RNG algorithm switching (liboqs is not thread-safe for this)
std::mutex g_rngMutex;

// Deterministic RNG callback for seeded keypair generation
// Uses SHAKE256-style expansion via repeated SHA3-256 hashing
void SeededRngCallback(uint8_t* randomBytes, size_t bytesRequested) {
    if (!g_seededRngState.active) {
        // Fallback to secure random if state not set
        OQS_randombytes(randomBytes, bytesRequested);
        return;
    }

    // Use SHAKE256-style expansion via repeated SHA3-256
    // Each block: SHA3-256(expandedSeed || counter)
    size_t produced = 0;
    while (produced < bytesRequested) {
        // Prepare input: seed + counter
        std::array<uint8_t, 64 + 8> input;
        std::memcpy(input.data(), g_seededRngState.expandedSeed.data(), 64);

        // Add counter as big-endian
        uint64_t counter = g_seededRngState.offset;
        for (int i = 7; i >= 0; --i) {
            input[64 + i] = static_cast<uint8_t>(counter & 0xFF);
            counter >>= 8;
        }

        // Hash to get 32 bytes
        SHA3_256 hasher;
        hasher.Init();
        hasher.Update(ByteSpan{input.data(), input.size()});
        auto hash = hasher.Finalize();

        // Copy to output
        size_t toCopy = std::min(size_t{32}, bytesRequested - produced);
        std::memcpy(randomBytes + produced, hash.data(), toCopy);

        produced += toCopy;
        g_seededRngState.offset++;
    }
}

}  // namespace

CryptoError Kyber1024KEM::GenerateKeyPairFromSeed(ByteSpan seed, SecretKeyBytes& sk, PublicKeyBytes& pk) const {
    if (seed.size() < 32) {
        return CryptoError::INVALID_KEY_SIZE;  // Using existing error type
    }

    OQS_KEM* kem = static_cast<OQS_KEM*>(m_oqs_kem);

    pk.resize(kem->length_public_key);
    sk.resize(kem->length_secret_key);

    // Expand seed to 64 bytes using SHA3-256
    {
        SHA3_256 hasher1;
        hasher1.Init();
        static const uint8_t prefix1[] = "Kyber1024 Seed Expansion 1";
        hasher1.Update(ByteSpan{prefix1, sizeof(prefix1) - 1});
        hasher1.Update(seed);
        auto hash1 = hasher1.Finalize();
        std::memcpy(g_seededRngState.expandedSeed.data(), hash1.data(), 32);

        SHA3_256 hasher2;
        hasher2.Init();
        static const uint8_t prefix2[] = "Kyber1024 Seed Expansion 2";
        hasher2.Update(ByteSpan{prefix2, sizeof(prefix2) - 1});
        hasher2.Update(seed);
        hasher2.Update(ByteSpan{hash1.data(), hash1.size()});
        auto hash2 = hasher2.Finalize();
        std::memcpy(g_seededRngState.expandedSeed.data() + 32, hash2.data(), 32);
    }

    g_seededRngState.offset = 0;
    g_seededRngState.active = true;

    OQS_STATUS status;
    {
        // Lock to ensure thread-safe RNG algorithm switching
        std::lock_guard<std::mutex> lock(g_rngMutex);

        // Install our custom RNG callback
        OQS_randombytes_custom_algorithm(SeededRngCallback);

        // Generate keypair using the seeded RNG
        status = OQS_KEM_keypair(kem, pk.data(), sk.data());

        // Restore system RNG
        OQS_randombytes_switch_algorithm(OQS_RAND_alg_system);
    }

    g_seededRngState.active = false;
    SecureZero(g_seededRngState.expandedSeed.data(), g_seededRngState.expandedSeed.size());

    if (status != OQS_SUCCESS) {
        SecureZero(sk.data(), sk.size());
        sk.clear();
        pk.clear();
        return CryptoError::RNG_FAILURE;
    }

    return CryptoError::OK;
}

CryptoError Kyber1024KEM::Encapsulate(ByteSpan pk, CiphertextBytes& ct, SharedSecretBytes& ss) const {
    if (pk.size() != KYBER1024_PUBKEY_SIZE) {
        return CryptoError::INVALID_KEY_SIZE;
    }

    OQS_KEM* kem = static_cast<OQS_KEM*>(m_oqs_kem);

    ct.resize(kem->length_ciphertext);

    OQS_STATUS status = OQS_KEM_encaps(
        kem,
        ct.data(),
        ss.data(),
        pk.data()
    );

    if (status != OQS_SUCCESS) {
        ct.clear();
        SecureZero(ss.data(), ss.size());
        return CryptoError::RNG_FAILURE;
    }

    return CryptoError::OK;
}

CryptoError Kyber1024KEM::Decapsulate(ByteSpan sk, ByteSpan ct, SharedSecretBytes& ss) const {
    if (sk.size() != KYBER1024_SECRETKEY_SIZE) {
        return CryptoError::INVALID_KEY_SIZE;
    }

    if (ct.size() != KYBER1024_CIPHERTEXT_SIZE) {
        return CryptoError::INVALID_CIPHERTEXT_SIZE;
    }

    OQS_KEM* kem = static_cast<OQS_KEM*>(m_oqs_kem);

    OQS_STATUS status = OQS_KEM_decaps(
        kem,
        ss.data(),
        ct.data(),
        sk.data()
    );

    if (status != OQS_SUCCESS) {
        SecureZero(ss.data(), ss.size());
        return CryptoError::DECAPSULATION_FAILED;
    }

    return CryptoError::OK;
}

bool Kyber1024KEM::ValidatePublicKey(ByteSpan pk) const {
    // Basic size check
    if (pk.size() != KYBER1024_PUBKEY_SIZE) {
        return false;
    }

    // Kyber public keys are essentially vectors of polynomial coefficients.
    // Any 1568-byte sequence is a valid format. Invalid keys will fail
    // during decapsulation, but won't crash.
    return true;
}

bool Kyber1024KEM::ValidateCiphertext(ByteSpan ct) const {
    // Basic size check
    if (ct.size() != KYBER1024_CIPHERTEXT_SIZE) {
        return false;
    }

    // Similar to public keys, ciphertexts are polynomial vectors.
    // Format validation is minimal; cryptographic validity is checked
    // during decapsulation.
    return true;
}

// Factory function implementation
std::unique_ptr<IKeyEncapsulation> CreateKyber1024() {
    return std::make_unique<Kyber1024KEM>();
}

} // namespace crypto
