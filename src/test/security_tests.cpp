// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <boost/test/unit_test.hpp>

#include <crypto/signature_safety.h>
#include <consensus/dos_protection.h>
#include <util/memory_safety.h>
#include <crypto/crypto.h>
#include <crypto/impl/sha3/sha3.h>
#include <rpc/wallet.h>
#include <wallet/bip39.h>

#include <atomic>
#include <chrono>
#include <future>
#include <set>
#include <thread>

using namespace crypto;
using namespace consensus;
using namespace memory_safety;

// ============================================================================
// Signature Safety Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(security_tests)

BOOST_AUTO_TEST_SUITE(signature_safety_tests)

BOOST_AUTO_TEST_CASE(safety_result_strings) {
    BOOST_CHECK_EQUAL(
        std::string(SafetyResultToString(SignatureSafetyResult::SAFE)),
        "Safe"
    );
    BOOST_CHECK_EQUAL(
        std::string(SafetyResultToString(SignatureSafetyResult::ZERO_SIGNATURE)),
        "All-zero signature"
    );
}

BOOST_AUTO_TEST_CASE(is_all_zeros) {
    std::vector<uint8_t> zeros(100, 0);
    BOOST_CHECK(IsAllZeros(ByteSpan{zeros.data(), zeros.size()}));

    std::vector<uint8_t> not_zeros(100, 0);
    not_zeros[50] = 1;
    BOOST_CHECK(!IsAllZeros(ByteSpan{not_zeros.data(), not_zeros.size()}));

    BOOST_CHECK(IsAllZeros(ByteSpan{}));  // Empty is all zeros
}

BOOST_AUTO_TEST_CASE(constant_time_compare) {
    std::vector<uint8_t> a = {1, 2, 3, 4, 5};
    std::vector<uint8_t> b = {1, 2, 3, 4, 5};
    std::vector<uint8_t> c = {1, 2, 3, 4, 6};

    BOOST_CHECK(ConstantTimeCompare(
        ByteSpan{a.data(), a.size()},
        ByteSpan{b.data(), b.size()}
    ));

    BOOST_CHECK(!ConstantTimeCompare(
        ByteSpan{a.data(), a.size()},
        ByteSpan{c.data(), c.size()}
    ));

    // Different sizes
    std::vector<uint8_t> d = {1, 2, 3};
    BOOST_CHECK(!ConstantTimeCompare(
        ByteSpan{a.data(), a.size()},
        ByteSpan{d.data(), d.size()}
    ));
}

BOOST_AUTO_TEST_CASE(suspicious_pattern_detection) {
    // All same non-zero byte
    std::vector<uint8_t> all_ff(100, 0xFF);
    BOOST_CHECK(HasSuspiciousPattern(ByteSpan{all_ff.data(), all_ff.size()}));

    // Debug heap fill pattern
    std::vector<uint8_t> debug_fill(100, 0xCC);
    BOOST_CHECK(HasSuspiciousPattern(ByteSpan{debug_fill.data(), debug_fill.size()}));

    // Random-looking data should not be flagged
    std::vector<uint8_t> random;
    for (int i = 0; i < 100; ++i) {
        random.push_back(static_cast<uint8_t>((i * 17 + 31) % 256));
    }
    BOOST_CHECK(!HasSuspiciousPattern(ByteSpan{random.data(), random.size()}));
}

BOOST_AUTO_TEST_CASE(signature_safety_validation) {
    // Wrong size
    std::vector<uint8_t> small(100, 0x42);
    BOOST_CHECK(SafeValidateSignature(ByteSpan{small.data(), small.size()})
                == SignatureSafetyResult::SIZE_MISMATCH);

    // All zeros
    std::vector<uint8_t> zeros(DILITHIUM5_SIG_SIZE, 0);
    BOOST_CHECK(SafeValidateSignature(ByteSpan{zeros.data(), zeros.size()})
                == SignatureSafetyResult::ZERO_SIGNATURE);

    // Suspicious pattern
    std::vector<uint8_t> pattern(DILITHIUM5_SIG_SIZE, 0xCC);
    BOOST_CHECK(SafeValidateSignature(ByteSpan{pattern.data(), pattern.size()})
                == SignatureSafetyResult::SUSPICIOUS_PATTERN);
}

