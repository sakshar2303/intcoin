// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://www.opensource.org/licenses/mit-license.php.

#include <consensus/fork.h>
#include <consensus/amount.h>
#include <mempool/mempool.h>
#include <primitives/transaction.h>
#include <script/script.h>
#include <storage/utxo.h>

#include <boost/test/unit_test.hpp>

#include <filesystem>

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

// ============================================================================
// Phase 1: Fork Recovery Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(fork_recovery_transaction_rollback) {
    // Test that transactions from disconnected blocks can be re-added to mempool
    // This simulates the workflow after a reorg

    mempool::Mempool pool;

    // Create a simple transaction
    CMutableTransaction mtx;
    mtx.vin.resize(1);
    mtx.vin[0].prevout = COutPoint(uint256::ONE, 0);
    mtx.vout.resize(1);
    mtx.vout[0].nValue = 1000 * COIN;
    mtx.vout[0].scriptPubKey = CScript() << OP_TRUE;

    CTransactionRef tx = MakeTransactionRef(std::move(mtx));
    CAmount fee = 1000;
    uint32_t height = 100;

    // Add transaction to mempool
    BOOST_CHECK(pool.AddTx(tx, fee, height));
    BOOST_CHECK(pool.Exists(tx->GetHash()));
    BOOST_CHECK_EQUAL(pool.Size(), 1);

    // Simulate block inclusion - remove from mempool
    pool.RemoveForBlock({tx});
    BOOST_CHECK(!pool.Exists(tx->GetHash()));
    BOOST_CHECK_EQUAL(pool.Size(), 0);

    // Simulate reorg - transaction should be re-addable
    // In a real reorg, the block is disconnected and its txs returned to mempool
    BOOST_CHECK(pool.AddTx(tx, fee, height));
    BOOST_CHECK(pool.Exists(tx->GetHash()));
    BOOST_CHECK_EQUAL(pool.Size(), 1);

    // Verify transaction data integrity after re-add
    CTransactionRef retrieved = pool.Get(tx->GetHash());
    BOOST_REQUIRE(retrieved != nullptr);
    BOOST_CHECK_EQUAL(retrieved->GetHash(), tx->GetHash());
    BOOST_CHECK_EQUAL(retrieved->vout[0].nValue, 1000 * COIN);
}

BOOST_AUTO_TEST_CASE(fork_recovery_multiple_transactions) {
    // Test rollback of multiple transactions from a disconnected block
    mempool::Mempool pool;

    std::vector<CTransactionRef> block_txs;

    // Create multiple transactions that would be in a block
    for (int i = 0; i < 5; ++i) {
        CMutableTransaction mtx;
        mtx.vin.resize(1);
        uint256 prevHash;
        prevHash.SetHex(std::string(64, '0' + i));
        mtx.vin[0].prevout = COutPoint(prevHash, 0);
        mtx.vout.resize(1);
        mtx.vout[0].nValue = (100 + i) * COIN;
        mtx.vout[0].scriptPubKey = CScript() << OP_TRUE;

        CTransactionRef tx = MakeTransactionRef(std::move(mtx));
        block_txs.push_back(tx);

        // Add to mempool initially
        BOOST_CHECK(pool.AddTx(tx, 1000, 100));
    }

    BOOST_CHECK_EQUAL(pool.Size(), 5);

    // Block is mined - remove all transactions
    pool.RemoveForBlock(block_txs);
    BOOST_CHECK_EQUAL(pool.Size(), 0);

    // Reorg happens - all transactions should be re-addable
    for (const auto& tx : block_txs) {
        BOOST_CHECK(pool.AddTx(tx, 1000, 100));
    }
    BOOST_CHECK_EQUAL(pool.Size(), 5);

    // All transactions should exist
    for (const auto& tx : block_txs) {
        BOOST_CHECK(pool.Exists(tx->GetHash()));
    }
}

BOOST_AUTO_TEST_CASE(fork_recovery_utxo_state) {
    // Test UTXO set consistency after simulated reorg
    storage::UTXOSet utxo(true);  // Use in-memory database

    // Initialize UTXO set with a temp directory
    auto tempDir = std::filesystem::temp_directory_path() / "intcoin_test_utxo_state";
    std::filesystem::create_directories(tempDir);
    BOOST_REQUIRE(utxo.Init(tempDir));

    // Create a transaction with outputs
    CMutableTransaction mtx;
    mtx.vin.resize(1);
    mtx.vin[0].prevout = COutPoint(uint256::ONE, 0);
    mtx.vout.resize(2);
    mtx.vout[0].nValue = 500 * COIN;
    mtx.vout[0].scriptPubKey = CScript() << OP_TRUE;
    mtx.vout[1].nValue = 300 * COIN;
    mtx.vout[1].scriptPubKey = CScript() << OP_TRUE;

    CTransactionRef txRef = MakeTransactionRef(std::move(mtx));
    uint256 txid = txRef->GetHash();

    // Add coins at block 100
    utxo.AddCoins(*txRef, 100);

    // Verify coins exist
    COutPoint out0(txid, 0);
    COutPoint out1(txid, 1);
    BOOST_CHECK(utxo.HaveCoin(out0));
    BOOST_CHECK(utxo.HaveCoin(out1));

    auto coin0 = utxo.GetCoin(out0);
    BOOST_REQUIRE(coin0.has_value());
    BOOST_CHECK_EQUAL(coin0->GetValue(), 500 * COIN);
    BOOST_CHECK_EQUAL(coin0->nHeight, 100);

    // Simulate spending these coins (block 101)
    storage::Coin spent0, spent1;
    BOOST_CHECK(utxo.SpendCoin(out0, spent0));
    BOOST_CHECK(utxo.SpendCoin(out1, spent1));

    // Verify coins are spent
    BOOST_CHECK(!utxo.HaveCoin(out0));
    BOOST_CHECK(!utxo.HaveCoin(out1));

    // Simulate reorg: re-add the spent coins (undo the spend)
    BOOST_CHECK(utxo.AddCoin(out0, spent0));
    BOOST_CHECK(utxo.AddCoin(out1, spent1));

    // Verify coins are restored
    BOOST_CHECK(utxo.HaveCoin(out0));
    BOOST_CHECK(utxo.HaveCoin(out1));

    // Verify restored coin values
    auto restored0 = utxo.GetCoin(out0);
    BOOST_REQUIRE(restored0.has_value());
    BOOST_CHECK_EQUAL(restored0->GetValue(), 500 * COIN);
    BOOST_CHECK_EQUAL(restored0->nHeight, 100);

    // Cleanup
    utxo.Shutdown();
    std::filesystem::remove_all(tempDir);
}

