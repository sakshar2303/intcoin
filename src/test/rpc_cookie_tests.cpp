// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <rpc/cookie.h>
#include <rpc/server.h>

#include <boost/test/unit_test.hpp>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>

namespace fs = std::filesystem;

// Test fixture that creates a temporary directory for cookie files
struct CookieTestFixture {
    fs::path testdir;

    CookieTestFixture() {
        // Create a unique temp directory for each test
        testdir = fs::temp_directory_path() / ("intcoin_cookie_test_" + std::to_string(std::random_device{}()));
        fs::create_directories(testdir);
    }

    ~CookieTestFixture() {
        // Clean up temp directory
        std::error_code ec;
        fs::remove_all(testdir, ec);
    }
};

BOOST_AUTO_TEST_SUITE(rpc_cookie_tests)

// ============================================================================
// Cookie Generation Tests
// ============================================================================

BOOST_FIXTURE_TEST_SUITE(cookie_generation_tests, CookieTestFixture)

BOOST_AUTO_TEST_CASE(generate_cookie_creates_file)
{
    std::string user, password;
    auto result = rpc::GenerateAuthCookie(testdir, user, password);

    BOOST_CHECK_EQUAL(static_cast<int>(result), static_cast<int>(rpc::GenerateAuthCookieResult::OK));
    BOOST_CHECK_EQUAL(user, rpc::COOKIE_AUTH_USER);
    BOOST_CHECK(!password.empty());

    // Check file was created
    fs::path cookie_path = rpc::GetCookieFilePath(testdir);
    BOOST_CHECK(fs::exists(cookie_path));
}

BOOST_AUTO_TEST_CASE(generate_cookie_password_length)
{
    std::string user, password;
    auto result = rpc::GenerateAuthCookie(testdir, user, password);

    BOOST_REQUIRE_EQUAL(static_cast<int>(result), static_cast<int>(rpc::GenerateAuthCookieResult::OK));

    // Password should be 64 hex characters (32 bytes = 256 bits)
    BOOST_CHECK_EQUAL(password.size(), 64u);

    // All characters should be valid hex
    for (char c : password) {
        bool valid = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
        BOOST_CHECK(valid);
    }
}

BOOST_AUTO_TEST_CASE(generate_cookie_unique_passwords)
{
    // Generate two cookies and verify they have different passwords
    std::string user1, password1;
    auto result1 = rpc::GenerateAuthCookie(testdir, user1, password1);
    BOOST_REQUIRE_EQUAL(static_cast<int>(result1), static_cast<int>(rpc::GenerateAuthCookieResult::OK));

    // Delete and regenerate
    rpc::DeleteAuthCookie(testdir);

    std::string user2, password2;
    auto result2 = rpc::GenerateAuthCookie(testdir, user2, password2);
    BOOST_REQUIRE_EQUAL(static_cast<int>(result2), static_cast<int>(rpc::GenerateAuthCookieResult::OK));

    // Passwords should be different (extremely unlikely to collide)
    BOOST_CHECK(password1 != password2);
}

BOOST_AUTO_TEST_CASE(generate_cookie_file_format)
{
    std::string user, password;
    auto result = rpc::GenerateAuthCookie(testdir, user, password);
    BOOST_REQUIRE_EQUAL(static_cast<int>(result), static_cast<int>(rpc::GenerateAuthCookieResult::OK));

    // Read file contents directly
    fs::path cookie_path = rpc::GetCookieFilePath(testdir);
    std::ifstream file(cookie_path);
    std::string contents;
    std::getline(file, contents);

    // Format should be __cookie__:hex_password
    std::string expected = std::string(rpc::COOKIE_AUTH_USER) + ":" + password;
    BOOST_CHECK_EQUAL(contents, expected);
}

BOOST_AUTO_TEST_CASE(generate_cookie_custom_filename)
{
    std::string user, password;
    auto result = rpc::GenerateAuthCookie(testdir, "custom.cookie", user, password);

    BOOST_CHECK_EQUAL(static_cast<int>(result), static_cast<int>(rpc::GenerateAuthCookieResult::OK));

    // Check custom file was created
    fs::path cookie_path = rpc::GetCookieFilePath(testdir, "custom.cookie");
    BOOST_CHECK(fs::exists(cookie_path));

    // Default file should not exist
    fs::path default_path = rpc::GetCookieFilePath(testdir);
    BOOST_CHECK(!fs::exists(default_path));
}

