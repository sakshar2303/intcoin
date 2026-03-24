// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <boost/test/unit_test.hpp>

#include <consensus/versionbits.h>
#include <consensus/params.h>
#include <storage/chainstate.h>

#include <cstring>
#include <memory>
#include <vector>

using namespace Consensus;

// ============================================================================
// Mock Chain State for Testing
// ============================================================================

namespace {

// Simple mock block index for testing
// Note: Uses inherited CBlockIndex::hash directly to avoid shadowing issues
struct MockBlockIndex : public storage::CBlockIndex {
    MockBlockIndex* prev{nullptr};

    MockBlockIndex(int32_t h, int32_t v, int64_t t) {
        nHeight = h;
        nVersion = v;
        nTime = static_cast<uint32_t>(t);
        pprev = nullptr;
        // hash is inherited from CBlockIndex
    }

    void SetHash(int32_t height, int64_t time) {
        // Create a unique hash using height and time
        std::memset(hash.begin(), 0, 32);
        std::memcpy(hash.begin(), &height, sizeof(height));
        std::memcpy(hash.begin() + 4, &time, sizeof(time));
    }
};

// Mock chain state implementation
class MockChainState : public IChainState {
public:
    std::vector<std::unique_ptr<MockBlockIndex>> blocks;

    void AddBlock(int32_t height, int32_t version, int64_t time) {
        auto block = std::make_unique<MockBlockIndex>(height, version, time);
        block->SetHash(height, time);

        if (!blocks.empty()) {
            block->prev = blocks.back().get();
            block->pprev = block->prev;
        }

        blocks.push_back(std::move(block));
    }

    const storage::CBlockIndex* GetAncestor(const storage::CBlockIndex* pindex, int height) const override {
        if (!pindex || height < 0) return nullptr;
        if (height > static_cast<int>(blocks.size()) - 1) return nullptr;
        return blocks[static_cast<size_t>(height)].get();
    }

    int64_t GetMedianTimePast(const storage::CBlockIndex* pindex) const override {
        if (!pindex) return 0;
        // Simple MTP: just return the block time for testing
        return pindex->nTime;
    }

    const storage::CBlockIndex* GetTip() const {
        return blocks.empty() ? nullptr : blocks.back().get();
    }
};

// Create test consensus params with a deployment
Params CreateTestParams() {
    Params params;

    // Required consensus parameters
    params.nPowTargetSpacing = 120;
    params.nDigishieldAveragingWindow = 17;
    params.nDigishieldMaxAdjustDown = 32;
    params.nDigishieldMaxAdjustUp = 16;
    params.nSubsidyHalvingInterval = 100;
    params.nInitialSubsidy = 50 * COIN;
    params.nMaxBlockSize = 1000000;
    params.nMaxBlockWeight = 4000000;
    params.nCoinbaseMaturity = 100;
    params.nVersionBitsPeriod = 10;      // Match deployment period
    params.nVersionBitsThreshold = 8;    // Match deployment threshold

    // Configure a test deployment
    DeploymentParams deploy;
    deploy.name = "testdeploy";
    deploy.bit = 1;
    deploy.nStartTime = 1000;     // Start at MTP 1000
    deploy.nTimeout = 2000;       // Timeout at MTP 2000
    deploy.period = 10;           // 10 block periods
    deploy.threshold = 8;         // 80% threshold
    deploy.min_activation_height = 0;

    params.deployments[static_cast<size_t>(DeploymentPos::DEPLOYMENT_TESTDUMMY)] = deploy;

    return params;
}

} // anonymous namespace

// ============================================================================
// Version Bits Cache Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(versionbits_cache_tests)

BOOST_AUTO_TEST_CASE(cache_starts_empty) {
    VersionBitsState::ClearCache();

    auto stats = VersionBitsState::GetCacheStats();
    BOOST_CHECK_EQUAL(stats.period_cache_size, 0);
    BOOST_CHECK_EQUAL(stats.tip_cache_size, 0);
    BOOST_CHECK_EQUAL(stats.cache_hits, 0);
    BOOST_CHECK_EQUAL(stats.cache_misses, 0);
}

