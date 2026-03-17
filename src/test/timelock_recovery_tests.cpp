// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

// Unit tests for BIP-128 Timelock Recovery (INTcoin adaptation)

#include <wallet/timelock_recovery.h>
#include <crypto/crypto.h>
#include <primitives/transaction.h>
#include <test/util/setup_common.h>

#include <boost/test/unit_test.hpp>

using namespace wallet::timelock;

// =============================================================================
// Test Fixtures
// =============================================================================

struct TimelockRecoveryTestFixture {
    TimelockRecoveryTestFixture() {
        crypto::Initialize();
    }

    ~TimelockRecoveryTestFixture() {
        crypto::Shutdown();
    }
};

BOOST_FIXTURE_TEST_SUITE(timelock_recovery_tests, TimelockRecoveryTestFixture)

// =============================================================================
// Recovery Plan Tests
// =============================================================================

BOOST_AUTO_TEST_CASE(recovery_plan_basic_creation) {
    RecoveryPlan plan;
    plan.version = TLR_VERSION;
    plan.planId = "recovery-plan-001";
    plan.recoveryAddress = "int1qrecoveryaddress...";
    plan.timelockDays = 90;
    plan.status = RecoveryStatus::INACTIVE;

    BOOST_CHECK(plan.IsValid());
    BOOST_CHECK_EQUAL(plan.timelockDays, 90);
}

BOOST_AUTO_TEST_CASE(recovery_plan_serialization) {
    RecoveryPlan plan;
    plan.version = TLR_VERSION;
    plan.planId = "test-plan-001";
    plan.recoveryAddress = "int1qrecovery...";
    plan.timelockDays = 90;
    plan.status = RecoveryStatus::INACTIVE;

    std::string serialized = plan.ToString();
    auto parsed = RecoveryPlan::FromString(serialized);

    BOOST_REQUIRE(parsed.has_value());
    BOOST_CHECK_EQUAL(parsed->planId, plan.planId);
    BOOST_CHECK_EQUAL(parsed->timelockDays, 90);
    BOOST_CHECK_EQUAL(parsed->recoveryAddress, plan.recoveryAddress);
}

BOOST_AUTO_TEST_CASE(recovery_plan_binary_serialization) {
    RecoveryPlan plan;
    plan.version = TLR_VERSION;
    plan.planId = "binary-test-plan";
    plan.recoveryAddress = "int1qbinarytest...";
    plan.timelockDays = 180;
    plan.status = RecoveryStatus::INACTIVE;

    auto serialized = plan.Serialize();
    BOOST_CHECK(!serialized.empty());

    auto parsed = RecoveryPlan::Deserialize(serialized);
    BOOST_REQUIRE(parsed.has_value());
    BOOST_CHECK_EQUAL(parsed->planId, plan.planId);
    BOOST_CHECK_EQUAL(parsed->timelockDays, plan.timelockDays);
}

BOOST_AUTO_TEST_CASE(recovery_plan_generate_plan_id) {
    std::string planId1 = RecoveryPlan::GeneratePlanId();
    std::string planId2 = RecoveryPlan::GeneratePlanId();

    // Should be non-empty and unique
    BOOST_CHECK(!planId1.empty());
    BOOST_CHECK(!planId2.empty());
    BOOST_CHECK_NE(planId1, planId2);
}

BOOST_AUTO_TEST_CASE(recovery_plan_validation_invalid_version) {
    RecoveryPlan invalid;
    invalid.version = "TLR 0.5";  // Invalid version
    invalid.planId = "invalid-plan";
    invalid.recoveryAddress = "int1q...";
    invalid.timelockDays = 90;

    BOOST_CHECK(!invalid.IsValid());
}

BOOST_AUTO_TEST_CASE(recovery_plan_validation_empty_plan_id) {
    RecoveryPlan invalid;
    invalid.version = TLR_VERSION;
    invalid.planId = "";  // Invalid: empty
    invalid.recoveryAddress = "int1q...";
    invalid.timelockDays = 90;

    BOOST_CHECK(!invalid.IsValid());
}

BOOST_AUTO_TEST_CASE(recovery_plan_validation_empty_address) {
    RecoveryPlan invalid;
    invalid.version = TLR_VERSION;
    invalid.planId = "invalid-plan";
    invalid.recoveryAddress = "";  // Invalid: empty
    invalid.timelockDays = 90;

    BOOST_CHECK(!invalid.IsValid());
}

