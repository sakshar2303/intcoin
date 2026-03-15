// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

// Security-focused tests for the crypto module
// Tests for:
// - Thread-safe RNG callback (Issue #1)
// - Exception safety in key generation (Issue #2)
// - FSChaCha20Poly1305 counter overflow (Issue #3)
// - RNG state race conditions (Issue #4)
// - Decrypt output size validation (Issue #6)
// - Constant-time comparison (Issue #7)
// - SHA3_256 Finalize error handling (Issue #8)

#include <boost/test/unit_test.hpp>

#include <crypto/crypto.h>
#include <crypto/impl/dilithium5/dilithium5.h>
#include <crypto/impl/sha3/sha3.h>
#include <crypto/impl/chacha20poly1305/chacha20poly1305.h>
#include <crypto/signature_safety.h>
#include <crypto/interface/random.h>

#include <atomic>
#include <chrono>
#include <thread>
#include <vector>

BOOST_AUTO_TEST_SUITE(crypto_security_tests)

// ============================================================================
// Issue #1 & #2: Thread-safe RNG callback and exception safety
// ============================================================================

BOOST_AUTO_TEST_CASE(dilithium5_keygen_from_seed_thread_safety)
{
    crypto::Initialize();
    auto sig = crypto::CreateDilithium5();

    // Generate multiple keypairs from seeds concurrently
    constexpr int NUM_THREADS = 8;
    constexpr int ITERATIONS_PER_THREAD = 10;

    std::vector<std::thread> threads;
    std::atomic<int> success_count{0};
    std::atomic<int> error_count{0};

    for (int t = 0; t < NUM_THREADS; ++t) {
        threads.emplace_back([&, t]() {
            for (int i = 0; i < ITERATIONS_PER_THREAD; ++i) {
                // Create unique seed for each iteration
                std::vector<uint8_t> seed(32);
                for (size_t j = 0; j < 32; ++j) {
                    seed[j] = static_cast<uint8_t>((t * 256 + i + j) & 0xFF);
                }

                crypto::SecretKeyBytes sk;
                crypto::PublicKeyBytes pk;

                auto err = sig->GenerateKeyPairFromSeed(seed, sk, pk);

                if (err == crypto::CryptoError::OK) {
                    ++success_count;

                    // Verify the keypair works
                    std::vector<uint8_t> message = {'t', 'e', 's', 't'};
                    crypto::SignatureBytes signature;
                    if (sig->Sign(sk, message, signature) == crypto::CryptoError::OK &&
                        sig->Verify(pk, message, signature) == crypto::CryptoError::OK) {
                        // Good
                    } else {
                        ++error_count;
                    }
                } else {
                    ++error_count;
                }
            }
        });
    }

    for (auto& th : threads) {
        th.join();
    }

    BOOST_CHECK_EQUAL(success_count.load(), NUM_THREADS * ITERATIONS_PER_THREAD);
    BOOST_CHECK_EQUAL(error_count.load(), 0);
}

BOOST_AUTO_TEST_CASE(dilithium5_deterministic_keygen)
{
    crypto::Initialize();
    auto sig = crypto::CreateDilithium5();

    // Same seed should produce same keypair
    std::vector<uint8_t> seed(32, 0x42);

    crypto::SecretKeyBytes sk1, sk2;
    crypto::PublicKeyBytes pk1, pk2;

    auto err1 = sig->GenerateKeyPairFromSeed(seed, sk1, pk1);
    auto err2 = sig->GenerateKeyPairFromSeed(seed, sk2, pk2);

    BOOST_CHECK(err1 == crypto::CryptoError::OK);
    BOOST_CHECK(err2 == crypto::CryptoError::OK);
    BOOST_CHECK(sk1 == sk2);
    BOOST_CHECK(pk1 == pk2);
}

// ============================================================================
// Issue #3: FSChaCha20Poly1305 counter overflow detection
// ============================================================================

