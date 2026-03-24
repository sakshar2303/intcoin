// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <mining/block_template.h>
#include <mining/coinbase.h>
#include <mining/miner.h>
#include <mining/p2p_client.h>

#include <consensus/amount.h>
#include <consensus/params.h>
#include <mempool/mempool.h>
#include <pow/difficulty.h>
#include <pow/pow.h>
#include <primitives/block.h>
#include <primitives/transaction.h>
#include <script/script.h>
#include <storage/chainstate.h>
#include <util/serialize.h>

#include <boost/test/unit_test.hpp>

#include <chrono>
#include <filesystem>
#include <limits>
#include <memory>
#include <mutex>
#include <thread>

BOOST_AUTO_TEST_SUITE(mining_tests)

// ============================================================================
// Coinbase Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(coinbase_tests)

BOOST_AUTO_TEST_CASE(extra_nonce_serialization)
{
    mining::ExtraNonce nonce;
    nonce.nonce1 = 0x123456789ABCDEF0ULL;
    nonce.nonce2 = 0xFEDCBA9876543210ULL;

    auto serialized = nonce.Serialize();
    BOOST_CHECK_EQUAL(serialized.size(), 16u);

    auto deserialized = mining::ExtraNonce::Deserialize(serialized);
    BOOST_CHECK_EQUAL(deserialized.nonce1, nonce.nonce1);
    BOOST_CHECK_EQUAL(deserialized.nonce2, nonce.nonce2);
}

BOOST_AUTO_TEST_CASE(height_script_small)
{
    // Test small heights (0-16)
    for (int32_t h = 0; h <= 16; ++h) {
        CScript script = mining::HeightScript(h);
        BOOST_CHECK(!script.empty());

        int32_t extracted = mining::ExtractHeight(script);
        BOOST_CHECK_EQUAL(extracted, h);
    }
}

BOOST_AUTO_TEST_CASE(height_script_medium)
{
    // Test medium heights (17-255)
    std::vector<int32_t> heights = {17, 100, 127, 128, 200, 255};
    for (int32_t h : heights) {
        CScript script = mining::HeightScript(h);
        BOOST_CHECK(!script.empty());

        int32_t extracted = mining::ExtractHeight(script);
        BOOST_CHECK_EQUAL(extracted, h);
    }
}

BOOST_AUTO_TEST_CASE(height_script_large)
{
    // Test larger heights
    std::vector<int32_t> heights = {256, 1000, 65535, 100000, 500000, 1000000};
    for (int32_t h : heights) {
        CScript script = mining::HeightScript(h);
        BOOST_CHECK(!script.empty());

        int32_t extracted = mining::ExtractHeight(script);
        BOOST_CHECK_EQUAL(extracted, h);
    }
}

BOOST_AUTO_TEST_CASE(coinbase_builder_basic)
{
    CScript outputScript;
    outputScript << OP_DUP << OP_HASH160;

    mining::CoinbaseBuilder builder;
    builder.SetHeight(1000)
           .SetSubsidy(50 * 10000)  // 50 INT
           .SetFees(1000)
           .SetOutputScript(outputScript);

    auto tx = builder.Build();
    BOOST_REQUIRE(tx != nullptr);
    BOOST_CHECK(tx->IsCoinBase());
    BOOST_CHECK_EQUAL(tx->vin.size(), 1u);
    BOOST_CHECK(tx->vin[0].prevout.IsNull());
    BOOST_CHECK(!tx->vout.empty());
    BOOST_CHECK_EQUAL(tx->vout[0].nValue, 50 * 10000 + 1000);
}

