// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

/**
 * Security tests for primitives module.
 *
 * Tests security fixes for:
 * - base_blob span constructor validation
 * - Address encoding/decoding bounds checking
 * - Transaction hash caching thread safety
 */

#include <primitives/address.h>
#include <primitives/transaction.h>
#include <primitives/uint256.h>
#include <script/script.h>

#include <boost/test/unit_test.hpp>

#include <atomic>
#include <thread>
#include <vector>

BOOST_AUTO_TEST_SUITE(primitives_security_tests)

// ============================================================================
// base_blob span constructor tests
// ============================================================================

BOOST_AUTO_TEST_CASE(base_blob_span_exact_size)
{
    // Exact size should work
    std::vector<uint8_t> data(32, 0xAB);
    uint256 blob{std::span<const uint8_t>(data)};
    BOOST_CHECK(blob.data()[0] == 0xAB);
    BOOST_CHECK(blob.data()[31] == 0xAB);
}

BOOST_AUTO_TEST_CASE(base_blob_span_wrong_size_throws)
{
    // Too small - should throw
    std::vector<uint8_t> small(16, 0xAB);
    BOOST_CHECK_THROW(
        uint256{std::span<const uint8_t>(small)},
        std::invalid_argument);

    // Too large - should throw
    std::vector<uint8_t> large(64, 0xAB);
    BOOST_CHECK_THROW(
        uint256{std::span<const uint8_t>(large)},
        std::invalid_argument);

    // Empty - should throw
    std::vector<uint8_t> empty;
    BOOST_CHECK_THROW(
        uint256{std::span<const uint8_t>(empty)},
        std::invalid_argument);
}

BOOST_AUTO_TEST_CASE(base_blob_uint160_span_validation)
{
    // uint160 should also validate
    std::vector<uint8_t> correct(20, 0xCD);
    BOOST_CHECK_NO_THROW(uint160{std::span<const uint8_t>(correct)});

    std::vector<uint8_t> wrong(19, 0xCD);
    BOOST_CHECK_THROW(
        uint160{std::span<const uint8_t>(wrong)},
        std::invalid_argument);
}

// ============================================================================
// Address encoding/decoding tests
// ============================================================================

BOOST_AUTO_TEST_CASE(address_decode_exact_size)
{
    // Create a valid address
    uint160 original;
    for (int i = 0; i < 20; ++i) {
        original.begin()[i] = static_cast<uint8_t>(i);
    }

    std::string encoded = EncodeHash160(original, "int1q");

    // Decode should succeed
    uint160 decoded;
    bool isPubkeyHash = false;
    BOOST_CHECK(DecodeHash160(encoded, decoded, isPubkeyHash));
    BOOST_CHECK(isPubkeyHash);
    BOOST_CHECK(decoded == original);
}

BOOST_AUTO_TEST_CASE(address_decode_rejects_short)
{
    uint160 hash;
    bool isPubkeyHash = false;

    // Too short prefix
    BOOST_CHECK(!DecodeHash160("int", hash, isPubkeyHash));
    BOOST_CHECK(!DecodeHash160("int1", hash, isPubkeyHash));

    // Invalid prefix
    BOOST_CHECK(!DecodeHash160("btc1qtest", hash, isPubkeyHash));
}

BOOST_AUTO_TEST_CASE(address_decode_rejects_invalid_chars)
{
    uint160 hash;
    bool isPubkeyHash = false;

    // Invalid bech32 characters (b, i, o, 1 are not in charset)
    BOOST_CHECK(!DecodeHash160("int1qb000000000000000000000000000000", hash, isPubkeyHash));
}