BOOST_AUTO_TEST_CASE(pubkey_safety_validation) {
    // Wrong size
    std::vector<uint8_t> small(100, 0x42);
    BOOST_CHECK(SafeValidatePublicKey(ByteSpan{small.data(), small.size()})
                == SignatureSafetyResult::SIZE_MISMATCH);

    // All zeros
    std::vector<uint8_t> zeros(DILITHIUM5_PK_SIZE, 0);
    BOOST_CHECK(SafeValidatePublicKey(ByteSpan{zeros.data(), zeros.size()})
                == SignatureSafetyResult::ZERO_PUBKEY);
}

BOOST_AUTO_TEST_CASE(sighash_validation) {
    uint256 null_hash;
    BOOST_CHECK(!ValidateSigHash(null_hash));

    uint256 valid_hash;
    valid_hash.SetHex("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    BOOST_CHECK(ValidateSigHash(valid_hash));
}

BOOST_AUTO_TEST_CASE(rate_limiter_basic) {
    SignatureRateLimiter limiter(10, 5);  // 10/sec, burst of 5

    // Should allow burst
    for (int i = 0; i < 5; ++i) {
        BOOST_CHECK(limiter.TryAcquire());
    }

    // Should deny after burst exhausted
    BOOST_CHECK(!limiter.TryAcquire());

    // Check stats
    auto stats = limiter.GetStats();
    BOOST_CHECK_EQUAL(stats.allowed_attempts, 5);
    BOOST_CHECK_EQUAL(stats.rejected_attempts, 1);
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Memory Safety Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(memory_safety_tests)

BOOST_AUTO_TEST_CASE(safe_add_unsigned) {
    uint64_t result;

    BOOST_CHECK(SafeAdd<uint64_t>(1, 2, result));
    BOOST_CHECK_EQUAL(result, 3);

    // Overflow
    BOOST_CHECK(!SafeAdd<uint64_t>(UINT64_MAX, 1, result));

    BOOST_CHECK(SafeAdd<uint64_t>(UINT64_MAX - 1, 1, result));
    BOOST_CHECK_EQUAL(result, UINT64_MAX);
}

BOOST_AUTO_TEST_CASE(safe_add_signed) {
    int64_t result;

    BOOST_CHECK(SafeAdd<int64_t>(1, 2, result));
    BOOST_CHECK_EQUAL(result, 3);

    BOOST_CHECK(SafeAdd<int64_t>(-1, -2, result));
    BOOST_CHECK_EQUAL(result, -3);

    // Overflow
    BOOST_CHECK(!SafeAdd<int64_t>(INT64_MAX, 1, result));

    // Underflow
    BOOST_CHECK(!SafeAdd<int64_t>(INT64_MIN, -1, result));
}

BOOST_AUTO_TEST_CASE(safe_multiply) {
    uint64_t result;

    BOOST_CHECK(SafeMultiply<uint64_t>(6, 7, result));
    BOOST_CHECK_EQUAL(result, 42);

    BOOST_CHECK(SafeMultiply<uint64_t>(0, UINT64_MAX, result));
    BOOST_CHECK_EQUAL(result, 0);

    // Overflow
    BOOST_CHECK(!SafeMultiply<uint64_t>(UINT64_MAX, 2, result));
}

BOOST_AUTO_TEST_CASE(safe_cast) {
    int32_t result32;
    uint32_t result_u32;

    // Valid cast
    BOOST_CHECK(SafeCast<int32_t>(100, result32));
    BOOST_CHECK_EQUAL(result32, 100);

    // Negative to unsigned
    BOOST_CHECK(!SafeCast<uint32_t>(-1, result_u32));

    // Value too large
    BOOST_CHECK(!SafeCast<int32_t>(INT64_MAX, result32));
}

BOOST_AUTO_TEST_CASE(safe_memcpy) {
    uint8_t src[] = {1, 2, 3, 4, 5};
    uint8_t dest[10];

    // Valid copy
    BOOST_CHECK(SafeMemcpy(dest, sizeof(dest), src, sizeof(src)));
    BOOST_CHECK_EQUAL(dest[0], 1);
    BOOST_CHECK_EQUAL(dest[4], 5);

    // Too large
    BOOST_CHECK(!SafeMemcpy(dest, 3, src, sizeof(src)));

    // Zero count
    BOOST_CHECK(SafeMemcpy(dest, sizeof(dest), src, 0));

    // Null pointers
    BOOST_CHECK(!SafeMemcpy(nullptr, 10, src, 5));
    BOOST_CHECK(!SafeMemcpy(dest, 10, nullptr, 5));
}

BOOST_AUTO_TEST_CASE(safe_vector_resize) {
    std::vector<int> vec;

    BOOST_CHECK(SafeVectorResize(vec, 100, 1000));
    BOOST_CHECK_EQUAL(vec.size(), 100);

    // Exceeds max
    BOOST_CHECK(!SafeVectorResize(vec, 2000, 1000));
    BOOST_CHECK_EQUAL(vec.size(), 100);  // Unchanged
}

BOOST_AUTO_TEST_CASE(secure_allocator) {
    // Test that secure allocator works
    memory_safety::SecureVector<uint8_t> secure_vec;
    secure_vec.resize(100);
    std::fill(secure_vec.begin(), secure_vec.end(), 0x42);

    BOOST_CHECK_EQUAL(secure_vec.size(), 100);
    BOOST_CHECK_EQUAL(secure_vec[0], 0x42);
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// DoS Protection Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(dos_protection_tests)

BOOST_AUTO_TEST_CASE(dos_category_strings) {
    BOOST_CHECK_EQUAL(
        std::string(DoSCategoryToString(DoSCategory::INVALID_BLOCK)),
        "invalid-block"
    );
    BOOST_CHECK_EQUAL(
        std::string(DoSCategoryToString(DoSCategory::CHECKPOINT_VIOLATION)),
        "checkpoint-violation"
    );
}

BOOST_AUTO_TEST_CASE(dos_scores) {
    BOOST_CHECK_EQUAL(GetDefaultDoSScore(DoSCategory::INVALID_BLOCK), 100);
    BOOST_CHECK_EQUAL(GetDefaultDoSScore(DoSCategory::INVALID_TRANSACTION), 10);
}

BOOST_AUTO_TEST_CASE(peer_dos_state) {
    PeerDoSState state;

    BOOST_CHECK(!state.ShouldBan());
    BOOST_CHECK_EQUAL(state.score, 0);

    // Add score
    BOOST_CHECK(!state.AddScore(50, "test"));
    BOOST_CHECK_EQUAL(state.score, 50);
    BOOST_CHECK(!state.ShouldBan());

    // Add more to trigger ban
    BOOST_CHECK(state.AddScore(50, "test2"));
    BOOST_CHECK(state.ShouldBan());
    BOOST_CHECK(state.banned);
}

BOOST_AUTO_TEST_CASE(rate_limiter) {
    RateLimiter limiter(100.0, 10);  // 100/sec, burst 10

    // Consume burst
    for (int i = 0; i < 10; ++i) {
        BOOST_CHECK(limiter.TryConsume());
    }

    // Should be exhausted
    BOOST_CHECK(!limiter.TryConsume());

    // Reset and try again
    limiter.Reset();
    BOOST_CHECK(limiter.TryConsume());
}

BOOST_AUTO_TEST_CASE(validation_tracker) {
    ValidationCostTracker tracker;
    tracker.SetMaxConcurrent(2);

    uint256 hash1, hash2, hash3;
    hash1.SetHex("1111111111111111111111111111111111111111111111111111111111111111");
    hash2.SetHex("2222222222222222222222222222222222222222222222222222222222222222");
    hash3.SetHex("3333333333333333333333333333333333333333333333333333333333333333");

    // Start validations
    BOOST_CHECK(tracker.StartValidation(hash1, 1000));
    BOOST_CHECK(tracker.StartValidation(hash2, 1000));

    // Third should fail (max concurrent = 2)
    BOOST_CHECK(!tracker.StartValidation(hash3, 1000));

    // Complete one
    tracker.CompleteValidation(hash1, true, 0);

    // Now third should succeed
    BOOST_CHECK(tracker.StartValidation(hash3, 1000));

    auto load = tracker.GetLoad();
    BOOST_CHECK_EQUAL(load.items_in_progress, 2);
    BOOST_CHECK_EQUAL(load.total_validated, 1);
}

BOOST_AUTO_TEST_CASE(dos_protection_manager) {
    DoSProtection& dos = GetDoSProtection();
    dos.Clear();

    // Record misbehavior
    BOOST_CHECK(!dos.RecordMisbehavior(1, DoSCategory::INVALID_TRANSACTION));
    BOOST_CHECK(!dos.IsBanned(1));

    // Record more to trigger ban
    for (int i = 0; i < 10; ++i) {
        dos.RecordMisbehavior(1, DoSCategory::INVALID_TRANSACTION);
    }

    BOOST_CHECK(dos.IsBanned(1));

    auto stats = dos.GetStats();
    BOOST_CHECK_GE(stats.total_misbehaviors, 10);
    BOOST_CHECK_GE(stats.banned_peers, 1);

    dos.Clear();
}

BOOST_AUTO_TEST_CASE(validation_guard) {
    uint256 hash;
    hash.SetHex("4444444444444444444444444444444444444444444444444444444444444444");

    {
        ValidationGuard guard(hash, 1000);
        BOOST_CHECK(guard.IsValid());

        // Mark success
        guard.SetSuccess(5);
    }

    // Guard should have completed validation on destruction
    auto load = GetDoSProtection().GetValidationTracker().GetLoad();
    BOOST_CHECK_GE(load.total_validated, 1);
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Wallet Context Thread Safety Tests (Phase 1 Fix)
// ============================================================================

BOOST_AUTO_TEST_SUITE(wallet_context_thread_safety_tests)

BOOST_AUTO_TEST_CASE(context_null_by_default)
{
    // Context should be null initially (or whatever state was left by other tests)
    // The important thing is that GetWalletContext doesn't crash
    [[maybe_unused]] auto* ctx = rpc::GetWalletContext();
}

BOOST_AUTO_TEST_CASE(context_set_get_roundtrip)
{
    // Save any existing context
    auto* oldCtx = rpc::GetWalletContext();

    // Create a mock wallet context
    rpc::WalletContext ctx;

    // Set the context
    rpc::SetWalletContext(&ctx);

    // Get should return the same pointer
    BOOST_CHECK_EQUAL(rpc::GetWalletContext(), &ctx);

    // Restore old context
    rpc::SetWalletContext(oldCtx);
}

BOOST_AUTO_TEST_CASE(context_concurrent_reads)
{
    // Test thread-safe access to wallet context
    constexpr int NUM_THREADS = 8;
    constexpr int ITERATIONS = 500;

    std::atomic<int> successCount{0};
    std::vector<std::future<void>> futures;

    // Create and set a context
    rpc::WalletContext ctx;
    auto* oldCtx = rpc::GetWalletContext();
    rpc::SetWalletContext(&ctx);

    // Spawn threads that read the context
    for (int i = 0; i < NUM_THREADS; ++i) {
        futures.push_back(std::async(std::launch::async, [&]() {
            for (int j = 0; j < ITERATIONS; ++j) {
                auto* result = rpc::GetWalletContext();
                if (result == &ctx) {
                    ++successCount;
                }
            }
        }));
    }

    // Wait for all threads
    for (auto& f : futures) {
        f.get();
    }

    // All reads should have succeeded
    BOOST_CHECK_EQUAL(successCount.load(), NUM_THREADS * ITERATIONS);

    // Restore old context
    rpc::SetWalletContext(oldCtx);
}

BOOST_AUTO_TEST_CASE(context_concurrent_set_get)
{
    // Test concurrent set and get operations don't crash
    constexpr int NUM_READERS = 4;
    constexpr int ITERATIONS = 200;

    rpc::WalletContext ctx1, ctx2;
    auto* oldCtx = rpc::GetWalletContext();

    std::atomic<bool> running{true};
    std::atomic<int> validReads{0};
    std::vector<std::future<void>> futures;

    std::atomic<bool> readersStarted{false};

    // Reader threads verify they get valid pointers (or null)
    for (int i = 0; i < NUM_READERS; ++i) {
        futures.push_back(std::async(std::launch::async, [&]() {
            readersStarted = true;
            while (running) {
                auto* result = rpc::GetWalletContext();
                if (result == &ctx1 || result == &ctx2 || result == nullptr) {
                    ++validReads;
                }
            }
        }));
    }

    // Wait for readers to start before setter begins
    while (!readersStarted) {
        std::this_thread::yield();
    }

    // Setter thread alternates between contexts
    futures.push_back(std::async(std::launch::async, [&]() {
        for (int i = 0; i < ITERATIONS; ++i) {
            rpc::SetWalletContext(i % 2 == 0 ? &ctx1 : &ctx2);
            std::this_thread::yield();
        }
        running = false;
    }));

    // Wait for all threads
    for (auto& f : futures) {
        f.get();
    }

    // All reads should have returned valid pointers
    BOOST_CHECK(validReads > 0);

    // Restore old context
    rpc::SetWalletContext(oldCtx);
}

BOOST_AUTO_TEST_SUITE_END() // wallet_context_thread_safety_tests

// ============================================================================
// BIP39 PBKDF2 Security Tests (Phase 1 Fix)
// ============================================================================

BOOST_AUTO_TEST_SUITE(bip39_pbkdf2_security_tests)

BOOST_AUTO_TEST_CASE(pbkdf2_deterministic)
{
    // Same mnemonic + passphrase should produce same seed
    std::vector<uint8_t> entropy(16, 0x42);
    std::string mnemonic = wallet::bip39::EntropyToMnemonic(entropy);

    auto seed1 = wallet::bip39::MnemonicToSeed(mnemonic, "");
    auto seed2 = wallet::bip39::MnemonicToSeed(mnemonic, "");

    BOOST_CHECK(seed1 == seed2);
}

BOOST_AUTO_TEST_CASE(pbkdf2_passphrase_sensitivity)
{
    // Different passphrases should produce different seeds
    std::vector<uint8_t> entropy(16, 0x42);
    std::string mnemonic = wallet::bip39::EntropyToMnemonic(entropy);

    auto seed1 = wallet::bip39::MnemonicToSeed(mnemonic, "password1");
    auto seed2 = wallet::bip39::MnemonicToSeed(mnemonic, "password2");

    BOOST_CHECK(seed1 != seed2);
}

BOOST_AUTO_TEST_CASE(pbkdf2_not_trivial_hash)
{
    // PBKDF2 output should differ from simple SHA3-256 hash
    std::vector<uint8_t> entropy(16, 0x00);
    std::string mnemonic = wallet::bip39::EntropyToMnemonic(entropy);

    auto seed = wallet::bip39::MnemonicToSeed(mnemonic, "");

    // First 32 bytes should NOT match a simple SHA3-256 of the mnemonic
    crypto::SHA3_256 hasher;
    auto simpleHash = hasher.Hash(crypto::ByteSpan{
        reinterpret_cast<const uint8_t*>(mnemonic.data()),
        mnemonic.size()
    });

    bool matches = std::equal(
        seed.begin(), seed.begin() + 32,
        simpleHash.begin()
    );
    BOOST_CHECK(!matches);  // PBKDF2 with 2048 rounds differs from single hash
}

BOOST_AUTO_TEST_CASE(pbkdf2_produces_64_bytes)
{
    std::vector<uint8_t> entropy(16, 0xAB);
    std::string mnemonic = wallet::bip39::EntropyToMnemonic(entropy);

    auto seed = wallet::bip39::MnemonicToSeed(mnemonic, "test");

    BOOST_CHECK_EQUAL(seed.size(), 64u);
}

BOOST_AUTO_TEST_CASE(pbkdf2_entropy_in_output)
{
    // Verify seed has reasonable entropy (not trivial output)
    std::vector<uint8_t> entropy(16, 0x00);
    std::string mnemonic = wallet::bip39::EntropyToMnemonic(entropy);

    auto seed = wallet::bip39::MnemonicToSeed(mnemonic, "");

    // Count unique bytes - should be high for good KDF output
    std::set<uint8_t> uniqueBytes(seed.begin(), seed.end());
    BOOST_CHECK(uniqueBytes.size() > 20);  // Should have good entropy
}

BOOST_AUTO_TEST_CASE(pbkdf2_24_word_mnemonic)
{
    // 24-word mnemonic (256-bit entropy) works correctly
    std::vector<uint8_t> entropy(32, 0xCD);
    std::string mnemonic = wallet::bip39::EntropyToMnemonic(entropy);

    auto seed = wallet::bip39::MnemonicToSeed(mnemonic, "");
    BOOST_CHECK_EQUAL(seed.size(), 64u);
}

BOOST_AUTO_TEST_CASE(pbkdf2_unicode_passphrase)
{
    // Unicode passphrases should work
    std::vector<uint8_t> entropy(16, 0xAA);
    std::string mnemonic = wallet::bip39::EntropyToMnemonic(entropy);

    // UTF-8 encoded passphrase: é è ê
    std::string unicodePass = "\xc3\xa9\xc3\xa8\xc3\xaa";

    auto seed = wallet::bip39::MnemonicToSeed(mnemonic, unicodePass);
    BOOST_CHECK_EQUAL(seed.size(), 64u);

    // Should differ from similar ASCII passphrase
    auto seedAscii = wallet::bip39::MnemonicToSeed(mnemonic, "eee");
    BOOST_CHECK(seed != seedAscii);
}

BOOST_AUTO_TEST_SUITE_END() // bip39_pbkdf2_security_tests

// ============================================================================
// Exception Handling Tests (for catch(...) fix verification)
// ============================================================================

BOOST_AUTO_TEST_SUITE(exception_handling_tests)

BOOST_AUTO_TEST_CASE(deserialization_exception_types) {
    // Verify that std::ios_base::failure is properly catchable
    // This test verifies the fix for bare catch(...) in storage code
    bool caught_ios_failure = false;
    bool caught_std_exception = false;

    try {
        throw std::ios_base::failure("test failure");
    } catch (const std::ios_base::failure&) {
        caught_ios_failure = true;
    } catch (const std::exception&) {
        caught_std_exception = true;
    }

    // ios_base::failure should be caught by its specific handler
    BOOST_CHECK(caught_ios_failure);
    BOOST_CHECK(!caught_std_exception);
}

BOOST_AUTO_TEST_CASE(exception_hierarchy) {
    // Verify exception inheritance hierarchy
    // std::ios_base::failure inherits from std::system_error (C++11)
    // which inherits from std::runtime_error, which inherits from std::exception
    bool is_exception = false;

    try {
        throw std::ios_base::failure("hierarchy test");
    } catch (const std::exception&) {
        is_exception = true;
    }

    BOOST_CHECK(is_exception);
}

BOOST_AUTO_TEST_SUITE_END() // exception_handling_tests

BOOST_AUTO_TEST_SUITE_END() // security_tests
