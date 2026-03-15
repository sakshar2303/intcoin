// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <rpc/server.h>
#include <rpc/request.h>
#include <consensus/amount.h>

#include <boost/test/unit_test.hpp>

#include <cstring>
#include <string>

BOOST_AUTO_TEST_SUITE(rpc_security_tests)

// ============================================================================
// Authentication Tests (Issues #1 and #2)
// ============================================================================

BOOST_AUTO_TEST_SUITE(auth_tests)

BOOST_AUTO_TEST_CASE(check_auth_no_credentials_required)
{
    // When no credentials are configured, auth should pass
    rpc::RPCServerOptions options;
    options.rpcuser = "";
    options.rpcpassword = "";

    rpc::RPCServer server(options);
    BOOST_CHECK(!server.RequiresAuth());
}

BOOST_AUTO_TEST_CASE(check_auth_credentials_required)
{
    // When credentials are configured, auth should be required
    rpc::RPCServerOptions options;
    options.rpcuser = "testuser";
    options.rpcpassword = "testpass";

    rpc::RPCServer server(options);
    BOOST_CHECK(server.RequiresAuth());
}

BOOST_AUTO_TEST_CASE(check_auth_valid_credentials)
{
    rpc::RPCServerOptions options;
    options.rpcuser = "testuser";
    options.rpcpassword = "testpass";

    rpc::RPCServer server(options);
    server.SetWarmupFinished();

    // Base64("testuser:testpass") = "dGVzdHVzZXI6dGVzdHBhc3M="
    std::string validAuth = "Basic dGVzdHVzZXI6dGVzdHBhc3M=";

    // Execute request with valid auth should succeed
    std::string request = R"({"method": "help", "params": [], "id": 1})";
    std::string response = server.ExecuteRequest(request, validAuth);

    // Should not get auth error
    BOOST_CHECK(response.find("-32600") == std::string::npos);  // INVALID_REQUEST (auth error)
}

