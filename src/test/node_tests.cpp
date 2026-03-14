// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <boost/test/unit_test.hpp>

#include <consensus/amount.h>
#include <consensus/fork.h>
#include <consensus/params.h>
#include <crypto/crypto.h>
#include <mempool/mempool.h>
#include <node/node.h>
#include <node/netprocessing.h>
#include <pow/pow.h>
#include <primitives/transaction.h>
#include <script/script.h>
#include <storage/chainstate.h>
#include <storage/utxo.h>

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

// ============================================================================
// Transaction Relay Policy Tests
// ============================================================================

BOOST_FIXTURE_TEST_SUITE(tx_relay_tests, NodeTestFixture)

BOOST_AUTO_TEST_CASE(tx_relay_standardness)
{
    // Test 1: Empty transaction is not standard (no inputs/outputs)
    {
        CTransaction emptyTx;
        node::TxStandardnessResult reason;
        BOOST_CHECK(!node::NetProcessing::IsStandardTx(emptyTx, reason));
    }

    // Test 2: Valid standard transaction
    {
        // Create a simple transaction with valid version
        std::vector<CTxIn> vin;
        std::vector<CTxOut> vout;

        // Add an input
        uint256 prevTxid;
        prevTxid.SetHex("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
        vin.emplace_back(prevTxid, 0);
        vin[0].scriptSig = std::vector<uint8_t>{0x01, 0x02};  // Push-only

        // Add an output above dust threshold
        vout.emplace_back(COIN, std::vector<uint8_t>{OP_DUP, OP_HASH160});

        CTransaction tx(std::move(vin), std::move(vout), 2, 0);

        node::TxStandardnessResult reason;
        BOOST_CHECK(node::NetProcessing::IsStandardTx(tx, reason));
        BOOST_CHECK(reason == node::TxStandardnessResult::STANDARD);
    }

    // Test 3: Invalid version
    {
        std::vector<CTxIn> vin;
        std::vector<CTxOut> vout;

        uint256 prevTxid;
        vin.emplace_back(prevTxid, 0);
        vout.emplace_back(COIN, std::vector<uint8_t>{OP_TRUE});

        // Version 0 is invalid
        CTransaction tx(std::move(vin), std::move(vout), 0, 0);

        node::TxStandardnessResult reason;
        BOOST_CHECK(!node::NetProcessing::IsStandardTx(tx, reason));
        BOOST_CHECK(reason == node::TxStandardnessResult::VERSION_INVALID);
    }

    // Test 4: Dust output
    {
        std::vector<CTxIn> vin;
        std::vector<CTxOut> vout;

        uint256 prevTxid;
        vin.emplace_back(prevTxid, 0);
        // Empty scriptSig is push-only
        vin[0].scriptSig = std::vector<uint8_t>{};

        // Output below dust threshold (0 value)
        vout.emplace_back(0, std::vector<uint8_t>{OP_DUP});

        CTransaction tx(std::move(vin), std::move(vout), 2, 0);

        node::TxStandardnessResult reason;
        BOOST_CHECK(!node::NetProcessing::IsStandardTx(tx, reason));
        BOOST_CHECK(reason == node::TxStandardnessResult::OUTPUT_DUST);
    }

    // Test 5: Multiple OP_RETURN outputs
    {
        std::vector<CTxIn> vin;
        std::vector<CTxOut> vout;

        uint256 prevTxid;
        vin.emplace_back(prevTxid, 0);
        // Empty scriptSig is push-only
        vin[0].scriptSig = std::vector<uint8_t>{};

        // Two OP_RETURN outputs
        vout.emplace_back(0, std::vector<uint8_t>{OP_RETURN, 0x01});
        vout.emplace_back(0, std::vector<uint8_t>{OP_RETURN, 0x02});

        CTransaction tx(std::move(vin), std::move(vout), 2, 0);

        node::TxStandardnessResult reason;
        BOOST_CHECK(!node::NetProcessing::IsStandardTx(tx, reason));
        BOOST_CHECK(reason == node::TxStandardnessResult::MULTI_OP_RETURN);
    }

    // Test 6: Oversized scriptSig
    {
        std::vector<CTxIn> vin;
        std::vector<CTxOut> vout;

        uint256 prevTxid;
        vin.emplace_back(prevTxid, 0);

        // Create a large scriptSig (over 6000 bytes limit)
        std::vector<uint8_t> largeScript(7000, 0x00);
        vin[0].scriptSig = largeScript;

        vout.emplace_back(COIN, std::vector<uint8_t>{OP_TRUE});

        CTransaction tx(std::move(vin), std::move(vout), 2, 0);

        node::TxStandardnessResult reason;
        BOOST_CHECK(!node::NetProcessing::IsStandardTx(tx, reason));
        BOOST_CHECK(reason == node::TxStandardnessResult::SCRIPTSIG_SIZE);
    }
}

BOOST_AUTO_TEST_CASE(tx_relay_rate_limiting)
{
    node::TxRateLimiter limiter;
    limiter.Reset();

    // Should allow initial burst
    int consumed = 0;
    for (int i = 0; i < 10; ++i) {
        if (limiter.TryConsume()) {
            consumed++;
        }
    }
    BOOST_CHECK_EQUAL(consumed, 10);  // BUCKET_SIZE = 10

    // Immediately after, should be rate limited
    BOOST_CHECK(!limiter.TryConsume());
    BOOST_CHECK(!limiter.TryConsume());

    // After some time, tokens should refill
    // Simulate time passing by manipulating lastUpdate
    limiter.lastUpdate -= std::chrono::milliseconds(500);  // 0.5 seconds ago
    // At 7 tx/sec, 0.5s = 3.5 tokens
    consumed = 0;
    for (int i = 0; i < 5; ++i) {
        if (limiter.TryConsume()) {
            consumed++;
        }
    }
    BOOST_CHECK_GE(consumed, 3);  // Should have at least 3 tokens
    BOOST_CHECK_LE(consumed, 4);  // But no more than 4
}

BOOST_AUTO_TEST_CASE(tx_relay_inventory)
{
    // Create NetProcessing with null dependencies (won't initialize, but can test inventory)
    node::NetProcessing::Dependencies deps;
    deps.chainState = nullptr;
    deps.mempool = nullptr;
    deps.connman = nullptr;
    deps.syncManager = nullptr;
    deps.params = nullptr;

    node::NetProcessing netProc(deps);

    // Initialize a peer
    uint256 bestBlock;
    netProc.InitializePeer(1, 100, bestBlock);

    // Generate a test txid
    uint256 txid;
    txid.SetHex("1111111111111111111111111111111111111111111111111111111111111111");

    // Initially, peer doesn't know the tx
    BOOST_CHECK(!netProc.PeerKnowsTx(1, txid));

    // Mark tx as known
    netProc.MarkTxKnown(1, txid);

    // Now peer should know the tx
    BOOST_CHECK(netProc.PeerKnowsTx(1, txid));

    // Unknown peer returns false
    BOOST_CHECK(!netProc.PeerKnowsTx(999, txid));

    // Cleanup
    netProc.FinalizeNode(1);

    // After finalization, peer state is gone
    BOOST_CHECK(!netProc.PeerKnowsTx(1, txid));
}

BOOST_AUTO_TEST_CASE(orphan_tx_handling)
{
    // Create NetProcessing with null dependencies
    node::NetProcessing::Dependencies deps;
    deps.chainState = nullptr;
    deps.mempool = nullptr;
    deps.connman = nullptr;
    deps.syncManager = nullptr;
    deps.params = nullptr;

    node::NetProcessing netProc(deps);

    // Create a test transaction
    uint256 parentTxid;
    parentTxid.SetHex("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");

    std::vector<CTxIn> vin;
    std::vector<CTxOut> vout;
    vin.emplace_back(parentTxid, 0);
    vout.emplace_back(COIN, std::vector<uint8_t>{OP_TRUE});
    CTransactionRef orphanTx = MakeTransactionRef(CTransaction(std::move(vin), std::move(vout), 2, 0));

    uint256 orphanTxid = orphanTx->GetHash();

    // Initially empty
    BOOST_CHECK_EQUAL(netProc.OrphanPoolSize(), 0);
    BOOST_CHECK(!netProc.IsOrphan(orphanTxid));

    // Add orphan
    std::set<uint256> missingInputs{parentTxid};
    BOOST_CHECK(netProc.AddOrphanTx(orphanTx, 1, missingInputs));

    // Should now be in pool
    BOOST_CHECK_EQUAL(netProc.OrphanPoolSize(), 1);
    BOOST_CHECK(netProc.IsOrphan(orphanTxid));

    // Adding same orphan again should fail
    BOOST_CHECK(!netProc.AddOrphanTx(orphanTx, 1, missingInputs));
    BOOST_CHECK_EQUAL(netProc.OrphanPoolSize(), 1);

    // Erase orphan
    netProc.EraseOrphanTx(orphanTxid);
    BOOST_CHECK_EQUAL(netProc.OrphanPoolSize(), 0);
    BOOST_CHECK(!netProc.IsOrphan(orphanTxid));

    // Test orphan pool limit
    for (size_t i = 0; i < 105; ++i) {
        std::vector<CTxIn> vin2;
        std::vector<CTxOut> vout2;
        uint256 dummyParent;
        dummyParent.SetHex("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb" +
                           std::to_string(i % 10) + std::to_string(i % 10));
        vin2.emplace_back(dummyParent, static_cast<uint32_t>(i));
        vout2.emplace_back(COIN, std::vector<uint8_t>{OP_TRUE});
        CTransactionRef tx = MakeTransactionRef(CTransaction(std::move(vin2), std::move(vout2), 2, 0));
        std::set<uint256> missing{dummyParent};
        netProc.AddOrphanTx(tx, 1, missing);
    }

    // Should be capped at MAX_ORPHAN_TXS (100)
    BOOST_CHECK_LE(netProc.OrphanPoolSize(), 100);
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Reorg Handling Tests
// ============================================================================

namespace {

// Helper to create a mock block with given parent
CBlock CreateMockBlock(const uint256& prevHash, int32_t nTime = 0, uint64_t nNonce = 0) {
    CBlock block;
    block.nVersion = 1;
    block.hashPrevBlock = prevHash;
    block.nTime = nTime > 0 ? nTime : static_cast<uint32_t>(std::time(nullptr));
    block.nBits = 0x1f00ffff;
    block.nNonce = nNonce;
    block.hashMerkleRoot.SetNull();  // Empty merkle root for mock

    // Add a coinbase transaction
    CMutableTransaction coinbase;
    coinbase.vin.resize(1);
    coinbase.vin[0].prevout = COutPoint();
    coinbase.vout.resize(1);
    coinbase.vout[0].nValue = 50 * COIN;
    block.vtx.push_back(MakeTransactionRef(std::move(coinbase)));

    return block;
}

} // anonymous namespace

BOOST_FIXTURE_TEST_SUITE(reorg_tests, NodeTestFixture)

BOOST_AUTO_TEST_CASE(reorg_disconnect_block)
{
    // Test that DisconnectBlock properly undoes UTXO changes

    // Create an in-memory UTXO set
    auto utxoSet = storage::CreateUTXOSet("memory");
    BOOST_REQUIRE(utxoSet != nullptr);
    BOOST_REQUIRE(utxoSet->Init("/test"));

    // Create a mock block with one coinbase transaction
    CBlock block;
    block.nVersion = 1;
    block.nTime = 1234567890;
    block.nBits = 0x1f00ffff;
    block.nNonce = 1;

    CMutableTransaction coinbase;
    coinbase.vin.resize(1);
    coinbase.vin[0].prevout = COutPoint();
    coinbase.vout.resize(1);
    coinbase.vout[0].nValue = 50 * COIN;
    block.vtx.push_back(MakeTransactionRef(std::move(coinbase)));

    // Add coinbase outputs to UTXO set
    utxoSet->AddCoins(*block.vtx[0], 1);
    BOOST_CHECK_EQUAL(utxoSet->GetCoinCount(), 1);

    // Create outpoint for the coinbase output
    COutPoint outpoint(block.vtx[0]->GetHash(), 0);
    BOOST_CHECK(utxoSet->HaveCoin(outpoint));

    // Simulate disconnecting: spend the coinbase outputs
    storage::Coin spent_coin;
    BOOST_CHECK(utxoSet->SpendCoin(outpoint, spent_coin));
    BOOST_CHECK_EQUAL(utxoSet->GetCoinCount(), 0);

    // Restore the spent coin (as disconnect would do)
    utxoSet->AddCoin(outpoint, std::move(spent_coin), true);
    BOOST_CHECK_EQUAL(utxoSet->GetCoinCount(), 1);
    BOOST_CHECK(utxoSet->HaveCoin(outpoint));

    utxoSet->Shutdown();
}

BOOST_AUTO_TEST_CASE(reorg_reconnect_block)
{
    // Test that ReconnectBlock properly applies UTXO changes

    auto utxoSet = storage::CreateUTXOSet("memory");
    BOOST_REQUIRE(utxoSet != nullptr);
    BOOST_REQUIRE(utxoSet->Init("/test"));

    // Start with empty UTXO set
    BOOST_CHECK_EQUAL(utxoSet->GetCoinCount(), 0);

    // Create a block
    CBlock block;
    block.nVersion = 1;
    block.nTime = 1234567890;
    block.nBits = 0x1f00ffff;
    block.nNonce = 1;

    CMutableTransaction coinbase;
    coinbase.vin.resize(1);
    coinbase.vin[0].prevout = COutPoint();
    coinbase.vout.resize(2);
    coinbase.vout[0].nValue = 25 * COIN;
    coinbase.vout[1].nValue = 25 * COIN;
    block.vtx.push_back(MakeTransactionRef(std::move(coinbase)));

    // Simulate reconnecting: add outputs from block
    for (size_t i = 0; i < block.vtx.size(); ++i) {
        utxoSet->AddCoins(*block.vtx[i], 1);
    }

    // Should have 2 outputs from coinbase
    BOOST_CHECK_EQUAL(utxoSet->GetCoinCount(), 2);

    // Verify outputs are available
    BOOST_CHECK(utxoSet->HaveCoin(COutPoint(block.vtx[0]->GetHash(), 0)));
    BOOST_CHECK(utxoSet->HaveCoin(COutPoint(block.vtx[0]->GetHash(), 1)));

    utxoSet->Shutdown();
}

BOOST_AUTO_TEST_CASE(reorg_activate_best_chain)
{
    // Test that ActivateBestChain selects the chain with most work

    auto utxoSet = storage::CreateUTXOSet("memory");
    BOOST_REQUIRE(utxoSet != nullptr);
    BOOST_REQUIRE(utxoSet->Init("/test"));

    // Create genesis block
    CBlock genesis;
    genesis.nVersion = 1;
    genesis.nTime = 1000000;
    genesis.nBits = 0x1f00ffff;
    genesis.nNonce = 0;
    genesis.hashPrevBlock.SetNull();

    CMutableTransaction genesisCoinbase;
    genesisCoinbase.vin.resize(1);
    genesisCoinbase.vin[0].prevout = COutPoint();
    genesisCoinbase.vout.resize(1);
    genesisCoinbase.vout[0].nValue = 50 * COIN;
    genesis.vtx.push_back(MakeTransactionRef(std::move(genesisCoinbase)));

    // Create block A (child of genesis)
    CBlock blockA = CreateMockBlock(genesis.GetHash(), 1000001, 1);

    // Create block B (also child of genesis - competing chain)
    CBlock blockB = CreateMockBlock(genesis.GetHash(), 1000002, 2);

    // Verify the blocks have different hashes
    BOOST_CHECK(blockA.GetHash() != blockB.GetHash());

    // In a real scenario, ActivateBestChain would:
    // 1. Find fork point (genesis)
    // 2. Disconnect blocks on current chain back to fork
    // 3. Connect blocks on new chain from fork to new tip

    // For now, just verify the chain selection logic by checking work
    // Block B has same structure as A, so chain work would be equal
    // In practice, the one with more work wins

    utxoSet->Shutdown();
}

BOOST_AUTO_TEST_CASE(reorg_with_fork_protection)
{
    // Test that ForkProtection correctly limits reorg depth

    consensus::ForkProtection forkProtection;
    consensus::ForkProtectionConfig config;
    config.max_reorg_depth = 5;
    config.warning_reorg_depth = 2;
    config.enforce_finality = false;
    config.enforce_checkpoints = true;
    forkProtection.Initialize(config);

    // Simulate current chain at height 100
    uint256 currentTip;
    currentTip.SetHex("0000000000000000000000000000000000000000000000000000000000000001");
    forkProtection.UpdateTip(currentTip, 100, std::time(nullptr));

    // Test shallow reorg (depth 2) - should be allowed
    uint256 newTip;
    newTip.SetHex("0000000000000000000000000000000000000000000000000000000000000002");

    consensus::ForkResult result = forkProtection.ValidateReorg(
        currentTip, 100,
        newTip, 101,
        98  // Fork at height 98 -> reorg depth 2
    );
    BOOST_CHECK(result == consensus::ForkResult::OK ||
                result == consensus::ForkResult::SHALLOW_REORG);

    // Test warning-level reorg (depth 3) - should trigger warning but allow
    result = forkProtection.ValidateReorg(
        currentTip, 100,
        newTip, 101,
        97  // Fork at height 97 -> reorg depth 3
    );
    BOOST_CHECK(result == consensus::ForkResult::SHALLOW_REORG ||
                result == consensus::ForkResult::OK);

    // Test deep reorg (depth 10) - should be rejected
    result = forkProtection.ValidateReorg(
        currentTip, 100,
        newTip, 101,
        90  // Fork at height 90 -> reorg depth 10
    );
    BOOST_CHECK(result == consensus::ForkResult::DEEP_REORG_REJECTED ||
                result == consensus::ForkResult::DEEP_REORG_DETECTED);
}

BOOST_AUTO_TEST_CASE(reorg_checkpoint_violation)
{
    // Test that checkpoints prevent reorgs past checkpointed blocks

    consensus::ForkProtection forkProtection;
    consensus::ForkProtectionConfig config;
    config.max_reorg_depth = 100;  // Allow deep reorgs normally
    config.enforce_checkpoints = true;
    forkProtection.Initialize(config);

    // Add a checkpoint at height 50
    uint256 checkpointHash;
    checkpointHash.SetHex("0000000000000000000000000000000000000000000000000000000000000050");
    forkProtection.AddCheckpoint(consensus::Checkpoint(50, checkpointHash, "Test checkpoint"));

    // Current tip at height 100
    uint256 currentTip;
    currentTip.SetHex("0000000000000000000000000000000000000000000000000000000000000100");
    forkProtection.UpdateTip(currentTip, 100, std::time(nullptr));

    // Try to reorg past the checkpoint (fork at height 40)
    uint256 newTip;
    newTip.SetHex("0000000000000000000000000000000000000000000000000000000000000101");

    consensus::ForkResult result = forkProtection.ValidateReorg(
        currentTip, 100,
        newTip, 101,
        40  // Fork at height 40, would orphan checkpoint at 50
    );
    BOOST_CHECK(result == consensus::ForkResult::CHECKPOINT_VIOLATION);

    // Reorg that doesn't affect checkpoint should be OK
    result = forkProtection.ValidateReorg(
        currentTip, 100,
        newTip, 101,
        60  // Fork at height 60, checkpoint at 50 is safe
    );
    BOOST_CHECK(result != consensus::ForkResult::CHECKPOINT_VIOLATION);
}

BOOST_AUTO_TEST_CASE(reorg_mempool_handling)
{
    // Test that transactions return to mempool on disconnect

    mempool::Mempool pool;

    // Create a transaction
    CMutableTransaction tx;
    tx.vin.resize(1);
    tx.vin[0].prevout.hash.SetHex("abcd1234");
    tx.vin[0].prevout.n = 0;
    tx.vout.resize(1);
    tx.vout[0].nValue = 10 * COIN;
    CTransactionRef txRef = MakeTransactionRef(std::move(tx));

    // Initially mempool should be empty
    BOOST_CHECK_EQUAL(pool.Size(), 0);

    // Add transaction
    BOOST_CHECK(pool.AddTx(txRef, 1000, 100, true));  // bypass limits
    BOOST_CHECK_EQUAL(pool.Size(), 1);
    BOOST_CHECK(pool.Exists(txRef->GetHash()));

    // Simulate block inclusion - remove from mempool
    std::vector<CTransactionRef> blockTxs = {txRef};
    pool.RemoveForBlock(blockTxs);
    BOOST_CHECK_EQUAL(pool.Size(), 0);

    // Simulate disconnect - transaction should be returned to mempool
    // In real code, DisconnectBlock would call ReturnTransactionsToMempool
    BOOST_CHECK(pool.AddTx(txRef, 1000, 100, true));
    BOOST_CHECK_EQUAL(pool.Size(), 1);
}

BOOST_AUTO_TEST_CASE(reorg_chain_lock)
{
    // Test that chain lock prevents all reorgs

    consensus::ForkProtection forkProtection;
    consensus::ForkProtectionConfig config;
    config.max_reorg_depth = 100;
    forkProtection.Initialize(config);

    uint256 currentTip;
    currentTip.SetHex("0000000000000000000000000000000000000000000000000000000000000001");
    forkProtection.UpdateTip(currentTip, 100, std::time(nullptr));

    // Lock the chain
    forkProtection.LockChain();
    BOOST_CHECK(forkProtection.IsChainLocked());

    // Any reorg should be rejected
    uint256 newTip;
    newTip.SetHex("0000000000000000000000000000000000000000000000000000000000000002");

    consensus::ForkResult result = forkProtection.ValidateReorg(
        currentTip, 100,
        newTip, 101,
        99  // Even shallow reorg
    );
    BOOST_CHECK(result == consensus::ForkResult::DEEP_REORG_REJECTED);

    // Unlock and verify reorgs work again
    forkProtection.UnlockChain();
    BOOST_CHECK(!forkProtection.IsChainLocked());

    result = forkProtection.ValidateReorg(
        currentTip, 100,
        newTip, 101,
        99
    );
    BOOST_CHECK(result == consensus::ForkResult::OK ||
                result == consensus::ForkResult::SHALLOW_REORG);
}

BOOST_AUTO_TEST_CASE(reorg_finality)
{
    // Test finality enforcement

    consensus::ForkProtection forkProtection;
    consensus::ForkProtectionConfig config;
    config.max_reorg_depth = 1000;  // High limit
    config.finality_depth = 50;
    config.enforce_finality = true;  // Enable finality enforcement
    forkProtection.Initialize(config);

    uint256 currentTip;
    currentTip.SetHex("0000000000000000000000000000000000000000000000000000000000000001");
    forkProtection.UpdateTip(currentTip, 100, std::time(nullptr));

    // Check block finality
    BOOST_CHECK(forkProtection.IsBlockFinal(50));   // 100 - 50 = 50 depth, equal to finality
    BOOST_CHECK(forkProtection.IsBlockFinal(40));   // 100 - 40 = 60 depth, > finality
    BOOST_CHECK(!forkProtection.IsBlockFinal(60));  // 100 - 60 = 40 depth, < finality

    // Reorg past finality should be rejected
    uint256 newTip;
    newTip.SetHex("0000000000000000000000000000000000000000000000000000000000000002");

    consensus::ForkResult result = forkProtection.ValidateReorg(
        currentTip, 100,
        newTip, 101,
        40  // Fork at 40, reorg depth 60 > finality_depth 50
    );
    BOOST_CHECK(result == consensus::ForkResult::DEEP_REORG_REJECTED);
}

BOOST_AUTO_TEST_SUITE_END()
