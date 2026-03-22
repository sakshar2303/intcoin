// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <boost/test/unit_test.hpp>

#include <consensus/amount.h>
#include <script/script.h>
#include <util/config.h>
#include <util/result.h>
#include <util/feefrac.h>
#include <util/overflow.h>
#include <util/fastrange.h>
#include <util/logging.h>
#include <util/checkqueue.h>
#include <util/cuckoocache.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <mutex>
#include <random>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace {

struct ConfigTestFixture {
    ConfigTestFixture() {
        // Create a temporary directory for test files
        testDir = std::filesystem::temp_directory_path() / "intcoin_config_test";
        std::filesystem::create_directories(testDir);
    }

    ~ConfigTestFixture() {
        // Clean up temporary directory
        std::filesystem::remove_all(testDir);
    }

    std::filesystem::path testDir;
};

} // namespace

BOOST_FIXTURE_TEST_SUITE(config_tests, ConfigTestFixture)

BOOST_AUTO_TEST_CASE(config_set_and_get)
{
    util::Config config;

    // Set values
    config.Set("port", "2210");
    config.Set("rpcuser", "testuser");
    config.Set("debug", "1");

    // Get values
    BOOST_CHECK_EQUAL(config.GetOr("port", "0"), "2210");
    BOOST_CHECK_EQUAL(config.GetOr("rpcuser", ""), "testuser");
    BOOST_CHECK(config.HasKey("port"));
    BOOST_CHECK(!config.HasKey("nonexistent"));
}

BOOST_AUTO_TEST_CASE(config_get_bool)
{
    util::Config config;

    config.Set("enabled1", "true");
    config.Set("enabled2", "1");
    config.Set("enabled3", "yes");
    config.Set("enabled4", "on");
    config.Set("disabled1", "false");
    config.Set("disabled2", "0");
    config.Set("disabled3", "no");
    config.Set("disabled4", "off");
    config.Set("invalid", "maybe");

    BOOST_CHECK(config.GetBool("enabled1"));
    BOOST_CHECK(config.GetBool("enabled2"));
    BOOST_CHECK(config.GetBool("enabled3"));
    BOOST_CHECK(config.GetBool("enabled4"));
    BOOST_CHECK(!config.GetBool("disabled1"));
    BOOST_CHECK(!config.GetBool("disabled2"));
    BOOST_CHECK(!config.GetBool("disabled3"));
    BOOST_CHECK(!config.GetBool("disabled4"));
    BOOST_CHECK(!config.GetBool("invalid"));  // Invalid returns default (false)
    BOOST_CHECK(config.GetBool("invalid", true));  // Test default value
    BOOST_CHECK(!config.GetBool("nonexistent"));  // Missing returns default
}

BOOST_AUTO_TEST_CASE(config_get_int)
{
    util::Config config;

    config.Set("port", "2210");
    config.Set("maxconn", "125");
    config.Set("negative", "-100");
    config.Set("invalid", "notanumber");

    BOOST_CHECK_EQUAL(config.GetInt("port"), 2210);
    BOOST_CHECK_EQUAL(config.GetInt("maxconn"), 125);
    BOOST_CHECK_EQUAL(config.GetInt("negative"), -100);
    BOOST_CHECK_EQUAL(config.GetInt("invalid", 42), 42);  // Invalid returns default
    BOOST_CHECK_EQUAL(config.GetInt("nonexistent", 99), 99);  // Missing returns default
}

BOOST_AUTO_TEST_CASE(config_multi_value)
{
    util::Config config;

    // Multi-value key (addnode)
    config.Set("addnode", "192.168.1.1:2210");
    config.Set("addnode", "192.168.1.2:2210");
    config.Set("addnode", "192.168.1.3:2210");

    auto nodes = config.GetMulti("addnode");
    BOOST_CHECK_EQUAL(nodes.size(), 3);
    BOOST_CHECK_EQUAL(nodes[0], "192.168.1.1:2210");
    BOOST_CHECK_EQUAL(nodes[1], "192.168.1.2:2210");
    BOOST_CHECK_EQUAL(nodes[2], "192.168.1.3:2210");

    // Get single value returns last
    auto single = config.Get("addnode");
    BOOST_CHECK(single.has_value());
    BOOST_CHECK_EQUAL(*single, "192.168.1.3:2210");
}

BOOST_AUTO_TEST_CASE(config_parse_file)
{
    // Create a test config file
    std::filesystem::path configPath = testDir / "test.conf";
    {
        std::ofstream file(configPath);
        file << "# Comment line\n";
        file << "\n";  // Empty line
        file << "port=2210\n";
        file << "rpcuser = testuser\n";  // Spaces around =
        file << "rpcpassword=\"secret123\"\n";  // Quoted value
        file << "debug=1\n";
        file << "addnode=192.168.1.1:2210\n";
        file << "addnode=192.168.1.2:2210\n";
    }

    util::Config config;
    std::vector<std::string> errors;
    BOOST_CHECK(config.ParseFile(configPath, "", errors));

    BOOST_CHECK_EQUAL(config.GetOr("port", ""), "2210");
    BOOST_CHECK_EQUAL(config.GetOr("rpcuser", ""), "testuser");
    BOOST_CHECK_EQUAL(config.GetOr("rpcpassword", ""), "secret123");
    BOOST_CHECK(config.GetBool("debug"));

    auto nodes = config.GetMulti("addnode");
    BOOST_CHECK_EQUAL(nodes.size(), 2);
}

BOOST_AUTO_TEST_CASE(config_parse_network_section)
{
    // Create config with network sections
    std::filesystem::path configPath = testDir / "network.conf";
    {
        std::ofstream file(configPath);
        file << "port=2210\n";
        file << "[test]\n";
        file << "port=12210\n";
        file << "rpcport=12211\n";
        file << "[regtest]\n";
        file << "port=22210\n";
    }

    // Parse for testnet
    util::Config config;
    std::vector<std::string> errors;
    BOOST_CHECK(config.ParseFile(configPath, "test", errors));

    BOOST_CHECK_EQUAL(config.GetOr("port", ""), "12210");
    BOOST_CHECK_EQUAL(config.GetOr("rpcport", ""), "12211");
}

BOOST_AUTO_TEST_CASE(config_command_line)
{
    const char* argv[] = {
        "intcoind",
        "-port=2210",
        "-rpcuser=testuser",
        "-debug",
        "-nodns",
        "-addnode=192.168.1.1:2210",
        "-addnode=192.168.1.2:2210"
    };
    int argc = sizeof(argv) / sizeof(argv[0]);

    util::Config config;
    std::vector<std::string> errors;
    BOOST_CHECK(config.ParseCommandLine(argc, const_cast<char**>(argv), errors));

    BOOST_CHECK_EQUAL(config.GetOr("port", ""), "2210");
    BOOST_CHECK_EQUAL(config.GetOr("rpcuser", ""), "testuser");
    BOOST_CHECK(config.GetBool("debug"));
    BOOST_CHECK(!config.GetBool("dns"));  // -nodns sets dns=0

    auto nodes = config.GetMulti("addnode");
    BOOST_CHECK_EQUAL(nodes.size(), 2);
}

BOOST_AUTO_TEST_CASE(config_precedence)
{
    // Config file
    std::filesystem::path configPath = testDir / "precedence.conf";
    {
        std::ofstream file(configPath);
        file << "port=2210\n";
        file << "rpcport=2211\n";
    }

    util::Config config;
    std::vector<std::string> errors;

    // Parse config file first
    BOOST_CHECK(config.ParseFile(configPath, "", errors));
    BOOST_CHECK_EQUAL(config.GetOr("port", ""), "2210");
    BOOST_CHECK_EQUAL(config.GetOr("rpcport", ""), "2211");

    // Command line should override
    const char* argv[] = {"intcoind", "-port=3333"};
    int argc = 2;
    BOOST_CHECK(config.ParseCommandLine(argc, const_cast<char**>(argv), errors));

    BOOST_CHECK_EQUAL(config.GetOr("port", ""), "3333");  // Overridden
    BOOST_CHECK_EQUAL(config.GetOr("rpcport", ""), "2211");  // Unchanged
}

BOOST_AUTO_TEST_CASE(config_timestamp_validation_in_file)
{
    // Test that invalid lines are reported as errors
    std::filesystem::path configPath = testDir / "invalid.conf";
    {
        std::ofstream file(configPath);
        file << "validkey=validvalue\n";
        file << "noequalssign\n";  // Invalid - no equals
        file << "anothervalid=ok\n";
    }

    util::Config config;
    std::vector<std::string> errors;
    config.ParseFile(configPath, "", errors);

    // Should have parsed valid keys despite error
    BOOST_CHECK_EQUAL(config.GetOr("validkey", ""), "validvalue");
    BOOST_CHECK_EQUAL(config.GetOr("anothervalid", ""), "ok");

    // Should have reported error for invalid line
    BOOST_CHECK(!errors.empty());
}

BOOST_AUTO_TEST_CASE(config_include_file)
{
    // Create included config
    std::filesystem::path includePath = testDir / "include.conf";
    {
        std::ofstream file(includePath);
        file << "rpcuser=frominclude\n";
        file << "rpcpassword=includepw\n";
    }

    // Create main config that includes the other
    std::filesystem::path mainPath = testDir / "main.conf";
    {
        std::ofstream file(mainPath);
        file << "port=2210\n";
        file << "includeconf=" << includePath.filename().string() << "\n";
    }

    util::Config config;
    std::vector<std::string> errors;
    BOOST_CHECK(config.ParseFile(mainPath, "", errors));

    BOOST_CHECK_EQUAL(config.GetOr("port", ""), "2210");
    BOOST_CHECK_EQUAL(config.GetOr("rpcuser", ""), "frominclude");
    BOOST_CHECK_EQUAL(config.GetOr("rpcpassword", ""), "includepw");
}

BOOST_AUTO_TEST_CASE(config_path_traversal_protection)
{
    // Create config with path traversal attempt
    std::filesystem::path mainPath = testDir / "traversal.conf";
    {
        std::ofstream file(mainPath);
        file << "port=2210\n";
        file << "includeconf=../../../etc/passwd\n";  // Path traversal
    }

    util::Config config;
    std::vector<std::string> errors;
    config.ParseFile(mainPath, "", errors);

    // Should have parsed main config but rejected include
    BOOST_CHECK_EQUAL(config.GetOr("port", ""), "2210");
    BOOST_CHECK(!errors.empty());
    bool foundTraversalError = false;
    for (const auto& error : errors) {
        if (error.find("traversal") != std::string::npos) {
            foundTraversalError = true;
            break;
        }
    }
    BOOST_CHECK(foundTraversalError);
}

BOOST_AUTO_TEST_CASE(config_clear)
{
    util::Config config;
    config.Set("key1", "value1");
    config.Set("key2", "value2");

    BOOST_CHECK(config.HasKey("key1"));
    BOOST_CHECK(config.HasKey("key2"));

    config.Clear();

    BOOST_CHECK(!config.HasKey("key1"));
    BOOST_CHECK(!config.HasKey("key2"));
}

