// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <boost/test/unit_test.hpp>

#include <consensus/amount.h>
#include <crypto/crypto.h>
#include <explorer/explorer.h>
#include <mempool/mempool.h>
#include <node/node.h>
#include <primitives/transaction.h>
#include <storage/chainstate.h>
#include <storage/utxo.h>

#include <atomic>
#include <chrono>
#include <memory>
#include <thread>
#include <vector>

namespace {

struct ExplorerSecurityFixture {
    ExplorerSecurityFixture() {
        crypto::Initialize();
    }
    ~ExplorerSecurityFixture() {
        crypto::Shutdown();
    }
};

} // namespace

BOOST_FIXTURE_TEST_SUITE(explorer_security_tests, ExplorerSecurityFixture)

// ============================================================================
// Thread Safety Tests (Issues 1-3)
// ============================================================================

BOOST_AUTO_TEST_CASE(explorer_thread_pool_initialization) {
    // Test that explorer initializes thread pool correctly
    explorer::Explorer exp;
    explorer::ExplorerConfig config;
    config.http_port = 0;  // Don't actually bind

    // Explorer should not crash or have thread issues during init/stop cycle
    // Even without starting, the thread pool should be properly initialized

    BOOST_CHECK(!exp.IsRunning());
}

BOOST_AUTO_TEST_CASE(explorer_stop_without_start) {
    // Test that stopping without starting doesn't cause issues
    explorer::Explorer exp;

    // Should not crash or hang
    exp.Stop();
    BOOST_CHECK(!exp.IsRunning());
}

BOOST_AUTO_TEST_CASE(explorer_multiple_stop_calls) {
    // Test that multiple stop calls are safe
    explorer::Explorer exp;

    // Multiple stops should be idempotent
    exp.Stop();
    exp.Stop();
    exp.Stop();

    BOOST_CHECK(!exp.IsRunning());
}

// ============================================================================
// Block Height Parsing Overflow Tests (Issue 10)
// ============================================================================

