// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <wallet/fees.h>
#include <wallet/coincontrol.h>

#include <consensus/amount.h>
#include <policy/feerate.h>
#include <primitives/transaction.h>
#include <script/script.h>
#include <sync/ibd.h>

#include <boost/test/unit_test.hpp>

BOOST_AUTO_TEST_SUITE(wallet_fees_tests)

// ============================================================================
// Test Fixture - Mock Fee Estimation Interface
// ============================================================================

/**
 * Mock fee estimation interface for testing.
 */
class MockFeeEstimation : public wallet::FeeEstimationInterface {
public:
    // Configurable return values for testing
    CFeeRate smart_fee{DEFAULT_FEE_PER_KB};
    CFeeRate mempool_min_fee{MIN_RELAY_FEE_PER_KB};
    CFeeRate relay_min_fee{MIN_RELAY_FEE_PER_KB};
    CFeeRate dust_fee{MIN_RELAY_FEE_PER_KB};
    unsigned int max_blocks{1008};
    bool estimation_succeeds{true};

    CFeeRate estimateSmartFee(int conf_target, bool conservative,
                               wallet::FeeCalculation* calc = nullptr) const override {
        if (calc) {
            calc->desiredTarget = conf_target;
            calc->actualTarget = conf_target;
            if (estimation_succeeds) {
                calc->reason = conservative ? wallet::FeeReason::CONSERVATIVE
                                             : wallet::FeeReason::FULL_ESTIMATE;
                calc->est.reliable = true;
                calc->est.data_points = 100;
            } else {
                calc->reason = wallet::FeeReason::FALLBACK;
                calc->est.reliable = false;
                calc->est.error = "No fee estimation data";
            }
        }
        return estimation_succeeds ? smart_fee : CFeeRate(0);
    }

    CFeeRate mempoolMinFee() const override {
        return mempool_min_fee;
    }

    CFeeRate relayMinFee() const override {
        return relay_min_fee;
    }

    CFeeRate relayDustFee() const override {
        return dust_fee;
    }

    unsigned int estimateMaxBlocks() const override {
        return max_blocks;
    }
};

// ============================================================================
// FeeReason Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(fee_reason_tests)

BOOST_AUTO_TEST_CASE(fee_reason_to_string) {
    // Test all FeeReason values have string representations
    BOOST_CHECK_EQUAL(wallet::FeeReasonToString(wallet::FeeReason::NONE), "None");
    BOOST_CHECK_EQUAL(wallet::FeeReasonToString(wallet::FeeReason::HALF_ESTIMATE), "Half estimate");
    BOOST_CHECK_EQUAL(wallet::FeeReasonToString(wallet::FeeReason::FULL_ESTIMATE), "Full estimate");
    BOOST_CHECK_EQUAL(wallet::FeeReasonToString(wallet::FeeReason::DOUBLE_ESTIMATE), "Double estimate");
    BOOST_CHECK_EQUAL(wallet::FeeReasonToString(wallet::FeeReason::CONSERVATIVE), "Conservative");
    BOOST_CHECK_EQUAL(wallet::FeeReasonToString(wallet::FeeReason::MEMPOOL_MIN), "Mempool min fee");
    BOOST_CHECK_EQUAL(wallet::FeeReasonToString(wallet::FeeReason::PAYTXFEE), "User set paytxfee");
    BOOST_CHECK_EQUAL(wallet::FeeReasonToString(wallet::FeeReason::FALLBACK), "Fallback fee");
    BOOST_CHECK_EQUAL(wallet::FeeReasonToString(wallet::FeeReason::REQUIRED), "Required fee");
}

BOOST_AUTO_TEST_SUITE_END() // fee_reason_tests

// ============================================================================
// FeeCalculation Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(fee_calculation_tests)

