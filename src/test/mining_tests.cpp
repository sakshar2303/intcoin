// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <mining/block_template.h>
#include <mining/coinbase.h>
#include <mining/miner.h>
#include <mining/p2p_client.h>

#include <consensus/params.h>
#include <pow/pow.h>
#include <primitives/block.h>
#include <script/script.h>
#include <storage/chainstate.h>

#include <boost/test/unit_test.hpp>

#include <memory>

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
    BOOST_CHECK_EQUAL(mining::P2PStateToString(mining::P2PState::ERROR), "ERROR");
}

BOOST_AUTO_TEST_CASE(p2p_client_config_defaults)
{
    mining::P2PClientConfig config;

    BOOST_CHECK_EQUAL(config.port, 2210);
    BOOST_CHECK_EQUAL(config.testnet, false);
    BOOST_CHECK_EQUAL(config.useV2Transport, true);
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

BOOST_AUTO_TEST_CASE(p2p_client_no_v2_transport)
{
    mining::P2PClientConfig config;
    config.host = "127.0.0.1";
    config.port = 2210;
    config.useV2Transport = false;

    mining::P2PClient client(config);
    BOOST_CHECK(client.GetState() == mining::P2PState::DISCONNECTED);
}

BOOST_AUTO_TEST_CASE(p2p_client_connect_failure)
{
    // Try to connect to an invalid address
    mining::P2PClientConfig config;
    config.host = "invalid.host.that.does.not.exist";
    config.port = 59999;

    mining::P2PClient client(config);
    bool connected = client.Connect();

    BOOST_CHECK(!connected);
    BOOST_CHECK(client.GetState() == mining::P2PState::ERROR);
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

BOOST_AUTO_TEST_SUITE_END() // mining_tests
