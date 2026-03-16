// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <wallet/coincontrol.h>
#include <primitives/transaction.h>

#include <boost/test/unit_test.hpp>

BOOST_AUTO_TEST_SUITE(coincontrol_tests)

// ============================================================================
// CCoinControl Basic Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(coincontrol_basic_tests)

BOOST_AUTO_TEST_CASE(default_construction) {
    wallet::CCoinControl coinControl;

    // Check default values
    BOOST_CHECK(!wallet::IsValidDestination(coinControl.destChange));
    BOOST_CHECK(!coinControl.m_change_type.has_value());
    BOOST_CHECK(!coinControl.m_include_unsafe_inputs);
    BOOST_CHECK(coinControl.m_allow_other_inputs);
    BOOST_CHECK(coinControl.m_add_inputs);
    BOOST_CHECK(!coinControl.fOverrideFeeRate);
    BOOST_CHECK(!coinControl.m_feerate.has_value());
    BOOST_CHECK(!coinControl.m_confirm_target.has_value());
    BOOST_CHECK(!coinControl.m_signal_bip125_rbf.has_value());
    BOOST_CHECK(!coinControl.m_avoid_partial_spends);
    BOOST_CHECK(!coinControl.m_avoid_address_reuse);
    BOOST_CHECK_EQUAL(static_cast<int>(coinControl.m_fee_mode),
                      static_cast<int>(wallet::FeeEstimateMode::UNSET));
    BOOST_CHECK_EQUAL(coinControl.m_min_depth, wallet::DEFAULT_MIN_DEPTH);
    BOOST_CHECK_EQUAL(coinControl.m_max_depth, wallet::DEFAULT_MAX_DEPTH);
    BOOST_CHECK_EQUAL(coinControl.m_version, wallet::DEFAULT_WALLET_TX_VERSION);
    BOOST_CHECK(!coinControl.m_locktime.has_value());
    BOOST_CHECK(!coinControl.m_max_tx_weight.has_value());
}

BOOST_AUTO_TEST_CASE(no_selected_inputs_initially) {
    wallet::CCoinControl coinControl;

    BOOST_CHECK(!coinControl.HasSelected());
    BOOST_CHECK(coinControl.ListSelected().empty());
}

BOOST_AUTO_TEST_SUITE_END() // coincontrol_basic_tests

// ============================================================================
// Input Selection Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(coincontrol_selection_tests)

