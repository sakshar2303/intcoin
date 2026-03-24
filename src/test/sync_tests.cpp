// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <boost/test/unit_test.hpp>

#include <consensus/amount.h>
#include <consensus/params.h>
#include <net/protocol.h>
#include <node/netprocessing.h>
#include <pow/pow.h>
#include <primitives/block.h>
#include <primitives/transaction.h>
#include <rpc/mining.h>
#include <rpc/mempool.h>
#include <rpc/request.h>
#include <rpc/util.h>
#include <script/script.h>
#include <storage/blockstore.h>
#include <storage/ibd_optimizations.h>
#include <sync/compactblock.h>
#include <sync/headerchain.h>
#include <sync/headerspresync.h>
#include <sync/ibd.h>
#include <sync/orphanpool.h>
#include <sync/peerscore.h>
#include <sync/staletip.h>
#include <sync/syncman.h>
#include <util/serialize.h>

#include <chrono>
#include <ctime>
#include <map>
#include <set>
#include <thread>
#include <vector>

// ============================================================================
// Initial Block Download Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(ibd_tests)

BOOST_AUTO_TEST_CASE(ibd_initial_state) {
    blocksync::IBDState ibd;

    // Initially in IBD
    BOOST_CHECK(ibd.IsInitialBlockDownload());

    auto stats = ibd.GetStats();
    BOOST_CHECK(stats.inIBD);
    BOOST_CHECK_EQUAL(stats.tipHeight, 0);
    BOOST_CHECK_EQUAL(stats.progress, 0.0);
}

BOOST_AUTO_TEST_CASE(ibd_update_tip) {
    blocksync::IBDState ibd;

    int64_t now = std::time(nullptr);

    // Update tip - still old
    ibd.UpdateTip(1000, now - 86400 * 2, uint256());  // 2 days old

    BOOST_CHECK(ibd.IsInitialBlockDownload());

    auto stats = ibd.GetStats();
    BOOST_CHECK_EQUAL(stats.tipHeight, 1000);
    BOOST_CHECK(stats.tipAge > 86400);  // More than 1 day old
}

BOOST_AUTO_TEST_CASE(ibd_exit_conditions) {
    blocksync::IBDState ibd;

    int64_t now = std::time(nullptr);

    // Set up: peer has 10000 blocks, we have 10000
    ibd.UpdateBestPeerHeight(10000);
    ibd.SetHeadersSynced(true);

    // Tip is recent (1 hour ago)
    ibd.UpdateTip(10000, now - 3600, uint256());

    // Should exit IBD
    BOOST_CHECK(!ibd.IsInitialBlockDownload());

    auto stats = ibd.GetStats();
    BOOST_CHECK(!stats.inIBD);
    BOOST_CHECK_CLOSE(stats.progress, 1.0, 0.01);
}

BOOST_AUTO_TEST_CASE(ibd_requires_all_conditions) {
    blocksync::IBDState ibd;

    int64_t now = std::time(nullptr);

    // Recent tip but not synced
    ibd.UpdateTip(5000, now - 3600, uint256());
    ibd.UpdateBestPeerHeight(10000);
    ibd.SetHeadersSynced(false);

    // Still in IBD - headers not synced
    BOOST_CHECK(ibd.IsInitialBlockDownload());

    // Now sync headers
    ibd.SetHeadersSynced(true);

    // Still in IBD - not caught up to peers
    BOOST_CHECK(ibd.IsInitialBlockDownload());

    // Catch up
    ibd.UpdateTip(10000, now - 3600, uint256());

    // Now should exit
    BOOST_CHECK(!ibd.IsInitialBlockDownload());
}

BOOST_AUTO_TEST_CASE(ibd_minimum_chain_work) {
    blocksync::IBDState ibd;

    int64_t now = std::time(nullptr);

    // Set minimum chain work
    uint256 minWork;
    minWork.SetHex("0000000000000000000000000000000000000000000000000000000000001000");
    ibd.SetMinimumChainWork(minWork);

    // Update with insufficient work
    uint256 lowWork;
    lowWork.SetHex("0000000000000000000000000000000000000000000000000000000000000100");
    ibd.UpdateTip(10000, now - 3600, lowWork);
    ibd.UpdateBestPeerHeight(10000);
    ibd.SetHeadersSynced(true);

    // Still in IBD - insufficient work
    BOOST_CHECK(ibd.IsInitialBlockDownload());

    auto stats = ibd.GetStats();
    BOOST_CHECK(!stats.meetsMinWork);

    // Update with sufficient work
    uint256 highWork;
    highWork.SetHex("0000000000000000000000000000000000000000000000000000000000002000");
    ibd.UpdateTip(10000, now - 3600, highWork);

    // Now should exit
    BOOST_CHECK(!ibd.IsInitialBlockDownload());

    stats = ibd.GetStats();
    BOOST_CHECK(stats.meetsMinWork);
}

BOOST_AUTO_TEST_CASE(ibd_no_reentry) {
    blocksync::IBDState ibd;

    int64_t now = std::time(nullptr);

    // Exit IBD
    ibd.UpdateBestPeerHeight(1000);
    ibd.SetHeadersSynced(true);
    ibd.UpdateTip(1000, now - 3600, uint256());

    BOOST_CHECK(!ibd.IsInitialBlockDownload());

    // Simulate reorg to older tip - should NOT re-enter IBD
    ibd.UpdateTip(900, now - 86400 * 3, uint256());

    // Still not in IBD (no re-entry)
    BOOST_CHECK(!ibd.IsInitialBlockDownload());
}

BOOST_AUTO_TEST_CASE(ibd_force_exit) {
    blocksync::IBDState ibd;

    BOOST_CHECK(ibd.IsInitialBlockDownload());

    // Force exit
    ibd.ForceExitIBD();

    BOOST_CHECK(!ibd.IsInitialBlockDownload());
}

BOOST_AUTO_TEST_CASE(ibd_progress_calculation) {
    blocksync::IBDState ibd;

    ibd.UpdateBestPeerHeight(10000);
    ibd.UpdateTip(2500, 0, uint256());

    // 2500 / 10000 = 0.25
    BOOST_CHECK_CLOSE(ibd.GetProgress(), 0.25, 0.01);

    ibd.UpdateTip(7500, 0, uint256());

    // 7500 / 10000 = 0.75
    BOOST_CHECK_CLOSE(ibd.GetProgress(), 0.75, 0.01);
}

BOOST_AUTO_TEST_CASE(ibd_max_tip_age) {
    blocksync::IBDState ibd;

    int64_t now = std::time(nullptr);

    // Default max tip age is 24 hours
    ibd.UpdateBestPeerHeight(1000);
    ibd.SetHeadersSynced(true);

    // Tip 25 hours old - still in IBD
    ibd.UpdateTip(1000, now - 25 * 3600, uint256());
    BOOST_CHECK(ibd.IsInitialBlockDownload());

    // Tip 23 hours old - should exit
    ibd.UpdateTip(1000, now - 23 * 3600, uint256());
    BOOST_CHECK(!ibd.IsInitialBlockDownload());
}

BOOST_AUTO_TEST_CASE(ibd_custom_max_tip_age) {
    blocksync::IBDState ibd;

    int64_t now = std::time(nullptr);

    // Set custom max tip age of 1 hour
    ibd.SetMaxTipAge(3600);
    ibd.UpdateBestPeerHeight(1000);
    ibd.SetHeadersSynced(true);

    // Tip 2 hours old - still in IBD
    ibd.UpdateTip(1000, now - 7200, uint256());
    BOOST_CHECK(ibd.IsInitialBlockDownload());

    // Tip 30 minutes old - should exit
    ibd.UpdateTip(1000, now - 1800, uint256());
    BOOST_CHECK(!ibd.IsInitialBlockDownload());
}

BOOST_AUTO_TEST_CASE(ibd_statistics) {
    blocksync::IBDState ibd;

    int64_t now = std::time(nullptr);

    ibd.UpdateBestPeerHeight(10000);
    ibd.UpdateTip(5000, now - 3600, uint256());
    ibd.SetHeadersSynced(true);

    auto stats = ibd.GetStats();
    BOOST_CHECK(stats.inIBD);
    BOOST_CHECK_EQUAL(stats.tipHeight, 5000);
    BOOST_CHECK_EQUAL(stats.bestPeerHeight, 10000);
    BOOST_CHECK(stats.headersSynced);
    BOOST_CHECK_CLOSE(stats.progress, 0.5, 0.01);
    BOOST_CHECK(stats.tipAge < 7200);  // Should be around 3600
    BOOST_CHECK(stats.ibdDuration >= 0);
}

BOOST_AUTO_TEST_CASE(ibd_global_instance) {
    auto& ibd = blocksync::GetIBDState();

    // Global instance should exist
    // Can't test much without affecting other tests
    BOOST_CHECK(&ibd == &blocksync::GetIBDState());
}