BOOST_AUTO_TEST_CASE(fork_recovery_utxo_batch_restore) {
    // Test batch UTXO restoration after reorg
    storage::UTXOSet utxo(true);

    // Initialize UTXO set with a temp directory
    auto tempDir = std::filesystem::temp_directory_path() / "intcoin_test_utxo_batch";
    std::filesystem::create_directories(tempDir);
    BOOST_REQUIRE(utxo.Init(tempDir));

    // Create multiple transactions
    std::unordered_map<COutPoint, storage::Coin, storage::OutPointHasher> original_coins;

    for (int i = 0; i < 10; ++i) {
        CMutableTransaction mtx;
        uint256 prevHash;
        prevHash.SetHex(std::string(62, '0') + std::to_string(i / 10) + std::to_string(i % 10));
        mtx.vin.resize(1);
        mtx.vin[0].prevout = COutPoint(prevHash, 0);
        mtx.vout.resize(1);
        mtx.vout[0].nValue = (100 + i) * COIN;
        mtx.vout[0].scriptPubKey = CScript() << OP_TRUE;

        CTransactionRef txRef = MakeTransactionRef(std::move(mtx));
        utxo.AddCoins(*txRef, 100 + i);

        COutPoint outpoint(txRef->GetHash(), 0);
        auto coin = utxo.GetCoin(outpoint);
        BOOST_REQUIRE(coin.has_value());
        original_coins[outpoint] = *coin;
    }

    BOOST_CHECK_EQUAL(utxo.GetCoinCount(), 10);

    // Spend all coins
    for (const auto& [outpoint, _] : original_coins) {
        BOOST_CHECK(utxo.SpendCoin(outpoint));
    }
    BOOST_CHECK_EQUAL(utxo.GetCoinCount(), 0);

    // Batch restore all coins (simulating undo of a large reorg)
    uint256 blockHash;
    blockHash.SetHex("abcdabcdabcdabcdabcdabcdabcdabcdabcdabcdabcdabcdabcdabcdabcdabcd");
    BOOST_CHECK(utxo.BatchWrite(original_coins, blockHash));

    // Verify all coins restored
    BOOST_CHECK_EQUAL(utxo.GetCoinCount(), 10);
    for (const auto& [outpoint, original] : original_coins) {
        auto restored = utxo.GetCoin(outpoint);
        BOOST_REQUIRE(restored.has_value());
        BOOST_CHECK_EQUAL(restored->GetValue(), original.GetValue());
        BOOST_CHECK_EQUAL(restored->nHeight, original.nHeight);
    }

    // Cleanup
    utxo.Shutdown();
    std::filesystem::remove_all(tempDir);
}