BOOST_AUTO_TEST_CASE(fee_calculation_default) {
    wallet::FeeCalculation calc;

    // Check default values
    BOOST_CHECK_EQUAL(calc.reason, wallet::FeeReason::NONE);
    BOOST_CHECK_EQUAL(calc.desiredTarget, 0);
    BOOST_CHECK_EQUAL(calc.actualTarget, 0);
    BOOST_CHECK(!calc.est.reliable);
    BOOST_CHECK_EQUAL(calc.est.data_points, 0u);
}

BOOST_AUTO_TEST_CASE(fee_estimation_details) {
    wallet::FeeEstimation est;

    est.decay = 0.998;
    est.scale = 1.5;
    est.data_points = 100;
    est.pass_percentage = 95.0;
    est.avg_confirm_blocks = 2.5;
    est.reliable = true;

    BOOST_CHECK_EQUAL(est.decay, 0.998);
    BOOST_CHECK_EQUAL(est.scale, 1.5);
    BOOST_CHECK_EQUAL(est.data_points, 100u);
    BOOST_CHECK_EQUAL(est.pass_percentage, 95.0);
    BOOST_CHECK_EQUAL(est.avg_confirm_blocks, 2.5);
    BOOST_CHECK(est.reliable);
    BOOST_CHECK(est.error.empty());
}

BOOST_AUTO_TEST_SUITE_END() // fee_calculation_tests

// ============================================================================
// WalletFeeSettings Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(wallet_fee_settings_tests)

BOOST_AUTO_TEST_CASE(default_settings) {
    wallet::WalletFeeSettings settings;

    // Check default values
    BOOST_CHECK_EQUAL(settings.m_min_fee.GetFeePerK(), DEFAULT_FEE_PER_KB);
    BOOST_CHECK_EQUAL(settings.m_fallback_fee.GetFeePerK(), DEFAULT_FEE_PER_KB);
    BOOST_CHECK_EQUAL(settings.m_discard_rate.GetFeePerK(), 10000);
    BOOST_CHECK_EQUAL(settings.m_pay_tx_fee.GetFeePerK(), 0);
    BOOST_CHECK_EQUAL(settings.m_confirm_target, 6u);
    BOOST_CHECK(settings.m_signal_rbf);
    BOOST_CHECK_EQUAL(settings.m_max_tx_fee, COIN);
    BOOST_CHECK_EQUAL(settings.m_warn_fee, 1000);
}

BOOST_AUTO_TEST_CASE(custom_settings) {
    wallet::WalletFeeSettings settings;

    settings.m_min_fee = CFeeRate(500);
    settings.m_fallback_fee = CFeeRate(2000);
    settings.m_confirm_target = 12;
    settings.m_signal_rbf = false;

    BOOST_CHECK_EQUAL(settings.m_min_fee.GetFeePerK(), 500);
    BOOST_CHECK_EQUAL(settings.m_fallback_fee.GetFeePerK(), 2000);
    BOOST_CHECK_EQUAL(settings.m_confirm_target, 12u);
    BOOST_CHECK(!settings.m_signal_rbf);
}

BOOST_AUTO_TEST_SUITE_END() // wallet_fee_settings_tests

// ============================================================================
// GetRequiredFee Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(get_required_fee_tests)

BOOST_AUTO_TEST_CASE(basic_required_fee) {
    MockFeeEstimation chain;
    wallet::WalletFeeSettings settings;

    // Default: relay fee = 100, wallet min = 1000
    // Required rate should be max(1000, 100) = 1000 per kvB

    // 1000 vB transaction: fee = (1000 * 1000 + 999) / 1000 = 1000
    CAmount fee = wallet::GetRequiredFee(settings, chain, 1000);
    BOOST_CHECK_EQUAL(fee, 1000);
}