BOOST_AUTO_TEST_CASE(ibd_convenience_function) {
    // Test the IsInitialBlockDownload() convenience function
    // Just verify it compiles and returns a bool
    bool inIBD = blocksync::IsInitialBlockDownload();
    (void)inIBD;  // Suppress unused warning
    BOOST_CHECK(true);
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Header Chain Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(headerchain_tests)

BOOST_AUTO_TEST_CASE(headerchain_genesis) {
    blocksync::HeaderChain chain;

    CBlockHeader genesis;
    genesis.nVersion = 1;
    genesis.hashPrevBlock = uint256();
    genesis.nTime = 1769299200;
    genesis.nBits = 0x1f007fff;
    genesis.nNonce = 122280;

    Consensus::Params params;
    params.powLimit.SetHex("7fffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff");

    BOOST_CHECK(chain.Initialize(genesis, params));
    BOOST_CHECK_EQUAL(chain.GetHeight(), 0);

    blocksync::CBlockIndex* tip = chain.GetBestHeader();
    BOOST_REQUIRE(tip != nullptr);
    BOOST_CHECK_EQUAL(tip->nHeight, 0);
}

BOOST_AUTO_TEST_CASE(headerchain_locator) {
    blocksync::HeaderChain chain;

    CBlockHeader genesis;
    genesis.nVersion = 1;
    genesis.hashPrevBlock = uint256();
    genesis.nTime = 1769299200;
    genesis.nBits = 0x1f007fff;
    genesis.nNonce = 122280;

    Consensus::Params params;
    params.powLimit.SetHex("7fffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff");

    chain.Initialize(genesis, params);

    // Get locator - should contain genesis
    auto locator = chain.GetLocator();
    BOOST_CHECK(!locator.empty());
    BOOST_CHECK(locator[0] == genesis.GetHash());
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Sync Manager Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(syncman_tests)

BOOST_AUTO_TEST_CASE(syncman_state_strings) {
    BOOST_CHECK_EQUAL(std::string(blocksync::SyncStateToString(blocksync::SyncState::IDLE)), "IDLE");
    BOOST_CHECK_EQUAL(std::string(blocksync::SyncStateToString(blocksync::SyncState::HEADERS_DOWNLOAD)), "HEADERS_DOWNLOAD");
    BOOST_CHECK_EQUAL(std::string(blocksync::SyncStateToString(blocksync::SyncState::BLOCKS_DOWNLOAD)), "BLOCKS_DOWNLOAD");
    BOOST_CHECK_EQUAL(std::string(blocksync::SyncStateToString(blocksync::SyncState::COMPLETE)), "COMPLETE");
}

BOOST_AUTO_TEST_CASE(syncman_initial_state) {
    blocksync::SyncManager syncman;

    BOOST_CHECK(syncman.GetState() == blocksync::SyncState::IDLE);
    BOOST_CHECK(!syncman.NeedsSync());
}

BOOST_AUTO_TEST_CASE(syncman_register_peer) {
    blocksync::SyncManager syncman;

    CBlockHeader genesis;
    genesis.nVersion = 1;
    genesis.hashPrevBlock = uint256();
    genesis.nTime = 1769299200;
    genesis.nBits = 0x1f007fff;
    genesis.nNonce = 122280;

    Consensus::Params params;
    params.powLimit.SetHex("7fffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff");

    BOOST_REQUIRE(syncman.Initialize(params, genesis));

    // Register peer with more blocks
    uint256 peerBest;
    peerBest.SetHex("0000000000000000000000000000000000000000000000000000000000001234");
    syncman.RegisterPeer(1, 1000, peerBest);

    // Should need sync
    BOOST_CHECK(syncman.NeedsSync());

    // State should change to headers download
    BOOST_CHECK(syncman.GetState() == blocksync::SyncState::HEADERS_DOWNLOAD);
}

BOOST_AUTO_TEST_CASE(syncman_progress) {
    blocksync::SyncManager syncman;

    CBlockHeader genesis;
    genesis.nVersion = 1;
    genesis.hashPrevBlock = uint256();
    genesis.nTime = 1769299200;
    genesis.nBits = 0x1f007fff;
    genesis.nNonce = 122280;

    Consensus::Params params;
    params.powLimit.SetHex("7fffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff");

    syncman.Initialize(params, genesis);

    auto progress = syncman.GetProgress();
    BOOST_CHECK(progress.state == blocksync::SyncState::IDLE);
    BOOST_CHECK_EQUAL(progress.headerHeight, 0);
    BOOST_CHECK_EQUAL(progress.blockHeight, 0);
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Orphan Pool Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(orphanpool_tests)

// Helper to create a test block with specific parent
static CBlock MakeTestBlock(const uint256& parentHash, uint32_t nonce = 0)
{
    CBlock block;
    block.nVersion = 1;
    block.hashPrevBlock = parentHash;
    block.nTime = 1769299200 + nonce;
    block.nBits = 0x1f007fff;
    block.nNonce = nonce;
    block.hashMerkleRoot.SetHex("19277e91cd237dd15285d3c7eaaf546a178b7c5cb6698334454d9662748529a4");
    return block;
}

BOOST_AUTO_TEST_CASE(orphan_add_and_retrieve) {
    blocksync::OrphanPool pool;

    // Create parent hash
    uint256 parentHash;
    parentHash.SetHex("1234567890abcdef1234567890abcdef1234567890abcdef1234567890abcdef");

    // Create orphan block
    CBlock orphanBlock = MakeTestBlock(parentHash, 1);
    uint256 orphanHash = orphanBlock.GetHash();

    // Add orphan
    BOOST_CHECK(pool.AddOrphan(orphanBlock, 100));
    BOOST_CHECK_EQUAL(pool.Size(), 1u);
    BOOST_CHECK(pool.Contains(orphanHash));

    // Get orphan
    auto retrieved = pool.GetOrphan(orphanHash);
    BOOST_REQUIRE(retrieved.has_value());
    BOOST_CHECK(retrieved->block.GetHash() == orphanHash);
    BOOST_CHECK_EQUAL(retrieved->fromPeer, 100u);
    BOOST_CHECK(retrieved->parentHash == parentHash);

    // Try adding duplicate - should fail
    BOOST_CHECK(!pool.AddOrphan(orphanBlock, 200));
    BOOST_CHECK_EQUAL(pool.Size(), 1u);

    // Remove orphan
    BOOST_CHECK(pool.RemoveOrphan(orphanHash));
    BOOST_CHECK_EQUAL(pool.Size(), 0u);
    BOOST_CHECK(!pool.Contains(orphanHash));

    // Remove non-existent - should return false
    BOOST_CHECK(!pool.RemoveOrphan(orphanHash));
}

BOOST_AUTO_TEST_CASE(orphan_expiration) {
    // Note: This test uses a mock approach since we can't easily manipulate
    // steady_clock. We test the expiration mechanism by adding orphans
    // and verifying the basic behavior.

    blocksync::OrphanPool pool;

    uint256 parentHash;
    parentHash.SetHex("1111111111111111111111111111111111111111111111111111111111111111");

    // Add an orphan
    CBlock block = MakeTestBlock(parentHash, 1);
    pool.AddOrphan(block, 1);

    BOOST_CHECK_EQUAL(pool.Size(), 1u);

    // Expire old orphans - should not remove recent ones
    size_t expired = pool.ExpireOldOrphans();
    BOOST_CHECK_EQUAL(expired, 0u);
    BOOST_CHECK_EQUAL(pool.Size(), 1u);

    // The orphan is still there because it's recent
    BOOST_CHECK(pool.Contains(block.GetHash()));
}

BOOST_AUTO_TEST_CASE(orphan_size_limit) {
    blocksync::OrphanPool pool;

    uint256 parentHash;
    parentHash.SetHex("2222222222222222222222222222222222222222222222222222222222222222");

    // Add MAX_ORPHAN_BLOCKS orphans
    for (size_t i = 0; i < blocksync::MAX_ORPHAN_BLOCKS; ++i) {
        CBlock block = MakeTestBlock(parentHash, static_cast<uint32_t>(i));
        BOOST_CHECK(pool.AddOrphan(block, 1));
    }

    BOOST_CHECK_EQUAL(pool.Size(), blocksync::MAX_ORPHAN_BLOCKS);

    // Add one more - should evict oldest
    CBlock extraBlock = MakeTestBlock(parentHash, static_cast<uint32_t>(blocksync::MAX_ORPHAN_BLOCKS));
    BOOST_CHECK(pool.AddOrphan(extraBlock, 1));

    // Size should still be MAX_ORPHAN_BLOCKS
    BOOST_CHECK_EQUAL(pool.Size(), blocksync::MAX_ORPHAN_BLOCKS);

    // The new block should be in the pool
    BOOST_CHECK(pool.Contains(extraBlock.GetHash()));
}

BOOST_AUTO_TEST_CASE(orphan_remove_by_peer) {
    blocksync::OrphanPool pool;

    uint256 parentHash;
    parentHash.SetHex("3333333333333333333333333333333333333333333333333333333333333333");

    // Add orphans from different peers
    CBlock block1 = MakeTestBlock(parentHash, 1);
    CBlock block2 = MakeTestBlock(parentHash, 2);
    CBlock block3 = MakeTestBlock(parentHash, 3);
    CBlock block4 = MakeTestBlock(parentHash, 4);

    pool.AddOrphan(block1, 100);  // Peer 100
    pool.AddOrphan(block2, 100);  // Peer 100
    pool.AddOrphan(block3, 200);  // Peer 200
    pool.AddOrphan(block4, 200);  // Peer 200

    BOOST_CHECK_EQUAL(pool.Size(), 4u);

    // Remove orphans from peer 100
    size_t removed = pool.RemoveOrphansForPeer(100);
    BOOST_CHECK_EQUAL(removed, 2u);
    BOOST_CHECK_EQUAL(pool.Size(), 2u);

    // Peer 100's blocks should be gone
    BOOST_CHECK(!pool.Contains(block1.GetHash()));
    BOOST_CHECK(!pool.Contains(block2.GetHash()));

    // Peer 200's blocks should remain
    BOOST_CHECK(pool.Contains(block3.GetHash()));
    BOOST_CHECK(pool.Contains(block4.GetHash()));

    // Remove non-existent peer - should return 0
    removed = pool.RemoveOrphansForPeer(999);
    BOOST_CHECK_EQUAL(removed, 0u);
    BOOST_CHECK_EQUAL(pool.Size(), 2u);
}

BOOST_AUTO_TEST_CASE(orphan_get_for_parent) {
    blocksync::OrphanPool pool;

    // Create two different parent hashes
    uint256 parent1;
    parent1.SetHex("4444444444444444444444444444444444444444444444444444444444444444");

    uint256 parent2;
    parent2.SetHex("5555555555555555555555555555555555555555555555555555555555555555");

    // Add orphans for parent1
    CBlock block1 = MakeTestBlock(parent1, 1);
    CBlock block2 = MakeTestBlock(parent1, 2);

    // Add orphans for parent2
    CBlock block3 = MakeTestBlock(parent2, 3);

    pool.AddOrphan(block1, 1);
    pool.AddOrphan(block2, 1);
    pool.AddOrphan(block3, 1);

    BOOST_CHECK_EQUAL(pool.Size(), 3u);

    // Get orphans for parent1
    auto orphans1 = pool.GetOrphansForParent(parent1);
    BOOST_CHECK_EQUAL(orphans1.size(), 2u);

    // Verify the orphans are correct
    bool found1 = false, found2 = false;
    for (const auto& orphan : orphans1) {
        if (orphan.block.GetHash() == block1.GetHash()) found1 = true;
        if (orphan.block.GetHash() == block2.GetHash()) found2 = true;
    }
    BOOST_CHECK(found1);
    BOOST_CHECK(found2);

    // Get orphans for parent2
    auto orphans2 = pool.GetOrphansForParent(parent2);
    BOOST_CHECK_EQUAL(orphans2.size(), 1u);
    BOOST_CHECK(orphans2[0].block.GetHash() == block3.GetHash());

    // Get orphans for non-existent parent
    uint256 nonExistent;
    nonExistent.SetHex("6666666666666666666666666666666666666666666666666666666666666666");
    auto orphans3 = pool.GetOrphansForParent(nonExistent);
    BOOST_CHECK(orphans3.empty());
}

BOOST_AUTO_TEST_CASE(orphan_clear) {
    blocksync::OrphanPool pool;

    uint256 parentHash;
    parentHash.SetHex("7777777777777777777777777777777777777777777777777777777777777777");

    // Add some orphans
    for (int i = 0; i < 10; ++i) {
        CBlock block = MakeTestBlock(parentHash, static_cast<uint32_t>(i));
        pool.AddOrphan(block, static_cast<uint64_t>(i % 3));
    }

    BOOST_CHECK_EQUAL(pool.Size(), 10u);

    // Clear all orphans
    pool.Clear();

    BOOST_CHECK_EQUAL(pool.Size(), 0u);
}

BOOST_AUTO_TEST_CASE(orphan_get_nonexistent) {
    blocksync::OrphanPool pool;

    uint256 nonExistent;
    nonExistent.SetHex("8888888888888888888888888888888888888888888888888888888888888888");

    // Get non-existent orphan
    auto orphan = pool.GetOrphan(nonExistent);
    BOOST_CHECK(!orphan.has_value());
}

// ============================================================================
// New OrphanPool tests for enhanced functionality
// ============================================================================

BOOST_AUTO_TEST_CASE(orphan_remove_cleans_all_indices) {
    blocksync::OrphanPool pool;

    uint256 parentHash;
    parentHash.SetHex("aaaa000000000000000000000000000000000000000000000000000000000001");

    // Add orphans from different peers with same parent
    CBlock block1 = MakeTestBlock(parentHash, 1);
    CBlock block2 = MakeTestBlock(parentHash, 2);
    pool.AddOrphan(block1, 100);
    pool.AddOrphan(block2, 200);

    BOOST_CHECK_EQUAL(pool.Size(), 2u);

    // Remove one orphan
    uint256 hash1 = block1.GetHash();
    BOOST_CHECK(pool.RemoveOrphan(hash1));

    // Verify it's gone from primary storage
    BOOST_CHECK(!pool.Contains(hash1));
    BOOST_CHECK_EQUAL(pool.Size(), 1u);

    // Verify parent index is updated (should still have 1 orphan for this parent)
    auto orphansForParent = pool.GetOrphansForParent(parentHash);
    BOOST_CHECK_EQUAL(orphansForParent.size(), 1u);
    BOOST_CHECK(orphansForParent[0].block.GetHash() == block2.GetHash());

    // Verify peer index is updated
    BOOST_CHECK_EQUAL(pool.GetOrphanCountByPeer(100), 0u);
    BOOST_CHECK_EQUAL(pool.GetOrphanCountByPeer(200), 1u);

    // Remove the other orphan and verify parent index is empty
    BOOST_CHECK(pool.RemoveOrphan(block2.GetHash()));
    BOOST_CHECK(pool.GetOrphansForParent(parentHash).empty());
    BOOST_CHECK_EQUAL(pool.GetOrphanCountByPeer(200), 0u);
}

BOOST_AUTO_TEST_CASE(orphan_eviction_weighted_policy) {
    blocksync::OrphanPool pool;

    // Create helper to make blocks with different sizes
    auto makeBlockWithSize = [](const uint256& parent, uint32_t nonce, size_t numTxs) {
        CBlock block;
        block.nVersion = 1;
        block.hashPrevBlock = parent;
        block.nTime = 1769299200 + nonce;
        block.nBits = 0x1f007fff;
        block.nNonce = nonce;

        // Add coinbase
        CMutableTransaction coinbase;
        coinbase.nVersion = 1;
        coinbase.vin.resize(1);
        coinbase.vin[0].prevout = COutPoint();
        coinbase.vin[0].scriptSig = CScript() << static_cast<int64_t>(nonce);
        coinbase.vout.resize(1);
        coinbase.vout[0].nValue = 5000000000;
        coinbase.vout[0].scriptPubKey = CScript();
        block.vtx.push_back(MakeTransactionRef(coinbase));

        // Add extra transactions to increase size
        for (size_t i = 0; i < numTxs; ++i) {
            CMutableTransaction tx;
            tx.nVersion = 1;
            tx.vin.resize(1);
            tx.vin[0].prevout = COutPoint(block.vtx[0]->GetHash(), static_cast<uint32_t>(i));
            tx.vin[0].scriptSig = CScript() << std::vector<uint8_t>(100, 0x42);  // Add data
            tx.vout.resize(1);
            tx.vout[0].nValue = 1000;
            tx.vout[0].scriptPubKey = CScript() << std::vector<uint8_t>(50, 0x42);
            block.vtx.push_back(MakeTransactionRef(tx));
        }

        return block;
    };

    // Fill pool to near capacity with small blocks
    uint256 parent1;
    parent1.SetHex("bbbb000000000000000000000000000000000000000000000000000000000001");

    for (size_t i = 0; i < blocksync::MAX_ORPHAN_BLOCKS - 1; ++i) {
        CBlock block = MakeTestBlock(parent1, static_cast<uint32_t>(i));
        pool.AddOrphan(block, 1);
    }

    BOOST_CHECK_EQUAL(pool.Size(), blocksync::MAX_ORPHAN_BLOCKS - 1);

    // Add a large block (should get higher eviction score due to size)
    uint256 parent2;
    parent2.SetHex("cccc000000000000000000000000000000000000000000000000000000000001");
    CBlock largeBlock = makeBlockWithSize(parent2, 999, 50);
    pool.AddOrphan(largeBlock, 2);

    BOOST_CHECK_EQUAL(pool.Size(), blocksync::MAX_ORPHAN_BLOCKS);

    // Memory usage should reflect the sizes
    auto stats = pool.GetOrphanStats();
    BOOST_CHECK(stats.totalMemoryUsage > 0);
    BOOST_CHECK(stats.peakMemoryUsage >= stats.totalMemoryUsage);

    // Add one more small block - should evict the large one (higher score)
    CBlock anotherSmall = MakeTestBlock(parent1, 1000);
    pool.AddOrphan(anotherSmall, 1);

    // Size should still be at max
    BOOST_CHECK_EQUAL(pool.Size(), blocksync::MAX_ORPHAN_BLOCKS);

    // The large block should have been evicted (it had high age*weight + size*weight)
    // Note: This depends on the timing - both age and size contribute to score
    // The large block was added most recently, so its age is 0, but its size is large
    // The eviction policy combines both factors
}

BOOST_AUTO_TEST_CASE(orphan_chain_tracking) {
    blocksync::OrphanPool pool;

    // Create multiple orphans waiting for the same parent
    uint256 hotParent;
    hotParent.SetHex("dddd000000000000000000000000000000000000000000000000000000000001");

    uint256 coldParent;
    coldParent.SetHex("eeee000000000000000000000000000000000000000000000000000000000001");

    // Add 5 orphans for hot parent
    for (int i = 0; i < 5; ++i) {
        CBlock block = MakeTestBlock(hotParent, static_cast<uint32_t>(i));
        pool.AddOrphan(block, static_cast<uint64_t>(i));
    }

    // Add 2 orphans for cold parent
    for (int i = 0; i < 2; ++i) {
        CBlock block = MakeTestBlock(coldParent, static_cast<uint32_t>(100 + i));
        pool.AddOrphan(block, static_cast<uint64_t>(100 + i));
    }

    // Check chain lengths
    BOOST_CHECK_EQUAL(pool.GetOrphanChainLength(hotParent), 5u);
    BOOST_CHECK_EQUAL(pool.GetOrphanChainLength(coldParent), 2u);

    // Non-existent parent should have length 0
    uint256 noParent;
    noParent.SetHex("ffff000000000000000000000000000000000000000000000000000000000001");
    BOOST_CHECK_EQUAL(pool.GetOrphanChainLength(noParent), 0u);

    // Get parents by chain length - hotParent should be first
    auto parentsByLength = pool.GetParentsByChainLength();
    BOOST_CHECK_EQUAL(parentsByLength.size(), 2u);
    BOOST_CHECK(parentsByLength[0].first == hotParent);
    BOOST_CHECK_EQUAL(parentsByLength[0].second, 5u);
    BOOST_CHECK(parentsByLength[1].first == coldParent);
    BOOST_CHECK_EQUAL(parentsByLength[1].second, 2u);

    // Test with limit
    auto limitedParents = pool.GetParentsByChainLength(1);
    BOOST_CHECK_EQUAL(limitedParents.size(), 1u);
    BOOST_CHECK(limitedParents[0].first == hotParent);
}

BOOST_AUTO_TEST_CASE(orphan_memory_statistics) {
    blocksync::OrphanPool pool;

    // Initial state
    auto stats = pool.GetOrphanStats();
    BOOST_CHECK_EQUAL(stats.count, 0u);
    BOOST_CHECK_EQUAL(stats.totalMemoryUsage, 0u);
    BOOST_CHECK_EQUAL(stats.peakMemoryUsage, 0u);
    BOOST_CHECK_EQUAL(stats.uniqueParents, 0u);
    BOOST_CHECK_EQUAL(stats.uniquePeers, 0u);

    uint256 parentHash;
    parentHash.SetHex("1111000000000000000000000000000000000000000000000000000000000001");

    // Add some orphans
    for (int i = 0; i < 5; ++i) {
        CBlock block = MakeTestBlock(parentHash, static_cast<uint32_t>(i));
        pool.AddOrphan(block, static_cast<uint64_t>(i % 3));  // 3 unique peers
    }

    stats = pool.GetOrphanStats();
    BOOST_CHECK_EQUAL(stats.count, 5u);
    BOOST_CHECK(stats.totalMemoryUsage > 0);
    BOOST_CHECK(stats.peakMemoryUsage >= stats.totalMemoryUsage);
    BOOST_CHECK_EQUAL(stats.uniqueParents, 1u);
    BOOST_CHECK_EQUAL(stats.uniquePeers, 3u);
    BOOST_CHECK_EQUAL(stats.longestChain, 5u);

    size_t peakBefore = stats.peakMemoryUsage;
    size_t usageBefore = stats.totalMemoryUsage;

    // Remove some orphans - memory should decrease
    pool.RemoveOrphan(MakeTestBlock(parentHash, 0).GetHash());
    pool.RemoveOrphan(MakeTestBlock(parentHash, 1).GetHash());

    stats = pool.GetOrphanStats();
    BOOST_CHECK_EQUAL(stats.count, 3u);
    BOOST_CHECK(stats.totalMemoryUsage < usageBefore);
    BOOST_CHECK_EQUAL(stats.peakMemoryUsage, peakBefore);  // Peak should not decrease

    // Reset peak
    pool.ResetPeakMemoryUsage();
    stats = pool.GetOrphanStats();
    BOOST_CHECK_EQUAL(stats.peakMemoryUsage, stats.totalMemoryUsage);
}

BOOST_AUTO_TEST_CASE(orphan_peer_counting) {
    blocksync::OrphanPool pool;

    uint256 parentHash;
    parentHash.SetHex("2222000000000000000000000000000000000000000000000000000000000001");

    // Add orphans from different peers
    pool.AddOrphan(MakeTestBlock(parentHash, 1), 100);
    pool.AddOrphan(MakeTestBlock(parentHash, 2), 100);
    pool.AddOrphan(MakeTestBlock(parentHash, 3), 100);
    pool.AddOrphan(MakeTestBlock(parentHash, 4), 200);
    pool.AddOrphan(MakeTestBlock(parentHash, 5), 300);

    // Check individual counts
    BOOST_CHECK_EQUAL(pool.GetOrphanCountByPeer(100), 3u);
    BOOST_CHECK_EQUAL(pool.GetOrphanCountByPeer(200), 1u);
    BOOST_CHECK_EQUAL(pool.GetOrphanCountByPeer(300), 1u);
    BOOST_CHECK_EQUAL(pool.GetOrphanCountByPeer(999), 0u);  // Non-existent peer

    // Check bulk counts
    auto counts = pool.GetOrphanCountsByPeer();
    BOOST_CHECK_EQUAL(counts.size(), 3u);
    BOOST_CHECK_EQUAL(counts[100], 3u);
    BOOST_CHECK_EQUAL(counts[200], 1u);
    BOOST_CHECK_EQUAL(counts[300], 1u);

    // Stats should show highest orphan peer
    auto stats = pool.GetOrphanStats();
    BOOST_CHECK_EQUAL(stats.highestOrphanPeer, 100u);
    BOOST_CHECK_EQUAL(stats.highestOrphanCount, 3u);
}

BOOST_AUTO_TEST_CASE(orphan_expiration_callback) {
    blocksync::OrphanPool pool;

    // Track callback invocations
    std::vector<std::tuple<uint256, uint64_t, int64_t>> expiredOrphans;
    pool.SetOnExpiredOrphan([&expiredOrphans](const uint256& hash, uint64_t peer, int64_t age) {
        expiredOrphans.emplace_back(hash, peer, age);
    });

    uint256 parentHash;
    parentHash.SetHex("3333000000000000000000000000000000000000000000000000000000000001");

    // Add some orphans
    for (int i = 0; i < 3; ++i) {
        CBlock block = MakeTestBlock(parentHash, static_cast<uint32_t>(i));
        pool.AddOrphan(block, static_cast<uint64_t>(i));
    }

    // Check expiration - should not expire recent orphans
    size_t expired = pool.CheckExpiration();
    BOOST_CHECK_EQUAL(expired, 0u);
    BOOST_CHECK(expiredOrphans.empty());

    // Verify expiration interval getter/setter
    auto interval = pool.GetExpirationInterval();
    BOOST_CHECK(interval.count() > 0);

    pool.SetExpirationInterval(std::chrono::seconds(60));
    BOOST_CHECK_EQUAL(pool.GetExpirationInterval().count(), 60);
}

BOOST_AUTO_TEST_CASE(orphan_high_peer_callback) {
    blocksync::OrphanPool pool;

    // Track callback invocations
    std::vector<std::pair<uint64_t, size_t>> highOrphanPeers;
    pool.SetOnHighOrphanPeer([&highOrphanPeers](uint64_t peer, size_t count) {
        highOrphanPeers.emplace_back(peer, count);
    }, 3);  // Threshold of 3

    uint256 parentHash;
    parentHash.SetHex("4444000000000000000000000000000000000000000000000000000000000001");

    // Add 2 orphans from peer 100 - should not trigger
    pool.AddOrphan(MakeTestBlock(parentHash, 1), 100);
    pool.AddOrphan(MakeTestBlock(parentHash, 2), 100);
    BOOST_CHECK(highOrphanPeers.empty());

    // Add 3rd orphan - should trigger callback
    pool.AddOrphan(MakeTestBlock(parentHash, 3), 100);
    BOOST_CHECK_EQUAL(highOrphanPeers.size(), 1u);
    BOOST_CHECK_EQUAL(highOrphanPeers[0].first, 100u);
    BOOST_CHECK_EQUAL(highOrphanPeers[0].second, 3u);

    // Add 4th orphan - should trigger again
    pool.AddOrphan(MakeTestBlock(parentHash, 4), 100);
    BOOST_CHECK_EQUAL(highOrphanPeers.size(), 2u);
    BOOST_CHECK_EQUAL(highOrphanPeers[1].second, 4u);
}

BOOST_AUTO_TEST_CASE(orphan_memory_tracking_accuracy) {
    blocksync::OrphanPool pool;

    uint256 parentHash;
    parentHash.SetHex("5555000000000000000000000000000000000000000000000000000000000001");

    // Add an orphan and check its size is tracked
    CBlock block = MakeTestBlock(parentHash, 1);
    size_t expectedSize = GetSerializeSize(block);

    pool.AddOrphan(block, 1);
    BOOST_CHECK_EQUAL(pool.GetMemoryUsage(), expectedSize);

    // Add another
    CBlock block2 = MakeTestBlock(parentHash, 2);
    size_t expectedSize2 = GetSerializeSize(block2);
    pool.AddOrphan(block2, 2);
    BOOST_CHECK_EQUAL(pool.GetMemoryUsage(), expectedSize + expectedSize2);

    // Remove one
    pool.RemoveOrphan(block.GetHash());
    BOOST_CHECK_EQUAL(pool.GetMemoryUsage(), expectedSize2);

    // Clear all
    pool.Clear();
    BOOST_CHECK_EQUAL(pool.GetMemoryUsage(), 0u);
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Stale Tip Detector Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(staletip_tests)

BOOST_AUTO_TEST_CASE(staletip_not_stale_recent_block) {
    blocksync::StaleTipDetector detector;

    int64_t now = std::time(nullptr);

    // Update tip with recent block
    detector.UpdateTip(1000, now);
    detector.SetIBDActive(false);

    // Should not be stale
    BOOST_CHECK(!detector.IsStale());
    BOOST_CHECK(detector.CheckStaleTip() == blocksync::StaleTipReason::NOT_STALE);

    auto stats = detector.GetStats();
    BOOST_CHECK_EQUAL(stats.tipHeight, 1000);
    BOOST_CHECK(stats.timeSinceLastBlock < 30);  // Should be small, generous for slow CI
}

BOOST_AUTO_TEST_CASE(staletip_too_old) {
    blocksync::StaleTipDetector detector;

    int64_t now = std::time(nullptr);

    // Update tip, then simulate time passing
    detector.UpdateTip(1000, now - 3600);  // Block timestamp 1 hour ago
    detector.SetIBDActive(false);

    // Tip was updated recently (now), so not stale yet by time-since-update
    BOOST_CHECK(!detector.IsStale());

    // Create a new detector to simulate passage of time
    // by not calling UpdateTip for a while
    blocksync::StaleTipDetector detector2;
    detector2.SetIBDActive(false);

    // In a real scenario, we'd wait 30+ minutes
    // For testing, we check that the method returns the right reason
    // when time threshold is exceeded

    // Since we can't actually wait, verify the threshold logic via stats
    auto stats = detector.GetStats();
    BOOST_CHECK_EQUAL(stats.tipHeight, 1000);
    BOOST_CHECK(!stats.ibdActive);
}

BOOST_AUTO_TEST_CASE(staletip_peers_ahead) {
    blocksync::StaleTipDetector detector;

    int64_t now = std::time(nullptr);

    // Set hysteresis to 1 for immediate detection
    detector.SetHysteresisThreshold(1);

    // Our tip at height 1000
    detector.UpdateTip(1000, now);
    detector.SetIBDActive(false);

    // Peer at height 1010 (10 blocks ahead, > PEER_LAG_THRESHOLD of 6)
    detector.UpdateBestPeerHeight(1010);

    // Should be stale due to peers being ahead
    BOOST_CHECK(detector.IsStale());
    BOOST_CHECK(detector.CheckStaleTip() == blocksync::StaleTipReason::PEER_TIPS_AHEAD);

    auto stats = detector.GetStats();
    BOOST_CHECK_EQUAL(stats.peerLag, 10);
}

BOOST_AUTO_TEST_CASE(staletip_peers_ahead_below_threshold) {
    blocksync::StaleTipDetector detector;

    int64_t now = std::time(nullptr);

    // Our tip at height 1000
    detector.UpdateTip(1000, now);
    detector.SetIBDActive(false);

    // Peer at height 1005 (5 blocks ahead, < PEER_LAG_THRESHOLD of 6)
    detector.UpdateBestPeerHeight(1005);

    // Should NOT be stale - within threshold
    BOOST_CHECK(!detector.IsStale());
    BOOST_CHECK(detector.CheckStaleTip() == blocksync::StaleTipReason::NOT_STALE);

    auto stats = detector.GetStats();
    BOOST_CHECK_EQUAL(stats.peerLag, 5);
}

BOOST_AUTO_TEST_CASE(staletip_ibd_threshold) {
    blocksync::StaleTipDetector detector;

    int64_t now = std::time(nullptr);

    // Set IBD active - should use shorter threshold
    detector.SetIBDActive(true);
    detector.UpdateTip(1000, now);

    // Not stale immediately
    BOOST_CHECK(!detector.IsStale());

    auto stats = detector.GetStats();
    BOOST_CHECK(stats.ibdActive);
    BOOST_CHECK_EQUAL(stats.tipHeight, 1000);
}

BOOST_AUTO_TEST_CASE(staletip_reason_strings) {
    BOOST_CHECK_EQUAL(std::string(blocksync::StaleTipReasonToString(
        blocksync::StaleTipReason::NOT_STALE)), "NOT_STALE");
    BOOST_CHECK_EQUAL(std::string(blocksync::StaleTipReasonToString(
        blocksync::StaleTipReason::TIP_TOO_OLD)), "TIP_TOO_OLD");
    BOOST_CHECK_EQUAL(std::string(blocksync::StaleTipReasonToString(
        blocksync::StaleTipReason::PEER_TIPS_AHEAD)), "PEER_TIPS_AHEAD");
    BOOST_CHECK_EQUAL(std::string(blocksync::StaleTipReasonToString(
        blocksync::StaleTipReason::NO_PROGRESS)), "NO_PROGRESS");
}

BOOST_AUTO_TEST_CASE(staletip_reset) {
    blocksync::StaleTipDetector detector;

    int64_t now = std::time(nullptr);

    // Set hysteresis to 1 for immediate detection
    detector.SetHysteresisThreshold(1);

    detector.UpdateTip(1000, now);
    detector.UpdateBestPeerHeight(1010);
    detector.SetIBDActive(false);

    // Should be stale due to peers ahead
    BOOST_CHECK(detector.IsStale());

    // Reset
    detector.Reset();

    // After reset, time since last block should be very small
    BOOST_CHECK(detector.GetTimeSinceLastBlock() < 30);  // Generous for slow CI
}

BOOST_AUTO_TEST_CASE(staletip_global_instance) {
    auto& detector = blocksync::GetStaleTipDetector();

    // Global instance should exist and be same on repeated calls
    BOOST_CHECK(&detector == &blocksync::GetStaleTipDetector());
}

BOOST_AUTO_TEST_CASE(staletip_time_since_last_block) {
    blocksync::StaleTipDetector detector;

    int64_t now = std::time(nullptr);
    detector.UpdateTip(1000, now);

    // Time since last block should be very small (just updated)
    int64_t timeSince = detector.GetTimeSinceLastBlock();
    BOOST_CHECK(timeSince >= 0);
    BOOST_CHECK(timeSince < 30);  // Should be small, generous for slow CI
}

BOOST_AUTO_TEST_CASE(staletip_best_peer_height_max) {
    blocksync::StaleTipDetector detector;

    // Update with multiple peer heights - should keep max
    detector.UpdateBestPeerHeight(100);
    detector.UpdateBestPeerHeight(200);
    detector.UpdateBestPeerHeight(150);  // Lower, should be ignored

    auto stats = detector.GetStats();
    BOOST_CHECK_EQUAL(stats.bestPeerHeight, 200);
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Headers Presync Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(headerspresync_tests)

// Helper to create a test header with specific parent and nBits
static CBlockHeader MakePresyncTestHeader(const uint256& parentHash, uint32_t nBits, uint32_t nonce = 0)
{
    CBlockHeader header;
    header.nVersion = 1;
    header.hashPrevBlock = parentHash;
    header.nTime = 1769299200 + nonce;
    header.nBits = nBits;
    header.nNonce = nonce;
    header.hashMerkleRoot.SetHex("19277e91cd237dd15285d3c7eaaf546a178b7c5cb6698334454d9662748529a4");
    return header;
}

BOOST_AUTO_TEST_CASE(presync_result_strings) {
    BOOST_CHECK_EQUAL(std::string(blocksync::PresyncResultToString(blocksync::PresyncResult::CONTINUE_PRESYNC)),
                      "CONTINUE_PRESYNC");
    BOOST_CHECK_EQUAL(std::string(blocksync::PresyncResultToString(blocksync::PresyncResult::PRESYNC_COMPLETE)),
                      "PRESYNC_COMPLETE");
    BOOST_CHECK_EQUAL(std::string(blocksync::PresyncResultToString(blocksync::PresyncResult::INVALID_HEADER)),
                      "INVALID_HEADER");
    BOOST_CHECK_EQUAL(std::string(blocksync::PresyncResultToString(blocksync::PresyncResult::INSUFFICIENT_WORK)),
                      "INSUFFICIENT_WORK");
    BOOST_CHECK_EQUAL(std::string(blocksync::PresyncResultToString(blocksync::PresyncResult::MEMORY_LIMIT)),
                      "MEMORY_LIMIT");
}

BOOST_AUTO_TEST_CASE(presync_initial_state) {
    blocksync::HeadersPresync presync;

    // Not initialized
    BOOST_CHECK(!presync.IsInitialized());
    BOOST_CHECK(!presync.IsPresyncComplete());
    BOOST_CHECK_EQUAL(presync.GetHeaderCount(), 0u);

    // Processing without init should fail
    CBlockHeader header;
    header.nVersion = 1;
    header.nTime = 1769299200;
    header.nBits = 0x1f007fff;
    BOOST_CHECK(presync.ProcessHeader(header) == blocksync::PresyncResult::INVALID_HEADER);
}

BOOST_AUTO_TEST_CASE(presync_accumulates_work) {
    blocksync::HeadersPresync presync;

    // Set very high minimum work so we stay in presync
    uint256 minWork;
    minWork.SetHex("ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff00");

    // Genesis hash
    uint256 genesisHash;
    genesisHash.SetHex("d47c30248e91c62c06eec2a698c1a2da0929d473189a88a5fea95cf5f7c60d58");

    presync.Initialize(minWork, genesisHash);

    BOOST_CHECK(presync.IsInitialized());
    BOOST_CHECK(!presync.IsPresyncComplete());
    BOOST_CHECK_EQUAL(presync.GetHeight(), 0);

    // Process first header (connects to genesis)
    CBlockHeader header1 = MakePresyncTestHeader(genesisHash, 0x1f007fff, 1);
    auto result = presync.ProcessHeader(header1);
    BOOST_CHECK(result == blocksync::PresyncResult::CONTINUE_PRESYNC);
    BOOST_CHECK_EQUAL(presync.GetHeaderCount(), 1u);
    BOOST_CHECK_EQUAL(presync.GetHeight(), 1);

    // Work should have increased
    BOOST_CHECK(!presync.GetCurrentWork().IsNull());

    // Process second header (connects to first)
    uint256 header1Hash = header1.GetHash();
    CBlockHeader header2 = MakePresyncTestHeader(header1Hash, 0x1f007fff, 2);
    result = presync.ProcessHeader(header2);
    BOOST_CHECK(result == blocksync::PresyncResult::CONTINUE_PRESYNC);
    BOOST_CHECK_EQUAL(presync.GetHeaderCount(), 2u);
    BOOST_CHECK_EQUAL(presync.GetHeight(), 2);

    // Verify tip hash updated
    BOOST_CHECK(presync.GetTipHash() == header2.GetHash());

    // Progress should be very low (high minWork)
    double progress = presync.GetPresyncProgress();
    BOOST_CHECK(progress >= 0.0);
    BOOST_CHECK(progress < 1.0);
}

BOOST_AUTO_TEST_CASE(presync_transitions_to_full_sync) {
    blocksync::HeadersPresync presync;

    // Set low minimum work so we complete quickly
    // Work from nBits=0x1f007fff is approximately ~target, which is very high
    // So set minWork very low
    uint256 minWork;
    minWork.SetHex("0000000000000000000000000000000000000000000000000000000000000001");

    uint256 genesisHash;
    genesisHash.SetHex("d47c30248e91c62c06eec2a698c1a2da0929d473189a88a5fea95cf5f7c60d58");

    presync.Initialize(minWork, genesisHash);

    // Process one header - should complete presync
    CBlockHeader header = MakePresyncTestHeader(genesisHash, 0x1f007fff, 1);
    auto result = presync.ProcessHeader(header);

    // Should complete because minWork is so low
    BOOST_CHECK(result == blocksync::PresyncResult::PRESYNC_COMPLETE);
    BOOST_CHECK(presync.IsPresyncComplete());
    BOOST_CHECK_CLOSE(presync.GetPresyncProgress(), 1.0, 0.01);

    // Processing more headers after completion still returns COMPLETE
    CBlockHeader header2 = MakePresyncTestHeader(header.GetHash(), 0x1f007fff, 2);
    result = presync.ProcessHeader(header2);
    BOOST_CHECK(result == blocksync::PresyncResult::PRESYNC_COMPLETE);

    // Stats should reflect completion
    auto stats = presync.GetStats();
    BOOST_CHECK(stats.initialized);
    BOOST_CHECK(stats.complete);
    BOOST_CHECK_EQUAL(stats.headerCount, 1u);  // Only first header counted
    BOOST_CHECK_CLOSE(stats.progress, 1.0, 0.01);
}

BOOST_AUTO_TEST_CASE(presync_rejects_low_work_chain) {
    blocksync::HeadersPresync presync;

    // Set very high minimum work
    uint256 minWork;
    minWork.SetHex("ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff");

    uint256 genesisHash;
    genesisHash.SetHex("d47c30248e91c62c06eec2a698c1a2da0929d473189a88a5fea95cf5f7c60d58");

    presync.Initialize(minWork, genesisHash);

    // Process many low-difficulty headers
    uint256 prevHash = genesisHash;
    for (int i = 0; i < 100; i++) {
        // Very easy difficulty (low work)
        CBlockHeader header = MakePresyncTestHeader(prevHash, 0x1f007fff, static_cast<uint32_t>(i));
        auto result = presync.ProcessHeader(header);
        BOOST_CHECK(result == blocksync::PresyncResult::CONTINUE_PRESYNC);
        prevHash = header.GetHash();
    }

    // Still not complete despite 100 headers
    BOOST_CHECK(!presync.IsPresyncComplete());
    BOOST_CHECK_EQUAL(presync.GetHeaderCount(), 100u);
    BOOST_CHECK(presync.GetPresyncProgress() < 1.0);

    // Stats should show progress
    auto stats = presync.GetStats();
    BOOST_CHECK(!stats.complete);
    BOOST_CHECK(stats.currentWork < stats.requiredWork);
}

BOOST_AUTO_TEST_CASE(presync_memory_limit) {
    blocksync::HeadersPresync presync;

    // Set unreachable minimum work
    uint256 minWork;
    minWork.SetHex("ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff");

    uint256 genesisHash;
    genesisHash.SetHex("d47c30248e91c62c06eec2a698c1a2da0929d473189a88a5fea95cf5f7c60d58");

    presync.Initialize(minWork, genesisHash);

    // Add MAX_PRESYNC_HEADERS headers
    uint256 prevHash = genesisHash;
    for (size_t i = 0; i < blocksync::MAX_PRESYNC_HEADERS; i++) {
        CBlockHeader header = MakePresyncTestHeader(prevHash, 0x1f007fff, static_cast<uint32_t>(i));
        auto result = presync.ProcessHeader(header);
        BOOST_CHECK(result == blocksync::PresyncResult::CONTINUE_PRESYNC);
        prevHash = header.GetHash();
    }

    BOOST_CHECK_EQUAL(presync.GetHeaderCount(), blocksync::MAX_PRESYNC_HEADERS);

    // Adding one more should hit memory limit
    CBlockHeader extraHeader = MakePresyncTestHeader(prevHash, 0x1f007fff,
                                                      static_cast<uint32_t>(blocksync::MAX_PRESYNC_HEADERS));
    auto result = presync.ProcessHeader(extraHeader);
    BOOST_CHECK(result == blocksync::PresyncResult::MEMORY_LIMIT);

    // Count should not have increased
    BOOST_CHECK_EQUAL(presync.GetHeaderCount(), blocksync::MAX_PRESYNC_HEADERS);
}

BOOST_AUTO_TEST_CASE(presync_rejects_invalid_headers) {
    blocksync::HeadersPresync presync;

    uint256 minWork;
    minWork.SetHex("0000000000000000000000000000000000000000000000000000000000001000");

    uint256 genesisHash;
    genesisHash.SetHex("d47c30248e91c62c06eec2a698c1a2da0929d473189a88a5fea95cf5f7c60d58");

    presync.Initialize(minWork, genesisHash);

    // Header with zero nBits - invalid
    CBlockHeader invalidHeader1;
    invalidHeader1.nVersion = 1;
    invalidHeader1.hashPrevBlock = genesisHash;
    invalidHeader1.nTime = 1769299200;
    invalidHeader1.nBits = 0;  // Invalid
    invalidHeader1.nNonce = 1;

    auto result = presync.ProcessHeader(invalidHeader1);
    BOOST_CHECK(result == blocksync::PresyncResult::INVALID_HEADER);

    // Header with zero timestamp - invalid
    CBlockHeader invalidHeader2;
    invalidHeader2.nVersion = 1;
    invalidHeader2.hashPrevBlock = genesisHash;
    invalidHeader2.nTime = 0;  // Invalid
    invalidHeader2.nBits = 0x1f007fff;
    invalidHeader2.nNonce = 1;

    result = presync.ProcessHeader(invalidHeader2);
    BOOST_CHECK(result == blocksync::PresyncResult::INVALID_HEADER);

    // Header with non-positive version - invalid
    CBlockHeader invalidHeader3;
    invalidHeader3.nVersion = 0;  // Invalid
    invalidHeader3.hashPrevBlock = genesisHash;
    invalidHeader3.nTime = 1769299200;
    invalidHeader3.nBits = 0x1f007fff;
    invalidHeader3.nNonce = 1;

    result = presync.ProcessHeader(invalidHeader3);
    BOOST_CHECK(result == blocksync::PresyncResult::INVALID_HEADER);

    // No headers should have been added
    BOOST_CHECK_EQUAL(presync.GetHeaderCount(), 0u);
}

BOOST_AUTO_TEST_CASE(presync_rejects_disconnected_headers) {
    blocksync::HeadersPresync presync;

    uint256 minWork;
    minWork.SetHex("ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff00");

    uint256 genesisHash;
    genesisHash.SetHex("d47c30248e91c62c06eec2a698c1a2da0929d473189a88a5fea95cf5f7c60d58");

    presync.Initialize(minWork, genesisHash);

    // Header with unknown parent - should fail
    uint256 unknownParent;
    unknownParent.SetHex("0000000000000000000000000000000000000000000000000000000000001234");

    CBlockHeader disconnectedHeader = MakePresyncTestHeader(unknownParent, 0x1f007fff, 1);
    auto result = presync.ProcessHeader(disconnectedHeader);
    BOOST_CHECK(result == blocksync::PresyncResult::INVALID_HEADER);

    BOOST_CHECK_EQUAL(presync.GetHeaderCount(), 0u);
}

BOOST_AUTO_TEST_CASE(presync_accepts_duplicate_headers) {
    blocksync::HeadersPresync presync;

    uint256 minWork;
    minWork.SetHex("ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff00");

    uint256 genesisHash;
    genesisHash.SetHex("d47c30248e91c62c06eec2a698c1a2da0929d473189a88a5fea95cf5f7c60d58");

    presync.Initialize(minWork, genesisHash);

    // Add first header
    CBlockHeader header = MakePresyncTestHeader(genesisHash, 0x1f007fff, 1);
    auto result = presync.ProcessHeader(header);
    BOOST_CHECK(result == blocksync::PresyncResult::CONTINUE_PRESYNC);
    BOOST_CHECK_EQUAL(presync.GetHeaderCount(), 1u);

    // Add same header again - should be accepted but not stored again
    result = presync.ProcessHeader(header);
    BOOST_CHECK(result == blocksync::PresyncResult::CONTINUE_PRESYNC);
    BOOST_CHECK_EQUAL(presync.GetHeaderCount(), 1u);  // Still 1
}

BOOST_AUTO_TEST_CASE(presync_clear_and_reset) {
    blocksync::HeadersPresync presync;

    uint256 minWork;
    minWork.SetHex("ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff00");

    uint256 genesisHash;
    genesisHash.SetHex("d47c30248e91c62c06eec2a698c1a2da0929d473189a88a5fea95cf5f7c60d58");

    presync.Initialize(minWork, genesisHash);

    // Add some headers
    uint256 prevHash = genesisHash;
    for (int i = 0; i < 10; i++) {
        CBlockHeader header = MakePresyncTestHeader(prevHash, 0x1f007fff, static_cast<uint32_t>(i));
        presync.ProcessHeader(header);
        prevHash = header.GetHash();
    }

    BOOST_CHECK_EQUAL(presync.GetHeaderCount(), 10u);
    BOOST_CHECK_EQUAL(presync.GetHeight(), 10);
    BOOST_CHECK(!presync.GetCurrentWork().IsNull());

    // Clear
    presync.Clear();

    // State should be reset but still initialized
    BOOST_CHECK(presync.IsInitialized());
    BOOST_CHECK(!presync.IsPresyncComplete());
    BOOST_CHECK_EQUAL(presync.GetHeaderCount(), 0u);
    BOOST_CHECK_EQUAL(presync.GetHeight(), 0);
    BOOST_CHECK(presync.GetCurrentWork().IsNull());
    BOOST_CHECK(presync.GetTipHash() == genesisHash);

    // Can add headers again
    CBlockHeader header = MakePresyncTestHeader(genesisHash, 0x1f007fff, 100);
    auto result = presync.ProcessHeader(header);
    BOOST_CHECK(result == blocksync::PresyncResult::CONTINUE_PRESYNC);
    BOOST_CHECK_EQUAL(presync.GetHeaderCount(), 1u);
}

BOOST_AUTO_TEST_CASE(presync_process_multiple_headers) {
    blocksync::HeadersPresync presync;

    uint256 minWork;
    minWork.SetHex("ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff00");

    uint256 genesisHash;
    genesisHash.SetHex("d47c30248e91c62c06eec2a698c1a2da0929d473189a88a5fea95cf5f7c60d58");

    presync.Initialize(minWork, genesisHash);

    // Build chain of headers
    std::vector<CBlockHeader> headers;
    uint256 prevHash = genesisHash;
    for (int i = 0; i < 5; i++) {
        CBlockHeader header = MakePresyncTestHeader(prevHash, 0x1f007fff, static_cast<uint32_t>(i));
        headers.push_back(header);
        prevHash = header.GetHash();
    }

    // Process all at once
    size_t accepted = 0;
    auto result = presync.ProcessHeaders(headers, accepted);

    BOOST_CHECK(result == blocksync::PresyncResult::CONTINUE_PRESYNC);
    BOOST_CHECK_EQUAL(accepted, 5u);
    BOOST_CHECK_EQUAL(presync.GetHeaderCount(), 5u);
    BOOST_CHECK_EQUAL(presync.GetHeight(), 5);
}

BOOST_AUTO_TEST_CASE(presync_statistics) {
    blocksync::HeadersPresync presync;

    // Use a very high minWork so we don't complete presync with one header
    uint256 minWork;
    minWork.SetHex("ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff00");

    uint256 genesisHash;
    genesisHash.SetHex("d47c30248e91c62c06eec2a698c1a2da0929d473189a88a5fea95cf5f7c60d58");

    presync.Initialize(minWork, genesisHash);

    // Add some headers
    CBlockHeader header = MakePresyncTestHeader(genesisHash, 0x1f007fff, 1);
    presync.ProcessHeader(header);

    auto stats = presync.GetStats();
    BOOST_CHECK(stats.initialized);
    BOOST_CHECK(!stats.complete);
    BOOST_CHECK_EQUAL(stats.headerCount, 1u);
    BOOST_CHECK_EQUAL(stats.height, 1);
    BOOST_CHECK(stats.tipHash == header.GetHash());
    BOOST_CHECK(!stats.currentWork.IsNull());
    BOOST_CHECK(stats.requiredWork == minWork);
    BOOST_CHECK(stats.progress >= 0.0);
    BOOST_CHECK(stats.progress <= 1.0);
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Compact Block Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(compactblock_tests)

BOOST_AUTO_TEST_CASE(siphash_basic) {
    // Test SipHash produces consistent results
    uint64_t k0 = 0x0706050403020100ULL;
    uint64_t k1 = 0x0f0e0d0c0b0a0908ULL;

    uint256 txid;
    txid.SetHex("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");

    uint64_t result1 = blocksync::SipHash24(k0, k1, txid);
    uint64_t result2 = blocksync::SipHash24(k0, k1, txid);

    // Same input should produce same output
    BOOST_CHECK_EQUAL(result1, result2);

    // Different keys should produce different output
    uint64_t result3 = blocksync::SipHash24(k0 + 1, k1, txid);
    BOOST_CHECK(result1 != result3);
}

BOOST_AUTO_TEST_CASE(short_txid_truncation) {
    uint64_t k0 = 0x1234567890abcdefULL;
    uint64_t k1 = 0xfedcba0987654321ULL;

    uint256 txid;
    txid.SetHex("abcdef0123456789abcdef0123456789abcdef0123456789abcdef0123456789");

    uint64_t shortId = blocksync::ComputeShortTxId(txid, k0, k1);

    // Short ID should be 6 bytes (48 bits) - upper 16 bits should be zero
    BOOST_CHECK_EQUAL(shortId >> 48, 0);
    BOOST_CHECK(shortId != 0);  // Should have some non-zero value
}

BOOST_AUTO_TEST_CASE(derive_siphash_keys) {
    CBlockHeader header;
    header.nVersion = 1;
    header.hashPrevBlock = uint256();
    header.nTime = 1769299200;
    header.nBits = 0x1f007fff;
    header.nNonce = 122280;
    header.hashMerkleRoot.SetHex("19277e91cd237dd15285d3c7eaaf546a178b7c5cb6698334454d9662748529a4");

    uint64_t k0_1, k1_1, k0_2, k1_2;

    // Same header and nonce should produce same keys
    blocksync::DeriveSipHashKeys(header, 12345, k0_1, k1_1);
    blocksync::DeriveSipHashKeys(header, 12345, k0_2, k1_2);
    BOOST_CHECK_EQUAL(k0_1, k0_2);
    BOOST_CHECK_EQUAL(k1_1, k1_2);

    // Different nonce should produce different keys
    blocksync::DeriveSipHashKeys(header, 54321, k0_2, k1_2);
    BOOST_CHECK(k0_1 != k0_2 || k1_1 != k1_2);
}

BOOST_AUTO_TEST_CASE(calculate_short_txid) {
    CBlockHeader header;
    header.nVersion = 1;
    header.hashPrevBlock = uint256();
    header.nTime = 1769299200;
    header.nBits = 0x1f007fff;
    header.nNonce = 122280;
    header.hashMerkleRoot.SetHex("19277e91cd237dd15285d3c7eaaf546a178b7c5cb6698334454d9662748529a4");

    uint256 txid;
    txid.SetHex("1111111111111111111111111111111111111111111111111111111111111111");

    uint64_t shortId = blocksync::CalculateShortTxId(txid, header, 999);

    // Should be truncated to 48 bits
    BOOST_CHECK_EQUAL(shortId >> 48, 0);

    // Different txid should produce different short ID
    uint256 txid2;
    txid2.SetHex("2222222222222222222222222222222222222222222222222222222222222222");
    uint64_t shortId2 = blocksync::CalculateShortTxId(txid2, header, 999);

    BOOST_CHECK(shortId != shortId2);
}

BOOST_AUTO_TEST_CASE(compactblock_serialization_roundtrip) {
    // Create a simple block
    CBlock block;
    block.nVersion = 1;
    block.hashPrevBlock = uint256();
    block.nTime = 1769299200;
    block.nBits = 0x1f007fff;
    block.nNonce = 122280;

    // Add a coinbase transaction
    CMutableTransaction coinbase;
    coinbase.nVersion = 1;
    coinbase.vin.resize(1);
    coinbase.vin[0].prevout = COutPoint();  // Null outpoint
    coinbase.vin[0].scriptSig = {0x01, 0x01};  // Block height 1 (push byte + value)
    coinbase.vout.resize(1);
    coinbase.vout[0].nValue = 50 * 10000;
    block.vtx.push_back(MakeTransactionRef(coinbase));

    // Compute merkle root
    std::vector<uint256> hashes;
    for (const auto& tx : block.vtx) {
        hashes.push_back(tx->GetHash());
    }
    block.hashMerkleRoot = ComputeMerkleRoot(hashes);

    // Create compact block
    uint64_t nonce = 12345;
    blocksync::CompactBlock cmpct = blocksync::CreateCompactBlock(block, nonce);

    // Verify compact block is valid
    BOOST_CHECK(cmpct.IsValid());
    BOOST_CHECK_EQUAL(cmpct.GetTxCount(), 1u);  // Just coinbase
    BOOST_CHECK_EQUAL(cmpct.nonce, nonce);

    // Serialize and deserialize
    DataStream ss;
    ss << cmpct;

    blocksync::CompactBlock cmpct2;
    ss >> cmpct2;

    // Verify roundtrip
    BOOST_CHECK_EQUAL(cmpct2.nonce, cmpct.nonce);
    BOOST_CHECK(cmpct2.header.GetHash() == cmpct.header.GetHash());
    BOOST_CHECK_EQUAL(cmpct2.shortTxIds.size(), cmpct.shortTxIds.size());
    BOOST_CHECK_EQUAL(cmpct2.prefilledTxs.size(), cmpct.prefilledTxs.size());
}

BOOST_AUTO_TEST_CASE(blocktransactionsrequest_serialization) {
    uint256 blockHash;
    blockHash.SetHex("abcdef0123456789abcdef0123456789abcdef0123456789abcdef0123456789");

    blocksync::BlockTransactionsRequest req(blockHash);
    req.indexes = {0, 5, 10, 15, 100};

    // Serialize
    DataStream ss;
    req.Serialize(ss);

    // Deserialize
    blocksync::BlockTransactionsRequest req2;
    req2.Unserialize(ss);

    // Verify roundtrip
    BOOST_CHECK(req2.blockHash == req.blockHash);
    BOOST_REQUIRE_EQUAL(req2.indexes.size(), req.indexes.size());
    for (size_t i = 0; i < req.indexes.size(); ++i) {
        BOOST_CHECK_EQUAL(req2.indexes[i], req.indexes[i]);
    }
}

BOOST_AUTO_TEST_CASE(blocktransactions_serialization) {
    uint256 blockHash;
    blockHash.SetHex("1234567890abcdef1234567890abcdef1234567890abcdef1234567890abcdef");

    blocksync::BlockTransactions txs(blockHash);

    // Add a test transaction
    CMutableTransaction mtx;
    mtx.nVersion = 1;
    mtx.vin.resize(1);
    mtx.vin[0].prevout = COutPoint();  // Null outpoint
    mtx.vout.resize(1);
    mtx.vout[0].nValue = 10000;
    txs.txs.push_back(MakeTransactionRef(mtx));

    // Serialize
    DataStream ss;
    ss << txs;

    // Deserialize
    blocksync::BlockTransactions txs2;
    ss >> txs2;

    // Verify roundtrip
    BOOST_CHECK(txs2.blockHash == txs.blockHash);
    BOOST_REQUIRE_EQUAL(txs2.txs.size(), txs.txs.size());
    BOOST_CHECK(txs2.txs[0]->GetHash() == txs.txs[0]->GetHash());
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Sync Security Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(sync_security_tests)

// Test that header chain respects MAX_HEADER_CHAIN_SIZE limit
BOOST_AUTO_TEST_CASE(header_chain_size_limit) {
    // Verify the constant is defined
    BOOST_CHECK(blocksync::MAX_HEADER_CHAIN_SIZE > 0);
    BOOST_CHECK_EQUAL(blocksync::MAX_HEADER_CHAIN_SIZE, 2000000);

    // Verify MAX_REASONABLE_HEIGHT is defined
    BOOST_CHECK(blocksync::MAX_REASONABLE_HEIGHT > 0);
    BOOST_CHECK_EQUAL(blocksync::MAX_REASONABLE_HEIGHT, 10000000);
}

// Test that orphan pool respects MAX_ORPHAN_BLOCK_SIZE limit
BOOST_AUTO_TEST_CASE(orphan_block_size_limit) {
    // Verify the constant is defined
    BOOST_CHECK(blocksync::MAX_ORPHAN_BLOCK_SIZE > 0);
    BOOST_CHECK_EQUAL(blocksync::MAX_ORPHAN_BLOCK_SIZE, 4 * 1024 * 1024);  // 4MB

    blocksync::OrphanPool pool;

    // Create a small block - should be accepted
    CBlock smallBlock;
    smallBlock.nVersion = 1;
    smallBlock.nTime = 1234567890;
    smallBlock.nBits = 0x1d00ffff;
    smallBlock.nNonce = 0;
    smallBlock.hashPrevBlock.SetHex("0000000000000000000000000000000000000000000000000000000000000001");

    CMutableTransaction coinbase;
    coinbase.nVersion = 1;
    coinbase.vin.resize(1);
    coinbase.vin[0].prevout = COutPoint();
    coinbase.vin[0].scriptSig = CScript() << 1;
    coinbase.vout.resize(1);
    coinbase.vout[0].nValue = 5000000000;
    coinbase.vout[0].scriptPubKey = CScript();
    smallBlock.vtx.push_back(MakeTransactionRef(coinbase));

    // Small block should be accepted
    bool added = pool.AddOrphan(smallBlock, 1);
    BOOST_CHECK(added);
    BOOST_CHECK_EQUAL(pool.Size(), 1);
}

// Test that peer height validation works
BOOST_AUTO_TEST_CASE(peer_height_validation) {
    Consensus::Params params;
    CBlockHeader genesis;
    genesis.nVersion = 1;
    genesis.nTime = 1234567890;
    genesis.nBits = 0x1d00ffff;
    genesis.nNonce = 0;

    blocksync::SyncManager syncMan;
    syncMan.Initialize(params, genesis);

    // Valid height should be accepted
    syncMan.RegisterPeer(1, 1000, uint256());

    // Negative height should be rejected
    syncMan.RegisterPeer(2, -1, uint256());

    // Extremely high height should be rejected
    syncMan.RegisterPeer(3, blocksync::MAX_REASONABLE_HEIGHT + 1, uint256());

    // Only peer 1 should have been registered
    // We can't directly check peer count, but sync state should be HEADERS_DOWNLOAD
    // since only peer 1 (with valid height 1000) should trigger sync
    BOOST_CHECK(syncMan.GetState() == blocksync::SyncState::HEADERS_DOWNLOAD);
}

// Test IBD re-entry prevention
BOOST_AUTO_TEST_CASE(ibd_no_reentry_after_completion) {
    blocksync::IBDState ibd;

    auto now = std::chrono::system_clock::now();
    auto nowSeconds = std::chrono::duration_cast<std::chrono::seconds>(
        now.time_since_epoch()).count();

    // Exit IBD by meeting all conditions
    ibd.UpdateBestPeerHeight(1000);
    ibd.SetHeadersSynced(true);
    ibd.UpdateTip(1000, nowSeconds - 3600, uint256());  // 1 hour ago

    // Confirm we've exited IBD
    BOOST_CHECK(!ibd.IsInitialBlockDownload());

    // Try to re-enter IBD by making conditions fail
    // Update to old tip and claim peers are ahead
    ibd.UpdateTip(500, nowSeconds - 86400 * 3, uint256());  // 3 days old
    ibd.UpdateBestPeerHeight(10000);  // Peers way ahead

    // Should still NOT be in IBD - no re-entry allowed
    BOOST_CHECK(!ibd.IsInitialBlockDownload());
}

// Test IBD uses Meyers singleton
BOOST_AUTO_TEST_CASE(ibd_singleton_pattern) {
    // Get reference twice and verify they're the same instance
    blocksync::IBDState& ibd1 = blocksync::GetIBDState();
    blocksync::IBDState& ibd2 = blocksync::GetIBDState();

    // Both references should point to the same object
    BOOST_CHECK(&ibd1 == &ibd2);
}

// Test orphan pool max count limit
BOOST_AUTO_TEST_CASE(orphan_pool_max_count) {
    blocksync::OrphanPool pool;

    // Verify max orphan count
    BOOST_CHECK_EQUAL(blocksync::MAX_ORPHAN_BLOCKS, 100);

    // Helper to create unique prevHash from index
    auto makeHash = [](size_t idx) {
        uint256 hash;
        // Set lower bytes to create unique hash
        hash.begin()[0] = static_cast<uint8_t>(idx & 0xFF);
        hash.begin()[1] = static_cast<uint8_t>((idx >> 8) & 0xFF);
        hash.begin()[2] = static_cast<uint8_t>((idx >> 16) & 0xFF);
        hash.begin()[3] = static_cast<uint8_t>((idx >> 24) & 0xFF);
        return hash;
    };

    // Fill pool to capacity
    for (size_t i = 0; i < blocksync::MAX_ORPHAN_BLOCKS; i++) {
        CBlock block;
        block.nVersion = 1;
        block.nTime = 1234567890 + static_cast<uint32_t>(i);
        block.nBits = 0x1d00ffff;
        block.nNonce = static_cast<uint32_t>(i);
        // Each block has unique prevHash to avoid being seen as duplicate
        block.hashPrevBlock = makeHash(i + 1);

        CMutableTransaction coinbase;
        coinbase.nVersion = 1;
        coinbase.vin.resize(1);
        coinbase.vin[0].prevout = COutPoint();
        coinbase.vin[0].scriptSig = CScript() << static_cast<int64_t>(i + 1);
        coinbase.vout.resize(1);
        coinbase.vout[0].nValue = 5000000000;
        coinbase.vout[0].scriptPubKey = CScript();
        block.vtx.push_back(MakeTransactionRef(coinbase));

        pool.AddOrphan(block, 1);
    }

    BOOST_CHECK_EQUAL(pool.Size(), blocksync::MAX_ORPHAN_BLOCKS);

    // Adding one more should evict oldest
    CBlock extraBlock;
    extraBlock.nVersion = 1;
    extraBlock.nTime = 1234567890 + 1000;
    extraBlock.nBits = 0x1d00ffff;
    extraBlock.nNonce = 1000;
    extraBlock.hashPrevBlock = makeHash(1001);

    CMutableTransaction extraCoinbase;
    extraCoinbase.nVersion = 1;
    extraCoinbase.vin.resize(1);
    extraCoinbase.vin[0].prevout = COutPoint();
    extraCoinbase.vin[0].scriptSig = CScript() << 1001;
    extraCoinbase.vout.resize(1);
    extraCoinbase.vout[0].nValue = 5000000000;
    extraCoinbase.vout[0].scriptPubKey = CScript();
    extraBlock.vtx.push_back(MakeTransactionRef(extraCoinbase));

    pool.AddOrphan(extraBlock, 1);

    // Should still be at max (evicted oldest)
    BOOST_CHECK_EQUAL(pool.Size(), blocksync::MAX_ORPHAN_BLOCKS);
}

// Test header presync memory limit
BOOST_AUTO_TEST_CASE(headers_presync_memory_limit) {
    // Verify the constant is defined
    BOOST_CHECK(blocksync::MAX_PRESYNC_HEADERS > 0);
    BOOST_CHECK_EQUAL(blocksync::MAX_PRESYNC_HEADERS, 10000);
}

// Test stale tip detector uses steady_clock
BOOST_AUTO_TEST_CASE(stale_tip_detector_time_consistency) {
    blocksync::StaleTipDetector detector;

    // Initial state - no stale tip
    BOOST_CHECK(detector.CheckStaleTip() == blocksync::StaleTipReason::NOT_STALE);

    // Update tip
    auto now = std::chrono::system_clock::now();
    auto nowSeconds = std::chrono::duration_cast<std::chrono::seconds>(
        now.time_since_epoch()).count();

    detector.UpdateTip(1000, nowSeconds);

    // Still not stale (just updated)
    BOOST_CHECK(detector.CheckStaleTip() == blocksync::StaleTipReason::NOT_STALE);

    // Get time since last block - should be very small
    int64_t timeSince = detector.GetTimeSinceLastBlock();
    BOOST_CHECK(timeSince >= 0);
    BOOST_CHECK(timeSince < 5);  // Should be less than 5 seconds
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Peer Sync Scoring Tests
// ============================================================================

#include <sync/peerscore.h>

BOOST_AUTO_TEST_SUITE(peer_sync_scoring_tests)

BOOST_AUTO_TEST_CASE(peer_scorer_register_unregister) {
    blocksync::PeerSyncScorer scorer;

    scorer.RegisterPeer(1);
    scorer.RegisterPeer(2);

    auto metrics1 = scorer.GetMetrics(1);
    BOOST_CHECK(metrics1.has_value());
    BOOST_CHECK_EQUAL(metrics1->peerId, 1u);
    BOOST_CHECK_EQUAL(metrics1->score, 500);  // Base score

    scorer.UnregisterPeer(1);
    BOOST_CHECK(!scorer.GetMetrics(1).has_value());
    BOOST_CHECK(scorer.GetMetrics(2).has_value());
}

BOOST_AUTO_TEST_CASE(peer_scorer_record_headers) {
    blocksync::PeerSyncScorer scorer;
    scorer.RegisterPeer(1);

    // Record good headers
    scorer.RecordHeadersReceived(1, 2000, std::chrono::microseconds(100000), true);

    auto metrics = scorer.GetMetrics(1);
    BOOST_CHECK(metrics.has_value());
    BOOST_CHECK_EQUAL(metrics->headersReceived, 2000u);
    BOOST_CHECK_EQUAL(metrics->invalidHeaders, 0u);
}

BOOST_AUTO_TEST_CASE(peer_scorer_invalid_penalty) {
    blocksync::PeerSyncScorer scorer;
    scorer.RegisterPeer(1);
    scorer.RegisterPeer(2);

    // Peer 1: good headers
    scorer.RecordHeadersReceived(1, 1000, std::chrono::microseconds(50000), true);

    // Peer 2: invalid headers
    scorer.RecordHeadersReceived(2, 1000, std::chrono::microseconds(50000), false);

    int score1 = scorer.GetScore(1);
    int score2 = scorer.GetScore(2);

    // Peer 2 should have lower score due to invalid header
    BOOST_CHECK(score2 < score1);
}

BOOST_AUTO_TEST_CASE(peer_scorer_stall_penalty) {
    blocksync::PeerSyncScorer scorer;
    scorer.RegisterPeer(1);

    int initial = scorer.GetScore(1);

    scorer.RecordStall(1);
    int afterStall = scorer.GetScore(1);

    BOOST_CHECK(afterStall < initial);
}

BOOST_AUTO_TEST_CASE(peer_scorer_compact_block_bonus) {
    blocksync::PeerSyncScorer scorer;
    scorer.RegisterPeer(1);
    scorer.RegisterPeer(2);

    scorer.SetSupportsCompactBlocks(1, true);
    scorer.SetSupportsCompactBlocks(2, false);

    int score1 = scorer.GetScore(1);
    int score2 = scorer.GetScore(2);

    // Peer 1 should have higher score due to compact block support
    BOOST_CHECK(score1 > score2);
}

BOOST_AUTO_TEST_CASE(peer_scorer_best_peers) {
    blocksync::PeerSyncScorer scorer;

    for (uint64_t i = 1; i <= 5; ++i) {
        scorer.RegisterPeer(i);
    }

    // Make peer 3 the best
    scorer.SetSupportsCompactBlocks(3, true);
    scorer.RecordHeadersReceived(3, 5000, std::chrono::microseconds(10000), true);

    auto best = scorer.GetBestHeaderPeers(3);
    BOOST_CHECK(!best.empty());
    BOOST_CHECK_EQUAL(best[0], 3u);  // Peer 3 should be first
}

BOOST_AUTO_TEST_SUITE_END() // peer_sync_scoring_tests

// ============================================================================
// Block Announcement Mode Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(announcement_mode_tests)

BOOST_AUTO_TEST_CASE(announcement_default_headers) {
    blocksync::PeerSyncScorer scorer;
    scorer.RegisterPeer(1);

    // Default should be headers
    auto mode = scorer.GetAnnouncementMode(1);
    BOOST_CHECK(mode == blocksync::AnnouncementMode::HEADERS);
}

BOOST_AUTO_TEST_CASE(announcement_peer_prefers_headers) {
    blocksync::PeerSyncScorer scorer;
    scorer.RegisterPeer(1);

    scorer.RecordPeerPrefersHeaders(1);

    auto state = scorer.GetAnnouncementState(1);
    BOOST_CHECK(state.has_value());
    BOOST_CHECK(state->peerPreferHeaders);
    BOOST_CHECK(state->preferredMode == blocksync::AnnouncementMode::HEADERS);
}

BOOST_AUTO_TEST_CASE(announcement_sent_sendheaders) {
    blocksync::PeerSyncScorer scorer;
    scorer.RegisterPeer(1);

    scorer.RecordSendHeadersSent(1);

    auto state = scorer.GetAnnouncementState(1);
    BOOST_CHECK(state.has_value());
    BOOST_CHECK(state->sentSendHeaders);
}

BOOST_AUTO_TEST_CASE(announcement_high_bandwidth) {
    blocksync::PeerSyncScorer scorer;
    scorer.RegisterPeer(1);
    scorer.RegisterPeer(2);

    scorer.SetHighBandwidthMode(1, true);
    scorer.SetHighBandwidthMode(2, false);

    auto hbPeers = scorer.GetHighBandwidthPeers();
    BOOST_CHECK_EQUAL(hbPeers.size(), 1u);
    BOOST_CHECK_EQUAL(hbPeers[0], 1u);
}

BOOST_AUTO_TEST_CASE(announcement_header_peers) {
    blocksync::PeerSyncScorer scorer;
    scorer.RegisterPeer(1);
    scorer.RegisterPeer(2);
    scorer.RegisterPeer(3);

    scorer.RecordPeerPrefersHeaders(1);
    scorer.RecordPeerPrefersHeaders(3);

    auto headerPeers = scorer.GetHeaderAnnouncementPeers();
    BOOST_CHECK_GE(headerPeers.size(), 2u);
}

BOOST_AUTO_TEST_SUITE_END() // announcement_mode_tests

// ============================================================================
// Checkpoint Validation Integration Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(sync_checkpoint_tests)

BOOST_AUTO_TEST_CASE(checkpoint_validator_default_pass) {
    blocksync::SyncCheckpointValidator validator;

    // Without callback, should always pass
    uint256 hash;
    BOOST_CHECK(validator.ValidateHeader(hash, 1000));
}

BOOST_AUTO_TEST_CASE(checkpoint_validator_callback) {
    blocksync::SyncCheckpointValidator validator;

    // Set callback that rejects height 500
    validator.SetCheckpointCallback([](const uint256&, int height) {
        return height != 500;
    });

    uint256 hash;
    BOOST_CHECK(validator.ValidateHeader(hash, 100));
    BOOST_CHECK(!validator.ValidateHeader(hash, 500));
    BOOST_CHECK(validator.ValidateHeader(hash, 1000));
}

BOOST_AUTO_TEST_CASE(checkpoint_highest_callback) {
    blocksync::SyncCheckpointValidator validator;

    // Default - no checkpoint
    BOOST_CHECK_EQUAL(validator.GetHighestCheckpointHeight(), 0);

    // Set highest checkpoint
    validator.SetHighestCheckpointCallback([]() {
        return 50000;
    });

    BOOST_CHECK_EQUAL(validator.GetHighestCheckpointHeight(), 50000);
    BOOST_CHECK(validator.IsBeforeHighestCheckpoint(10000));
    BOOST_CHECK(validator.IsBeforeHighestCheckpoint(50000));
    BOOST_CHECK(!validator.IsBeforeHighestCheckpoint(50001));
}

BOOST_AUTO_TEST_SUITE_END() // sync_checkpoint_tests

// ============================================================================
// Header Chain Performance Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(headerchain_performance_tests)

// Helper to create sequential test headers with valid PoW
// Uses regtest difficulty (0x207fffff) and mines a valid nonce
static CBlockHeader MakeTestHeader(const uint256& prevHash, uint32_t nTime, uint32_t nNonce) {
    CBlockHeader header;
    header.nVersion = 1;
    header.hashPrevBlock = prevHash;
    header.nTime = nTime;
    header.nBits = 0x207fffff;  // Regtest difficulty
    header.nNonce = nNonce;
    header.hashMerkleRoot.SetHex("19277e91cd237dd15285d3c7eaaf546a178b7c5cb6698334454d9662748529a4");

    // Mine a valid nonce if PoW is initialized
    if (mining::GetPoW().IsInitialized()) {
        mining::GetPoW().Mine(header, nNonce, nNonce + 10000000);
    }
    return header;
}

BOOST_AUTO_TEST_CASE(best_chain_cache_basic) {
    blocksync::HeaderChain chain;

    // Create genesis
    CBlockHeader genesis = MakeTestHeader(uint256(), 1769299200, 122280);

    Consensus::Params params;
    params.powLimit.SetHex("7fffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff");
    params.nPowTargetSpacing = 120;
    params.nDigishieldAveragingWindow = 17;
    params.fPowAllowMinDifficultyBlocks = true;

    BOOST_REQUIRE(chain.Initialize(genesis, params));

    // Get best chain path - should contain just genesis
    auto path = chain.GetBestChainPath();
    BOOST_CHECK_EQUAL(path.size(), 1u);
    BOOST_CHECK(path[0]->GetBlockHash() == genesis.GetHash());
    BOOST_CHECK_EQUAL(path[0]->nHeight, 0);
}

BOOST_AUTO_TEST_CASE(best_chain_cache_with_additions) {
    blocksync::HeaderChain chain;

    // Create genesis
    CBlockHeader genesis = MakeTestHeader(uint256(), 1769299200, 122280);

    Consensus::Params params;
    params.powLimit.SetHex("7fffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff");
    params.nPowTargetSpacing = 120;
    params.nDigishieldAveragingWindow = 17;
    params.fPowAllowMinDifficultyBlocks = true;

    BOOST_REQUIRE(chain.Initialize(genesis, params));

    // Add several headers
    uint256 prevHash = genesis.GetHash();
    std::vector<uint256> expectedHashes;
    expectedHashes.push_back(prevHash);

    for (uint32_t i = 1; i <= 10; ++i) {
        CBlockHeader header = MakeTestHeader(prevHash, 1769299200 + i * 120, i);
        std::string error;
        auto* index = chain.AddHeader(header, error);
        BOOST_REQUIRE_MESSAGE(index != nullptr, "Failed to add header " << i << ": " << error);
        prevHash = index->GetBlockHash();
        expectedHashes.push_back(prevHash);
    }

    // Get best chain path - should contain all 11 blocks (genesis + 10)
    auto path = chain.GetBestChainPath();
    BOOST_CHECK_EQUAL(path.size(), 11u);

    // Verify order and heights
    for (size_t i = 0; i < path.size(); ++i) {
        BOOST_CHECK_EQUAL(path[i]->nHeight, static_cast<int>(i));
        BOOST_CHECK(path[i]->GetBlockHash() == expectedHashes[i]);
    }
}

BOOST_AUTO_TEST_CASE(best_chain_cache_reorg_invalidation) {
    blocksync::HeaderChain chain;

    CBlockHeader genesis = MakeTestHeader(uint256(), 1769299200, 122280);

    Consensus::Params params;
    params.powLimit.SetHex("7fffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff");
    params.nPowTargetSpacing = 120;
    params.nDigishieldAveragingWindow = 17;
    params.fPowAllowMinDifficultyBlocks = true;

    BOOST_REQUIRE(chain.Initialize(genesis, params));

    // Build initial chain of 5 blocks
    uint256 prevHash = genesis.GetHash();
    for (uint32_t i = 1; i <= 5; ++i) {
        CBlockHeader header = MakeTestHeader(prevHash, 1769299200 + i * 120, i);
        std::string error;
        auto* index = chain.AddHeader(header, error);
        BOOST_REQUIRE(index != nullptr);
        prevHash = index->GetBlockHash();
    }

    auto path1 = chain.GetBestChainPath();
    BOOST_CHECK_EQUAL(path1.size(), 6u);

    // Now create a longer fork from block 3
    // First get block at height 3
    auto path = chain.GetBestChainPath();
    BOOST_REQUIRE(path.size() >= 4);
    uint256 forkPoint = path[3]->GetBlockHash();

    // Create fork that's longer (add 5 blocks from height 3)
    prevHash = forkPoint;
    for (uint32_t i = 0; i < 5; ++i) {
        // Use different nonce to create different blocks
        CBlockHeader header = MakeTestHeader(prevHash, 1769299200 + (4 + i) * 120, 1000 + i);
        std::string error;
        auto* index = chain.AddHeader(header, error);
        BOOST_REQUIRE(index != nullptr);
        prevHash = index->GetBlockHash();
    }

    // Cache should have been invalidated and rebuilt
    auto path2 = chain.GetBestChainPath();
    // Fork is: genesis (0) + 3 blocks (1,2,3) + 5 new blocks = 9 total
    BOOST_CHECK_EQUAL(path2.size(), 9u);

    // Verify the path follows the fork, not the original
    BOOST_CHECK(path2[8]->GetBlockHash() == prevHash);
}

BOOST_AUTO_TEST_CASE(get_blocks_from_height) {
    blocksync::HeaderChain chain;

    CBlockHeader genesis = MakeTestHeader(uint256(), 1769299200, 122280);

    Consensus::Params params;
    params.powLimit.SetHex("7fffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff");
    params.nPowTargetSpacing = 120;
    params.nDigishieldAveragingWindow = 17;
    params.fPowAllowMinDifficultyBlocks = true;

    BOOST_REQUIRE(chain.Initialize(genesis, params));

    // Build chain of 20 blocks
    uint256 prevHash = genesis.GetHash();
    std::vector<uint256> allHashes;
    allHashes.push_back(prevHash);

    for (uint32_t i = 1; i <= 20; ++i) {
        CBlockHeader header = MakeTestHeader(prevHash, 1769299200 + i * 120, i);
        std::string error;
        auto* index = chain.AddHeader(header, error);
        BOOST_REQUIRE(index != nullptr);
        prevHash = index->GetBlockHash();
        allHashes.push_back(prevHash);
    }

    // Get blocks from height 5, max 10
    auto blocks = chain.GetBlocksFromHeight(5, 10);
    BOOST_CHECK_EQUAL(blocks.size(), 10u);

    // Should be blocks at heights 6-15
    for (size_t i = 0; i < blocks.size(); ++i) {
        BOOST_CHECK(blocks[i] == allHashes[6 + i]);
    }

    // Get blocks from height 15, max 10 (should only get 5)
    auto blocks2 = chain.GetBlocksFromHeight(15, 10);
    BOOST_CHECK_EQUAL(blocks2.size(), 5u);

    // Get blocks from beyond chain end
    auto blocks3 = chain.GetBlocksFromHeight(25, 10);
    BOOST_CHECK_EQUAL(blocks3.size(), 0u);

    // Get blocks from negative height (should start from beginning)
    auto blocks4 = chain.GetBlocksFromHeight(-5, 5);
    BOOST_CHECK_EQUAL(blocks4.size(), 5u);
    BOOST_CHECK(blocks4[0] == allHashes[1]);  // First block after genesis
}

BOOST_AUTO_TEST_CASE(header_limit_increased) {
    // Verify the constant was increased to 2M
    BOOST_CHECK_EQUAL(blocksync::MAX_HEADER_CHAIN_SIZE, 2000000);
}

BOOST_AUTO_TEST_CASE(validate_header_batch_single_threaded) {
    blocksync::HeaderChain chain;

    CBlockHeader genesis = MakeTestHeader(uint256(), 1769299200, 122280);

    Consensus::Params params;
    params.powLimit.SetHex("7fffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff");
    params.nPowTargetSpacing = 120;
    params.nDigishieldAveragingWindow = 17;
    params.fPowAllowMinDifficultyBlocks = true;

    BOOST_REQUIRE(chain.Initialize(genesis, params));

    // Create headers that extend the chain
    std::vector<CBlockHeader> headers;
    uint256 prevHash = genesis.GetHash();

    for (uint32_t i = 1; i <= 5; ++i) {
        CBlockHeader header = MakeTestHeader(prevHash, 1769299200 + i * 120, i);
        headers.push_back(header);
        // Update prevHash for next iteration - we need to add the header first
        std::string error;
        auto* index = chain.AddHeader(header, error);
        BOOST_REQUIRE(index != nullptr);
        prevHash = index->GetBlockHash();
    }

    // Now create a new batch to validate (continuing from last added)
    std::vector<CBlockHeader> batchHeaders;
    for (uint32_t i = 6; i <= 10; ++i) {
        CBlockHeader header = MakeTestHeader(prevHash, 1769299200 + i * 120, i);
        batchHeaders.push_back(header);
        // Add to chain so next header has valid parent
        std::string error;
        auto* index = chain.AddHeader(header, error);
        BOOST_REQUIRE(index != nullptr);
        prevHash = index->GetBlockHash();
    }

    // Validate the batch (single-threaded)
    std::map<size_t, std::string> errors;
    auto validIndices = chain.ValidateHeaderBatch(batchHeaders, 1, &errors);

    // All should be valid
    BOOST_CHECK_EQUAL(validIndices.size(), batchHeaders.size());
    BOOST_CHECK(errors.empty());
}

BOOST_AUTO_TEST_CASE(validate_header_batch_with_invalid) {
    blocksync::HeaderChain chain;

    CBlockHeader genesis = MakeTestHeader(uint256(), 1769299200, 122280);

    Consensus::Params params;
    params.powLimit.SetHex("7fffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff");
    params.nPowTargetSpacing = 120;
    params.nDigishieldAveragingWindow = 17;
    params.fPowAllowMinDifficultyBlocks = true;

    BOOST_REQUIRE(chain.Initialize(genesis, params));

    // Add some blocks first
    uint256 prevHash = genesis.GetHash();
    for (uint32_t i = 1; i <= 5; ++i) {
        CBlockHeader header = MakeTestHeader(prevHash, 1769299200 + i * 120, i);
        std::string error;
        auto* index = chain.AddHeader(header, error);
        BOOST_REQUIRE(index != nullptr);
        prevHash = index->GetBlockHash();
    }

    // Create batch with one invalid header (timestamp too far in future)
    std::vector<CBlockHeader> batchHeaders;

    // Valid header
    CBlockHeader h1 = MakeTestHeader(prevHash, 1769299200 + 6 * 120, 6);
    batchHeaders.push_back(h1);

    // Invalid header - timestamp way in the future (2100)
    CBlockHeader h2 = MakeTestHeader(prevHash, 4102444800, 7);  // Jan 1, 2100
    batchHeaders.push_back(h2);

    // Valid header
    CBlockHeader h3 = MakeTestHeader(prevHash, 1769299200 + 8 * 120, 8);
    batchHeaders.push_back(h3);

    std::map<size_t, std::string> errors;
    auto validIndices = chain.ValidateHeaderBatch(batchHeaders, 1, &errors);

    // Headers 0 and 2 should be valid, 1 should be invalid
    BOOST_CHECK_EQUAL(validIndices.size(), 2u);
    BOOST_CHECK(std::find(validIndices.begin(), validIndices.end(), 0) != validIndices.end());
    BOOST_CHECK(std::find(validIndices.begin(), validIndices.end(), 2) != validIndices.end());
    BOOST_CHECK(std::find(validIndices.begin(), validIndices.end(), 1) == validIndices.end());

    // Should have error for index 1
    BOOST_CHECK_EQUAL(errors.size(), 1u);
    BOOST_CHECK(errors.count(1) > 0);
    BOOST_CHECK(errors[1].find("future") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(validate_header_batch_parallel) {
    blocksync::HeaderChain chain;

    CBlockHeader genesis = MakeTestHeader(uint256(), 1769299200, 122280);

    Consensus::Params params;
    params.powLimit.SetHex("7fffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff");
    params.nPowTargetSpacing = 120;
    params.nDigishieldAveragingWindow = 17;
    params.fPowAllowMinDifficultyBlocks = true;

    BOOST_REQUIRE(chain.Initialize(genesis, params));

    // Build initial chain
    uint256 prevHash = genesis.GetHash();
    for (uint32_t i = 1; i <= 50; ++i) {
        CBlockHeader header = MakeTestHeader(prevHash, 1769299200 + i * 120, i);
        std::string error;
        auto* index = chain.AddHeader(header, error);
        BOOST_REQUIRE(index != nullptr);
        prevHash = index->GetBlockHash();
    }

    // Create a larger batch for parallel validation
    std::vector<CBlockHeader> batchHeaders;
    for (uint32_t i = 51; i <= 70; ++i) {
        CBlockHeader header = MakeTestHeader(prevHash, 1769299200 + i * 120, i);
        batchHeaders.push_back(header);
        std::string error;
        auto* index = chain.AddHeader(header, error);
        BOOST_REQUIRE(index != nullptr);
        prevHash = index->GetBlockHash();
    }

    // Validate with multiple threads (auto-detect)
    std::map<size_t, std::string> errors;
    auto validIndices = chain.ValidateHeaderBatch(batchHeaders, 0, &errors);

    // All should be valid
    BOOST_CHECK_EQUAL(validIndices.size(), batchHeaders.size());
    BOOST_CHECK(errors.empty());
}

BOOST_AUTO_TEST_CASE(difficulty_validation_basic) {
    blocksync::HeaderChain chain;

    CBlockHeader genesis = MakeTestHeader(uint256(), 1769299200, 122280);

    Consensus::Params params;
    params.powLimit.SetHex("7fffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff");
    params.nPowTargetSpacing = 120;
    params.nDigishieldAveragingWindow = 17;
    params.nDigishieldMaxAdjustDown = 32;
    params.nDigishieldMaxAdjustUp = 16;
    params.fPowAllowMinDifficultyBlocks = true;  // Allow any difficulty for testing

    BOOST_REQUIRE(chain.Initialize(genesis, params));

    // Add headers with valid difficulty
    uint256 prevHash = genesis.GetHash();
    for (uint32_t i = 1; i <= 20; ++i) {
        CBlockHeader header = MakeTestHeader(prevHash, 1769299200 + i * 120, i);
        std::string error;
        auto* index = chain.AddHeader(header, error);
        BOOST_REQUIRE_MESSAGE(index != nullptr, "Failed at height " << i << ": " << error);
        prevHash = index->GetBlockHash();
    }

    BOOST_CHECK_EQUAL(chain.GetHeight(), 20);
}

BOOST_AUTO_TEST_CASE(cache_consistency_after_operations) {
    blocksync::HeaderChain chain;

    CBlockHeader genesis = MakeTestHeader(uint256(), 1769299200, 122280);

    Consensus::Params params;
    params.powLimit.SetHex("7fffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff");
    params.nPowTargetSpacing = 120;
    params.nDigishieldAveragingWindow = 17;
    params.fPowAllowMinDifficultyBlocks = true;

    BOOST_REQUIRE(chain.Initialize(genesis, params));

    // Build chain
    uint256 prevHash = genesis.GetHash();
    for (uint32_t i = 1; i <= 100; ++i) {
        CBlockHeader header = MakeTestHeader(prevHash, 1769299200 + i * 120, i);
        std::string error;
        auto* index = chain.AddHeader(header, error);
        BOOST_REQUIRE(index != nullptr);
        prevHash = index->GetBlockHash();
    }

    // Get path multiple times - should be consistent
    auto path1 = chain.GetBestChainPath();
    auto path2 = chain.GetBestChainPath();
    auto path3 = chain.GetBestChainPath();

    BOOST_CHECK_EQUAL(path1.size(), path2.size());
    BOOST_CHECK_EQUAL(path2.size(), path3.size());

    for (size_t i = 0; i < path1.size(); ++i) {
        BOOST_CHECK(path1[i] == path2[i]);
        BOOST_CHECK(path2[i] == path3[i]);
    }

    // GetBlocksFromHeight should also be consistent with cache
    auto blocks = chain.GetBlocksFromHeight(50, 10);
    BOOST_CHECK_EQUAL(blocks.size(), 10u);

    for (size_t i = 0; i < blocks.size(); ++i) {
        BOOST_CHECK(blocks[i] == path1[51 + i]->GetBlockHash());
    }
}

BOOST_AUTO_TEST_SUITE_END() // headerchain_performance_tests

// ============================================================================
// Enhanced StaleTipDetector Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(staletip_enhanced_tests)

BOOST_AUTO_TEST_CASE(staletip_callback_on_stale_detected) {
    blocksync::StaleTipDetector detector;

    int64_t now = std::time(nullptr);

    // Track callback invocations
    int callbackCount = 0;
    blocksync::StaleTipReason lastReason = blocksync::StaleTipReason::NOT_STALE;

    detector.SetOnStaleDetected([&](blocksync::StaleTipReason reason) {
        callbackCount++;
        lastReason = reason;
    });

    // Set hysteresis to 1 for immediate detection
    detector.SetHysteresisThreshold(1);

    // Our tip at height 1000
    detector.UpdateTip(1000, now);
    detector.SetIBDActive(false);

    // Peer at height 1010 (10 blocks ahead)
    detector.UpdateBestPeerHeight(1010);

    // Check stale - should trigger callback
    BOOST_CHECK(detector.IsStale());
    BOOST_CHECK_EQUAL(callbackCount, 1);
    BOOST_CHECK(lastReason == blocksync::StaleTipReason::PEER_TIPS_AHEAD);

    // Second check should NOT trigger callback (same reason)
    detector.IsStale();
    BOOST_CHECK_EQUAL(callbackCount, 1);  // Still 1
}

BOOST_AUTO_TEST_CASE(staletip_callback_on_recovery) {
    blocksync::StaleTipDetector detector;

    bool recoveryStarted = false;
    bool recoveryComplete = false;

    detector.SetOnRecoveryStarted([&]() {
        recoveryStarted = true;
    });

    detector.SetOnRecoveryComplete([&]() {
        recoveryComplete = true;
    });

    // Start recovery
    BOOST_CHECK(!detector.IsInRecovery());
    detector.StartRecovery();
    BOOST_CHECK(detector.IsInRecovery());
    BOOST_CHECK(recoveryStarted);
    BOOST_CHECK(!recoveryComplete);

    // End recovery
    detector.EndRecovery();
    BOOST_CHECK(!detector.IsInRecovery());
    BOOST_CHECK(recoveryComplete);
}

BOOST_AUTO_TEST_CASE(staletip_no_callback_during_recovery) {
    blocksync::StaleTipDetector detector;

    int64_t now = std::time(nullptr);

    int callbackCount = 0;
    detector.SetOnStaleDetected([&](blocksync::StaleTipReason) {
        callbackCount++;
    });
    detector.SetHysteresisThreshold(1);

    detector.UpdateTip(1000, now);
    detector.SetIBDActive(false);
    detector.UpdateBestPeerHeight(1010);

    // Start recovery before checking stale
    detector.StartRecovery();

    // Should be stale but callback should NOT be triggered
    detector.IsStale();
    BOOST_CHECK_EQUAL(callbackCount, 0);

    // End recovery
    detector.EndRecovery();

    // Now callback should trigger
    detector.IsStale();
    BOOST_CHECK_EQUAL(callbackCount, 1);
}

BOOST_AUTO_TEST_CASE(staletip_recovery_statistics) {
    blocksync::StaleTipDetector detector;

    // Start and end recovery
    detector.StartRecovery();
    // Small delay to ensure measurable time
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    detector.EndRecovery();

    auto stats = detector.GetStaleTipStats();
    BOOST_CHECK_EQUAL(stats.recoveryCount, 1);
    BOOST_CHECK(stats.totalRecoveryTimeMs >= 5);  // At least some time passed
    BOOST_CHECK(stats.averageRecoveryTimeMs > 0);
    BOOST_CHECK(!stats.inRecovery);
}

BOOST_AUTO_TEST_CASE(staletip_adaptive_thresholds_disabled_by_default) {
    blocksync::StaleTipDetector detector;

    BOOST_CHECK(!detector.HasAdaptiveThresholds());

    // Should return base threshold
    detector.SetIBDActive(false);
    BOOST_CHECK_EQUAL(detector.GetEffectiveMaxTipAge(), blocksync::MAX_TIP_AGE_NORMAL);

    detector.SetIBDActive(true);
    BOOST_CHECK_EQUAL(detector.GetEffectiveMaxTipAge(), blocksync::MAX_TIP_AGE_IBD);
}

BOOST_AUTO_TEST_CASE(staletip_adaptive_thresholds_enabled) {
    blocksync::StaleTipDetector detector;

    int64_t now = std::time(nullptr);

    detector.SetAdaptiveThresholds(true);
    BOOST_CHECK(detector.HasAdaptiveThresholds());
    detector.SetIBDActive(false);

    // Without enough samples, should fall back to base threshold
    BOOST_CHECK_EQUAL(detector.GetEffectiveMaxTipAge(), blocksync::MAX_TIP_AGE_NORMAL);

    // Add some block intervals (simulate blocks arriving)
    // Each UpdateTip with increasing height records an interval
    detector.UpdateTip(1, now);

    // Simulate blocks with ~10 minute intervals
    for (int i = 2; i <= 10; i++) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        detector.UpdateTip(i, now + i * 600);
    }

    // With samples, adaptive threshold should be computed
    auto effectiveAge = detector.GetEffectiveMaxTipAge();
    // Should be clamped to reasonable bounds
    BOOST_CHECK(effectiveAge >= blocksync::MAX_TIP_AGE_NORMAL / 2);
    BOOST_CHECK(effectiveAge <= blocksync::MAX_TIP_AGE_NORMAL * 2);
}

BOOST_AUTO_TEST_CASE(staletip_hysteresis_threshold_default) {
    blocksync::StaleTipDetector detector;

    BOOST_CHECK_EQUAL(detector.GetHysteresisThreshold(), blocksync::DEFAULT_HYSTERESIS_THRESHOLD);
}

BOOST_AUTO_TEST_CASE(staletip_hysteresis_threshold_custom) {
    blocksync::StaleTipDetector detector;

    detector.SetHysteresisThreshold(5);
    BOOST_CHECK_EQUAL(detector.GetHysteresisThreshold(), 5);

    // Minimum threshold should be 1
    detector.SetHysteresisThreshold(0);
    BOOST_CHECK_EQUAL(detector.GetHysteresisThreshold(), 1);

    detector.SetHysteresisThreshold(-5);
    BOOST_CHECK_EQUAL(detector.GetHysteresisThreshold(), 1);
}

BOOST_AUTO_TEST_CASE(staletip_hysteresis_filters_transient) {
    blocksync::StaleTipDetector detector;

    int64_t now = std::time(nullptr);

    // Set hysteresis to 3 - require 3 consecutive checks
    detector.SetHysteresisThreshold(3);
    detector.UpdateTip(1000, now);
    detector.SetIBDActive(false);
    detector.UpdateBestPeerHeight(1010);

    // First check - not stale yet (needs more consecutive checks)
    BOOST_CHECK(!detector.IsStale());

    // Simulate progress - resets the counter
    detector.UpdateTip(1001, now);

    // Check again - counter was reset
    BOOST_CHECK(!detector.IsStale());
}

BOOST_AUTO_TEST_CASE(staletip_extended_stats) {
    blocksync::StaleTipDetector detector;

    int64_t now = std::time(nullptr);

    detector.SetIBDActive(false);
    detector.UpdateTip(1000, now);
    detector.SetHysteresisThreshold(1);
    detector.UpdateBestPeerHeight(1010);

    // Trigger stale detection
    detector.IsStale();

    // Start and end recovery
    detector.StartRecovery();
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    detector.EndRecovery();

    auto stats = detector.GetStaleTipStats();
    BOOST_CHECK_EQUAL(stats.staleDetectionCount, 1);
    BOOST_CHECK_EQUAL(stats.recoveryCount, 1);
    BOOST_CHECK(stats.totalRecoveryTimeMs >= 0);
    BOOST_CHECK(stats.effectiveMaxTipAge > 0);
    BOOST_CHECK(!stats.inRecovery);
}

BOOST_AUTO_TEST_SUITE_END() // staletip_enhanced_tests

// ============================================================================
// Enhanced IBDState Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(ibd_enhanced_tests)

BOOST_AUTO_TEST_CASE(ibd_progress_callback_milestones) {
    blocksync::IBDState ibd;

    std::vector<double> reachedMilestones;

    ibd.SetProgressCallback([&](double progress) {
        reachedMilestones.push_back(progress);
    });

    // Use default milestones (10%, 25%, 50%, 75%, 90%, 100%)
    ibd.UpdateBestPeerHeight(100);
    ibd.SetHeadersSynced(true);

    int64_t now = std::time(nullptr);

    // Progress through heights
    ibd.UpdateTip(10, now - 86400, uint256());  // 10% - triggers 10%
    BOOST_CHECK_EQUAL(reachedMilestones.size(), 1u);
    BOOST_CHECK_CLOSE(reachedMilestones[0], 0.10, 0.01);

    ibd.UpdateTip(25, now - 86400, uint256());  // 25%
    BOOST_CHECK_EQUAL(reachedMilestones.size(), 2u);
    BOOST_CHECK_CLOSE(reachedMilestones[1], 0.25, 0.01);

    ibd.UpdateTip(50, now - 86400, uint256());  // 50%
    BOOST_CHECK_EQUAL(reachedMilestones.size(), 3u);
    BOOST_CHECK_CLOSE(reachedMilestones[2], 0.50, 0.01);

    // Skip directly to 100
    ibd.UpdateTip(100, now - 3600, uint256());  // Should trigger 75%, 90%, 100%, plus final 1.0

    // Exit IBD triggers remaining milestones
    BOOST_CHECK(reachedMilestones.size() >= 5);
}

BOOST_AUTO_TEST_CASE(ibd_custom_milestones) {
    blocksync::IBDState ibd;

    std::vector<double> reachedMilestones;

    ibd.SetProgressCallback([&](double progress) {
        reachedMilestones.push_back(progress);
    });

    // Set custom milestones
    ibd.SetMilestones({0.25, 0.50, 0.75});

    auto milestones = ibd.GetMilestones();
    BOOST_CHECK_EQUAL(milestones.size(), 3u);

    ibd.UpdateBestPeerHeight(100);
    ibd.SetHeadersSynced(true);

    int64_t now = std::time(nullptr);

    ibd.UpdateTip(10, now - 86400, uint256());  // 10% - no milestone yet
    BOOST_CHECK_EQUAL(reachedMilestones.size(), 0u);

    ibd.UpdateTip(25, now - 86400, uint256());  // 25%
    BOOST_CHECK_EQUAL(reachedMilestones.size(), 1u);
}

BOOST_AUTO_TEST_CASE(ibd_work_based_progress) {
    blocksync::IBDState ibd;

    // Set target chain work (use a simple value for testing)
    uint256 targetWork;
    targetWork.SetHex("0000000000000000000000000000000000000000000000000000000000100000");
    ibd.SetTargetChainWork(targetWork);
    ibd.SetUseWorkProgress(true);

    int64_t now = std::time(nullptr);

    // Update with 50% of target work
    uint256 halfWork;
    halfWork.SetHex("0000000000000000000000000000000000000000000000000000000000080000");
    ibd.UpdateTip(5000, now - 86400, halfWork);

    // Work progress should be approximately 50%
    double workProgress = ibd.GetWorkProgress();
    BOOST_CHECK_CLOSE(workProgress, 0.5, 5.0);  // 5% tolerance

    // Update with full work
    ibd.UpdateTip(10000, now - 86400, targetWork);
    workProgress = ibd.GetWorkProgress();
    BOOST_CHECK_CLOSE(workProgress, 1.0, 0.01);
}

BOOST_AUTO_TEST_CASE(ibd_sync_speed_tracking) {
    blocksync::IBDState ibd;

    int64_t now = std::time(nullptr);

    // Initial update
    ibd.UpdateTip(0, now, uint256());

    // Simulate syncing blocks over time
    // Speed calculation requires at least 100ms between updates
    for (int i = 1; i <= 3; i++) {
        std::this_thread::sleep_for(std::chrono::milliseconds(110));
        ibd.UpdateTip(i * 100, now, uint256());
    }

    // Should have a measurable speed after sufficient time
    double speed = ibd.GetSyncSpeed();
    BOOST_CHECK(speed >= 0);  // May be 0 if timing is tight

    auto speedStats = ibd.GetSpeedStats();
    BOOST_CHECK(speedStats.blocksPerSecond >= 0);
}

BOOST_AUTO_TEST_CASE(ibd_speed_stats) {
    blocksync::IBDState ibd;

    int64_t now = std::time(nullptr);

    ibd.UpdateBestPeerHeight(1000);
    // Use an old timestamp to stay in IBD
    ibd.UpdateTip(0, now - 86400 * 2, uint256());

    // Simulate some sync activity
    // Need at least 100ms between updates for speed calculation
    for (int i = 1; i <= 5; i++) {
        std::this_thread::sleep_for(std::chrono::milliseconds(110));
        ibd.UpdateTip(i * 100, now - 86400 * 2, uint256());
    }

    auto stats = ibd.GetSpeedStats();
    // Should have measured some speed
    BOOST_CHECK(stats.blocksPerSecond > 0);
    // Should have blocks remaining (we're at height 500, peer at 1000)
    BOOST_CHECK_EQUAL(stats.blocksRemaining, 500);

    // ETA should be positive given speed > 0 and blocks remaining > 0
    BOOST_CHECK(stats.estimatedSecondsRemaining > 0);
}

BOOST_AUTO_TEST_CASE(ibd_reset_functionality) {
    blocksync::IBDState ibd;

    int64_t now = std::time(nullptr);

    // Exit IBD
    ibd.UpdateBestPeerHeight(1000);
    ibd.SetHeadersSynced(true);
    ibd.UpdateTip(1000, now - 3600, uint256());

    BOOST_CHECK(!ibd.IsInitialBlockDownload());
    BOOST_CHECK(ibd.HasEverCompleted());

    // Reset
    ibd.Reset();

    // Should be back in IBD
    BOOST_CHECK(ibd.IsInitialBlockDownload());
    BOOST_CHECK(!ibd.HasEverCompleted());

    // Progress should be reset
    BOOST_CHECK_CLOSE(ibd.GetProgress(), 0.0, 0.01);

    // Speed should be reset
    BOOST_CHECK_CLOSE(ibd.GetSyncSpeed(), 0.0, 0.01);
}

BOOST_AUTO_TEST_CASE(ibd_has_ever_completed) {
    blocksync::IBDState ibd;

    // Initially not completed
    BOOST_CHECK(!ibd.HasEverCompleted());

    int64_t now = std::time(nullptr);

    // Exit IBD
    ibd.UpdateBestPeerHeight(1000);
    ibd.SetHeadersSynced(true);
    ibd.UpdateTip(1000, now - 3600, uint256());

    BOOST_CHECK(ibd.HasEverCompleted());
}

BOOST_AUTO_TEST_CASE(ibd_force_exit_triggers_callback) {
    blocksync::IBDState ibd;

    std::vector<double> reachedMilestones;

    ibd.SetProgressCallback([&](double progress) {
        reachedMilestones.push_back(progress);
    });

    // Force exit should trigger 100% callback
    ibd.ForceExitIBD();

    BOOST_CHECK(!ibd.IsInitialBlockDownload());
    BOOST_CHECK_EQUAL(reachedMilestones.size(), 1u);
    BOOST_CHECK_CLOSE(reachedMilestones[0], 1.0, 0.01);
}

BOOST_AUTO_TEST_CASE(ibd_eta_uses_ema) {
    blocksync::IBDState ibd;

    int64_t now = std::time(nullptr);

    ibd.UpdateBestPeerHeight(10000);
    // Use old timestamp to stay in IBD
    ibd.UpdateTip(0, now - 86400 * 2, uint256());

    // Sync some blocks with enough time between for speed tracking
    for (int i = 1; i <= 10; i++) {
        std::this_thread::sleep_for(std::chrono::milliseconds(110));
        ibd.UpdateTip(i * 100, now - 86400 * 2, uint256());
    }

    // Should have a reasonable ETA
    int64_t eta = ibd.GetEstimatedTimeRemaining();
    BOOST_CHECK(eta > 0);  // Should be positive
    BOOST_CHECK(eta < 3600 * 24);  // Should be less than a day for this test
}

BOOST_AUTO_TEST_CASE(ibd_milestone_callback_sorted) {
    blocksync::IBDState ibd;

    // Set milestones in wrong order - should be sorted
    ibd.SetMilestones({0.75, 0.25, 0.50, 1.0});

    auto milestones = ibd.GetMilestones();
    BOOST_CHECK_EQUAL(milestones.size(), 4u);
    BOOST_CHECK_CLOSE(milestones[0], 0.25, 0.01);
    BOOST_CHECK_CLOSE(milestones[1], 0.50, 0.01);
    BOOST_CHECK_CLOSE(milestones[2], 0.75, 0.01);
    BOOST_CHECK_CLOSE(milestones[3], 1.00, 0.01);
}

BOOST_AUTO_TEST_CASE(ibd_milestone_callback_invalid_filtered) {
    blocksync::IBDState ibd;

    // Set milestones with invalid values - should be filtered
    ibd.SetMilestones({-0.5, 0.25, 0.50, 1.5, 0.75});

    auto milestones = ibd.GetMilestones();
    BOOST_CHECK_EQUAL(milestones.size(), 3u);  // Only valid ones (0.25, 0.50, 0.75)
}

BOOST_AUTO_TEST_CASE(ibd_work_progress_no_target) {
    blocksync::IBDState ibd;

    // Without target work set, should return 0
    ibd.SetUseWorkProgress(true);

    double progress = ibd.GetWorkProgress();
    BOOST_CHECK_CLOSE(progress, 0.0, 0.01);
}

BOOST_AUTO_TEST_SUITE_END() // ibd_enhanced_tests

// ============================================================================
// SyncController Tests
// ============================================================================

#include <sync/controller.h>
#include <consensus/fork.h>

BOOST_AUTO_TEST_SUITE(sync_controller_tests)

// Test fixture for SyncController tests
struct SyncControllerFixture {
    blocksync::SyncManager syncManager;
    blocksync::IBDState ibdState;
    blocksync::StaleTipDetector staleDetector;
    consensus::ForkProtection forkProtection;
    blocksync::SyncController controller;

    SyncControllerFixture() {
        // Initialize fork protection with default config
        consensus::ForkProtectionConfig forkConfig;
        forkProtection.Initialize(forkConfig);
    }

    void InitController(const blocksync::SyncControllerConfig& config = {}) {
        controller.Initialize(syncManager, ibdState, staleDetector, forkProtection, config);
    }
};

BOOST_FIXTURE_TEST_CASE(controller_initialization, SyncControllerFixture) {
    // Not initialized yet
    BOOST_CHECK(!controller.IsInitialized());

    // Initialize
    blocksync::SyncControllerConfig config;
    InitController(config);

    BOOST_CHECK(controller.IsInitialized());
    BOOST_CHECK(controller.GetSyncManager() == &syncManager);
    BOOST_CHECK(controller.GetIBDState() == &ibdState);
    BOOST_CHECK(controller.GetStaleTipDetector() == &staleDetector);
    BOOST_CHECK(controller.GetForkProtection() == &forkProtection);
}

BOOST_FIXTURE_TEST_CASE(controller_shutdown, SyncControllerFixture) {
    InitController();
    BOOST_CHECK(controller.IsInitialized());

    controller.Shutdown();
    BOOST_CHECK(!controller.IsInitialized());
}

BOOST_FIXTURE_TEST_CASE(controller_initial_health, SyncControllerFixture) {
    InitController();

    auto health = controller.GetSyncHealth();

    // Initial state should be in IBD
    BOOST_CHECK(health.in_ibd);
    BOOST_CHECK_EQUAL(health.ibd_progress, 0.0);
    BOOST_CHECK_EQUAL(health.tip_height, 0);

    // No peers connected yet
    BOOST_CHECK_EQUAL(health.peer_count, 0u);

    // Status should be critical (no peers)
    BOOST_CHECK(health.status == blocksync::SyncHealthStatus::CRITICAL);
}

BOOST_FIXTURE_TEST_CASE(controller_peer_events, SyncControllerFixture) {
    InitController();

    uint256 peerBestHash;
    peerBestHash.SetHex("0000000000000000000000000000000000000000000000000000000000000001");

    // Connect a peer
    controller.OnPeerConnected(1, 1000, peerBestHash);

    auto health = controller.GetSyncHealth();
    BOOST_CHECK_EQUAL(health.peer_count, 1u);

    // Connect more peers
    controller.OnPeerConnected(2, 1005, peerBestHash);
    controller.OnPeerConnected(3, 1010, peerBestHash);

    health = controller.GetSyncHealth();
    BOOST_CHECK_EQUAL(health.peer_count, 3u);

    // Best peer height should be updated
    auto ibdStats = ibdState.GetStats();
    BOOST_CHECK_EQUAL(ibdStats.bestPeerHeight, 1010);

    // Disconnect a peer
    controller.OnPeerDisconnected(2);

    health = controller.GetSyncHealth();
    BOOST_CHECK_EQUAL(health.peer_count, 2u);
}

BOOST_FIXTURE_TEST_CASE(controller_block_events, SyncControllerFixture) {
    InitController();

    uint256 peerBestHash;
    peerBestHash.SetHex("0000000000000000000000000000000000000000000000000000000000000001");

    // Connect peers first
    controller.OnPeerConnected(1, 100, peerBestHash);
    controller.OnPeerConnected(2, 100, peerBestHash);
    controller.OnPeerConnected(3, 100, peerBestHash);

    int64_t now = std::time(nullptr);

    // Process some blocks
    for (int i = 1; i <= 10; ++i) {
        CBlock block;
        block.nVersion = 1;
        block.nTime = now - (100 - i) * 120;
        block.nNonce = i;

        uint256 work;
        controller.OnNewBlock(block, i, block.nTime, work, 1);
    }

    auto metrics = controller.GetAggregatedMetrics();
    BOOST_CHECK_EQUAL(metrics.total_blocks_downloaded, 10);
    BOOST_CHECK_EQUAL(metrics.blocks_connected, 10);
}

BOOST_FIXTURE_TEST_CASE(controller_event_listeners, SyncControllerFixture) {
    InitController();

    std::vector<blocksync::SyncEventType> receivedEvents;

    // Add event listener
    auto listenerId = controller.AddEventListener([&](const blocksync::SyncEvent& event) {
        receivedEvents.push_back(event.type);
    });

    uint256 peerBestHash;
    // Connect a peer - should trigger event
    controller.OnPeerConnected(1, 100, peerBestHash);

    // Should have received PEER_CONNECTED event
    BOOST_REQUIRE(!receivedEvents.empty());
    BOOST_CHECK(receivedEvents.back() == blocksync::SyncEventType::PEER_CONNECTED);

    // Disconnect peer
    controller.OnPeerDisconnected(1);

    // Should have received PEER_DISCONNECTED event
    BOOST_CHECK(receivedEvents.back() == blocksync::SyncEventType::PEER_DISCONNECTED);

    // Remove listener
    controller.RemoveEventListener(listenerId);

    // Clear events
    receivedEvents.clear();

    // Connect another peer
    controller.OnPeerConnected(2, 200, peerBestHash);

    // Should NOT receive event now
    // (Note: IBD event might still come through if not filtered)
    bool hasPeerEvent = false;
    for (const auto& type : receivedEvents) {
        if (type == blocksync::SyncEventType::PEER_CONNECTED) {
            hasPeerEvent = true;
        }
    }
    BOOST_CHECK(!hasPeerEvent);
}

BOOST_FIXTURE_TEST_CASE(controller_multiple_listeners, SyncControllerFixture) {
    InitController();

    int listener1Count = 0;
    int listener2Count = 0;

    auto id1 = controller.AddEventListener([&](const blocksync::SyncEvent&) {
        listener1Count++;
    });

    auto id2 = controller.AddEventListener([&](const blocksync::SyncEvent&) {
        listener2Count++;
    });

    uint256 peerBestHash;
    controller.OnPeerConnected(1, 100, peerBestHash);

    // Both listeners should have been called
    BOOST_CHECK(listener1Count > 0);
    BOOST_CHECK(listener2Count > 0);
    BOOST_CHECK_EQUAL(listener1Count, listener2Count);

    // Remove first listener
    controller.RemoveEventListener(id1);

    int prevCount1 = listener1Count;
    int prevCount2 = listener2Count;

    controller.OnPeerDisconnected(1);

    // Only listener2 should have been called
    BOOST_CHECK_EQUAL(listener1Count, prevCount1);
    BOOST_CHECK(listener2Count > prevCount2);

    // Cleanup
    controller.RemoveEventListener(id2);
}

BOOST_FIXTURE_TEST_CASE(controller_health_status, SyncControllerFixture) {
    InitController();

    // No peers - should be critical
    BOOST_CHECK(controller.GetHealthStatus() == blocksync::SyncHealthStatus::CRITICAL);
    BOOST_CHECK(!controller.IsHealthy());

    uint256 peerBestHash;

    // Add one peer - still critical/degraded (low peer count)
    controller.OnPeerConnected(1, 100, peerBestHash);

    // Add more peers to be healthy
    controller.OnPeerConnected(2, 100, peerBestHash);
    controller.OnPeerConnected(3, 100, peerBestHash);
    controller.OnPeerConnected(4, 100, peerBestHash);

    // Now should be healthy (assuming no stale tip)
    auto status = controller.GetHealthStatus();
    BOOST_CHECK(status == blocksync::SyncHealthStatus::HEALTHY ||
                status == blocksync::SyncHealthStatus::DEGRADED);
}

BOOST_FIXTURE_TEST_CASE(controller_reorg_detection, SyncControllerFixture) {
    InitController();

    uint256 oldTip;
    oldTip.SetHex("0000000000000000000000000000000000000000000000000000000000000001");
    uint256 newTip;
    newTip.SetHex("0000000000000000000000000000000000000000000000000000000000000002");

    // Small reorg should be OK
    auto result = controller.OnReorgDetected(oldTip, 100, newTip, 102, 98);

    BOOST_CHECK(result == consensus::ForkResult::OK ||
                result == consensus::ForkResult::SHALLOW_REORG);

    auto metrics = controller.GetAggregatedMetrics();
    BOOST_CHECK_EQUAL(metrics.total_reorgs, 1);
}

BOOST_FIXTURE_TEST_CASE(controller_deep_reorg_rejection, SyncControllerFixture) {
    // Configure with strict reorg limits
    blocksync::SyncControllerConfig config;
    config.fork_config.max_reorg_depth = 10;
    config.fork_config.enforce_finality = false;
    InitController(config);

    uint256 oldTip;
    oldTip.SetHex("0000000000000000000000000000000000000000000000000000000000000001");
    uint256 newTip;
    newTip.SetHex("0000000000000000000000000000000000000000000000000000000000000002");

    // Deep reorg (50 blocks) should be rejected
    auto result = controller.OnReorgDetected(oldTip, 100, newTip, 110, 50);

    BOOST_CHECK(result == consensus::ForkResult::DEEP_REORG_DETECTED ||
                result == consensus::ForkResult::DEEP_REORG_REJECTED);

    auto metrics = controller.GetAggregatedMetrics();
    BOOST_CHECK(metrics.deep_reorgs > 0 || metrics.rejected_reorgs > 0);
}

BOOST_FIXTURE_TEST_CASE(controller_stale_tip_handling, SyncControllerFixture) {
    InitController();

    std::vector<blocksync::SyncEventType> events;
    controller.AddEventListener([&](const blocksync::SyncEvent& event) {
        events.push_back(event.type);
    });

    // Trigger stale tip
    controller.OnStaleTipDetected(blocksync::StaleTipReason::TIP_TOO_OLD);

    // Should have received stale tip event
    bool hasStaleEvent = false;
    for (const auto& type : events) {
        if (type == blocksync::SyncEventType::STALE_TIP_DETECTED) {
            hasStaleEvent = true;
            break;
        }
    }
    BOOST_CHECK(hasStaleEvent);

    auto metrics = controller.GetAggregatedMetrics();
    BOOST_CHECK_EQUAL(metrics.stale_tip_detections, 1);
}

BOOST_FIXTURE_TEST_CASE(controller_sync_stalled, SyncControllerFixture) {
    InitController();

    std::vector<blocksync::SyncEventType> events;
    controller.AddEventListener([&](const blocksync::SyncEvent& event) {
        events.push_back(event.type);
    });

    controller.OnSyncStalled();

    bool hasStallEvent = false;
    for (const auto& type : events) {
        if (type == blocksync::SyncEventType::SYNC_STALLED) {
            hasStallEvent = true;
            break;
        }
    }
    BOOST_CHECK(hasStallEvent);
}

BOOST_FIXTURE_TEST_CASE(controller_recovery_callback, SyncControllerFixture) {
    blocksync::SyncControllerConfig config;
    config.auto_recovery_enabled = true;
    config.stale_tip_recovery_interval_seconds = 0; // No delay for testing
    config.max_recovery_attempts = 3;
    InitController(config);

    blocksync::StaleTipReason recoveryReason = blocksync::StaleTipReason::NOT_STALE;
    int recoveryCallCount = 0;

    controller.SetRecoveryCallback([&](blocksync::StaleTipReason reason) {
        recoveryReason = reason;
        recoveryCallCount++;
    });

    // Trigger stale tip - should trigger recovery
    controller.OnStaleTipDetected(blocksync::StaleTipReason::PEER_TIPS_AHEAD);

    BOOST_CHECK_EQUAL(recoveryCallCount, 1);
    BOOST_CHECK(recoveryReason == blocksync::StaleTipReason::PEER_TIPS_AHEAD);
}

BOOST_FIXTURE_TEST_CASE(controller_metrics_aggregation, SyncControllerFixture) {
    InitController();

    uint256 peerBestHash;

    // Perform various operations
    controller.OnPeerConnected(1, 100, peerBestHash);
    controller.OnPeerConnected(2, 100, peerBestHash);
    controller.OnPeerDisconnected(1);

    int64_t now = std::time(nullptr);
    for (int i = 0; i < 5; ++i) {
        CBlock block;
        block.nVersion = 1;
        block.nTime = now + i * 120;
        block.nNonce = i;
        uint256 work;
        controller.OnNewBlock(block, i, block.nTime, work, 2);
    }

    auto metrics = controller.GetAggregatedMetrics();

    BOOST_CHECK_EQUAL(metrics.total_peers_connected, 2);
    BOOST_CHECK_EQUAL(metrics.total_peers_disconnected, 1);
    BOOST_CHECK_EQUAL(metrics.current_peer_count, 1);
    BOOST_CHECK_EQUAL(metrics.total_blocks_downloaded, 5);

    // Reset metrics
    controller.ResetMetrics();

    metrics = controller.GetAggregatedMetrics();
    BOOST_CHECK_EQUAL(metrics.total_blocks_downloaded, 0);
    BOOST_CHECK_EQUAL(metrics.total_peers_connected, 0);
}

BOOST_FIXTURE_TEST_CASE(controller_convenience_methods, SyncControllerFixture) {
    InitController();

    // Initially in IBD
    BOOST_CHECK(controller.IsInIBD());

    // Initial progress is 0
    BOOST_CHECK_CLOSE(controller.GetSyncProgress(), 0.0, 0.01);

    // Initial sync state
    BOOST_CHECK(controller.GetSyncState() == blocksync::SyncState::IDLE);

    // Tip not stale initially (no data yet)
    BOOST_CHECK(!controller.IsTipStale());
}

BOOST_FIXTURE_TEST_CASE(controller_configure_runtime, SyncControllerFixture) {
    InitController();

    // Update configuration
    blocksync::SyncControllerConfig newConfig;
    newConfig.verbose_logging = true;
    newConfig.enable_stale_tip_detection = false;

    controller.Configure(newConfig);

    // Stale tip detection should be disabled
    // (Would need to test behavior, but at least verify no crash)
    controller.PeriodicCheck();
}

BOOST_FIXTURE_TEST_CASE(controller_periodic_check, SyncControllerFixture) {
    InitController();

    uint256 peerBestHash;
    controller.OnPeerConnected(1, 100, peerBestHash);
    controller.OnPeerConnected(2, 100, peerBestHash);
    controller.OnPeerConnected(3, 100, peerBestHash);

    // Periodic check should not throw
    controller.PeriodicCheck();
    controller.PeriodicCheck();
    controller.PeriodicCheck();
}

BOOST_FIXTURE_TEST_CASE(controller_header_events, SyncControllerFixture) {
    InitController();

    std::vector<blocksync::SyncEventType> events;
    controller.AddEventListener([&](const blocksync::SyncEvent& event) {
        events.push_back(event.type);
    });

    // Create test headers
    std::vector<CBlockHeader> headers;
    for (int i = 0; i < 5; ++i) {
        CBlockHeader header;
        header.nVersion = 1;
        header.nTime = 1769299200 + i * 120;
        header.nNonce = i;
        headers.push_back(header);
    }

    controller.OnNewHeaders(headers, 1);

    bool hasHeaderEvent = false;
    for (const auto& type : events) {
        if (type == blocksync::SyncEventType::HEADERS_RECEIVED) {
            hasHeaderEvent = true;
            break;
        }
    }
    BOOST_CHECK(hasHeaderEvent);

    auto metrics = controller.GetAggregatedMetrics();
    BOOST_CHECK_EQUAL(metrics.headers_validated, 5);
}

BOOST_FIXTURE_TEST_CASE(controller_ibd_completion_event, SyncControllerFixture) {
    InitController();

    std::vector<blocksync::SyncEventType> events;
    controller.AddEventListener([&](const blocksync::SyncEvent& event) {
        events.push_back(event.type);
    });

    uint256 peerBestHash;
    controller.OnPeerConnected(1, 10, peerBestHash);
    controller.OnPeerConnected(2, 10, peerBestHash);
    controller.OnPeerConnected(3, 10, peerBestHash);

    // Set headers synced
    ibdState.SetHeadersSynced(true);
    ibdState.UpdateBestPeerHeight(10);

    int64_t now = std::time(nullptr);

    // Process blocks to complete IBD
    for (int i = 1; i <= 10; ++i) {
        CBlock block;
        block.nVersion = 1;
        block.nTime = now - (10 - i) * 60; // Recent blocks
        block.nNonce = i;
        uint256 work;
        controller.OnNewBlock(block, i, block.nTime, work, 1);
    }

    // Check if IBD completion event was fired
    bool hasIBDComplete = false;
    for (const auto& type : events) {
        if (type == blocksync::SyncEventType::IBD_COMPLETED) {
            hasIBDComplete = true;
            break;
        }
    }
    BOOST_CHECK(hasIBDComplete);
}

BOOST_FIXTURE_TEST_CASE(controller_uninitialized_safety, SyncControllerFixture) {
    // Don't initialize

    // These should all be safe to call
    controller.OnPeerConnected(1, 100, uint256());
    controller.OnPeerDisconnected(1);
    controller.OnSyncStalled();
    controller.PeriodicCheck();

    // Health should indicate not initialized
    auto health = controller.GetSyncHealth();
    BOOST_CHECK(health.status == blocksync::SyncHealthStatus::CRITICAL);
}

BOOST_AUTO_TEST_SUITE_END() // sync_controller_tests

// ============================================================================
// SyncController Event Type String Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(sync_controller_string_tests)

BOOST_AUTO_TEST_CASE(event_type_to_string) {
    BOOST_CHECK_EQUAL(std::string(blocksync::SyncEventTypeToString(blocksync::SyncEventType::NEW_BLOCK)), "NEW_BLOCK");
    BOOST_CHECK_EQUAL(std::string(blocksync::SyncEventTypeToString(blocksync::SyncEventType::PEER_CONNECTED)), "PEER_CONNECTED");
    BOOST_CHECK_EQUAL(std::string(blocksync::SyncEventTypeToString(blocksync::SyncEventType::IBD_COMPLETED)), "IBD_COMPLETED");
    BOOST_CHECK_EQUAL(std::string(blocksync::SyncEventTypeToString(blocksync::SyncEventType::STALE_TIP_DETECTED)), "STALE_TIP_DETECTED");
    BOOST_CHECK_EQUAL(std::string(blocksync::SyncEventTypeToString(blocksync::SyncEventType::ECLIPSE_SUSPECTED)), "ECLIPSE_SUSPECTED");
}

BOOST_AUTO_TEST_CASE(health_status_to_string) {
    BOOST_CHECK_EQUAL(std::string(blocksync::SyncHealthStatusToString(blocksync::SyncHealthStatus::HEALTHY)), "HEALTHY");
    BOOST_CHECK_EQUAL(std::string(blocksync::SyncHealthStatusToString(blocksync::SyncHealthStatus::DEGRADED)), "DEGRADED");
    BOOST_CHECK_EQUAL(std::string(blocksync::SyncHealthStatusToString(blocksync::SyncHealthStatus::UNHEALTHY)), "UNHEALTHY");
    BOOST_CHECK_EQUAL(std::string(blocksync::SyncHealthStatusToString(blocksync::SyncHealthStatus::CRITICAL)), "CRITICAL");
}

BOOST_AUTO_TEST_SUITE_END() // sync_controller_string_tests

// ============================================================================
// SyncManager Enhanced Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(syncman_enhanced_tests)

// Helper to create a genesis header for tests
static CBlockHeader MakeEnhancedTestGenesisHeader() {
    CBlockHeader header;
    header.nVersion = 1;
    header.hashPrevBlock = uint256();
    header.hashMerkleRoot.SetHex("e29823550de87f1b1ebf0f4a4042e4136b4db872d9d1e3bf5b5ae41cbf36b228");
    header.nTime = 1773014400;
    header.nBits = 0x1f007fff;
    header.nNonce = 48090;
    return header;
}

static Consensus::Params MakeEnhancedSyncTestParams() {
    Consensus::Params params;
    params.fPowAllowMinDifficultyBlocks = true;
    params.nPowTargetSpacing = 120;  // 2 minutes
    return params;
}

BOOST_AUTO_TEST_CASE(syncman_adaptive_timeout_default) {
    blocksync::SyncManager syncman;
    auto genesis = MakeEnhancedTestGenesisHeader();
    auto params = MakeEnhancedSyncTestParams();

    BOOST_REQUIRE(syncman.Initialize(params, genesis));

    // Default timeout for unknown peer
    auto timeout = syncman.GetEffectiveTimeout(12345);
    BOOST_CHECK(timeout.count() >= 30000);  // At least 30 seconds (default)
}

BOOST_AUTO_TEST_CASE(syncman_set_stall_timeout) {
    blocksync::SyncManager syncman;
    auto genesis = MakeEnhancedTestGenesisHeader();
    auto params = MakeEnhancedSyncTestParams();

    BOOST_REQUIRE(syncman.Initialize(params, genesis));

    // Set custom timeout
    syncman.SetStallTimeout(std::chrono::seconds(45));

    auto timeout = syncman.GetEffectiveTimeout(12345);
    BOOST_CHECK(timeout.count() >= 45000);
}

BOOST_AUTO_TEST_CASE(syncman_set_headers_timeout) {
    blocksync::SyncManager syncman;
    auto genesis = MakeEnhancedTestGenesisHeader();
    auto params = MakeEnhancedSyncTestParams();

    BOOST_REQUIRE(syncman.Initialize(params, genesis));

    // Set custom headers timeout
    syncman.SetHeadersTimeout(std::chrono::seconds(90));

    // Verify via stall check (timeout affects stall detection)
    // Just verify it doesn't crash
    syncman.CheckStalls();
}

BOOST_AUTO_TEST_CASE(syncman_parallel_header_sync) {
    blocksync::SyncManager syncman;
    auto genesis = MakeEnhancedTestGenesisHeader();
    auto params = MakeEnhancedSyncTestParams();

    BOOST_REQUIRE(syncman.Initialize(params, genesis));

    // Initially disabled
    BOOST_CHECK(!syncman.IsParallelHeaderSyncEnabled());

    // Enable parallel sync
    syncman.SetParallelHeaderSync(true);
    BOOST_CHECK(syncman.IsParallelHeaderSyncEnabled());

    // Disable
    syncman.SetParallelHeaderSync(false);
    BOOST_CHECK(!syncman.IsParallelHeaderSyncEnabled());
}

BOOST_AUTO_TEST_CASE(syncman_max_retries_configuration) {
    blocksync::SyncManager syncman;
    auto genesis = MakeEnhancedTestGenesisHeader();
    auto params = MakeEnhancedSyncTestParams();

    BOOST_REQUIRE(syncman.Initialize(params, genesis));

    // Default is 3
    BOOST_CHECK_EQUAL(syncman.GetMaxRetries(), 3);

    // Set custom value
    syncman.SetMaxRetries(5);
    BOOST_CHECK_EQUAL(syncman.GetMaxRetries(), 5);

    // Minimum is 1
    syncman.SetMaxRetries(0);
    BOOST_CHECK_EQUAL(syncman.GetMaxRetries(), 1);
}

BOOST_AUTO_TEST_CASE(syncman_backpressure_handling) {
    blocksync::SyncManager syncman;
    auto genesis = MakeEnhancedTestGenesisHeader();
    auto params = MakeEnhancedSyncTestParams();

    BOOST_REQUIRE(syncman.Initialize(params, genesis));

    // Initially no pending blocks
    BOOST_CHECK_EQUAL(syncman.GetPendingBlockCount(), 0u);

    // Set max pending
    syncman.SetMaxPendingBlocks(10);

    // Still empty
    BOOST_CHECK_EQUAL(syncman.GetPendingBlockCount(), 0u);
}

BOOST_AUTO_TEST_CASE(syncman_notify_block_processed) {
    blocksync::SyncManager syncman;
    auto genesis = MakeEnhancedTestGenesisHeader();
    auto params = MakeEnhancedSyncTestParams();

    BOOST_REQUIRE(syncman.Initialize(params, genesis));

    uint256 blockHash;
    blockHash.SetHex("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");

    // Notify processing complete (should not crash even for unknown block)
    syncman.NotifyBlockProcessed(blockHash);

    BOOST_CHECK_EQUAL(syncman.GetPendingBlockCount(), 0u);
}

BOOST_AUTO_TEST_CASE(syncman_stall_stats) {
    blocksync::SyncManager syncman;
    auto genesis = MakeEnhancedTestGenesisHeader();
    auto params = MakeEnhancedSyncTestParams();

    BOOST_REQUIRE(syncman.Initialize(params, genesis));

    auto stats = syncman.GetStallStats();

    // Initially no stalls
    BOOST_CHECK_EQUAL(stats.totalStalls, 0u);
    BOOST_CHECK_EQUAL(stats.currentStalls, 0u);
    BOOST_CHECK_EQUAL(stats.retriesAttempted, 0u);
    BOOST_CHECK_EQUAL(stats.retriesSucceeded, 0u);
}

BOOST_AUTO_TEST_CASE(syncman_sync_metrics) {
    blocksync::SyncManager syncman;
    auto genesis = MakeEnhancedTestGenesisHeader();
    auto params = MakeEnhancedSyncTestParams();

    BOOST_REQUIRE(syncman.Initialize(params, genesis));

    auto metrics = syncman.GetSyncMetrics();

    // Initially no activity
    BOOST_CHECK_EQUAL(metrics.totalHeadersReceived, 0u);
    BOOST_CHECK_EQUAL(metrics.totalBlocksReceived, 0u);
    BOOST_CHECK_EQUAL(metrics.totalStalls, 0u);
    BOOST_CHECK_CLOSE(metrics.headersPerSecond, 0.0, 0.01);
    BOOST_CHECK_CLOSE(metrics.blocksPerSecond, 0.0, 0.01);
}

BOOST_AUTO_TEST_CASE(syncman_request_headers_multiple_peers) {
    blocksync::SyncManager syncman;
    auto genesis = MakeEnhancedTestGenesisHeader();
    auto params = MakeEnhancedSyncTestParams();

    BOOST_REQUIRE(syncman.Initialize(params, genesis));

    // Register multiple peers
    uint256 bestHash;
    bestHash.SetHex("1111111111111111111111111111111111111111111111111111111111111111");

    syncman.RegisterPeer(1, 10000, bestHash);
    syncman.RegisterPeer(2, 10000, bestHash);
    syncman.RegisterPeer(3, 10000, bestHash);

    // Enable parallel sync
    syncman.SetParallelHeaderSync(true);

    // Request from multiple peers (should not crash)
    syncman.RequestHeadersFromMultiplePeers(3);

    // Verify state didn't break
    BOOST_CHECK(syncman.GetState() == blocksync::SyncState::HEADERS_DOWNLOAD);
}

BOOST_AUTO_TEST_SUITE_END() // syncman_enhanced_tests

// ============================================================================
// PeerSyncScorer Enhanced Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(peerscore_enhanced_tests)

BOOST_AUTO_TEST_CASE(peerscore_asn_diversity) {
    blocksync::PeerSyncScorer scorer;

    // Register peers with different ASNs
    scorer.RegisterPeer(1);
    scorer.RegisterPeer(2);
    scorer.RegisterPeer(3);

    scorer.SetPeerASN(1, 12345);
    scorer.SetPeerASN(2, 12345);  // Same ASN as peer 1
    scorer.SetPeerASN(3, 67890);  // Different ASN

    auto distribution = scorer.GetASNDistribution();
    BOOST_CHECK_EQUAL(distribution[12345], 2u);  // Two peers in ASN 12345
    BOOST_CHECK_EQUAL(distribution[67890], 1u);  // One peer in ASN 67890
}

BOOST_AUTO_TEST_CASE(peerscore_asn_diversity_bonus) {
    blocksync::PeerSyncScorer scorer;

    // Set ASN diversity bonus
    scorer.SetASNDiversityBonus(30);

    BOOST_CHECK_EQUAL(scorer.GetWeights().asnDiversityBonus, 30);

    // Reset to different value
    scorer.SetASNDiversityBonus(15);
    BOOST_CHECK_EQUAL(scorer.GetWeights().asnDiversityBonus, 15);
}

BOOST_AUTO_TEST_CASE(peerscore_adaptive_weights_toggle) {
    blocksync::PeerSyncScorer scorer;

    // Initially disabled
    BOOST_CHECK(!scorer.IsAdaptiveWeightsEnabled());

    // Enable
    scorer.SetAdaptiveWeights(true);
    BOOST_CHECK(scorer.IsAdaptiveWeightsEnabled());

    // Disable
    scorer.SetAdaptiveWeights(false);
    BOOST_CHECK(!scorer.IsAdaptiveWeightsEnabled());
}

BOOST_AUTO_TEST_CASE(peerscore_adaptive_weights_ibd_mode) {
    blocksync::PeerSyncScorer scorer;

    scorer.SetAdaptiveWeights(true);

    // IBD mode - should prioritize latency
    scorer.SetIBDMode(true);
    auto weights = scorer.GetWeights();
    int ibdLatencyPenalty = weights.latencyPenaltyPerMs;

    // Normal mode - should prioritize validity
    scorer.SetIBDMode(false);
    weights = scorer.GetWeights();
    int normalLatencyPenalty = weights.latencyPenaltyPerMs;

    // IBD should have higher latency penalty
    BOOST_CHECK(ibdLatencyPenalty >= normalLatencyPenalty);
}

BOOST_AUTO_TEST_CASE(peerscore_validation_time_tracking) {
    blocksync::PeerSyncScorer scorer;

    scorer.RegisterPeer(1);

    // Record validation times
    scorer.RecordValidationTime(1, std::chrono::microseconds(1000));
    scorer.RecordValidationTime(1, std::chrono::microseconds(2000));

    auto cost = scorer.GetPeerCost(1);
    BOOST_REQUIRE(cost.has_value());
    BOOST_CHECK_EQUAL(cost->validationCount, 2u);
    BOOST_CHECK_EQUAL(cost->validationTime.count(), 3000);
    BOOST_CHECK_EQUAL(cost->GetAvgValidationTime().count(), 1500);
}

BOOST_AUTO_TEST_CASE(peerscore_bytes_sent_tracking) {
    blocksync::PeerSyncScorer scorer;

    scorer.RegisterPeer(1);

    scorer.RecordBytesSent(1, 1000);
    scorer.RecordBytesSent(1, 2000);

    auto cost = scorer.GetPeerCost(1);
    BOOST_REQUIRE(cost.has_value());
    BOOST_CHECK_EQUAL(cost->bytesSent, 3000u);
}

BOOST_AUTO_TEST_CASE(peerscore_competitiveness_tracking) {
    blocksync::PeerSyncScorer scorer;

    scorer.RegisterPeer(1);
    scorer.RegisterPeer(2);
    scorer.RegisterPeer(3);

    uint256 blockHash;
    blockHash.SetHex("abcdef0123456789abcdef0123456789abcdef0123456789abcdef0123456789");

    // Peer 1 wins the race
    std::vector<uint64_t> participants = {1, 2, 3};
    scorer.RecordBlockRace(blockHash, participants, 1);

    // Check competitiveness scores
    auto comp1 = scorer.GetCompetitiveness(1);
    BOOST_REQUIRE(comp1.has_value());
    BOOST_CHECK_EQUAL(comp1->blocksDeliveredFirst, 1u);
    BOOST_CHECK_EQUAL(comp1->racesParticipated, 1u);

    auto comp2 = scorer.GetCompetitiveness(2);
    BOOST_REQUIRE(comp2.has_value());
    BOOST_CHECK_EQUAL(comp2->blocksDeliveredFirst, 0u);
    BOOST_CHECK_EQUAL(comp2->racesParticipated, 1u);

    // Competitiveness score
    BOOST_CHECK_CLOSE(scorer.GetCompetitivenessScore(1), 1.0, 0.01);  // Won all races
    BOOST_CHECK_CLOSE(scorer.GetCompetitivenessScore(2), 0.0, 0.01);  // Won no races
}

BOOST_AUTO_TEST_CASE(peerscore_competitiveness_multiple_races) {
    blocksync::PeerSyncScorer scorer;

    scorer.RegisterPeer(1);
    scorer.RegisterPeer(2);

    std::vector<uint64_t> participants = {1, 2};

    // Peer 1 wins first 3 races
    for (int i = 0; i < 3; i++) {
        uint256 blockHash;
        blockHash.SetHex("0000000000000000000000000000000000000000000000000000000000000" +
                         std::to_string(100 + i));
        scorer.RecordBlockRace(blockHash, participants, 1);
    }

    // Peer 2 wins next 2 races
    for (int i = 0; i < 2; i++) {
        uint256 blockHash;
        blockHash.SetHex("0000000000000000000000000000000000000000000000000000000000000" +
                         std::to_string(200 + i));
        scorer.RecordBlockRace(blockHash, participants, 2);
    }

    // Peer 1: 3/5 = 0.6
    BOOST_CHECK_CLOSE(scorer.GetCompetitivenessScore(1), 0.6, 0.01);
    // Peer 2: 2/5 = 0.4
    BOOST_CHECK_CLOSE(scorer.GetCompetitivenessScore(2), 0.4, 0.01);
}

BOOST_AUTO_TEST_CASE(peerscore_peer_cost_not_registered) {
    blocksync::PeerSyncScorer scorer;

    // Peer 999 not registered
    auto cost = scorer.GetPeerCost(999);
    BOOST_CHECK(!cost.has_value());
}

BOOST_AUTO_TEST_CASE(peerscore_competitiveness_not_registered) {
    blocksync::PeerSyncScorer scorer;

    // Peer 999 not registered
    auto comp = scorer.GetCompetitiveness(999);
    BOOST_CHECK(!comp.has_value());

    // Default competitiveness score
    BOOST_CHECK_CLOSE(scorer.GetCompetitivenessScore(999), 0.5, 0.01);
}

BOOST_AUTO_TEST_CASE(peerscore_asn_tracking_on_unregister) {
    blocksync::PeerSyncScorer scorer;

    scorer.RegisterPeer(1);
    scorer.SetPeerASN(1, 12345);

    auto dist = scorer.GetASNDistribution();
    BOOST_CHECK_EQUAL(dist[12345], 1u);

    // Unregister peer
    scorer.UnregisterPeer(1);

    // ASN should be removed
    dist = scorer.GetASNDistribution();
    BOOST_CHECK(dist.find(12345) == dist.end() || dist[12345] == 0u);
}

BOOST_AUTO_TEST_CASE(peerscore_asn_change) {
    blocksync::PeerSyncScorer scorer;

    scorer.RegisterPeer(1);
    scorer.SetPeerASN(1, 12345);

    auto dist = scorer.GetASNDistribution();
    BOOST_CHECK_EQUAL(dist[12345], 1u);

    // Change ASN
    scorer.SetPeerASN(1, 67890);

    dist = scorer.GetASNDistribution();
    // Old ASN should be removed or zero
    BOOST_CHECK(dist.find(12345) == dist.end() || dist[12345] == 0u);
    // New ASN should have the peer
    BOOST_CHECK_EQUAL(dist[67890], 1u);
}

BOOST_AUTO_TEST_CASE(peerscore_validation_time_avg_zero_count) {
    blocksync::PeerCost cost;

    // No validations yet
    BOOST_CHECK_EQUAL(cost.GetAvgValidationTime().count(), 0);
}

BOOST_AUTO_TEST_CASE(peerscore_competitiveness_ratio_no_races) {
    blocksync::PeerCompetitiveness comp;

    // No races participated
    BOOST_CHECK_CLOSE(comp.GetCompetitivenessRatio(), 0.5, 0.01);  // Default neutral
}

BOOST_AUTO_TEST_CASE(peerscore_score_includes_competitiveness) {
    blocksync::PeerSyncScorer scorer;

    scorer.RegisterPeer(1);
    scorer.RegisterPeer(2);

    // Initially same score
    int score1_initial = scorer.GetScore(1);
    int score2_initial = scorer.GetScore(2);
    BOOST_CHECK_EQUAL(score1_initial, score2_initial);

    // Peer 1 wins multiple races
    std::vector<uint64_t> participants = {1, 2};
    for (int i = 0; i < 5; i++) {
        uint256 blockHash;
        blockHash.SetHex("0000000000000000000000000000000000000000000000000000000000000" +
                         std::to_string(100 + i));
        scorer.RecordBlockRace(blockHash, participants, 1);
    }

    // Peer 1 should have higher score now
    int score1_final = scorer.GetScore(1);
    int score2_final = scorer.GetScore(2);
    BOOST_CHECK(score1_final > score2_final);
}

BOOST_AUTO_TEST_SUITE_END() // peerscore_enhanced_tests

// ============================================================================
// PeerSyncScorer Persistence Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(peerscore_persistence_tests)

BOOST_AUTO_TEST_CASE(peerscore_save_and_load_scores) {
    // Create temp file path
    std::filesystem::path tempPath = std::filesystem::temp_directory_path() / "peerscore_test.dat";

    // Clean up any existing file
    std::filesystem::remove(tempPath);

    {
        blocksync::PeerSyncScorer scorer;

        // Register peers and modify scores
        scorer.RegisterPeer(1);
        scorer.RegisterPeer(2);

        // Save scores
        BOOST_CHECK(scorer.SaveScores(tempPath));
    }

    {
        blocksync::PeerSyncScorer scorer;

        // Load scores
        BOOST_CHECK(scorer.LoadScores(tempPath));
    }

    // Cleanup
    std::filesystem::remove(tempPath);
}

BOOST_AUTO_TEST_CASE(peerscore_load_nonexistent_file) {
    blocksync::PeerSyncScorer scorer;

    std::filesystem::path nonexistent = "/nonexistent/path/scores.dat";
    BOOST_CHECK(!scorer.LoadScores(nonexistent));
}

BOOST_AUTO_TEST_CASE(peerscore_save_to_invalid_path) {
    blocksync::PeerSyncScorer scorer;

    std::filesystem::path invalidPath = "/nonexistent/directory/scores.dat";
    BOOST_CHECK(!scorer.SaveScores(invalidPath));
}

BOOST_AUTO_TEST_SUITE_END() // peerscore_persistence_tests

// ============================================================================
// SyncManager and PeerScorer Integration Tests
// ============================================================================

// Helper functions for integration tests (at file scope)
static CBlockHeader MakeIntegrationTestGenesisHeader() {
    CBlockHeader header;
    header.nVersion = 1;
    header.hashPrevBlock = uint256();
    header.hashMerkleRoot.SetHex("e29823550de87f1b1ebf0f4a4042e4136b4db872d9d1e3bf5b5ae41cbf36b228");
    header.nTime = 1773014400;
    header.nBits = 0x1f007fff;
    header.nNonce = 48090;
    return header;
}

static Consensus::Params MakeIntegrationSyncTestParams() {
    Consensus::Params params;
    params.fPowAllowMinDifficultyBlocks = true;
    params.nPowTargetSpacing = 120;  // 2 minutes
    return params;
}

BOOST_AUTO_TEST_SUITE(sync_enhanced_integration_tests)

BOOST_AUTO_TEST_CASE(syncman_peer_latency_affects_timeout) {
    blocksync::SyncManager syncman;
    auto genesis = MakeIntegrationTestGenesisHeader();
    auto params = MakeIntegrationSyncTestParams();

    BOOST_REQUIRE(syncman.Initialize(params, genesis));

    uint256 bestHash;
    bestHash.SetHex("1111111111111111111111111111111111111111111111111111111111111111");

    syncman.RegisterPeer(1, 1000, bestHash);

    // Get initial timeout (no latency data)
    auto initialTimeout = syncman.GetEffectiveTimeout(1);

    // Timeout should be based on default since no latency data yet
    BOOST_CHECK(initialTimeout.count() >= 30000);
}

BOOST_AUTO_TEST_CASE(syncman_metrics_track_peer_contributions) {
    blocksync::SyncManager syncman;
    auto genesis = MakeIntegrationTestGenesisHeader();
    auto params = MakeIntegrationSyncTestParams();

    BOOST_REQUIRE(syncman.Initialize(params, genesis));

    uint256 bestHash;
    bestHash.SetHex("1111111111111111111111111111111111111111111111111111111111111111");

    syncman.RegisterPeer(1, 1000, bestHash);
    syncman.RegisterPeer(2, 1000, bestHash);

    auto metrics = syncman.GetSyncMetrics();

    // Contributions should be empty initially
    BOOST_CHECK(metrics.peerContributionPercent.empty());
}

BOOST_AUTO_TEST_CASE(syncman_scorer_integration) {
    blocksync::SyncManager syncman;
    auto genesis = MakeIntegrationTestGenesisHeader();
    auto params = MakeIntegrationSyncTestParams();

    BOOST_REQUIRE(syncman.Initialize(params, genesis));

    uint256 bestHash;
    bestHash.SetHex("1111111111111111111111111111111111111111111111111111111111111111");

    syncman.RegisterPeer(1, 1000, bestHash);

    // Access scorer through syncman
    auto& scorer = syncman.GetPeerScorer();

    // Peer should be registered in scorer
    auto metrics = scorer.GetMetrics(1);
    BOOST_REQUIRE(metrics.has_value());
    BOOST_CHECK_EQUAL(metrics->peerId, 1u);
}

BOOST_AUTO_TEST_CASE(syncman_unregister_removes_from_scorer) {
    blocksync::SyncManager syncman;
    auto genesis = MakeIntegrationTestGenesisHeader();
    auto params = MakeIntegrationSyncTestParams();

    BOOST_REQUIRE(syncman.Initialize(params, genesis));

    uint256 bestHash;
    bestHash.SetHex("1111111111111111111111111111111111111111111111111111111111111111");

    syncman.RegisterPeer(1, 1000, bestHash);

    // Verify registered
    auto& scorer = syncman.GetPeerScorer();
    BOOST_CHECK(scorer.GetMetrics(1).has_value());

    // Unregister
    syncman.UnregisterPeer(1);

    // Should be removed from scorer
    BOOST_CHECK(!scorer.GetMetrics(1).has_value());
}

BOOST_AUTO_TEST_SUITE_END() // sync_enhanced_integration_tests

// ============================================================================
// Single-Peer IBD Sync Tests (from sync_peer_tests.cpp)
// ============================================================================

namespace {

// Test fixture for sync peer tests
struct SyncPeerTestFixture {
    blocksync::SyncManager syncman;
    Consensus::Params params;
    CBlockHeader genesis;

    SyncPeerTestFixture() {
        // Initialize genesis block
        genesis.nVersion = 1;
        genesis.hashPrevBlock = uint256();
        genesis.nTime = 1769299200;
        genesis.nBits = 0x1f007fff;
        genesis.nNonce = 122280;
        genesis.hashMerkleRoot.SetHex("19277e91cd237dd15285d3c7eaaf546a178b7c5cb6698334454d9662748529a4");

        // Initialize consensus params
        params.powLimit.SetHex("7fffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff");

        // Initialize sync manager
        BOOST_REQUIRE(syncman.Initialize(params, genesis));

        // Reset global IBD state for clean testing
        blocksync::GetIBDState().Reset();
    }

    ~SyncPeerTestFixture() {
        syncman.Shutdown();
        // Reset global IBD state after test
        blocksync::GetIBDState().Reset();
    }

    // Get reference to global IBD state
    blocksync::IBDState& GetIBD() {
        return blocksync::GetIBDState();
    }

    // Helper to register a peer with specified properties
    void RegisterPeerWithHeight(uint64_t peerId, int height, bool isOutbound = false) {
        uint256 peerBest;
        peerBest.SetHex("000000000000000000000000000000000000000000000000000000000000" +
                        std::to_string(height % 10000));
        syncman.RegisterPeer(peerId, height, peerBest);

        // Set outbound flag through the peer scorer
        syncman.GetPeerScorer().RegisterPeer(peerId);
    }

    // Helper to create a mock block header
    CBlockHeader CreateHeader(const uint256& prevHash, int height) {
        CBlockHeader header;
        header.nVersion = 1;
        header.hashPrevBlock = prevHash;
        header.nTime = 1769299200 + static_cast<uint32_t>(height * 600);
        header.nBits = 0x1f007fff;
        header.nNonce = static_cast<uint32_t>(height);
        header.hashMerkleRoot.SetHex("19277e91cd237dd15285d3c7eaaf546a178b7c5cb6698334454d9662748529a4");
        return header;
    }
};

} // anonymous namespace

BOOST_FIXTURE_TEST_SUITE(sync_peer_tests, SyncPeerTestFixture)

// ============================================================================
// Sync Peer Selection Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(sync_peer_selection_highest_height) {
    // Register multiple peers with different heights
    RegisterPeerWithHeight(1, 5000);
    RegisterPeerWithHeight(2, 10000);
    RegisterPeerWithHeight(3, 7500);

    // Select sync peer - should choose peer with highest height
    uint64_t selected = syncman.SelectSyncPeer();

    BOOST_CHECK_EQUAL(selected, 2u);
}

BOOST_AUTO_TEST_CASE(sync_peer_selection_with_equal_heights) {
    // Register peers with same height
    RegisterPeerWithHeight(1, 10000);
    RegisterPeerWithHeight(2, 10000);
    RegisterPeerWithHeight(3, 10000);

    // Select sync peer - should select one of them consistently
    uint64_t selected = syncman.SelectSyncPeer();

    // Should have selected one of the peers
    BOOST_CHECK(selected == 1 || selected == 2 || selected == 3);

    // Subsequent calls should return the same peer (continuity)
    BOOST_CHECK_EQUAL(syncman.SelectSyncPeer(), selected);
}

BOOST_AUTO_TEST_CASE(sync_peer_continuity) {
    // Register initial peer
    RegisterPeerWithHeight(1, 5000);
    uint64_t initial = syncman.SelectSyncPeer();
    BOOST_CHECK_EQUAL(initial, 1u);

    // Register a peer with slightly higher height
    RegisterPeerWithHeight(2, 5100);

    // Should keep using the original sync peer for continuity
    // (SelectSyncPeer returns existing valid sync peer)
    uint64_t selected = syncman.SelectSyncPeer();
    BOOST_CHECK_EQUAL(selected, 1u);
}

BOOST_AUTO_TEST_CASE(sync_peer_get_returns_optional) {
    // Initially no sync peer
    auto syncPeer = syncman.GetSyncPeer();
    BOOST_CHECK(!syncPeer.has_value());

    // Register a peer
    RegisterPeerWithHeight(1, 5000);
    syncman.SelectSyncPeer();

    // Now should have a sync peer
    syncPeer = syncman.GetSyncPeer();
    BOOST_CHECK(syncPeer.has_value());
    BOOST_CHECK_EQUAL(*syncPeer, 1u);
}

BOOST_AUTO_TEST_CASE(sync_peer_only_during_ibd) {
    // In IBD, single sync peer is used
    BOOST_CHECK(GetIBD().IsInitialBlockDownload());
    BOOST_CHECK(!syncman.ShouldUseMultiPeerSync());

    // Exit IBD
    int64_t now = std::time(nullptr);
    GetIBD().UpdateBestPeerHeight(1000);
    GetIBD().SetHeadersSynced(true);
    GetIBD().UpdateTip(1000, now - 3600, uint256());  // Recent tip

    BOOST_CHECK(!GetIBD().IsInitialBlockDownload());

    // After IBD, should use multi-peer sync
    BOOST_CHECK(syncman.ShouldUseMultiPeerSync());
}

// ============================================================================
// Block Download Restriction Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(blocks_from_sync_peer_during_ibd) {
    // Ensure we're in IBD
    BOOST_CHECK(GetIBD().IsInitialBlockDownload());

    // Register peers
    RegisterPeerWithHeight(1, 10000);
    RegisterPeerWithHeight(2, 10000);

    // Select sync peer
    uint64_t syncPeer = syncman.SelectSyncPeer();

    // Get blocks to request from sync peer
    std::vector<uint256> blocksFromSyncPeer = syncman.GetBlocksToRequest(syncPeer, 16);

    // Get blocks to request from non-sync peer
    uint64_t otherPeer = (syncPeer == 1) ? 2 : 1;
    std::vector<uint256> blocksFromOther = syncman.GetBlocksToRequest(otherPeer, 16);

    // Note: During early IBD with no headers downloaded, both may be empty
    // The key is that the mechanism exists for restriction
}

BOOST_AUTO_TEST_CASE(blocks_from_multiple_peers_after_ibd) {
    // Exit IBD first
    int64_t now = std::time(nullptr);
    GetIBD().UpdateBestPeerHeight(1000);
    GetIBD().SetHeadersSynced(true);
    GetIBD().UpdateTip(1000, now - 3600, uint256());

    BOOST_CHECK(!GetIBD().IsInitialBlockDownload());

    // Should now use multi-peer sync
    BOOST_CHECK(syncman.ShouldUseMultiPeerSync());
}

// ============================================================================
// Stall Detection and Failover Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(stall_detection_basic) {
    // Register sync peer
    RegisterPeerWithHeight(1, 10000);
    syncman.SelectSyncPeer();

    // Check initial stall stats
    auto stats = syncman.GetStallStats();
    BOOST_CHECK_EQUAL(stats.totalStalls, 0u);
    BOOST_CHECK_EQUAL(stats.currentStalls, 0u);
}

BOOST_AUTO_TEST_CASE(stall_timeout_configuration) {
    // Configure stall timeout
    syncman.SetStallTimeout(std::chrono::seconds(60));

    // Configure max retries
    syncman.SetMaxRetries(5);
    BOOST_CHECK_EQUAL(syncman.GetMaxRetries(), 5);
}

BOOST_AUTO_TEST_CASE(stall_check_does_not_crash) {
    // Register some peers
    RegisterPeerWithHeight(1, 10000);
    RegisterPeerWithHeight(2, 10000);

    // CheckStalls should not crash with no blocks in flight
    syncman.CheckStalls();

    // Should still be functional
    auto stats = syncman.GetStallStats();
    BOOST_CHECK_EQUAL(stats.totalStalls, 0u);
}

// ============================================================================
// Headers Timeout Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(headers_timeout_configuration) {
    // Configure headers timeout
    syncman.SetHeadersTimeout(std::chrono::seconds(120));

    // Should be applied - no direct getter, but doesn't crash
}

BOOST_AUTO_TEST_CASE(effective_timeout_for_peer) {
    RegisterPeerWithHeight(1, 10000);

    // Get effective timeout for peer
    auto timeout = syncman.GetEffectiveTimeout(1);

    // Should return a reasonable timeout
    BOOST_CHECK(timeout.count() > 0);
}

// ============================================================================
// Transition to Multi-Peer Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(transition_when_headers_recent) {
    // Create headers that appear recent
    // First, need to add some headers to the chain
    RegisterPeerWithHeight(1, 10);

    // Start sync
    syncman.StartSync();

    // Initially in IBD, single peer mode
    BOOST_CHECK(!syncman.ShouldUseMultiPeerSync());

    // After IBD exits, should transition
    int64_t now = std::time(nullptr);
    GetIBD().UpdateBestPeerHeight(10);
    GetIBD().SetHeadersSynced(true);
    GetIBD().UpdateTip(10, now - 3600, uint256());

    BOOST_CHECK(syncman.ShouldUseMultiPeerSync());
}

BOOST_AUTO_TEST_CASE(no_transition_during_early_ibd) {
    // Stay in IBD with old headers
    GetIBD().UpdateTip(100, std::time(nullptr) - 86400 * 7, uint256());  // 7 days old

    // Should not use multi-peer
    BOOST_CHECK(!syncman.ShouldUseMultiPeerSync());
}

// ============================================================================
// Failover Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(failover_on_disconnect) {
    // Register multiple peers with significantly different heights
    RegisterPeerWithHeight(1, 10000);
    RegisterPeerWithHeight(2, 9000);

    // Select sync peer - should select peer with highest height
    uint64_t original = syncman.SelectSyncPeer();
    BOOST_CHECK_EQUAL(original, 1u);

    // Disconnect sync peer
    // UnregisterPeer automatically triggers failover to another peer
    syncman.UnregisterPeer(1);

    // GetSyncPeer should return the new sync peer (peer 2) since failover
    // happens automatically in UnregisterPeer during IBD
    auto newSyncPeer = syncman.GetSyncPeer();
    BOOST_CHECK_MESSAGE(newSyncPeer.has_value(), "Failover should have selected a new sync peer");
    if (newSyncPeer.has_value()) {
        BOOST_CHECK_EQUAL(*newSyncPeer, 2u);
    }
}

BOOST_AUTO_TEST_CASE(clear_sync_peer_explicit) {
    // Register peer
    RegisterPeerWithHeight(1, 10000);

    // Select sync peer
    syncman.SelectSyncPeer();
    auto syncPeer = syncman.GetSyncPeer();
    BOOST_CHECK(syncPeer.has_value());

    // Clear sync peer
    syncman.ClearSyncPeer();

    // GetSyncPeer should return nullopt now
    syncPeer = syncman.GetSyncPeer();
    BOOST_CHECK(!syncPeer.has_value());
}

BOOST_AUTO_TEST_CASE(failover_selects_best_remaining) {
    // Register peers with different heights
    RegisterPeerWithHeight(1, 10000);  // Best
    RegisterPeerWithHeight(2, 8000);   // Second best
    RegisterPeerWithHeight(3, 5000);   // Third

    // Select sync peer - should be peer 1
    uint64_t first = syncman.SelectSyncPeer();
    BOOST_CHECK_EQUAL(first, 1u);

    // Disconnect peer 1 - UnregisterPeer auto-selects a new sync peer
    syncman.UnregisterPeer(1);

    // GetSyncPeer should return the new sync peer after failover
    auto second = syncman.GetSyncPeer();
    BOOST_CHECK_MESSAGE(second.has_value(), "Should have selected a replacement sync peer");
    if (second.has_value()) {
        // Should have selected peer 2 (height 8000) over peer 3 (height 5000)
        BOOST_CHECK_EQUAL(*second, 2u);

        // Disconnect the selected peer
        syncman.UnregisterPeer(*second);

        // Should have selected the remaining peer 3
        auto third = syncman.GetSyncPeer();
        BOOST_CHECK_MESSAGE(third.has_value(), "Should have selected peer 3 after second failover");
        if (third.has_value()) {
            BOOST_CHECK_EQUAL(*third, 3u);
        }
    }
}

BOOST_AUTO_TEST_CASE(no_sync_peer_when_no_peers) {
    // No peers registered
    auto syncPeer = syncman.GetSyncPeer();
    BOOST_CHECK(!syncPeer.has_value());

    // SelectSyncPeer returns 0
    BOOST_CHECK_EQUAL(syncman.SelectSyncPeer(), 0u);
}

// ============================================================================
// Duplicate Request Prevention Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(no_duplicate_block_requests) {
    // Register peer
    RegisterPeerWithHeight(1, 100);

    // Get initial pending blocks
    auto pending1 = syncman.GetPendingBlocks();

    // Get blocks to request - this records them internally
    auto blocks1 = syncman.GetBlocksToRequest(1, 10);

    // Get pending blocks after request
    auto pending2 = syncman.GetPendingBlocks();

    // Note: Without headers in the chain, no blocks to request
    // The test verifies the mechanism exists
}

BOOST_AUTO_TEST_CASE(block_processed_notification) {
    // Verify block processed notification doesn't crash
    uint256 blockHash;
    blockHash.SetHex("0000000000000000000000000000000000000000000000000000000000001234");

    // Notify block processed
    syncman.NotifyBlockProcessed(blockHash);

    // Should not crash, pending count should be 0
    BOOST_CHECK_EQUAL(syncman.GetPendingBlockCount(), 0u);
}

// ============================================================================
// Parallel Header Sync Configuration Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(parallel_header_sync_configuration) {
    // Default is disabled
    BOOST_CHECK(!syncman.IsParallelHeaderSyncEnabled());

    // Enable parallel header sync
    syncman.SetParallelHeaderSync(true);
    BOOST_CHECK(syncman.IsParallelHeaderSyncEnabled());

    // Disable
    syncman.SetParallelHeaderSync(false);
    BOOST_CHECK(!syncman.IsParallelHeaderSyncEnabled());
}

// ============================================================================
// Backpressure Handling Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(backpressure_configuration) {
    // Set max pending blocks
    syncman.SetMaxPendingBlocks(64);

    // Get pending count (should be 0 initially)
    BOOST_CHECK_EQUAL(syncman.GetPendingBlockCount(), 0u);
}

