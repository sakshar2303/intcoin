// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <consensus/fork.h>

#include <boost/test/unit_test.hpp>

BOOST_AUTO_TEST_SUITE(fork_tests)

BOOST_AUTO_TEST_CASE(fork_result_strings) {
    BOOST_CHECK_EQUAL(std::string(consensus::ForkResultToString(consensus::ForkResult::OK)), "OK");
    BOOST_CHECK_EQUAL(std::string(consensus::ForkResultToString(consensus::ForkResult::SHALLOW_REORG)), "SHALLOW_REORG");
    BOOST_CHECK_EQUAL(std::string(consensus::ForkResultToString(consensus::ForkResult::DEEP_REORG_DETECTED)), "DEEP_REORG_DETECTED");
    BOOST_CHECK_EQUAL(std::string(consensus::ForkResultToString(consensus::ForkResult::DEEP_REORG_REJECTED)), "DEEP_REORG_REJECTED");
    BOOST_CHECK_EQUAL(std::string(consensus::ForkResultToString(consensus::ForkResult::CHECKPOINT_VIOLATION)), "CHECKPOINT_VIOLATION");
    BOOST_CHECK_EQUAL(std::string(consensus::ForkResultToString(consensus::ForkResult::INVALID_CHAIN)), "INVALID_CHAIN");
    BOOST_CHECK_EQUAL(std::string(consensus::ForkResultToString(consensus::ForkResult::STALE_TIP)), "STALE_TIP");
    BOOST_CHECK_EQUAL(std::string(consensus::ForkResultToString(consensus::ForkResult::COMPETING_CHAINS)), "COMPETING_CHAINS");
    BOOST_CHECK_EQUAL(std::string(consensus::ForkResultToString(consensus::ForkResult::ECLIPSE_SUSPECTED)), "ECLIPSE_SUSPECTED");
}

BOOST_AUTO_TEST_CASE(checkpoint_struct) {
    uint256 hash;
    hash.SetHex("d47c30248e91c62c06eec2a698c1a2da0929d473189a88a5fea95cf5f7c60d58");

    consensus::Checkpoint cp(0, hash, "Genesis");

    BOOST_CHECK_EQUAL(cp.height, 0);
    BOOST_CHECK_EQUAL(cp.hash, hash);
    BOOST_CHECK_EQUAL(cp.name, "Genesis");
}

BOOST_AUTO_TEST_CASE(fork_protection_config_defaults) {
    consensus::ForkProtectionConfig config;

    BOOST_CHECK_EQUAL(config.max_reorg_depth, 100);
    BOOST_CHECK_EQUAL(config.warning_reorg_depth, 6);
    BOOST_CHECK(!config.allow_deep_reorg);
    BOOST_CHECK(config.enforce_checkpoints);
    BOOST_CHECK(config.add_automatic_checkpoints);
    BOOST_CHECK_EQUAL(config.automatic_checkpoint_depth, 2016);
    BOOST_CHECK_EQUAL(config.stale_tip_age_seconds, 3600);
    BOOST_CHECK_EQUAL(config.finality_depth, 100);
}

BOOST_AUTO_TEST_CASE(fork_protection_checkpoints) {
    consensus::ForkProtection fp;
    consensus::ForkProtectionConfig config;
    fp.Initialize(config);

    uint256 hash1;
    hash1.SetHex("1111111111111111111111111111111111111111111111111111111111111111");
    uint256 hash2;
    hash2.SetHex("2222222222222222222222222222222222222222222222222222222222222222");

    // Add checkpoint
    fp.AddCheckpoint(consensus::Checkpoint(100, hash1, "Test"));

    // Verify checkpoint exists
    auto cp = fp.GetCheckpoint(100);
    BOOST_REQUIRE(cp.has_value());
    BOOST_CHECK_EQUAL(cp->height, 100);
    BOOST_CHECK_EQUAL(cp->hash, hash1);

    // Check against checkpoints
    BOOST_CHECK(fp.CheckAgainstCheckpoints(hash1, 100));  // Correct hash
    BOOST_CHECK(!fp.CheckAgainstCheckpoints(hash2, 100)); // Wrong hash

    // Non-checkpointed height
    BOOST_CHECK(fp.CheckAgainstCheckpoints(hash2, 50));

    // Remove checkpoint
    fp.RemoveCheckpoint(100);
    cp = fp.GetCheckpoint(100);
    BOOST_CHECK(!cp.has_value());
}

