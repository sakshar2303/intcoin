// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <crypto/impl/kyber1024/kyber1024.h>
#include <crypto/interface/random.h>

#include <oqs/oqs.h>

#include <cassert>
#include <cstring>

namespace crypto {

Kyber1024KEM::Kyber1024KEM() {
    m_oqs_kem = OQS_KEM_new(OQS_KEM_alg_kyber_1024);
    assert(m_oqs_kem != nullptr && "Failed to initialize Kyber1024");

    // Verify sizes match our constants
    OQS_KEM* kem = static_cast<OQS_KEM*>(m_oqs_kem);
    assert(kem->length_public_key == KYBER1024_PUBKEY_SIZE);
    assert(kem->length_secret_key == KYBER1024_SECRETKEY_SIZE);
    assert(kem->length_ciphertext == KYBER1024_CIPHERTEXT_SIZE);
    assert(kem->length_shared_secret == KYBER1024_SHARED_SECRET_SIZE);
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