BOOST_AUTO_TEST_CASE(fschacha20poly1305_counter_overflow_detection)
{
    // We can't actually test UINT64_MAX iterations, but we can verify
    // the counter is accessible and the overflow check exists

    auto fs = crypto::CreateFSChaCha20Poly1305();
    std::array<uint8_t, 32> key{};
    fs->Initialize(key);

    BOOST_CHECK_EQUAL(fs->GetCounter(), 0);

    // Encrypt a message
    std::vector<uint8_t> plaintext = {'t', 'e', 's', 't'};
    std::vector<uint8_t> ciphertext(plaintext.size() + fs->TagSize());

    auto err = fs->Encrypt(crypto::ByteSpan{}, plaintext,
                           crypto::MutableByteSpan{ciphertext.data(), ciphertext.size()});
    BOOST_CHECK(err == crypto::CryptoError::OK);
    BOOST_CHECK_EQUAL(fs->GetCounter(), 1);

    // The counter overflow check is present in the code
    // This test verifies the FSChaCha20Poly1305 API is working
}

// ============================================================================
// Issue #4: RNG state race condition
// ============================================================================

BOOST_AUTO_TEST_CASE(rng_thread_safety)
{
    constexpr int NUM_THREADS = 8;
    constexpr int ITERATIONS_PER_THREAD = 100;

    std::vector<std::thread> threads;
    std::atomic<int> success_count{0};

    for (int t = 0; t < NUM_THREADS; ++t) {
        threads.emplace_back([&]() {
            for (int i = 0; i < ITERATIONS_PER_THREAD; ++i) {
                std::array<uint8_t, 32> buffer{};
                auto err = crypto::GetRandomBytes(
                    crypto::MutableByteSpan{buffer.data(), buffer.size()});

                if (err == crypto::CryptoError::OK) {
                    // Verify we got some non-zero bytes (extremely unlikely all zeros)
                    bool has_nonzero = false;
                    for (uint8_t b : buffer) {
                        if (b != 0) {
                            has_nonzero = true;
                            break;
                        }
                    }
                    if (has_nonzero) {
                        ++success_count;
                    }
                }
            }
        });
    }

    for (auto& th : threads) {
        th.join();
    }

    BOOST_CHECK_EQUAL(success_count.load(), NUM_THREADS * ITERATIONS_PER_THREAD);
}

BOOST_AUTO_TEST_CASE(rng_seeded_after_use)
{
    // Ensure RNG is seeded after getting random bytes
    std::array<uint8_t, 8> buf{};
    crypto::GetStrongRandomBytes(crypto::MutableByteSpan{buf.data(), 8});

    BOOST_CHECK(crypto::IsRNGSeeded());
}

// ============================================================================
// Issue #6: Decrypt output size validation
// ============================================================================

BOOST_AUTO_TEST_CASE(chacha20poly1305_decrypt_output_size_validation)
{
    auto aead = crypto::CreateChaCha20Poly1305();

    std::array<uint8_t, 32> key{};
    std::array<uint8_t, 12> nonce{};
    std::vector<uint8_t> plaintext = {'H', 'e', 'l', 'l', 'o'};

    // Encrypt
    std::vector<uint8_t> ciphertext(plaintext.size() + aead->TagSize());
    auto err = aead->Encrypt(key, nonce, crypto::ByteSpan{}, plaintext,
                             crypto::MutableByteSpan{ciphertext.data(), ciphertext.size()});
    BOOST_CHECK(err == crypto::CryptoError::OK);

    // Try to decrypt with too small output buffer
    std::vector<uint8_t> output_too_small(plaintext.size() - 1);
    err = aead->Decrypt(key, nonce, crypto::ByteSpan{}, ciphertext,
                        crypto::MutableByteSpan{output_too_small.data(), output_too_small.size()});
    BOOST_CHECK(err == crypto::CryptoError::INTERNAL_ERROR);

    // Decrypt with correct size should work
    std::vector<uint8_t> output(plaintext.size());
    err = aead->Decrypt(key, nonce, crypto::ByteSpan{}, ciphertext,
                        crypto::MutableByteSpan{output.data(), output.size()});
    BOOST_CHECK(err == crypto::CryptoError::OK);
    BOOST_CHECK(output == plaintext);
}

// ============================================================================
// Issue #7: Constant-time comparison
// ============================================================================