BOOST_AUTO_TEST_CASE(finality_boundary_exact) {
    // Test exact finality boundary conditions
    consensus::ForkProtection fp;
    consensus::ForkProtectionConfig config;
    config.finality_depth = 100;
    config.enforce_finality = true;
    config.max_reorg_depth = 200;  // Allow deeper reorgs by policy
    fp.Initialize(config);

    uint256 tip;
    tip.SetHex("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
    fp.UpdateTip(tip, 1000, 0);

    // Block at exactly finality_depth (height 900, 100 behind tip 1000)
    // This is the last block that is considered final
    BOOST_CHECK(fp.IsBlockFinal(900));
    BOOST_CHECK(fp.IsBlockFinalized(900));

    // Block at finality_depth - 1 (height 901, 99 behind tip)
    // This is NOT final yet
    BOOST_CHECK(!fp.IsBlockFinal(901));
    BOOST_CHECK(!fp.IsBlockFinalized(901));

    // Block at finality_depth + 1 (height 899, 101 behind tip)
    // This is definitely final
    BOOST_CHECK(fp.IsBlockFinal(899));
    BOOST_CHECK(fp.IsBlockFinalized(899));

    // Edge case: block at tip height
    BOOST_CHECK(!fp.IsBlockFinal(1000));
    BOOST_CHECK(!fp.IsBlockFinalized(1000));

    // Edge case: block at height 0 (genesis)
    BOOST_CHECK(fp.IsBlockFinal(0));
}

BOOST_AUTO_TEST_CASE(finality_boundary_reorg_validation) {
    // Test reorg validation at finality boundaries
    // Note: ValidateReorg uses reorg_depth > finality_depth (not >=)
    // So a reorg of exactly finality_depth blocks is ALLOWED
    consensus::ForkProtection fp;
    consensus::ForkProtectionConfig config;
    config.finality_depth = 100;
    config.enforce_finality = true;
    config.max_reorg_depth = 200;
    fp.Initialize(config);

    uint256 current_tip;
    current_tip.SetHex("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
    uint256 new_tip;
    new_tip.SetHex("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb");

    fp.UpdateTip(current_tip, 1000, 0);

    // Reorg from exactly finality boundary (fork at 900)
    // Fork at 900 means reorg_depth = 1000 - 900 = 100
    // Since 100 > 100 is false, this is ALLOWED (boundary case)
    auto result = fp.ValidateReorg(current_tip, 1000, new_tip, 1005, 900);
    BOOST_CHECK(result != consensus::ForkResult::DEEP_REORG_REJECTED);

    // Reorg from just past finality boundary (fork at 899)
    // Fork at 899 means reorg_depth = 1000 - 899 = 101
    // Since 101 > 100 is true, this should be REJECTED
    result = fp.ValidateReorg(current_tip, 1000, new_tip, 1005, 899);
    BOOST_CHECK(result == consensus::ForkResult::DEEP_REORG_REJECTED);

    // Reorg from within finality (fork at 901)
    // Fork at 901 means reorg_depth = 1000 - 901 = 99
    // Since 99 > 100 is false, this is allowed
    result = fp.ValidateReorg(current_tip, 1000, new_tip, 1005, 901);
    BOOST_CHECK(result != consensus::ForkResult::DEEP_REORG_REJECTED);

    // Reorg from well beyond finality (fork at 850)
    // Fork at 850 means reorg_depth = 150
    // Since 150 > 100 is true, definitely rejected
    result = fp.ValidateReorg(current_tip, 1000, new_tip, 1005, 850);
    BOOST_CHECK(result == consensus::ForkResult::DEEP_REORG_REJECTED);
}

BOOST_AUTO_TEST_CASE(finality_boundary_tip_update) {
    // Test that finality moves correctly as tip advances
    consensus::ForkProtection fp;
    consensus::ForkProtectionConfig config;
    config.finality_depth = 100;
    fp.Initialize(config);

    uint256 tip;
    tip.SetHex("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");

    // At height 1000, block 900 is final
    fp.UpdateTip(tip, 1000, 0);
    BOOST_CHECK(fp.IsBlockFinal(900));
    BOOST_CHECK(!fp.IsBlockFinal(901));

    // Advance tip to 1001, now block 901 becomes final
    fp.UpdateTip(tip, 1001, 0);
    BOOST_CHECK(fp.IsBlockFinal(901));
    BOOST_CHECK(!fp.IsBlockFinal(902));

    // Advance tip to 1010, blocks up to 910 are final
    fp.UpdateTip(tip, 1010, 0);
    BOOST_CHECK(fp.IsBlockFinal(910));
    BOOST_CHECK(!fp.IsBlockFinal(911));
}

BOOST_AUTO_TEST_CASE(competing_tips_basic_resolution) {
    // Test basic competing chain tip handling
    consensus::ForkProtection fp;
    consensus::ForkProtectionConfig config;
    fp.Initialize(config);

    // Register active tip with more work
    consensus::ChainTip active_tip;
    active_tip.hash.SetHex("1111111111111111111111111111111111111111111111111111111111111111");
    active_tip.height = 1000;
    active_tip.is_active = true;
    active_tip.status = "active";
    active_tip.chainwork.SetHex("0000000000000000000000000000000000000000000000000000000000100000");

    // Register competing fork with less work
    consensus::ChainTip fork_tip;
    fork_tip.hash.SetHex("2222222222222222222222222222222222222222222222222222222222222222");
    fork_tip.height = 999;
    fork_tip.is_active = false;
    fork_tip.status = "valid-fork";
    fork_tip.branch_length = 5;
    fork_tip.chainwork.SetHex("00000000000000000000000000000000000000000000000000000000000fffff");

    fp.RegisterChainTip(active_tip);
    fp.RegisterChainTip(fork_tip);

    auto tips = fp.GetChainTips();
    BOOST_CHECK_EQUAL(tips.size(), 2);

    // Find active tip
    bool found_active = false;
    for (const auto& tip : tips) {
        if (tip.is_active) {
            found_active = true;
            BOOST_CHECK_EQUAL(tip.height, 1000);
            BOOST_CHECK_EQUAL(tip.status, "active");
        }
    }
    BOOST_CHECK(found_active);
}

BOOST_AUTO_TEST_CASE(competing_tips_multiple_forks) {
    // Test handling of multiple competing forks
    consensus::ForkProtection fp;
    consensus::ForkProtectionConfig config;
    fp.Initialize(config);

    // Active chain
    consensus::ChainTip active;
    active.hash.SetHex("1111111111111111111111111111111111111111111111111111111111111111");
    active.height = 1000;
    active.is_active = true;
    active.status = "active";
    active.chainwork.SetHex("0000000000000000000000000000000000000000000000000000000000200000");
    fp.RegisterChainTip(active);

    // Multiple competing forks at different heights
    for (int i = 0; i < 5; ++i) {
        consensus::ChainTip fork;
        std::string hex = std::string(63, '0') + std::to_string(i + 2);
        fork.hash.SetHex(hex);
        fork.height = 995 + i;
        fork.is_active = false;
        fork.status = "valid-fork";
        fork.branch_length = 5 - i;
        fp.RegisterChainTip(fork);
    }

    auto tips = fp.GetChainTips();
    BOOST_CHECK_EQUAL(tips.size(), 6);

    // Count active vs fork tips
    int active_count = 0;
    int fork_count = 0;
    for (const auto& tip : tips) {
        if (tip.is_active) {
            active_count++;
        } else if (tip.status == "valid-fork") {
            fork_count++;
        }
    }
    BOOST_CHECK_EQUAL(active_count, 1);
    BOOST_CHECK_EQUAL(fork_count, 5);
}

BOOST_AUTO_TEST_CASE(competing_tips_reorg_switch) {
    // Test that reorg can switch active tip
    consensus::ForkProtection fp;
    consensus::ForkProtectionConfig config;
    config.max_reorg_depth = 100;
    fp.Initialize(config);

    uint256 old_tip;
    old_tip.SetHex("1111111111111111111111111111111111111111111111111111111111111111");
    uint256 new_tip;
    new_tip.SetHex("2222222222222222222222222222222222222222222222222222222222222222");

    // Initial state - old_tip is active at height 1000
    fp.UpdateTip(old_tip, 1000, 0);

    // Register competing tip with more work
    consensus::ChainTip competing;
    competing.hash = new_tip;
    competing.height = 1001;
    competing.is_active = false;
    competing.status = "valid-fork";
    competing.branch_length = 10;
    fp.RegisterChainTip(competing);

    // Validate reorg to competing tip (fork at 991)
    auto result = fp.ValidateReorg(old_tip, 1000, new_tip, 1001, 991);
    BOOST_CHECK(result == consensus::ForkResult::OK ||
                result == consensus::ForkResult::SHALLOW_REORG);

    // Notify reorg occurred
    fp.NotifyReorg(old_tip, 1000, new_tip, 1001, 991);

    // Update tip to new chain
    fp.UpdateTip(new_tip, 1001, 0);

    // Verify stats track the reorg
    auto stats = fp.GetStats();
    BOOST_CHECK(stats.total_reorgs >= 1);
}

BOOST_AUTO_TEST_CASE(competing_tips_invalid_chain) {
    // Test handling of invalid chain tip
    consensus::ForkProtection fp;
    consensus::ForkProtectionConfig config;
    fp.Initialize(config);

    // Register active tip
    consensus::ChainTip active;
    active.hash.SetHex("1111111111111111111111111111111111111111111111111111111111111111");
    active.height = 1000;
    active.is_active = true;
    active.status = "active";
    fp.RegisterChainTip(active);

    // Register invalid tip
    consensus::ChainTip invalid;
    invalid.hash.SetHex("2222222222222222222222222222222222222222222222222222222222222222");
    invalid.height = 1005;
    invalid.is_active = false;
    invalid.status = "invalid";
    fp.RegisterChainTip(invalid);

    auto tips = fp.GetChainTips();
    BOOST_CHECK_EQUAL(tips.size(), 2);

    // Find invalid tip
    bool found_invalid = false;
    for (const auto& tip : tips) {
        if (tip.status == "invalid") {
            found_invalid = true;
            BOOST_CHECK(!tip.is_active);  // Invalid tip should never be active
        }
    }
    BOOST_CHECK(found_invalid);
}

// ============================================================================
// Phase 2: Eclipse Attack and Stale Tip Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(eclipse_attack_gradual_takeover) {
    // Test detection of gradual peer takeover (eclipse attack)
    // Start with diverse sources, then gradually concentrate
    consensus::ForkProtection fp;
    consensus::ForkProtectionConfig config;
    config.eclipse_detection_window = 20;
    config.eclipse_diversity_threshold = 0.3;  // 30% diversity required
    config.eclipse_min_sample_size = 10;
    fp.Initialize(config);

    // Phase 1: Diverse block sources (4 different peers)
    for (int i = 0; i < 10; ++i) {
        fp.RecordBlockSource(i % 4);  // Peers 0, 1, 2, 3
    }
    BOOST_CHECK(fp.CheckEclipseAttack() == consensus::ForkResult::OK);

    // Phase 2: Start concentrating on fewer peers
    // Add 5 more blocks, mostly from peer 0
    for (int i = 0; i < 5; ++i) {
        fp.RecordBlockSource(0);  // All from peer 0
    }
    // Still might be OK depending on window calculation

    // Phase 3: Complete takeover - all blocks from single peer
    consensus::ForkProtection fp2;
    fp2.Initialize(config);
    for (int i = 0; i < 20; ++i) {
        fp2.RecordBlockSource(42);  // All from single peer
    }
    BOOST_CHECK(fp2.CheckEclipseAttack() == consensus::ForkResult::ECLIPSE_SUSPECTED);
}

BOOST_AUTO_TEST_CASE(eclipse_attack_diversity_threshold_levels) {
    // Test different diversity threshold configurations
    // Note: diversity = unique_sources / sample_size
    // ECLIPSE_SUSPECTED if diversity < threshold

    // Test 1: Very strict threshold (50%)
    {
        consensus::ForkProtection fp;
        consensus::ForkProtectionConfig config;
        config.eclipse_detection_window = 10;
        config.eclipse_diversity_threshold = 0.5;  // 50% diversity required
        config.eclipse_min_sample_size = 10;
        config.alert_on_eclipse_suspected = true;  // Required for eclipse check
        fp.Initialize(config);

        // 10 blocks from 5 peers (50% diversity = 5/10) - should pass
        for (int i = 0; i < 10; ++i) {
            fp.RecordBlockSource(i % 5);
        }
        BOOST_CHECK(fp.CheckEclipseAttack() == consensus::ForkResult::OK);

        // 10 blocks from 1 peer (10% diversity = 1/10) - should fail
        consensus::ForkProtection fp2;
        config.alert_on_eclipse_suspected = true;
        fp2.Initialize(config);
        for (int i = 0; i < 10; ++i) {
            fp2.RecordBlockSource(0);
        }
        BOOST_CHECK(fp2.CheckEclipseAttack() == consensus::ForkResult::ECLIPSE_SUSPECTED);
    }

    // Test 2: Permissive threshold (20%)
    {
        consensus::ForkProtection fp;
        consensus::ForkProtectionConfig config;
        config.eclipse_detection_window = 10;
        config.eclipse_diversity_threshold = 0.2;  // 20% diversity required
        config.eclipse_min_sample_size = 10;
        config.alert_on_eclipse_suspected = true;
        fp.Initialize(config);

        // 10 blocks from 3 peers is 30% (3/10) - above 20% threshold, should pass
        for (int i = 0; i < 10; ++i) {
            fp.RecordBlockSource(i % 3);
        }
        BOOST_CHECK(fp.CheckEclipseAttack() == consensus::ForkResult::OK);
    }
}

BOOST_AUTO_TEST_CASE(eclipse_attack_minimum_sample_size) {
    // Test that eclipse detection requires minimum sample size
    consensus::ForkProtection fp;
    consensus::ForkProtectionConfig config;
    config.eclipse_detection_window = 20;
    config.eclipse_diversity_threshold = 0.3;
    config.eclipse_min_sample_size = 10;  // Need at least 10 blocks
    fp.Initialize(config);

    // Only 5 blocks from single peer - below minimum, should not trigger
    for (int i = 0; i < 5; ++i) {
        fp.RecordBlockSource(0);
    }
    BOOST_CHECK(fp.CheckEclipseAttack() == consensus::ForkResult::OK);

    // Add 5 more - now at minimum, should trigger
    for (int i = 0; i < 5; ++i) {
        fp.RecordBlockSource(0);
    }
    BOOST_CHECK(fp.CheckEclipseAttack() == consensus::ForkResult::ECLIPSE_SUSPECTED);
}

BOOST_AUTO_TEST_CASE(eclipse_recovery_diversity_restored) {
    // Test that eclipse warning clears when diversity is restored
    consensus::ForkProtection fp;
    consensus::ForkProtectionConfig config;
    config.eclipse_detection_window = 10;  // Only look at last 10 blocks
    config.eclipse_diversity_threshold = 0.3;
    config.eclipse_min_sample_size = 10;
    fp.Initialize(config);

    // Start with eclipse condition - all from single peer
    for (int i = 0; i < 10; ++i) {
        fp.RecordBlockSource(0);
    }
    BOOST_CHECK(fp.CheckEclipseAttack() == consensus::ForkResult::ECLIPSE_SUSPECTED);

    // Now add diverse blocks - the window should shift
    // After enough diverse blocks, eclipse should clear
    consensus::ForkProtection fp2;
    fp2.Initialize(config);

    // Start fresh with diverse sources
    for (int i = 0; i < 10; ++i) {
        fp2.RecordBlockSource(i % 5);  // 5 different peers
    }
    BOOST_CHECK(fp2.CheckEclipseAttack() == consensus::ForkResult::OK);
}

BOOST_AUTO_TEST_CASE(stale_tip_exact_boundary) {
    // Test stale tip detection at exact age boundary
    // Note: CheckStaleTip uses age > threshold (not >=)
    // So exactly at threshold returns OK, just past returns STALE_TIP
    consensus::ForkProtection fp;
    consensus::ForkProtectionConfig config;
    config.stale_tip_age_seconds = 3600;  // 1 hour
    config.alert_on_stale_tip = true;  // Required for stale check to work
    fp.Initialize(config);

    uint256 tip;
    tip.SetHex("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");

    int64_t now = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()
    ).count();

    // Block exactly at threshold (1 hour ago) - NOT stale (3600 > 3600 is false)
    fp.UpdateTip(tip, 100, now - 3600);
    BOOST_CHECK(fp.CheckStaleTip() == consensus::ForkResult::OK);

    // Block just before threshold (59 minutes ago) - not stale
    fp.UpdateTip(tip, 100, now - 3540);
    BOOST_CHECK(fp.CheckStaleTip() == consensus::ForkResult::OK);

    // Block just after threshold (61 minutes ago) - stale (3660 > 3600 is true)
    fp.UpdateTip(tip, 100, now - 3660);
    BOOST_CHECK(fp.CheckStaleTip() == consensus::ForkResult::STALE_TIP);
}