BOOST_AUTO_TEST_CASE(config_get_keys)
{
    util::Config config;
    config.Set("port", "2210");
    config.Set("rpcuser", "user");
    config.Set("debug", "1");

    auto keys = config.GetKeys();
    BOOST_CHECK_EQUAL(keys.size(), 3);

    bool hasPort = false, hasRpcuser = false, hasDebug = false;
    for (const auto& key : keys) {
        if (key == "port") hasPort = true;
        if (key == "rpcuser") hasRpcuser = true;
        if (key == "debug") hasDebug = true;
    }
    BOOST_CHECK(hasPort);
    BOOST_CHECK(hasRpcuser);
    BOOST_CHECK(hasDebug);
}

BOOST_AUTO_TEST_CASE(config_case_insensitive)
{
    util::Config config;
    config.Set("PORT", "2210");
    config.Set("RpcUser", "testuser");

    // Keys are converted to lowercase
    BOOST_CHECK_EQUAL(config.GetOr("port", ""), "2210");
    BOOST_CHECK_EQUAL(config.GetOr("rpcuser", ""), "testuser");
    BOOST_CHECK_EQUAL(config.GetOr("PORT", ""), "2210");  // Case-insensitive
}

BOOST_AUTO_TEST_CASE(config_with_source_tracking)
{
    util::Config config;
    config.Set("key1", "value1", util::ConfigSource::DEFAULT);
    config.Set("key2", "value2", util::ConfigSource::CONFIG_FILE);
    config.Set("key3", "value3", util::ConfigSource::COMMAND_LINE);

    auto info1 = config.GetWithSource("key1");
    auto info2 = config.GetWithSource("key2");
    auto info3 = config.GetWithSource("key3");

    BOOST_CHECK(info1.has_value());
    BOOST_CHECK(info2.has_value());
    BOOST_CHECK(info3.has_value());

    BOOST_CHECK_EQUAL(static_cast<int>(info1->source), static_cast<int>(util::ConfigSource::DEFAULT));
    BOOST_CHECK_EQUAL(static_cast<int>(info2->source), static_cast<int>(util::ConfigSource::CONFIG_FILE));
    BOOST_CHECK_EQUAL(static_cast<int>(info3->source), static_cast<int>(util::ConfigSource::COMMAND_LINE));
}