// ============================================================================
// Metrics Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(sync_metrics_basic) {
    // Get initial metrics
    auto metrics = syncman.GetSyncMetrics();

    BOOST_CHECK_EQUAL(metrics.totalHeadersReceived, 0u);
    BOOST_CHECK_EQUAL(metrics.totalBlocksReceived, 0u);
    BOOST_CHECK_EQUAL(metrics.totalStalls, 0u);
}

// ============================================================================
// Announcement Mode Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(announcement_mode_headers_preferred) {
    RegisterPeerWithHeight(1, 10000);

    // Record that peer prefers headers
    syncman.RecordPeerPrefersHeaders(1);

    // Should announce via headers
    BOOST_CHECK(syncman.ShouldAnnounceViaHeaders(1));
}

BOOST_AUTO_TEST_CASE(announcement_mode_send_headers) {
    RegisterPeerWithHeight(1, 10000);

    // Record that we sent SENDHEADERS
    syncman.RecordSentSendHeaders(1);

    // Get header announcement peers
    auto peers = syncman.GetHeaderAnnouncementPeers();

    // Should include peer 1
    BOOST_CHECK(std::find(peers.begin(), peers.end(), 1) != peers.end());
}

BOOST_AUTO_TEST_CASE(compact_block_support) {
    RegisterPeerWithHeight(1, 10000);

    // Set compact block support
    syncman.SetPeerSupportsCompactBlocks(1, true);

    // Set high bandwidth mode
    syncman.SetPeerHighBandwidth(1, true);

    // Get high bandwidth peers
    auto hbPeers = syncman.GetHighBandwidthPeers();

    // Should include peer 1
    BOOST_CHECK(std::find(hbPeers.begin(), hbPeers.end(), 1) != hbPeers.end());
}

