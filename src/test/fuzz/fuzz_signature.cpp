// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <test/fuzz/fuzz.h>

#include <crypto/crypto.h>
#include <crypto/signature_safety.h>
#include <crypto/interface/signature.h>

#include <vector>

using namespace crypto;

// ============================================================================
// Signature Verification Fuzz Target
// ============================================================================

FUZZ_TARGET(signature_verify) {
    // Generate fuzzed signature, pubkey, and message
    auto signature = fdp.ConsumeBytes(DILITHIUM5_SIG_SIZE);
    auto pubkey = fdp.ConsumeBytes(DILITHIUM5_PK_SIZE);
    auto message = fdp.ConsumeRemainingBytes();

    // Safety validation (should not crash)
    SignatureSafetyResult sig_safety = SafeValidateSignature(
        ByteSpan{signature.data(), signature.size()});
    SignatureSafetyResult pk_safety = SafeValidatePublicKey(
        ByteSpan{pubkey.data(), pubkey.size()});

    // Only attempt verification if safety checks pass
    if (sig_safety == SignatureSafetyResult::SAFE &&
        pk_safety == SignatureSafetyResult::SAFE) {

        auto& scheme = GetSignatureScheme();

        // This should not crash regardless of input
        CryptoError result = scheme.Verify(
            ByteSpan{pubkey.data(), pubkey.size()},
            ByteSpan{message.data(), message.size()},
            ByteSpan{signature.data(), signature.size()}
        );

        // Result is expected to be VERIFICATION_FAILED for random data
        (void)result;
    }
}

// ============================================================================
// Signature Safety Validation Fuzz Target
// ============================================================================

FUZZ_TARGET(signature_safety) {
    // Generate random bytes of various sizes
    size_t size = fdp.ConsumeIntegralInRange<size_t>(0, 10000);
    auto data = fdp.ConsumeBytes(size);

    // Test signature validation - should not crash
    SignatureSafetyResult result = SafeValidateSignature(
        ByteSpan{data.data(), data.size()});
    (void)result;

    // Test pubkey validation - should not crash
    result = SafeValidatePublicKey(
        ByteSpan{data.data(), data.size()});
    (void)result;

    // Test constant-time operations
    bool is_zero = IsAllZeros(ByteSpan{data.data(), data.size()});
    (void)is_zero;

    bool has_pattern = HasSuspiciousPattern(ByteSpan{data.data(), data.size()});
    (void)has_pattern;
}

// ============================================================================
// Key Generation Fuzz Target
// ============================================================================

FUZZ_TARGET(keygen_from_seed) {
    // Generate random seed
    auto seed = fdp.ConsumeBytes(64);  // Use larger seed for variety

    if (seed.size() >= 32) {
        auto& scheme = GetSignatureScheme();

        SecretKeyBytes sk;
        PublicKeyBytes pk;

        // Key generation from seed should not crash
        CryptoError result = scheme.GenerateKeyPairFromSeed(
            ByteSpan{seed.data(), seed.size()}, sk, pk);

        if (result == CryptoError::OK) {
            // Verify key sizes
            if (sk.size() != DILITHIUM5_SK_SIZE ||
                pk.size() != DILITHIUM5_PK_SIZE) {
                // Size mismatch - this would be a bug
                std::abort();
            }

            // Sign and verify a message to ensure key works
            auto message = fdp.ConsumeBytes(100);
            SignatureBytes sig;

            result = scheme.Sign(
                ByteSpan{sk.data(), sk.size()},
                ByteSpan{message.data(), message.size()},
                sig
            );

            if (result == CryptoError::OK) {
                result = scheme.Verify(
                    ByteSpan{pk.data(), pk.size()},
                    ByteSpan{message.data(), message.size()},
                    ByteSpan{sig.data(), sig.size()}
                );

                // Valid key should produce valid signature
                if (result != CryptoError::OK) {
                    // Self-verification failed - this is a bug
                    std::abort();
                }
            }
        }
    }
}

// ============================================================================
// Constant-Time Comparison Fuzz Target
// ============================================================================

FUZZ_TARGET(constant_time_compare) {
    size_t size = fdp.ConsumeIntegralInRange<size_t>(0, 1000);
    auto a = fdp.ConsumeBytes(size);
    auto b = fdp.ConsumeBytes(size);

    // Test constant-time comparison
    bool result = ConstantTimeCompare(
        ByteSpan{a.data(), a.size()},
        ByteSpan{b.data(), b.size()}
    );

    // Verify result matches standard comparison
    bool expected = (a == b);
    if (result != expected) {
        std::abort();  // Bug in constant-time comparison
    }
}
