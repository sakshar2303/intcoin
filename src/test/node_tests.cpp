// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <boost/test/unit_test.hpp>

#include <node/node.h>
#include <node/netprocessing.h>
#include <crypto/crypto.h>

#include <filesystem>

namespace {

struct NodeTestFixture {
    NodeTestFixture() {
        crypto::Initialize();
    }
    ~NodeTestFixture() {
        crypto::Shutdown();
    }
};

} // namespace

BOOST_FIXTURE_TEST_SUITE(node_tests, NodeTestFixture)

BOOST_AUTO_TEST_CASE(node_config_defaults)
{
    node::NodeConfig config;

    BOOST_CHECK(config.datadir.empty());
    BOOST_CHECK_EQUAL(static_cast<int>(config.network), static_cast<int>(net::ChainType::MAINNET));
    BOOST_CHECK_EQUAL(config.bindAddress, "0.0.0.0");
    BOOST_CHECK_EQUAL(config.port, 2210);
    BOOST_CHECK_EQUAL(config.maxConnections, 125);
    BOOST_CHECK_EQUAL(config.maxOutbound, 8);
    BOOST_CHECK_EQUAL(config.maxMempoolSize, 300'000'000);
    BOOST_CHECK(!config.enableMining);
    BOOST_CHECK(config.enableRpc);
    BOOST_CHECK_EQUAL(config.rpcBindAddress, "127.0.0.1");
    BOOST_CHECK_EQUAL(config.rpcPort, 2211);
}

BOOST_AUTO_TEST_CASE(node_state_transitions)
{
    node::Node node;

    BOOST_CHECK_EQUAL(static_cast<int>(node.GetState()), static_cast<int>(node::NodeState::UNINITIALIZED));
    BOOST_CHECK(!node.IsRunning());
}

BOOST_AUTO_TEST_CASE(get_consensus_params_mainnet)
{
    Consensus::Params params = node::GetConsensusParams(net::ChainType::MAINNET);

    BOOST_CHECK_EQUAL(params.nCoinbaseMaturity, 100);
    BOOST_CHECK(!params.genesisBlock.IsNull());
}

BOOST_AUTO_TEST_CASE(get_consensus_params_testnet)
{
    Consensus::Params params = node::GetConsensusParams(net::ChainType::TESTNET);

    BOOST_CHECK(!params.genesisBlock.IsNull());
}

BOOST_AUTO_TEST_CASE(get_consensus_params_regtest)
{
    Consensus::Params params = node::GetConsensusParams(net::ChainType::REGTEST);

    BOOST_CHECK(!params.genesisBlock.IsNull());
}

BOOST_AUTO_TEST_CASE(get_network_params_mainnet)
{
    const net::ChainParams& params = node::GetNetworkParams(net::ChainType::MAINNET);

    BOOST_CHECK_EQUAL(static_cast<int>(params.chainType), static_cast<int>(net::ChainType::MAINNET));
    BOOST_CHECK_EQUAL(params.nDefaultPort, 2210);
    BOOST_CHECK_EQUAL(params.bech32_hrp, "int");
}

BOOST_AUTO_TEST_CASE(get_network_params_testnet)
{
    const net::ChainParams& params = node::GetNetworkParams(net::ChainType::TESTNET);

    BOOST_CHECK_EQUAL(static_cast<int>(params.chainType), static_cast<int>(net::ChainType::TESTNET));
    BOOST_CHECK_EQUAL(params.nDefaultPort, 12210);
    BOOST_CHECK_EQUAL(params.bech32_hrp, "tint");
}

BOOST_AUTO_TEST_CASE(get_default_datadir_mainnet)
{
    std::filesystem::path datadir = node::GetDefaultDataDir(net::ChainType::MAINNET);

    BOOST_CHECK(!datadir.empty());
    // Should not have a subdirectory for mainnet
    BOOST_CHECK(datadir.filename() != "testnet");
    BOOST_CHECK(datadir.filename() != "regtest");
    BOOST_CHECK(datadir.filename() != "signet");
}

BOOST_AUTO_TEST_CASE(get_default_datadir_testnet)
{
    std::filesystem::path datadir = node::GetDefaultDataDir(net::ChainType::TESTNET);

    BOOST_CHECK(!datadir.empty());
    BOOST_CHECK_EQUAL(datadir.filename().string(), "testnet");
}

BOOST_AUTO_TEST_CASE(get_default_datadir_regtest)
{
    std::filesystem::path datadir = node::GetDefaultDataDir(net::ChainType::REGTEST);

    BOOST_CHECK(!datadir.empty());
    BOOST_CHECK_EQUAL(datadir.filename().string(), "regtest");
}

BOOST_AUTO_TEST_CASE(get_default_datadir_signet)
{
    std::filesystem::path datadir = node::GetDefaultDataDir(net::ChainType::SIGNET);

    BOOST_CHECK(!datadir.empty());
    BOOST_CHECK_EQUAL(datadir.filename().string(), "signet");
}

BOOST_AUTO_TEST_CASE(node_stats_initial)
{
    node::NodeStats stats;

    BOOST_CHECK_EQUAL(stats.chainHeight, -1);
    BOOST_CHECK(stats.bestBlockHash.IsNull());
    BOOST_CHECK_EQUAL(stats.bestBlockTime, 0);
    BOOST_CHECK_EQUAL(stats.connectionCount, 0);
    BOOST_CHECK_EQUAL(stats.mempoolSize, 0);
    BOOST_CHECK(!stats.isSyncing);
    BOOST_CHECK_EQUAL(stats.syncProgress, 0.0);
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Net Processing Tests
// ============================================================================

BOOST_FIXTURE_TEST_SUITE(netprocessing_tests, NodeTestFixture)

BOOST_AUTO_TEST_CASE(peer_state_defaults)
{
    node::PeerState state;

    BOOST_CHECK_EQUAL(state.peerId, 0);
    BOOST_CHECK_EQUAL(state.startingHeight, 0);
    BOOST_CHECK(state.bestKnownBlock.IsNull());
    BOOST_CHECK(!state.fPreferHeaders);
    BOOST_CHECK(!state.fSyncHeaders);
    BOOST_CHECK_EQUAL(state.nMisbehavior, 0);
}

BOOST_AUTO_TEST_CASE(netprocessing_uninitialized)
{
    // Create NetProcessing with null dependencies
    node::NetProcessing::Dependencies deps;
    deps.chainState = nullptr;
    deps.mempool = nullptr;
    deps.connman = nullptr;
    deps.syncManager = nullptr;
    deps.params = nullptr;

    node::NetProcessing netProc(deps);

    // Should fail to initialize with null dependencies
    BOOST_CHECK(!netProc.Initialize());
}

BOOST_AUTO_TEST_SUITE_END()
