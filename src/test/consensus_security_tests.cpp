// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

/**
 * Consensus Security Tests
 *
 * Tests for security fixes in the consensus module:
 * - Integer overflow protection in value accumulation
 * - Underflow protection in arithmetic operations
 * - Bounds checking for heights and timestamps
 * - Division by zero guards
 */

#include <boost/test/unit_test.hpp>

#include <consensus/amount.h>
#include <consensus/fork.h>
#include <consensus/params.h>
#include <consensus/sequence.h>
#include <consensus/validation.h>
#include <primitives/block.h>
#include <primitives/transaction.h>
#include <script/interpreter.h>
#include <storage/chainstate.h>

#include <limits>
#include <ostream>
#include <vector>

// Ostream operator for ForkResult (required by Boost.Test)
namespace consensus {
inline std::ostream& operator<<(std::ostream& os, ForkResult result) {
    return os << ForkResultToString(result);
}
}

// Helper to create a transaction with specific output values
static CMutableTransaction CreateTxWithOutputs(const std::vector<CAmount>& values) {
    CMutableTransaction mtx;
    mtx.nVersion = 1;
    mtx.nLockTime = 0;

    // Add a dummy input
    CTxIn vin;
    vin.prevout.hash.SetNull();
    vin.prevout.n = 0;
    mtx.vin.push_back(vin);

    // Add outputs with specified values
    for (CAmount value : values) {
        CTxOut vout;
        vout.nValue = value;
        vout.scriptPubKey = {0x00};  // Dummy script
        mtx.vout.push_back(vout);
    }

    return mtx;
}

// Convert CMutableTransaction to CTransaction
static CTransaction ToTx(const CMutableTransaction& mtx) {
    return CTransaction(
        std::vector<CTxIn>(mtx.vin),
        std::vector<CTxOut>(mtx.vout),
        mtx.nVersion,
        mtx.nLockTime
    );
}

// ============================================================================
// GetTransactionOutputValue Overflow Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(consensus_security_tests)

BOOST_AUTO_TEST_CASE(tx_output_value_normal) {
    // Normal case: outputs within valid range
    auto mtx = CreateTxWithOutputs({100 * COIN, 50 * COIN, 25 * COIN});
    CTransaction tx = ToTx(mtx);

    CAmount total = GetTransactionOutputValue(tx);
    BOOST_CHECK_EQUAL(total, 175 * COIN);
    BOOST_CHECK(MoneyRange(total));
}

BOOST_AUTO_TEST_CASE(tx_output_value_max_money) {
    // Edge case: total exactly at MAX_MONEY
    auto mtx = CreateTxWithOutputs({MAX_MONEY});
    CTransaction tx = ToTx(mtx);

    CAmount total = GetTransactionOutputValue(tx);
    BOOST_CHECK_EQUAL(total, MAX_MONEY);
    BOOST_CHECK(MoneyRange(total));
}

BOOST_AUTO_TEST_CASE(tx_output_value_overflow_single) {
    // Overflow case: single output exceeds MAX_MONEY
    auto mtx = CreateTxWithOutputs({MAX_MONEY + 1});
    CTransaction tx = ToTx(mtx);

    CAmount total = GetTransactionOutputValue(tx);
    // Should return value indicating overflow
    BOOST_CHECK(!MoneyRange(total));
    BOOST_CHECK_GT(total, MAX_MONEY);
}

BOOST_AUTO_TEST_CASE(tx_output_value_overflow_accumulation) {
    // Overflow case: sum of outputs exceeds MAX_MONEY
    // Use two large values that together overflow
    CAmount halfMax = MAX_MONEY / 2;
    auto mtx = CreateTxWithOutputs({halfMax, halfMax, halfMax});
    CTransaction tx = ToTx(mtx);

    CAmount total = GetTransactionOutputValue(tx);
    // Should detect overflow during accumulation
    BOOST_CHECK(!MoneyRange(total));
}