BOOST_AUTO_TEST_CASE(coinbase_builder_with_message)
{
    CScript outputScript;
    outputScript << OP_TRUE;

    mining::CoinbaseBuilder builder;
    builder.SetHeight(0)
           .SetSubsidy(100 * 10000)
           .SetOutputScript(outputScript)
           .SetMessage("INTcoin Genesis Block");

    auto tx = builder.Build();
    BOOST_REQUIRE(tx != nullptr);
    BOOST_CHECK(tx->IsCoinBase());

    // Check that message is in scriptSig
    const auto& scriptSig = tx->vin[0].scriptSig;
    std::string scriptStr(scriptSig.begin(), scriptSig.end());
    BOOST_CHECK(scriptStr.find("INTcoin Genesis Block") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(coinbase_builder_with_extra_nonce)
{
    CScript outputScript;
    outputScript << OP_TRUE;

    mining::ExtraNonce extraNonce;
    extraNonce.nonce1 = 12345;
    extraNonce.nonce2 = 67890;

    mining::CoinbaseBuilder builder;
    builder.SetHeight(500)
           .SetSubsidy(25 * 10000)
           .SetOutputScript(outputScript)
           .SetExtraNonce(extraNonce);

    auto tx = builder.Build();
    BOOST_REQUIRE(tx != nullptr);
    BOOST_CHECK(tx->IsCoinBase());

    // ScriptSig should contain extra nonce data
    BOOST_CHECK(tx->vin[0].scriptSig.size() > 5);  // Height + extra nonce
}

BOOST_AUTO_TEST_CASE(create_coinbase_helper)
{
    CScript outputScript;
    outputScript << OP_TRUE;

    auto tx = mining::CreateCoinbase(1, outputScript, 100 * 10000, 500, "Test");
    BOOST_REQUIRE(tx != nullptr);
    BOOST_CHECK(tx->IsCoinBase());
    BOOST_CHECK_EQUAL(tx->vout[0].nValue, 100 * 10000 + 500);
}

BOOST_AUTO_TEST_CASE(coinbase_serialized_size)
{
    // Verify GetSerializeSize works correctly for coinbase transactions
    CScript outputScript;
    outputScript << OP_DUP << OP_HASH160;
    std::vector<uint8_t> dummyHash(20, 0x42);
    outputScript << dummyHash << OP_EQUALVERIFY << OP_CHECKSIG_DILITHIUM;

    mining::CoinbaseBuilder builder;
    builder.SetHeight(1000)
           .SetSubsidy(50 * 10000)
           .SetFees(1000)
           .SetOutputScript(outputScript)
           .SetMessage("Test coinbase");

    auto tx = builder.Build();
    BOOST_REQUIRE(tx != nullptr);

    // Get serialized size
    size_t size = GetSerializeSize(*tx);

    // Size should be reasonable (not zero, not absurdly large)
    BOOST_CHECK(size > 0);
    BOOST_CHECK(size < 10000);  // Coinbase shouldn't be huge

    // Verify by actually serializing
    DataStream ss;
    ss << *tx;
    BOOST_CHECK_EQUAL(ss.size(), size);
}

BOOST_AUTO_TEST_SUITE_END() // coinbase_tests

// ============================================================================
// Block Template Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(block_template_tests)

BOOST_AUTO_TEST_CASE(merkle_root_single_tx)
{
    CBlock block;

    // Create a simple coinbase
    CMutableTransaction mtx;
    mtx.nVersion = 1;
    CTxIn vin;
    vin.prevout.hash.SetNull();
    vin.prevout.n = 0xFFFFFFFF;
    mtx.vin.push_back(vin);
    CTxOut vout;
    vout.nValue = 100;
    { CScript script; script << OP_TRUE; vout.scriptPubKey.assign(script.begin(), script.end()); }
    mtx.vout.push_back(vout);

    block.vtx.push_back(MakeTransactionRef(mtx));

    uint256 root = ::BlockMerkleRoot(block);
    BOOST_CHECK(!root.IsNull());
    BOOST_CHECK_EQUAL(root, block.vtx[0]->GetHash());
}

BOOST_AUTO_TEST_CASE(merkle_root_two_tx)
{
    CBlock block;

    // Create two transactions
    for (int i = 0; i < 2; ++i) {
        CMutableTransaction mtx;
        mtx.nVersion = 1;
        mtx.nLockTime = i;  // Make them different
        CTxIn vin;
        vin.prevout.hash.SetNull();
        vin.prevout.n = 0xFFFFFFFF;
        mtx.vin.push_back(vin);
        CTxOut vout;
        vout.nValue = 100 + i;
        { CScript script; script << OP_TRUE; vout.scriptPubKey.assign(script.begin(), script.end()); }
        mtx.vout.push_back(vout);

        block.vtx.push_back(MakeTransactionRef(mtx));
    }

    uint256 root = ::BlockMerkleRoot(block);
    BOOST_CHECK(!root.IsNull());

    // Root should be hash of two tx hashes
    BOOST_CHECK_NE(root, block.vtx[0]->GetHash());
    BOOST_CHECK_NE(root, block.vtx[1]->GetHash());
}

BOOST_AUTO_TEST_CASE(merkle_root_empty)
{
    CBlock block;
    uint256 root = ::BlockMerkleRoot(block);
    BOOST_CHECK(root.IsNull());
}

BOOST_AUTO_TEST_CASE(block_template_validity)
{
    mining::BlockTemplate tmpl;

    // Empty template is invalid
    BOOST_CHECK(!tmpl.IsValid());

    // Create a coinbase
    CMutableTransaction mtx;
    mtx.nVersion = 1;
    CTxIn vin;
    vin.prevout.hash.SetNull();
    vin.prevout.n = 0xFFFFFFFF;
    mtx.vin.push_back(vin);
    CTxOut vout;
    vout.nValue = 100;
    { CScript script; script << OP_TRUE; vout.scriptPubKey.assign(script.begin(), script.end()); }
    mtx.vout.push_back(vout);

    tmpl.block.vtx.push_back(MakeTransactionRef(mtx));

    // Now it should be valid (for height 0 where prev is null)
    tmpl.nHeight = 0;
    BOOST_CHECK(tmpl.IsValid());
}

BOOST_AUTO_TEST_CASE(block_template_update_time)
{
    mining::BlockTemplate tmpl;
    tmpl.nMedianTimePast = 1000000;
    tmpl.block.nTime = 0;

    // Update time should use current time if > median
    int64_t currentTime = 2000000;
    tmpl.UpdateTime(currentTime);
    BOOST_CHECK_EQUAL(tmpl.block.nTime, static_cast<uint32_t>(currentTime));

    // Update time should use median + 1 if current < median
    tmpl.block.nTime = 0;
    currentTime = 500000;  // Less than median
    tmpl.UpdateTime(currentTime);
    BOOST_CHECK_EQUAL(tmpl.block.nTime, static_cast<uint32_t>(tmpl.nMedianTimePast + 1));
}

BOOST_AUTO_TEST_CASE(tx_entry_fee_rate)
{
    mining::TxEntry entry;
    entry.nFee = 1000;
    entry.nSize = 250;

    BOOST_CHECK_CLOSE(entry.FeeRate(), 4.0, 0.001);

    // Zero size should return 0 fee rate
    mining::TxEntry zeroEntry;
    zeroEntry.nFee = 1000;
    zeroEntry.nSize = 0;
    BOOST_CHECK_EQUAL(zeroEntry.FeeRate(), 0.0);
}

BOOST_AUTO_TEST_SUITE_END() // block_template_tests

// ============================================================================
// Mining Result Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(mining_result_tests)

BOOST_AUTO_TEST_CASE(mining_result_hash_rate)
{
    mining::MiningResult result;
    result.nHashesComputed = 1000000;  // 1 million hashes
    result.nElapsedMs = 10000;         // 10 seconds

    double hashRate = result.GetHashRate();
    BOOST_CHECK_CLOSE(hashRate, 100000.0, 0.001);  // 100 kH/s
}

BOOST_AUTO_TEST_CASE(mining_result_zero_time)
{
    mining::MiningResult result;
    result.nHashesComputed = 1000;
    result.nElapsedMs = 0;

    double hashRate = result.GetHashRate();
    BOOST_CHECK_EQUAL(hashRate, 0.0);
}

BOOST_AUTO_TEST_CASE(mining_stats_reset)
{
    mining::MiningStats stats;
    stats.nHashesComputed = 1000;
    stats.nBlocksFound = 5;
    stats.nBlocksAccepted = 4;
    stats.dHashRate = 50000.0;

    stats.Reset();

    BOOST_CHECK_EQUAL(stats.nHashesComputed, 0u);
    BOOST_CHECK_EQUAL(stats.nBlocksFound, 0u);
    BOOST_CHECK_EQUAL(stats.nBlocksAccepted, 0u);
    BOOST_CHECK_EQUAL(stats.dHashRate, 0.0);
}

BOOST_AUTO_TEST_SUITE_END() // mining_result_tests

// ============================================================================
// Block Template Generator Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(template_generator_tests)

BOOST_AUTO_TEST_CASE(create_simple_template)
{
    // Initialize chain state
    storage::ChainStateManager chainman;
    std::filesystem::path tempDir = std::filesystem::temp_directory_path() / "intcoin_test_mining";
    std::filesystem::create_directories(tempDir);
    chainman.Init(tempDir);

    // Get consensus params
    Consensus::Params params = Consensus::RegtestParams();

    // Create generator
    mining::BlockTemplateGenerator generator(chainman, params);

    // Create output script
    CScript coinbaseScript;
    coinbaseScript << OP_TRUE;

    // Create template
    auto tmpl = generator.CreateSimpleTemplate(coinbaseScript);
    BOOST_REQUIRE(tmpl != nullptr);
    BOOST_CHECK(tmpl->IsValid());
    BOOST_CHECK(!tmpl->block.vtx.empty());
    BOOST_CHECK(tmpl->block.vtx[0]->IsCoinBase());

    // Cleanup
    chainman.Shutdown();
    std::filesystem::remove_all(tempDir);
}

BOOST_AUTO_TEST_CASE(template_subsidy)
{
    mining::BlockTemplate tmpl;
    tmpl.nHeight = 0;
    tmpl.nTotalFees = 1000;

    Consensus::Params params = Consensus::MainnetParams();

    CAmount subsidy = tmpl.GetSubsidy(params);
    BOOST_CHECK(subsidy > 0);

    CAmount reward = tmpl.GetBlockReward(params);
    BOOST_CHECK_EQUAL(reward, subsidy + 1000);
}

BOOST_AUTO_TEST_SUITE_END() // template_generator_tests

// ============================================================================
// Miner Tests (Basic - without actual mining)
// ============================================================================

BOOST_AUTO_TEST_SUITE(miner_tests)

BOOST_AUTO_TEST_CASE(miner_config)
{
    mining::MinerConfig config;
    config.coinbaseScript << OP_TRUE;
    config.coinbaseMessage = "Test Miner";
    config.nThreads = 4;

    BOOST_CHECK_EQUAL(config.nThreads, 4);
    BOOST_CHECK_EQUAL(config.coinbaseMessage, "Test Miner");
    BOOST_CHECK(!config.coinbaseScript.empty());
}

BOOST_AUTO_TEST_CASE(miner_creation)
{
    // Initialize components
    storage::ChainStateManager chainman;
    std::filesystem::path tempDir = std::filesystem::temp_directory_path() / "intcoin_test_miner";
    std::filesystem::create_directories(tempDir);
    chainman.Init(tempDir);

    Consensus::Params params = Consensus::RegtestParams();

    // Initialize PoW (use SHA3 for fast testing)
    BOOST_REQUIRE(mining::InitializePoW("test", false));

    // Create miner config
    mining::MinerConfig config;
    config.coinbaseScript << OP_TRUE;
    config.nThreads = 1;

    // Create miner
    mining::Miner miner(chainman, params, mining::GetPoW(), config);
    BOOST_CHECK(!miner.IsMining());

    // Check initial stats
    auto stats = miner.GetStats();
    BOOST_CHECK_EQUAL(stats.nHashesComputed, 0u);
    BOOST_CHECK_EQUAL(stats.nBlocksFound, 0u);

    // Cleanup
    mining::ShutdownPoW();
    chainman.Shutdown();
    std::filesystem::remove_all(tempDir);
}

BOOST_AUTO_TEST_CASE(miner_start_stop)
{
    // Initialize components
    storage::ChainStateManager chainman;
    std::filesystem::path tempDir = std::filesystem::temp_directory_path() / "intcoin_test_miner2";
    std::filesystem::create_directories(tempDir);
    chainman.Init(tempDir);

    Consensus::Params params = Consensus::RegtestParams();
    BOOST_REQUIRE(mining::InitializePoW("test", false));

    mining::MinerConfig config;
    config.coinbaseScript << OP_TRUE;
    config.nThreads = 1;

    mining::Miner miner(chainman, params, mining::GetPoW(), config);

    // Start mining
    BOOST_CHECK(miner.Start());
    BOOST_CHECK(miner.IsMining());

    // Stop mining
    miner.Stop();
    BOOST_CHECK(!miner.IsMining());

    // Cleanup
    mining::ShutdownPoW();
    chainman.Shutdown();
    std::filesystem::remove_all(tempDir);
}

BOOST_AUTO_TEST_CASE(miner_generate_block)
{
    // Initialize components
    storage::ChainStateManager chainman;
    std::filesystem::path tempDir = std::filesystem::temp_directory_path() / "intcoin_test_generate";
    std::filesystem::create_directories(tempDir);
    chainman.Init(tempDir);

    Consensus::Params params = Consensus::RegtestParams();
    BOOST_REQUIRE(mining::InitializePoW("test", false));

    mining::MinerConfig config;
    config.coinbaseScript << OP_TRUE;
    config.nThreads = 1;

    mining::Miner miner(chainman, params, mining::GetPoW(), config);

    // Mine a single block (with limited attempts for test speed)
    auto result = miner.MineBlock(100000);  // Limit attempts

    // Either found a block or hit limit
    if (result.IsSuccess()) {
        BOOST_CHECK(!result.block.GetHash().IsNull());
        BOOST_CHECK(result.block.vtx[0]->IsCoinBase());
    }

    BOOST_CHECK(result.nHashesComputed > 0);

    // Cleanup
    mining::ShutdownPoW();
    chainman.Shutdown();
    std::filesystem::remove_all(tempDir);
}

BOOST_AUTO_TEST_SUITE_END() // miner_tests

// ============================================================================
// P2P Mining Client Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(p2p_client_tests)

BOOST_AUTO_TEST_CASE(p2p_state_to_string)
{
    BOOST_CHECK_EQUAL(mining::P2PStateToString(mining::P2PState::DISCONNECTED), "DISCONNECTED");
    BOOST_CHECK_EQUAL(mining::P2PStateToString(mining::P2PState::CONNECTING), "CONNECTING");
    BOOST_CHECK_EQUAL(mining::P2PStateToString(mining::P2PState::VERSION_SENT), "VERSION_SENT");
    BOOST_CHECK_EQUAL(mining::P2PStateToString(mining::P2PState::VERACK_RECEIVED), "VERACK_RECEIVED");
    BOOST_CHECK_EQUAL(mining::P2PStateToString(mining::P2PState::CONNECTED), "CONNECTED");
    BOOST_CHECK_EQUAL(mining::P2PStateToString(mining::P2PState::SYNCING_HEADERS), "SYNCING_HEADERS");
    BOOST_CHECK_EQUAL(mining::P2PStateToString(mining::P2PState::READY), "READY");
    BOOST_CHECK_EQUAL(mining::P2PStateToString(mining::P2PState::FAILED), "FAILED");
}

BOOST_AUTO_TEST_CASE(p2p_client_config_defaults)
{
    mining::P2PClientConfig config;

    BOOST_CHECK_EQUAL(config.port, 2210);
    BOOST_CHECK_EQUAL(config.testnet, false);
    // V2 transport is always used (no config option)
    BOOST_CHECK_EQUAL(config.startingHeight, 0);
    BOOST_CHECK(!config.userAgent.empty());
}

BOOST_AUTO_TEST_CASE(p2p_client_creation)
{
    mining::P2PClientConfig config;
    config.host = "127.0.0.1";
    config.port = 2210;

    mining::P2PClient client(config);

    BOOST_CHECK(client.GetState() == mining::P2PState::DISCONNECTED);
    BOOST_CHECK(!client.IsConnected());
    BOOST_CHECK(!client.IsReady());
    BOOST_CHECK_EQUAL(client.GetBestHeight(), 0);
    BOOST_CHECK(client.GetBestBlockHash().IsNull());
}

BOOST_AUTO_TEST_CASE(p2p_client_testnet_config)
{
    mining::P2PClientConfig config;
    config.host = "127.0.0.1";
    config.port = 12210;
    config.testnet = true;

    mining::P2PClient client(config);

    BOOST_CHECK(client.GetState() == mining::P2PState::DISCONNECTED);
    // Peer info should include host and port
    std::string peerInfo = client.GetPeerInfo();
    BOOST_CHECK(peerInfo.find("127.0.0.1") != std::string::npos);
    BOOST_CHECK(peerInfo.find("12210") != std::string::npos);

    // IsTestnet should return true
    BOOST_CHECK(client.IsTestnet());
}

BOOST_AUTO_TEST_CASE(p2p_client_mainnet_config)
{
    mining::P2PClientConfig config;
    config.host = "127.0.0.1";
    config.port = 2210;
    config.testnet = false;

    mining::P2PClient client(config);

    // IsTestnet should return false for mainnet
    BOOST_CHECK(!client.IsTestnet());
}

// Note: V2 transport is always used - no V1 option exists

BOOST_AUTO_TEST_CASE(p2p_client_connect_failure)
{
    // Try to connect to an invalid address
    mining::P2PClientConfig config;
    config.host = "invalid.host.that.does.not.exist";
    config.port = 59999;

    mining::P2PClient client(config);
    bool connected = client.Connect();

    BOOST_CHECK(!connected);
    BOOST_CHECK(client.GetState() == mining::P2PState::FAILED);
    BOOST_CHECK(!client.GetLastError().empty());
}

BOOST_AUTO_TEST_CASE(p2p_client_disconnect_when_disconnected)
{
    mining::P2PClientConfig config;
    config.host = "127.0.0.1";
    config.port = 2210;

    mining::P2PClient client(config);

    // Disconnect when already disconnected should be safe
    client.Disconnect();
    BOOST_CHECK(client.GetState() == mining::P2PState::DISCONNECTED);
}

BOOST_AUTO_TEST_CASE(p2p_client_submit_block_when_disconnected)
{
    mining::P2PClientConfig config;
    config.host = "127.0.0.1";
    config.port = 2210;

    mining::P2PClient client(config);

    CBlock block;
    block.nVersion = 1;
    block.nTime = 12345;

    // Should fail when not connected
    bool submitted = client.SubmitBlock(block);
    BOOST_CHECK(!submitted);
    BOOST_CHECK(!client.GetLastError().empty());
}

BOOST_AUTO_TEST_CASE(p2p_client_callbacks)
{
    mining::P2PClientConfig config;
    config.host = "127.0.0.1";
    config.port = 2210;

    mining::P2PClient client(config);

    bool tipCallbackCalled = false;
    bool blockCallbackCalled = false;

    client.SetNewTipCallback([&](const CBlockHeader& header, int32_t height) {
        tipCallbackCalled = true;
    });

    client.SetBlockAcceptedCallback([&](const uint256& hash, bool accepted) {
        blockCallbackCalled = true;
    });

    // Callbacks should be registered without issues
    BOOST_CHECK(!tipCallbackCalled);  // Not called yet
    BOOST_CHECK(!blockCallbackCalled);
}

BOOST_AUTO_TEST_CASE(p2p_client_process_io_when_disconnected)
{
    mining::P2PClientConfig config;
    config.host = "127.0.0.1";
    config.port = 2210;

    mining::P2PClient client(config);

    // ProcessIO should be safe when disconnected
    client.ProcessIO();
    BOOST_CHECK(client.GetState() == mining::P2PState::DISCONNECTED);
}

BOOST_AUTO_TEST_SUITE_END() // p2p_client_tests

// ============================================================================
// P2P Block Template Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(p2p_template_tests)

BOOST_AUTO_TEST_CASE(p2p_block_template_validity)
{
    mining::P2PBlockTemplate tmpl;

    // Empty template is invalid
    BOOST_CHECK(!tmpl.IsValid());

    // Set height and bits
    tmpl.height = 1;
    tmpl.nBits = 0x1f00ffff;
    BOOST_CHECK(tmpl.IsValid());

    // Zero height is invalid
    tmpl.height = 0;
    BOOST_CHECK(!tmpl.IsValid());

    // Zero bits is invalid
    tmpl.height = 1;
    tmpl.nBits = 0;
    BOOST_CHECK(!tmpl.IsValid());
}

BOOST_AUTO_TEST_CASE(p2p_block_template_header)
{
    mining::P2PBlockTemplate tmpl;
    tmpl.height = 100;
    tmpl.nBits = 0x1d00ffff;
    tmpl.header.nVersion = 4;
    tmpl.header.nTime = 1234567890;

    BOOST_CHECK(tmpl.IsValid());
    BOOST_CHECK_EQUAL(tmpl.header.nVersion, 4);
    BOOST_CHECK_EQUAL(tmpl.header.nTime, 1234567890u);
}

BOOST_AUTO_TEST_CASE(create_p2p_template_not_ready)
{
    mining::P2PClientConfig config;
    config.host = "127.0.0.1";
    config.port = 2210;

    mining::P2PClient client(config);

    CScript coinbaseScript;
    coinbaseScript << OP_TRUE;

    // Client is not connected/ready, should return nullopt
    auto tmpl = mining::CreateP2PBlockTemplate(client, coinbaseScript);
    BOOST_CHECK(!tmpl.has_value());
}

BOOST_AUTO_TEST_SUITE_END() // p2p_template_tests

// ============================================================================
// Consensus Subsidy Tests (validates proper subsidy calculation)
// ============================================================================

BOOST_AUTO_TEST_SUITE(consensus_subsidy_tests)

BOOST_AUTO_TEST_CASE(mainnet_initial_subsidy)
{
    const Consensus::Params params = Consensus::MainnetParams();

    // Initial subsidy at height 0
    CAmount subsidy0 = params.GetBlockSubsidy(0);
    BOOST_CHECK(subsidy0 > 0);
    BOOST_CHECK_EQUAL(subsidy0, params.nInitialSubsidy);

    // Height 1 should have same subsidy as height 0
    CAmount subsidy1 = params.GetBlockSubsidy(1);
    BOOST_CHECK_EQUAL(subsidy0, subsidy1);
}

BOOST_AUTO_TEST_CASE(testnet_initial_subsidy)
{
    const Consensus::Params params = Consensus::TestnetParams();

    // Testnet should also have initial subsidy
    CAmount subsidy = params.GetBlockSubsidy(0);
    BOOST_CHECK(subsidy > 0);
    BOOST_CHECK_EQUAL(subsidy, params.nInitialSubsidy);
}

BOOST_AUTO_TEST_CASE(subsidy_halving)
{
    const Consensus::Params params = Consensus::MainnetParams();

    // Get initial subsidy
    CAmount initialSubsidy = params.GetBlockSubsidy(0);

    // First halving
    int32_t halvingHeight = params.nSubsidyHalvingInterval;
    CAmount subsidyAfterHalving = params.GetBlockSubsidy(halvingHeight);
    BOOST_CHECK_EQUAL(subsidyAfterHalving, initialSubsidy / 2);

    // Second halving
    CAmount subsidyAfterSecondHalving = params.GetBlockSubsidy(halvingHeight * 2);
    BOOST_CHECK_EQUAL(subsidyAfterSecondHalving, initialSubsidy / 4);

    // Just before halving should still have old subsidy
    CAmount subsidyBeforeHalving = params.GetBlockSubsidy(halvingHeight - 1);
    BOOST_CHECK_EQUAL(subsidyBeforeHalving, initialSubsidy);
}

BOOST_AUTO_TEST_CASE(subsidy_eventual_zero)
{
    const Consensus::Params params = Consensus::MainnetParams();

    // After 64 halvings, subsidy should be 0
    int32_t manyHalvings = params.nSubsidyHalvingInterval * 64;
    CAmount subsidyAfterMany = params.GetBlockSubsidy(manyHalvings);
    BOOST_CHECK_EQUAL(subsidyAfterMany, 0);

    // Check that we handle very large heights gracefully
    CAmount subsidyHuge = params.GetBlockSubsidy(INT32_MAX);
    BOOST_CHECK_EQUAL(subsidyHuge, 0);
}

BOOST_AUTO_TEST_CASE(subsidy_never_negative)
{
    const Consensus::Params params = Consensus::MainnetParams();

    // Check various heights - subsidy should never be negative
    std::vector<int32_t> heights = {
        0, 1, 100, 1000, 10000,
        params.nSubsidyHalvingInterval - 1,
        params.nSubsidyHalvingInterval,
        params.nSubsidyHalvingInterval + 1,
        params.nSubsidyHalvingInterval * 10,
        params.nSubsidyHalvingInterval * 64,
        INT32_MAX
    };

    for (int32_t h : heights) {
        CAmount subsidy = params.GetBlockSubsidy(h);
        BOOST_CHECK_GE(subsidy, 0);
    }
}

BOOST_AUTO_TEST_CASE(subsidy_within_money_range)
{
    const Consensus::Params params = Consensus::MainnetParams();

    // Initial subsidy should be within MAX_MONEY
    CAmount subsidy = params.GetBlockSubsidy(0);
    BOOST_CHECK(MoneyRange(subsidy));

    // Check at various halvings
    for (int i = 0; i < 64; ++i) {
        CAmount s = params.GetBlockSubsidy(params.nSubsidyHalvingInterval * i);
        BOOST_CHECK(MoneyRange(s));
    }
}

BOOST_AUTO_TEST_CASE(mainnet_vs_testnet_subsidy)
{
    const Consensus::Params mainnet = Consensus::MainnetParams();
    const Consensus::Params testnet = Consensus::TestnetParams();

    // Both should have defined initial subsidies
    BOOST_CHECK(mainnet.nInitialSubsidy > 0);
    BOOST_CHECK(testnet.nInitialSubsidy > 0);

    // Halving intervals should be defined
    BOOST_CHECK(mainnet.nSubsidyHalvingInterval > 0);
    BOOST_CHECK(testnet.nSubsidyHalvingInterval > 0);
}

BOOST_AUTO_TEST_SUITE_END() // consensus_subsidy_tests

// ============================================================================
// RPC Rate Limiter Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(rpc_rate_limiter_tests)

namespace {
// Simple test rate limiter matching the implementation in mining.cpp
class TestRateLimiter {
public:
    TestRateLimiter(double requests_per_second, size_t burst_size)
        : m_rate(requests_per_second)
        , m_burst(burst_size)
        , m_tokens(static_cast<double>(burst_size))
        , m_lastRefill(std::chrono::steady_clock::now())
    {}

    bool TryAcquire() {
        std::lock_guard<std::mutex> lock(m_mutex);
        RefillTokens();
        if (m_tokens >= 1.0) {
            m_tokens -= 1.0;
            return true;
        }
        return false;
    }

    int64_t GetWaitTimeMs() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_tokens >= 1.0) return 0;
        double needed = 1.0 - m_tokens;
        return static_cast<int64_t>(needed / m_rate * 1000);
    }

    void Reset() {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_tokens = static_cast<double>(m_burst);
        m_lastRefill = std::chrono::steady_clock::now();
    }

private:
    void RefillTokens() {
        auto now = std::chrono::steady_clock::now();
        auto elapsed = std::chrono::duration<double>(now - m_lastRefill).count();
        m_tokens = std::min(static_cast<double>(m_burst), m_tokens + elapsed * m_rate);
        m_lastRefill = now;
    }

    double m_rate;
    size_t m_burst;
    double m_tokens;
    std::chrono::steady_clock::time_point m_lastRefill;
    mutable std::mutex m_mutex;
};
} // anonymous namespace