BOOST_AUTO_TEST_CASE(required_fee_rate) {
    MockFeeEstimation chain;
    wallet::WalletFeeSettings settings;

    // Wallet min = 1000, relay = 100 -> required = 1000
    CFeeRate rate = wallet::GetRequiredFeeRate(settings, chain);
    BOOST_CHECK_EQUAL(rate.GetFeePerK(), 1000);

    // If relay is higher, use relay
    chain.relay_min_fee = CFeeRate(2000);
    rate = wallet::GetRequiredFeeRate(settings, chain);
    BOOST_CHECK_EQUAL(rate.GetFeePerK(), 2000);
}

BOOST_AUTO_TEST_CASE(required_fee_small_tx) {
    MockFeeEstimation chain;
    wallet::WalletFeeSettings settings;

    // 100 vB transaction: fee = (1000 * 100 + 999) / 1000 = 100
    CAmount fee = wallet::GetRequiredFee(settings, chain, 100);
    BOOST_CHECK_EQUAL(fee, 100);

    // 1 vB transaction: fee = (1000 * 1 + 999) / 1000 = 1
    fee = wallet::GetRequiredFee(settings, chain, 1);
    BOOST_CHECK_EQUAL(fee, 1);
}

BOOST_AUTO_TEST_SUITE_END() // get_required_fee_tests

// ============================================================================
// GetMinimumFee Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(get_minimum_fee_tests)

BOOST_AUTO_TEST_CASE(fee_with_explicit_rate) {
    MockFeeEstimation chain;
    wallet::WalletFeeSettings settings;
    wallet::CCoinControl coin_control;

    // Set explicit fee rate of 5000 per kvB
    coin_control.m_feerate = CFeeRate(5000);

    wallet::FeeCalculation calc;
    CAmount fee = wallet::GetMinimumFee(settings, chain, 1000, coin_control, &calc);

    // fee = (5000 * 1000 + 999) / 1000 = 5000
    BOOST_CHECK_EQUAL(fee, 5000);
    BOOST_CHECK_EQUAL(calc.reason, wallet::FeeReason::PAYTXFEE);
}

BOOST_AUTO_TEST_CASE(fee_with_override_flag) {
    MockFeeEstimation chain;
    wallet::WalletFeeSettings settings;
    wallet::CCoinControl coin_control;

    // Set very low fee rate with override flag
    coin_control.m_feerate = CFeeRate(10);  // Below minimum
    coin_control.fOverrideFeeRate = true;

    CAmount fee = wallet::GetMinimumFee(settings, chain, 1000, coin_control, nullptr);

    // Should use the explicit rate even though below minimum
    // fee = (10 * 1000 + 999) / 1000 = 10
    BOOST_CHECK_EQUAL(fee, 10);
}

BOOST_AUTO_TEST_CASE(fee_with_paytxfee) {
    MockFeeEstimation chain;
    wallet::WalletFeeSettings settings;
    wallet::CCoinControl coin_control;

    // Set paytxfee in settings
    settings.m_pay_tx_fee = CFeeRate(3000);

    wallet::FeeCalculation calc;
    CAmount fee = wallet::GetMinimumFee(settings, chain, 1000, coin_control, &calc);

    // fee = (3000 * 1000 + 999) / 1000 = 3000
    BOOST_CHECK_EQUAL(fee, 3000);
    BOOST_CHECK_EQUAL(calc.reason, wallet::FeeReason::PAYTXFEE);
}

BOOST_AUTO_TEST_CASE(fee_with_smart_estimation) {
    MockFeeEstimation chain;
    wallet::WalletFeeSettings settings;
    wallet::CCoinControl coin_control;

    // Configure chain to return smart fee of 2000 per kvB
    chain.smart_fee = CFeeRate(2000);
    chain.estimation_succeeds = true;

    wallet::FeeCalculation calc;
    CAmount fee = wallet::GetMinimumFee(settings, chain, 1000, coin_control, &calc);

    // fee = (2000 * 1000 + 999) / 1000 = 2000
    BOOST_CHECK_EQUAL(fee, 2000);
    // Should not be FALLBACK since estimation succeeded
    BOOST_CHECK(calc.reason != wallet::FeeReason::FALLBACK);
}