#ifndef _WIN32
BOOST_AUTO_TEST_CASE(generate_cookie_permissions)
{
    std::string user, password;
    auto result = rpc::GenerateAuthCookie(testdir, user, password);
    BOOST_REQUIRE_EQUAL(static_cast<int>(result), static_cast<int>(rpc::GenerateAuthCookieResult::OK));

    // Check file permissions are 0600 (owner read/write only)
    fs::path cookie_path = rpc::GetCookieFilePath(testdir);
    auto perms = fs::status(cookie_path).permissions();

    // Owner should have read/write
    BOOST_CHECK((perms & fs::perms::owner_read) != fs::perms::none);
    BOOST_CHECK((perms & fs::perms::owner_write) != fs::perms::none);

    // No execute for owner
    BOOST_CHECK((perms & fs::perms::owner_exec) == fs::perms::none);

    // No permissions for group
    BOOST_CHECK((perms & fs::perms::group_read) == fs::perms::none);
    BOOST_CHECK((perms & fs::perms::group_write) == fs::perms::none);
    BOOST_CHECK((perms & fs::perms::group_exec) == fs::perms::none);

    // No permissions for others
    BOOST_CHECK((perms & fs::perms::others_read) == fs::perms::none);
    BOOST_CHECK((perms & fs::perms::others_write) == fs::perms::none);
    BOOST_CHECK((perms & fs::perms::others_exec) == fs::perms::none);
}
#endif

BOOST_AUTO_TEST_SUITE_END() // cookie_generation_tests

// ============================================================================
// Cookie Reading Tests
// ============================================================================

BOOST_FIXTURE_TEST_SUITE(cookie_reading_tests, CookieTestFixture)

BOOST_AUTO_TEST_CASE(get_cookie_after_generate)
{
    std::string user, password;
    auto result = rpc::GenerateAuthCookie(testdir, user, password);
    BOOST_REQUIRE_EQUAL(static_cast<int>(result), static_cast<int>(rpc::GenerateAuthCookieResult::OK));

    auto cookie = rpc::GetAuthCookie(testdir);
    BOOST_REQUIRE(cookie.has_value());

    std::string expected = std::string(rpc::COOKIE_AUTH_USER) + ":" + password;
    BOOST_CHECK_EQUAL(*cookie, expected);
}

BOOST_AUTO_TEST_CASE(get_cookie_nonexistent)
{
    // Try to read cookie that doesn't exist
    auto cookie = rpc::GetAuthCookie(testdir);
    BOOST_CHECK(!cookie.has_value());
}

BOOST_AUTO_TEST_CASE(get_cookie_empty_file)
{
    // Create an empty cookie file
    fs::path cookie_path = rpc::GetCookieFilePath(testdir);
    std::ofstream file(cookie_path);
    file.close();

    auto cookie = rpc::GetAuthCookie(testdir);
    BOOST_CHECK(!cookie.has_value());
}

BOOST_AUTO_TEST_CASE(get_cookie_custom_filename)
{
    std::string user, password;
    auto result = rpc::GenerateAuthCookie(testdir, "custom.cookie", user, password);
    BOOST_REQUIRE_EQUAL(static_cast<int>(result), static_cast<int>(rpc::GenerateAuthCookieResult::OK));

    // Read with same custom filename
    auto cookie = rpc::GetAuthCookie(testdir, "custom.cookie");
    BOOST_REQUIRE(cookie.has_value());

    // Read with default filename should fail
    auto defaultCookie = rpc::GetAuthCookie(testdir);
    BOOST_CHECK(!defaultCookie.has_value());
}

BOOST_AUTO_TEST_SUITE_END() // cookie_reading_tests

// ============================================================================
// Cookie Deletion Tests
// ============================================================================

BOOST_FIXTURE_TEST_SUITE(cookie_deletion_tests, CookieTestFixture)

BOOST_AUTO_TEST_CASE(delete_cookie_after_generate)
{
    std::string user, password;
    auto result = rpc::GenerateAuthCookie(testdir, user, password);
    BOOST_REQUIRE_EQUAL(static_cast<int>(result), static_cast<int>(rpc::GenerateAuthCookieResult::OK));

    fs::path cookie_path = rpc::GetCookieFilePath(testdir);
    BOOST_CHECK(fs::exists(cookie_path));

    rpc::DeleteAuthCookie(testdir);
    BOOST_CHECK(!fs::exists(cookie_path));
}

BOOST_AUTO_TEST_CASE(delete_cookie_nonexistent)
{
    // Should not throw when deleting nonexistent cookie
    BOOST_CHECK_NO_THROW(rpc::DeleteAuthCookie(testdir));
}