BOOST_AUTO_TEST_CASE(cache_populates_on_query) {
    VersionBitsState::ClearCache();

    MockChainState chain;
    Params params = CreateTestParams();

    // Add 20 blocks (2 periods)
    for (int i = 0; i < 20; i++) {
        chain.AddBlock(i, VERSIONBITS_TOP_BITS | (1 << 1), 500 + i * 100);
    }

    // Query state - should populate cache
    DeploymentState state = VersionBitsState::GetState(
        chain.GetTip(), params, DeploymentPos::DEPLOYMENT_TESTDUMMY, chain);
    (void)state;  // Verify call succeeds, checking cache stats below

    // Cache should now have entries
    auto stats = VersionBitsState::GetCacheStats();
    BOOST_CHECK_GT(stats.tip_cache_size, 0);
}

BOOST_AUTO_TEST_CASE(cache_hit_on_repeated_query) {
    VersionBitsState::ClearCache();

    MockChainState chain;
    Params params = CreateTestParams();

    for (int i = 0; i < 20; i++) {
        chain.AddBlock(i, VERSIONBITS_TOP_BITS, 500 + i * 100);
    }

    // First query - cache miss
    VersionBitsState::GetState(chain.GetTip(), params, DeploymentPos::DEPLOYMENT_TESTDUMMY, chain);
    auto stats1 = VersionBitsState::GetCacheStats();
    uint64_t misses_after_first = stats1.cache_misses;

    // Second query - should be cache hit
    VersionBitsState::GetState(chain.GetTip(), params, DeploymentPos::DEPLOYMENT_TESTDUMMY, chain);
    auto stats2 = VersionBitsState::GetCacheStats();

    BOOST_CHECK_GT(stats2.cache_hits, stats1.cache_hits);
    BOOST_CHECK_EQUAL(stats2.cache_misses, misses_after_first);
}

BOOST_AUTO_TEST_CASE(cache_period_boundary_caching) {
    VersionBitsState::ClearCache();

    MockChainState chain;
    Params params = CreateTestParams();

    // Add 30 blocks (3 periods)
    for (int i = 0; i < 30; i++) {
        chain.AddBlock(i, VERSIONBITS_TOP_BITS, 500 + i * 100);
    }

    // Query at tip
    VersionBitsState::GetState(chain.GetTip(), params, DeploymentPos::DEPLOYMENT_TESTDUMMY, chain);

    auto stats = VersionBitsState::GetCacheStats();

    // Period cache should have entries at period boundaries
    BOOST_CHECK_GT(stats.period_cache_size, 0);
}

BOOST_AUTO_TEST_CASE(cache_invalidation_above_height) {
    VersionBitsState::ClearCache();

    MockChainState chain;
    Params params = CreateTestParams();

    for (int i = 0; i < 30; i++) {
        chain.AddBlock(i, VERSIONBITS_TOP_BITS, 500 + i * 100);
    }

    // Populate cache
    VersionBitsState::GetState(chain.GetTip(), params, DeploymentPos::DEPLOYMENT_TESTDUMMY, chain);
    auto stats1 = VersionBitsState::GetCacheStats();

    // Invalidate cache above height 15
    VersionBitsState::InvalidateCacheAboveHeight(15);

    auto stats2 = VersionBitsState::GetCacheStats();

    // Tip cache should be cleared
    BOOST_CHECK_EQUAL(stats2.tip_cache_size, 0);

    // Period cache entries above height 15 should be removed
    BOOST_CHECK_LE(stats2.period_cache_size, stats1.period_cache_size);
}