// =============================================================================
// Recovery Status Tests
// =============================================================================

BOOST_AUTO_TEST_CASE(recovery_status_names) {
    BOOST_CHECK(GetRecoveryStatusName(RecoveryStatus::INACTIVE) != nullptr);
    BOOST_CHECK(GetRecoveryStatusName(RecoveryStatus::ALERT_PENDING) != nullptr);
    BOOST_CHECK(GetRecoveryStatusName(RecoveryStatus::ALERT_SENT) != nullptr);
    BOOST_CHECK(GetRecoveryStatusName(RecoveryStatus::ALERT_CONFIRMED) != nullptr);
    BOOST_CHECK(GetRecoveryStatusName(RecoveryStatus::RECOVERY_READY) != nullptr);
    BOOST_CHECK(GetRecoveryStatusName(RecoveryStatus::CANCELLED) != nullptr);
    BOOST_CHECK(GetRecoveryStatusName(RecoveryStatus::COMPLETED) != nullptr);
}

BOOST_AUTO_TEST_CASE(recovery_status_inactive_can_cancel) {
    RecoveryPlan plan;
    plan.status = RecoveryStatus::INACTIVE;

    // Inactive plans can be cancelled
    BOOST_CHECK(plan.CanCancel());
}

BOOST_AUTO_TEST_CASE(recovery_status_completed_cannot_cancel) {
    RecoveryPlan plan;
    plan.status = RecoveryStatus::COMPLETED;

    // Completed plans cannot be cancelled
    BOOST_CHECK(!plan.CanCancel());
}

// =============================================================================
// Alert Transaction Tests
// =============================================================================

BOOST_AUTO_TEST_CASE(alert_tx_fee_estimation) {
    // Test fee estimation with different input counts
    CAmount fee1 = AlertTransaction::EstimateFee(1);
    CAmount fee5 = AlertTransaction::EstimateFee(5);
    CAmount fee10 = AlertTransaction::EstimateFee(10);

    // More inputs = higher fee
    BOOST_CHECK_GT(fee5, fee1);
    BOOST_CHECK_GT(fee10, fee5);
}

BOOST_AUTO_TEST_CASE(alert_tx_fee_estimation_with_custom_rate) {
    CAmount feeDefault = AlertTransaction::EstimateFee(5, DEFAULT_FEE_PER_KB);
    CAmount feeDouble = AlertTransaction::EstimateFee(5, DEFAULT_FEE_PER_KB * 2);

    // Double fee rate = double fee
    BOOST_CHECK_EQUAL(feeDouble, feeDefault * 2);
}

BOOST_AUTO_TEST_CASE(alert_tx_serialization) {
    AlertTransaction alertTx;
    alertTx.txid = uint256::ONE;
    alertTx.totalValue = 1000000;
    alertTx.fee = 500;
    alertTx.inputCount = 5;

    auto serialized = alertTx.Serialize();
    BOOST_CHECK(!serialized.empty());

    auto parsed = AlertTransaction::Deserialize(serialized);
    BOOST_REQUIRE(parsed.has_value());
    BOOST_CHECK_EQUAL(parsed->totalValue, alertTx.totalValue);
    BOOST_CHECK_EQUAL(parsed->fee, alertTx.fee);
    BOOST_CHECK_EQUAL(parsed->inputCount, alertTx.inputCount);
}

// =============================================================================
// Recovery Transaction Tests
// =============================================================================

BOOST_AUTO_TEST_CASE(recovery_tx_timelock_not_expired) {
    RecoveryTransaction recoveryTx;
    // Use valid Unix timestamp (>= 500000000) per BIP-65 interpretation
    recoveryTx.locktime = 1700000000;  // Unix timestamp (2023)

    // Before timelock - should not be expired
    BOOST_CHECK(!recoveryTx.IsTimelockExpired(0, 1699999999));
}

BOOST_AUTO_TEST_CASE(recovery_tx_timelock_expired) {
    RecoveryTransaction recoveryTx;
    // Use valid Unix timestamp (>= 500000000) per BIP-65 interpretation
    recoveryTx.locktime = 1700000000;  // Unix timestamp (2023)

    // Exactly at locktime - expired (per BIP-65, >= is the condition)
    BOOST_CHECK(recoveryTx.IsTimelockExpired(0, 1700000000));

    // After timelock - expired
    BOOST_CHECK(recoveryTx.IsTimelockExpired(0, 1700000001));
}

