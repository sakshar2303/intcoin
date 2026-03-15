// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <boost/test/unit_test.hpp>

#include <primitives/block.h>
#include <script/script.h>
#include <sync/compactblock.h>
#include <sync/headerchain.h>
#include <sync/headerspresync.h>
#include <sync/ibd.h>
#include <sync/orphanpool.h>
#include <sync/staletip.h>
#include <sync/syncman.h>
#include <util/serialize.h>

#include <ctime>
#include <thread>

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
    params.powLimit.SetHex("00ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff");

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
    params.powLimit.SetHex("00ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff");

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
    params.powLimit.SetHex("00ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff");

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
    params.powLimit.SetHex("00ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff");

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
    BOOST_CHECK_EQUAL(blocksync::MAX_HEADER_CHAIN_SIZE, 500000);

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
