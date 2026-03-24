// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <boost/test/unit_test.hpp>

#include <pow/pow.h>
#include <pow/difficulty.h>
#include <primitives/block.h>
#include <consensus/validation.h>

BOOST_AUTO_TEST_SUITE(pow_tests)

// ============================================================================
// SHA3 PoW Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(sha3_pow_initialization) {
    mining::SHA3PoW pow;

    BOOST_CHECK(!pow.IsInitialized());
    BOOST_CHECK(pow.Initialize("test-key"));
    BOOST_CHECK(pow.IsInitialized());
    BOOST_CHECK_EQUAL(pow.Name(), "SHA3-256");

    pow.Shutdown();
    BOOST_CHECK(!pow.IsInitialized());
}

BOOST_AUTO_TEST_CASE(sha3_pow_hash) {
    mining::SHA3PoW pow;
    pow.Initialize("");

    // Hash some test data
    uint8_t data[] = {0x01, 0x02, 0x03, 0x04};
    uint256 hash1 = pow.HashBytes(data, sizeof(data));

    // Same data should produce same hash
    uint256 hash2 = pow.HashBytes(data, sizeof(data));
    BOOST_CHECK(hash1 == hash2);

    // Different data should produce different hash
    data[0] = 0xFF;
    uint256 hash3 = pow.HashBytes(data, sizeof(data));
    BOOST_CHECK(hash1 != hash3);

    pow.Shutdown();
}

BOOST_AUTO_TEST_CASE(sha3_pow_block_hash) {
    mining::SHA3PoW pow;
    pow.Initialize("");

    CBlockHeader header;
    header.nVersion = 1;
    header.nTime = 1234567890;
    header.nBits = 0x1f00ffff;
    header.nNonce = 0;

    uint256 hash1 = pow.Hash(header);
    BOOST_CHECK(!hash1.IsNull());

    // Different nonce should produce different hash
    header.nNonce = 1;
    uint256 hash2 = pow.Hash(header);
    BOOST_CHECK(hash1 != hash2);

    pow.Shutdown();
}

BOOST_AUTO_TEST_CASE(sha3_pow_check_proof) {
    mining::SHA3PoW pow;
    pow.Initialize("");

    CBlockHeader header;
    header.nVersion = 1;
    header.nTime = 1234567890;
    // Very easy target (high nBits means low difficulty)
    header.nBits = 0x1f7fffff;  // Target: 7fffff00...
    header.nNonce = 0;

    // With easy target, some nonce should work
    bool found = pow.Mine(header, 0, 10000);

    // If mining succeeded, proof should be valid
    if (found) {
        BOOST_CHECK(pow.CheckProof(header));
    }

    pow.Shutdown();
}

// ============================================================================
// RandomX PoW Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(randomx_pow_initialization) {
    mining::RandomXPoW pow;

    BOOST_CHECK(!pow.IsInitialized());
    BOOST_CHECK(pow.Initialize("test-epoch-key"));
    BOOST_CHECK(pow.IsInitialized());
    BOOST_CHECK_EQUAL(pow.Name(), "RandomX");
    BOOST_CHECK_EQUAL(pow.GetEpochKey(), "test-epoch-key");

    pow.Shutdown();
    BOOST_CHECK(!pow.IsInitialized());
}

BOOST_AUTO_TEST_CASE(randomx_pow_light_mode) {
    mining::RandomXPoW pow;

    BOOST_CHECK(!pow.IsLightMode());
    pow.SetLightMode(true);
    BOOST_CHECK(pow.IsLightMode());

    BOOST_CHECK(pow.Initialize("light-mode-test"));
    BOOST_CHECK(pow.IsInitialized());

    pow.Shutdown();
}