BOOST_AUTO_TEST_CASE(recovery_tx_seconds_remaining) {
    RecoveryTransaction recoveryTx;
    // Use valid Unix timestamp (>= 500000000) per BIP-65 interpretation
    recoveryTx.locktime = 1700000000;

    // 10 seconds remaining
    int64_t remaining = recoveryTx.GetSecondsRemaining(1699999990);
    BOOST_CHECK_EQUAL(remaining, 10);

    // Exactly at locktime
    remaining = recoveryTx.GetSecondsRemaining(1700000000);
    BOOST_CHECK_EQUAL(remaining, 0);

    // Already expired
    remaining = recoveryTx.GetSecondsRemaining(1700000001);
    BOOST_CHECK_LE(remaining, 0);
}

BOOST_AUTO_TEST_CASE(recovery_tx_fee_estimation) {
    CAmount feeDefault = RecoveryTransaction::EstimateFee(DEFAULT_FEE_PER_KB);
    CAmount feeDouble = RecoveryTransaction::EstimateFee(DEFAULT_FEE_PER_KB * 2);

    // Recovery tx is simple (1 input, 1 output)
    BOOST_CHECK_GT(feeDefault, 0);
    BOOST_CHECK_EQUAL(feeDouble, feeDefault * 2);
}

BOOST_AUTO_TEST_CASE(recovery_tx_serialization) {
    RecoveryTransaction recoveryTx;
    recoveryTx.txid = uint256::ONE;
    recoveryTx.locktime = 1700000000;
    recoveryTx.value = 500000;
    recoveryTx.fee = 250;

    auto serialized = recoveryTx.Serialize();
    BOOST_CHECK(!serialized.empty());

    auto parsed = RecoveryTransaction::Deserialize(serialized);
    BOOST_REQUIRE(parsed.has_value());
    BOOST_CHECK_EQUAL(parsed->locktime, recoveryTx.locktime);
    BOOST_CHECK_EQUAL(parsed->value, recoveryTx.value);
    BOOST_CHECK_EQUAL(parsed->fee, recoveryTx.fee);
}

// =============================================================================
// Recovery Plan Manager Tests
// =============================================================================

BOOST_AUTO_TEST_CASE(plan_manager_list_plans_empty) {
    RecoveryPlanManager manager("/tmp/intcoin_test_recovery_plans_empty");
    manager.Initialize();

    auto plans = manager.ListPlans();
    // Should return empty list for new manager
    BOOST_CHECK(plans.empty());
}

BOOST_AUTO_TEST_CASE(plan_manager_plan_status_not_found) {
    RecoveryPlanManager manager("/tmp/intcoin_test_recovery_plans_notfound");
    manager.Initialize();

    RecoveryStatus status = manager.GetPlanStatus("nonexistent-plan");
    // Should return INACTIVE for non-existent plan
    BOOST_CHECK(status == RecoveryStatus::INACTIVE);
}

// =============================================================================
// CLTV Script Tests
// =============================================================================

BOOST_AUTO_TEST_CASE(cltv_script_creation) {
    // Create a test public key
    wallet::CKey key;
    key.MakeNewKey();
    wallet::CPubKey pubkey = key.GetPubKey();

    uint32_t locktime = 1700000000;
    CScript script = CreateCLTVScript(locktime, pubkey);

    // Script should not be empty
    BOOST_CHECK(!script.empty());

    // Should contain CHECKLOCKTIMEVERIFY opcode
    std::vector<uint8_t> scriptData(script.begin(), script.end());
    bool hasCLTV = false;
    for (auto byte : scriptData) {
        if (byte == OP_CHECKLOCKTIMEVERIFY) {
            hasCLTV = true;
            break;
        }
    }
    BOOST_CHECK(hasCLTV);
}

// =============================================================================
// Edge Case Tests
// =============================================================================

BOOST_AUTO_TEST_CASE(recovery_plan_minimum_timelock) {
    RecoveryPlan plan;
    plan.version = TLR_VERSION;
    plan.planId = "minimum-timelock";
    plan.recoveryAddress = "int1q...";
    plan.timelockDays = 1;  // Minimum: 1 day

    BOOST_CHECK(plan.IsValid());
}