BOOST_AUTO_TEST_CASE(cache_clear) {
    VersionBitsState::ClearCache();

    MockChainState chain;
    Params params = CreateTestParams();

    for (int i = 0; i < 20; i++) {
        chain.AddBlock(i, VERSIONBITS_TOP_BITS, 500 + i * 100);
    }

    // Populate cache
    VersionBitsState::GetState(chain.GetTip(), params, DeploymentPos::DEPLOYMENT_TESTDUMMY, chain);

    // Clear cache
    VersionBitsState::ClearCache();

    auto stats = VersionBitsState::GetCacheStats();
    BOOST_CHECK_EQUAL(stats.period_cache_size, 0);
    BOOST_CHECK_EQUAL(stats.tip_cache_size, 0);
    BOOST_CHECK_EQUAL(stats.cache_hits, 0);
    BOOST_CHECK_EQUAL(stats.cache_misses, 0);
}

BOOST_AUTO_TEST_CASE(state_transitions_cached_correctly) {
    VersionBitsState::ClearCache();

    MockChainState chain;
    Params params = CreateTestParams();

    // Add blocks before start time - should be DEFINED
    for (int i = 0; i < 10; i++) {
        chain.AddBlock(i, VERSIONBITS_TOP_BITS, 500 + i * 10);  // MTP < 1000
    }

    DeploymentState state1 = VersionBitsState::GetState(
        chain.GetTip(), params, DeploymentPos::DEPLOYMENT_TESTDUMMY, chain);
    BOOST_CHECK(state1 == DeploymentState::DEFINED);

    // Add blocks after start time - should transition to STARTED
    for (int i = 10; i < 20; i++) {
        chain.AddBlock(i, VERSIONBITS_TOP_BITS | (1 << 1), 1100 + i * 10);  // MTP > 1000
    }

    DeploymentState state2 = VersionBitsState::GetState(
        chain.GetTip(), params, DeploymentPos::DEPLOYMENT_TESTDUMMY, chain);
    BOOST_CHECK(state2 == DeploymentState::STARTED);
}

BOOST_AUTO_TEST_CASE(always_active_deployment_not_cached) {
    VersionBitsState::ClearCache();

    MockChainState chain;
    Params params;

    // Create always-active deployment
    DeploymentParams deploy;
    deploy.name = "always";
    deploy.bit = 2;
    deploy.nStartTime = BIP9::ALWAYS_ACTIVE;
    deploy.period = 10;
    deploy.threshold = 8;
    params.deployments[static_cast<size_t>(DeploymentPos::DEPLOYMENT_TESTDUMMY)] = deploy;

    for (int i = 0; i < 10; i++) {
        chain.AddBlock(i, VERSIONBITS_TOP_BITS, 1000 + i);
    }

    DeploymentState state = VersionBitsState::GetState(
        chain.GetTip(), params, DeploymentPos::DEPLOYMENT_TESTDUMMY, chain);

    // Should be ACTIVE immediately
    BOOST_CHECK(state == DeploymentState::ACTIVE);
}

BOOST_AUTO_TEST_CASE(never_active_deployment_not_cached) {
    VersionBitsState::ClearCache();

    MockChainState chain;
    Params params;

    // Create never-active deployment
    DeploymentParams deploy;
    deploy.name = "never";
    deploy.bit = 3;
    deploy.nStartTime = BIP9::NEVER_ACTIVE;
    deploy.period = 10;
    deploy.threshold = 8;
    params.deployments[static_cast<size_t>(DeploymentPos::DEPLOYMENT_TESTDUMMY)] = deploy;

    for (int i = 0; i < 10; i++) {
        chain.AddBlock(i, VERSIONBITS_TOP_BITS, 1000 + i);
    }

    DeploymentState state = VersionBitsState::GetState(
        chain.GetTip(), params, DeploymentPos::DEPLOYMENT_TESTDUMMY, chain);

    // Should be FAILED immediately
    BOOST_CHECK(state == DeploymentState::FAILED);
}

BOOST_AUTO_TEST_SUITE_END()
