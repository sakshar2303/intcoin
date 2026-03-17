// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <boost/test/unit_test.hpp>

#include <storage/blockstore.h>
#include <storage/ibd_optimizations.h>
#include <sync/ibd.h>

#include <ctime>

// ============================================================================
// IBD-Aware Storage Optimizations Tests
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