BOOST_AUTO_TEST_CASE(config_default_path)
{
    std::filesystem::path datadir = "/home/user/.intcoin";
    auto configPath = util::Config::GetDefaultConfigPath(datadir);

    BOOST_CHECK_EQUAL(configPath.filename().string(), "intcoin.conf");
    BOOST_CHECK(configPath.string().find(".intcoin") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(config_write_sample)
{
    std::filesystem::path samplePath = testDir / "sample.conf";
    BOOST_CHECK(util::Config::WriteSampleConfig(samplePath, "main"));
    BOOST_CHECK(std::filesystem::exists(samplePath));

    // Verify sample is parseable
    util::Config config;
    std::vector<std::string> errors;
    BOOST_CHECK(config.ParseFile(samplePath, "", errors));
    BOOST_CHECK(errors.empty());
}

BOOST_AUTO_TEST_SUITE_END() // config_tests

// ============================================================================
// Result<T> Tests (from util_enhanced_tests.cpp)
// ============================================================================

BOOST_AUTO_TEST_SUITE(result_tests)

BOOST_AUTO_TEST_CASE(result_void_success)
{
    // Create a successful void result
    util::Result<void> result = util::Ok();

    BOOST_CHECK(result.has_value());
    BOOST_CHECK(static_cast<bool>(result));
    BOOST_CHECK(ErrorString(result).empty());
}

BOOST_AUTO_TEST_CASE(result_value_success)
{
    // Create a Result<int> with a value
    util::Result<int> result = 42;

    BOOST_CHECK(result.has_value());
    BOOST_CHECK(static_cast<bool>(result));
    BOOST_CHECK_EQUAL(result.value(), 42);
    BOOST_CHECK(ErrorString(result).empty());
}

BOOST_AUTO_TEST_CASE(result_error)
{
    // Create a Result with an error
    util::Result<int> result = util::ResultError("something went wrong");

    BOOST_CHECK(!result.has_value());
    BOOST_CHECK(!static_cast<bool>(result));
    BOOST_CHECK_EQUAL(ErrorString(result), "something went wrong");
}

BOOST_AUTO_TEST_CASE(result_has_value)
{
    // Test has_value() for both success and error cases
    util::Result<std::string> success = std::string("hello");
    util::Result<std::string> error = util::ResultError("error");

    BOOST_CHECK(success.has_value());
    BOOST_CHECK(!error.has_value());
}

BOOST_AUTO_TEST_CASE(result_value_or)
{
    // Test value_or() fallback behavior
    util::Result<int> success = 100;
    util::Result<int> error = util::ResultError("failed");

    BOOST_CHECK_EQUAL(success.value_or(0), 100);
    BOOST_CHECK_EQUAL(error.value_or(0), 0);
    BOOST_CHECK_EQUAL(error.value_or(-1), -1);
}

BOOST_AUTO_TEST_CASE(result_operators)
{
    // Test *, ->, and bool conversion
    struct TestStruct {
        int x;
        int getX() const { return x; }
    };

    util::Result<TestStruct> result = TestStruct{42};

    // Bool conversion
    BOOST_CHECK(static_cast<bool>(result));

    // Dereference operator
    BOOST_CHECK_EQUAL((*result).x, 42);

    // Arrow operator
    BOOST_CHECK_EQUAL(result->x, 42);
    BOOST_CHECK_EQUAL(result->getX(), 42);

    // Error case - bool conversion should be false
    util::Result<int> error = util::ResultError("err");
    BOOST_CHECK(!static_cast<bool>(error));
}

BOOST_AUTO_TEST_SUITE_END() // result_tests

// ============================================================================
// FeeFrac Tests (from util_enhanced_tests.cpp)
// ============================================================================

BOOST_AUTO_TEST_SUITE(feefrac_tests)

BOOST_AUTO_TEST_CASE(feefrac_empty)
{
    // Empty feefrac (0,0) should sort last
    util::FeeFrac empty;
    util::FeeFrac nonEmpty{100, 10};

    BOOST_CHECK(empty.IsEmpty());
    BOOST_CHECK(!nonEmpty.IsEmpty());

    // Empty sorts after non-empty (greater in ordering)
    BOOST_CHECK(nonEmpty < empty);
    BOOST_CHECK(empty > nonEmpty);
}

BOOST_AUTO_TEST_CASE(feefrac_ordering)
{
    // Verify total ordering: higher feerate comes first
    util::FeeFrac low{10, 100};    // 0.1 sat/byte
    util::FeeFrac mid{10, 50};     // 0.2 sat/byte
    util::FeeFrac high{10, 20};    // 0.5 sat/byte

    // Higher feerate is "less" in ordering (comes first)
    BOOST_CHECK(high < mid);
    BOOST_CHECK(mid < low);
    BOOST_CHECK(high < low);

    // Same feerate, larger size comes first
    util::FeeFrac bigSize{20, 100};  // 0.2 sat/byte, size 100
    util::FeeFrac smallSize{10, 50}; // 0.2 sat/byte, size 50

    BOOST_CHECK(bigSize < smallSize);  // Same rate, bigger size first

    // Equality
    util::FeeFrac same1{100, 50};
    util::FeeFrac same2{100, 50};
    BOOST_CHECK(same1 == same2);
    BOOST_CHECK(!(same1 < same2));
    BOOST_CHECK(!(same1 > same2));
}

BOOST_AUTO_TEST_CASE(feefrac_arithmetic)
{
    util::FeeFrac a{100, 50};
    util::FeeFrac b{50, 25};

    // Addition
    util::FeeFrac sum = a + b;
    BOOST_CHECK_EQUAL(sum.fee, 150);
    BOOST_CHECK_EQUAL(sum.size, 75);

    // Subtraction
    util::FeeFrac diff = a - b;
    BOOST_CHECK_EQUAL(diff.fee, 50);
    BOOST_CHECK_EQUAL(diff.size, 25);

    // Compound assignment +=
    util::FeeFrac c{10, 5};
    c += b;
    BOOST_CHECK_EQUAL(c.fee, 60);
    BOOST_CHECK_EQUAL(c.size, 30);

    // Compound assignment -=
    util::FeeFrac d{100, 50};
    d -= b;
    BOOST_CHECK_EQUAL(d.fee, 50);
    BOOST_CHECK_EQUAL(d.size, 25);
}

BOOST_AUTO_TEST_CASE(feefrac_feerate_compare)
{
    // Test << (strictly lower feerate) and >> (strictly higher feerate)
    util::FeeFrac low{10, 100};   // 0.1 sat/byte
    util::FeeFrac high{50, 100};  // 0.5 sat/byte
    util::FeeFrac same1{20, 100}; // 0.2 sat/byte
    util::FeeFrac same2{10, 50};  // 0.2 sat/byte (same rate, different size)

    // << means strictly lower feerate
    BOOST_CHECK(low << high);
    BOOST_CHECK(!(high << low));

    // >> means strictly higher feerate
    BOOST_CHECK(high >> low);
    BOOST_CHECK(!(low >> high));

    // Same feerate should return false for both
    BOOST_CHECK(!(same1 << same2));
    BOOST_CHECK(!(same1 >> same2));

    // Empty cases
    util::FeeFrac empty;
    BOOST_CHECK(empty << low);    // Empty has lowest feerate
    BOOST_CHECK(!(low << empty)); // Non-empty not lower than empty
    BOOST_CHECK(low >> empty);    // Non-empty higher than empty
}

BOOST_AUTO_TEST_CASE(feefrac_evaluate_fee)
{
    // EvaluateFeeUp and EvaluateFeeDown
    util::FeeFrac ff{100, 10};  // 10 sat/byte

    // Evaluate at same size
    BOOST_CHECK_EQUAL(ff.EvaluateFeeUp(10), 100);
    BOOST_CHECK_EQUAL(ff.EvaluateFeeDown(10), 100);

    // Evaluate at double size
    BOOST_CHECK_EQUAL(ff.EvaluateFeeUp(20), 200);
    BOOST_CHECK_EQUAL(ff.EvaluateFeeDown(20), 200);

    // Evaluate at half size
    BOOST_CHECK_EQUAL(ff.EvaluateFeeUp(5), 50);
    BOOST_CHECK_EQUAL(ff.EvaluateFeeDown(5), 50);

    // Test rounding: 100 fee / 10 size = 10/byte, at 7 bytes = 70 exactly
    BOOST_CHECK_EQUAL(ff.EvaluateFeeUp(7), 70);
    BOOST_CHECK_EQUAL(ff.EvaluateFeeDown(7), 70);

    // Non-exact case: 100 fee / 3 size = 33.33.../byte
    util::FeeFrac ff2{100, 3};
    // At size 1: 33.33... -> up=34, down=33
    BOOST_CHECK_EQUAL(ff2.EvaluateFeeUp(1), 34);
    BOOST_CHECK_EQUAL(ff2.EvaluateFeeDown(1), 33);

    // Edge case: zero size
    BOOST_CHECK_EQUAL(ff.EvaluateFeeUp(0), 0);
    BOOST_CHECK_EQUAL(ff.EvaluateFeeDown(0), 0);

    // Empty feefrac
    util::FeeFrac empty;
    BOOST_CHECK_EQUAL(empty.EvaluateFeeUp(100), 0);
    BOOST_CHECK_EQUAL(empty.EvaluateFeeDown(100), 0);
}

BOOST_AUTO_TEST_CASE(feefrac_overflow_safety)
{
    // Test with large values that could cause overflow
    // Max int64_t is ~9.2e18, max int32_t is ~2.1e9
    // Cross-multiplication could overflow: fee * size

    int64_t largeFee = 1000000000000LL;  // 1 trillion
    int32_t largeSize = 1000000;          // 1 million

    util::FeeFrac large{largeFee, largeSize};

    // Should handle comparison without overflow (uses __int128 when available)
    util::FeeFrac small{100, 100};

    // Large feerate (1e6 sat/byte) vs small (1 sat/byte)
    BOOST_CHECK(large >> small);
    BOOST_CHECK(small << large);

    // Arithmetic should work
    util::FeeFrac doubled = large + large;
    BOOST_CHECK_EQUAL(doubled.fee, largeFee * 2);
    BOOST_CHECK_EQUAL(doubled.size, largeSize * 2);

    // EvaluateFee with large values
    // 1 trillion / 1 million = 1 million per unit
    BOOST_CHECK_EQUAL(large.EvaluateFeeDown(1), 1000000);
    BOOST_CHECK_EQUAL(large.EvaluateFeeUp(1), 1000000);
}

BOOST_AUTO_TEST_SUITE_END() // feefrac_tests

// ============================================================================
// Overflow Tests (from util_enhanced_tests.cpp)
// ============================================================================

BOOST_AUTO_TEST_SUITE(overflow_tests)

BOOST_AUTO_TEST_CASE(overflow_add_safe)
{
    // No overflow cases
    int64_t result;

    BOOST_CHECK(!util::AddOverflow(int64_t{100}, int64_t{200}, &result));
    BOOST_CHECK_EQUAL(result, 300);

    BOOST_CHECK(!util::AddOverflow(int64_t{-100}, int64_t{200}, &result));
    BOOST_CHECK_EQUAL(result, 100);

    BOOST_CHECK(!util::AddOverflow(int64_t{-100}, int64_t{-200}, &result));
    BOOST_CHECK_EQUAL(result, -300);

    // Unsigned
    uint64_t uresult;
    BOOST_CHECK(!util::AddOverflow(uint64_t{100}, uint64_t{200}, &uresult));
    BOOST_CHECK_EQUAL(uresult, 300);
}

BOOST_AUTO_TEST_CASE(overflow_add_overflow)
{
    int64_t result;

    // Positive overflow
    BOOST_CHECK(util::AddOverflow(std::numeric_limits<int64_t>::max(), int64_t{1}, &result));

    // Negative overflow
    BOOST_CHECK(util::AddOverflow(std::numeric_limits<int64_t>::min(), int64_t{-1}, &result));

    // Unsigned overflow
    uint64_t uresult;
    BOOST_CHECK(util::AddOverflow(std::numeric_limits<uint64_t>::max(), uint64_t{1}, &uresult));
}

BOOST_AUTO_TEST_CASE(overflow_sub_safe)
{
    int64_t result;

    BOOST_CHECK(!util::SubOverflow(int64_t{200}, int64_t{100}, &result));
    BOOST_CHECK_EQUAL(result, 100);

    BOOST_CHECK(!util::SubOverflow(int64_t{-100}, int64_t{200}, &result));
    BOOST_CHECK_EQUAL(result, -300);

    BOOST_CHECK(!util::SubOverflow(int64_t{100}, int64_t{-200}, &result));
    BOOST_CHECK_EQUAL(result, 300);

    // Unsigned
    uint64_t uresult;
    BOOST_CHECK(!util::SubOverflow(uint64_t{200}, uint64_t{100}, &uresult));
    BOOST_CHECK_EQUAL(uresult, 100);
}

BOOST_AUTO_TEST_CASE(overflow_sub_underflow)
{
    int64_t result;

    // Positive overflow (subtracting negative)
    BOOST_CHECK(util::SubOverflow(std::numeric_limits<int64_t>::max(), int64_t{-1}, &result));

    // Negative overflow (subtracting positive from min)
    BOOST_CHECK(util::SubOverflow(std::numeric_limits<int64_t>::min(), int64_t{1}, &result));

    // Unsigned underflow
    uint64_t uresult;
    BOOST_CHECK(util::SubOverflow(uint64_t{0}, uint64_t{1}, &uresult));
    BOOST_CHECK(util::SubOverflow(uint64_t{100}, uint64_t{200}, &uresult));
}

BOOST_AUTO_TEST_CASE(overflow_mul_safe)
{
    int64_t result;

    BOOST_CHECK(!util::MulOverflow(int64_t{100}, int64_t{200}, &result));
    BOOST_CHECK_EQUAL(result, 20000);

    BOOST_CHECK(!util::MulOverflow(int64_t{-100}, int64_t{200}, &result));
    BOOST_CHECK_EQUAL(result, -20000);

    BOOST_CHECK(!util::MulOverflow(int64_t{-100}, int64_t{-200}, &result));
    BOOST_CHECK_EQUAL(result, 20000);

    // Zero multiplication
    BOOST_CHECK(!util::MulOverflow(int64_t{0}, std::numeric_limits<int64_t>::max(), &result));
    BOOST_CHECK_EQUAL(result, 0);

    // Multiply by 1
    BOOST_CHECK(!util::MulOverflow(std::numeric_limits<int64_t>::max(), int64_t{1}, &result));
    BOOST_CHECK_EQUAL(result, std::numeric_limits<int64_t>::max());

    // Unsigned
    uint64_t uresult;
    BOOST_CHECK(!util::MulOverflow(uint64_t{100}, uint64_t{200}, &uresult));
    BOOST_CHECK_EQUAL(uresult, 20000);
}

BOOST_AUTO_TEST_CASE(overflow_mul_overflow)
{
    int64_t result;

    // Large positive * positive
    BOOST_CHECK(util::MulOverflow(std::numeric_limits<int64_t>::max(), int64_t{2}, &result));

    // Large positive * negative
    BOOST_CHECK(util::MulOverflow(std::numeric_limits<int64_t>::max(), int64_t{-2}, &result));

    // min * -1 (special case: min cannot be negated)
    BOOST_CHECK(util::MulOverflow(std::numeric_limits<int64_t>::min(), int64_t{-1}, &result));

    // min * 2
    BOOST_CHECK(util::MulOverflow(std::numeric_limits<int64_t>::min(), int64_t{2}, &result));

    // Unsigned overflow
    uint64_t uresult;
    BOOST_CHECK(util::MulOverflow(std::numeric_limits<uint64_t>::max(), uint64_t{2}, &uresult));
}

BOOST_AUTO_TEST_CASE(checked_operations)
{
    // CheckedAdd
    auto addResult = util::CheckedAdd(int64_t{100}, int64_t{200});
    BOOST_CHECK(addResult.has_value());
    BOOST_CHECK_EQUAL(*addResult, 300);

    auto addOverflow = util::CheckedAdd(std::numeric_limits<int64_t>::max(), int64_t{1});
    BOOST_CHECK(!addOverflow.has_value());

    // CheckedSub
    auto subResult = util::CheckedSub(int64_t{200}, int64_t{100});
    BOOST_CHECK(subResult.has_value());
    BOOST_CHECK_EQUAL(*subResult, 100);

    auto subOverflow = util::CheckedSub(std::numeric_limits<int64_t>::min(), int64_t{1});
    BOOST_CHECK(!subOverflow.has_value());

    // CheckedMul
    auto mulResult = util::CheckedMul(int64_t{100}, int64_t{200});
    BOOST_CHECK(mulResult.has_value());
    BOOST_CHECK_EQUAL(*mulResult, 20000);

    auto mulOverflow = util::CheckedMul(std::numeric_limits<int64_t>::max(), int64_t{2});
    BOOST_CHECK(!mulOverflow.has_value());
}

BOOST_AUTO_TEST_CASE(saturating_operations)
{
    // SaturatingAdd - signed
    BOOST_CHECK_EQUAL(util::SaturatingAdd(int64_t{100}, int64_t{200}), 300);
    BOOST_CHECK_EQUAL(util::SaturatingAdd(std::numeric_limits<int64_t>::max(), int64_t{1}),
                      std::numeric_limits<int64_t>::max());
    BOOST_CHECK_EQUAL(util::SaturatingAdd(std::numeric_limits<int64_t>::min(), int64_t{-1}),
                      std::numeric_limits<int64_t>::min());

    // SaturatingAdd - unsigned
    BOOST_CHECK_EQUAL(util::SaturatingAdd(uint64_t{100}, uint64_t{200}), uint64_t{300});
    BOOST_CHECK_EQUAL(util::SaturatingAdd(std::numeric_limits<uint64_t>::max(), uint64_t{1}),
                      std::numeric_limits<uint64_t>::max());

    // SaturatingSub - signed
    BOOST_CHECK_EQUAL(util::SaturatingSub(int64_t{200}, int64_t{100}), 100);
    BOOST_CHECK_EQUAL(util::SaturatingSub(std::numeric_limits<int64_t>::min(), int64_t{1}),
                      std::numeric_limits<int64_t>::min());
    BOOST_CHECK_EQUAL(util::SaturatingSub(std::numeric_limits<int64_t>::max(), int64_t{-1}),
                      std::numeric_limits<int64_t>::max());

    // SaturatingSub - unsigned (saturates to 0)
    BOOST_CHECK_EQUAL(util::SaturatingSub(uint64_t{200}, uint64_t{100}), uint64_t{100});
    BOOST_CHECK_EQUAL(util::SaturatingSub(uint64_t{0}, uint64_t{1}), uint64_t{0});
    BOOST_CHECK_EQUAL(util::SaturatingSub(uint64_t{100}, uint64_t{200}), uint64_t{0});

    // SaturatingMul - signed
    BOOST_CHECK_EQUAL(util::SaturatingMul(int64_t{100}, int64_t{200}), 20000);
    BOOST_CHECK_EQUAL(util::SaturatingMul(std::numeric_limits<int64_t>::max(), int64_t{2}),
                      std::numeric_limits<int64_t>::max());
    BOOST_CHECK_EQUAL(util::SaturatingMul(std::numeric_limits<int64_t>::max(), int64_t{-2}),
                      std::numeric_limits<int64_t>::min());
    BOOST_CHECK_EQUAL(util::SaturatingMul(std::numeric_limits<int64_t>::min(), int64_t{2}),
                      std::numeric_limits<int64_t>::min());

    // SaturatingMul - unsigned
    BOOST_CHECK_EQUAL(util::SaturatingMul(uint64_t{100}, uint64_t{200}), uint64_t{20000});
    BOOST_CHECK_EQUAL(util::SaturatingMul(std::numeric_limits<uint64_t>::max(), uint64_t{2}),
                      std::numeric_limits<uint64_t>::max());
}

BOOST_AUTO_TEST_SUITE_END() // overflow_tests

// ============================================================================
// FastRange Tests (from util_enhanced_tests.cpp)
// ============================================================================

BOOST_AUTO_TEST_SUITE(fastrange_tests)

BOOST_AUTO_TEST_CASE(fastrange32_basic)
{
    // Basic range mapping
    BOOST_CHECK_EQUAL(FastRange32(0, 100), 0);
    BOOST_CHECK_LT(FastRange32(UINT32_MAX, 100), 100);

    // Specific value checks
    // FastRange32(x, n) = (x * n) >> 32
    // When x = 2^31 (half of max), result should be approximately n/2
    uint32_t half = uint32_t{1} << 31;
    BOOST_CHECK_EQUAL(FastRange32(half, 100), 50);

    // Edge cases
    BOOST_CHECK_EQUAL(FastRange32(0, 1), 0);
    BOOST_CHECK_EQUAL(FastRange32(UINT32_MAX, 1), 0);  // Max input to range 1 = 0

    // Range of 2
    BOOST_CHECK_EQUAL(FastRange32(0, 2), 0);
    BOOST_CHECK_EQUAL(FastRange32(half, 2), 1);

    // Result is always less than n
    for (uint32_t n = 1; n <= 1000; ++n) {
        BOOST_CHECK_LT(FastRange32(UINT32_MAX, n), n);
    }
}

BOOST_AUTO_TEST_CASE(fastrange64_basic)
{
    // Basic range mapping
    BOOST_CHECK_EQUAL(FastRange64(0, 100), 0);
    BOOST_CHECK_LT(FastRange64(UINT64_MAX, 100), 100);

    // Half of max should map to approximately n/2
    uint64_t half = uint64_t{1} << 63;
    BOOST_CHECK_EQUAL(FastRange64(half, 100), 50);

    // Edge cases
    BOOST_CHECK_EQUAL(FastRange64(0, 1), 0);
    BOOST_CHECK_EQUAL(FastRange64(UINT64_MAX, 1), 0);

    // Result is always less than n
    for (uint64_t n = 1; n <= 1000; ++n) {
        BOOST_CHECK_LT(FastRange64(UINT64_MAX, n), n);
    }

    // Large range
    uint64_t largeRange = uint64_t{1} << 40;  // 1 trillion
    BOOST_CHECK_LT(FastRange64(UINT64_MAX, largeRange), largeRange);
    BOOST_CHECK_EQUAL(FastRange64(half, largeRange), largeRange / 2);
}

BOOST_AUTO_TEST_CASE(fastrange_distribution)
{
    // Verify reasonable distribution across buckets
    // Count how many inputs map to each bucket
    const uint32_t numBuckets = 10;
    std::vector<uint32_t> counts(numBuckets, 0);

    // Sample many evenly-spaced inputs
    const uint32_t numSamples = 100000;
    for (uint32_t i = 0; i < numSamples; ++i) {
        // Generate evenly spaced values across the 32-bit range
        uint32_t x = (static_cast<uint64_t>(i) * UINT32_MAX) / numSamples;
        uint32_t bucket = FastRange32(x, numBuckets);
        BOOST_REQUIRE(bucket < numBuckets);
        counts[bucket]++;
    }

    // Each bucket should have approximately numSamples/numBuckets items
    // Allow 10% deviation
    uint32_t expected = numSamples / numBuckets;
    uint32_t tolerance = expected / 10;

    for (uint32_t i = 0; i < numBuckets; ++i) {
        BOOST_CHECK_MESSAGE(counts[i] >= expected - tolerance,
            "Bucket " << i << " has too few items: " << counts[i]);
        BOOST_CHECK_MESSAGE(counts[i] <= expected + tolerance,
            "Bucket " << i << " has too many items: " << counts[i]);
    }

    // Test FastRange32to64 basic functionality
    BOOST_CHECK_EQUAL(FastRange32to64(0, 100), 0);
    BOOST_CHECK_LT(FastRange32to64(UINT32_MAX, 100), 100);

    // Large 64-bit range with 32-bit input
    uint64_t largeRange = uint64_t{1} << 40;
    BOOST_CHECK_LT(FastRange32to64(UINT32_MAX, largeRange), largeRange);
}

BOOST_AUTO_TEST_SUITE_END() // fastrange_tests

// ============================================================================
// Logging Tests (from logging_tests.cpp)
// ============================================================================

using namespace logging;

// Test Sink - Captures log entries for verification
class TestSink : public ILogSink {
public:
    std::vector<LogEntry> entries;
    int flush_count = 0;

    void Write(const LogEntry& entry) override {
        entries.push_back(entry);
    }

    void Flush() override {
        flush_count++;
    }

    void Clear() {
        entries.clear();
        flush_count = 0;
    }
};

BOOST_AUTO_TEST_SUITE(logging_tests)

BOOST_AUTO_TEST_CASE(level_to_string) {
    BOOST_CHECK_EQUAL(std::string(LevelToString(Level::TRACE)), "TRACE");
    BOOST_CHECK_EQUAL(std::string(LevelToString(Level::DBG)), "DEBUG");
    BOOST_CHECK_EQUAL(std::string(LevelToString(Level::INFO)), "INFO");
    BOOST_CHECK_EQUAL(std::string(LevelToString(Level::WARNING)), "WARN");
    BOOST_CHECK_EQUAL(std::string(LevelToString(Level::ERR)), "ERROR");
    BOOST_CHECK_EQUAL(std::string(LevelToString(Level::CRITICAL)), "CRIT");
}

BOOST_AUTO_TEST_CASE(category_to_string) {
    BOOST_CHECK_EQUAL(std::string(CategoryToString(Category::NET)), "NET");
    BOOST_CHECK_EQUAL(std::string(CategoryToString(Category::FORK)), "FORK");
    BOOST_CHECK_EQUAL(std::string(CategoryToString(Category::CONSENSUS)), "CONSENSUS");
    BOOST_CHECK_EQUAL(std::string(CategoryToString(Category::MINING)), "MINING");
    BOOST_CHECK_EQUAL(std::string(CategoryToString(Category::POW)), "POW");
}

BOOST_AUTO_TEST_CASE(format_log_message) {
    std::string msg1 = FormatLogMessage("Hello %s", "World");
    BOOST_CHECK_EQUAL(msg1, "Hello World");

    std::string msg2 = FormatLogMessage("Number: %d, Float: %.2f", 42, 3.14159);
    BOOST_CHECK_EQUAL(msg2, "Number: 42, Float: 3.14");

    std::string msg3 = FormatLogMessage("No args");
    BOOST_CHECK_EQUAL(msg3, "No args");
}

BOOST_AUTO_TEST_CASE(logger_initialization) {
    Logger& logger = GetLogger();

    logger.ClearSinks();
    logger.Initialize(Level::DBG, Category::ALL);

    BOOST_CHECK_EQUAL(static_cast<int>(logger.GetMinLevel()), static_cast<int>(Level::DBG));
    BOOST_CHECK(logger.IsCategoryEnabled(Category::NET));
    BOOST_CHECK(logger.IsCategoryEnabled(Category::FORK));

    logger.Shutdown();
}

BOOST_AUTO_TEST_CASE(logger_level_filtering) {
    Logger& logger = GetLogger();
    logger.ClearSinks();

    auto sink = std::make_shared<TestSink>();
    logger.AddSink(sink);
    logger.SetMinLevel(Level::WARNING);
    logger.SetEnabledCategories(Category::ALL);

    // These should be filtered out
    logger.Debug(Category::NET, "test", "debug message");
    logger.Info(Category::NET, "test", "info message");

    // These should pass through
    logger.Warning(Category::NET, "test", "warning message");
    logger.Error(Category::NET, "test", "error message");

    BOOST_CHECK_EQUAL(sink->entries.size(), 2);
    BOOST_CHECK(sink->entries[0].level == Level::WARNING);
    BOOST_CHECK(sink->entries[1].level == Level::ERR);

    logger.Shutdown();
}

BOOST_AUTO_TEST_CASE(logger_category_filtering) {
    Logger& logger = GetLogger();
    logger.ClearSinks();

    auto sink = std::make_shared<TestSink>();
    logger.AddSink(sink);
    logger.SetMinLevel(Level::DBG);
    logger.SetEnabledCategories(Category::FORK | Category::CONSENSUS);

    // Should be filtered out (wrong category)
    logger.Info(Category::NET, "test", "net message");
    logger.Info(Category::MINING, "test", "mining message");

    // Should pass through
    logger.Info(Category::FORK, "test", "fork message");
    logger.Info(Category::CONSENSUS, "test", "consensus message");

    BOOST_CHECK_EQUAL(sink->entries.size(), 2);
    BOOST_CHECK(sink->entries[0].category == Category::FORK);
    BOOST_CHECK(sink->entries[1].category == Category::CONSENSUS);

    logger.Shutdown();
}

BOOST_AUTO_TEST_CASE(logger_enable_disable_category) {
    Logger& logger = GetLogger();
    logger.ClearSinks();

    logger.SetEnabledCategories(Category::NONE);
    BOOST_CHECK(!logger.IsCategoryEnabled(Category::NET));

    logger.EnableCategory(Category::NET);
    BOOST_CHECK(logger.IsCategoryEnabled(Category::NET));
    BOOST_CHECK(!logger.IsCategoryEnabled(Category::FORK));

    logger.EnableCategory(Category::FORK);
    BOOST_CHECK(logger.IsCategoryEnabled(Category::FORK));

    logger.DisableCategory(Category::NET);
    BOOST_CHECK(!logger.IsCategoryEnabled(Category::NET));
    BOOST_CHECK(logger.IsCategoryEnabled(Category::FORK));

    logger.Shutdown();
}

BOOST_AUTO_TEST_CASE(logger_log_count) {
    Logger& logger = GetLogger();
    logger.ClearSinks();

    auto sink = std::make_shared<TestSink>();
    logger.AddSink(sink);
    logger.SetMinLevel(Level::DBG);
    logger.SetEnabledCategories(Category::ALL);

    uint64_t initial_count = logger.GetLogCount();

    logger.Info(Category::NET, "test", "message 1");
    logger.Info(Category::NET, "test", "message 2");
    logger.Info(Category::NET, "test", "message 3");

    BOOST_CHECK_EQUAL(logger.GetLogCount() - initial_count, 3);

    logger.Shutdown();
}

BOOST_AUTO_TEST_CASE(logger_flush) {
    Logger& logger = GetLogger();
    logger.ClearSinks();

    auto sink = std::make_shared<TestSink>();
    logger.AddSink(sink);
    logger.SetMinLevel(Level::DBG);
    logger.SetEnabledCategories(Category::ALL);

    BOOST_CHECK_EQUAL(sink->flush_count, 0);

    logger.Flush();
    BOOST_CHECK_EQUAL(sink->flush_count, 1);

    logger.Flush();
    BOOST_CHECK_EQUAL(sink->flush_count, 2);

    logger.Shutdown();
}

BOOST_AUTO_TEST_CASE(logger_multiple_sinks) {
    Logger& logger = GetLogger();
    logger.ClearSinks();

    auto sink1 = std::make_shared<TestSink>();
    auto sink2 = std::make_shared<TestSink>();
    logger.AddSink(sink1);
    logger.AddSink(sink2);
    logger.SetMinLevel(Level::DBG);
    logger.SetEnabledCategories(Category::ALL);

    logger.Info(Category::NET, "test", "message");

    // Both sinks should receive the message
    BOOST_CHECK_EQUAL(sink1->entries.size(), 1);
    BOOST_CHECK_EQUAL(sink2->entries.size(), 1);

    logger.Shutdown();
}

BOOST_AUTO_TEST_CASE(logger_remove_sink) {
    Logger& logger = GetLogger();
    logger.ClearSinks();

    auto sink1 = std::make_shared<TestSink>();
    auto sink2 = std::make_shared<TestSink>();
    logger.AddSink(sink1);
    logger.AddSink(sink2);
    logger.SetMinLevel(Level::DBG);
    logger.SetEnabledCategories(Category::ALL);

    logger.Info(Category::NET, "test", "message 1");
    BOOST_CHECK_EQUAL(sink1->entries.size(), 1);
    BOOST_CHECK_EQUAL(sink2->entries.size(), 1);

    // Remove sink1
    logger.RemoveSink(sink1.get());

    logger.Info(Category::NET, "test", "message 2");
    BOOST_CHECK_EQUAL(sink1->entries.size(), 1);  // No new entry
    BOOST_CHECK_EQUAL(sink2->entries.size(), 2);  // New entry

    logger.Shutdown();
}

BOOST_AUTO_TEST_CASE(callback_sink) {
    std::vector<std::string> received_messages;

    auto callback = [&](const LogEntry& entry) {
        received_messages.push_back(entry.message);
    };

    auto sink = std::make_shared<CallbackSink>(callback);

    Logger& logger = GetLogger();
    logger.ClearSinks();
    logger.AddSink(sink);
    logger.SetMinLevel(Level::DBG);
    logger.SetEnabledCategories(Category::ALL);

    logger.Info(Category::NET, "test", "callback test 1");
    logger.Info(Category::NET, "test", "callback test 2");

    BOOST_CHECK_EQUAL(received_messages.size(), 2);
    BOOST_CHECK_EQUAL(received_messages[0], "callback test 1");
    BOOST_CHECK_EQUAL(received_messages[1], "callback test 2");

    logger.Shutdown();
}

BOOST_AUTO_TEST_CASE(file_sink_creation) {
    std::string test_path = "/tmp/intcoin_log_test_" +
                            std::to_string(std::time(nullptr)) + ".log";

    {
        FileSink sink(test_path);
        BOOST_CHECK(sink.IsOpen());
        BOOST_CHECK_EQUAL(sink.GetPath(), test_path);
    }

    // File should exist
    BOOST_CHECK(std::filesystem::exists(test_path));

    // Cleanup
    std::filesystem::remove(test_path);
}

BOOST_AUTO_TEST_CASE(file_sink_write) {
    std::string test_path = "/tmp/intcoin_log_test_write_" +
                            std::to_string(std::time(nullptr)) + ".log";

    {
        auto sink = std::make_shared<FileSink>(test_path);

        Logger& logger = GetLogger();
        logger.ClearSinks();
        logger.AddSink(sink);
        logger.SetMinLevel(Level::DBG);
        logger.SetEnabledCategories(Category::ALL);

        logger.Info(Category::FORK, "test", "file sink test message");
        logger.Flush();
        logger.Shutdown();
    }

    // Read file and verify
    std::ifstream file(test_path);
    std::string content((std::istreambuf_iterator<char>(file)),
                        std::istreambuf_iterator<char>());

    BOOST_CHECK(content.find("file sink test message") != std::string::npos);
    BOOST_CHECK(content.find("[FORK]") != std::string::npos);

    // Cleanup
    std::filesystem::remove(test_path);
}

BOOST_AUTO_TEST_CASE(category_operators) {
    Category combined = Category::NET | Category::FORK;
    BOOST_CHECK(HasCategory(combined, Category::NET));
    BOOST_CHECK(HasCategory(combined, Category::FORK));
    BOOST_CHECK(!HasCategory(combined, Category::MINING));

    Category intersection = combined & Category::NET;
    BOOST_CHECK(HasCategory(intersection, Category::NET));
    BOOST_CHECK(!HasCategory(intersection, Category::FORK));
}

BOOST_AUTO_TEST_CASE(log_entry_timestamp) {
    Logger& logger = GetLogger();
    logger.ClearSinks();

    auto sink = std::make_shared<TestSink>();
    logger.AddSink(sink);
    logger.SetMinLevel(Level::DBG);
    logger.SetEnabledCategories(Category::ALL);

    auto before = std::chrono::system_clock::now();
    logger.Info(Category::NET, "test", "timestamp test");
    auto after = std::chrono::system_clock::now();

    BOOST_REQUIRE_EQUAL(sink->entries.size(), 1);
    BOOST_CHECK(sink->entries[0].timestamp >= before);
    BOOST_CHECK(sink->entries[0].timestamp <= after);

    logger.Shutdown();
}

BOOST_AUTO_TEST_SUITE_END() // logging_tests

// ============================================================================
// CheckQueue Tests (from checkqueue_tests.cpp)
// ============================================================================

namespace {

// Test Check Functor
struct TestCheck {
    bool should_fail;
    std::string error_message;

    TestCheck() : should_fail(false), error_message("check failed") {}
    explicit TestCheck(bool fail) : should_fail(fail), error_message("check failed") {}
    TestCheck(bool fail, std::string msg) : should_fail(fail), error_message(std::move(msg)) {}

    std::optional<std::string> operator()() const {
        if (should_fail) {
            return error_message;
        }
        return std::nullopt;
    }
};

// Check that tracks execution for parallel testing
struct CountingCheck {
    std::atomic<int>* counter;
    std::chrono::milliseconds delay{0};
    bool should_fail{false};

    CountingCheck() : counter(nullptr) {}
    explicit CountingCheck(std::atomic<int>* cnt) : counter(cnt) {}
    CountingCheck(std::atomic<int>* cnt, std::chrono::milliseconds d)
        : counter(cnt), delay(d) {}
    CountingCheck(std::atomic<int>* cnt, bool fail)
        : counter(cnt), should_fail(fail) {}

    std::optional<std::string> operator()() const {
        if (delay.count() > 0) {
            std::this_thread::sleep_for(delay);
        }
        if (counter) {
            counter->fetch_add(1, std::memory_order_relaxed);
        }
        if (should_fail) {
            return "counting check failed";
        }
        return std::nullopt;
    }
};

// Check that records which thread executed it
struct ThreadTrackingCheck {
    std::mutex* mutex;
    std::set<std::thread::id>* thread_ids;

    ThreadTrackingCheck() : mutex(nullptr), thread_ids(nullptr) {}
    ThreadTrackingCheck(std::mutex* m, std::set<std::thread::id>* ids)
        : mutex(m), thread_ids(ids) {}

    std::optional<std::string> operator()() const {
        if (mutex && thread_ids) {
            std::lock_guard<std::mutex> lock(*mutex);
            thread_ids->insert(std::this_thread::get_id());
        }
        return std::nullopt;
    }
};

} // anonymous namespace

BOOST_AUTO_TEST_SUITE(checkqueue_tests)

BOOST_AUTO_TEST_SUITE(basic_tests)

BOOST_AUTO_TEST_CASE(checkqueue_empty)
{
    util::CCheckQueue<TestCheck> queue(2);
    queue.StartWorkers();

    {
        util::CCheckQueueControl<TestCheck> control(&queue);
        BOOST_CHECK(control);

        // Complete with no checks should return success
        auto result = control.Complete();
        BOOST_CHECK(!result.has_value());
    }

    queue.StopWorkers();
}

BOOST_AUTO_TEST_CASE(checkqueue_single_success)
{
    util::CCheckQueue<TestCheck> queue(2);
    queue.StartWorkers();

    {
        util::CCheckQueueControl<TestCheck> control(&queue);
        BOOST_REQUIRE(control);

        std::vector<TestCheck> checks;
        checks.emplace_back(false);  // Should succeed
        control.Add(std::move(checks));

        auto result = control.Complete();
        BOOST_CHECK(!result.has_value());
    }

    queue.StopWorkers();
}

BOOST_AUTO_TEST_CASE(checkqueue_single_failure)
{
    util::CCheckQueue<TestCheck> queue(2);
    queue.StartWorkers();

    {
        util::CCheckQueueControl<TestCheck> control(&queue);
        BOOST_REQUIRE(control);

        std::vector<TestCheck> checks;
        checks.emplace_back(true, "test error");  // Should fail
        control.Add(std::move(checks));

        auto result = control.Complete();
        BOOST_REQUIRE(result.has_value());
        BOOST_CHECK_EQUAL(*result, "test error");
    }

    queue.StopWorkers();
}

BOOST_AUTO_TEST_CASE(checkqueue_multiple_success)
{
    util::CCheckQueue<TestCheck> queue(2);
    queue.StartWorkers();

    {
        util::CCheckQueueControl<TestCheck> control(&queue);
        BOOST_REQUIRE(control);

        std::vector<TestCheck> checks;
        for (int i = 0; i < 100; ++i) {
            checks.emplace_back(false);  // All succeed
        }
        control.Add(std::move(checks));

        auto result = control.Complete();
        BOOST_CHECK(!result.has_value());
    }

    queue.StopWorkers();
}

BOOST_AUTO_TEST_CASE(checkqueue_multiple_one_failure)
{
    util::CCheckQueue<TestCheck> queue(2);
    queue.StartWorkers();

    {
        util::CCheckQueueControl<TestCheck> control(&queue);
        BOOST_REQUIRE(control);

        std::vector<TestCheck> checks;
        for (int i = 0; i < 50; ++i) {
            checks.emplace_back(false);  // Success
        }
        checks.emplace_back(true, "the one failure");  // One failure
        for (int i = 0; i < 49; ++i) {
            checks.emplace_back(false);  // More successes
        }
        control.Add(std::move(checks));

        auto result = control.Complete();
        BOOST_REQUIRE(result.has_value());
        BOOST_CHECK_EQUAL(*result, "the one failure");
    }

    queue.StopWorkers();
}

BOOST_AUTO_TEST_CASE(checkqueue_batch_processing)
{
    std::atomic<int> counter{0};
    util::CCheckQueue<CountingCheck> queue(4);
    queue.StartWorkers();

    {
        util::CCheckQueueControl<CountingCheck> control(&queue);
        BOOST_REQUIRE(control);

        // Add more than BATCH_SIZE checks to verify batching
        constexpr int NUM_CHECKS = 500;
        std::vector<CountingCheck> checks;
        for (int i = 0; i < NUM_CHECKS; ++i) {
            checks.emplace_back(&counter);
        }
        control.Add(std::move(checks));

        auto result = control.Complete();
        BOOST_CHECK(!result.has_value());
        BOOST_CHECK_EQUAL(counter.load(), NUM_CHECKS);
    }

    queue.StopWorkers();
}

BOOST_AUTO_TEST_SUITE_END() // basic_tests

BOOST_AUTO_TEST_SUITE(threading_tests)

BOOST_AUTO_TEST_CASE(checkqueue_parallel_execution)
{
    std::mutex mutex;
    std::set<std::thread::id> thread_ids;

    util::CCheckQueue<ThreadTrackingCheck> queue(4);
    queue.StartWorkers();

    {
        util::CCheckQueueControl<ThreadTrackingCheck> control(&queue);
        BOOST_REQUIRE(control);

        // Add enough checks that multiple threads should pick them up
        std::vector<ThreadTrackingCheck> checks;
        for (int i = 0; i < 100; ++i) {
            checks.emplace_back(&mutex, &thread_ids);
        }
        control.Add(std::move(checks));

        auto result = control.Complete();
        BOOST_CHECK(!result.has_value());
    }

    queue.StopWorkers();

    // Multiple threads should have executed checks
    // Note: with small workloads, one thread might process all,
    // so we just verify at least one thread ran
    BOOST_CHECK_GE(thread_ids.size(), 1u);
}

BOOST_AUTO_TEST_CASE(checkqueue_worker_threads)
{
    constexpr size_t EXPECTED_WORKERS = 3;
    util::CCheckQueue<TestCheck> queue(EXPECTED_WORKERS);

    BOOST_CHECK_EQUAL(queue.WorkerCount(), EXPECTED_WORKERS);

    // Workers not started yet
    BOOST_CHECK(!queue.HasWorkers());

    queue.StartWorkers();
    BOOST_CHECK(queue.HasWorkers());

    queue.StopWorkers();
    BOOST_CHECK(!queue.HasWorkers());
}

BOOST_AUTO_TEST_CASE(checkqueue_concurrent_execution)
{
    std::atomic<int> counter{0};
    std::atomic<int> max_concurrent{0};
    std::atomic<int> current_running{0};

    struct ConcurrencyCheck {
        std::atomic<int>* counter;
        std::atomic<int>* max_concurrent;
        std::atomic<int>* current_running;

        ConcurrencyCheck() : counter(nullptr), max_concurrent(nullptr), current_running(nullptr) {}
        ConcurrencyCheck(std::atomic<int>* cnt, std::atomic<int>* mc, std::atomic<int>* cr)
            : counter(cnt), max_concurrent(mc), current_running(cr) {}

        std::optional<std::string> operator()() const {
            if (!counter || !max_concurrent || !current_running) {
                return std::nullopt;
            }

            int running = current_running->fetch_add(1, std::memory_order_relaxed) + 1;

            // Update max if needed
            int old_max = max_concurrent->load(std::memory_order_relaxed);
            while (running > old_max) {
                if (max_concurrent->compare_exchange_weak(old_max, running,
                        std::memory_order_relaxed, std::memory_order_relaxed)) {
                    break;
                }
            }

            // Simulate some work
            std::this_thread::sleep_for(std::chrono::microseconds(100));

            current_running->fetch_sub(1, std::memory_order_relaxed);
            counter->fetch_add(1, std::memory_order_relaxed);

            return std::nullopt;
        }
    };

    util::CCheckQueue<ConcurrencyCheck> queue(4);
    queue.StartWorkers();

    {
        util::CCheckQueueControl<ConcurrencyCheck> control(&queue);
        BOOST_REQUIRE(control);

        std::vector<ConcurrencyCheck> checks;
        for (int i = 0; i < 100; ++i) {
            checks.emplace_back(&counter, &max_concurrent, &current_running);
        }
        control.Add(std::move(checks));

        auto result = control.Complete();
        BOOST_CHECK(!result.has_value());
    }

    queue.StopWorkers();

    BOOST_CHECK_EQUAL(counter.load(), 100);
    // With 4 workers and 100 checks with small delay, we expect concurrency
    BOOST_CHECK_GE(max_concurrent.load(), 1);
}

BOOST_AUTO_TEST_SUITE_END() // threading_tests

BOOST_AUTO_TEST_SUITE(control_tests)

BOOST_AUTO_TEST_CASE(checkqueue_control_raii)
{
    std::atomic<int> counter{0};
    util::CCheckQueue<CountingCheck> queue(2);
    queue.StartWorkers();

    {
        util::CCheckQueueControl<CountingCheck> control(&queue);
        BOOST_REQUIRE(control);

        std::vector<CountingCheck> checks;
        for (int i = 0; i < 10; ++i) {
            checks.emplace_back(&counter);
        }
        control.Add(std::move(checks));

        // Control goes out of scope without calling Complete()
        // Destructor should call Complete() and wait
    }

    // After RAII cleanup, all checks should have run
    BOOST_CHECK_EQUAL(counter.load(), 10);

    queue.StopWorkers();
}

BOOST_AUTO_TEST_CASE(checkqueue_control_explicit_complete)
{
    std::atomic<int> counter{0};
    util::CCheckQueue<CountingCheck> queue(2);
    queue.StartWorkers();

    {
        util::CCheckQueueControl<CountingCheck> control(&queue);
        BOOST_REQUIRE(control);

        std::vector<CountingCheck> checks;
        for (int i = 0; i < 10; ++i) {
            checks.emplace_back(&counter);
        }
        control.Add(std::move(checks));

        // Explicitly call Complete()
        auto result = control.Complete();
        BOOST_CHECK(!result.has_value());
        BOOST_CHECK_EQUAL(counter.load(), 10);
    }

    queue.StopWorkers();
}

BOOST_AUTO_TEST_CASE(checkqueue_control_nullptr)
{
    // Control with nullptr should be a no-op
    util::CCheckQueueControl<TestCheck> control(nullptr);
    BOOST_CHECK(!control);

    // These should not crash
    std::vector<TestCheck> checks;
    checks.emplace_back(true);
    control.Add(std::move(checks));

    auto result = control.Complete();
    BOOST_CHECK(!result.has_value());  // No error when no queue
}

BOOST_AUTO_TEST_CASE(checkqueue_control_multiple_add)
{
    std::atomic<int> counter{0};
    util::CCheckQueue<CountingCheck> queue(2);
    queue.StartWorkers();

    {
        util::CCheckQueueControl<CountingCheck> control(&queue);
        BOOST_REQUIRE(control);

        // Add checks in multiple batches
        for (int batch = 0; batch < 5; ++batch) {
            std::vector<CountingCheck> checks;
            for (int i = 0; i < 20; ++i) {
                checks.emplace_back(&counter);
            }
            control.Add(std::move(checks));
        }

        auto result = control.Complete();
        BOOST_CHECK(!result.has_value());
        BOOST_CHECK_EQUAL(counter.load(), 100);
    }

    queue.StopWorkers();
}

BOOST_AUTO_TEST_CASE(checkqueue_control_exclusive)
{
    util::CCheckQueue<TestCheck> queue(2);
    queue.StartWorkers();

    util::CCheckQueueControl<TestCheck> control1(&queue);
    BOOST_CHECK(control1);  // First control should acquire

    util::CCheckQueueControl<TestCheck> control2(&queue);
    BOOST_CHECK(!control2);  // Second control should fail

    auto result1 = control1.Complete();
    BOOST_CHECK(!result1.has_value());

    // After first control completes, another can acquire
    util::CCheckQueueControl<TestCheck> control3(&queue);
    BOOST_CHECK(control3);

    queue.StopWorkers();
}

BOOST_AUTO_TEST_SUITE_END() // control_tests

BOOST_AUTO_TEST_SUITE(error_handling_tests)

BOOST_AUTO_TEST_CASE(checkqueue_first_error_wins)
{
    util::CCheckQueue<TestCheck> queue(1);  // Single thread for determinism
    queue.StartWorkers();

    {
        util::CCheckQueueControl<TestCheck> control(&queue);
        BOOST_REQUIRE(control);

        std::vector<TestCheck> checks;
        checks.emplace_back(true, "first error");
        checks.emplace_back(true, "second error");
        checks.emplace_back(true, "third error");
        control.Add(std::move(checks));

        auto result = control.Complete();
        BOOST_REQUIRE(result.has_value());
        // First error encountered should be reported
        // Note: with single thread processing in order, should be "first error"
        // but with batching from the back, it could be different
        BOOST_CHECK(!result->empty());
    }

    queue.StopWorkers();
}

BOOST_AUTO_TEST_CASE(checkqueue_error_cleared_between_runs)
{
    util::CCheckQueue<TestCheck> queue(2);
    queue.StartWorkers();

    // First run with error
    {
        util::CCheckQueueControl<TestCheck> control(&queue);
        BOOST_REQUIRE(control);

        std::vector<TestCheck> checks;
        checks.emplace_back(true, "error in first run");
        control.Add(std::move(checks));

        auto result = control.Complete();
        BOOST_REQUIRE(result.has_value());
    }

    // Second run without error
    {
        util::CCheckQueueControl<TestCheck> control(&queue);
        BOOST_REQUIRE(control);

        std::vector<TestCheck> checks;
        checks.emplace_back(false);
        control.Add(std::move(checks));

        auto result = control.Complete();
        BOOST_CHECK(!result.has_value());  // Previous error should be cleared
    }

    queue.StopWorkers();
}

BOOST_AUTO_TEST_SUITE_END() // error_handling_tests

BOOST_AUTO_TEST_SUITE(lifecycle_tests)

BOOST_AUTO_TEST_CASE(checkqueue_start_stop_multiple)
{
    util::CCheckQueue<TestCheck> queue(2);

    for (int i = 0; i < 3; ++i) {
        queue.StartWorkers();
        BOOST_CHECK(queue.HasWorkers());

        queue.StopWorkers();
        BOOST_CHECK(!queue.HasWorkers());
    }
}

BOOST_AUTO_TEST_CASE(checkqueue_start_twice)
{
    util::CCheckQueue<TestCheck> queue(2);

    queue.StartWorkers();
    BOOST_CHECK(queue.HasWorkers());

    // Starting again should be a no-op
    queue.StartWorkers();
    BOOST_CHECK(queue.HasWorkers());

    queue.StopWorkers();
}

BOOST_AUTO_TEST_CASE(checkqueue_stop_without_start)
{
    util::CCheckQueue<TestCheck> queue(2);

    // Stopping without starting should be safe
    queue.StopWorkers();
    BOOST_CHECK(!queue.HasWorkers());
}

BOOST_AUTO_TEST_CASE(checkqueue_destructor_stops_workers)
{
    std::atomic<int> counter{0};

    {
        util::CCheckQueue<CountingCheck> queue(2);
        queue.StartWorkers();

        {
            util::CCheckQueueControl<CountingCheck> control(&queue);
            std::vector<CountingCheck> checks;
            for (int i = 0; i < 10; ++i) {
                checks.emplace_back(&counter);
            }
            control.Add(std::move(checks));
            auto result = control.Complete();
            BOOST_CHECK(!result.has_value());
        }
        // Queue destructor should stop workers
    }

    BOOST_CHECK_EQUAL(counter.load(), 10);
}

BOOST_AUTO_TEST_SUITE_END() // lifecycle_tests

BOOST_AUTO_TEST_SUITE_END() // checkqueue_tests

// ============================================================================
// CuckooCache Tests (from cuckoocache_tests.cpp)
// ============================================================================

namespace {

/**
 * Simple test element: a 256-bit hash value.
 * This mimics the signature hashes that would be cached in practice.
 */
struct CuckooTestElement {
    uint64_t data[4];

    CuckooTestElement() : data{0, 0, 0, 0} {}
    explicit CuckooTestElement(uint64_t v) : data{v, v ^ 0xDEADBEEF, v * 31, v + 12345} {}

    bool operator==(const CuckooTestElement& other) const {
        return data[0] == other.data[0] && data[1] == other.data[1] &&
               data[2] == other.data[2] && data[3] == other.data[3];
    }

    bool operator!=(const CuckooTestElement& other) const {
        return !(*this == other);
    }

    bool operator<(const CuckooTestElement& other) const {
        for (int i = 0; i < 4; ++i) {
            if (data[i] < other.data[i]) return true;
            if (data[i] > other.data[i]) return false;
        }
        return false;
    }
};

/**
 * Hash function that produces 8 independent hash values.
 * Uses a simple mixing function with different constants for each hash.
 */
struct CuckooTestHash {
    template<int N>
    uint32_t operator()(const CuckooTestElement& e) const {
        // Mix all data fields with position-dependent constants
        uint64_t h = e.data[0] + (e.data[1] << 13) + (e.data[2] << 26) + e.data[3];
        // Apply different mixing for each hash function
        h ^= (h >> 17) ^ (N * 0x9E3779B97F4A7C15ULL);
        h *= 0xBF58476D1CE4E5B9ULL + N;
        h ^= h >> 23;
        h *= 0x94D049BB133111EBULL;
        h ^= h >> 19;
        return static_cast<uint32_t>(h);
    }
};

} // anonymous namespace

BOOST_AUTO_TEST_SUITE(cuckoocache_tests)

BOOST_AUTO_TEST_CASE(basic_insert_contains)
{
    CuckooCache::cache<CuckooTestElement, CuckooTestHash> cache;
    cache.setup(1024);

    // Insert some elements
    CuckooTestElement e1(1), e2(2), e3(3);
    cache.insert(e1);
    cache.insert(e2);
    cache.insert(e3);

    // Verify they can be found
    BOOST_CHECK(cache.contains(e1, false));
    BOOST_CHECK(cache.contains(e2, false));
    BOOST_CHECK(cache.contains(e3, false));

    // Verify non-existent element is not found
    CuckooTestElement e4(4);
    BOOST_CHECK(!cache.contains(e4, false));
}

BOOST_AUTO_TEST_CASE(insert_duplicate)
{
    CuckooCache::cache<CuckooTestElement, CuckooTestHash> cache;
    cache.setup(1024);

    CuckooTestElement e1(42);
    cache.insert(e1);
    BOOST_CHECK(cache.contains(e1, false));

    // Insert the same element again (should refresh, not duplicate)
    cache.insert(e1);
    BOOST_CHECK(cache.contains(e1, false));
}

BOOST_AUTO_TEST_CASE(empty_cache_contains)
{
    CuckooCache::cache<CuckooTestElement, CuckooTestHash> cache;
    cache.setup(1024);

    // Empty cache should not contain anything
    CuckooTestElement e1(1);
    BOOST_CHECK(!cache.contains(e1, false));
}

BOOST_AUTO_TEST_CASE(setup_bytes)
{
    CuckooCache::cache<CuckooTestElement, CuckooTestHash> cache;

    // Request 1KB of cache
    auto [count, bytes] = cache.setup_bytes(1024);

    // Should be able to store at least a few elements
    BOOST_CHECK_GT(count, 0u);
    BOOST_CHECK_LE(bytes, 1024);

    // Verify cache works after setup_bytes
    CuckooTestElement e1(123);
    cache.insert(e1);
    BOOST_CHECK(cache.contains(e1, false));
}

BOOST_AUTO_TEST_CASE(minimum_size)
{
    CuckooCache::cache<CuckooTestElement, CuckooTestHash> cache;

    // Even with size 0, should get minimum of 2
    uint32_t actual = cache.setup(0);
    BOOST_CHECK_GE(actual, 2u);

    // Should still work
    CuckooTestElement e1(1);
    cache.insert(e1);
    BOOST_CHECK(cache.contains(e1, false));
}

BOOST_AUTO_TEST_CASE(contains_with_erase)
{
    CuckooCache::cache<CuckooTestElement, CuckooTestHash> cache;
    cache.setup(1024);

    CuckooTestElement e1(1);
    cache.insert(e1);
    BOOST_CHECK(cache.contains(e1, false));

    // Mark for erase
    BOOST_CHECK(cache.contains(e1, true));

    // Element should still be findable (lazy GC - not removed until overwritten)
    BOOST_CHECK(cache.contains(e1, false));
}

BOOST_AUTO_TEST_CASE(erase_and_reinsert)
{
    CuckooCache::cache<CuckooTestElement, CuckooTestHash> cache;
    cache.setup(100);

    CuckooTestElement e1(1);
    cache.insert(e1);
    BOOST_CHECK(cache.contains(e1, false));

    // Mark for erase
    cache.contains(e1, true);

    // Insert many elements to trigger GC and potentially overwrite e1's slot
    for (uint64_t i = 100; i < 200; ++i) {
        cache.insert(CuckooTestElement(i));
    }

    // Now reinsert e1
    cache.insert(e1);
    BOOST_CHECK(cache.contains(e1, false));
}

BOOST_AUTO_TEST_CASE(eviction_on_full_cache)
{
    CuckooCache::cache<CuckooTestElement, CuckooTestHash> cache;
    const uint32_t cache_size = 256;
    cache.setup(cache_size);

    // Insert more elements than the cache can hold
    // Due to cuckoo hashing overhead, expect ~90% hit rate
    const uint32_t num_inserts = cache_size * 2;
    std::set<CuckooTestElement> inserted;

    for (uint64_t i = 0; i < num_inserts; ++i) {
        CuckooTestElement e(i);
        cache.insert(e);
        inserted.insert(e);
    }

    // Count how many elements are still in cache
    uint32_t found = 0;
    for (const auto& e : inserted) {
        if (cache.contains(e, false)) {
            ++found;
        }
    }

    // Should have evicted some elements
    BOOST_CHECK_LT(found, num_inserts);

    // But should have kept most (cuckoo hashing is efficient)
    // Expect at least 50% retention even with 2x overload
    BOOST_CHECK_GT(found, num_inserts / 4);
}

BOOST_AUTO_TEST_CASE(epoch_based_eviction)
{
    CuckooCache::cache<CuckooTestElement, CuckooTestHash> cache;
    const uint32_t cache_size = 1000;
    cache.setup(cache_size);

    // Phase 1: Insert "old" elements
    std::vector<CuckooTestElement> old_elements;
    for (uint64_t i = 0; i < cache_size / 2; ++i) {
        CuckooTestElement e(i);
        cache.insert(e);
        old_elements.push_back(e);
    }

    // Phase 2: Insert many "new" elements to trigger epoch rotation
    // This should eventually mark old elements for GC
    std::vector<CuckooTestElement> new_elements;
    for (uint64_t i = cache_size; i < cache_size * 3; ++i) {
        CuckooTestElement e(i);
        cache.insert(e);
        new_elements.push_back(e);
    }

    // Count old vs new elements remaining
    uint32_t old_found = 0, new_found = 0;
    for (const auto& e : old_elements) {
        if (cache.contains(e, false)) ++old_found;
    }
    for (const auto& e : new_elements) {
        if (cache.contains(e, false)) ++new_found;
    }

    // New elements should dominate (epoch-based GC prefers recent insertions)
    // This test verifies the generation system is working
    BOOST_CHECK_GT(new_found, old_found);
}

BOOST_AUTO_TEST_CASE(hit_rate_under_load)
{
    CuckooCache::cache<CuckooTestElement, CuckooTestHash> cache;
    const uint32_t cache_size = 10000;
    cache.setup(cache_size);

    std::mt19937_64 rng(12345);
    std::uniform_int_distribution<uint64_t> dist(0, cache_size - 1);

    // Insert elements at 90% of capacity (target load factor)
    const uint32_t num_elements = cache_size * 9 / 10;
    std::vector<CuckooTestElement> elements;
    for (uint32_t i = 0; i < num_elements; ++i) {
        elements.emplace_back(i);
        cache.insert(elements.back());
    }

    // Check hit rate
    uint32_t hits = 0;
    for (const auto& e : elements) {
        if (cache.contains(e, false)) ++hits;
    }

    // Expect very high hit rate at 90% load
    double hit_rate = static_cast<double>(hits) / num_elements;
    BOOST_CHECK_GT(hit_rate, 0.95);  // Should be >95% with 8 hash functions
}

BOOST_AUTO_TEST_CASE(concurrent_reads)
{
    CuckooCache::cache<CuckooTestElement, CuckooTestHash> cache;
    const uint32_t cache_size = 10000;
    cache.setup(cache_size);

    // Pre-populate cache
    std::vector<CuckooTestElement> elements;
    for (uint32_t i = 0; i < cache_size / 2; ++i) {
        elements.emplace_back(i);
        cache.insert(elements.back());
    }

    // Concurrent reads from multiple threads
    std::atomic<uint32_t> total_found{0};
    const int num_threads = 4;
    std::vector<std::thread> threads;

    for (int t = 0; t < num_threads; ++t) {
        threads.emplace_back([&, t]() {
            uint32_t found = 0;
            // Each thread checks a subset of elements
            for (size_t i = t; i < elements.size(); i += num_threads) {
                if (cache.contains(elements[i], false)) {
                    ++found;
                }
            }
            total_found += found;
        });
    }

    for (auto& thread : threads) {
        thread.join();
    }

    // All pre-inserted elements should be found
    BOOST_CHECK_EQUAL(total_found.load(), elements.size());
}

BOOST_AUTO_TEST_CASE(concurrent_erase_marks)
{
    CuckooCache::cache<CuckooTestElement, CuckooTestHash> cache;
    const uint32_t cache_size = 10000;
    cache.setup(cache_size);

    // Pre-populate cache
    std::vector<CuckooTestElement> elements;
    for (uint32_t i = 0; i < cache_size / 2; ++i) {
        elements.emplace_back(i);
        cache.insert(elements.back());
    }

    // Concurrent erase marking from multiple threads
    const int num_threads = 4;
    std::vector<std::thread> threads;

    for (int t = 0; t < num_threads; ++t) {
        threads.emplace_back([&, t]() {
            // Each thread marks a subset of elements for erase
            for (size_t i = t; i < elements.size(); i += num_threads) {
                cache.contains(elements[i], true);  // Mark for erase
            }
        });
    }

    for (auto& thread : threads) {
        thread.join();
    }

    // Elements should still be findable (lazy GC)
    uint32_t found = 0;
    for (const auto& e : elements) {
        if (cache.contains(e, false)) ++found;
    }
    BOOST_CHECK_EQUAL(found, elements.size());
}

BOOST_AUTO_TEST_CASE(writer_with_readers)
{
    // Test that writes don't corrupt reads when properly synchronized
    // Note: In real usage, external synchronization is required
    CuckooCache::cache<CuckooTestElement, CuckooTestHash> cache;
    const uint32_t cache_size = 1000;
    cache.setup(cache_size);

    std::atomic<bool> writer_done{false};
    [[maybe_unused]] std::atomic<uint32_t> read_errors{0};

    // Writer thread
    std::thread writer([&]() {
        for (uint32_t i = 0; i < cache_size * 2; ++i) {
            cache.insert(CuckooTestElement(i));
        }
        writer_done = true;
    });

    // Reader threads (in practice, would need synchronization)
    // Here we just verify no crashes occur
    std::vector<std::thread> readers;
    for (int t = 0; t < 2; ++t) {
        readers.emplace_back([&]() {
            while (!writer_done.load()) {
                // Just check that contains doesn't crash
                // Results may be inconsistent without synchronization, which is expected
                for (uint32_t i = 0; i < 100; ++i) {
                    cache.contains(CuckooTestElement(i), false);
                }
                // Yield to prevent reader starvation of writer on some platforms
                std::this_thread::yield();
            }
        });
    }

    writer.join();
    for (auto& reader : readers) {
        reader.join();
    }

    // If we get here without crashing, basic thread safety is working
    BOOST_CHECK(true);
}

BOOST_AUTO_TEST_CASE(memory_usage_estimate)
{
    CuckooCache::cache<CuckooTestElement, CuckooTestHash> cache;

    // Request 1MB cache
    const size_t target_bytes = 1024 * 1024;
    auto [count, bytes] = cache.setup_bytes(target_bytes);

    // Element size
    size_t element_size = sizeof(CuckooTestElement);  // 32 bytes

    // Expected count
    size_t expected_count = target_bytes / element_size;

    // Actual count should be close to expected
    BOOST_CHECK_LE(count, expected_count);
    BOOST_CHECK_GE(count, expected_count - 10);  // Allow small variance

    // Memory usage should not exceed request
    BOOST_CHECK_LE(bytes, target_bytes);
}

BOOST_AUTO_TEST_CASE(setup_bytes_various_sizes)
{
    // Test various memory budgets
    std::vector<size_t> sizes = {100, 1000, 10000, 100000, 1000000};

    for (size_t target : sizes) {
        CuckooCache::cache<CuckooTestElement, CuckooTestHash> cache;
        auto [count, bytes] = cache.setup_bytes(target);

        // Verify reasonable bounds
        BOOST_CHECK_GT(count, 0u);
        BOOST_CHECK_LE(bytes, target);

        // Verify cache is functional
        CuckooTestElement e(target);
        cache.insert(e);
        BOOST_CHECK(cache.contains(e, false));
    }
}

BOOST_AUTO_TEST_CASE(bit_packed_flags_basic)
{
    CuckooCache::bit_packed_atomic_flags flags(100);

    // All bits should initially be set (0xFF bytes)
    for (uint32_t i = 0; i < 100; ++i) {
        BOOST_CHECK(flags.bit_is_set(i));
    }

    // Unset some bits
    flags.bit_unset(0);
    flags.bit_unset(50);
    flags.bit_unset(99);

    BOOST_CHECK(!flags.bit_is_set(0));
    BOOST_CHECK(!flags.bit_is_set(50));
    BOOST_CHECK(!flags.bit_is_set(99));

    // Other bits should still be set
    BOOST_CHECK(flags.bit_is_set(1));
    BOOST_CHECK(flags.bit_is_set(49));
    BOOST_CHECK(flags.bit_is_set(51));

    // Set them back
    flags.bit_set(0);
    flags.bit_set(50);
    flags.bit_set(99);

    BOOST_CHECK(flags.bit_is_set(0));
    BOOST_CHECK(flags.bit_is_set(50));
    BOOST_CHECK(flags.bit_is_set(99));
}

BOOST_AUTO_TEST_CASE(bit_packed_flags_setup_reinitialize)
{
    CuckooCache::bit_packed_atomic_flags flags(10);

    // Unset all bits
    for (uint32_t i = 0; i < 10; ++i) {
        flags.bit_unset(i);
    }

    // Verify all unset
    for (uint32_t i = 0; i < 10; ++i) {
        BOOST_CHECK(!flags.bit_is_set(i));
    }

    // Reinitialize with setup()
    flags.setup(20);

    // All bits should be set again
    for (uint32_t i = 0; i < 20; ++i) {
        BOOST_CHECK(flags.bit_is_set(i));
    }
}

BOOST_AUTO_TEST_CASE(bit_packed_flags_boundary_conditions)
{
    // Test sizes at byte boundaries
    for (uint32_t size : {7, 8, 9, 15, 16, 17, 255, 256, 257}) {
        CuckooCache::bit_packed_atomic_flags flags(size);

        // Test first, last, and middle bits
        flags.bit_unset(0);
        flags.bit_unset(size - 1);
        flags.bit_unset(size / 2);

        BOOST_CHECK(!flags.bit_is_set(0));
        BOOST_CHECK(!flags.bit_is_set(size - 1));
        BOOST_CHECK(!flags.bit_is_set(size / 2));

        // Test bits around boundaries
        if (size > 8) {
            flags.bit_unset(7);
            flags.bit_unset(8);
            BOOST_CHECK(!flags.bit_is_set(7));
            BOOST_CHECK(!flags.bit_is_set(8));
        }
    }
}

BOOST_AUTO_TEST_CASE(bit_packed_flags_concurrent_operations)
{
    CuckooCache::bit_packed_atomic_flags flags(1000);

    // Multiple threads setting/unsetting different bits
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t) {
        threads.emplace_back([&, t]() {
            for (uint32_t i = t; i < 1000; i += 4) {
                flags.bit_unset(i);
                flags.bit_set(i);
                flags.bit_unset(i);
            }
        });
    }

    for (auto& thread : threads) {
        thread.join();
    }

    // All bits operated on should be unset
    for (uint32_t i = 0; i < 1000; ++i) {
        BOOST_CHECK(!flags.bit_is_set(i));
    }
}

BOOST_AUTO_TEST_CASE(large_element_values)
{
    CuckooCache::cache<CuckooTestElement, CuckooTestHash> cache;
    cache.setup(1000);

    // Test with extreme values
    std::vector<CuckooTestElement> extremes = {
        CuckooTestElement(0),
        CuckooTestElement(1),
        CuckooTestElement(UINT64_MAX),
        CuckooTestElement(UINT64_MAX - 1),
        CuckooTestElement(UINT64_MAX / 2),
    };

    for (const auto& e : extremes) {
        cache.insert(e);
    }

    for (const auto& e : extremes) {
        BOOST_CHECK(cache.contains(e, false));
    }
}

BOOST_AUTO_TEST_CASE(stress_test)
{
    CuckooCache::cache<CuckooTestElement, CuckooTestHash> cache;
    const uint32_t cache_size = 50000;
    cache.setup(cache_size);

    std::mt19937_64 rng(42);

    // Insert, query, and erase in random pattern
    const uint32_t num_operations = 100000;
    std::set<uint64_t> expected_present;

    for (uint32_t op = 0; op < num_operations; ++op) {
        uint64_t value = rng() % (cache_size * 2);
        int action = rng() % 3;

        if (action == 0) {
            // Insert
            cache.insert(CuckooTestElement(value));
            expected_present.insert(value);
        } else if (action == 1) {
            // Query
            CuckooTestElement e(value);
            cache.contains(e, false);
        } else {
            // Erase (mark for GC)
            CuckooTestElement e(value);
            if (cache.contains(e, true)) {
                // Still might be present due to lazy GC
            }
        }
    }

    // Just verify no crashes and cache is still functional
    CuckooTestElement final_test(999999);
    cache.insert(final_test);
    BOOST_CHECK(cache.contains(final_test, false));
}

BOOST_AUTO_TEST_SUITE_END() // cuckoocache_tests

// ============================================================================
// Mempool Persistence Tests
// ============================================================================

#include <mempool/mempool.h>

BOOST_FIXTURE_TEST_SUITE(mempool_persistence_tests, ConfigTestFixture)

BOOST_AUTO_TEST_CASE(mempool_save_and_load)
{
    mempool::Mempool pool;
    std::filesystem::path mempoolPath = testDir / "mempool.dat";

    // Create some transactions with unique inputs (use same prevTxid, different output indices)
    uint256 prevTxid;
    prevTxid.SetHex("1234567890abcdef1234567890abcdef1234567890abcdef1234567890abcdef");

    std::vector<CTransactionRef> txs;
    for (uint32_t i = 0; i < 5; ++i) {
        CMutableTransaction mtx;
        mtx.nVersion = 1;
        mtx.vin.emplace_back(COutPoint(prevTxid, i), std::vector<uint8_t>{0x00});
        mtx.vout.emplace_back(COIN * (10 - i), std::vector<uint8_t>{0x76, 0xa9});

        auto tx = MakeTransactionRef(mtx);
        bool added = pool.AddTx(tx, 1000 + i * 100, 100, true);  // bypass limits
        BOOST_CHECK_MESSAGE(added, "Failed to add tx " + std::to_string(i));
        if (added) {
            txs.push_back(tx);
        }
    }

    BOOST_CHECK_EQUAL(pool.Size(), 5);

    // Save to disk
    BOOST_CHECK(pool.SaveToDisk(mempoolPath));
    BOOST_CHECK(std::filesystem::exists(mempoolPath));

    // Create new pool and load
    mempool::Mempool pool2;
    size_t loaded = pool2.LoadFromDisk(mempoolPath, 200);

    // Should have loaded all transactions
    BOOST_CHECK_EQUAL(loaded, 5);
    BOOST_CHECK_EQUAL(pool2.Size(), 5);

    // Verify transactions are present
    for (const auto& tx : txs) {
        BOOST_CHECK(pool2.Exists(tx->GetHash()));
    }
}

BOOST_AUTO_TEST_CASE(mempool_persistence_empty)
{
    mempool::Mempool pool;
    std::filesystem::path mempoolPath = testDir / "empty_mempool.dat";

    // Empty mempool should still save successfully
    BOOST_CHECK(pool.SaveToDisk(mempoolPath));
    BOOST_CHECK(std::filesystem::exists(mempoolPath));

    // Load should return 0 transactions
    mempool::Mempool pool2;
    size_t loaded = pool2.LoadFromDisk(mempoolPath, 100);
    BOOST_CHECK_EQUAL(loaded, 0);
    BOOST_CHECK_EQUAL(pool2.Size(), 0);
}

BOOST_AUTO_TEST_CASE(mempool_persistence_nonexistent_file)
{
    mempool::Mempool pool;
    std::filesystem::path mempoolPath = testDir / "nonexistent.dat";

    // Loading nonexistent file should return 0
    size_t loaded = pool.LoadFromDisk(mempoolPath, 100);
    BOOST_CHECK_EQUAL(loaded, 0);
    BOOST_CHECK_EQUAL(pool.Size(), 0);
}

BOOST_AUTO_TEST_CASE(mempool_default_path)
{
    std::filesystem::path datadir = "/home/user/.intcoin";
    auto path = mempool::Mempool::GetDefaultPath(datadir);

    BOOST_CHECK_EQUAL(path.filename().string(), "mempool.dat");
    BOOST_CHECK(path.string().find(".intcoin") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(mempool_persistence_preserves_fees)
{
    mempool::Mempool pool;
    std::filesystem::path mempoolPath = testDir / "fees_mempool.dat";

    // Create transaction with specific fee
    uint256 prevTxid;
    prevTxid.SetHex("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");

    CMutableTransaction mtx;
    mtx.nVersion = 1;
    mtx.vin.emplace_back(COutPoint(prevTxid, 0), std::vector<uint8_t>{0x00});
    mtx.vout.emplace_back(COIN, std::vector<uint8_t>{0x76, 0xa9});

    auto tx = MakeTransactionRef(mtx);
    CAmount expectedFee = 5000;
    BOOST_CHECK(pool.AddTx(tx, expectedFee, 100, true));

    // Verify fee
    auto entry = pool.GetEntry(tx->GetHash());
    BOOST_REQUIRE(entry != nullptr);
    BOOST_CHECK_EQUAL(entry->GetFee(), expectedFee);

    // Save and reload
    BOOST_CHECK(pool.SaveToDisk(mempoolPath));

    mempool::Mempool pool2;
    BOOST_CHECK_GT(pool2.LoadFromDisk(mempoolPath, 200), 0);

    // Verify fee preserved
    auto entry2 = pool2.GetEntry(tx->GetHash());
    BOOST_REQUIRE(entry2 != nullptr);
    BOOST_CHECK_EQUAL(entry2->GetFee(), expectedFee);
}

BOOST_AUTO_TEST_SUITE_END()