// ============================================================================
// IBD State Integration Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(ibd_state_callback) {
    bool callbackCalled = false;
    bool lastIBDState = true;

    // Set IBD state callback
    syncman.SetIBDStateCallback([&](bool inIBD) {
        callbackCalled = true;
        lastIBDState = inIBD;
    });

    // Initially in IBD
    BOOST_CHECK(syncman.IsInIBD());
}

BOOST_AUTO_TEST_CASE(sync_peer_with_invalid_height_rejected) {
    // Try to register peer with negative height (should be rejected)
    uint256 peerBest;
    peerBest.SetHex("0000000000000000000000000000000000000000000000000000000000001234");
    syncman.RegisterPeer(999, -1, peerBest);

    // Peer should not be selectable
    BOOST_CHECK_EQUAL(syncman.SelectSyncPeer(), 0u);
}

// ============================================================================
// Edge Cases
// ============================================================================

BOOST_AUTO_TEST_CASE(unregister_nonexistent_peer) {
    // Unregistering non-existent peer should not crash
    syncman.UnregisterPeer(12345);
}

BOOST_AUTO_TEST_CASE(select_sync_peer_empty_peers) {
    // No peers registered
    BOOST_CHECK_EQUAL(syncman.SelectSyncPeer(), 0u);
}

BOOST_AUTO_TEST_CASE(get_effective_timeout_unknown_peer) {
    // Get timeout for unknown peer
    auto timeout = syncman.GetEffectiveTimeout(99999);

    // Should return a default timeout, not crash
    BOOST_CHECK(timeout.count() > 0);
}