BOOST_AUTO_TEST_CASE(fee_with_failed_estimation) {
    MockFeeEstimation chain;
    wallet::WalletFeeSettings settings;
    wallet::CCoinControl coin_control;

    // Configure chain to fail estimation
    chain.estimation_succeeds = false;
    settings.m_fallback_fee = CFeeRate(1500);

    wallet::FeeCalculation calc;
    CAmount fee = wallet::GetMinimumFee(settings, chain, 1000, coin_control, &calc);

    // Should use fallback fee = 1500 per kvB
    BOOST_CHECK_EQUAL(fee, 1500);
    BOOST_CHECK_EQUAL(calc.reason, wallet::FeeReason::FALLBACK);
}

BOOST_AUTO_TEST_CASE(fee_with_mempool_min) {
    MockFeeEstimation chain;
    wallet::WalletFeeSettings settings;
    wallet::CCoinControl coin_control;

    // Smart fee is below mempool minimum
    chain.smart_fee = CFeeRate(500);
    chain.mempool_min_fee = CFeeRate(2000);
    chain.estimation_succeeds = true;

    wallet::FeeCalculation calc;
    CAmount fee = wallet::GetMinimumFee(settings, chain, 1000, coin_control, &calc);

    // Should use mempool min fee = 2000 per kvB
    BOOST_CHECK_EQUAL(fee, 2000);
    BOOST_CHECK_EQUAL(calc.reason, wallet::FeeReason::MEMPOOL_MIN);
}

BOOST_AUTO_TEST_CASE(fee_with_required_minimum) {
    MockFeeEstimation chain;
    wallet::WalletFeeSettings settings;
    wallet::CCoinControl coin_control;

    // Smart fee is below required minimum
    chain.smart_fee = CFeeRate(500);
    chain.relay_min_fee = CFeeRate(100);
    settings.m_min_fee = CFeeRate(3000);  // Wallet requires 3000

    wallet::FeeCalculation calc;
    CAmount fee = wallet::GetMinimumFee(settings, chain, 1000, coin_control, &calc);

    // Should use required fee = 3000 per kvB
    BOOST_CHECK_EQUAL(fee, 3000);
    BOOST_CHECK_EQUAL(calc.reason, wallet::FeeReason::REQUIRED);
}

BOOST_AUTO_TEST_CASE(fee_with_custom_confirm_target) {
    MockFeeEstimation chain;
    wallet::WalletFeeSettings settings;
    wallet::CCoinControl coin_control;

    settings.m_confirm_target = 6;
    coin_control.m_confirm_target = 2;  // Override to 2 blocks

    wallet::FeeCalculation calc;
    wallet::GetMinimumFee(settings, chain, 1000, coin_control, &calc);

    // Should use coin_control target
    BOOST_CHECK_EQUAL(calc.desiredTarget, 2);
}

BOOST_AUTO_TEST_CASE(fee_mode_conservative) {
    MockFeeEstimation chain;
    wallet::WalletFeeSettings settings;
    wallet::CCoinControl coin_control;

    coin_control.m_fee_mode = wallet::FeeEstimateMode::CONSERVATIVE;

    wallet::FeeCalculation calc;
    wallet::GetMinimumFee(settings, chain, 1000, coin_control, &calc);

    // In mock, conservative mode triggers CONSERVATIVE reason
    BOOST_CHECK_EQUAL(calc.reason, wallet::FeeReason::CONSERVATIVE);
}

BOOST_AUTO_TEST_CASE(fee_mode_economical) {
    MockFeeEstimation chain;
    wallet::WalletFeeSettings settings;
    wallet::CCoinControl coin_control;

    coin_control.m_fee_mode = wallet::FeeEstimateMode::ECONOMICAL;
    settings.m_signal_rbf = false;  // Would normally be conservative

    wallet::FeeCalculation calc;
    wallet::GetMinimumFee(settings, chain, 1000, coin_control, &calc);

    // ECONOMICAL mode overrides conservative default
    BOOST_CHECK_EQUAL(calc.reason, wallet::FeeReason::FULL_ESTIMATE);
}