BOOST_AUTO_TEST_CASE(address_checksum_detects_errors)
{
    // Create a valid address
    uint160 original;
    for (int i = 0; i < 20; ++i) {
        original.begin()[i] = static_cast<uint8_t>(i * 7);
    }

    std::string encoded = EncodeHash160(original, "int1q");

    // Verify original decodes correctly
    uint160 decoded;
    bool isPubkeyHash = false;
    BOOST_CHECK(DecodeHash160(encoded, decoded, isPubkeyHash));
    BOOST_CHECK(decoded == original);

    // Modify one character - should fail checksum
    if (encoded.length() > 10) {
        std::string corrupted = encoded;
        // Change a character in the data portion (not HRP)
        size_t pos = 6;  // After "int1q"
        char orig = corrupted[pos];
        corrupted[pos] = (orig == 'q') ? 'p' : 'q';
        BOOST_CHECK(!DecodeHash160(corrupted, decoded, isPubkeyHash));
    }

    // Modify last character (in checksum) - should fail
    {
        std::string corrupted = encoded;
        char last = corrupted.back();
        corrupted.back() = (last == 'q') ? 'p' : 'q';
        BOOST_CHECK(!DecodeHash160(corrupted, decoded, isPubkeyHash));
    }
}

BOOST_AUTO_TEST_CASE(address_roundtrip_testnet)
{
    uint160 original;
    for (int i = 0; i < 20; ++i) {
        original.begin()[i] = static_cast<uint8_t>(0xFF - i);
    }

    // Testnet P2PKH
    std::string encoded = EncodeHash160(original, "tint1q");
    uint160 decoded;
    bool isPubkeyHash = false;
    BOOST_CHECK(DecodeHash160(encoded, decoded, isPubkeyHash));
    BOOST_CHECK(isPubkeyHash);
    BOOST_CHECK(decoded == original);

    // Testnet P2SH
    std::string encodedSH = EncodeHash160(original, "tint1s");
    BOOST_CHECK(DecodeHash160(encodedSH, decoded, isPubkeyHash));
    BOOST_CHECK(!isPubkeyHash);  // P2SH
    BOOST_CHECK(decoded == original);
}

// ============================================================================
// Transaction hash caching thread safety tests
// ============================================================================

BOOST_AUTO_TEST_CASE(transaction_hash_deterministic)
{
    // Create a transaction
    CTxIn txin(COutPoint(uint256(), 0), CScript());
    CTxOut txout(1000, CScript() << OP_TRUE);
    CTransaction tx({txin}, {txout}, 2, 0);

    // Multiple calls should return same hash
    const uint256& hash1 = tx.GetHash();
    const uint256& hash2 = tx.GetHash();
    const uint256& hash3 = tx.GetHash();

    BOOST_CHECK(hash1 == hash2);
    BOOST_CHECK(hash2 == hash3);
}

BOOST_AUTO_TEST_CASE(transaction_hash_concurrent)
{
    // Create a transaction
    CTxIn txin(COutPoint(uint256(), 0), CScript());
    CTxOut txout(1000, CScript() << OP_TRUE);
    CTransaction tx({txin}, {txout}, 2, 0);

    // Get hash from multiple threads concurrently
    constexpr int NUM_THREADS = 10;
    std::vector<uint256> hashes(NUM_THREADS);
    std::vector<std::thread> threads;

    for (int i = 0; i < NUM_THREADS; ++i) {
        threads.emplace_back([&tx, &hashes, i]() {
            // Each thread gets the hash multiple times
            for (int j = 0; j < 100; ++j) {
                hashes[i] = tx.GetHash();
            }
        });
    }

    for (auto& t : threads) {
        t.join();
    }

    // All hashes should be identical
    for (int i = 1; i < NUM_THREADS; ++i) {
        BOOST_CHECK(hashes[0] == hashes[i]);
    }
}

BOOST_AUTO_TEST_CASE(transaction_copy_preserves_hash)
{
    CTxIn txin(COutPoint(uint256(), 0), CScript());
    CTxOut txout(1000, CScript() << OP_TRUE);
    CTransaction tx1({txin}, {txout}, 2, 0);

    // Force hash computation
    const uint256& hash1 = tx1.GetHash();

    // Copy transaction
    CTransaction tx2(tx1);

    // Copy should have same hash
    BOOST_CHECK(tx2.GetHash() == hash1);
}

BOOST_AUTO_TEST_SUITE_END()