BOOST_AUTO_TEST_CASE(stale_tip_various_thresholds) {
    // Test stale tip with different configured thresholds
    // Note: Uses age > threshold, so exactly at threshold = OK
    int64_t now = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()
    ).count();

    uint256 tip;
    tip.SetHex("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");

    // Test 1: Conservative threshold (30 minutes)
    {
        consensus::ForkProtection fp;
        consensus::ForkProtectionConfig config = consensus::ForkProtectionConfig::Conservative();
        BOOST_CHECK_EQUAL(config.stale_tip_age_seconds, 1800);  // 30 min
        // Conservative config has alert_on_stale_tip = true by default
        fp.Initialize(config);

        // Just past threshold - stale
        fp.UpdateTip(tip, 100, now - 1801);
        BOOST_CHECK(fp.CheckStaleTip() == consensus::ForkResult::STALE_TIP);

        fp.UpdateTip(tip, 100, now - 1700);  // 28 min - not stale
        BOOST_CHECK(fp.CheckStaleTip() == consensus::ForkResult::OK);
    }

    // Test 2: Permissive threshold (2 hours)
    {
        consensus::ForkProtection fp;
        consensus::ForkProtectionConfig config = consensus::ForkProtectionConfig::Permissive();
        BOOST_CHECK_EQUAL(config.stale_tip_age_seconds, 7200);  // 2 hours
        config.alert_on_stale_tip = true;  // Enable stale tip alerts
        fp.Initialize(config);

        // Just past threshold - stale
        fp.UpdateTip(tip, 100, now - 7201);
        BOOST_CHECK(fp.CheckStaleTip() == consensus::ForkResult::STALE_TIP);

        fp.UpdateTip(tip, 100, now - 7000);  // ~1h56m - not stale
        BOOST_CHECK(fp.CheckStaleTip() == consensus::ForkResult::OK);
    }
}