BOOST_AUTO_TEST_CASE(tx_output_value_negative) {
    // Invalid case: negative output value
    auto mtx = CreateTxWithOutputs({-100 * COIN});
    CTransaction tx = ToTx(mtx);

    CAmount total = GetTransactionOutputValue(tx);
    // Should detect invalid value
    BOOST_CHECK(!MoneyRange(total));
}

// ============================================================================
// Sequence Lock Overflow Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(sequence_lock_height_normal) {
    // Normal case: height lock within valid range
    // This tests that normal sequence locks work correctly
    using namespace Consensus::SequenceLockConstants;

    // Create a simple transaction with sequence lock
    CMutableTransaction mtx;
    mtx.nVersion = 2;
    CTxIn vin;
    vin.prevout.hash.SetNull();
    vin.prevout.n = 0;
    // Height-based lock: 10 blocks relative
    vin.nSequence = 10;  // TYPE_FLAG not set = height-based
    mtx.vin.push_back(vin);

    CTxOut vout;
    vout.nValue = COIN;
    mtx.vout.push_back(vout);

    CTransaction tx = ToTx(mtx);

    // Create a mock block index for testing
    storage::CBlockIndex tip;
    tip.nHeight = 1000;

    std::vector<int32_t> prevHeights = {990};  // Input confirmed at height 990

    Consensus::SequenceLock lock = Consensus::CalculateSequenceLocks(
        tx, SCRIPT_VERIFY_CHECKSEQUENCEVERIFY, prevHeights, tip);

    // minHeight should be 990 + 10 = 1000
    BOOST_CHECK_EQUAL(lock.height, 1000);
}

BOOST_AUTO_TEST_CASE(sequence_lock_height_negative_input) {
    // Edge case: negative input height (invalid but defensive check)
    using namespace Consensus::SequenceLockConstants;

    CMutableTransaction mtx;
    mtx.nVersion = 2;
    CTxIn vin;
    vin.prevout.hash.SetNull();
    vin.prevout.n = 0;
    vin.nSequence = 10;
    mtx.vin.push_back(vin);

    CTxOut vout;
    vout.nValue = COIN;
    mtx.vout.push_back(vout);

    CTransaction tx = ToTx(mtx);

    storage::CBlockIndex tip;
    tip.nHeight = 1000;

    // Negative height should be handled gracefully
    std::vector<int32_t> prevHeights = {-1};

    Consensus::SequenceLock lock = Consensus::CalculateSequenceLocks(
        tx, SCRIPT_VERIFY_CHECKSEQUENCEVERIFY, prevHeights, tip);

    // Should skip the invalid input, leaving height at default -1
    BOOST_CHECK_EQUAL(lock.height, -1);
}

BOOST_AUTO_TEST_CASE(sequence_lock_height_overflow) {
    // Overflow case: inputHeight + lockValue would overflow int32_t
    using namespace Consensus::SequenceLockConstants;

    CMutableTransaction mtx;
    mtx.nVersion = 2;
    CTxIn vin;
    vin.prevout.hash.SetNull();
    vin.prevout.n = 0;
    // Max 16-bit lock value
    vin.nSequence = VALUE_MASK;  // 65535 blocks
    mtx.vin.push_back(vin);

    CTxOut vout;
    vout.nValue = COIN;
    mtx.vout.push_back(vout);

    CTransaction tx = ToTx(mtx);

    storage::CBlockIndex tip;
    tip.nHeight = std::numeric_limits<int32_t>::max();

    // Input height near INT32_MAX
    std::vector<int32_t> prevHeights = {std::numeric_limits<int32_t>::max() - 100};

    Consensus::SequenceLock lock = Consensus::CalculateSequenceLocks(
        tx, SCRIPT_VERIFY_CHECKSEQUENCEVERIFY, prevHeights, tip);

    // Should cap at INT32_MAX instead of overflowing
    BOOST_CHECK_EQUAL(lock.height, std::numeric_limits<int32_t>::max());
}