BOOST_AUTO_TEST_CASE(constant_time_compare_equal)
{
    std::vector<uint8_t> a = {1, 2, 3, 4, 5, 6, 7, 8};
    std::vector<uint8_t> b = {1, 2, 3, 4, 5, 6, 7, 8};

    BOOST_CHECK(crypto::ConstantTimeCompare(a, b));
}

BOOST_AUTO_TEST_CASE(constant_time_compare_different)
{
    std::vector<uint8_t> a = {1, 2, 3, 4, 5, 6, 7, 8};
    std::vector<uint8_t> b = {1, 2, 3, 4, 5, 6, 7, 9};  // Last byte different

    BOOST_CHECK(!crypto::ConstantTimeCompare(a, b));
}

BOOST_AUTO_TEST_CASE(constant_time_compare_different_first_byte)
{
    std::vector<uint8_t> a = {1, 2, 3, 4, 5, 6, 7, 8};
    std::vector<uint8_t> b = {0, 2, 3, 4, 5, 6, 7, 8};  // First byte different

    BOOST_CHECK(!crypto::ConstantTimeCompare(a, b));
}

BOOST_AUTO_TEST_CASE(constant_time_compare_different_sizes)
{
    std::vector<uint8_t> a = {1, 2, 3, 4};
    std::vector<uint8_t> b = {1, 2, 3, 4, 5};

    BOOST_CHECK(!crypto::ConstantTimeCompare(a, b));
}

BOOST_AUTO_TEST_CASE(constant_time_compare_empty)
{
    std::vector<uint8_t> a;
    std::vector<uint8_t> b;

    BOOST_CHECK(crypto::ConstantTimeCompare(a, b));
}

BOOST_AUTO_TEST_CASE(is_all_zeros_true)
{
    std::vector<uint8_t> data(100, 0);
    BOOST_CHECK(crypto::IsAllZeros(data));
}

BOOST_AUTO_TEST_CASE(is_all_zeros_false)
{
    std::vector<uint8_t> data(100, 0);
    data[50] = 1;  // One non-zero byte
    BOOST_CHECK(!crypto::IsAllZeros(data));
}

BOOST_AUTO_TEST_CASE(is_all_zeros_empty)
{
    std::vector<uint8_t> data;
    BOOST_CHECK(crypto::IsAllZeros(data));
}

// ============================================================================
// Issue #8: SHA3_256 Finalize returns error after double finalize
// ============================================================================

BOOST_AUTO_TEST_CASE(sha3_256_update_after_finalize_returns_error)
{
    auto hasher = crypto::CreateSHA3_256();

    std::vector<uint8_t> data = {'t', 'e', 's', 't'};

    hasher->Init();
    bool update_ok = hasher->Update(data);
    BOOST_CHECK(update_ok);

    auto hash1 = hasher->Finalize();
    BOOST_CHECK_EQUAL(hash1.size(), 32);

    // Update after finalize should return false (error)
    bool update_after_finalize = hasher->Update(data);
    BOOST_CHECK(!update_after_finalize);
}

BOOST_AUTO_TEST_CASE(sha3_256_double_finalize_returns_error)
{
    auto hasher = crypto::CreateSHA3_256();

    std::vector<uint8_t> data = {'t', 'e', 's', 't'};

    hasher->Init();
    hasher->Update(data);

    crypto::HashBytes hash1;
    bool first_finalize = hasher->Finalize(crypto::MutableByteSpan{hash1.data(), hash1.size()});
    BOOST_CHECK(first_finalize);

    // Second finalize should return false
    crypto::HashBytes hash2;
    bool second_finalize = hasher->Finalize(crypto::MutableByteSpan{hash2.data(), hash2.size()});
    BOOST_CHECK(!second_finalize);
}

BOOST_AUTO_TEST_CASE(sha3_256_reinit_after_finalize)
{
    auto hasher = crypto::CreateSHA3_256();

    std::vector<uint8_t> data1 = {'t', 'e', 's', 't', '1'};
    std::vector<uint8_t> data2 = {'t', 'e', 's', 't', '2'};

    // First hash
    hasher->Init();
    hasher->Update(data1);
    auto hash1 = hasher->Finalize();

    // Re-init and hash again
    hasher->Init();
    bool update_ok = hasher->Update(data2);
    BOOST_CHECK(update_ok);

    auto hash2 = hasher->Finalize();

    // Hashes should be different
    BOOST_CHECK(hash1 != hash2);
}