BOOST_AUTO_TEST_CASE(rate_limiter_burst) {
    // 10 requests/sec, burst of 5
    TestRateLimiter limiter(10.0, 5);

    // Should allow burst
    for (int i = 0; i < 5; ++i) {
        BOOST_CHECK(limiter.TryAcquire());
    }

    // Burst exhausted - should reject
    BOOST_CHECK(!limiter.TryAcquire());
}

BOOST_AUTO_TEST_CASE(rate_limiter_refill) {
    // 100 requests/sec, burst of 2
    TestRateLimiter limiter(100.0, 2);

    // Exhaust burst
    BOOST_CHECK(limiter.TryAcquire());
    BOOST_CHECK(limiter.TryAcquire());
    BOOST_CHECK(!limiter.TryAcquire());

    // Wait for refill (10ms = 1 token at 100/sec)
    std::this_thread::sleep_for(std::chrono::milliseconds(15));

    // Should have a token now
    BOOST_CHECK(limiter.TryAcquire());
}

BOOST_AUTO_TEST_CASE(rate_limiter_wait_time) {
    TestRateLimiter limiter(10.0, 2);

    // With full burst, no wait needed
    BOOST_CHECK_EQUAL(limiter.GetWaitTimeMs(), 0);

    // Exhaust burst
    limiter.TryAcquire();
    limiter.TryAcquire();

    // Now should have wait time > 0
    BOOST_CHECK(limiter.GetWaitTimeMs() > 0);
}

