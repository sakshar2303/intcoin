// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <crypto/impl/dilithium5/dilithium5.h>
#include <crypto/interface/random.h>

#include <oqs/oqs.h>

#include <cassert>
#include <cstring>

namespace crypto {

Dilithium5Signature::Dilithium5Signature() {
    // ML-DSA-87 is the NIST-standardized version of Dilithium5
    m_oqs_sig = OQS_SIG_new(OQS_SIG_alg_ml_dsa_87);
    assert(m_oqs_sig != nullptr && "Failed to initialize ML-DSA-87 (Dilithium5)");

    // Verify sizes match our constants
    OQS_SIG* sig = static_cast<OQS_SIG*>(m_oqs_sig);
    assert(sig->length_public_key == DILITHIUM5_PUBKEY_SIZE);
    assert(sig->length_secret_key == DILITHIUM5_SECRETKEY_SIZE);
    assert(sig->length_signature == DILITHIUM5_SIGNATURE_SIZE);
}

Dilithium5Signature::~Dilithium5Signature() {
    if (m_oqs_sig) {
        OQS_SIG_free(static_cast<OQS_SIG*>(m_oqs_sig));
        m_oqs_sig = nullptr;
    }
}

CryptoError Dilithium5Signature::GenerateKeyPair(SecretKeyBytes& sk, PublicKeyBytes& pk) const {
    OQS_SIG* sig = static_cast<OQS_SIG*>(m_oqs_sig);

    pk.resize(sig->length_public_key);
    sk.resize(sig->length_secret_key);

    OQS_STATUS status = OQS_SIG_keypair(sig, pk.data(), sk.data());

    if (status != OQS_SUCCESS) {
        SecureZero(sk.data(), sk.size());
        sk.clear();
        pk.clear();
        return CryptoError::RNG_FAILURE;
    }

    return CryptoError::OK;
}

CryptoError Dilithium5Signature::Sign(ByteSpan sk, ByteSpan message, SignatureBytes& sig) const {
    if (sk.size() != DILITHIUM5_SECRETKEY_SIZE) {
        return CryptoError::INVALID_KEY_SIZE;
    }

    OQS_SIG* oqs_sig = static_cast<OQS_SIG*>(m_oqs_sig);

    sig.resize(oqs_sig->length_signature);
    size_t sig_len = 0;

    OQS_STATUS status = OQS_SIG_sign(
        oqs_sig,
        sig.data(), &sig_len,
        message.data(), message.size(),
        sk.data()
    );

    if (status != OQS_SUCCESS) {
        sig.clear();
        return CryptoError::INTERNAL_ERROR;
    }

    // Dilithium signatures can be slightly smaller than max
    sig.resize(sig_len);
    return CryptoError::OK;
}

CryptoError Dilithium5Signature::Verify(ByteSpan pk, ByteSpan message, ByteSpan sig) const {
    if (pk.size() != DILITHIUM5_PUBKEY_SIZE) {
        return CryptoError::INVALID_KEY_SIZE;
    }

    if (sig.empty() || sig.size() > DILITHIUM5_SIGNATURE_SIZE) {
        return CryptoError::INVALID_SIGNATURE_SIZE;
    }

    OQS_SIG* oqs_sig = static_cast<OQS_SIG*>(m_oqs_sig);

    OQS_STATUS status = OQS_SIG_verify(
        oqs_sig,
        message.data(), message.size(),
        sig.data(), sig.size(),
        pk.data()
    );

    if (status != OQS_SUCCESS) {
        return CryptoError::VERIFICATION_FAILED;
    }

    return CryptoError::OK;
}

CryptoError Dilithium5Signature::DerivePublicKey(ByteSpan sk, PublicKeyBytes& pk) const {
    if (sk.size() != DILITHIUM5_SECRETKEY_SIZE) {
        return CryptoError::INVALID_KEY_SIZE;
    }

    // In Dilithium, the public key is embedded in the secret key.
    // The secret key format is: [rho (32) | K (32) | tr (64) | s1 | s2 | t0 | pk]
    // The public key is the last PUBKEY_SIZE bytes.
    //
    // However, this is implementation-specific. For liboqs, we need to
    // extract it based on the internal format.

    // For Dilithium5 in liboqs, the secret key contains enough information
    // to reconstruct the public key, but it's not simply at the end.
    // The safest approach is to re-derive by signing and extracting.
    //
    // Actually, looking at liboqs source, for ML-DSA (Dilithium), the
    // secret key format stores the public key components.
    // We can extract: pk = [rho (32 bytes) || t1 (compressed)]
    //
    // The public key is: rho (32 bytes) + t1 (2560 bytes) = 2592 bytes
    // And rho is at the start of sk.

    // liboqs Dilithium5 secret key layout:
    // sk = rho (32) || K (32) || tr (64) || s1 (packed) || s2 (packed) || t0 (packed)
    // pk = rho (32) || t1 (2560)
    //
    // To get t1, we'd need to recompute from A*s1 + s2.
    // This is complex, so for now we'll use a workaround:
    // Sign a dummy message and note that verification requires the full pk.
    //
    // Better solution: Store pk alongside sk, or regenerate from seed.

    // For this implementation, we'll note this is not directly supported
    // without the original seed. In practice, applications should store
    // the public key alongside the secret key.

    // Attempt: The public key in Dilithium is computed during keygen.
    // Without access to the internal structure, we cannot extract it.
    // Return an error indicating this operation requires the full keypair.

    // Note: In a real wallet implementation, we always store (sk, pk) together.
    // This function exists for completeness but may not be usable with all
    // signature schemes.

    pk.clear();
    return CryptoError::INTERNAL_ERROR;  // Not supported for Dilithium
}

bool Dilithium5Signature::ValidatePublicKey(ByteSpan pk) const {
    // Basic size check
    if (pk.size() != DILITHIUM5_PUBKEY_SIZE) {
        return false;
    }

    // Dilithium public keys don't have a simple validity check beyond size.
    // Any 2592-byte sequence is technically a valid public key format.
    // Invalid keys will fail during verification.
    return true;
}

bool Dilithium5Signature::ValidateSignature(ByteSpan sig) const {
    // Dilithium signatures have variable length up to max
    if (sig.empty() || sig.size() > DILITHIUM5_SIGNATURE_SIZE) {
        return false;
    }

    // Could add format checks here, but signature validity is ultimately
    // determined during verification.
    return true;
}

// Factory function implementation
std::unique_ptr<ISignatureScheme> CreateDilithium5() {
    return std::make_unique<Dilithium5Signature>();
}

} // namespace crypto