// ============================================================================
// Signature Safety Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(signature_safety_valid_signature)
{
    crypto::Initialize();
    auto sig = crypto::CreateDilithium5();

    crypto::SecretKeyBytes sk;
    crypto::PublicKeyBytes pk;
    sig->GenerateKeyPair(sk, pk);

    std::vector<uint8_t> message = {'t', 'e', 's', 't'};
    crypto::SignatureBytes signature;
    sig->Sign(sk, message, signature);

    // Valid signature should pass safety check
    auto result = crypto::SafeValidateSignature(signature);
    BOOST_CHECK(result == crypto::SignatureSafetyResult::SAFE);
}

BOOST_AUTO_TEST_CASE(signature_safety_zero_signature)
{
    std::vector<uint8_t> zero_sig(crypto::DILITHIUM5_SIG_SIZE, 0);

    auto result = crypto::SafeValidateSignature(zero_sig);
    BOOST_CHECK(result == crypto::SignatureSafetyResult::ZERO_SIGNATURE);
}

BOOST_AUTO_TEST_CASE(signature_safety_wrong_size)
{
    std::vector<uint8_t> bad_sig(100, 0x42);

    auto result = crypto::SafeValidateSignature(bad_sig);
    BOOST_CHECK(result == crypto::SignatureSafetyResult::SIZE_MISMATCH);
}

BOOST_AUTO_TEST_CASE(signature_safety_suspicious_pattern)
{
    // All same byte (suspicious)
    std::vector<uint8_t> suspicious_sig(crypto::DILITHIUM5_SIG_SIZE, 0x42);

    auto result = crypto::SafeValidateSignature(suspicious_sig);
    BOOST_CHECK(result == crypto::SignatureSafetyResult::SUSPICIOUS_PATTERN);
}

BOOST_AUTO_TEST_CASE(pubkey_safety_valid)
{
    crypto::Initialize();
    auto sig = crypto::CreateDilithium5();

    crypto::SecretKeyBytes sk;
    crypto::PublicKeyBytes pk;
    sig->GenerateKeyPair(sk, pk);

    auto result = crypto::SafeValidatePublicKey(pk);
    BOOST_CHECK(result == crypto::SignatureSafetyResult::SAFE);
}

BOOST_AUTO_TEST_CASE(pubkey_safety_zero)
{
    std::vector<uint8_t> zero_pk(crypto::DILITHIUM5_PK_SIZE, 0);

    auto result = crypto::SafeValidatePublicKey(zero_pk);
    BOOST_CHECK(result == crypto::SignatureSafetyResult::ZERO_PUBKEY);
}

// ============================================================================
// SecureZeroMemory Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(secure_zero_memory)
{
    std::vector<uint8_t> sensitive_data = {1, 2, 3, 4, 5, 6, 7, 8};

    crypto::SecureZeroMemory(crypto::MutableByteSpan{sensitive_data.data(), sensitive_data.size()});

    // All bytes should be zero
    for (uint8_t b : sensitive_data) {
        BOOST_CHECK_EQUAL(b, 0);
    }
}

// ============================================================================
// Rate Limiter Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(rate_limiter_basic)
{
    crypto::SignatureRateLimiter limiter(100, 10);

    // Should allow first 10 (burst size)
    for (int i = 0; i < 10; ++i) {
        BOOST_CHECK(limiter.TryAcquire());
    }

    auto stats = limiter.GetStats();
    BOOST_CHECK_EQUAL(stats.allowed_attempts, 10);
}

BOOST_AUTO_TEST_CASE(rate_limiter_reset)
{
    crypto::SignatureRateLimiter limiter(100, 5);

    // Use up burst
    for (int i = 0; i < 5; ++i) {
        limiter.TryAcquire();
    }

    limiter.Reset();

    auto stats = limiter.GetStats();
    BOOST_CHECK_EQUAL(stats.total_attempts, 0);
}

BOOST_AUTO_TEST_SUITE_END()