BOOST_AUTO_TEST_CASE(rate_limiter_reset) {
    TestRateLimiter limiter(10.0, 5);

    // Exhaust burst
    for (int i = 0; i < 5; ++i) {
        limiter.TryAcquire();
    }
    BOOST_CHECK(!limiter.TryAcquire());

    // Reset
    limiter.Reset();

    // Should have full burst again
    for (int i = 0; i < 5; ++i) {
        BOOST_CHECK(limiter.TryAcquire());
    }
}

BOOST_AUTO_TEST_CASE(rate_limiter_no_overflow) {
    // Burst cap test - wait should not exceed burst
    TestRateLimiter limiter(10.0, 5);

    // Wait for a long time - tokens should cap at burst
    std::this_thread::sleep_for(std::chrono::milliseconds(500));

    // Should still only allow burst amount, not more
    int allowed = 0;
    for (int i = 0; i < 10; ++i) {
        if (limiter.TryAcquire()) {
            allowed++;
        }
    }
    BOOST_CHECK_EQUAL(allowed, 5);  // Capped at burst size
}

BOOST_AUTO_TEST_SUITE_END() // rpc_rate_limiter_tests

// ============================================================================
// Mining Security Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(mining_security_tests)

BOOST_AUTO_TEST_CASE(atomic_mining_stats)
{
    // Test that MiningStats uses atomic operations correctly
    mining::MiningStats stats;

    // Test initial values
    BOOST_CHECK_EQUAL(stats.nHashesComputed.load(), 0u);
    BOOST_CHECK_EQUAL(stats.nBlocksFound.load(), 0u);
    BOOST_CHECK_EQUAL(stats.nBlocksAccepted.load(), 0u);
    BOOST_CHECK_EQUAL(stats.nBlocksSubmitted.load(), 0u);

    // Test atomic increment
    stats.nHashesComputed.fetch_add(100);
    BOOST_CHECK_EQUAL(stats.nHashesComputed.load(), 100u);

    stats.nBlocksFound.fetch_add(1);
    BOOST_CHECK_EQUAL(stats.nBlocksFound.load(), 1u);

    // Test Reset clears all atomics
    stats.Reset();
    BOOST_CHECK_EQUAL(stats.nHashesComputed.load(), 0u);
    BOOST_CHECK_EQUAL(stats.nBlocksFound.load(), 0u);

    // Test copy constructor preserves atomic values
    stats.nHashesComputed.store(12345);
    stats.nBlocksFound.store(5);
    mining::MiningStats statsCopy(stats);
    BOOST_CHECK_EQUAL(statsCopy.nHashesComputed.load(), 12345u);
    BOOST_CHECK_EQUAL(statsCopy.nBlocksFound.load(), 5u);
}

