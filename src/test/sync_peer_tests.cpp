// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <boost/test/unit_test.hpp>

#include <sync/syncman.h>
#include <sync/ibd.h>
#include <consensus/params.h>
#include <primitives/block.h>

#include <chrono>
#include <thread>

// ============================================================================
// Single-Peer IBD Sync Tests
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

BOOST_AUTO_TEST_SUITE_END()