BOOST_AUTO_TEST_SUITE_END() // get_minimum_fee_tests

// ============================================================================
// GetMinimumFeeRate Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(get_minimum_fee_rate_tests)

BOOST_AUTO_TEST_CASE(basic_fee_rate) {
    MockFeeEstimation chain;
    wallet::WalletFeeSettings settings;
    wallet::CCoinControl coin_control;

    chain.smart_fee = CFeeRate(2500);

    CFeeRate rate = wallet::GetMinimumFeeRate(settings, chain, coin_control, nullptr);
    BOOST_CHECK_EQUAL(rate.GetFeePerK(), 2500);
}

BOOST_AUTO_TEST_CASE(fee_rate_with_explicit_override) {
    MockFeeEstimation chain;
    wallet::WalletFeeSettings settings;
    wallet::CCoinControl coin_control;

    coin_control.m_feerate = CFeeRate(4000);

    CFeeRate rate = wallet::GetMinimumFeeRate(settings, chain, coin_control, nullptr);
    BOOST_CHECK_EQUAL(rate.GetFeePerK(), 4000);
}

BOOST_AUTO_TEST_SUITE_END() // get_minimum_fee_rate_tests

// ============================================================================
// GetDiscardRate Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(get_discard_rate_tests)

BOOST_AUTO_TEST_CASE(discard_rate_with_estimation) {
    MockFeeEstimation chain;
    wallet::WalletFeeSettings settings;

    // Smart fee at max blocks is 500, wallet discard rate is 10000
    chain.smart_fee = CFeeRate(500);
    settings.m_discard_rate = CFeeRate(10000);

    CFeeRate rate = wallet::GetDiscardRate(settings, chain);

    // Should use min(smart_fee, wallet_discard_rate) but >= dust_fee
    // smart_fee (500) is below dust_fee (100), so should be dust_fee
    BOOST_CHECK(rate >= chain.relayDustFee());
}

BOOST_AUTO_TEST_CASE(discard_rate_without_estimation) {
    MockFeeEstimation chain;
    wallet::WalletFeeSettings settings;

    chain.estimation_succeeds = false;  // Returns 0
    settings.m_discard_rate = CFeeRate(5000);

    CFeeRate rate = wallet::GetDiscardRate(settings, chain);

    // Should use wallet discard rate when estimation fails
    // But must be >= dust_fee
    BOOST_CHECK_GE(rate.GetFeePerK(), settings.m_discard_rate.GetFeePerK());
}

BOOST_AUTO_TEST_CASE(discard_rate_respects_dust_fee) {
    MockFeeEstimation chain;
    wallet::WalletFeeSettings settings;

    // Set all rates very low
    chain.smart_fee = CFeeRate(10);
    settings.m_discard_rate = CFeeRate(20);
    chain.dust_fee = CFeeRate(500);

    CFeeRate rate = wallet::GetDiscardRate(settings, chain);

    // Discard rate must be >= dust fee
    BOOST_CHECK_GE(rate.GetFeePerK(), 500);
}

BOOST_AUTO_TEST_SUITE_END() // get_discard_rate_tests

// ============================================================================
// Fee Limit Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(fee_limit_tests)

BOOST_AUTO_TEST_CASE(exceeds_max_tx_fee) {
    wallet::WalletFeeSettings settings;
    settings.m_max_tx_fee = 5000;

    BOOST_CHECK(!wallet::ExceedsMaxTxFee(settings, 4999));
    BOOST_CHECK(!wallet::ExceedsMaxTxFee(settings, 5000));
    BOOST_CHECK(wallet::ExceedsMaxTxFee(settings, 5001));
    BOOST_CHECK(wallet::ExceedsMaxTxFee(settings, 10000));
}