BOOST_AUTO_TEST_CASE(fork_protection_multiple_checkpoints) {
    consensus::ForkProtection fp;
    consensus::ForkProtectionConfig config;
    fp.Initialize(config);

    std::vector<consensus::Checkpoint> checkpoints;
    uint256 hash;

    hash.SetHex("1111111111111111111111111111111111111111111111111111111111111111");
    checkpoints.emplace_back(100, hash, "Block 100");

    hash.SetHex("2222222222222222222222222222222222222222222222222222222222222222");
    checkpoints.emplace_back(200, hash, "Block 200");

    hash.SetHex("3333333333333333333333333333333333333333333333333333333333333333");
    checkpoints.emplace_back(300, hash, "Block 300");

    fp.AddCheckpoints(checkpoints);

    auto all = fp.GetCheckpoints();
    BOOST_CHECK_EQUAL(all.size(), 3);

    auto highest = fp.GetHighestCheckpoint();
    BOOST_REQUIRE(highest.has_value());
    BOOST_CHECK_EQUAL(highest->height, 300);
}

BOOST_AUTO_TEST_CASE(fork_protection_shallow_reorg) {
    consensus::ForkProtection fp;
    consensus::ForkProtectionConfig config;
    config.max_reorg_depth = 100;
    config.warning_reorg_depth = 6;
    fp.Initialize(config);

    uint256 current_tip;
    current_tip.SetHex("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
    uint256 new_tip;
    new_tip.SetHex("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb");

    // Shallow reorg (3 blocks)
    auto result = fp.ValidateReorg(current_tip, 1000, new_tip, 1001, 997);
    BOOST_CHECK(result == consensus::ForkResult::OK);

    // Medium reorg (10 blocks) - should trigger warning
    result = fp.ValidateReorg(current_tip, 1000, new_tip, 1005, 990);
    BOOST_CHECK(result == consensus::ForkResult::SHALLOW_REORG);
}

BOOST_AUTO_TEST_CASE(fork_protection_deep_reorg_rejected) {
    consensus::ForkProtection fp;
    consensus::ForkProtectionConfig config;
    config.max_reorg_depth = 100;
    config.allow_deep_reorg = false;
    fp.Initialize(config);

    uint256 current_tip;
    current_tip.SetHex("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
    uint256 new_tip;
    new_tip.SetHex("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb");

    // Deep reorg (150 blocks) - should be rejected
    auto result = fp.ValidateReorg(current_tip, 1000, new_tip, 1010, 850);
    BOOST_CHECK(result == consensus::ForkResult::DEEP_REORG_REJECTED);
}

BOOST_AUTO_TEST_CASE(fork_protection_checkpoint_violation) {
    consensus::ForkProtection fp;
    consensus::ForkProtectionConfig config;
    fp.Initialize(config);

    // Add checkpoint at height 500
    uint256 cp_hash;
    cp_hash.SetHex("5555555555555555555555555555555555555555555555555555555555555555");
    fp.AddCheckpoint(consensus::Checkpoint(500, cp_hash, "Checkpoint"));

    uint256 current_tip;
    current_tip.SetHex("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
    uint256 new_tip;
    new_tip.SetHex("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb");

    // Update current height to 600
    fp.UpdateTip(current_tip, 600, 0);

    // Reorg from fork point 450 would orphan checkpoint at 500
    auto result = fp.ValidateReorg(current_tip, 600, new_tip, 605, 450);
    BOOST_CHECK(result == consensus::ForkResult::CHECKPOINT_VIOLATION);
}

BOOST_AUTO_TEST_CASE(fork_protection_chain_lock) {
    consensus::ForkProtection fp;
    consensus::ForkProtectionConfig config;
    fp.Initialize(config);

    BOOST_CHECK(!fp.IsChainLocked());

    fp.LockChain();
    BOOST_CHECK(fp.IsChainLocked());

    uint256 current_tip;
    current_tip.SetHex("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
    uint256 new_tip;
    new_tip.SetHex("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb");

    // Even shallow reorg should be rejected when locked
    auto result = fp.ValidateReorg(current_tip, 100, new_tip, 101, 99);
    BOOST_CHECK(result == consensus::ForkResult::DEEP_REORG_REJECTED);

    fp.UnlockChain();
    BOOST_CHECK(!fp.IsChainLocked());

    // Should work now
    result = fp.ValidateReorg(current_tip, 100, new_tip, 101, 99);
    BOOST_CHECK(result == consensus::ForkResult::OK);
}

BOOST_AUTO_TEST_CASE(fork_protection_force_accept) {
    consensus::ForkProtection fp;
    consensus::ForkProtectionConfig config;
    config.max_reorg_depth = 10;
    fp.Initialize(config);

    uint256 current_tip;
    current_tip.SetHex("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
    uint256 new_tip;
    new_tip.SetHex("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb");

    // Deep reorg should be rejected
    auto result = fp.ValidateReorg(current_tip, 100, new_tip, 105, 80);
    BOOST_CHECK(result == consensus::ForkResult::DEEP_REORG_REJECTED);

    // Force accept this specific tip
    fp.ForceAcceptReorg(new_tip);

    // Should now be allowed
    result = fp.ValidateReorg(current_tip, 100, new_tip, 105, 80);
    BOOST_CHECK(result == consensus::ForkResult::OK);

    // But only once
    result = fp.ValidateReorg(current_tip, 100, new_tip, 105, 80);
    BOOST_CHECK(result == consensus::ForkResult::DEEP_REORG_REJECTED);
}

BOOST_AUTO_TEST_CASE(fork_protection_block_finality) {
    consensus::ForkProtection fp;
    consensus::ForkProtectionConfig config;
    config.finality_depth = 100;
    fp.Initialize(config);

    uint256 tip;
    tip.SetHex("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
    fp.UpdateTip(tip, 500, 0);

    // Block 400 (100 blocks behind) should be final
    BOOST_CHECK(fp.IsBlockFinal(400));

    // Block 450 (50 blocks behind) should not be final
    BOOST_CHECK(!fp.IsBlockFinal(450));

    // Block 500 (current) should not be final
    BOOST_CHECK(!fp.IsBlockFinal(500));

    BOOST_CHECK_EQUAL(fp.GetFinalityDepth(), 100);
}

BOOST_AUTO_TEST_CASE(fork_protection_stale_tip) {
    consensus::ForkProtection fp;
    consensus::ForkProtectionConfig config;
    config.stale_tip_age_seconds = 3600;  // 1 hour
    config.alert_on_stale_tip = true;
    fp.Initialize(config);

    uint256 tip;
    tip.SetHex("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");

    // Recent block - not stale
    int64_t now = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()
    ).count();
    fp.UpdateTip(tip, 100, now);
    BOOST_CHECK(fp.CheckStaleTip() == consensus::ForkResult::OK);

    // Old block - stale
    fp.UpdateTip(tip, 100, now - 7200);  // 2 hours ago
    BOOST_CHECK(fp.CheckStaleTip() == consensus::ForkResult::STALE_TIP);
}

BOOST_AUTO_TEST_CASE(fork_protection_eclipse_detection) {
    consensus::ForkProtection fp;
    consensus::ForkProtectionConfig config;
    config.eclipse_detection_window = 10;
    config.alert_on_eclipse_suspected = true;
    fp.Initialize(config);

    // Record blocks from multiple sources
    for (int i = 0; i < 10; ++i) {
        fp.RecordBlockSource(i % 3);  // 3 different peers
    }
    BOOST_CHECK(fp.CheckEclipseAttack() == consensus::ForkResult::OK);

    // Now simulate eclipse - all from same peer
    consensus::ForkProtection fp2;
    fp2.Initialize(config);
    for (int i = 0; i < 10; ++i) {
        fp2.RecordBlockSource(1);  // Same peer
    }
    BOOST_CHECK(fp2.CheckEclipseAttack() == consensus::ForkResult::ECLIPSE_SUSPECTED);
}

BOOST_AUTO_TEST_CASE(fork_protection_chain_tips) {
    consensus::ForkProtection fp;
    consensus::ForkProtectionConfig config;
    fp.Initialize(config);

    consensus::ChainTip tip1;
    tip1.hash.SetHex("1111111111111111111111111111111111111111111111111111111111111111");
    tip1.height = 100;
    tip1.is_active = true;
    tip1.status = "active";

    consensus::ChainTip tip2;
    tip2.hash.SetHex("2222222222222222222222222222222222222222222222222222222222222222");
    tip2.height = 99;
    tip2.is_active = false;
    tip2.status = "valid-fork";

    fp.RegisterChainTip(tip1);
    fp.RegisterChainTip(tip2);

    auto tips = fp.GetChainTips();
    BOOST_CHECK_EQUAL(tips.size(), 2);
}

BOOST_AUTO_TEST_CASE(fork_protection_stats) {
    consensus::ForkProtection fp;
    consensus::ForkProtectionConfig config;
    fp.Initialize(config);

    uint256 tip;
    tip.SetHex("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
    fp.UpdateTip(tip, 100, 1000);

    auto stats = fp.GetStats();
    BOOST_CHECK_EQUAL(stats.current_height, 100);
    BOOST_CHECK_EQUAL(stats.last_block_time, 1000);
    BOOST_CHECK_EQUAL(stats.total_reorgs, 0);
}

BOOST_AUTO_TEST_CASE(fork_protection_events) {
    consensus::ForkProtection fp;
    consensus::ForkProtectionConfig config;
    fp.Initialize(config);

    // Initially no events
    auto events = fp.GetRecentEvents(10);
    BOOST_CHECK(events.empty());

    // Trigger an event by doing a reorg
    uint256 old_tip;
    old_tip.SetHex("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
    uint256 new_tip;
    new_tip.SetHex("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb");

    fp.NotifyReorg(old_tip, 100, new_tip, 101, 99);

    events = fp.GetRecentEvents(10);
    BOOST_CHECK(!events.empty());
}

BOOST_AUTO_TEST_CASE(mainnet_checkpoints) {
    auto checkpoints = consensus::GetMainnetCheckpoints();

    // Should have at least genesis
    BOOST_CHECK(!checkpoints.empty());

    // Genesis checkpoint
    BOOST_CHECK_EQUAL(checkpoints[0].height, 0);
    BOOST_CHECK_EQUAL(checkpoints[0].name, "Genesis");
}

BOOST_AUTO_TEST_CASE(assumed_valid) {
    consensus::AssumedValidConfig config;
    config.enabled = true;
    config.height = 100000;
    config.block_hash.SetHex("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");

    uint256 hash;
    hash.SetHex("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb");

    // Block before assumed-valid should skip verification
    BOOST_CHECK(consensus::ShouldAssumeValid(hash, 50000, config));

    // Block after assumed-valid should verify
    BOOST_CHECK(!consensus::ShouldAssumeValid(hash, 150000, config));

    // Disabled
    config.enabled = false;
    BOOST_CHECK(!consensus::ShouldAssumeValid(hash, 50000, config));
}

// ============================================================================
// New tests for optimized ForkProtection features
// ============================================================================

BOOST_AUTO_TEST_CASE(find_checkpoints_in_range_binary_search) {
    consensus::ForkProtection fp;
    consensus::ForkProtectionConfig config;
    fp.Initialize(config);

    // Add many checkpoints to test binary search efficiency
    std::vector<consensus::Checkpoint> checkpoints;
    for (int32_t i = 0; i < 1000; i += 10) {
        uint256 hash;
        // Create unique hashes
        std::string hex = std::string(64 - std::to_string(i).length(), '0') + std::to_string(i);
        hash.SetHex(hex);
        checkpoints.emplace_back(i, hash, "Block " + std::to_string(i));
    }
    fp.AddCheckpoints(checkpoints);

    // Test finding checkpoints in range
    auto found = fp.FindCheckpointsInRange(100, 200);
    BOOST_CHECK_EQUAL(found.size(), 11);  // 100, 110, 120, ..., 200

    // Test empty range
    found = fp.FindCheckpointsInRange(101, 109);
    BOOST_CHECK_EQUAL(found.size(), 0);

    // Test single checkpoint
    found = fp.FindCheckpointsInRange(100, 100);
    BOOST_CHECK_EQUAL(found.size(), 1);
    BOOST_CHECK_EQUAL(found[0].height, 100);

    // Test range beyond checkpoints
    found = fp.FindCheckpointsInRange(2000, 3000);
    BOOST_CHECK_EQUAL(found.size(), 0);

    // Test range before checkpoints
    found = fp.FindCheckpointsInRange(-100, -1);
    BOOST_CHECK_EQUAL(found.size(), 0);

    // Test inverted range
    found = fp.FindCheckpointsInRange(200, 100);
    BOOST_CHECK_EQUAL(found.size(), 0);
}

BOOST_AUTO_TEST_CASE(preset_config_conservative) {
    auto config = consensus::ForkProtectionConfig::Conservative();

    BOOST_CHECK_EQUAL(config.max_reorg_depth, 50);
    BOOST_CHECK_EQUAL(config.warning_reorg_depth, 3);
    BOOST_CHECK(!config.allow_deep_reorg);
    BOOST_CHECK(config.enforce_checkpoints);
    BOOST_CHECK(config.add_automatic_checkpoints);
    BOOST_CHECK_EQUAL(config.automatic_checkpoint_depth, 1008);
    BOOST_CHECK_EQUAL(config.finality_depth, 50);
    BOOST_CHECK(config.enforce_finality);
    BOOST_CHECK_EQUAL(config.stale_tip_age_seconds, 1800);
    BOOST_CHECK_EQUAL(config.eclipse_diversity_threshold, 0.4);
}

BOOST_AUTO_TEST_CASE(preset_config_standard) {
    auto config = consensus::ForkProtectionConfig::Standard();

    // Standard should match defaults
    BOOST_CHECK_EQUAL(config.max_reorg_depth, 100);
    BOOST_CHECK_EQUAL(config.warning_reorg_depth, 6);
    BOOST_CHECK(!config.allow_deep_reorg);
    BOOST_CHECK(config.enforce_checkpoints);
    BOOST_CHECK_EQUAL(config.finality_depth, 100);
    BOOST_CHECK(!config.enforce_finality);  // Default is false
}

BOOST_AUTO_TEST_CASE(preset_config_permissive) {
    auto config = consensus::ForkProtectionConfig::Permissive();

    BOOST_CHECK_EQUAL(config.max_reorg_depth, 500);
    BOOST_CHECK_EQUAL(config.warning_reorg_depth, 50);
    BOOST_CHECK(config.allow_deep_reorg);
    BOOST_CHECK(config.enforce_checkpoints);  // Still enforce explicit checkpoints
    BOOST_CHECK(!config.add_automatic_checkpoints);
    BOOST_CHECK_EQUAL(config.finality_depth, 1000);
    BOOST_CHECK(!config.enforce_finality);
    BOOST_CHECK_EQUAL(config.stale_tip_age_seconds, 7200);
}

BOOST_AUTO_TEST_CASE(preset_config_testnet) {
    auto config = consensus::ForkProtectionConfig::Testnet();

    BOOST_CHECK_EQUAL(config.max_reorg_depth, 200);
    BOOST_CHECK_EQUAL(config.warning_reorg_depth, 20);
    BOOST_CHECK(config.allow_deep_reorg);
    BOOST_CHECK(!config.enforce_checkpoints);  // Testnet may have different chain
    BOOST_CHECK(!config.add_automatic_checkpoints);
    BOOST_CHECK(!config.enforce_finality);
    BOOST_CHECK(!config.alert_on_stale_tip);
    BOOST_CHECK(!config.alert_on_eclipse_suspected);
}

BOOST_AUTO_TEST_CASE(finality_enforcement) {
    consensus::ForkProtection fp;
    consensus::ForkProtectionConfig config;
    config.finality_depth = 50;
    config.enforce_finality = true;
    fp.Initialize(config);

    uint256 current_tip;
    current_tip.SetHex("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
    uint256 new_tip;
    new_tip.SetHex("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb");

    // Reorg within finality depth should be OK
    auto result = fp.ValidateReorg(current_tip, 1000, new_tip, 1005, 960);  // 40 blocks
    BOOST_CHECK(result != consensus::ForkResult::DEEP_REORG_REJECTED);

    // Reorg beyond finality depth should be rejected
    result = fp.ValidateReorg(current_tip, 1000, new_tip, 1005, 940);  // 60 blocks
    BOOST_CHECK(result == consensus::ForkResult::DEEP_REORG_REJECTED);

    // Test dynamic finality toggle
    fp.SetEnforceFinality(false);
    BOOST_CHECK(!fp.IsFinalityEnforced());

    // Now deep reorg should proceed (but still hit max_reorg_depth)
    fp.SetEnforceFinality(true);
    BOOST_CHECK(fp.IsFinalityEnforced());
}

BOOST_AUTO_TEST_CASE(is_block_finalized) {
    consensus::ForkProtection fp;
    consensus::ForkProtectionConfig config;
    config.finality_depth = 100;
    fp.Initialize(config);

    uint256 tip;
    tip.SetHex("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
    fp.UpdateTip(tip, 500, 0);

    // Test IsBlockFinalized (should be same as IsBlockFinal)
    BOOST_CHECK(fp.IsBlockFinalized(400));  // 100 blocks behind
    BOOST_CHECK(fp.IsBlockFinalized(399));  // 101 blocks behind
    BOOST_CHECK(!fp.IsBlockFinalized(401)); // 99 blocks behind
    BOOST_CHECK(!fp.IsBlockFinalized(500)); // Current tip
}

BOOST_AUTO_TEST_CASE(log_callback) {
    consensus::ForkProtection fp;
    consensus::ForkProtectionConfig config;
    fp.Initialize(config);

    std::vector<std::string> log_messages;
    fp.SetLogCallback([&log_messages](const std::string& msg) {
        log_messages.push_back(msg);
    });

    // Trigger logging via SetEnforceFinality
    fp.SetEnforceFinality(true);

    BOOST_CHECK(!log_messages.empty());
    BOOST_CHECK(log_messages[0].find("Finality") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(reorg_details) {
    consensus::ForkProtection fp;
    consensus::ForkProtectionConfig config;
    config.max_reorg_depth = 100;
    fp.Initialize(config);

    uint256 from_tip;
    from_tip.SetHex("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
    uint256 to_tip;
    to_tip.SetHex("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb");

    auto details = fp.GetReorgDetails(from_tip, 1000, to_tip, 1005, 990);

    BOOST_CHECK_EQUAL(details.from_height, 1000);
    BOOST_CHECK_EQUAL(details.to_height, 1005);
    BOOST_CHECK_EQUAL(details.fork_height, 990);
    BOOST_CHECK_EQUAL(details.blocks_disconnected, 10);
    BOOST_CHECK_EQUAL(details.blocks_connected, 15);
    BOOST_CHECK_EQUAL(details.depth, 10);
    BOOST_CHECK(details.result == consensus::ForkResult::SHALLOW_REORG);
}

BOOST_AUTO_TEST_CASE(reorg_history) {
    consensus::ForkProtection fp;
    consensus::ForkProtectionConfig config;
    fp.Initialize(config);

    // Initially no history
    auto history = fp.GetRecentReorgs(10);
    BOOST_CHECK(history.empty());

    // Trigger some reorgs
    uint256 old_tip;
    old_tip.SetHex("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
    uint256 new_tip1;
    new_tip1.SetHex("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb");
    uint256 new_tip2;
    new_tip2.SetHex("cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc");

    fp.NotifyReorg(old_tip, 100, new_tip1, 101, 99);
    fp.NotifyReorg(new_tip1, 101, new_tip2, 103, 100);

    history = fp.GetRecentReorgs(10);
    BOOST_CHECK_EQUAL(history.size(), 2);

    // Most recent first
    BOOST_CHECK_EQUAL(history[0].from_height, 101);
    BOOST_CHECK_EQUAL(history[1].from_height, 100);
}

BOOST_AUTO_TEST_CASE(network_checkpoints) {
    // Test mainnet checkpoints
    auto mainnet_cps = consensus::GetMainnetCheckpoints();
    BOOST_CHECK(!mainnet_cps.empty());
    BOOST_CHECK_EQUAL(mainnet_cps[0].height, 0);

    // Test testnet checkpoints
    auto testnet_cps = consensus::GetTestnetCheckpoints();
    BOOST_CHECK(!testnet_cps.empty());
    BOOST_CHECK_EQUAL(testnet_cps[0].height, 0);

    // Test signet checkpoints
    auto signet_cps = consensus::GetSignetCheckpoints();
    BOOST_CHECK(!signet_cps.empty());
    BOOST_CHECK_EQUAL(signet_cps[0].height, 0);

    // Test regtest checkpoints (should be empty)
    auto regtest_cps = consensus::GetRegtestCheckpoints();
    BOOST_CHECK(regtest_cps.empty());
}

BOOST_AUTO_TEST_CASE(get_checkpoints_for_network) {
    auto mainnet = consensus::GetCheckpointsForNetwork(net::ChainType::MAINNET);
    auto testnet = consensus::GetCheckpointsForNetwork(net::ChainType::TESTNET);
    auto signet = consensus::GetCheckpointsForNetwork(net::ChainType::SIGNET);
    auto regtest = consensus::GetCheckpointsForNetwork(net::ChainType::REGTEST);

    BOOST_CHECK(!mainnet.empty());
    BOOST_CHECK(!testnet.empty());
    BOOST_CHECK(!signet.empty());
    BOOST_CHECK(regtest.empty());
}

BOOST_AUTO_TEST_CASE(load_checkpoints_for_network) {
    consensus::ForkProtection fp;
    consensus::ForkProtectionConfig config;
    fp.Initialize(config);

    // Add some custom checkpoints first
    uint256 hash;
    hash.SetHex("1111111111111111111111111111111111111111111111111111111111111111");
    fp.AddCheckpoint(consensus::Checkpoint(9999, hash, "Custom"));

    BOOST_CHECK_EQUAL(fp.GetCheckpoints().size(), 1);

    // Load network checkpoints (should clear custom ones)
    fp.LoadCheckpointsForNetwork(net::ChainType::MAINNET);

    auto cps = fp.GetCheckpoints();
    BOOST_CHECK(!cps.empty());
    // Should not have our custom checkpoint anymore
    BOOST_CHECK(!fp.GetCheckpoint(9999).has_value());
    // Should have genesis
    BOOST_CHECK(fp.GetCheckpoint(0).has_value());

    // Check network type is tracked
    auto network = fp.GetNetworkType();
    BOOST_REQUIRE(network.has_value());
    BOOST_CHECK(*network == net::ChainType::MAINNET);
}

BOOST_AUTO_TEST_CASE(global_fork_protection_lifecycle) {
    // Ensure clean state
    if (consensus::IsForkProtectionInitialized()) {
        consensus::ShutdownForkProtection();
    }

    BOOST_CHECK(!consensus::IsForkProtectionInitialized());

    // Initialize
    consensus::ForkProtectionConfig config;
    config.max_reorg_depth = 50;
    consensus::InitializeForkProtection(config);

    BOOST_CHECK(consensus::IsForkProtectionInitialized());

    // Get instance and verify config
    auto& fp = consensus::GetForkProtection();
    uint256 tip;
    tip.SetHex("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
    fp.UpdateTip(tip, 100, 0);

    auto stats = fp.GetStats();
    BOOST_CHECK_EQUAL(stats.current_height, 100);

    // Shutdown
    consensus::ShutdownForkProtection();
    BOOST_CHECK(!consensus::IsForkProtectionInitialized());

    // Getting instance after shutdown should throw
    BOOST_CHECK_THROW(consensus::GetForkProtection(), std::runtime_error);
}

BOOST_AUTO_TEST_CASE(global_fork_protection_for_network) {
    // Ensure clean state
    if (consensus::IsForkProtectionInitialized()) {
        consensus::ShutdownForkProtection();
    }

    // Initialize for mainnet
    consensus::InitializeForkProtectionForNetwork(net::ChainType::MAINNET);

    BOOST_CHECK(consensus::IsForkProtectionInitialized());

    auto& fp = consensus::GetForkProtection();

    // Should have mainnet checkpoints
    auto cps = fp.GetCheckpoints();
    BOOST_CHECK(!cps.empty());

    // Network type should be tracked
    auto network = fp.GetNetworkType();
    BOOST_REQUIRE(network.has_value());
    BOOST_CHECK(*network == net::ChainType::MAINNET);

    // Mainnet should have finality enforced by default
    BOOST_CHECK(fp.IsFinalityEnforced());

    consensus::ShutdownForkProtection();

    // Initialize for testnet
    consensus::InitializeForkProtectionForNetwork(net::ChainType::TESTNET);

    auto& fp2 = consensus::GetForkProtection();

    // Testnet should NOT have finality enforced
    BOOST_CHECK(!fp2.IsFinalityEnforced());

    consensus::ShutdownForkProtection();
}

BOOST_AUTO_TEST_CASE(checkpoint_binary_search_correctness) {
    consensus::ForkProtection fp;
    consensus::ForkProtectionConfig config;
    fp.Initialize(config);

    // Add checkpoints at heights: 100, 200, 300, 400, 500
    std::vector<consensus::Checkpoint> checkpoints;
    for (int32_t h = 100; h <= 500; h += 100) {
        uint256 hash;
        std::string hex(64, '0');
        hex[63] = '0' + (h / 100);
        hash.SetHex(hex);
        checkpoints.emplace_back(h, hash, "CP" + std::to_string(h));
    }
    fp.AddCheckpoints(checkpoints);

    uint256 current_tip;
    current_tip.SetHex("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
    uint256 new_tip;
    new_tip.SetHex("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb");

    // Reorg that doesn't orphan any checkpoint (fork at 450, tip at 480)
    auto result = fp.ValidateReorg(current_tip, 480, new_tip, 485, 450);
    BOOST_CHECK(result != consensus::ForkResult::CHECKPOINT_VIOLATION);

    // Reorg that orphans checkpoint at 400 (fork at 350, tip at 480)
    result = fp.ValidateReorg(current_tip, 480, new_tip, 485, 350);
    BOOST_CHECK(result == consensus::ForkResult::CHECKPOINT_VIOLATION);

    // Reorg that orphans checkpoint at 300 (fork at 250, tip at 480)
    result = fp.ValidateReorg(current_tip, 480, new_tip, 485, 250);
    BOOST_CHECK(result == consensus::ForkResult::CHECKPOINT_VIOLATION);

    // Edge case: fork exactly at checkpoint height (fork at 300, tip at 480)
    // Checkpoint at 300 is NOT orphaned (at fork point), but checkpoint at 400 IS orphaned
    result = fp.ValidateReorg(current_tip, 480, new_tip, 485, 300);
    BOOST_CHECK(result == consensus::ForkResult::CHECKPOINT_VIOLATION);

    // Edge case: fork just after checkpoint (fork at 301, tip at 480)
    // Checkpoint at 300 is not orphaned, but checkpoint at 400 IS orphaned
    result = fp.ValidateReorg(current_tip, 480, new_tip, 485, 301);
    BOOST_CHECK(result == consensus::ForkResult::CHECKPOINT_VIOLATION);

    // Fork after last checkpoint in range (fork at 401, tip at 480)
    // No checkpoints in range (401, 480] - should NOT be a violation
    result = fp.ValidateReorg(current_tip, 480, new_tip, 485, 401);
    BOOST_CHECK(result != consensus::ForkResult::CHECKPOINT_VIOLATION);

    // Edge case: current height exactly at checkpoint (tip at 400, fork at 350)
    // Checkpoint at 400 would be orphaned
    result = fp.ValidateReorg(current_tip, 400, new_tip, 405, 350);
    BOOST_CHECK(result == consensus::ForkResult::CHECKPOINT_VIOLATION);
}

BOOST_AUTO_TEST_CASE(reorg_details_checkpoint_violation) {
    consensus::ForkProtection fp;
    consensus::ForkProtectionConfig config;
    fp.Initialize(config);

    // Add checkpoint at height 500
    uint256 cp_hash;
    cp_hash.SetHex("5555555555555555555555555555555555555555555555555555555555555555");
    fp.AddCheckpoint(consensus::Checkpoint(500, cp_hash, "Checkpoint"));

    uint256 from_tip;
    from_tip.SetHex("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
    uint256 to_tip;
    to_tip.SetHex("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb");

    // Get details for a reorg that would violate checkpoint
    auto details = fp.GetReorgDetails(from_tip, 600, to_tip, 605, 450);

    BOOST_CHECK(details.result == consensus::ForkResult::CHECKPOINT_VIOLATION);
    BOOST_CHECK_EQUAL(details.blocks_disconnected, 150);
    BOOST_CHECK_EQUAL(details.blocks_connected, 155);
}

BOOST_AUTO_TEST_SUITE_END()