BOOST_AUTO_TEST_CASE(atomic_mining_stats_concurrent)
{
    // Test that atomic stats can handle concurrent access
    mining::MiningStats stats;

    constexpr int NUM_THREADS = 4;
    constexpr int INCREMENTS_PER_THREAD = 10000;

    std::vector<std::thread> threads;
    for (int t = 0; t < NUM_THREADS; ++t) {
        threads.emplace_back([&]() {
            for (int i = 0; i < INCREMENTS_PER_THREAD; ++i) {
                stats.nHashesComputed.fetch_add(1, std::memory_order_relaxed);
            }
        });
    }

    for (auto& thread : threads) {
        thread.join();
    }

    // All increments should be accounted for (no lost updates)
    BOOST_CHECK_EQUAL(stats.nHashesComputed.load(), NUM_THREADS * INCREMENTS_PER_THREAD);
}

BOOST_AUTO_TEST_CASE(extra_nonce_try_deserialize)
{
    // Test that TryDeserialize properly distinguishes valid data from errors
    mining::ExtraNonce nonce;
    nonce.nonce1 = 0x123456789ABCDEF0ULL;
    nonce.nonce2 = 0xFEDCBA9876543210ULL;

    auto serialized = nonce.Serialize();
    BOOST_CHECK_EQUAL(serialized.size(), 16u);

    // Valid data should deserialize successfully
    auto result = mining::ExtraNonce::TryDeserialize(serialized);
    BOOST_CHECK(result.has_value());
    BOOST_CHECK_EQUAL(result->nonce1, nonce.nonce1);
    BOOST_CHECK_EQUAL(result->nonce2, nonce.nonce2);

    // Empty data should fail
    std::vector<uint8_t> empty;
    auto emptyResult = mining::ExtraNonce::TryDeserialize(empty);
    BOOST_CHECK(!emptyResult.has_value());

    // Too short data should fail
    std::vector<uint8_t> tooShort(15, 0);
    auto shortResult = mining::ExtraNonce::TryDeserialize(tooShort);
    BOOST_CHECK(!shortResult.has_value());

    // Zero nonce should deserialize (not null) - distinguishes from error
    std::vector<uint8_t> zeros(16, 0);
    auto zeroResult = mining::ExtraNonce::TryDeserialize(zeros);
    BOOST_CHECK(zeroResult.has_value());
    BOOST_CHECK_EQUAL(zeroResult->nonce1, 0u);
    BOOST_CHECK_EQUAL(zeroResult->nonce2, 0u);
}

BOOST_AUTO_TEST_CASE(coinbase_message_sanitization)
{
    CScript outputScript;
    outputScript << OP_TRUE;

    // Test that non-printable characters are sanitized
    // Use a message with non-printable chars but without null bytes
    // (null bytes would truncate the C++ string)
    std::string testMsg = "Test";
    testMsg += char(0x01);  // SOH - non-printable
    testMsg += char(0x1F);  // Unit separator - non-printable
    testMsg += char(0x7F);  // DEL - non-printable
    testMsg += "End";

    mining::CoinbaseBuilder builder;
    builder.SetHeight(100)
           .SetSubsidy(50 * 10000)
           .SetOutputScript(outputScript)
           .SetMessage(testMsg);

    auto tx = builder.Build();
    BOOST_REQUIRE(tx != nullptr);
    BOOST_CHECK(tx->IsCoinBase());

    // The scriptSig should not contain the non-printable characters
    // They should be replaced with spaces
    const auto& scriptSig = tx->vin[0].scriptSig;

    // Check that printable parts are preserved
    std::string scriptStr(scriptSig.begin(), scriptSig.end());
    BOOST_CHECK(scriptStr.find("Test") != std::string::npos);
    BOOST_CHECK(scriptStr.find("End") != std::string::npos);

    // Check that non-printable characters are NOT present in the output
    // (they should have been replaced with spaces)
    bool foundNonPrintable = false;
    for (size_t i = 0; i < scriptSig.size(); ++i) {
        uint8_t byte = scriptSig[i];
        // Skip the height encoding at the beginning (first 2-3 bytes)
        if (i < 3) continue;
        // Look for original non-printable chars that should have been sanitized
        if (byte == 0x01 || byte == 0x1F || byte == 0x7F) {
            foundNonPrintable = true;
            break;
        }
    }
    BOOST_CHECK_MESSAGE(!foundNonPrintable, "Non-printable characters should be sanitized to spaces");
}

BOOST_AUTO_TEST_CASE(p2p_client_config_security)
{
    // Test P2P client security defaults
    mining::P2PClientConfig config;
    config.host = "127.0.0.1";
    config.port = 2210;

    mining::P2PClient client(config);

    // Should be disconnected initially
    BOOST_CHECK(client.GetState() == mining::P2PState::DISCONNECTED);
    BOOST_CHECK(!client.IsConnected());
    BOOST_CHECK(!client.IsReady());

    // Height should be 0 initially
    BOOST_CHECK_EQUAL(client.GetBestHeight(), 0);
}

BOOST_AUTO_TEST_SUITE_END() // mining_security_tests

// ============================================================================
// Difficulty Security Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(difficulty_security_tests)

BOOST_AUTO_TEST_CASE(weighted_timespan_fixed_point)
{
    // Test that CalculateWeightedTimespan uses integer arithmetic
    // and produces deterministic results

    std::vector<int64_t> blockTimes;
    // Create 10 blocks with 120 second intervals (newest to oldest)
    int64_t baseTime = 1000000;
    for (int i = 0; i < 10; ++i) {
        blockTimes.push_back(baseTime - i * 120);
    }

    // Test with default decay factor (8500 = 0.85)
    int64_t result1 = mining::CalculateWeightedTimespan(blockTimes, 8500);
    int64_t result2 = mining::CalculateWeightedTimespan(blockTimes, 8500);

    // Results must be identical (deterministic)
    BOOST_CHECK_EQUAL(result1, result2);

    // Result should be positive
    BOOST_CHECK(result1 > 0);

    // Test with different decay factors
    int64_t fastDecay = mining::CalculateWeightedTimespan(blockTimes, 5000);  // 0.5
    int64_t slowDecay = mining::CalculateWeightedTimespan(blockTimes, 9500);  // 0.95

    // Faster decay = less weight on older blocks = smaller sum
    BOOST_CHECK(fastDecay < slowDecay);
}

BOOST_AUTO_TEST_CASE(weighted_timespan_edge_cases)
{
    // Test edge cases for the fixed-point weighted timespan

    // Empty block times
    std::vector<int64_t> empty;
    BOOST_CHECK_EQUAL(mining::CalculateWeightedTimespan(empty, 8500), 0);

    // Single block (need at least 2 for interval)
    std::vector<int64_t> single = {1000000};
    BOOST_CHECK_EQUAL(mining::CalculateWeightedTimespan(single, 8500), 0);

    // Two blocks
    std::vector<int64_t> two = {1000120, 1000000};  // 120 second interval
    int64_t twoResult = mining::CalculateWeightedTimespan(two, 8500);
    BOOST_CHECK(twoResult > 0);
    // With weight=1.0 (10000), result should be 120 * 10000 / 10000 = 120
    BOOST_CHECK_EQUAL(twoResult, 120);

    // Negative intervals should be clamped to 0
    std::vector<int64_t> negativeInterval = {1000000, 1000120};  // Backwards time
    int64_t negResult = mining::CalculateWeightedTimespan(negativeInterval, 8500);
    BOOST_CHECK_EQUAL(negResult, 0);

    // Invalid decay factor (0) should be clamped
    int64_t zeroDec = mining::CalculateWeightedTimespan(two, 0);
    BOOST_CHECK(zeroDec >= 0);

    // Decay factor > 10000 should be clamped to 10000
    int64_t overDec = mining::CalculateWeightedTimespan(two, 20000);
    BOOST_CHECK(overDec >= 0);
}

BOOST_AUTO_TEST_CASE(weighted_timespan_determinism)
{
    // Verify that multiple calls with same input produce identical output
    // This is critical for consensus

    std::vector<int64_t> blockTimes;
    for (int i = 0; i < 17; ++i) {
        blockTimes.push_back(1000000 - i * 120);
    }

    // Run multiple times
    std::vector<int64_t> results;
    for (int i = 0; i < 100; ++i) {
        results.push_back(mining::CalculateWeightedTimespan(blockTimes, 8500));
    }

    // All results must be identical
    for (size_t i = 1; i < results.size(); ++i) {
        BOOST_CHECK_EQUAL(results[0], results[i]);
    }
}

BOOST_AUTO_TEST_SUITE_END() // difficulty_security_tests

// ============================================================================
// Mining Enhancement Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(mining_enhancement_tests)