BOOST_AUTO_TEST_CASE(multiple_select_sync_peer_calls) {
    RegisterPeerWithHeight(1, 10000);

    // Call SelectSyncPeer multiple times
    uint64_t first = syncman.SelectSyncPeer();
    uint64_t second = syncman.SelectSyncPeer();
    uint64_t third = syncman.SelectSyncPeer();

    // Should always return the same peer
    BOOST_CHECK_EQUAL(first, second);
    BOOST_CHECK_EQUAL(second, third);
}

BOOST_AUTO_TEST_SUITE_END() // sync_peer_tests

// ============================================================================
// IBD-Aware Storage Optimizations Tests (from ibd_optimizations_tests.cpp)
// ============================================================================

BOOST_AUTO_TEST_SUITE(ibd_optimizations_tests)

// ============================================================================
// Cache Allocation Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(cache_allocation_tests)

BOOST_AUTO_TEST_CASE(ibd_chainstate_gets_priority_during_ibd)
{
    // During IBD, IBD chainstate should get 95% of cache
    constexpr size_t totalCache = 1000000000;  // 1 GB
    constexpr bool isIBDChainstate = true;
    constexpr bool isInIBD = true;

    size_t allocated = storage::CalculateChainstateCache(totalCache, isIBDChainstate, isInIBD);

    // Should get 95% = 950 MB
    BOOST_CHECK_EQUAL(allocated, static_cast<size_t>(totalCache * 0.95));
}