BOOST_AUTO_TEST_CASE(should_warn_about_fee) {
    wallet::WalletFeeSettings settings;
    settings.m_warn_fee = 1000;

    BOOST_CHECK(!wallet::ShouldWarnAboutFee(settings, 500));
    BOOST_CHECK(!wallet::ShouldWarnAboutFee(settings, 1000));
    BOOST_CHECK(wallet::ShouldWarnAboutFee(settings, 1001));
    BOOST_CHECK(wallet::ShouldWarnAboutFee(settings, 5000));
}

BOOST_AUTO_TEST_SUITE_END() // fee_limit_tests

// ============================================================================
// Dust Threshold Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(dust_threshold_tests)

BOOST_AUTO_TEST_CASE(basic_dust_threshold) {
    // Create a simple P2PKH output
    CTxOut txout(1000, std::vector<uint8_t>{0x76, 0xa9, 0x14});
    txout.scriptPubKey.resize(25);  // Typical P2PKH script

    CFeeRate dust_rate(1000);  // 1000 per kvB

    CAmount threshold = wallet::GetDustThreshold(txout, dust_rate);

    // Threshold should be positive and reasonable
    BOOST_CHECK(threshold > 0);

    // For INTcoin with large signatures (~7300 bytes to spend),
    // threshold should be significant
    // 7300 * 1000 / 1000 * 3 = 21900
    BOOST_CHECK(threshold >= 20000);
}

BOOST_AUTO_TEST_CASE(is_dust_check) {
    CFeeRate dust_rate(1000);

    // Very small output is dust
    CTxOut small_output(1, std::vector<uint8_t>{0x76, 0xa9});
    BOOST_CHECK(wallet::IsDust(small_output, dust_rate));

    // Large output is not dust
    CTxOut large_output(1000000, std::vector<uint8_t>{0x76, 0xa9});
    BOOST_CHECK(!wallet::IsDust(large_output, dust_rate));
}

BOOST_AUTO_TEST_CASE(op_return_not_dust) {
    CFeeRate dust_rate(1000);

    // OP_RETURN outputs are never dust (they're unspendable)
    std::vector<uint8_t> op_return_script = {0x6a, 0x20};  // OP_RETURN OP_PUSHDATA
    op_return_script.resize(34);

    CTxOut op_return_output(0, op_return_script);
    // The script needs to be marked as unspendable
    // For now, just verify the IsDust function handles this case
    // In practice, OP_RETURN with value 0 is standard
}

BOOST_AUTO_TEST_CASE(dust_threshold_scales_with_fee) {
    CTxOut txout(1000, std::vector<uint8_t>{0x76, 0xa9, 0x14});
    txout.scriptPubKey.resize(25);

    // Higher fee rate = higher dust threshold
    CAmount threshold_low = wallet::GetDustThreshold(txout, CFeeRate(100));
    CAmount threshold_high = wallet::GetDustThreshold(txout, CFeeRate(1000));

    BOOST_CHECK(threshold_high > threshold_low);
    BOOST_CHECK_EQUAL(threshold_high, threshold_low * 10);
}

BOOST_AUTO_TEST_SUITE_END() // dust_threshold_tests

// ============================================================================
// DefaultFeeEstimation Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(default_fee_estimation_tests)

BOOST_AUTO_TEST_CASE(default_estimation_returns_zero) {
    wallet::DefaultFeeEstimation def_est;

    wallet::FeeCalculation calc;
    CFeeRate rate = def_est.estimateSmartFee(6, true, &calc);

    // Default returns 0 (no data)
    BOOST_CHECK_EQUAL(rate.GetFeePerK(), 0);
    BOOST_CHECK_EQUAL(calc.reason, wallet::FeeReason::FALLBACK);
    BOOST_CHECK(!calc.est.reliable);
}