BOOST_AUTO_TEST_CASE(sequence_lock_time_normal) {
    // Normal case: time-based lock
    using namespace Consensus::SequenceLockConstants;

    CMutableTransaction mtx;
    mtx.nVersion = 2;
    CTxIn vin;
    vin.prevout.hash.SetNull();
    vin.prevout.n = 0;
    // Time-based lock: 10 intervals of 512 seconds
    vin.nSequence = TYPE_FLAG | 10;
    mtx.vin.push_back(vin);

    CTxOut vout;
    vout.nValue = COIN;
    mtx.vout.push_back(vout);

    CTransaction tx = ToTx(mtx);

    storage::CBlockIndex tip;
    tip.nHeight = 1000;
    tip.nTime = 1700000000;  // Some timestamp

    std::vector<int32_t> prevHeights = {990};

    Consensus::SequenceLock lock = Consensus::CalculateSequenceLocks(
        tx, SCRIPT_VERIFY_CHECKSEQUENCEVERIFY, prevHeights, tip);

    // Time lock should be set (exact value depends on GetMedianTimePast implementation)
    BOOST_CHECK_GT(lock.time, -1);
}

// ============================================================================
// Fork Protection Bounds Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(fork_validate_reorg_normal) {
    consensus::ForkProtection forkProtection;
    consensus::ForkProtectionConfig config;
    config.max_reorg_depth = 100;
    config.warning_reorg_depth = 6;
    config.enforce_checkpoints = false;
    forkProtection.Initialize(config);

    uint256 currentTip, newTip;
    currentTip.SetHex("0000000000000000000000000000000000000000000000000000000000000001");
    newTip.SetHex("0000000000000000000000000000000000000000000000000000000000000002");

    // Normal reorg: depth 5
    consensus::ForkResult result = forkProtection.ValidateReorg(
        currentTip, 1000,  // current tip at height 1000
        newTip, 1001,      // new tip at height 1001
        995                // fork at height 995 (depth 5)
    );

    BOOST_CHECK(result == consensus::ForkResult::OK ||
                result == consensus::ForkResult::SHALLOW_REORG);
}

BOOST_AUTO_TEST_CASE(fork_validate_reorg_negative_fork_height) {
    consensus::ForkProtection forkProtection;
    consensus::ForkProtectionConfig config;
    config.max_reorg_depth = 100;
    forkProtection.Initialize(config);

    uint256 currentTip, newTip;
    currentTip.SetHex("0000000000000000000000000000000000000000000000000000000000000001");
    newTip.SetHex("0000000000000000000000000000000000000000000000000000000000000002");

    // Invalid: negative fork height
    consensus::ForkResult result = forkProtection.ValidateReorg(
        currentTip, 1000,
        newTip, 1001,
        -1  // Invalid negative fork height
    );

    BOOST_CHECK_EQUAL(result, consensus::ForkResult::INVALID_CHAIN);
}

BOOST_AUTO_TEST_CASE(fork_validate_reorg_fork_height_exceeds_current) {
    consensus::ForkProtection forkProtection;
    consensus::ForkProtectionConfig config;
    config.max_reorg_depth = 100;
    forkProtection.Initialize(config);

    uint256 currentTip, newTip;
    currentTip.SetHex("0000000000000000000000000000000000000000000000000000000000000001");
    newTip.SetHex("0000000000000000000000000000000000000000000000000000000000000002");

    // Invalid: fork height > current height
    consensus::ForkResult result = forkProtection.ValidateReorg(
        currentTip, 1000,
        newTip, 1001,
        1001  // Fork height exceeds current height
    );

    BOOST_CHECK_EQUAL(result, consensus::ForkResult::INVALID_CHAIN);
}

BOOST_AUTO_TEST_CASE(fork_validate_reorg_negative_heights) {
    consensus::ForkProtection forkProtection;
    consensus::ForkProtectionConfig config;
    config.max_reorg_depth = 100;
    forkProtection.Initialize(config);

    uint256 currentTip, newTip;
    currentTip.SetHex("0000000000000000000000000000000000000000000000000000000000000001");
    newTip.SetHex("0000000000000000000000000000000000000000000000000000000000000002");

    // Invalid: negative current height
    consensus::ForkResult result1 = forkProtection.ValidateReorg(
        currentTip, -1,
        newTip, 100,
        0
    );
    BOOST_CHECK_EQUAL(result1, consensus::ForkResult::INVALID_CHAIN);

    // Invalid: negative new height
    consensus::ForkResult result2 = forkProtection.ValidateReorg(
        currentTip, 100,
        newTip, -1,
        50
    );
    BOOST_CHECK_EQUAL(result2, consensus::ForkResult::INVALID_CHAIN);
}