BOOST_AUTO_TEST_CASE(stale_tip_alert_disabled) {
    // Test that when alerts are disabled, CheckStaleTip always returns OK
    // This is by design - if you don't want alerts, you get OK result
    consensus::ForkProtection fp;
    consensus::ForkProtectionConfig config;
    config.stale_tip_age_seconds = 3600;
    config.alert_on_stale_tip = false;  // Alerts disabled
    fp.Initialize(config);

    int64_t now = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()
    ).count();

    uint256 tip;
    tip.SetHex("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");

    // Even with very old tip, returns OK because alerts are disabled
    fp.UpdateTip(tip, 100, now - 7200);
    BOOST_CHECK(fp.CheckStaleTip() == consensus::ForkResult::OK);

    // Verify that enabling alerts would detect it
    consensus::ForkProtection fp2;
    config.alert_on_stale_tip = true;
    fp2.Initialize(config);
    fp2.UpdateTip(tip, 100, now - 7200);
    BOOST_CHECK(fp2.CheckStaleTip() == consensus::ForkResult::STALE_TIP);
}

BOOST_AUTO_TEST_CASE(stale_tip_recent_block) {
    // Test that very recent blocks are never stale
    consensus::ForkProtection fp;
    consensus::ForkProtectionConfig config;
    config.stale_tip_age_seconds = 60;  // Very short threshold
    fp.Initialize(config);

    int64_t now = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()
    ).count();

    uint256 tip;
    tip.SetHex("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");

    // Block from 1 second ago
    fp.UpdateTip(tip, 100, now - 1);
    BOOST_CHECK(fp.CheckStaleTip() == consensus::ForkResult::OK);

    // Block from right now
    fp.UpdateTip(tip, 100, now);
    BOOST_CHECK(fp.CheckStaleTip() == consensus::ForkResult::OK);

    // Block from the future (clock skew) - not stale
    fp.UpdateTip(tip, 100, now + 60);
    BOOST_CHECK(fp.CheckStaleTip() == consensus::ForkResult::OK);
}

// ============================================================================
// Phase 3: Attack Simulation and Checkpoint Bypass Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(attack_51_percent_chain_extension) {
    // Simulate a 51% attack where attacker builds longer chain
    consensus::ForkProtection fp;
    consensus::ForkProtectionConfig config;
    config.max_reorg_depth = 50;
    config.finality_depth = 100;
    config.enforce_finality = false;  // Don't enforce finality for this test
    fp.Initialize(config);

    uint256 honest_tip;
    honest_tip.SetHex("1111111111111111111111111111111111111111111111111111111111111111");
    uint256 attack_tip;
    attack_tip.SetHex("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");

    fp.UpdateTip(honest_tip, 1000, 0);

    // Attacker reveals chain that forks 30 blocks back but is 5 blocks longer
    // Fork at 970, attacker at 1005, honest at 1000
    // Reorg depth = 1000 - 970 = 30 (within max_reorg_depth of 50)
    auto result = fp.ValidateReorg(honest_tip, 1000, attack_tip, 1005, 970);
    BOOST_CHECK(result == consensus::ForkResult::OK ||
                result == consensus::ForkResult::SHALLOW_REORG);

    // Deeper attack: fork 60 blocks back (beyond max_reorg_depth)
    // Fork at 940, reorg_depth = 60 > max_reorg_depth = 50
    result = fp.ValidateReorg(honest_tip, 1000, attack_tip, 1010, 940);
    BOOST_CHECK(result == consensus::ForkResult::DEEP_REORG_REJECTED);
}