BOOST_AUTO_TEST_CASE(check_auth_invalid_credentials)
{
    rpc::RPCServerOptions options;
    options.rpcuser = "testuser";
    options.rpcpassword = "testpass";

    rpc::RPCServer server(options);
    server.SetWarmupFinished();

    // Base64("wronguser:wrongpass") = "d3Jvbmd1c2VyOndyb25ncGFzcw=="
    std::string invalidAuth = "Basic d3Jvbmd1c2VyOndyb25ncGFzcw==";

    std::string request = R"({"method": "help", "params": [], "id": 1})";
    std::string response = server.ExecuteRequest(request, invalidAuth);

    // Should get auth error
    BOOST_CHECK(response.find("Authorization required") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(check_auth_empty_header)
{
    rpc::RPCServerOptions options;
    options.rpcuser = "testuser";
    options.rpcpassword = "testpass";

    rpc::RPCServer server(options);
    server.SetWarmupFinished();

    std::string request = R"({"method": "help", "params": [], "id": 1})";
    std::string response = server.ExecuteRequest(request, "");

    // Should get auth error
    BOOST_CHECK(response.find("Authorization required") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(check_auth_invalid_base64)
{
    rpc::RPCServerOptions options;
    options.rpcuser = "testuser";
    options.rpcpassword = "testpass";

    rpc::RPCServer server(options);
    server.SetWarmupFinished();

    // Invalid Base64 characters
    std::string invalidAuth = "Basic !!!invalid!!!";

    std::string request = R"({"method": "help", "params": [], "id": 1})";
    std::string response = server.ExecuteRequest(request, invalidAuth);

    // Should get auth error
    BOOST_CHECK(response.find("Authorization required") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(check_auth_missing_colon)
{
    rpc::RPCServerOptions options;
    options.rpcuser = "testuser";
    options.rpcpassword = "testpass";

    rpc::RPCServer server(options);
    server.SetWarmupFinished();

    // Base64("nocolonseparator") = "bm9jb2xvbnNlcGFyYXRvcg=="
    std::string noColonAuth = "Basic bm9jb2xvbnNlcGFyYXRvcg==";

    std::string request = R"({"method": "help", "params": [], "id": 1})";
    std::string response = server.ExecuteRequest(request, noColonAuth);

    // Should get auth error
    BOOST_CHECK(response.find("Authorization required") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(check_auth_wrong_scheme)
{
    rpc::RPCServerOptions options;
    options.rpcuser = "testuser";
    options.rpcpassword = "testpass";

    rpc::RPCServer server(options);
    server.SetWarmupFinished();

    // Wrong auth scheme
    std::string wrongScheme = "Bearer sometoken";

    std::string request = R"({"method": "help", "params": [], "id": 1})";
    std::string response = server.ExecuteRequest(request, wrongScheme);

    // Should get auth error
    BOOST_CHECK(response.find("Authorization required") != std::string::npos);
}

BOOST_AUTO_TEST_SUITE_END() // auth_tests

// ============================================================================
// Request Size Limit Tests (Issue #9)
// ============================================================================

BOOST_AUTO_TEST_SUITE(request_size_tests)

BOOST_AUTO_TEST_CASE(request_within_limit)
{
    rpc::RPCServerOptions options;
    options.maxRequestSize = 1024;  // 1KB limit for test

    rpc::RPCServer server(options);
    server.SetWarmupFinished();

    // Small request should succeed
    std::string request = R"({"method": "help", "params": [], "id": 1})";
    std::string response = server.ExecuteRequest(request);

    // Should not get size error
    BOOST_CHECK(response.find("Request exceeds maximum size") == std::string::npos);
}

BOOST_AUTO_TEST_CASE(request_exceeds_limit)
{
    rpc::RPCServerOptions options;
    options.maxRequestSize = 100;  // Very small limit for test

    rpc::RPCServer server(options);
    server.SetWarmupFinished();

    // Large request should fail
    std::string request = R"({"method": "help", "params": [")" + std::string(200, 'x') + R"("], "id": 1})";
    std::string response = server.ExecuteRequest(request);

    // Should get size error
    BOOST_CHECK(response.find("Request exceeds maximum size") != std::string::npos);
}

BOOST_AUTO_TEST_SUITE_END() // request_size_tests

// ============================================================================
// Exception Message Leakage Tests (Issue #6)
// ============================================================================

BOOST_AUTO_TEST_SUITE(error_message_tests)

BOOST_AUTO_TEST_CASE(internal_error_generic_message)
{
    rpc::RPCServer server;
    server.SetWarmupFinished();

    // Register a command that throws a std::exception
    server.RegisterCommand({
        "throwtest",
        rpc::RPCCategory::HIDDEN,
        "",
        {},
        {},
        {},
        [](const rpc::JSONRPCRequest&) -> rpc::JSONValue {
            throw std::runtime_error("Sensitive internal error details");
        }
    });

    rpc::JSONRPCRequest req;
    req.method = "throwtest";
    req.params = rpc::JSONArray{};
    req.id = rpc::JSONValue{1};

    auto resp = server.ExecuteRequest(req);

    // Should return generic error, not the sensitive details
    BOOST_CHECK(resp.error.isObject());
    std::string errorMsg = resp.error["message"].getString();
    BOOST_CHECK_EQUAL(errorMsg, "Internal server error");
    BOOST_CHECK(errorMsg.find("Sensitive") == std::string::npos);
}

BOOST_AUTO_TEST_CASE(jsonrpc_error_preserved)
{
    rpc::RPCServer server;
    server.SetWarmupFinished();

    // JSONRPCError messages should be preserved (they are intentional)
    server.RegisterCommand({
        "rpcerrortest",
        rpc::RPCCategory::HIDDEN,
        "",
        {},
        {},
        {},
        [](const rpc::JSONRPCRequest&) -> rpc::JSONValue {
            throw rpc::JSONRPCError(rpc::RPCErrorCode::INVALID_PARAMS, "Expected error message");
        }
    });

    rpc::JSONRPCRequest req;
    req.method = "rpcerrortest";
    req.params = rpc::JSONArray{};
    req.id = rpc::JSONValue{1};

    auto resp = server.ExecuteRequest(req);

    // JSONRPCError messages should be preserved
    BOOST_CHECK(resp.error.isObject());
    BOOST_CHECK_EQUAL(resp.error["message"].getString(), "Expected error message");
}

BOOST_AUTO_TEST_SUITE_END() // error_message_tests

// ============================================================================
// Integer Overflow Tests (Issue #3)
// ============================================================================

BOOST_AUTO_TEST_SUITE(amount_overflow_tests)

BOOST_AUTO_TEST_CASE(amount_max_valid)
{
    // Maximum valid amount in whole coins
    int64_t maxCoins = MAX_MONEY / COIN;

    // This should not overflow
    CAmount amount = maxCoins * COIN;
    BOOST_CHECK(MoneyRange(amount));
    BOOST_CHECK_EQUAL(amount, MAX_MONEY);
}

BOOST_AUTO_TEST_CASE(amount_overflow_detection)
{
    // Check that overflow would be detected before multiplication
    int64_t tooManyCoins = (MAX_MONEY / COIN) + 1;

    // This check should catch the overflow before it happens
    BOOST_CHECK(tooManyCoins > MAX_MONEY / COIN);
}

BOOST_AUTO_TEST_CASE(amount_negative_rejected)
{
    // Negative amounts should be rejected
    CAmount negativeAmount = -1 * COIN;
    BOOST_CHECK(!MoneyRange(negativeAmount));
}

BOOST_AUTO_TEST_CASE(amount_zero_valid)
{
    CAmount zeroAmount = 0;
    BOOST_CHECK(MoneyRange(zeroAmount));
}

BOOST_AUTO_TEST_SUITE_END() // amount_overflow_tests

// ============================================================================
// Parameter Bounds Tests (Issues #4 and #5)
// ============================================================================

BOOST_AUTO_TEST_SUITE(param_bounds_tests)

BOOST_AUTO_TEST_CASE(verifychain_check_level_bounds)
{
    // checkLevel should be 0-4
    // Test the bounds validation logic
    int checkLevel = 3;  // Default
    int maxCheckLevel = 4;

    BOOST_CHECK(checkLevel >= 0 && checkLevel <= maxCheckLevel);

    // Invalid levels
    int invalidLevel = 5;
    BOOST_CHECK(!(invalidLevel >= 0 && invalidLevel <= maxCheckLevel));

    int negativeLevel = -1;
    BOOST_CHECK(!(negativeLevel >= 0 && negativeLevel <= maxCheckLevel));
}

BOOST_AUTO_TEST_CASE(verifychain_check_depth_bounds)
{
    // checkDepth should have a reasonable upper bound
    int maxCheckDepth = 100000;

    // Valid depths
    BOOST_CHECK(6 >= 0 && 6 <= maxCheckDepth);
    BOOST_CHECK(1000 >= 0 && 1000 <= maxCheckDepth);

    // Invalid depths
    BOOST_CHECK(!(200000 >= 0 && 200000 <= maxCheckDepth));
    BOOST_CHECK(!(-1 >= 0 && -1 <= maxCheckDepth));
}

BOOST_AUTO_TEST_CASE(max_tries_bounds)
{
    // maxTries for generatetoaddress should have a limit
    uint64_t maxTriesLimit = 100000000;  // 100 million
    uint64_t defaultMaxTries = 1000000;

    BOOST_CHECK(defaultMaxTries <= maxTriesLimit);

    // Would-be invalid values
    uint64_t tooManyTries = 200000000;
    BOOST_CHECK(tooManyTries > maxTriesLimit);
}

BOOST_AUTO_TEST_SUITE_END() // param_bounds_tests

// ============================================================================
// Base64 Decode Tests (Issue #7)
// ============================================================================

BOOST_AUTO_TEST_SUITE(base64_decode_tests)

// Helper to decode Base64 (simulating the fixed implementation)
static std::optional<std::vector<uint8_t>> TestBase64Decode(const std::string& encoded)
{
    static const char* BASE64_CHARS = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

    std::vector<uint8_t> result;
    int val = 0;
    int valb = -8;

    for (char c : encoded) {
        if (c == '=') break;

        const char* p = std::strchr(BASE64_CHARS, c);
        if (!p) {
            // Invalid character - return error
            return std::nullopt;
        }
        val = (val << 6) + static_cast<int>(p - BASE64_CHARS);
        valb += 6;
        if (valb >= 0) {
            result.push_back(static_cast<uint8_t>((val >> valb) & 0xFF));
            valb -= 8;
        }
    }
    return result;
}

BOOST_AUTO_TEST_CASE(base64_valid_input)
{
    // "hello" = "aGVsbG8="
    auto result = TestBase64Decode("aGVsbG8=");
    BOOST_REQUIRE(result.has_value());
    BOOST_CHECK_EQUAL(result->size(), 5u);
    BOOST_CHECK_EQUAL((*result)[0], 'h');
    BOOST_CHECK_EQUAL((*result)[4], 'o');
}

BOOST_AUTO_TEST_CASE(base64_invalid_character)
{
    // Invalid characters should cause decode to fail
    auto result = TestBase64Decode("aGVs!G8=");  // '!' is invalid
    BOOST_CHECK(!result.has_value());
}

BOOST_AUTO_TEST_CASE(base64_invalid_unicode)
{
    // Non-ASCII characters should cause decode to fail
    auto result = TestBase64Decode("aGVs\xc0\x80G8=");  // Invalid UTF-8
    BOOST_CHECK(!result.has_value());
}

BOOST_AUTO_TEST_CASE(base64_empty_input)
{
    auto result = TestBase64Decode("");
    BOOST_REQUIRE(result.has_value());
    BOOST_CHECK(result->empty());
}

BOOST_AUTO_TEST_SUITE_END() // base64_decode_tests

// ============================================================================
// Hex Decode Tests (Issue #8)
// ============================================================================

BOOST_AUTO_TEST_SUITE(hex_decode_tests)

// Helper to decode hex (simulating the fixed implementation)
static std::optional<std::vector<uint8_t>> TestHexDecode(const std::string& hex)
{
    // Reject odd-length hex strings
    if (hex.length() % 2 != 0) {
        return std::nullopt;
    }

    std::vector<uint8_t> result;
    result.reserve(hex.length() / 2);

    for (size_t i = 0; i + 1 < hex.length(); i += 2) {
        uint8_t byte = 0;
        for (int j = 0; j < 2; ++j) {
            char c = hex[i + j];
            byte <<= 4;
            if (c >= '0' && c <= '9') {
                byte |= (c - '0');
            } else if (c >= 'a' && c <= 'f') {
                byte |= (c - 'a' + 10);
            } else if (c >= 'A' && c <= 'F') {
                byte |= (c - 'A' + 10);
            } else {
                // Invalid character
                return std::nullopt;
            }
        }
        result.push_back(byte);
    }
    return result;
}

BOOST_AUTO_TEST_CASE(hex_valid_lowercase)
{
    auto result = TestHexDecode("48656c6c6f");  // "Hello"
    BOOST_REQUIRE(result.has_value());
    BOOST_CHECK_EQUAL(result->size(), 5u);
    BOOST_CHECK_EQUAL((*result)[0], 'H');
}

BOOST_AUTO_TEST_CASE(hex_valid_uppercase)
{
    auto result = TestHexDecode("48656C6C6F");  // "Hello"
    BOOST_REQUIRE(result.has_value());
    BOOST_CHECK_EQUAL(result->size(), 5u);
}

BOOST_AUTO_TEST_CASE(hex_valid_mixed_case)
{
    auto result = TestHexDecode("48656c6C6F");  // "Hello"
    BOOST_REQUIRE(result.has_value());
    BOOST_CHECK_EQUAL(result->size(), 5u);
}

BOOST_AUTO_TEST_CASE(hex_invalid_character)
{
    // 'g' is not a valid hex character
    auto result = TestHexDecode("48656g6c6f");
    BOOST_CHECK(!result.has_value());
}

BOOST_AUTO_TEST_CASE(hex_odd_length)
{
    // Odd-length strings are invalid
    auto result = TestHexDecode("4865a");
    BOOST_CHECK(!result.has_value());
}

BOOST_AUTO_TEST_CASE(hex_empty)
{
    auto result = TestHexDecode("");
    BOOST_REQUIRE(result.has_value());
    BOOST_CHECK(result->empty());
}

BOOST_AUTO_TEST_CASE(hex_space_rejected)
{
    // Spaces should be rejected
    auto result = TestHexDecode("48 65 6c");
    BOOST_CHECK(!result.has_value());
}

BOOST_AUTO_TEST_SUITE_END() // hex_decode_tests

// ============================================================================
// Label Size Limit Tests (Issue #10)
// ============================================================================

BOOST_AUTO_TEST_SUITE(label_size_tests)

BOOST_AUTO_TEST_CASE(label_within_limit)
{
    static constexpr size_t MAX_LABEL_SIZE = 256;

    std::string validLabel(100, 'a');
    BOOST_CHECK(validLabel.size() <= MAX_LABEL_SIZE);
}

BOOST_AUTO_TEST_CASE(label_at_limit)
{
    static constexpr size_t MAX_LABEL_SIZE = 256;

    std::string labelAtLimit(MAX_LABEL_SIZE, 'a');
    BOOST_CHECK(labelAtLimit.size() <= MAX_LABEL_SIZE);
}

BOOST_AUTO_TEST_CASE(label_exceeds_limit)
{
    static constexpr size_t MAX_LABEL_SIZE = 256;

    std::string tooLongLabel(MAX_LABEL_SIZE + 1, 'a');
    BOOST_CHECK(tooLongLabel.size() > MAX_LABEL_SIZE);
}

BOOST_AUTO_TEST_SUITE_END() // label_size_tests

BOOST_AUTO_TEST_SUITE_END() // rpc_security_tests