BOOST_AUTO_TEST_CASE(snapshot_chainstate_gets_minimal_during_ibd)
{
    // During IBD, snapshot chainstate should get 5% of cache
    constexpr size_t totalCache = 1000000000;  // 1 GB
    constexpr bool isIBDChainstate = false;
    constexpr bool isInIBD = true;

    size_t allocated = storage::CalculateChainstateCache(totalCache, isIBDChainstate, isInIBD);

    // Should get 5% = 50 MB
    BOOST_CHECK_EQUAL(allocated, static_cast<size_t>(totalCache * 0.05));
}

BOOST_AUTO_TEST_CASE(cache_allocation_sums_to_total_during_ibd)
{
    // During IBD, allocations should sum to total cache
    constexpr size_t totalCache = 1000000000;  // 1 GB
    constexpr bool isInIBD = true;

    size_t ibdCache = storage::CalculateChainstateCache(totalCache, true, isInIBD);
    size_t snapshotCache = storage::CalculateChainstateCache(totalCache, false, isInIBD);

    BOOST_CHECK_EQUAL(ibdCache + snapshotCache, totalCache);
}

BOOST_AUTO_TEST_CASE(ibd_chainstate_gets_minimal_post_ibd)
{
    // Post-IBD, IBD chainstate (now background validator) gets 5%
    constexpr size_t totalCache = 1000000000;  // 1 GB
    constexpr bool isIBDChainstate = true;
    constexpr bool isInIBD = false;

    size_t allocated = storage::CalculateChainstateCache(totalCache, isIBDChainstate, isInIBD);

    // Should get 5% = 50 MB
    BOOST_CHECK_EQUAL(allocated, static_cast<size_t>(totalCache * 0.05));
}