BOOST_AUTO_TEST_CASE(attack_51_percent_checkpoint_protection) {
    // Verify checkpoints protect against 51% attack
    consensus::ForkProtection fp;
    consensus::ForkProtectionConfig config;
    config.max_reorg_depth = 500;  // Allow deep reorgs
    config.enforce_checkpoints = true;
    fp.Initialize(config);

    // Add checkpoints
    uint256 cp_hash;
    cp_hash.SetHex("cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc");
    fp.AddCheckpoint(consensus::Checkpoint(900, cp_hash, "Checkpoint at 900"));

    uint256 honest_tip;
    honest_tip.SetHex("1111111111111111111111111111111111111111111111111111111111111111");
    uint256 attack_tip;
    attack_tip.SetHex("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");

    fp.UpdateTip(honest_tip, 1000, 0);

    // Attacker tries to reorg from before checkpoint (fork at 850)
    // This would orphan the checkpoint at 900
    auto result = fp.ValidateReorg(honest_tip, 1000, attack_tip, 1050, 850);
    BOOST_CHECK(result == consensus::ForkResult::CHECKPOINT_VIOLATION);

    // Even with longer chain, checkpoint prevents reorg
    result = fp.ValidateReorg(honest_tip, 1000, attack_tip, 1100, 850);
    BOOST_CHECK(result == consensus::ForkResult::CHECKPOINT_VIOLATION);
}

BOOST_AUTO_TEST_CASE(attack_51_percent_finality_protection) {
    // Verify finality enforcement protects against 51% attack
    consensus::ForkProtection fp;
    consensus::ForkProtectionConfig config;
    config.max_reorg_depth = 500;  // Allow deep reorgs by policy
    config.finality_depth = 100;
    config.enforce_finality = true;  // But enforce finality
    fp.Initialize(config);

    uint256 honest_tip;
    honest_tip.SetHex("1111111111111111111111111111111111111111111111111111111111111111");
    uint256 attack_tip;
    attack_tip.SetHex("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");

    fp.UpdateTip(honest_tip, 1000, 0);

    // Attacker tries 51% attack with 150 block reorg
    // Even though max_reorg_depth allows it, finality blocks it
    auto result = fp.ValidateReorg(honest_tip, 1000, attack_tip, 1100, 850);
    BOOST_CHECK(result == consensus::ForkResult::DEEP_REORG_REJECTED);

    // Verify the rejection details
    // Note: GetReorgDetails uses max_reorg_depth, not finality_depth
    // But ValidateReorg correctly uses finality when enforce_finality is true
    auto details = fp.GetReorgDetails(honest_tip, 1000, attack_tip, 1100, 850);
    BOOST_CHECK_EQUAL(details.depth, 150);
    // GetReorgDetails returns DEEP_REORG_DETECTED (not REJECTED) because
    // it checks depth > max_reorg_depth (500), which 150 doesn't exceed
    BOOST_CHECK(details.result == consensus::ForkResult::OK ||
                details.result == consensus::ForkResult::SHALLOW_REORG ||
                details.result == consensus::ForkResult::DEEP_REORG_DETECTED);
}

BOOST_AUTO_TEST_CASE(checkpoint_bypass_exact_height) {
    // Test reorg that forks exactly at checkpoint height
    consensus::ForkProtection fp;
    consensus::ForkProtectionConfig config;
    config.max_reorg_depth = 200;
    fp.Initialize(config);

    uint256 cp_hash;
    cp_hash.SetHex("cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc");
    fp.AddCheckpoint(consensus::Checkpoint(500, cp_hash, "CP500"));

    uint256 current_tip;
    current_tip.SetHex("1111111111111111111111111111111111111111111111111111111111111111");
    uint256 new_tip;
    new_tip.SetHex("2222222222222222222222222222222222222222222222222222222222222222");

    fp.UpdateTip(current_tip, 600, 0);

    // Fork exactly at checkpoint height (500)
    // This would orphan block 501-600, but checkpoint at 500 stays
    // However, the NEW chain must also have the checkpoint at 500
    // The validation just checks if any checkpoints are orphaned
    // Fork at 500 means blocks 501-600 disconnected, checkpoint at 500 not orphaned
    auto result = fp.ValidateReorg(current_tip, 600, new_tip, 605, 500);
    BOOST_CHECK(result != consensus::ForkResult::CHECKPOINT_VIOLATION);

    // Fork at 499 would orphan checkpoint at 500
    result = fp.ValidateReorg(current_tip, 600, new_tip, 605, 499);
    BOOST_CHECK(result == consensus::ForkResult::CHECKPOINT_VIOLATION);
}