BOOST_AUTO_TEST_CASE(delete_only_self_generated_cookie)
{
    // Create a cookie file manually (not via GenerateAuthCookie)
    fs::path cookie_path = rpc::GetCookieFilePath(testdir);
    std::ofstream file(cookie_path);
    file << "__cookie__:1234567890abcdef";
    file.close();

    BOOST_CHECK(fs::exists(cookie_path));

    // DeleteAuthCookie should NOT delete it (we didn't generate it)
    rpc::DeleteAuthCookie(testdir);
    BOOST_CHECK(fs::exists(cookie_path));
}

BOOST_AUTO_TEST_SUITE_END() // cookie_deletion_tests

// ============================================================================
// Cookie Authentication Tests
// ============================================================================

BOOST_FIXTURE_TEST_SUITE(cookie_auth_tests, CookieTestFixture)

BOOST_AUTO_TEST_CASE(check_cookie_auth_valid)
{
    std::string user, password;
    auto result = rpc::GenerateAuthCookie(testdir, user, password);
    BOOST_REQUIRE_EQUAL(static_cast<int>(result), static_cast<int>(rpc::GenerateAuthCookieResult::OK));

    // Valid credentials should pass
    BOOST_CHECK(rpc::CheckCookieAuth(testdir, user, password));
}

BOOST_AUTO_TEST_CASE(check_cookie_auth_wrong_password)
{
    std::string user, password;
    auto result = rpc::GenerateAuthCookie(testdir, user, password);
    BOOST_REQUIRE_EQUAL(static_cast<int>(result), static_cast<int>(rpc::GenerateAuthCookieResult::OK));

    // Wrong password should fail
    BOOST_CHECK(!rpc::CheckCookieAuth(testdir, user, "wrongpassword"));
}

BOOST_AUTO_TEST_CASE(check_cookie_auth_wrong_user)
{
    std::string user, password;
    auto result = rpc::GenerateAuthCookie(testdir, user, password);
    BOOST_REQUIRE_EQUAL(static_cast<int>(result), static_cast<int>(rpc::GenerateAuthCookieResult::OK));

    // Wrong username should fail (must be __cookie__)
    BOOST_CHECK(!rpc::CheckCookieAuth(testdir, "wronguser", password));
}

BOOST_AUTO_TEST_CASE(check_cookie_auth_no_cookie)
{
    // No cookie file exists
    BOOST_CHECK(!rpc::CheckCookieAuth(testdir, "__cookie__", "somepassword"));
}

BOOST_AUTO_TEST_SUITE_END() // cookie_auth_tests

// ============================================================================
// Cookie Auth Enable/Disable Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(cookie_enable_tests)

BOOST_AUTO_TEST_CASE(cookie_auth_enabled_no_credentials)
{
    // Cookie auth should be enabled when no credentials are configured
    BOOST_CHECK(rpc::IsCookieAuthEnabled("", ""));
}

BOOST_AUTO_TEST_CASE(cookie_auth_disabled_with_user)
{
    // Cookie auth should be disabled when rpcuser is set
    BOOST_CHECK(!rpc::IsCookieAuthEnabled("user", ""));
}

BOOST_AUTO_TEST_CASE(cookie_auth_disabled_with_password)
{
    // Cookie auth should be disabled when rpcpassword is set
    BOOST_CHECK(!rpc::IsCookieAuthEnabled("", "password"));
}

BOOST_AUTO_TEST_CASE(cookie_auth_disabled_with_both)
{
    // Cookie auth should be disabled when both are set
    BOOST_CHECK(!rpc::IsCookieAuthEnabled("user", "password"));
}

BOOST_AUTO_TEST_SUITE_END() // cookie_enable_tests

// ============================================================================
// RPC Server Cookie Integration Tests
// ============================================================================

BOOST_FIXTURE_TEST_SUITE(server_cookie_integration_tests, CookieTestFixture)

BOOST_AUTO_TEST_CASE(server_init_cookie_auth)
{
    rpc::RPCServerOptions options;
    options.datadir = testdir;
    // No rpcuser/rpcpassword - should use cookie auth

    rpc::RPCServer server(options);
    BOOST_CHECK(server.InitCookieAuth());

    // Cookie file should exist
    fs::path cookie_path = rpc::GetCookieFilePath(testdir);
    BOOST_CHECK(fs::exists(cookie_path));

    // Server should require auth now
    BOOST_CHECK(server.RequiresAuth());
}

BOOST_AUTO_TEST_CASE(server_cleanup_cookie_auth)
{
    rpc::RPCServerOptions options;
    options.datadir = testdir;

    rpc::RPCServer server(options);
    BOOST_REQUIRE(server.InitCookieAuth());

    fs::path cookie_path = rpc::GetCookieFilePath(testdir);
    BOOST_CHECK(fs::exists(cookie_path));

    server.CleanupCookieAuth();
    BOOST_CHECK(!fs::exists(cookie_path));
}