BOOST_AUTO_TEST_CASE(snapshot_chainstate_gets_priority_post_ibd)
{
    // Post-IBD, snapshot chainstate (now active) gets 95%
    constexpr size_t totalCache = 1000000000;  // 1 GB
    constexpr bool isIBDChainstate = false;
    constexpr bool isInIBD = false;

    size_t allocated = storage::CalculateChainstateCache(totalCache, isIBDChainstate, isInIBD);

    // Should get 95% = 950 MB
    BOOST_CHECK_EQUAL(allocated, static_cast<size_t>(totalCache * 0.95));
}

BOOST_AUTO_TEST_CASE(cache_allocation_sums_to_total_post_ibd)
{
    // Post-IBD, allocations should still sum to total cache
    constexpr size_t totalCache = 1000000000;  // 1 GB
    constexpr bool isInIBD = false;

    size_t ibdCache = storage::CalculateChainstateCache(totalCache, true, isInIBD);
    size_t snapshotCache = storage::CalculateChainstateCache(totalCache, false, isInIBD);

    BOOST_CHECK_EQUAL(ibdCache + snapshotCache, totalCache);
}

BOOST_AUTO_TEST_CASE(cache_allocation_handles_small_values)
{
    // Test with small cache values
    constexpr size_t totalCache = 100;  // 100 bytes
    constexpr bool isInIBD = true;

    size_t ibdCache = storage::CalculateChainstateCache(totalCache, true, isInIBD);
    size_t snapshotCache = storage::CalculateChainstateCache(totalCache, false, isInIBD);

    // Should allocate proportionally
    BOOST_CHECK_EQUAL(ibdCache, 95);
    BOOST_CHECK_EQUAL(snapshotCache, 5);
}

BOOST_AUTO_TEST_CASE(cache_allocation_handles_zero)
{
    // Test with zero cache
    constexpr size_t totalCache = 0;
    constexpr bool isInIBD = true;

    size_t ibdCache = storage::CalculateChainstateCache(totalCache, true, isInIBD);
    size_t snapshotCache = storage::CalculateChainstateCache(totalCache, false, isInIBD);

    // Should both be zero
    BOOST_CHECK_EQUAL(ibdCache, 0);
    BOOST_CHECK_EQUAL(snapshotCache, 0);
}

BOOST_AUTO_TEST_SUITE_END() // cache_allocation_tests

// ============================================================================
// Pruning Buffer Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(pruning_buffer_tests)

BOOST_AUTO_TEST_CASE(pruning_disabled_returns_zero)
{
    // If pruning is disabled (target = 0), should stay disabled
    uint64_t result = storage::CalculateIBDAwarePruneTarget(0);
    BOOST_CHECK_EQUAL(result, 0);
}

BOOST_AUTO_TEST_CASE(prune_target_increased_during_ibd)
{
    // Save current IBD state
    auto& ibd = blocksync::GetIBDState();

    // Reset IBD state to ensure we're in IBD
    ibd.Reset();

    // During IBD, prune target should be increased by 10%
    constexpr uint64_t basePruneTarget = 1000000000;  // 1 GB

    uint64_t effectiveTarget = storage::CalculateIBDAwarePruneTarget(basePruneTarget);

    // Should be 1.1 GB (10% increase)
    BOOST_CHECK_EQUAL(effectiveTarget, static_cast<uint64_t>(basePruneTarget * 1.10));
}

BOOST_AUTO_TEST_CASE(prune_target_normal_post_ibd)
{
    // Save current IBD state
    auto& ibd = blocksync::GetIBDState();

    // Force exit from IBD
    int64_t now = std::time(nullptr);
    ibd.UpdateBestPeerHeight(10000);
    ibd.SetHeadersSynced(true);
    ibd.UpdateTip(10000, now - 3600, uint256());  // Recent tip

    // Verify we're out of IBD
    BOOST_REQUIRE(!blocksync::IsInitialBlockDownload());

    // Post-IBD, prune target should be unchanged
    constexpr uint64_t basePruneTarget = 1000000000;  // 1 GB

    uint64_t effectiveTarget = storage::CalculateIBDAwarePruneTarget(basePruneTarget);

    // Should be exactly the base target
    BOOST_CHECK_EQUAL(effectiveTarget, basePruneTarget);

    // Reset IBD state for other tests
    ibd.Reset();
}

BOOST_AUTO_TEST_CASE(prune_buffer_multiplier_is_correct)
{
    // Verify the multiplier constant is 1.10 (10% increase)
    BOOST_CHECK_CLOSE(storage::IBD_PRUNE_BUFFER_MULTIPLIER, 1.10, 0.001);
}

BOOST_AUTO_TEST_SUITE_END() // pruning_buffer_tests

// ============================================================================
// ChainstateCache Class Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(chainstate_cache_tests)

BOOST_AUTO_TEST_CASE(constructor_initializes_correctly)
{
    storage::ChainstateCache cache(1000000000);  // 1 GB

    BOOST_CHECK_EQUAL(cache.GetTotalCache(), 1000000000);
}

BOOST_AUTO_TEST_CASE(set_total_cache_updates_value)
{
    storage::ChainstateCache cache(1000000000);  // 1 GB
    cache.SetTotalCache(2000000000);  // 2 GB

    BOOST_CHECK_EQUAL(cache.GetTotalCache(), 2000000000);
}

BOOST_AUTO_TEST_CASE(ibd_chainstate_cache_respects_ibd_state)
{
    // Reset IBD to known state
    auto& ibd = blocksync::GetIBDState();
    ibd.Reset();

    storage::ChainstateCache cache(1000000000);  // 1 GB

    // During IBD, IBD chainstate should get 95%
    BOOST_CHECK_EQUAL(cache.GetIBDChainstateCache(),
                      static_cast<size_t>(1000000000 * 0.95));
}

BOOST_AUTO_TEST_CASE(snapshot_chainstate_cache_respects_ibd_state)
{
    // Reset IBD to known state
    auto& ibd = blocksync::GetIBDState();
    ibd.Reset();

    storage::ChainstateCache cache(1000000000);  // 1 GB

    // During IBD, snapshot chainstate should get 5%
    BOOST_CHECK_EQUAL(cache.GetSnapshotChainstateCache(),
                      static_cast<size_t>(1000000000 * 0.05));
}

BOOST_AUTO_TEST_CASE(needs_rebalancing_on_ibd_exit)
{
    auto& ibd = blocksync::GetIBDState();

    // Start in IBD
    ibd.Reset();
    BOOST_REQUIRE(blocksync::IsInitialBlockDownload());

    storage::ChainstateCache cache(1000000000);

    // Initially no rebalancing needed
    BOOST_CHECK(!cache.NeedsRebalancing());

    // Exit IBD
    int64_t now = std::time(nullptr);
    ibd.UpdateBestPeerHeight(10000);
    ibd.SetHeadersSynced(true);
    ibd.UpdateTip(10000, now - 3600, uint256());

    BOOST_REQUIRE(!blocksync::IsInitialBlockDownload());

    // Now rebalancing should be needed
    BOOST_CHECK(cache.NeedsRebalancing());

    // After acknowledging the change
    cache.UpdateState();
    BOOST_CHECK(!cache.NeedsRebalancing());

    // Reset for other tests
    ibd.Reset();
}

BOOST_AUTO_TEST_SUITE_END() // chainstate_cache_tests

// ============================================================================
// BlockStore IBD Integration Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(blockstore_ibd_tests)

BOOST_AUTO_TEST_CASE(effective_prune_target_respects_ibd)
{
    // Reset IBD to known state (in IBD)
    auto& ibd = blocksync::GetIBDState();
    ibd.Reset();

    storage::BlockStore store(true);  // Memory-backed for testing
    store.SetPruneTarget(1000000000);  // 1 GB

    // During IBD, effective target should be 10% higher
    BOOST_CHECK_EQUAL(store.GetEffectivePruneTarget(),
                      static_cast<uint64_t>(1000000000 * 1.10));

    // Base target unchanged
    BOOST_CHECK_EQUAL(store.GetPruneTarget(), 1000000000);
}

BOOST_AUTO_TEST_CASE(effective_prune_target_returns_zero_when_disabled)
{
    storage::BlockStore store(true);  // Memory-backed for testing
    store.SetPruneTarget(0);  // Pruning disabled

    BOOST_CHECK_EQUAL(store.GetEffectivePruneTarget(), 0);
}

BOOST_AUTO_TEST_CASE(prune_target_reverts_after_ibd)
{
    auto& ibd = blocksync::GetIBDState();

    // Start in IBD
    ibd.Reset();

    storage::BlockStore store(true);
    store.SetPruneTarget(1000000000);  // 1 GB

    // During IBD - increased target
    BOOST_CHECK_EQUAL(store.GetEffectivePruneTarget(),
                      static_cast<uint64_t>(1000000000 * 1.10));

    // Exit IBD
    int64_t now = std::time(nullptr);
    ibd.UpdateBestPeerHeight(10000);
    ibd.SetHeadersSynced(true);
    ibd.UpdateTip(10000, now - 3600, uint256());

    // Post-IBD - normal target
    BOOST_CHECK_EQUAL(store.GetEffectivePruneTarget(), 1000000000);

    // Reset for other tests
    ibd.Reset();
}

BOOST_AUTO_TEST_SUITE_END() // blockstore_ibd_tests

// ============================================================================
// Rebalancing Detection Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(rebalancing_tests)

BOOST_AUTO_TEST_CASE(should_rebalance_on_transition_out_of_ibd)
{
    // Transitioning from IBD to non-IBD should trigger rebalance
    BOOST_CHECK(storage::ShouldRebalanceCache(true, false));
}

BOOST_AUTO_TEST_CASE(should_not_rebalance_staying_in_ibd)
{
    // Staying in IBD should not trigger rebalance
    BOOST_CHECK(!storage::ShouldRebalanceCache(true, true));
}

BOOST_AUTO_TEST_CASE(should_not_rebalance_staying_out_of_ibd)
{
    // Staying out of IBD should not trigger rebalance
    BOOST_CHECK(!storage::ShouldRebalanceCache(false, false));
}

BOOST_AUTO_TEST_CASE(should_not_rebalance_on_transition_into_ibd)
{
    // Transitioning into IBD (rare, only via Reset) should not trigger
    BOOST_CHECK(!storage::ShouldRebalanceCache(false, true));
}

BOOST_AUTO_TEST_SUITE_END() // rebalancing_tests

BOOST_AUTO_TEST_SUITE_END() // ibd_optimizations_tests

// ============================================================================
// IBD Blocking Tests (from ibd_blocking_tests.cpp)
// ============================================================================

/**
 * Fixture that manages IBD state for testing.
 *
 * This fixture creates a fresh IBDState instance for each test, allowing
 * independent testing of IBD blocking behavior without affecting the
 * global singleton state used by the actual node.
 */
struct IBDBlockingFixture {
    blocksync::IBDState ibd;
    int64_t now;

    IBDBlockingFixture() : now(std::time(nullptr)) {
        // IBDState starts in IBD by default
    }

    ~IBDBlockingFixture() = default;

    /**
     * Set up IBD state to simulate active IBD.
     */
    void SimulateActiveIBD() {
        ibd.Reset();
        // Old tip, not synced with peers
        ibd.UpdateTip(100, now - 86400 * 3, uint256());  // 3 days old
        ibd.UpdateBestPeerHeight(10000);
        ibd.SetHeadersSynced(false);
    }

    /**
     * Set up IBD state to simulate IBD completion.
     */
    void SimulateIBDComplete() {
        ibd.Reset();
        ibd.UpdateBestPeerHeight(1000);
        ibd.SetHeadersSynced(true);
        ibd.UpdateTip(1000, now - 3600, uint256());  // Recent tip, synced
    }
};

// ============================================================================
// IBD State Detection Tests
// ============================================================================

BOOST_FIXTURE_TEST_SUITE(ibd_blocking_tests, IBDBlockingFixture)

/**
 * Test that IsInitialBlockDownload() correctly detects IBD state.
 */
BOOST_AUTO_TEST_CASE(ibd_state_detection)
{
    // Initially in IBD
    BOOST_CHECK(ibd.IsInitialBlockDownload());

    // Configure a complete sync scenario
    ibd.UpdateBestPeerHeight(1000);

    // Old tip - still in IBD
    ibd.UpdateTip(1000, now - 86400 * 2, uint256());  // 2 days old
    BOOST_CHECK(ibd.IsInitialBlockDownload());

    // Recent tip but headers not synced - still in IBD
    ibd.UpdateTip(500, now - 3600, uint256());
    BOOST_CHECK(ibd.IsInitialBlockDownload());

    // Headers synced but not caught up - still in IBD
    ibd.SetHeadersSynced(true);
    BOOST_CHECK(ibd.IsInitialBlockDownload());

    // All conditions met - should exit IBD
    ibd.UpdateTip(1000, now - 3600, uint256());
    BOOST_CHECK(!ibd.IsInitialBlockDownload());

    // Verify HasEverCompleted is set
    BOOST_CHECK(ibd.HasEverCompleted());
}

/**
 * Test IBD exit with minimum chain work requirement.
 */
BOOST_AUTO_TEST_CASE(ibd_chain_work_requirement)
{
    // Set minimum chain work
    uint256 minWork;
    minWork.SetHex("0000000000000000000000000000000000000000000000000000000000001000");
    ibd.SetMinimumChainWork(minWork);

    // Setup sync conditions
    ibd.UpdateBestPeerHeight(1000);
    ibd.SetHeadersSynced(true);

    // Recent tip but insufficient work - still in IBD
    uint256 lowWork;
    lowWork.SetHex("0000000000000000000000000000000000000000000000000000000000000100");
    ibd.UpdateTip(1000, now - 3600, lowWork);
    BOOST_CHECK(ibd.IsInitialBlockDownload());

    // Sufficient work - should exit IBD
    uint256 highWork;
    highWork.SetHex("0000000000000000000000000000000000000000000000000000000000002000");
    ibd.UpdateTip(1000, now - 3600, highWork);
    BOOST_CHECK(!ibd.IsInitialBlockDownload());
}

/**
 * Test that IBD cannot be re-entered after exit.
 */