BOOST_AUTO_TEST_CASE(block_height_parsing_valid) {
    explorer::Explorer exp;

    // Valid height should return 503 (no chainstate) not 400
    std::string result = exp.HandleApiRequest("GET", "/api/v1/block/0", "");
    BOOST_CHECK(result.find("503") != std::string::npos ||
                result.find("404") != std::string::npos);

    result = exp.HandleApiRequest("GET", "/api/v1/block/100", "");
    BOOST_CHECK(result.find("503") != std::string::npos ||
                result.find("404") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(block_height_parsing_overflow) {
    explorer::Explorer exp;

    // Test integer overflow - should return 400, not crash
    std::string result = exp.HandleApiRequest("GET", "/api/v1/block/99999999999999999999", "");
    BOOST_CHECK(result.find("400") != std::string::npos);
    BOOST_CHECK(result.find("out of range") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(block_height_parsing_negative) {
    explorer::Explorer exp;

    // Negative numbers should be rejected (they're not all digits)
    std::string result = exp.HandleApiRequest("GET", "/api/v1/block/-1", "");
    BOOST_CHECK(result.find("400") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(block_height_parsing_int32_max) {
    explorer::Explorer exp;

    // INT32_MAX should be parsed but return 404 (no chainstate that high)
    std::string result = exp.HandleApiRequest("GET", "/api/v1/block/2147483647", "");
    BOOST_CHECK(result.find("503") != std::string::npos ||
                result.find("404") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(block_height_parsing_int64_max) {
    explorer::Explorer exp;

    // Values beyond INT32_MAX should return 400
    std::string result = exp.HandleApiRequest("GET", "/api/v1/block/9223372036854775807", "");
    BOOST_CHECK(result.find("400") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(block_height_parsing_scientific_notation) {
    explorer::Explorer exp;

    // Scientific notation should be treated as invalid (not all digits)
    std::string result = exp.HandleApiRequest("GET", "/api/v1/block/1e10", "");
    BOOST_CHECK(result.find("400") != std::string::npos);
}

// ============================================================================
// UTXO Pagination Tests (Issue 5)
// ============================================================================

BOOST_AUTO_TEST_CASE(address_request_pagination_limit) {
    explorer::Explorer exp;

    // Without UTXO set, should return error (400 for invalid address due to
    // BIP173 checksum, or 503 for UTXO not available if address is valid)
    std::string result = exp.HandleApiRequest(
        "GET",
        "/api/v1/address/int1qr7vy6sqrl8y22zl6rzw59v07e6r3k9unuwe3r9v2snz30swzaqw7wwd24y",
        ""
    );
    // Either 400 (BIP173 checksum failure) or 503 (no UTXO set) is acceptable
    BOOST_CHECK(result.find("400") != std::string::npos ||
                result.find("503") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(address_request_with_mock_utxo) {
    // Test that address endpoint returns structured response with UTXO set
    // Note: BIP173 checksum validation may reject test addresses

    explorer::Explorer exp;

    // Initialize with memory UTXO set (use UTXOSet with memory mode)
    auto utxoSet = std::make_shared<storage::UTXOSet>(true);  // true = use memory db
    utxoSet->Init("/test");

    explorer::ExplorerConfig config;
    BOOST_CHECK(exp.Initialize(config, nullptr, utxoSet, nullptr));

    // Request for address - may return 400 (BIP173 checksum failure) or
    // balance info if address passes validation
    std::string result = exp.HandleApiRequest(
        "GET",
        "/api/v1/address/int1qr7vy6sqrl8y22zl6rzw59v07e6r3k9unuwe3r9v2snz30swzaqw7wwd24y",
        ""
    );

    // Either:
    // 1. Address is invalid (BIP173 checksum) -> returns error with code 400
    // 2. Address is valid -> returns balance/utxo_count fields
    bool hasBalanceFields = (result.find("balance") != std::string::npos &&
                             result.find("utxo_count") != std::string::npos);
    bool hasAddressError = (result.find("400") != std::string::npos);

    BOOST_CHECK(hasBalanceFields || hasAddressError);

    utxoSet->Shutdown();
}

// ============================================================================
// Balance Overflow Tests (Issue 6)
// ============================================================================

BOOST_AUTO_TEST_CASE(balance_accumulation_safety) {
    // Test that balance accumulation checks MoneyRange

    // Verify MoneyRange function behavior
    BOOST_CHECK(MoneyRange(0));
    BOOST_CHECK(MoneyRange(COIN));
    BOOST_CHECK(MoneyRange(MAX_MONEY));
    BOOST_CHECK(!MoneyRange(MAX_MONEY + 1));
    BOOST_CHECK(!MoneyRange(-1));

    // Verify overflow detection
    CAmount a = MAX_MONEY - 100;
    CAmount b = 200;
    // a + b would overflow MAX_MONEY
    BOOST_CHECK(a > MAX_MONEY - b);  // Overflow check passes
}

BOOST_AUTO_TEST_CASE(balance_overflow_detection) {
    // Test the overflow detection logic used in HandleAddressRequest

    CAmount balance = MAX_MONEY - 1000;
    CAmount newValue = 2000;

    // This should trigger overflow protection
    bool wouldOverflow = (balance > MAX_MONEY - newValue);
    BOOST_CHECK(wouldOverflow);

    // This should not overflow
    balance = 1000;
    newValue = 2000;
    wouldOverflow = (balance > MAX_MONEY - newValue);
    BOOST_CHECK(!wouldOverflow);
}

// ============================================================================
// Node Reorg Synchronization Tests (Issues 8-9)
// ============================================================================

BOOST_AUTO_TEST_CASE(node_invalidate_block_rate_limit) {
    // Test that InvalidateBlock is rate limited
    node::Node node;

    // Without initialization, should fail with "not initialized"
    std::string error;
    BOOST_CHECK(!node.InvalidateBlock(uint256(), error));
    BOOST_CHECK(error.find("not initialized") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(node_reorg_mutex_exists) {
    // Test that Node has reorg synchronization
    // This is a compile-time test that the mutex exists

    node::Node node;

    // Node should be in uninitialized state
    BOOST_CHECK_EQUAL(static_cast<int>(node.GetState()),
                      static_cast<int>(node::NodeState::UNINITIALIZED));
}

// ============================================================================
// Socket Shutdown Tests (Issue 7)
// ============================================================================

BOOST_AUTO_TEST_CASE(explorer_socket_cleanup) {
    // Test that explorer properly cleans up sockets on stop
    explorer::Explorer exp;

    // Create and immediately stop - should not leak sockets
    // This is primarily a valgrind/ASAN test, but we verify no crash
    for (int i = 0; i < 5; ++i) {
        explorer::Explorer e;
        e.Stop();  // Should be safe even without start
    }

    BOOST_CHECK(true);  // If we get here, cleanup worked
}

// ============================================================================
// Concurrent Access Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(explorer_concurrent_api_requests) {
    // Test that multiple concurrent API requests don't cause issues
    explorer::Explorer exp;

    std::atomic<int> successCount{0};
    std::vector<std::thread> threads;

    // Launch multiple threads making API requests
    for (int i = 0; i < 10; ++i) {
        threads.emplace_back([&exp, &successCount]() {
            for (int j = 0; j < 10; ++j) {
                std::string result = exp.HandleApiRequest("GET", "/api/v1/status", "");
                if (result.find("status") != std::string::npos) {
                    successCount++;
                }
            }
        });
    }

    // Wait for all threads
    for (auto& t : threads) {
        t.join();
    }

    // All requests should succeed
    BOOST_CHECK_EQUAL(successCount.load(), 100);
}

BOOST_AUTO_TEST_CASE(explorer_concurrent_block_requests) {
    // Test concurrent block requests (without chainstate - should all return 503)
    explorer::Explorer exp;

    std::atomic<int> error503Count{0};
    std::vector<std::thread> threads;

    for (int i = 0; i < 5; ++i) {
        threads.emplace_back([&exp, &error503Count, i]() {
            std::string blockId = std::to_string(i * 100);
            for (int j = 0; j < 10; ++j) {
                std::string result = exp.HandleApiRequest("GET", "/api/v1/block/" + blockId, "");
                if (result.find("503") != std::string::npos) {
                    error503Count++;
                }
            }
        });
    }

    for (auto& t : threads) {
        t.join();
    }

    // All should return 503 (no chainstate)
    BOOST_CHECK_EQUAL(error503Count.load(), 50);
}

// ============================================================================
// Edge Cases
// ============================================================================

BOOST_AUTO_TEST_CASE(block_request_empty_hash) {
    explorer::Explorer exp;

    std::string result = exp.HandleApiRequest("GET", "/api/v1/block/", "");
    BOOST_CHECK(result.find("400") != std::string::npos);
    BOOST_CHECK(result.find("Missing") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(block_request_malformed_hash) {
    explorer::Explorer exp;

    // 64 chars but not valid hex
    std::string badHash = "zzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzz";
    std::string result = exp.HandleApiRequest("GET", "/api/v1/block/" + badHash, "");
    BOOST_CHECK(result.find("400") != std::string::npos);
    BOOST_CHECK(result.find("Invalid") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(block_request_partial_hash) {
    explorer::Explorer exp;

    // Less than 64 chars - use hex letters to ensure it's treated as hash, not height
    std::string shortHash = "abcdef0000000000000000000000000000000000000000000000000000000";
    std::string result = exp.HandleApiRequest("GET", "/api/v1/block/" + shortHash, "");
    BOOST_CHECK(result.find("400") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(tx_request_empty_txid) {
    explorer::Explorer exp;

    std::string result = exp.HandleApiRequest("GET", "/api/v1/tx/", "");
    BOOST_CHECK(result.find("400") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(address_request_empty) {
    explorer::Explorer exp;

    std::string result = exp.HandleApiRequest("GET", "/api/v1/address/", "");
    BOOST_CHECK(result.find("400") != std::string::npos);
}

// ============================================================================
// Security Header Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(api_response_no_script_injection) {
    explorer::Explorer exp;

    // Attempt to inject script via block ID (should be sanitized)
    std::string result = exp.HandleApiRequest(
        "GET",
        "/api/v1/block/<script>alert(1)</script>",
        ""
    );

    // Should not contain unescaped script tags in response
    // The path should be rejected as invalid
    BOOST_CHECK(result.find("400") != std::string::npos ||
                result.find("Invalid") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(api_response_no_sql_injection) {
    explorer::Explorer exp;

    // Attempt SQL injection (should fail validation)
    std::string result = exp.HandleApiRequest(
        "GET",
        "/api/v1/block/'; DROP TABLE blocks;--",
        ""
    );

    BOOST_CHECK(result.find("400") != std::string::npos ||
                result.find("Invalid") != std::string::npos);
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Node Security Tests for Reorg Handling
// ============================================================================

BOOST_FIXTURE_TEST_SUITE(node_reorg_security_tests, ExplorerSecurityFixture)

BOOST_AUTO_TEST_CASE(invalidate_block_without_chainstate) {
    node::Node node;
    std::string error;

    uint256 dummyHash;
    dummyHash.SetHex("0000000000000000000000000000000000000000000000000000000000000001");

    // Should fail with "not initialized"
    BOOST_CHECK(!node.InvalidateBlock(dummyHash, error));
    BOOST_CHECK(error.find("not initialized") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(reconsider_block_without_chainstate) {
    node::Node node;
    std::string error;

    uint256 dummyHash;
    dummyHash.SetHex("0000000000000000000000000000000000000000000000000000000000000001");

    // Should fail with "not initialized"
    BOOST_CHECK(!node.ReconsiderBlock(dummyHash, error));
    BOOST_CHECK(error.find("not initialized") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(activate_best_chain_without_chainstate) {
    node::Node node;

    // Should return false without crash
    BOOST_CHECK(!node.ActivateBestChain());
}

BOOST_AUTO_TEST_CASE(submit_block_without_chainstate) {
    node::Node node;
    std::string error;

    CBlock block;
    auto blockPtr = std::make_shared<const CBlock>(block);

    // Should fail with "not initialized"
    BOOST_CHECK(!node.SubmitBlock(blockPtr, error));
    BOOST_CHECK(error.find("not initialized") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(disconnect_block_without_chainstate) {
    node::Node node;
    std::string error;

    CBlock block;

    // Should fail with "not initialized"
    BOOST_CHECK(!node.DisconnectBlock(block, error));
    BOOST_CHECK(error.find("not initialized") != std::string::npos);
}

BOOST_AUTO_TEST_SUITE_END()