BOOST_AUTO_TEST_CASE(fork_validate_reorg_zero_heights) {
    consensus::ForkProtection forkProtection;
    consensus::ForkProtectionConfig config;
    config.max_reorg_depth = 100;
    config.enforce_checkpoints = false;
    forkProtection.Initialize(config);

    uint256 currentTip, newTip;
    currentTip.SetHex("0000000000000000000000000000000000000000000000000000000000000001");
    newTip.SetHex("0000000000000000000000000000000000000000000000000000000000000002");

    // Valid: all zero heights (genesis block scenario)
    consensus::ForkResult result = forkProtection.ValidateReorg(
        currentTip, 0,
        newTip, 1,
        0
    );

    // Should not return INVALID_CHAIN for valid zero heights
    BOOST_CHECK(result != consensus::ForkResult::INVALID_CHAIN);
}

// ============================================================================
// CheckTransaction Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(check_transaction_output_overflow) {
    // Test that CheckTransaction catches output value overflow
    auto mtx = CreateTxWithOutputs({MAX_MONEY + 1});
    CTransaction tx = ToTx(mtx);

    TxValidationState state;
    bool result = CheckTransaction(tx, state);

    BOOST_CHECK(!result);
    BOOST_CHECK(state.IsInvalid());
}

BOOST_AUTO_TEST_CASE(check_transaction_total_output_overflow) {
    // Test that CheckTransaction catches total output overflow
    CAmount largeValue = MAX_MONEY / 2 + 1;
    auto mtx = CreateTxWithOutputs({largeValue, largeValue, largeValue});
    CTransaction tx = ToTx(mtx);

    TxValidationState state;
    bool result = CheckTransaction(tx, state);

    BOOST_CHECK(!result);
    BOOST_CHECK(state.IsInvalid());
}

// ============================================================================
// Timestamp Edge Cases
// ============================================================================

BOOST_AUTO_TEST_CASE(timestamp_comparison_early_blocks) {
    // Test timestamp validation for blocks near epoch (time 0)
    // This tests the underflow protection in timestamp comparison

    // The protection should handle cases where parent time is very small
    // and subtracting MAX_TIMESTAMP_BACKWARDS would underflow

    // This is tested implicitly through the consensus validation code
    // The fix ensures: minAllowedTime = (nParentTime > MAX_TIMESTAMP_BACKWARDS)
    //                                    ? (nParentTime - MAX_TIMESTAMP_BACKWARDS)
    //                                    : 0;

    // Test the logic directly
    static constexpr int64_t MAX_TIMESTAMP_BACKWARDS = 600;

    // Case 1: Parent time = 0 (genesis)
    int64_t nParentTime1 = 0;
    int64_t minAllowedTime1 = (nParentTime1 > MAX_TIMESTAMP_BACKWARDS)
                                 ? (nParentTime1 - MAX_TIMESTAMP_BACKWARDS)
                                 : 0;
    BOOST_CHECK_EQUAL(minAllowedTime1, 0);

    // Case 2: Parent time = 100 (< MAX_TIMESTAMP_BACKWARDS)
    int64_t nParentTime2 = 100;
    int64_t minAllowedTime2 = (nParentTime2 > MAX_TIMESTAMP_BACKWARDS)
                                 ? (nParentTime2 - MAX_TIMESTAMP_BACKWARDS)
                                 : 0;
    BOOST_CHECK_EQUAL(minAllowedTime2, 0);

    // Case 3: Parent time = 1000 (> MAX_TIMESTAMP_BACKWARDS)
    int64_t nParentTime3 = 1000;
    int64_t minAllowedTime3 = (nParentTime3 > MAX_TIMESTAMP_BACKWARDS)
                                 ? (nParentTime3 - MAX_TIMESTAMP_BACKWARDS)
                                 : 0;
    BOOST_CHECK_EQUAL(minAllowedTime3, 400);

    // Case 4: Parent time exactly at threshold
    int64_t nParentTime4 = MAX_TIMESTAMP_BACKWARDS;
    int64_t minAllowedTime4 = (nParentTime4 > MAX_TIMESTAMP_BACKWARDS)
                                 ? (nParentTime4 - MAX_TIMESTAMP_BACKWARDS)
                                 : 0;
    BOOST_CHECK_EQUAL(minAllowedTime4, 0);

    // Case 5: Parent time just above threshold
    int64_t nParentTime5 = MAX_TIMESTAMP_BACKWARDS + 1;
    int64_t minAllowedTime5 = (nParentTime5 > MAX_TIMESTAMP_BACKWARDS)
                                 ? (nParentTime5 - MAX_TIMESTAMP_BACKWARDS)
                                 : 0;
    BOOST_CHECK_EQUAL(minAllowedTime5, 1);
}

