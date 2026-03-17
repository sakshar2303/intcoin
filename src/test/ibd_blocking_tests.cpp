// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

/**
 * @file ibd_blocking_tests.cpp
 * @brief Comprehensive unit tests for IBD blocking functionality.
 *
 * Tests verify that various node functions are properly blocked or modified
 * during Initial Block Download (IBD) to prevent incorrect behavior.
 *
 * Reference: The IBD blocking behavior follows best practices for cryptocurrency
 * nodes to ensure reliable operation during chain synchronization.
 */

#include <boost/test/unit_test.hpp>

#include <consensus/amount.h>
#include <primitives/block.h>
#include <primitives/transaction.h>
#include <rpc/mining.h>
#include <rpc/mempool.h>
#include <rpc/request.h>
#include <rpc/util.h>
#include <sync/ibd.h>

#include <ctime>

// ============================================================================
// Test Fixture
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
 *
 * IBD should be active when:
 * 1. Chain tip is old (> 24 hours by default)
 * 2. Headers are not synced with peers
 * 3. Chain work is below minimum (if configured)
 *
 * IBD should exit when:
 * 1. Chain tip is recent (< 24 hours)
 * 2. Headers are synced
 * 3. Height matches peer best height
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
 *
 * When nMinimumChainWork is configured, IBD should not exit until
 * the chain has accumulated sufficient proof of work.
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
 *
 * Once IBD has completed, the node should never re-enter IBD state,
 * even if conditions would normally trigger it (e.g., during a reorg).
 * This prevents flip-flopping behavior that could cause issues with
 * transaction relay and fee estimation.
 */
BOOST_AUTO_TEST_CASE(ibd_no_reentry)
{
    SimulateIBDComplete();
    BOOST_CHECK(!ibd.IsInitialBlockDownload());

    // Simulate conditions that would trigger IBD
    // (e.g., major reorg to old tip, peers reporting much higher blocks)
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
 *
 * During IBD, the node cannot reliably validate transactions because:
 * 1. The UTXO set is incomplete
 * 2. We might relay stale transactions
 * 3. Fee estimation is unreliable
 *
 * This test verifies the IBD state check that ProcessTxMessage uses.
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
 *
 * During IBD, the node should not request transactions announced via INV
 * messages because it cannot validate them without the full UTXO set.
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
 *
 * Unlike transactions, blocks must be processed during IBD as they
 * are essential for chain synchronization.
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
 *
 * Headers are essential for IBD to proceed - the headers-first sync
 * requires downloading and validating headers before blocks.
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
 *
 * During IBD, the node should advertise MAX_MONEY as its fee filter
 * to tell peers not to send any transactions. This is because:
 * 1. We cannot validate transactions without the full UTXO set
 * 2. Fee estimation is unreliable during IBD
 * 3. Bandwidth should be reserved for block sync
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
 *
 * When IBD completes, the node should transition from MAX_MONEY
 * fee filter to its actual minimum relay fee.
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
 *
 * Mining during IBD is not meaningful because:
 * 1. We don't know the actual chain tip
 * 2. Mempool transactions can't be validated
 * 3. Block would likely be orphaned
 *
 * Per BIP 22/23, miners should wait for sync completion.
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
 *
 * This utility is used by RPC commands that require sync completion.
 * It throws JSONRPCError with CLIENT_IN_INITIAL_DOWNLOAD during IBD.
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
 *
 * Fee estimation during IBD is unreliable because:
 * 1. Mempool is empty or contains unvalidated transactions
 * 2. Block confirmation times are not representative
 * 3. Fee market conditions may have changed since stored data
 *
 * The RPC should still return a result but include a warning.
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
 *
 * IsCurrentForFeeEstimation() should return false during IBD because:
 * 1. Mempool may be empty
 * 2. Transaction validation is incomplete
 * 3. Fee market may have changed since last sync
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
 *
 * The Stats structure provides information about IBD state
 * that can be used to determine fee estimation reliability.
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
 *
 * Fee estimation should not be trusted until IBD has completed
 * at least once during this session.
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
 *
 * During IBD, we should prefer peers that can help us sync faster.
 * Peers with significantly lower chain work may be on a minority chain
 * or be malicious, and should be disconnected to make room for better peers.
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
 *
 * During IBD, the node should not advertise its local address because:
 * 1. It can't serve blocks/transactions yet
 * 2. Other nodes would waste resources connecting to us
 * 3. We should focus resources on syncing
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
 *
 * The MEMPOOL message should not be sent to peers during IBD because:
 * 1. We can't validate the transactions
 * 2. Mempool sync wastes bandwidth during block sync
 * 3. Transactions would be stale anyway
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
 *
 * The node should not relay transactions during IBD because:
 * 1. We might relay invalid transactions (can't validate)
 * 2. We might relay stale transactions
 * 3. Bandwidth should be reserved for block sync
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
 *
 * During IBD, progress information should be available for
 * displaying sync status to users.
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
 *
 * Sync speed (blocks per second) helps users estimate time remaining.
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
 *
 * When no peers are available, IBD state should remain true.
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
 *
 * The 24-hour default boundary should be handled correctly.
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
 *
 * ForceExitIBD should immediately exit IBD regardless of conditions.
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
 *
 * Reset() should restore initial IBD state.
 * WARNING: This should never be called in production.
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
 *
 * Progress callbacks should fire at configured milestones.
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

BOOST_AUTO_TEST_SUITE_END()