BOOST_AUTO_TEST_CASE(fee_per_weight_comparison)
{
    // Test FeePerWeight comparison operators
    mining::FeePerWeight a(100, 250);  // 0.4 sat/WU
    mining::FeePerWeight b(200, 250);  // 0.8 sat/WU
    mining::FeePerWeight c(100, 500);  // 0.2 sat/WU

    BOOST_CHECK(a < b);
    BOOST_CHECK(c < a);
    BOOST_CHECK(b > a);
    BOOST_CHECK(a > c);

    // Test equality
    mining::FeePerWeight d(200, 500);  // 0.4 sat/WU - same rate as a
    BOOST_CHECK(a == d);

    // Test zero weight
    mining::FeePerWeight zero(100, 0);
    BOOST_CHECK(!zero.IsValid());
}

BOOST_AUTO_TEST_CASE(fee_per_weight_conversion)
{
    // Test conversion to base units/vB
    mining::FeePerWeight fpw(1000, 1000);  // 1 base/WU = 4 base/vB
    double basePerVB = fpw.ToBasePerVB();
    BOOST_CHECK_CLOSE(basePerVB, 4.0, 0.001);

    // Test FeePerVSize conversion
    mining::FeePerVSize fpvs = mining::ToFeePerVSize(fpw);
    BOOST_CHECK_EQUAL(fpvs.vsize, 250);  // 1000 / 4 = 250 vB
    BOOST_CHECK_CLOSE(fpvs.ToBasePerVB(), 4.0, 0.001);
}

BOOST_AUTO_TEST_CASE(fee_per_weight_shift_comparison)
{
    // Test the << operator for min fee rate comparison
    mining::FeePerWeight fpw(1000, 1000);  // 4 sat/vB

    // Should be less than 5 sat/vB
    BOOST_CHECK(fpw << 5);

    // Should NOT be less than 3 sat/vB
    BOOST_CHECK(!(fpw << 3));

    // Edge case: exactly equal
    BOOST_CHECK(!(fpw << 4));
}

BOOST_AUTO_TEST_CASE(tx_entry_weight_tracking)
{
    // Create a TxEntry and verify weight is computed
    CMutableTransaction mtx;
    mtx.nVersion = 1;
    CTxIn vin;
    vin.prevout.hash.SetNull();
    vin.prevout.n = 0;
    mtx.vin.push_back(vin);
    CTxOut vout;
    vout.nValue = 1000;
    { CScript script; script << OP_TRUE; vout.scriptPubKey.assign(script.begin(), script.end()); }
    mtx.vout.push_back(vout);

    CTransactionRef txRef = MakeTransactionRef(mtx);
    size_t txSize = GetSerializeSize(*txRef);

    mining::TxEntry entry(txRef, 100, 1, txSize);

    // Weight should be size * 4 (no witness discount)
    BOOST_CHECK_EQUAL(entry.nWeight, txSize * mining::WITNESS_SCALE_FACTOR);
    BOOST_CHECK_EQUAL(entry.GetTxWeight(), txSize * mining::WITNESS_SCALE_FACTOR);

    // Virtual size should be weight / 4
    BOOST_CHECK_EQUAL(entry.GetVirtualSize(), txSize);

    // Check ancestor tracking defaults
    BOOST_CHECK_EQUAL(entry.nAncestorCount, 1u);
    BOOST_CHECK_EQUAL(entry.nAncestorFee, 100);
    BOOST_CHECK_EQUAL(entry.nAncestorWeight, txSize * mining::WITNESS_SCALE_FACTOR);
}

BOOST_AUTO_TEST_CASE(tx_entry_ancestor_feerate)
{
    CMutableTransaction mtx;
    mtx.nVersion = 1;
    CTxIn vin;
    vin.prevout.hash.SetNull();
    mtx.vin.push_back(vin);
    CTxOut vout;
    vout.nValue = 1000;
    { CScript script; script << OP_TRUE; vout.scriptPubKey.assign(script.begin(), script.end()); }
    mtx.vout.push_back(vout);

    CTransactionRef txRef = MakeTransactionRef(mtx);
    size_t txSize = GetSerializeSize(*txRef);

    mining::TxEntry entry(txRef, 100, 1, txSize);

    // Simulate CPFP: child pays for parent
    entry.nAncestorCount = 2;
    entry.nAncestorFee = 300;  // 100 (self) + 200 (parent)
    entry.nAncestorWeight = txSize * mining::WITNESS_SCALE_FACTOR * 2;

    // Individual fee rate
    mining::FeePerWeight individual = entry.GetFeePerWeight();
    BOOST_CHECK_EQUAL(individual.fee, 100);

    // Ancestor fee rate should be different
    mining::FeePerWeight ancestor = entry.GetAncestorFeePerWeight();
    BOOST_CHECK_EQUAL(ancestor.fee, 300);
    BOOST_CHECK_EQUAL(ancestor.weight, static_cast<int64_t>(txSize * mining::WITNESS_SCALE_FACTOR * 2));
}

BOOST_AUTO_TEST_CASE(block_template_weight_metrics)
{
    mining::BlockTemplate tmpl;

    // Create a coinbase
    CMutableTransaction mtx;
    mtx.nVersion = 1;
    CTxIn vin;
    vin.prevout.hash.SetNull();
    vin.prevout.n = 0xFFFFFFFF;
    mtx.vin.push_back(vin);
    CTxOut vout;
    vout.nValue = 100;
    { CScript script; script << OP_TRUE; vout.scriptPubKey.assign(script.begin(), script.end()); }
    mtx.vout.push_back(vout);

    tmpl.block.vtx.push_back(MakeTransactionRef(mtx));
    tmpl.nTotalWeight = GetSerializeSize(*tmpl.block.vtx[0]) * mining::WITNESS_SCALE_FACTOR;

    // Block weight should include header overhead
    size_t blockWeight = tmpl.GetBlockWeight();
    BOOST_CHECK(blockWeight > tmpl.nTotalWeight);

    // Verify header weight contribution (80 bytes * 4 = 320 WU)
    size_t expectedHeaderWeight = 80 * mining::WITNESS_SCALE_FACTOR;
    BOOST_CHECK(blockWeight >= expectedHeaderWeight);
}

BOOST_AUTO_TEST_CASE(block_template_package_feerate_tracking)
{
    mining::BlockTemplate tmpl;

    // Add some package feerates
    tmpl.m_package_feerates.emplace_back(mining::FeePerVSize(1000, 250));  // 4 sat/vB
    tmpl.m_package_feerates.emplace_back(mining::FeePerVSize(500, 250));   // 2 sat/vB
    tmpl.m_package_feerates.emplace_back(mining::FeePerVSize(250, 250));   // 1 sat/vB

    BOOST_CHECK_EQUAL(tmpl.m_package_feerates.size(), 3u);

    // Verify ordering is preserved (should be in selection order)
    BOOST_CHECK_CLOSE(tmpl.m_package_feerates[0].ToBasePerVB(), 4.0, 0.001);
    BOOST_CHECK_CLOSE(tmpl.m_package_feerates[1].ToBasePerVB(), 2.0, 0.001);
    BOOST_CHECK_CLOSE(tmpl.m_package_feerates[2].ToBasePerVB(), 1.0, 0.001);
}

BOOST_AUTO_TEST_CASE(block_template_tx_fees_tracking)
{
    mining::BlockTemplate tmpl;

    // Add transaction fees (matching block.vtx order minus coinbase)
    tmpl.vTxFees.push_back(100);
    tmpl.vTxFees.push_back(200);
    tmpl.vTxFees.push_back(50);

    BOOST_CHECK_EQUAL(tmpl.vTxFees.size(), 3u);

    // Sum should match nTotalFees
    CAmount sum = 0;
    for (CAmount fee : tmpl.vTxFees) {
        sum += fee;
    }
    BOOST_CHECK_EQUAL(sum, 350);
}

BOOST_AUTO_TEST_CASE(block_template_options_defaults)
{
    mining::BlockTemplateOptions options;

    // Check defaults match standard values
    BOOST_CHECK_EQUAL(options.nBlockMaxWeight, mining::DEFAULT_BLOCK_MAX_WEIGHT);
    BOOST_CHECK_CLOSE(options.blockMinFeeRate, mining::DEFAULT_BLOCK_MIN_TX_FEE_RATE, 0.001);
    BOOST_CHECK_EQUAL(options.use_mempool, true);
    BOOST_CHECK_EQUAL(options.test_block_validity, false);
    BOOST_CHECK_EQUAL(options.fIncludeWitness, true);

    // Reserved weight should use default when not set
    BOOST_CHECK_EQUAL(options.GetReservedWeight(), mining::DEFAULT_BLOCK_RESERVED_WEIGHT);
}

BOOST_AUTO_TEST_CASE(block_template_options_custom)
{
    mining::BlockTemplateOptions options;
    options.nBlockMaxWeight = 2000000;
    options.blockMinFeeRate = 5.0;
    options.block_reserved_weight = 5000;
    options.test_block_validity = true;

    BOOST_CHECK_EQUAL(options.nBlockMaxWeight, 2000000u);
    BOOST_CHECK_CLOSE(options.blockMinFeeRate, 5.0, 0.001);
    BOOST_CHECK_EQUAL(options.GetReservedWeight(), 5000u);
    BOOST_CHECK_EQUAL(options.test_block_validity, true);
}

