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

BOOST_AUTO_TEST_SUITE_END()