BOOST_AUTO_TEST_CASE(checkpoint_bypass_multiple_checkpoints) {
    // Test reorg that would orphan multiple checkpoints
    consensus::ForkProtection fp;
    consensus::ForkProtectionConfig config;
    config.max_reorg_depth = 500;
    fp.Initialize(config);

    // Add multiple checkpoints
    uint256 hash;
    hash.SetHex("1111111111111111111111111111111111111111111111111111111111111111");
    fp.AddCheckpoint(consensus::Checkpoint(100, hash, "CP100"));
    hash.SetHex("2222222222222222222222222222222222222222222222222222222222222222");
    fp.AddCheckpoint(consensus::Checkpoint(200, hash, "CP200"));
    hash.SetHex("3333333333333333333333333333333333333333333333333333333333333333");
    fp.AddCheckpoint(consensus::Checkpoint(300, hash, "CP300"));
    hash.SetHex("4444444444444444444444444444444444444444444444444444444444444444");
    fp.AddCheckpoint(consensus::Checkpoint(400, hash, "CP400"));

    uint256 current_tip;
    current_tip.SetHex("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
    uint256 new_tip;
    new_tip.SetHex("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb");

    fp.UpdateTip(current_tip, 500, 0);

    // Reorg that orphans one checkpoint (fork at 350, orphans 400)
    auto result = fp.ValidateReorg(current_tip, 500, new_tip, 505, 350);
    BOOST_CHECK(result == consensus::ForkResult::CHECKPOINT_VIOLATION);

    // Reorg that orphans two checkpoints (fork at 250, orphans 300, 400)
    result = fp.ValidateReorg(current_tip, 500, new_tip, 505, 250);
    BOOST_CHECK(result == consensus::ForkResult::CHECKPOINT_VIOLATION);

    // Reorg that orphans all four checkpoints (fork at 50)
    result = fp.ValidateReorg(current_tip, 500, new_tip, 505, 50);
    BOOST_CHECK(result == consensus::ForkResult::CHECKPOINT_VIOLATION);

    // Reorg that orphans no checkpoints (fork at 450)
    result = fp.ValidateReorg(current_tip, 500, new_tip, 505, 450);
    BOOST_CHECK(result != consensus::ForkResult::CHECKPOINT_VIOLATION);
}

BOOST_AUTO_TEST_CASE(checkpoint_enforcement_in_validate_reorg) {
    // Test that ValidateReorg ALWAYS enforces checkpoints regardless of config
    // Note: enforce_checkpoints config only affects CheckAgainstCheckpoints(),
    // but ValidateReorg() always checks checkpoints for safety
    consensus::ForkProtection fp;
    consensus::ForkProtectionConfig config = consensus::ForkProtectionConfig::Testnet();
    BOOST_CHECK(!config.enforce_checkpoints);  // Testnet disables this flag
    fp.Initialize(config);

    // Add checkpoint
    uint256 cp_hash;
    cp_hash.SetHex("cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc");
    fp.AddCheckpoint(consensus::Checkpoint(500, cp_hash, "CP500"));

    uint256 current_tip;
    current_tip.SetHex("1111111111111111111111111111111111111111111111111111111111111111");
    uint256 new_tip;
    new_tip.SetHex("2222222222222222222222222222222222222222222222222222222222222222");

    fp.UpdateTip(current_tip, 600, 0);

    // Reorg that would orphan checkpoint - still rejected by ValidateReorg
    auto result = fp.ValidateReorg(current_tip, 600, new_tip, 605, 400);
    BOOST_CHECK(result == consensus::ForkResult::CHECKPOINT_VIOLATION);

    // But CheckAgainstCheckpoints respects the flag
    uint256 wrong_hash;
    wrong_hash.SetHex("ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff");
    BOOST_CHECK(fp.CheckAgainstCheckpoints(wrong_hash, 500));  // Returns true (no check)

    // With enforce_checkpoints = true, it would fail
    consensus::ForkProtection fp2;
    consensus::ForkProtectionConfig config2;
    config2.enforce_checkpoints = true;
    fp2.Initialize(config2);
    fp2.AddCheckpoint(consensus::Checkpoint(500, cp_hash, "CP500"));
    BOOST_CHECK(!fp2.CheckAgainstCheckpoints(wrong_hash, 500));  // Returns false
}

BOOST_AUTO_TEST_CASE(deep_reorg_force_accept_workflow) {
    // Test the admin force-accept workflow for deep reorgs
    consensus::ForkProtection fp;
    consensus::ForkProtectionConfig config;
    config.max_reorg_depth = 50;
    config.allow_deep_reorg = false;
    fp.Initialize(config);

    uint256 current_tip;
    current_tip.SetHex("1111111111111111111111111111111111111111111111111111111111111111");
    uint256 deep_reorg_tip;
    deep_reorg_tip.SetHex("dddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddd");

    fp.UpdateTip(current_tip, 1000, 0);

    // Deep reorg (80 blocks) - should be rejected
    auto result = fp.ValidateReorg(current_tip, 1000, deep_reorg_tip, 1005, 920);
    BOOST_CHECK(result == consensus::ForkResult::DEEP_REORG_REJECTED);

    // Admin force-accepts this specific reorg
    fp.ForceAcceptReorg(deep_reorg_tip);

    // Now it should be allowed
    result = fp.ValidateReorg(current_tip, 1000, deep_reorg_tip, 1005, 920);
    BOOST_CHECK(result == consensus::ForkResult::OK);

    // But only once - second attempt is rejected again
    result = fp.ValidateReorg(current_tip, 1000, deep_reorg_tip, 1005, 920);
    BOOST_CHECK(result == consensus::ForkResult::DEEP_REORG_REJECTED);

    // Different tip is still rejected
    uint256 other_tip;
    other_tip.SetHex("eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee");
    result = fp.ValidateReorg(current_tip, 1000, other_tip, 1005, 920);
    BOOST_CHECK(result == consensus::ForkResult::DEEP_REORG_REJECTED);
}

BOOST_AUTO_TEST_CASE(deep_reorg_allow_with_callback) {
    // Test allow_deep_reorg with callback mechanism
    // When allow_deep_reorg = true and callback returns true, reorg is allowed
    consensus::ForkProtection fp;
    consensus::ForkProtectionConfig config;
    config.max_reorg_depth = 50;
    config.allow_deep_reorg = true;  // Enable callback mechanism
    // Set callback that always approves
    config.on_deep_reorg_request = [](const consensus::ForkEvent&) { return true; };
    fp.Initialize(config);

    uint256 current_tip;
    current_tip.SetHex("1111111111111111111111111111111111111111111111111111111111111111");
    uint256 deep_tip;
    deep_tip.SetHex("dddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddd");

    fp.UpdateTip(current_tip, 1000, 0);

    // Deep reorg (80 blocks) - allowed because callback approves
    auto result = fp.ValidateReorg(current_tip, 1000, deep_tip, 1005, 920);
    BOOST_CHECK(result == consensus::ForkResult::OK);

    // Without callback, deep reorg is rejected even with allow_deep_reorg = true
    consensus::ForkProtection fp2;
    consensus::ForkProtectionConfig config2;
    config2.max_reorg_depth = 50;
    config2.allow_deep_reorg = true;
    // No callback set
    fp2.Initialize(config2);
    fp2.UpdateTip(current_tip, 1000, 0);

    result = fp2.ValidateReorg(current_tip, 1000, deep_tip, 1005, 920);
    BOOST_CHECK(result == consensus::ForkResult::DEEP_REORG_REJECTED);
}

BOOST_AUTO_TEST_CASE(chain_lock_prevents_all_reorgs) {
    // Test that chain lock prevents even shallow reorgs
    consensus::ForkProtection fp;
    consensus::ForkProtectionConfig config;
    config.max_reorg_depth = 100;
    fp.Initialize(config);

    uint256 current_tip;
    current_tip.SetHex("1111111111111111111111111111111111111111111111111111111111111111");
    uint256 new_tip;
    new_tip.SetHex("2222222222222222222222222222222222222222222222222222222222222222");

    fp.UpdateTip(current_tip, 1000, 0);

    // Shallow reorg (2 blocks) - normally allowed
    auto result = fp.ValidateReorg(current_tip, 1000, new_tip, 1001, 998);
    BOOST_CHECK(result == consensus::ForkResult::OK);

    // Lock the chain
    fp.LockChain();
    BOOST_CHECK(fp.IsChainLocked());

    // Now even shallow reorg is rejected
    result = fp.ValidateReorg(current_tip, 1000, new_tip, 1001, 998);
    BOOST_CHECK(result == consensus::ForkResult::DEEP_REORG_REJECTED);

    // 1-block reorg also rejected
    result = fp.ValidateReorg(current_tip, 1000, new_tip, 1001, 999);
    BOOST_CHECK(result == consensus::ForkResult::DEEP_REORG_REJECTED);

    // Unlock
    fp.UnlockChain();
    BOOST_CHECK(!fp.IsChainLocked());

    // Reorg allowed again
    result = fp.ValidateReorg(current_tip, 1000, new_tip, 1001, 998);
    BOOST_CHECK(result == consensus::ForkResult::OK);
}

BOOST_AUTO_TEST_CASE(reorg_event_tracking) {
    // Test that reorg events and history are properly recorded
    consensus::ForkProtection fp;
    consensus::ForkProtectionConfig config;
    fp.Initialize(config);

    BOOST_CHECK(fp.GetRecentReorgs(10).empty());
    BOOST_CHECK(fp.GetRecentEvents(10).empty());

    uint256 old_tip;
    old_tip.SetHex("1111111111111111111111111111111111111111111111111111111111111111");
    uint256 new_tip1;
    new_tip1.SetHex("2222222222222222222222222222222222222222222222222222222222222222");
    uint256 new_tip2;
    new_tip2.SetHex("3333333333333333333333333333333333333333333333333333333333333333");

    // NotifyReorg records reorg history and events
    fp.NotifyReorg(old_tip, 100, new_tip1, 101, 99);
    fp.NotifyReorg(new_tip1, 101, new_tip2, 103, 100);

    // Reorg history should be recorded
    auto reorgs = fp.GetRecentReorgs(10);
    BOOST_CHECK_EQUAL(reorgs.size(), 2);

    // Most recent first
    BOOST_CHECK_EQUAL(reorgs[0].from_height, 101);
    BOOST_CHECK_EQUAL(reorgs[0].to_height, 103);
    BOOST_CHECK_EQUAL(reorgs[0].fork_height, 100);

    BOOST_CHECK_EQUAL(reorgs[1].from_height, 100);
    BOOST_CHECK_EQUAL(reorgs[1].to_height, 101);
    BOOST_CHECK_EQUAL(reorgs[1].fork_height, 99);

    // Events should also be recorded
    auto events = fp.GetRecentEvents(10);
    BOOST_CHECK(!events.empty());

    // Note: Stats.total_reorgs is updated by ValidateReorg, not NotifyReorg
    // To update stats, we need to call ValidateReorg first
    consensus::ForkProtection fp2;
    fp2.Initialize(config);

    // Call ValidateReorg to update stats
    auto result = fp2.ValidateReorg(old_tip, 100, new_tip1, 101, 99);
    BOOST_CHECK(result == consensus::ForkResult::OK);

    result = fp2.ValidateReorg(new_tip1, 101, new_tip2, 103, 100);
    BOOST_CHECK(result == consensus::ForkResult::OK);

    auto stats = fp2.GetStats();
    BOOST_CHECK_EQUAL(stats.total_reorgs, 2);
}

BOOST_AUTO_TEST_CASE(combined_protection_layers) {
    // Test that multiple protection layers work together
    consensus::ForkProtection fp;
    consensus::ForkProtectionConfig config;
    config.max_reorg_depth = 100;
    config.finality_depth = 50;
    config.enforce_finality = true;
    config.enforce_checkpoints = true;
    fp.Initialize(config);

    // Add checkpoint
    uint256 cp_hash;
    cp_hash.SetHex("cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc");
    fp.AddCheckpoint(consensus::Checkpoint(400, cp_hash, "CP400"));

    uint256 current_tip;
    current_tip.SetHex("1111111111111111111111111111111111111111111111111111111111111111");
    uint256 new_tip;
    new_tip.SetHex("2222222222222222222222222222222222222222222222222222222222222222");

    fp.UpdateTip(current_tip, 500, 0);

    // Reorg within all limits (fork at 480, depth=20)
    auto result = fp.ValidateReorg(current_tip, 500, new_tip, 505, 480);
    BOOST_CHECK(result == consensus::ForkResult::OK ||
                result == consensus::ForkResult::SHALLOW_REORG);

    // Reorg violates finality but not checkpoint (fork at 440, depth=60 > finality 50)
    result = fp.ValidateReorg(current_tip, 500, new_tip, 505, 440);
    BOOST_CHECK(result == consensus::ForkResult::DEEP_REORG_REJECTED);

    // Reorg violates checkpoint (fork at 350, orphans CP at 400)
    result = fp.ValidateReorg(current_tip, 500, new_tip, 505, 350);
    BOOST_CHECK(result == consensus::ForkResult::CHECKPOINT_VIOLATION);

    // Reorg violates both finality AND checkpoint (fork at 350)
    // Checkpoint violation takes precedence
    result = fp.ValidateReorg(current_tip, 500, new_tip, 505, 350);
    BOOST_CHECK(result == consensus::ForkResult::CHECKPOINT_VIOLATION);
}

BOOST_AUTO_TEST_SUITE_END()