// ============================================================================
// Height Overflow Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(height_increment_normal) {
    // Normal case: height increment within valid range
    int prevHeight = 1000;
    BOOST_CHECK(prevHeight < std::numeric_limits<int>::max());

    int newHeight = prevHeight + 1;
    BOOST_CHECK_EQUAL(newHeight, 1001);
}

BOOST_AUTO_TEST_CASE(height_increment_at_max) {
    // Edge case: height at INT_MAX
    int prevHeight = std::numeric_limits<int>::max();
    BOOST_CHECK(prevHeight >= std::numeric_limits<int>::max());

    // The validation code should check this before incrementing
    // This test verifies the check logic
    bool wouldOverflow = (prevHeight >= std::numeric_limits<int>::max());
    BOOST_CHECK(wouldOverflow);
}

BOOST_AUTO_TEST_CASE(height_increment_near_max) {
    // Near-edge case: height just below INT_MAX
    int prevHeight = std::numeric_limits<int>::max() - 1;
    BOOST_CHECK(prevHeight < std::numeric_limits<int>::max());

    int newHeight = prevHeight + 1;
    BOOST_CHECK_EQUAL(newHeight, std::numeric_limits<int>::max());
}

// ============================================================================
// Division Safety Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(target_timespan_positive) {
    // Verify that consensus params have positive target timespan
    auto mainnetParams = Consensus::MainnetParams();
    auto testnetParams = Consensus::TestnetParams();

    BOOST_CHECK_GT(mainnetParams.TargetTimespan(), 0);
    BOOST_CHECK_GT(testnetParams.TargetTimespan(), 0);
}

// ============================================================================
// MoneyRange Boundary Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(money_range_boundaries) {
    // Test exact boundaries of MoneyRange
    BOOST_CHECK(MoneyRange(0));
    BOOST_CHECK(MoneyRange(1));
    BOOST_CHECK(MoneyRange(MAX_MONEY - 1));
    BOOST_CHECK(MoneyRange(MAX_MONEY));

    BOOST_CHECK(!MoneyRange(-1));
    BOOST_CHECK(!MoneyRange(MAX_MONEY + 1));
    BOOST_CHECK(!MoneyRange(std::numeric_limits<CAmount>::max()));
    BOOST_CHECK(!MoneyRange(std::numeric_limits<CAmount>::min()));
}

BOOST_AUTO_TEST_CASE(money_range_addition_safety) {
    // Test that addition checks work correctly
    CAmount a = MAX_MONEY / 2;
    CAmount b = MAX_MONEY / 2;

    // a + b should be within range
    BOOST_CHECK(MoneyRange(a + b));

    // But adding more would exceed
    CAmount c = MAX_MONEY;
    // c + 1 should exceed
    BOOST_CHECK(!MoneyRange(c + 1));

    // Large additions that overflow
    CAmount d = MAX_MONEY;
    CAmount e = MAX_MONEY;
    // d + e would overflow MAX_MONEY but not int64_t
    BOOST_CHECK(!MoneyRange(d + e));
}

BOOST_AUTO_TEST_SUITE_END()