BOOST_AUTO_TEST_CASE(server_no_cookie_with_credentials)
{
    rpc::RPCServerOptions options;
    options.datadir = testdir;
    options.rpcuser = "testuser";
    options.rpcpassword = "testpass";

    rpc::RPCServer server(options);
    BOOST_CHECK(server.InitCookieAuth());

    // Cookie file should NOT exist when explicit credentials are set
    fs::path cookie_path = rpc::GetCookieFilePath(testdir);
    BOOST_CHECK(!fs::exists(cookie_path));
}

BOOST_AUTO_TEST_CASE(server_cookie_auth_request)
{
    rpc::RPCServerOptions options;
    options.datadir = testdir;

    rpc::RPCServer server(options);
    server.SetWarmupFinished();

    // Initialize cookie auth
    BOOST_REQUIRE(server.InitCookieAuth());

    // Read cookie to get credentials
    auto cookie = rpc::GetAuthCookie(testdir);
    BOOST_REQUIRE(cookie.has_value());

    // Cookie is in format __cookie__:password
    // Build Basic auth header
    std::string authString = *cookie;

    // Base64 encode
    static const char base64_chars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string encoded;
    int val = 0;
    int valb = -6;
    for (unsigned char c : authString) {
        val = (val << 8) + c;
        valb += 8;
        while (valb >= 0) {
            encoded.push_back(base64_chars[(val >> valb) & 0x3F]);
            valb -= 6;
        }
    }
    if (valb > -6) {
        encoded.push_back(base64_chars[((val << 8) >> (valb + 8)) & 0x3F]);
    }
    while (encoded.size() % 4) {
        encoded.push_back('=');
    }

    std::string authHeader = "Basic " + encoded;

    // Execute request with cookie auth
    std::string request = R"({"method": "help", "params": [], "id": 1})";
    std::string response = server.ExecuteRequest(request, authHeader);

    // Should not get auth error
    BOOST_CHECK(response.find("Authorization required") == std::string::npos);
}

BOOST_AUTO_TEST_CASE(server_cookie_auth_invalid)
{
    rpc::RPCServerOptions options;
    options.datadir = testdir;

    rpc::RPCServer server(options);
    server.SetWarmupFinished();
    BOOST_REQUIRE(server.InitCookieAuth());

    // Try with wrong credentials
    // Base64("__cookie__:wrongpassword") = "X19jb29raWVfXzp3cm9uZ3Bhc3N3b3Jk"
    std::string authHeader = "Basic X19jb29raWVfXzp3cm9uZ3Bhc3N3b3Jk";

    std::string request = R"({"method": "help", "params": [], "id": 1})";
    std::string response = server.ExecuteRequest(request, authHeader);

    // Should get auth error
    BOOST_CHECK(response.find("Authorization required") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(server_cookie_auth_wrong_user)
{
    rpc::RPCServerOptions options;
    options.datadir = testdir;

    rpc::RPCServer server(options);
    server.SetWarmupFinished();
    BOOST_REQUIRE(server.InitCookieAuth());

    // Try with wrong username
    // Base64("wronguser:somepassword") = "d3Jvbmd1c2VyOnNvbWVwYXNzd29yZA=="
    std::string authHeader = "Basic d3Jvbmd1c2VyOnNvbWVwYXNzd29yZA==";

    std::string request = R"({"method": "help", "params": [], "id": 1})";
    std::string response = server.ExecuteRequest(request, authHeader);

    // Should get auth error
    BOOST_CHECK(response.find("Authorization required") != std::string::npos);
}

BOOST_AUTO_TEST_SUITE_END() // server_cookie_integration_tests

// ============================================================================
// GetCookieFilePath Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(cookie_path_tests)

BOOST_AUTO_TEST_CASE(default_cookie_path)
{
    fs::path datadir = "/home/user/.intcoin";
    fs::path expected = datadir / ".cookie";

    auto result = rpc::GetCookieFilePath(datadir);
    BOOST_CHECK_EQUAL(result.string(), expected.string());
}

BOOST_AUTO_TEST_CASE(custom_cookie_path)
{
    fs::path datadir = "/home/user/.intcoin";
    fs::path expected = datadir / "custom.cookie";

    auto result = rpc::GetCookieFilePath(datadir, "custom.cookie");
    BOOST_CHECK_EQUAL(result.string(), expected.string());
}

BOOST_AUTO_TEST_SUITE_END() // cookie_path_tests

BOOST_AUTO_TEST_SUITE_END() // rpc_cookie_tests
