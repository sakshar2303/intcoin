// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <boost/test/unit_test.hpp>

#include <consensus/amount.h>
#include <script/script.h>
#include <util/config.h>

#include <filesystem>
#include <fstream>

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

BOOST_AUTO_TEST_SUITE_END()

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