BOOST_AUTO_TEST_CASE(recovery_plan_maximum_practical_timelock) {
    RecoveryPlan plan;
    plan.version = TLR_VERSION;
    plan.planId = "long-timelock";
    plan.recoveryAddress = "int1q...";
    plan.timelockDays = 3650;  // 10 years

    BOOST_CHECK(plan.IsValid());
}

BOOST_AUTO_TEST_CASE(recovery_plan_time_remaining) {
    RecoveryPlan plan;
    plan.version = TLR_VERSION;
    plan.planId = "time-remaining-test";
    plan.recoveryAddress = "int1q...";
    plan.timelockDays = 90;

    // Create mock recovery tx with future locktime
    plan.recoveryTx.locktime = static_cast<uint32_t>(time(nullptr)) + 1000;

    auto remaining = plan.GetTimeRemaining(static_cast<uint32_t>(time(nullptr)));
    BOOST_CHECK(remaining.count() > 0);
}

// =============================================================================
// Version and Compatibility Tests
// =============================================================================

BOOST_AUTO_TEST_CASE(tlr_version_constant) {
    BOOST_CHECK_EQUAL(std::string(TLR_VERSION), "TLR 1.0");
}

BOOST_AUTO_TEST_CASE(tlr_file_extension_constant) {
    BOOST_CHECK_EQUAL(std::string(TLR_FILE_EXTENSION), ".tlr");
}

BOOST_AUTO_TEST_CASE(default_timelock_constant) {
    BOOST_CHECK_EQUAL(DEFAULT_TIMELOCK_DAYS, 90);
}

BOOST_AUTO_TEST_CASE(seconds_per_day_constant) {
    BOOST_CHECK_EQUAL(SECONDS_PER_DAY, 86400);
}

BOOST_AUTO_TEST_CASE(serialized_plan_contains_version) {
    RecoveryPlan plan;
    plan.version = TLR_VERSION;
    plan.planId = "serial-version-test";
    plan.recoveryAddress = "int1q...";
    plan.timelockDays = 90;

    std::string serialized = plan.ToString();
    BOOST_CHECK(serialized.find(TLR_VERSION) != std::string::npos);
}

// =============================================================================
// Integration Tests
// =============================================================================

BOOST_AUTO_TEST_CASE(full_recovery_workflow_simulation) {
    // Test the full lifecycle of a recovery plan

    // 1. Create plan
    RecoveryPlan plan;
    plan.version = TLR_VERSION;
    plan.planId = RecoveryPlan::GeneratePlanId();
    plan.recoveryAddress = "int1qfinalrecovery...";
    plan.timelockDays = 90;
    plan.status = RecoveryStatus::INACTIVE;

    BOOST_CHECK(plan.IsValid());
    BOOST_CHECK_EQUAL(static_cast<int>(plan.status), static_cast<int>(RecoveryStatus::INACTIVE));

    // 2. Simulate serialization (export for storage)
    std::string exported = plan.ToString();
    BOOST_CHECK(!exported.empty());

    // 3. Parse back
    auto imported = RecoveryPlan::FromString(exported);
    BOOST_REQUIRE(imported.has_value());
    BOOST_CHECK_EQUAL(imported->planId, plan.planId);

    // 4. Verify status transitions
    // (In real use, UpdateStatus would be called with chain data)
    plan.status = RecoveryStatus::ALERT_PENDING;
    BOOST_CHECK_EQUAL(static_cast<int>(plan.status), static_cast<int>(RecoveryStatus::ALERT_PENDING));
}

BOOST_AUTO_TEST_CASE(multiple_recovery_plans) {
    // Test managing multiple recovery plans
    std::vector<RecoveryPlan> plans;

    for (int i = 1; i <= 5; ++i) {
        RecoveryPlan plan;
        plan.version = TLR_VERSION;
        plan.planId = "plan-" + std::to_string(i);
        plan.recoveryAddress = "int1qaddr" + std::to_string(i) + "...";
        plan.timelockDays = 30 * i;
        plan.status = RecoveryStatus::INACTIVE;

        BOOST_CHECK(plan.IsValid());
        plans.push_back(plan);
    }

    BOOST_CHECK_EQUAL(plans.size(), 5);

    // Verify each plan
    for (int i = 0; i < 5; ++i) {
        BOOST_CHECK_EQUAL(plans[i].timelockDays, 30 * (i + 1));
    }
}

BOOST_AUTO_TEST_SUITE_END()