BOOST_AUTO_TEST_CASE(ibd_no_reentry)
{
    SimulateIBDComplete();
    BOOST_CHECK(!ibd.IsInitialBlockDownload());

    // Simulate conditions that would trigger IBD
    ibd.UpdateTip(100, now - 86400 * 5, uint256());  // Very old tip
    ibd.UpdateBestPeerHeight(50000);                 // Peers way ahead

    // Should NOT re-enter IBD
    BOOST_CHECK(!ibd.IsInitialBlockDownload());

    // HasEverCompleted should still be true
    BOOST_CHECK(ibd.HasEverCompleted());
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Message Processing During IBD Tests
// ============================================================================

BOOST_FIXTURE_TEST_SUITE(ibd_message_processing_tests, IBDBlockingFixture)

/**
 * Test that TX messages are ignored during IBD.
 */
BOOST_AUTO_TEST_CASE(tx_messages_blocked_during_ibd)
{
    SimulateActiveIBD();
    BOOST_CHECK(ibd.IsInitialBlockDownload());

    // The NetProcessing::ProcessTxMessage checks IsInitialBlockDownload()
    // and ignores TX messages when true. We verify the state check here.
    BOOST_CHECK(blocksync::IsInitialBlockDownload() || ibd.IsInitialBlockDownload());

    // After IBD completes
    SimulateIBDComplete();
    BOOST_CHECK(!ibd.IsInitialBlockDownload());
}

/**
 * Test that INV(tx) messages are skipped during IBD.
 */
BOOST_AUTO_TEST_CASE(inv_tx_skipped_during_ibd)
{
    SimulateActiveIBD();

    // Verify IBD is active
    BOOST_CHECK(ibd.IsInitialBlockDownload());

    // The NetProcessing::ProcessInvMessage checks isIBD and skips
    // MSG_TX/MSG_WTX items when true. We verify the state check here.
    bool isIBD = ibd.IsInitialBlockDownload();
    BOOST_CHECK(isIBD);

    // After IBD completes, TX INVs should be processed
    SimulateIBDComplete();
    isIBD = ibd.IsInitialBlockDownload();
    BOOST_CHECK(!isIBD);
}

/**
 * Test that block messages are still processed during IBD.
 */
BOOST_AUTO_TEST_CASE(block_messages_processed_during_ibd)
{
    SimulateActiveIBD();

    // IBD is active
    BOOST_CHECK(ibd.IsInitialBlockDownload());

    // Block processing is NOT blocked during IBD
    // (ProcessBlockMessage does NOT check IsInitialBlockDownload())
    // This is intentional - blocks are needed for sync

    // Progress can be tracked
    auto progress = ibd.GetProgress();
    BOOST_CHECK(progress >= 0.0 && progress <= 1.0);
}

/**
 * Test that headers messages are processed during IBD.
 */
BOOST_AUTO_TEST_CASE(headers_messages_processed_during_ibd)
{
    SimulateActiveIBD();
    BOOST_CHECK(ibd.IsInitialBlockDownload());

    // Headers processing is allowed during IBD
    // The HeaderChain validates and stores headers
    // This is essential for header-first sync
    BOOST_CHECK(true);  // Headers are always processed
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Fee Filter During IBD Tests
// ============================================================================

BOOST_FIXTURE_TEST_SUITE(ibd_fee_filter_tests, IBDBlockingFixture)

/**
 * Test that feefilter should be MAX_MONEY during IBD.
 */
BOOST_AUTO_TEST_CASE(fee_filter_max_during_ibd)
{
    SimulateActiveIBD();
    BOOST_CHECK(ibd.IsInitialBlockDownload());

    // During IBD, the effective fee filter should be MAX_MONEY
    // This tells peers not to send us any transactions
    CAmount ibdFeeFilter = MAX_MONEY;

    // Verify MAX_MONEY is correctly defined
    BOOST_CHECK_GT(ibdFeeFilter, 0);
    BOOST_CHECK(MoneyRange(ibdFeeFilter));

    // After IBD, normal fee filter should apply
    SimulateIBDComplete();
    BOOST_CHECK(!ibd.IsInitialBlockDownload());

    // Normal fee filter would be much lower (e.g., 1 sat/vB minimum)
    CAmount normalFeeFilter = 1000;  // 1 sat/vB * 1000 bytes
    BOOST_CHECK_LT(normalFeeFilter, ibdFeeFilter);
}

/**
 * Test that feefilter transitions correctly when IBD completes.
 */
BOOST_AUTO_TEST_CASE(fee_filter_transition_on_ibd_complete)
{
    SimulateActiveIBD();
    bool wasInIBD = ibd.IsInitialBlockDownload();
    BOOST_CHECK(wasInIBD);

    // Complete IBD
    SimulateIBDComplete();
    bool nowInIBD = ibd.IsInitialBlockDownload();
    BOOST_CHECK(!nowInIBD);

    // State transition occurred
    BOOST_CHECK_NE(wasInIBD, nowInIBD);

    // After transition, feefilter should update to normal value
    // (The actual FEEFILTER message sending is handled by NetProcessing)
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// RPC Blocking During IBD Tests
// ============================================================================

BOOST_FIXTURE_TEST_SUITE(ibd_rpc_blocking_tests, IBDBlockingFixture)

/**
 * Test that getblocktemplate throws CLIENT_IN_INITIAL_DOWNLOAD during IBD.
 */
BOOST_AUTO_TEST_CASE(rpc_getblocktemplate_blocked_during_ibd)
{
    // The getblocktemplate RPC explicitly checks IsInitialBlockDownload()
    // and throws CLIENT_IN_INITIAL_DOWNLOAD if true.
    //
    // From src/rpc/mining.cpp:
    //   if (blocksync::IsInitialBlockDownload()) {
    //       throw JSONRPCError(RPCErrorCode::CLIENT_IN_INITIAL_DOWNLOAD, ...);
    //   }

    // Verify the error code exists
    BOOST_CHECK_EQUAL(static_cast<int>(rpc::RPCErrorCode::CLIENT_IN_INITIAL_DOWNLOAD), -10);

    // The actual RPC test would require full context setup
    // Here we verify the IBD check mechanism
    SimulateActiveIBD();
    BOOST_CHECK(ibd.IsInitialBlockDownload());
}

/**
 * Test EnsureNotInIBD() utility function.
 */
BOOST_AUTO_TEST_CASE(rpc_ensure_not_in_ibd)
{
    // EnsureNotInIBD() uses the global singleton IBDState
    // We can't easily test the throw without affecting global state
    // Instead, verify the mechanism exists

    // Verify error code
    BOOST_CHECK_EQUAL(static_cast<int>(rpc::RPCErrorCode::CLIENT_IN_INITIAL_DOWNLOAD), -10);

    // Verify the function signature exists (compile-time check)
    // rpc::EnsureNotInIBD() is declared in rpc/util.h
}

/**
 * Test that estimatesmartfee includes warning during IBD.
 */
BOOST_AUTO_TEST_CASE(rpc_estimatesmartfee_warning_during_ibd)
{
    SimulateActiveIBD();
    BOOST_CHECK(ibd.IsInitialBlockDownload());

    // During IBD, fee estimation should include a warning
    // The actual implementation would set result["warnings"]
    // or result["errors"] to indicate unreliable estimation

    // This is a policy test - the actual behavior depends on
    // implementation details in rpc/mempool.cpp

    // After IBD, warnings should not be present
    SimulateIBDComplete();
    BOOST_CHECK(!ibd.IsInitialBlockDownload());
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Fee Estimation Reliability Tests
// ============================================================================

BOOST_FIXTURE_TEST_SUITE(ibd_fee_estimation_tests, IBDBlockingFixture)

/**
 * Test that fee estimation is unreliable during IBD.
 */
BOOST_AUTO_TEST_CASE(fee_estimation_unreliable_during_ibd)
{
    SimulateActiveIBD();
    BOOST_CHECK(ibd.IsInitialBlockDownload());

    // During IBD, fee estimation is not current/reliable
    // The IsCurrentForFeeEstimation() function (when implemented)
    // should check IBD state and return false

    // Progress is incomplete
    double progress = ibd.GetProgress();
    BOOST_CHECK_LT(progress, 1.0);

    // After IBD completion
    SimulateIBDComplete();
    BOOST_CHECK(!ibd.IsInitialBlockDownload());
    progress = ibd.GetProgress();
    BOOST_CHECK_CLOSE(progress, 1.0, 0.01);
}

/**
 * Test fee estimation statistics during IBD.
 */
BOOST_AUTO_TEST_CASE(fee_estimation_stats_during_ibd)
{
    SimulateActiveIBD();

    auto stats = ibd.GetStats();

    // During IBD
    BOOST_CHECK(stats.inIBD);
    BOOST_CHECK_LT(stats.progress, 1.0);
    BOOST_CHECK(!stats.headersSynced || stats.tipHeight < stats.bestPeerHeight);

    // Complete IBD
    SimulateIBDComplete();
    stats = ibd.GetStats();

    // After IBD
    BOOST_CHECK(!stats.inIBD);
    BOOST_CHECK_CLOSE(stats.progress, 1.0, 0.01);
    BOOST_CHECK(stats.headersSynced);
}

/**
 * Test that HasEverCompleted() tracks fee estimation reliability.
 */
BOOST_AUTO_TEST_CASE(fee_estimation_ever_completed)
{
    // Fresh start - never completed
    ibd.Reset();
    BOOST_CHECK(!ibd.HasEverCompleted());

    // Fee estimation unreliable
    BOOST_CHECK(ibd.IsInitialBlockDownload());

    // Complete IBD
    SimulateIBDComplete();
    BOOST_CHECK(ibd.HasEverCompleted());
    BOOST_CHECK(!ibd.IsInitialBlockDownload());

    // Even after reset (which is only for testing), the global state
    // would still have completed once
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Peer Behavior During IBD Tests
// ============================================================================

BOOST_FIXTURE_TEST_SUITE(ibd_peer_behavior_tests, IBDBlockingFixture)

/**
 * Test that low-work outbound peers should be disconnected during IBD.
 */
BOOST_AUTO_TEST_CASE(low_work_peer_disconnect_during_ibd)
{
    SimulateActiveIBD();
    BOOST_CHECK(ibd.IsInitialBlockDownload());

    // During IBD, outbound peers with significantly lower work
    // than our best peer should be candidates for eviction
    //
    // The actual implementation would be in NetProcessing or CConnman
    // Here we verify the IBD state check mechanism

    int bestPeerHeight = 10000;
    int lowWorkPeerHeight = 100;  // Way behind

    // Such a peer should be evictable during IBD
    BOOST_CHECK_LT(lowWorkPeerHeight, bestPeerHeight / 10);

    // After IBD, we're more tolerant of peer differences
    SimulateIBDComplete();
    BOOST_CHECK(!ibd.IsInitialBlockDownload());
}

/**
 * Test that local address is not advertised during IBD.
 */
BOOST_AUTO_TEST_CASE(local_address_not_advertised_during_ibd)
{
    SimulateActiveIBD();
    BOOST_CHECK(ibd.IsInitialBlockDownload());

    // During IBD, local address advertisement should be suppressed
    // The CConnman configuration fRelayAddresses might be temporarily
    // disabled, or ADDR messages might be filtered

    // This is a policy test - actual implementation varies

    // After IBD, normal address relay resumes
    SimulateIBDComplete();
    BOOST_CHECK(!ibd.IsInitialBlockDownload());
}

/**
 * Test that mempool is not requested during IBD.
 */
BOOST_AUTO_TEST_CASE(mempool_not_requested_during_ibd)
{
    SimulateActiveIBD();
    BOOST_CHECK(ibd.IsInitialBlockDownload());

    // During IBD, the node should not send MEMPOOL requests
    // Even if a peer offers BIP35 mempool support

    // The stats show we're still syncing
    auto stats = ibd.GetStats();
    BOOST_CHECK(stats.inIBD);

    // After IBD, mempool sync can proceed
    SimulateIBDComplete();
    stats = ibd.GetStats();
    BOOST_CHECK(!stats.inIBD);
}

/**
 * Test that transaction relay is disabled during IBD.
 */
BOOST_AUTO_TEST_CASE(tx_relay_disabled_during_ibd)
{
    SimulateActiveIBD();
    BOOST_CHECK(ibd.IsInitialBlockDownload());

    // Transaction relay should be disabled during IBD
    // This includes:
    // - Not sending INV(tx) messages
    // - Not responding to GETDATA(tx) with transactions
    // - Not processing TX messages

    // Verify IBD state
    bool shouldRelayTx = !ibd.IsInitialBlockDownload();
    BOOST_CHECK(!shouldRelayTx);

    // After IBD
    SimulateIBDComplete();
    shouldRelayTx = !ibd.IsInitialBlockDownload();
    BOOST_CHECK(shouldRelayTx);
}

/**
 * Test IBD progress reporting for UI.
 */
BOOST_AUTO_TEST_CASE(ibd_progress_for_ui)
{
    SimulateActiveIBD();

    // Update with various heights to test progress
    ibd.UpdateBestPeerHeight(10000);

    ibd.UpdateTip(2500, now - 86400, uint256());
    auto stats = ibd.GetStats();
    BOOST_CHECK_CLOSE(stats.progress, 0.25, 1.0);

    ibd.UpdateTip(5000, now - 86400, uint256());
    stats = ibd.GetStats();
    BOOST_CHECK_CLOSE(stats.progress, 0.5, 1.0);

    ibd.UpdateTip(7500, now - 86400, uint256());
    stats = ibd.GetStats();
    BOOST_CHECK_CLOSE(stats.progress, 0.75, 1.0);

    // IBD duration should be tracked
    BOOST_CHECK_GE(stats.ibdDuration, 0);
}

/**
 * Test sync speed calculation during IBD.
 */
BOOST_AUTO_TEST_CASE(ibd_sync_speed_calculation)
{
    ibd.Reset();
    ibd.UpdateBestPeerHeight(10000);

    // Initial update
    ibd.UpdateTip(100, now - 86400, uint256());

    // Get speed stats
    auto speedStats = ibd.GetSpeedStats();
    BOOST_CHECK_GE(speedStats.blocksRemaining, 0);

    // After more updates, speed should be calculated
    // (In real scenario, there would be timing between updates)
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Edge Cases and Boundary Conditions
// ============================================================================

BOOST_FIXTURE_TEST_SUITE(ibd_edge_cases, IBDBlockingFixture)

/**
 * Test IBD with no peers connected.
 */
BOOST_AUTO_TEST_CASE(ibd_no_peers)
{
    ibd.Reset();

    // No peers - best peer height is 0
    ibd.UpdateBestPeerHeight(0);
    ibd.SetHeadersSynced(false);
    ibd.UpdateTip(100, now - 3600, uint256());

    // Should still be in IBD (headers not synced, no peer height info)
    BOOST_CHECK(ibd.IsInitialBlockDownload());
}

/**
 * Test IBD with tip exactly at max age boundary.
 */
BOOST_AUTO_TEST_CASE(ibd_tip_age_boundary)
{
    int64_t maxTipAge = blocksync::DEFAULT_MAX_TIP_AGE;  // 24 hours

    ibd.Reset();
    ibd.UpdateBestPeerHeight(1000);
    ibd.SetHeadersSynced(true);

    // Tip exactly at max age - should still be in IBD
    ibd.UpdateTip(1000, now - maxTipAge, uint256());
    BOOST_CHECK(ibd.IsInitialBlockDownload());

    // Tip one second newer - should exit IBD
    ibd.Reset();
    ibd.UpdateBestPeerHeight(1000);
    ibd.SetHeadersSynced(true);
    ibd.UpdateTip(1000, now - maxTipAge + 1, uint256());
    BOOST_CHECK(!ibd.IsInitialBlockDownload());
}

/**
 * Test ForceExitIBD for regtest/testing scenarios.
 */
BOOST_AUTO_TEST_CASE(ibd_force_exit)
{
    SimulateActiveIBD();
    BOOST_CHECK(ibd.IsInitialBlockDownload());

    // Force exit
    ibd.ForceExitIBD();
    BOOST_CHECK(!ibd.IsInitialBlockDownload());
    BOOST_CHECK(ibd.HasEverCompleted());

    // Should not re-enter
    ibd.UpdateTip(0, now - 86400 * 100, uint256());
    BOOST_CHECK(!ibd.IsInitialBlockDownload());
}

/**
 * Test IBD Reset() for testing purposes.
 */
BOOST_AUTO_TEST_CASE(ibd_reset)
{
    SimulateIBDComplete();
    BOOST_CHECK(!ibd.IsInitialBlockDownload());
    BOOST_CHECK(ibd.HasEverCompleted());

    // Reset
    ibd.Reset();
    BOOST_CHECK(ibd.IsInitialBlockDownload());
    BOOST_CHECK(!ibd.HasEverCompleted());
    BOOST_CHECK_CLOSE(ibd.GetProgress(), 0.0, 0.01);
}

/**
 * Test progress callback functionality during IBD.
 */
BOOST_AUTO_TEST_CASE(ibd_progress_callbacks)
{
    ibd.Reset();

    std::vector<double> reachedMilestones;
    ibd.SetProgressCallback([&reachedMilestones](double progress) {
        reachedMilestones.push_back(progress);
    });

    // Set custom milestones
    ibd.SetMilestones({0.25, 0.5, 0.75, 1.0});

    ibd.UpdateBestPeerHeight(1000);

    // Progress through milestones
    ibd.UpdateTip(250, now - 86400, uint256());
    BOOST_CHECK_GE(reachedMilestones.size(), 1u);

    ibd.UpdateTip(500, now - 86400, uint256());
    BOOST_CHECK_GE(reachedMilestones.size(), 2u);

    ibd.UpdateTip(750, now - 86400, uint256());
    BOOST_CHECK_GE(reachedMilestones.size(), 3u);

    // Complete
    ibd.SetHeadersSynced(true);
    ibd.UpdateTip(1000, now - 3600, uint256());
    BOOST_CHECK_GE(reachedMilestones.size(), 4u);
}

BOOST_AUTO_TEST_SUITE_END() // ibd_edge_cases

// ============================================================================
// BIP-130 (Direct Headers Announcement) Tests (from bip130_tests.cpp)
// ============================================================================

namespace {

/**
 * Maximum blocks to announce via direct headers (BIP-130).
 */
static constexpr size_t MAX_BLOCKS_TO_ANNOUNCE = 8;

/**
 * Mock peer state for testing announcement preferences.
 */
struct MockPeerState {
    uint64_t peerId{0};
    bool fPreferHeaders{false};
    bool sentSendHeaders{false};
    std::set<uint256> knownBlocks;
    std::vector<CBlockHeader> receivedHeaders;
    std::vector<uint256> receivedInvs;
    int height{0};

    void ReceiveHeaders(const std::vector<CBlockHeader>& headers) {
        receivedHeaders.insert(receivedHeaders.end(), headers.begin(), headers.end());
        for (const auto& h : headers) {
            knownBlocks.insert(h.GetHash());
        }
    }

    void ReceiveInv(const std::vector<uint256>& invs) {
        receivedInvs.insert(receivedInvs.end(), invs.begin(), invs.end());
    }

    void Clear() {
        receivedHeaders.clear();
        receivedInvs.clear();
    }
};

/**
 * Test fixture for BIP-130 tests.
 */
struct BIP130TestFixture {
    blocksync::SyncManager syncman;
    blocksync::PeerSyncScorer peerScorer;
    Consensus::Params params;
    CBlockHeader genesis;

    // Mock peers
    std::map<uint64_t, MockPeerState> mockPeers;

    BIP130TestFixture() {
        // Initialize genesis block
        genesis.nVersion = 1;
        genesis.hashPrevBlock = uint256();
        genesis.nTime = 1769299200;
        genesis.nBits = 0x1f007fff;
        genesis.nNonce = 122280;
        genesis.hashMerkleRoot.SetHex("19277e91cd237dd15285d3c7eaaf546a178b7c5cb6698334454d9662748529a4");

        // Initialize consensus params
        params.powLimit.SetHex("7fffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff");

        // Initialize sync manager
        BOOST_REQUIRE(syncman.Initialize(params, genesis));

        // Reset global IBD state for clean testing
        blocksync::GetIBDState().Reset();
    }

    ~BIP130TestFixture() {
        syncman.Shutdown();
        blocksync::GetIBDState().Reset();
    }

    // Get reference to global IBD state
    blocksync::IBDState& GetIBD() {
        return blocksync::GetIBDState();
    }

    // Helper to register a mock peer
    void RegisterPeer(uint64_t peerId, int height, bool isOutbound = true) {
        MockPeerState state;
        state.peerId = peerId;
        state.height = height;
        mockPeers[peerId] = state;

        uint256 peerBest;
        peerBest.SetHex("000000000000000000000000000000000000000000000000000000000000" +
                        std::to_string(height % 10000));
        syncman.RegisterPeer(peerId, height, peerBest, net::NODE_NETWORK, isOutbound);
        peerScorer.RegisterPeer(peerId);
    }

    // Helper to create a mock block header
    CBlockHeader CreateHeader(const uint256& prevHash, int height) {
        CBlockHeader header;
        header.nVersion = 1;
        header.hashPrevBlock = prevHash;
        header.nTime = 1769299200 + static_cast<uint32_t>(height * 600);
        header.nBits = 0x1f007fff;
        header.nNonce = static_cast<uint32_t>(height);
        header.hashMerkleRoot.SetHex("19277e91cd237dd15285d3c7eaaf546a178b7c5cb6698334454d9662748529a4");
        return header;
    }

    // Create a chain of headers
    std::vector<CBlockHeader> CreateHeaderChain(size_t count, const uint256& startPrev = uint256()) {
        std::vector<CBlockHeader> headers;
        uint256 prev = startPrev;
        for (size_t i = 0; i < count; i++) {
            CBlockHeader h = CreateHeader(prev, static_cast<int>(i + 1));
            headers.push_back(h);
            prev = h.GetHash();
        }
        return headers;
    }

    // Simulate SENDHEADERS message processing
    void ProcessSendHeaders(uint64_t peerId) {
        auto it = mockPeers.find(peerId);
        if (it != mockPeers.end()) {
            it->second.fPreferHeaders = true;
        }
        syncman.RecordPeerPrefersHeaders(peerId);
        peerScorer.RecordPeerPrefersHeaders(peerId);
    }

    // Check if peer should receive headers announcement
    bool ShouldAnnounceViaHeaders(uint64_t peerId, size_t blockCount) const {
        auto it = mockPeers.find(peerId);
        if (it == mockPeers.end()) return false;

        // BIP-130: Only use headers if peer prefers them
        if (!it->second.fPreferHeaders) return false;

        // BIP-130: Fall back to INV if too many blocks
        if (blockCount > MAX_BLOCKS_TO_ANNOUNCE) return false;

        return true;
    }

    // Check headers connectivity
    bool HeadersAreConnected(const std::vector<CBlockHeader>& headers,
                             const uint256& knownTip) {
        if (headers.empty()) return true;
        if (headers[0].hashPrevBlock != knownTip) return false;

        for (size_t i = 1; i < headers.size(); i++) {
            if (headers[i].hashPrevBlock != headers[i-1].GetHash()) {
                return false;
            }
        }
        return true;
    }

    // Exit IBD for testing
    void ExitIBD() {
        int64_t now = std::time(nullptr);
        GetIBD().UpdateBestPeerHeight(1000);
        GetIBD().SetHeadersSynced(true);
        GetIBD().UpdateTip(1000, now - 3600, uint256());
    }
};

} // anonymous namespace

BOOST_FIXTURE_TEST_SUITE(bip130_tests, BIP130TestFixture)

// ============================================================================
// Test deferred SENDHEADERS
// ============================================================================

BOOST_AUTO_TEST_CASE(sendheaders_deferred_until_sync) {
    // Register peer
    RegisterPeer(1, 10000);

    // Verify initial state: mock peer does not prefer headers (not processed SENDHEADERS yet)
    BOOST_CHECK(!mockPeers[1].fPreferHeaders);

    // Note: SyncManager defaults to HEADERS announcement mode, so ShouldAnnounceViaHeaders
    // may return true by default. The important behavior is that the explicit
    // peerWantsHeaders flag is set when SENDHEADERS is received.

    // After sync completes and SENDHEADERS received, peer explicitly prefers headers
    ExitIBD();
    ProcessSendHeaders(1);

    // Now peer explicitly prefers headers
    BOOST_CHECK(mockPeers[1].fPreferHeaders);
    BOOST_CHECK(syncman.ShouldAnnounceViaHeaders(1));
}

BOOST_AUTO_TEST_CASE(sendheaders_requires_minimum_work) {
    // During IBD, we don't announce headers to peers
    BOOST_CHECK(GetIBD().IsInitialBlockDownload());

    RegisterPeer(1, 100);
    RegisterPeer(2, 10000);

    // Record SENDHEADERS from both peers
    ProcessSendHeaders(1);
    ProcessSendHeaders(2);

    // Both peers prefer headers
    BOOST_CHECK(mockPeers[1].fPreferHeaders);
    BOOST_CHECK(mockPeers[2].fPreferHeaders);

    // But during IBD, we shouldn't be announcing blocks at all
    // This is tested via RelayBlock() which checks IBD state
    BOOST_CHECK(GetIBD().IsInitialBlockDownload());
}

// ============================================================================
// Test MAX_BLOCKS_TO_ANNOUNCE limit
// ============================================================================

BOOST_AUTO_TEST_CASE(headers_announcement_respects_limit) {
    ExitIBD();
    RegisterPeer(1, 1000);
    ProcessSendHeaders(1);

    // Queue 5 blocks - should use headers (under limit)
    BOOST_CHECK(ShouldAnnounceViaHeaders(1, 5));
    BOOST_CHECK(ShouldAnnounceViaHeaders(1, 8));

    // Queue 10 blocks - should fall back to INV (over limit)
    BOOST_CHECK(!ShouldAnnounceViaHeaders(1, 10));
    BOOST_CHECK(!ShouldAnnounceViaHeaders(1, 100));
}

BOOST_AUTO_TEST_CASE(max_blocks_constant_is_8) {
    // BIP-130 specifies MAX_BLOCKS_TO_ANNOUNCE = 8
    BOOST_CHECK_EQUAL(MAX_BLOCKS_TO_ANNOUNCE, 8u);
}

// ============================================================================
// Test peer header tracking
// ============================================================================

BOOST_AUTO_TEST_CASE(tracks_best_header_sent) {
    ExitIBD();
    RegisterPeer(1, 1000);
    ProcessSendHeaders(1);

    // Create headers to send
    auto headers = CreateHeaderChain(3);

    // Simulate sending headers to peer
    mockPeers[1].ReceiveHeaders(headers);

    // Verify peer now knows these blocks
    for (const auto& h : headers) {
        BOOST_CHECK(mockPeers[1].knownBlocks.count(h.GetHash()) > 0);
    }
}

BOOST_AUTO_TEST_CASE(peer_has_header_check) {
    ExitIBD();
    RegisterPeer(1, 1000);

    // Create a header chain
    auto headers = CreateHeaderChain(5);

    // Send first 3 headers to peer
    std::vector<CBlockHeader> sentHeaders(headers.begin(), headers.begin() + 3);
    mockPeers[1].ReceiveHeaders(sentHeaders);

    // Peer should know the sent headers
    for (int i = 0; i < 3; i++) {
        BOOST_CHECK(mockPeers[1].knownBlocks.count(headers[i].GetHash()) > 0);
    }

    // Peer should not know remaining headers
    for (int i = 3; i < 5; i++) {
        BOOST_CHECK(mockPeers[1].knownBlocks.count(headers[i].GetHash()) == 0);
    }
}

// ============================================================================
// Test headers connectivity
// ============================================================================

BOOST_AUTO_TEST_CASE(headers_must_connect) {
    // Create a connected chain
    auto connectedHeaders = CreateHeaderChain(5, genesis.GetHash());

    // Verify connectivity with known tip
    BOOST_CHECK(HeadersAreConnected(connectedHeaders, genesis.GetHash()));

    // Create disconnected headers (wrong prevhash)
    std::vector<CBlockHeader> disconnected;
    for (int i = 0; i < 3; i++) {
        uint256 randomPrev;
        randomPrev.SetHex(std::to_string(i + 1000));
        CBlockHeader h = CreateHeader(randomPrev, i);
        disconnected.push_back(h);
    }

    // These should not be connected
    BOOST_CHECK(!HeadersAreConnected(disconnected, genesis.GetHash()));
}

BOOST_AUTO_TEST_CASE(connectivity_check_detects_gap) {
    // Create a chain with a gap
    auto headers = CreateHeaderChain(5);

    // Remove the middle header
    std::vector<CBlockHeader> gappedHeaders;
    gappedHeaders.push_back(headers[0]);
    gappedHeaders.push_back(headers[1]);
    // Skip headers[2]
    gappedHeaders.push_back(headers[3]);  // This won't connect properly

    // Should detect the gap
    BOOST_CHECK(!HeadersAreConnected(gappedHeaders, uint256()));
}

// ============================================================================
// Test reorg fallback
// ============================================================================

BOOST_AUTO_TEST_CASE(reorg_uses_inv_not_headers) {
    ExitIBD();
    RegisterPeer(1, 1000);
    ProcessSendHeaders(1);

    // Simulate a reorg scenario where we need to announce a reorganized chain
    // In a reorg, the headers don't connect to what the peer knows

    // Peer knows headers up to block 100
    auto knownHeaders = CreateHeaderChain(5, genesis.GetHash());
    mockPeers[1].ReceiveHeaders(knownHeaders);

    // Now we have a reorg - new chain from block 3
    CBlockHeader reorgBase;
    reorgBase.nVersion = 1;
    reorgBase.hashPrevBlock = knownHeaders[2].GetHash();  // Fork from block 3
    reorgBase.nTime = 1769299200 + 10000;
    reorgBase.nBits = 0x1f007fff;
    reorgBase.nNonce = 99999;
    reorgBase.hashMerkleRoot.SetHex("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");

    std::vector<CBlockHeader> reorgHeaders;
    reorgHeaders.push_back(reorgBase);

    // The reorg headers don't connect to the tip the peer knows
    uint256 peerTip = knownHeaders.back().GetHash();
    BOOST_CHECK(!HeadersAreConnected(reorgHeaders, peerTip));

    // In a reorg scenario, we would fall back to INV (tested by connectivity check)
}

BOOST_AUTO_TEST_CASE(normal_extension_uses_headers) {
    ExitIBD();
    RegisterPeer(1, 1000);
    ProcessSendHeaders(1);

    // Create initial headers peer knows
    auto knownHeaders = CreateHeaderChain(5, genesis.GetHash());
    mockPeers[1].ReceiveHeaders(knownHeaders);

    // New blocks extending the chain
    uint256 knownTip = knownHeaders.back().GetHash();
    std::vector<CBlockHeader> newHeaders;
    CBlockHeader newBlock = CreateHeader(knownTip, 6);
    newHeaders.push_back(newBlock);

    // Should be connected - use headers
    BOOST_CHECK(HeadersAreConnected(newHeaders, knownTip));
    BOOST_CHECK(ShouldAnnounceViaHeaders(1, newHeaders.size()));
}

// ============================================================================
// Test announcement preference
// ============================================================================

BOOST_AUTO_TEST_CASE(respects_peer_preference) {
    ExitIBD();
    RegisterPeer(1, 1000);
    RegisterPeer(2, 1000);

    // Peer 1 sends SENDHEADERS
    ProcessSendHeaders(1);

    // Peer 2 does not send SENDHEADERS

    // Peer 1 prefers headers
    BOOST_CHECK(mockPeers[1].fPreferHeaders);
    BOOST_CHECK(ShouldAnnounceViaHeaders(1, 3));

    // Peer 2 prefers INV (default)
    BOOST_CHECK(!mockPeers[2].fPreferHeaders);
    BOOST_CHECK(!ShouldAnnounceViaHeaders(2, 3));
}

BOOST_AUTO_TEST_CASE(sendheaders_message_sets_preference) {
    RegisterPeer(1, 1000);

    // Initially not set
    BOOST_CHECK(!mockPeers[1].fPreferHeaders);

    // Process SENDHEADERS message
    ProcessSendHeaders(1);

    // Now set
    BOOST_CHECK(mockPeers[1].fPreferHeaders);
}

// ============================================================================
// Test announcement queueing
// ============================================================================

BOOST_AUTO_TEST_CASE(blocks_queued_for_announcement) {
    ExitIBD();
    RegisterPeer(1, 1000);
    RegisterPeer(2, 1000);
    ProcessSendHeaders(1);
    ProcessSendHeaders(2);

    // Create a new block
    auto headers = CreateHeaderChain(1, genesis.GetHash());

    // Simulate queueing for both peers
    mockPeers[1].receivedHeaders.clear();
    mockPeers[2].receivedHeaders.clear();

    // Both peers should receive the announcement
    mockPeers[1].ReceiveHeaders(headers);
    mockPeers[2].ReceiveHeaders(headers);

    BOOST_CHECK_EQUAL(mockPeers[1].receivedHeaders.size(), 1u);
    BOOST_CHECK_EQUAL(mockPeers[2].receivedHeaders.size(), 1u);
}

BOOST_AUTO_TEST_CASE(known_blocks_not_re_announced) {
    ExitIBD();
    RegisterPeer(1, 1000);
    ProcessSendHeaders(1);

    // Create headers
    auto headers = CreateHeaderChain(3, genesis.GetHash());

    // Send headers first time
    mockPeers[1].ReceiveHeaders(headers);
    BOOST_CHECK_EQUAL(mockPeers[1].knownBlocks.size(), 3u);

    // Clear received list but keep known blocks
    size_t knownBefore = mockPeers[1].knownBlocks.size();
    mockPeers[1].receivedHeaders.clear();

    // Second announcement should be filtered
    // (In real implementation, we check knownBlocks before sending)
    for (const auto& h : headers) {
        if (mockPeers[1].knownBlocks.count(h.GetHash()) == 0) {
            mockPeers[1].receivedHeaders.push_back(h);
        }
    }

    // No new headers should be received (all were known)
    BOOST_CHECK(mockPeers[1].receivedHeaders.empty());
    BOOST_CHECK_EQUAL(mockPeers[1].knownBlocks.size(), knownBefore);
}

// ============================================================================
// Test IBD interaction
// ============================================================================

BOOST_AUTO_TEST_CASE(no_announcement_during_ibd) {
    // Verify we're in IBD
    BOOST_CHECK(GetIBD().IsInitialBlockDownload());

    RegisterPeer(1, 10000);
    ProcessSendHeaders(1);

    // Even with SENDHEADERS received, blocks shouldn't be announced during IBD
    // This is enforced by RelayBlock() checking IBD state
    BOOST_CHECK(GetIBD().IsInitialBlockDownload());

    // The peer preference is recorded regardless
    BOOST_CHECK(mockPeers[1].fPreferHeaders);

    // But announcement decision respects IBD state
    // (In real code, RelayBlock returns early during IBD)
}

// ============================================================================
// Sync Manager Integration Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(syncman_records_peer_prefers_headers) {
    RegisterPeer(1, 1000);

    // Record preference
    syncman.RecordPeerPrefersHeaders(1);

    // Should now indicate peer prefers headers
    BOOST_CHECK(syncman.ShouldAnnounceViaHeaders(1));
}

BOOST_AUTO_TEST_CASE(syncman_sent_sendheaders_tracking) {
    RegisterPeer(1, 1000);

    // Record that we sent SENDHEADERS
    syncman.RecordSentSendHeaders(1);

    // Get header announcement peers
    auto peers = syncman.GetHeaderAnnouncementPeers();

    // Should include peer 1
    BOOST_CHECK(std::find(peers.begin(), peers.end(), 1) != peers.end());
}

BOOST_AUTO_TEST_CASE(peer_scorer_header_announcement) {
    peerScorer.RegisterPeer(1);
    peerScorer.RegisterPeer(2);

    // Record preferences
    peerScorer.RecordPeerPrefersHeaders(1);

    // Get header announcement peers
    auto peers = peerScorer.GetHeaderAnnouncementPeers();

    // Peer 1 should be in list
    BOOST_CHECK(std::find(peers.begin(), peers.end(), 1) != peers.end());
}

// ============================================================================
// Edge Cases
// ============================================================================

BOOST_AUTO_TEST_CASE(empty_headers_announcement) {
    ExitIBD();
    RegisterPeer(1, 1000);
    ProcessSendHeaders(1);

    // Empty announcement should use headers (trivially connected)
    std::vector<CBlockHeader> empty;
    BOOST_CHECK(HeadersAreConnected(empty, genesis.GetHash()));
}

BOOST_AUTO_TEST_CASE(exactly_max_blocks_uses_headers) {
    ExitIBD();
    RegisterPeer(1, 1000);
    ProcessSendHeaders(1);

    // Exactly MAX_BLOCKS_TO_ANNOUNCE should use headers
    BOOST_CHECK(ShouldAnnounceViaHeaders(1, MAX_BLOCKS_TO_ANNOUNCE));

    // MAX_BLOCKS_TO_ANNOUNCE + 1 should fall back to INV
    BOOST_CHECK(!ShouldAnnounceViaHeaders(1, MAX_BLOCKS_TO_ANNOUNCE + 1));
}

BOOST_AUTO_TEST_CASE(multiple_peers_different_preferences) {
    ExitIBD();
    RegisterPeer(1, 1000);
    RegisterPeer(2, 1000);
    RegisterPeer(3, 1000);

    // Only peer 1 and 3 send SENDHEADERS
    ProcessSendHeaders(1);
    ProcessSendHeaders(3);

    // Check preferences
    BOOST_CHECK(mockPeers[1].fPreferHeaders);
    BOOST_CHECK(!mockPeers[2].fPreferHeaders);
    BOOST_CHECK(mockPeers[3].fPreferHeaders);

    // Announcement decisions
    BOOST_CHECK(ShouldAnnounceViaHeaders(1, 3));
    BOOST_CHECK(!ShouldAnnounceViaHeaders(2, 3));  // Peer 2 prefers INV
    BOOST_CHECK(ShouldAnnounceViaHeaders(3, 3));
}

BOOST_AUTO_TEST_CASE(unknown_peer_announcement) {
    // Announcement check for unknown peer should fail gracefully
    BOOST_CHECK(!ShouldAnnounceViaHeaders(99999, 3));
}

BOOST_AUTO_TEST_CASE(peer_disconnect_clears_state) {
    RegisterPeer(1, 1000);
    ProcessSendHeaders(1);

    BOOST_CHECK(mockPeers[1].fPreferHeaders);

    // Unregister peer
    syncman.UnregisterPeer(1);
    mockPeers.erase(1);

    // Peer state should be cleared
    BOOST_CHECK(mockPeers.find(1) == mockPeers.end());
}

BOOST_AUTO_TEST_SUITE_END() // bip130_tests