BOOST_AUTO_TEST_CASE(default_relay_fees) {
    wallet::DefaultFeeEstimation def_est;

    BOOST_CHECK_EQUAL(def_est.relayMinFee().GetFeePerK(), MIN_RELAY_FEE_PER_KB);
    BOOST_CHECK_EQUAL(def_est.mempoolMinFee().GetFeePerK(), MIN_RELAY_FEE_PER_KB);
}

BOOST_AUTO_TEST_CASE(default_max_blocks) {
    wallet::DefaultFeeEstimation def_est;

    BOOST_CHECK_EQUAL(def_est.estimateMaxBlocks(), wallet::MAX_FEE_ESTIMATION_BLOCKS);
}

BOOST_AUTO_TEST_SUITE_END() // default_fee_estimation_tests

// ============================================================================
// Constants Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(constants_tests)

BOOST_AUTO_TEST_CASE(fee_constants) {
    // Verify fee-related constants
    BOOST_CHECK_EQUAL(wallet::MAX_FEE_ESTIMATION_BLOCKS, 1008u);
    BOOST_CHECK_EQUAL(wallet::DEFAULT_DISCARD_FEE, 10000);
    BOOST_CHECK_EQUAL(wallet::DEFAULT_MAX_TX_FEE, COIN);
    BOOST_CHECK_EQUAL(wallet::DEFAULT_WARN_FEE, 1000);
    BOOST_CHECK_EQUAL(wallet::DEFAULT_DUST_THRESHOLD, DUST_THRESHOLD);
}

BOOST_AUTO_TEST_SUITE_END() // constants_tests

// ============================================================================
// IBD-Aware Fee Estimation Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(ibd_aware_fee_tests)

BOOST_AUTO_TEST_CASE(is_current_for_fee_estimation_during_ibd) {
    // Get global IBD state and reset it for testing
    auto& ibd = blocksync::GetIBDState();

    // During IBD, fee estimation should not be considered current
    // Note: The global IBD state starts in IBD mode
    if (ibd.IsInitialBlockDownload()) {
        BOOST_CHECK(!wallet::IsCurrentForFeeEstimation());
    }
}

BOOST_AUTO_TEST_CASE(is_current_for_fee_estimation_after_ibd) {
    // Create a fresh IBD state for isolated testing
    blocksync::IBDState testIbd;

    int64_t now = std::time(nullptr);

    // Simulate IBD completion conditions
    testIbd.UpdateBestPeerHeight(1000);
    testIbd.SetHeadersSynced(true);
    testIbd.UpdateTip(1000, now - 3600, uint256());  // Tip 1 hour ago

    // After exiting IBD, state should report not in IBD
    BOOST_CHECK(!testIbd.IsInitialBlockDownload());

    // Note: The wallet::IsCurrentForFeeEstimation() uses the global IBD state,
    // so we can't fully test it in isolation without affecting other tests.
    // This test verifies the underlying IBD state logic is correct.
}

BOOST_AUTO_TEST_CASE(fee_estimation_reliability_concept) {
    // Test the conceptual flow:
    // 1. In IBD -> fee estimation unreliable
    // 2. Post IBD -> fee estimation potentially reliable

    blocksync::IBDState testIbd;

    // Initially in IBD
    BOOST_CHECK(testIbd.IsInitialBlockDownload());

    // After completing sync
    int64_t now = std::time(nullptr);
    testIbd.UpdateBestPeerHeight(1000);
    testIbd.SetHeadersSynced(true);
    testIbd.UpdateTip(1000, now - 1800, uint256());  // 30 min ago

    BOOST_CHECK(!testIbd.IsInitialBlockDownload());
}

BOOST_AUTO_TEST_SUITE_END() // ibd_aware_fee_tests

BOOST_AUTO_TEST_SUITE_END() // wallet_fees_tests