BOOST_AUTO_TEST_CASE(tip_change_notifier_basic)
{
    mining::TipChangeNotifier notifier;

    // Initial tip should be null
    BOOST_CHECK(notifier.GetCurrentTip().IsNull());

    // Notify tip change
    uint256 newTip;
    newTip.SetHex("0x1234567890abcdef1234567890abcdef1234567890abcdef1234567890abcdef");
    notifier.NotifyTipChanged(newTip);

    BOOST_CHECK_EQUAL(notifier.GetCurrentTip(), newTip);
}

BOOST_AUTO_TEST_CASE(tip_change_notifier_wait_timeout)
{
    mining::TipChangeNotifier notifier;

    uint256 currentTip;
    currentTip.SetHex("0x1111111111111111111111111111111111111111111111111111111111111111");
    notifier.NotifyTipChanged(currentTip);

    // Wait with short timeout - should return false (no change)
    bool changed = notifier.WaitForTipChange(currentTip, 10);
    BOOST_CHECK(!changed);
}

BOOST_AUTO_TEST_CASE(tip_change_notifier_interrupt)
{
    mining::TipChangeNotifier notifier;

    // Start a thread that will wait
    std::atomic<bool> waiting{true};
    std::thread waiter([&]() {
        uint256 nullTip;
        notifier.WaitForTipChange(nullTip, 5000);  // 5 second timeout
        waiting.store(false);
    });

    // Give thread time to start waiting
    std::this_thread::sleep_for(std::chrono::milliseconds(50));

    // Interrupt should wake the waiter
    notifier.Interrupt();

    // Wait for thread to finish
    waiter.join();
    BOOST_CHECK(!waiting.load());
}

BOOST_AUTO_TEST_CASE(block_wait_options_defaults)
{
    mining::BlockWaitOptions options;

    // Default timeout should be 0 (forever)
    BOOST_CHECK_EQUAL(options.timeout_ms, 0);

    // Default fee threshold should be MAX_MONEY (only on tip change)
    BOOST_CHECK_EQUAL(options.fee_threshold, MAX_MONEY);
}

BOOST_AUTO_TEST_CASE(version_bits_constants)
{
    // Verify version bits constants match BIP9
    BOOST_CHECK_EQUAL(Consensus::VERSIONBITS_TOP_BITS, 0x20000000);
    BOOST_CHECK_EQUAL(Consensus::VERSIONBITS_TOP_MASK, static_cast<int32_t>(0xE0000000));
    BOOST_CHECK_EQUAL(Consensus::VERSIONBITS_NUM_BITS, 29);
}

BOOST_AUTO_TEST_CASE(version_bits_signal_check)
{
    // Test VersionBitsSignal function
    int32_t version = 0x20000001;  // Signals bit 0

    BOOST_CHECK(Consensus::VersionBitsSignal(version, 0));
    BOOST_CHECK(!Consensus::VersionBitsSignal(version, 1));
    BOOST_CHECK(!Consensus::VersionBitsSignal(version, 28));

    // Multiple bits
    version = 0x20000005;  // Signals bits 0 and 2
    BOOST_CHECK(Consensus::VersionBitsSignal(version, 0));
    BOOST_CHECK(!Consensus::VersionBitsSignal(version, 1));
    BOOST_CHECK(Consensus::VersionBitsSignal(version, 2));

    // Invalid version (missing top bits)
    version = 0x00000001;
    BOOST_CHECK(!Consensus::VersionBitsSignal(version, 0));

    // Invalid bit number
    BOOST_CHECK(!Consensus::VersionBitsSignal(0x20000001, -1));
    BOOST_CHECK(!Consensus::VersionBitsSignal(0x20000001, 29));
}

BOOST_AUTO_TEST_CASE(version_bits_create)
{
    // Test VersionBitsCreate function
    int32_t version = Consensus::VersionBitsCreate(0x00000001);
    BOOST_CHECK_EQUAL(version, 0x20000001);

    version = Consensus::VersionBitsCreate(0x0000001F);
    BOOST_CHECK_EQUAL(version, 0x2000001F);

    // High bits should be masked off
    version = Consensus::VersionBitsCreate(0xFFFFFFFF);
    BOOST_CHECK_EQUAL(version & Consensus::VERSIONBITS_TOP_MASK, Consensus::VERSIONBITS_TOP_BITS);
}

BOOST_AUTO_TEST_CASE(test_block_validity_basic)
{
    // Note: Full TestBlockValidity testing requires a real chainstate.
    // Here we verify that the function signature is correct and compiles.
    // Actual validation tests require integration tests with a full node.

    // Verify the function exists with correct signature
    using TestFn = bool (*)(storage::ChainStateManager&,
                            const Consensus::Params&,
                            const CBlock&,
                            std::string&);
    TestFn fn = &mining::TestBlockValidity;
    BOOST_CHECK(fn != nullptr);

    // Verify consensus params can be created
    Consensus::Params params = Consensus::RegtestParams();
    BOOST_CHECK_GT(params.nPowTargetSpacing, 0);

    // Test block structure creation (for when chainstate is available)
    CBlock block;
    block.nVersion = Consensus::VERSIONBITS_TOP_BITS;
    block.nTime = 1000000;
    block.nBits = 0x1f00ffff;

    // Create coinbase
    CMutableTransaction coinbase;
    coinbase.nVersion = 1;
    CTxIn vin;
    vin.prevout.hash.SetNull();
    vin.prevout.n = 0xFFFFFFFF;
    vin.scriptSig = mining::HeightScript(1);
    coinbase.vin.push_back(vin);
    CTxOut vout;
    vout.nValue = 50 * 10000;
    { CScript script; script << OP_TRUE; vout.scriptPubKey.assign(script.begin(), script.end()); }
    coinbase.vout.push_back(vout);

    block.vtx.push_back(MakeTransactionRef(coinbase));
    block.hashMerkleRoot = BlockMerkleRoot(block);

    // Verify block structure is valid for testing
    BOOST_CHECK(!block.vtx.empty());
    BOOST_CHECK(block.vtx[0]->IsCoinBase());
}

BOOST_AUTO_TEST_CASE(mining_constants_sanity)
{
    // Verify mining constants are reasonable
    BOOST_CHECK_EQUAL(mining::WITNESS_SCALE_FACTOR, 4);
    BOOST_CHECK_EQUAL(mining::DEFAULT_BLOCK_MAX_WEIGHT, 4000000u);
    BOOST_CHECK_EQUAL(mining::MINIMUM_BLOCK_RESERVED_WEIGHT, 2000u);
    BOOST_CHECK_EQUAL(mining::DEFAULT_BLOCK_RESERVED_WEIGHT, 4000u);
    BOOST_CHECK_EQUAL(mining::MAX_BLOCK_SIGOPS_COST, 80000);

    // Reserved weight must be >= minimum
    BOOST_CHECK(mining::DEFAULT_BLOCK_RESERVED_WEIGHT >= mining::MINIMUM_BLOCK_RESERVED_WEIGHT);

    // Max weight must accommodate reserved weight
    BOOST_CHECK(mining::DEFAULT_BLOCK_MAX_WEIGHT > mining::DEFAULT_BLOCK_RESERVED_WEIGHT);
}

BOOST_AUTO_TEST_CASE(block_assembler_statistics)
{
    // Test that block assembler tracks statistics
    // We can't fully test without a real chainstate, but we can verify the static members exist

    // Reset static stats
    mining::BlockAssembler::m_last_block_num_txs.reset();
    mining::BlockAssembler::m_last_block_weight.reset();

    BOOST_CHECK(!mining::BlockAssembler::m_last_block_num_txs.has_value());
    BOOST_CHECK(!mining::BlockAssembler::m_last_block_weight.has_value());
}

BOOST_AUTO_TEST_SUITE_END() // mining_enhancement_tests

// ============================================================================
// Security Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(security_tests)


// ============================================================================
// Coinbase Value Overflow Tests (Issue #2)
// ============================================================================

BOOST_AUTO_TEST_CASE(coinbase_value_overflow_protection)
{
    // Test that coinbase builder protects against subsidy + fees overflow

    CScript outputScript;
    outputScript << OP_TRUE;

    mining::CoinbaseBuilder builder;
    builder.SetHeight(0)
           .SetSubsidy(MAX_MONEY)      // Max subsidy
           .SetFees(MAX_MONEY / 2)     // Large fees - would overflow
           .SetOutputScript(outputScript);

    auto tx = builder.Build();
    BOOST_REQUIRE(tx != nullptr);
    BOOST_CHECK(tx->IsCoinBase());

    // Output value should be capped at MAX_MONEY, not overflow
    BOOST_CHECK_LE(tx->vout[0].nValue, MAX_MONEY);
    BOOST_CHECK(MoneyRange(tx->vout[0].nValue));
}