BOOST_AUTO_TEST_CASE(select_single_input) {
    wallet::CCoinControl coinControl;

    // Create a test outpoint
    uint256 txid;
    txid.SetHex("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    COutPoint outpoint(txid, 0);

    // Select the input
    coinControl.Select(outpoint);

    BOOST_CHECK(coinControl.HasSelected());
    BOOST_CHECK(coinControl.IsSelected(outpoint));
    BOOST_CHECK_EQUAL(coinControl.ListSelected().size(), 1);
    BOOST_CHECK(coinControl.ListSelected()[0] == outpoint);
}

BOOST_AUTO_TEST_CASE(select_multiple_inputs) {
    wallet::CCoinControl coinControl;

    uint256 txid1, txid2;
    txid1.SetHex("1111111111111111111111111111111111111111111111111111111111111111");
    txid2.SetHex("2222222222222222222222222222222222222222222222222222222222222222");

    COutPoint outpoint1(txid1, 0);
    COutPoint outpoint2(txid1, 1);
    COutPoint outpoint3(txid2, 0);

    coinControl.Select(outpoint1);
    coinControl.Select(outpoint2);
    coinControl.Select(outpoint3);

    BOOST_CHECK(coinControl.HasSelected());
    BOOST_CHECK(coinControl.IsSelected(outpoint1));
    BOOST_CHECK(coinControl.IsSelected(outpoint2));
    BOOST_CHECK(coinControl.IsSelected(outpoint3));
    BOOST_CHECK_EQUAL(coinControl.ListSelected().size(), 3);
}

BOOST_AUTO_TEST_CASE(unselect_input) {
    wallet::CCoinControl coinControl;

    uint256 txid;
    txid.SetHex("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    COutPoint outpoint(txid, 0);

    coinControl.Select(outpoint);
    BOOST_CHECK(coinControl.IsSelected(outpoint));

    coinControl.UnSelect(outpoint);
    BOOST_CHECK(!coinControl.IsSelected(outpoint));
    BOOST_CHECK(!coinControl.HasSelected());
}

BOOST_AUTO_TEST_CASE(unselect_all_inputs) {
    wallet::CCoinControl coinControl;

    uint256 txid1, txid2;
    txid1.SetHex("1111111111111111111111111111111111111111111111111111111111111111");
    txid2.SetHex("2222222222222222222222222222222222222222222222222222222222222222");

    coinControl.Select(COutPoint(txid1, 0));
    coinControl.Select(COutPoint(txid1, 1));
    coinControl.Select(COutPoint(txid2, 0));

    BOOST_CHECK_EQUAL(coinControl.ListSelected().size(), 3);

    coinControl.UnSelectAll();

    BOOST_CHECK(!coinControl.HasSelected());
    BOOST_CHECK(coinControl.ListSelected().empty());
}

BOOST_AUTO_TEST_CASE(is_selected_returns_false_for_unselected) {
    wallet::CCoinControl coinControl;

    uint256 txid;
    txid.SetHex("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    COutPoint outpoint(txid, 0);

    BOOST_CHECK(!coinControl.IsSelected(outpoint));
}

BOOST_AUTO_TEST_CASE(select_same_input_twice) {
    wallet::CCoinControl coinControl;

    uint256 txid;
    txid.SetHex("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    COutPoint outpoint(txid, 0);

    coinControl.Select(outpoint);
    coinControl.Select(outpoint);  // Select again

    BOOST_CHECK(coinControl.IsSelected(outpoint));
    BOOST_CHECK_EQUAL(coinControl.ListSelected().size(), 1);
}

BOOST_AUTO_TEST_SUITE_END() // coincontrol_selection_tests

// ============================================================================
// Selection Order Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(coincontrol_order_tests)

BOOST_AUTO_TEST_CASE(selection_order_tracking) {
    wallet::CCoinControl coinControl;

    uint256 txid1, txid2, txid3;
    txid1.SetHex("1111111111111111111111111111111111111111111111111111111111111111");
    txid2.SetHex("2222222222222222222222222222222222222222222222222222222222222222");
    txid3.SetHex("3333333333333333333333333333333333333333333333333333333333333333");

    COutPoint outpoint1(txid1, 0);
    COutPoint outpoint2(txid2, 0);
    COutPoint outpoint3(txid3, 0);

    coinControl.Select(outpoint1);
    coinControl.Select(outpoint2);
    coinControl.Select(outpoint3);

    BOOST_CHECK(coinControl.HasSelectedOrder());

    // Check positions are assigned in order
    BOOST_CHECK_EQUAL(coinControl.GetSelectionPos(outpoint1).value(), 0);
    BOOST_CHECK_EQUAL(coinControl.GetSelectionPos(outpoint2).value(), 1);
    BOOST_CHECK_EQUAL(coinControl.GetSelectionPos(outpoint3).value(), 2);
}

BOOST_AUTO_TEST_CASE(selection_position_not_found) {
    wallet::CCoinControl coinControl;

    uint256 txid;
    txid.SetHex("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    COutPoint outpoint(txid, 0);

    BOOST_CHECK(!coinControl.GetSelectionPos(outpoint).has_value());
}

BOOST_AUTO_TEST_SUITE_END() // coincontrol_order_tests

// ============================================================================
// External Input Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(coincontrol_external_tests)

BOOST_AUTO_TEST_CASE(external_input_with_txout) {
    wallet::CCoinControl coinControl;

    uint256 txid;
    txid.SetHex("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    COutPoint outpoint(txid, 0);

    // Create a test CTxOut
    CTxOut txout(10000, std::vector<uint8_t>{0x76, 0xa9, 0x14});  // P2PKH prefix

    // Select with external output
    auto& preselected = coinControl.Select(outpoint);
    preselected.SetTxOut(txout);

    BOOST_CHECK(coinControl.IsSelected(outpoint));
    BOOST_CHECK(coinControl.IsExternalSelected(outpoint));

    auto retrievedTxOut = coinControl.GetExternalOutput(outpoint);
    BOOST_CHECK(retrievedTxOut.has_value());
    BOOST_CHECK_EQUAL(retrievedTxOut->nValue, 10000);
}

BOOST_AUTO_TEST_CASE(non_external_input) {
    wallet::CCoinControl coinControl;

    uint256 txid;
    txid.SetHex("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    COutPoint outpoint(txid, 0);

    coinControl.Select(outpoint);

    BOOST_CHECK(coinControl.IsSelected(outpoint));
    BOOST_CHECK(!coinControl.IsExternalSelected(outpoint));
    BOOST_CHECK(!coinControl.GetExternalOutput(outpoint).has_value());
}

BOOST_AUTO_TEST_CASE(get_external_output_not_selected) {
    wallet::CCoinControl coinControl;

    uint256 txid;
    txid.SetHex("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    COutPoint outpoint(txid, 0);

    BOOST_CHECK(!coinControl.GetExternalOutput(outpoint).has_value());
}

BOOST_AUTO_TEST_SUITE_END() // coincontrol_external_tests

// ============================================================================
// Input Weight Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(coincontrol_weight_tests)

BOOST_AUTO_TEST_CASE(set_and_get_input_weight) {
    wallet::CCoinControl coinControl;

    uint256 txid;
    txid.SetHex("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    COutPoint outpoint(txid, 0);

    // Setting weight also selects the input
    coinControl.SetInputWeight(outpoint, 200);

    BOOST_CHECK(coinControl.IsSelected(outpoint));

    auto weight = coinControl.GetInputWeight(outpoint);
    BOOST_CHECK(weight.has_value());
    BOOST_CHECK_EQUAL(weight.value(), 200);
}

BOOST_AUTO_TEST_CASE(get_input_weight_not_selected) {
    wallet::CCoinControl coinControl;

    uint256 txid;
    txid.SetHex("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    COutPoint outpoint(txid, 0);

    BOOST_CHECK(!coinControl.GetInputWeight(outpoint).has_value());
}

BOOST_AUTO_TEST_CASE(input_weight_on_preselected) {
    wallet::CCoinControl coinControl;

    uint256 txid;
    txid.SetHex("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    COutPoint outpoint(txid, 0);

    auto& preselected = coinControl.Select(outpoint);
    preselected.SetInputWeight(150);

    auto weight = coinControl.GetInputWeight(outpoint);
    BOOST_CHECK(weight.has_value());
    BOOST_CHECK_EQUAL(weight.value(), 150);
}

BOOST_AUTO_TEST_SUITE_END() // coincontrol_weight_tests

// ============================================================================
// Sequence Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(coincontrol_sequence_tests)

BOOST_AUTO_TEST_CASE(set_and_get_sequence) {
    wallet::CCoinControl coinControl;

    uint256 txid;
    txid.SetHex("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    COutPoint outpoint(txid, 0);

    auto& preselected = coinControl.Select(outpoint);
    preselected.SetSequence(0xFFFFFFFE);  // RBF enabled

    auto seq = coinControl.GetSequence(outpoint);
    BOOST_CHECK(seq.has_value());
    BOOST_CHECK_EQUAL(seq.value(), 0xFFFFFFFE);
}

BOOST_AUTO_TEST_CASE(get_sequence_not_set) {
    wallet::CCoinControl coinControl;

    uint256 txid;
    txid.SetHex("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    COutPoint outpoint(txid, 0);

    coinControl.Select(outpoint);

    auto seq = coinControl.GetSequence(outpoint);
    BOOST_CHECK(!seq.has_value());
}

BOOST_AUTO_TEST_CASE(get_sequence_not_selected) {
    wallet::CCoinControl coinControl;

    uint256 txid;
    txid.SetHex("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    COutPoint outpoint(txid, 0);

    BOOST_CHECK(!coinControl.GetSequence(outpoint).has_value());
}

BOOST_AUTO_TEST_SUITE_END() // coincontrol_sequence_tests

// ============================================================================
// PreselectedInput Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(preselected_input_tests)

BOOST_AUTO_TEST_CASE(preselected_input_default_state) {
    wallet::PreselectedInput input;

    BOOST_CHECK(!input.HasTxOut());
    BOOST_CHECK(!input.GetInputWeight().has_value());
    BOOST_CHECK(!input.GetSequence().has_value());
    BOOST_CHECK(!input.GetPosition().has_value());
}

BOOST_AUTO_TEST_CASE(preselected_input_set_txout) {
    wallet::PreselectedInput input;

    CTxOut txout(50000, std::vector<uint8_t>{0x00, 0x14});
    input.SetTxOut(txout);

    BOOST_CHECK(input.HasTxOut());
    BOOST_CHECK_EQUAL(input.GetTxOut().nValue, 50000);
}

BOOST_AUTO_TEST_CASE(preselected_input_set_weight) {
    wallet::PreselectedInput input;

    input.SetInputWeight(300);

    auto weight = input.GetInputWeight();
    BOOST_CHECK(weight.has_value());
    BOOST_CHECK_EQUAL(weight.value(), 300);
}

BOOST_AUTO_TEST_CASE(preselected_input_set_sequence) {
    wallet::PreselectedInput input;

    input.SetSequence(CTxIn::SEQUENCE_FINAL);

    auto seq = input.GetSequence();
    BOOST_CHECK(seq.has_value());
    BOOST_CHECK_EQUAL(seq.value(), CTxIn::SEQUENCE_FINAL);
}

BOOST_AUTO_TEST_CASE(preselected_input_set_position) {
    wallet::PreselectedInput input;

    input.SetPosition(5);

    auto pos = input.GetPosition();
    BOOST_CHECK(pos.has_value());
    BOOST_CHECK_EQUAL(pos.value(), 5);
}

BOOST_AUTO_TEST_SUITE_END() // preselected_input_tests

// ============================================================================
// Fee Rate Override Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(coincontrol_feerate_tests)

BOOST_AUTO_TEST_CASE(set_custom_feerate) {
    wallet::CCoinControl coinControl;

    // Set custom fee rate
    coinControl.m_feerate = CFeeRate(1000);  // 1000 base units per kvB
    coinControl.fOverrideFeeRate = true;

    BOOST_CHECK(coinControl.m_feerate.has_value());
    BOOST_CHECK_EQUAL(coinControl.m_feerate->GetFeePerK(), 1000);
    BOOST_CHECK(coinControl.fOverrideFeeRate);
}

BOOST_AUTO_TEST_CASE(set_confirmation_target) {
    wallet::CCoinControl coinControl;

    coinControl.m_confirm_target = 6;

    BOOST_CHECK(coinControl.m_confirm_target.has_value());
    BOOST_CHECK_EQUAL(coinControl.m_confirm_target.value(), 6);
}

BOOST_AUTO_TEST_CASE(set_fee_mode) {
    wallet::CCoinControl coinControl;

    coinControl.m_fee_mode = wallet::FeeEstimateMode::CONSERVATIVE;

    BOOST_CHECK_EQUAL(static_cast<int>(coinControl.m_fee_mode),
                      static_cast<int>(wallet::FeeEstimateMode::CONSERVATIVE));
}

BOOST_AUTO_TEST_SUITE_END() // coincontrol_feerate_tests

// ============================================================================
// RBF Signaling Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(coincontrol_rbf_tests)

BOOST_AUTO_TEST_CASE(enable_rbf_signaling) {
    wallet::CCoinControl coinControl;

    coinControl.m_signal_bip125_rbf = true;

    BOOST_CHECK(coinControl.m_signal_bip125_rbf.has_value());
    BOOST_CHECK(coinControl.m_signal_bip125_rbf.value());
}

BOOST_AUTO_TEST_CASE(disable_rbf_signaling) {
    wallet::CCoinControl coinControl;

    coinControl.m_signal_bip125_rbf = false;

    BOOST_CHECK(coinControl.m_signal_bip125_rbf.has_value());
    BOOST_CHECK(!coinControl.m_signal_bip125_rbf.value());
}

BOOST_AUTO_TEST_SUITE_END() // coincontrol_rbf_tests

// ============================================================================
// Depth Filter Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(coincontrol_depth_tests)

BOOST_AUTO_TEST_CASE(set_min_depth) {
    wallet::CCoinControl coinControl;

    coinControl.m_min_depth = 6;

    BOOST_CHECK_EQUAL(coinControl.m_min_depth, 6);
}

BOOST_AUTO_TEST_CASE(set_max_depth) {
    wallet::CCoinControl coinControl;

    coinControl.m_max_depth = 100;

    BOOST_CHECK_EQUAL(coinControl.m_max_depth, 100);
}

BOOST_AUTO_TEST_CASE(set_depth_range) {
    wallet::CCoinControl coinControl;

    coinControl.m_min_depth = 1;
    coinControl.m_max_depth = 10;

    BOOST_CHECK_EQUAL(coinControl.m_min_depth, 1);
    BOOST_CHECK_EQUAL(coinControl.m_max_depth, 10);
}

BOOST_AUTO_TEST_SUITE_END() // coincontrol_depth_tests

// ============================================================================
// Change Address Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(coincontrol_change_tests)

BOOST_AUTO_TEST_CASE(set_change_destination) {
    wallet::CCoinControl coinControl;

    // Create a test key ID for change address
    uint160 keyIdData;
    keyIdData.SetHex("0123456789abcdef0123456789abcdef01234567");
    wallet::CKeyID changeAddr(keyIdData);

    coinControl.destChange = changeAddr;

    BOOST_CHECK(wallet::IsValidDestination(coinControl.destChange));
}

BOOST_AUTO_TEST_CASE(set_change_type) {
    wallet::CCoinControl coinControl;

    coinControl.m_change_type = wallet::OutputType::LEGACY;

    BOOST_CHECK(coinControl.m_change_type.has_value());
    BOOST_CHECK_EQUAL(static_cast<int>(coinControl.m_change_type.value()),
                      static_cast<int>(wallet::OutputType::LEGACY));
}

BOOST_AUTO_TEST_SUITE_END() // coincontrol_change_tests

// ============================================================================
// Address Reuse Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(coincontrol_reuse_tests)

BOOST_AUTO_TEST_CASE(enable_avoid_address_reuse) {
    wallet::CCoinControl coinControl;

    coinControl.m_avoid_address_reuse = true;

    BOOST_CHECK(coinControl.m_avoid_address_reuse);
}

BOOST_AUTO_TEST_CASE(enable_avoid_partial_spends) {
    wallet::CCoinControl coinControl;

    coinControl.m_avoid_partial_spends = true;

    BOOST_CHECK(coinControl.m_avoid_partial_spends);
}

BOOST_AUTO_TEST_SUITE_END() // coincontrol_reuse_tests

// ============================================================================
// Include Unsafe Inputs Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(coincontrol_unsafe_tests)

BOOST_AUTO_TEST_CASE(include_unsafe_inputs) {
    wallet::CCoinControl coinControl;

    coinControl.m_include_unsafe_inputs = true;

    BOOST_CHECK(coinControl.m_include_unsafe_inputs);
}

BOOST_AUTO_TEST_CASE(allow_other_inputs) {
    wallet::CCoinControl coinControl;

    coinControl.m_allow_other_inputs = false;

    BOOST_CHECK(!coinControl.m_allow_other_inputs);
}

BOOST_AUTO_TEST_CASE(add_inputs_control) {
    wallet::CCoinControl coinControl;

    coinControl.m_add_inputs = false;

    BOOST_CHECK(!coinControl.m_add_inputs);
}

BOOST_AUTO_TEST_SUITE_END() // coincontrol_unsafe_tests

// ============================================================================
// Transaction Properties Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(coincontrol_tx_properties_tests)

BOOST_AUTO_TEST_CASE(set_locktime) {
    wallet::CCoinControl coinControl;

    coinControl.m_locktime = 500000;

    BOOST_CHECK(coinControl.m_locktime.has_value());
    BOOST_CHECK_EQUAL(coinControl.m_locktime.value(), 500000);
}

BOOST_AUTO_TEST_CASE(set_version) {
    wallet::CCoinControl coinControl;

    coinControl.m_version = 2;

    BOOST_CHECK_EQUAL(coinControl.m_version, 2);
}

BOOST_AUTO_TEST_CASE(set_max_tx_weight) {
    wallet::CCoinControl coinControl;

    coinControl.m_max_tx_weight = 400000;  // 100 kvB

    BOOST_CHECK(coinControl.m_max_tx_weight.has_value());
    BOOST_CHECK_EQUAL(coinControl.m_max_tx_weight.value(), 400000);
}

BOOST_AUTO_TEST_SUITE_END() // coincontrol_tx_properties_tests

BOOST_AUTO_TEST_SUITE_END() // coincontrol_tests