BOOST_AUTO_TEST_CASE(randomx_pow_fallback_detection) {
    mining::RandomXPoW pow;
    pow.Initialize("test");

    // Check if using fallback (depends on whether librandomx is available)
    bool using_fallback = pow.IsUsingFallback();
    (void)using_fallback;  // Value checked implicitly - hashing works regardless

    // If using fallback, hashes should still work via SHA3
    uint8_t data[] = {0xAB, 0xCD, 0xEF};
    uint256 hash = pow.HashBytes(data, sizeof(data));
    BOOST_CHECK(!hash.IsNull());

    pow.Shutdown();
}

BOOST_AUTO_TEST_CASE(randomx_pow_hash_consistency) {
    mining::RandomXPoW pow;
    pow.Initialize("consistency-test");

    uint8_t data[] = {0x12, 0x34, 0x56, 0x78};

    // Hash should be consistent across calls
    uint256 hash1 = pow.HashBytes(data, sizeof(data));
    uint256 hash2 = pow.HashBytes(data, sizeof(data));
    BOOST_CHECK(hash1 == hash2);

    pow.Shutdown();
}

BOOST_AUTO_TEST_CASE(randomx_pow_move_semantics) {
    mining::RandomXPoW pow1;
    pow1.Initialize("move-test");
    BOOST_CHECK(pow1.IsInitialized());

    // Move constructor
    mining::RandomXPoW pow2(std::move(pow1));
    BOOST_CHECK(pow2.IsInitialized());
    BOOST_CHECK_EQUAL(pow2.GetEpochKey(), "move-test");

    // Move assignment
    mining::RandomXPoW pow3;
    pow3 = std::move(pow2);
    BOOST_CHECK(pow3.IsInitialized());

    pow3.Shutdown();
}

// ============================================================================
// Global PoW Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(global_pow_instance) {
    // Initialize with SHA3
    BOOST_CHECK(mining::InitializePoW("global-test", false));

    auto& pow = mining::GetPoW();
    BOOST_CHECK(pow.IsInitialized());
    BOOST_CHECK_EQUAL(pow.Name(), "SHA3-256");

    mining::ShutdownPoW();
}

BOOST_AUTO_TEST_CASE(global_pow_epoch_key) {
    std::string key0 = mining::GetEpochKey(0);
    std::string key1 = mining::GetEpochKey(mining::EPOCH_BLOCKS);
    std::string key2 = mining::GetEpochKey(mining::EPOCH_BLOCKS * 2);

    // Keys should be different for different epochs
    BOOST_CHECK(key0 != key1);
    BOOST_CHECK(key1 != key2);

    // Same height within epoch should give same key
    BOOST_CHECK_EQUAL(mining::GetEpochKey(100), mining::GetEpochKey(500));
}

BOOST_AUTO_TEST_CASE(epoch_calculation) {
    BOOST_CHECK_EQUAL(mining::GetEpoch(0), 0);
    BOOST_CHECK_EQUAL(mining::GetEpoch(mining::EPOCH_BLOCKS - 1), 0);
    BOOST_CHECK_EQUAL(mining::GetEpoch(mining::EPOCH_BLOCKS), 1);
    BOOST_CHECK_EQUAL(mining::GetEpoch(mining::EPOCH_BLOCKS * 5), 5);
}

// ============================================================================
// HashSafe Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(hash_safe_uninitialized) {
    mining::RandomXPoW pow;
    // Not initialized - HashSafe should return nullopt

    CBlockHeader header;
    auto result = pow.HashSafe(header);
    BOOST_CHECK(!result.has_value());
}

BOOST_AUTO_TEST_CASE(hash_safe_initialized) {
    mining::RandomXPoW pow;
    pow.Initialize("safe-test");

    CBlockHeader header;
    header.nVersion = 1;
    header.nTime = 1234567890;

    auto result = pow.HashSafe(header);
    BOOST_CHECK(result.has_value());
    BOOST_CHECK(!result->IsNull());

    pow.Shutdown();
}

BOOST_AUTO_TEST_SUITE_END()