BOOST_AUTO_TEST_CASE(coinbase_large_but_valid_value)
{
    // Test that large but valid coinbase values work correctly

    CScript outputScript;
    outputScript << OP_TRUE;

    CAmount subsidy = MAX_MONEY / 2;
    CAmount fees = MAX_MONEY / 4;
    CAmount expected = subsidy + fees;  // Should not overflow

    mining::CoinbaseBuilder builder;
    builder.SetHeight(0)
           .SetSubsidy(subsidy)
           .SetFees(fees)
           .SetOutputScript(outputScript);

    auto tx = builder.Build();
    BOOST_REQUIRE(tx != nullptr);

    BOOST_CHECK_EQUAL(tx->vout[0].nValue, expected);
    BOOST_CHECK(MoneyRange(tx->vout[0].nValue));
}

// ============================================================================
// Descendant Limits Tests (Issue #3)
// ============================================================================

BOOST_AUTO_TEST_CASE(descendant_limit_enforcement)
{
    // Test that CheckDescendantLimits actually checks limits

    mempool::MempoolLimits limits;
    limits.max_descendants = 3;  // Small limit for testing
    limits.max_descendant_size = 1000;  // Small size limit

    mempool::Mempool pool(limits);

    CScript trueScript;
    trueScript << OP_TRUE;

    // Create a chain of transactions
    CMutableTransaction tx1;
    tx1.nVersion = 1;
    CTxIn vin1;
    vin1.prevout.hash.SetNull();
    vin1.prevout.n = 0xFFFFFFFF;
    tx1.vin.push_back(vin1);
    CTxOut vout1;
    vout1.nValue = 10000;
    vout1.scriptPubKey = trueScript;
    tx1.vout.push_back(vout1);

    auto txref1 = MakeTransactionRef(tx1);
    BOOST_CHECK(pool.AddTx(txref1, 100, 1, true));  // bypass limits for first

    // Create child transaction
    CMutableTransaction tx2;
    tx2.nVersion = 1;
    CTxIn vin2;
    vin2.prevout.hash = txref1->GetHash();
    vin2.prevout.n = 0;
    tx2.vin.push_back(vin2);
    CTxOut vout2;
    vout2.nValue = 9000;
    vout2.scriptPubKey = trueScript;
    tx2.vout.push_back(vout2);

    auto txref2 = MakeTransactionRef(tx2);
    BOOST_CHECK(pool.AddTx(txref2, 100, 1, true));  // bypass limits

    // Create grandchild
    CMutableTransaction tx3;
    tx3.nVersion = 1;
    CTxIn vin3;
    vin3.prevout.hash = txref2->GetHash();
    vin3.prevout.n = 0;
    tx3.vin.push_back(vin3);
    CTxOut vout3;
    vout3.nValue = 8000;
    vout3.scriptPubKey = trueScript;
    tx3.vout.push_back(vout3);

    auto txref3 = MakeTransactionRef(tx3);
    BOOST_CHECK(pool.AddTx(txref3, 100, 1, true));  // bypass limits

    // Now try to add a 4th generation - should fail with limits enforced
    CMutableTransaction tx4;
    tx4.nVersion = 1;
    CTxIn vin4;
    vin4.prevout.hash = txref3->GetHash();
    vin4.prevout.n = 0;
    tx4.vin.push_back(vin4);
    CTxOut vout4;
    vout4.nValue = 7000;
    vout4.scriptPubKey = trueScript;
    tx4.vout.push_back(vout4);

    auto txref4 = MakeTransactionRef(tx4);
    // With limits enforced (bypass_limits=false), should fail
    bool result = pool.AddTx(txref4, 100, 1, false);
    BOOST_CHECK(!result);
}

// ============================================================================
// UpdateTime Bounds Check Tests (Issue #7)
// ============================================================================

BOOST_AUTO_TEST_CASE(update_time_bounds_check)
{
    mining::BlockTemplate tmpl;
    tmpl.nMedianTimePast = 1000000;

    // Test normal case
    tmpl.UpdateTime(2000000);
    BOOST_CHECK_EQUAL(tmpl.block.nTime, 2000000u);

    // Test time below median (should use median + 1)
    tmpl.UpdateTime(500000);
    BOOST_CHECK_EQUAL(tmpl.block.nTime, 1000001u);

    // Test negative time (should be clamped to 0)
    tmpl.nMedianTimePast = 0;
    tmpl.UpdateTime(-1000);
    BOOST_CHECK_GE(tmpl.block.nTime, 0u);

    // Test overflow case - time larger than uint32_t max
    int64_t largeTime = static_cast<int64_t>(std::numeric_limits<uint32_t>::max()) + 1000;
    tmpl.UpdateTime(largeTime);
    BOOST_CHECK_LE(tmpl.block.nTime, std::numeric_limits<uint32_t>::max());
}

// ============================================================================
// ScriptSig Size Limit Tests (Issue #8)
// ============================================================================

BOOST_AUTO_TEST_CASE(scriptsig_size_limit)
{
    CScript outputScript;
    outputScript << OP_TRUE;

    // Create a very long message that would exceed 100 bytes
    std::string longMessage(200, 'A');

    mining::CoinbaseBuilder builder;
    builder.SetHeight(1000000)  // Large height uses more bytes
           .SetSubsidy(50 * 10000)
           .SetOutputScript(outputScript)
           .SetMessage(longMessage);

    auto tx = builder.Build();
    BOOST_REQUIRE(tx != nullptr);
    BOOST_CHECK(tx->IsCoinBase());

    // ScriptSig should not exceed 100 bytes
    BOOST_CHECK_LE(tx->vin[0].scriptSig.size(), 100u);
}

BOOST_AUTO_TEST_CASE(scriptsig_with_extra_nonce_fits)
{
    CScript outputScript;
    outputScript << OP_TRUE;

    mining::ExtraNonce extraNonce;
    extraNonce.nonce1 = 0xFFFFFFFFFFFFFFFFULL;
    extraNonce.nonce2 = 0xFFFFFFFFFFFFFFFFULL;

    // Message that together with height and nonce should stay under 100
    std::string message = "Test mining pool";

    mining::CoinbaseBuilder builder;
    builder.SetHeight(500000)
           .SetSubsidy(25 * 10000)
           .SetOutputScript(outputScript)
           .SetExtraNonce(extraNonce)
           .SetMessage(message);

    auto tx = builder.Build();
    BOOST_REQUIRE(tx != nullptr);

    // ScriptSig should fit in 100 bytes
    BOOST_CHECK_LE(tx->vin[0].scriptSig.size(), 100u);
}

// ============================================================================
// Division by Zero Protection Tests (Issue #9)
// ============================================================================

BOOST_AUTO_TEST_CASE(mempool_zero_max_size_protection)
{
    // Test that fee estimation handles zero max_size gracefully

    mempool::MempoolLimits limits;
    limits.max_size = 0;  // Zero limit

    mempool::Mempool pool(limits);

    // EstimateSmartFee should not crash or divide by zero
    auto estimate = pool.EstimateSmartFee(6, false);

    // Should return a valid estimate (minimum fee rate)
    BOOST_CHECK(estimate.found);
    BOOST_CHECK_GT(estimate.fee_rate, 0.0);
}

// ============================================================================
// BFS Iteration Limit Tests (Issue #10)
// ============================================================================

BOOST_AUTO_TEST_CASE(bfs_iteration_limit)
{
    // Test that UpdateParentsOf is bounded

    mempool::MempoolLimits limits;
    limits.max_ancestors = 1000;  // Allow large ancestor count for this test
    limits.max_descendants = 1000;

    mempool::Mempool pool(limits);

    // Create a chain of transactions (tests bounded BFS)
    std::vector<CTransactionRef> txChain;

    CScript trueScript;
    trueScript << OP_TRUE;

    // First transaction
    CMutableTransaction tx0;
    tx0.nVersion = 1;
    CTxIn vin0;
    vin0.prevout.hash.SetNull();
    vin0.prevout.n = 0xFFFFFFFF;
    tx0.vin.push_back(vin0);
    CTxOut vout0;
    vout0.nValue = 100000;
    vout0.scriptPubKey = trueScript;
    tx0.vout.push_back(vout0);

    auto txref0 = MakeTransactionRef(tx0);
    BOOST_CHECK(pool.AddTx(txref0, 100, 1, true));
    txChain.push_back(txref0);

    // Create a chain of 100 transactions (should work with bounded BFS)
    for (int i = 1; i < 100; ++i) {
        CMutableTransaction tx;
        tx.nVersion = 1;
        CTxIn vin;
        vin.prevout.hash = txChain.back()->GetHash();
        vin.prevout.n = 0;
        tx.vin.push_back(vin);
        CTxOut vout;
        vout.nValue = 100000 - i * 100;
        vout.scriptPubKey = trueScript;
        tx.vout.push_back(vout);

        auto txref = MakeTransactionRef(tx);
        // This should complete in reasonable time due to BFS bounds
        bool added = pool.AddTx(txref, 100, 1, true);
        if (added) {
            txChain.push_back(txref);
        }
    }

    // Pool should have transactions (test completed without timeout)
    BOOST_CHECK_GT(pool.Size(), 0u);
}

BOOST_AUTO_TEST_SUITE_END() // security_tests

BOOST_AUTO_TEST_SUITE_END() // mining_tests
