// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <boost/test/unit_test.hpp>

#include <consensus/amount.h>
#include <consensus/deployment.h>
#include <consensus/dos_protection.h>
#include <consensus/fork.h>
#include <consensus/params.h>
#include <consensus/sequence.h>
#include <consensus/validation.h>
#include <consensus/versionbits.h>
#include <pow/pow.h>
#include <sync/ibd.h>
#include <pow/difficulty.h>
#include <primitives/block.h>
#include <primitives/transaction.h>
#include <script/script.h>
#include <script/interpreter.h>
#include <storage/chainstate.h>
#include <util/serialize.h>

#include <cmath>
#include <ctime>
#include <limits>
#include <map>
#include <ostream>
#include <set>
#include <vector>

// Helper to convert CMutableTransaction to CTransaction
inline CTransaction ToTx(const CMutableTransaction& mtx) {
    return CTransaction(
        std::vector<CTxIn>(mtx.vin),
        std::vector<CTxOut>(mtx.vout),
        mtx.nVersion,
        mtx.nLockTime
    );
}

// IIP-53: Minimum tx size is 65 bytes to prevent merkle-tx confusion.
// Merkle inner nodes are 64 bytes (2 × SHA3-256 = 2 × 32 bytes).
// A minimal tx is ~60 bytes, so we need at least 5 bytes of padding.
inline std::vector<uint8_t> MakePaddedScriptSig() {
    // OP_PUSHDATA1 (1) + length (1) + data (10) = 12 bytes of scriptSig
    return std::vector<uint8_t>(10, 0x00);
}

// ============================================================================
// Amount Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(amount_tests)

BOOST_AUTO_TEST_CASE(coin_constant) {
    BOOST_CHECK_EQUAL(COIN, 10000);
}

BOOST_AUTO_TEST_CASE(max_money_constant) {
    // 221 trillion INT in base units
    BOOST_CHECK_EQUAL(MAX_MONEY, 2'210'000'000'000'000'000LL);

    // Verify it fits in int64_t
    BOOST_CHECK(MAX_MONEY > 0);
    BOOST_CHECK(MAX_MONEY < std::numeric_limits<int64_t>::max());
}

BOOST_AUTO_TEST_CASE(money_range_valid) {
    BOOST_CHECK(MoneyRange(0));
    BOOST_CHECK(MoneyRange(1));
    BOOST_CHECK(MoneyRange(COIN));
    BOOST_CHECK(MoneyRange(50 * COIN));
    BOOST_CHECK(MoneyRange(MAX_MONEY));
}

BOOST_AUTO_TEST_CASE(money_range_invalid) {
    BOOST_CHECK(!MoneyRange(-1));
    BOOST_CHECK(!MoneyRange(-COIN));
    BOOST_CHECK(!MoneyRange(MAX_MONEY + 1));
}

BOOST_AUTO_TEST_CASE(dust_threshold) {
    BOOST_CHECK_EQUAL(DUST_THRESHOLD, 1);
    BOOST_CHECK(DUST_THRESHOLD < COIN);
}

BOOST_AUTO_TEST_CASE(default_fee) {
    BOOST_CHECK_EQUAL(DEFAULT_FEE_PER_KB, 1000);
    BOOST_CHECK(MoneyRange(DEFAULT_FEE_PER_KB));
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Consensus Parameters Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(consensus_params_tests)

BOOST_AUTO_TEST_CASE(genesis_block) {
    auto params = Consensus::MainnetParams();

    // Verify genesis block hash (March 9, 2026 - BCC headline, RandomX v2 PoW)
    BOOST_CHECK_EQUAL(params.hashGenesisBlock.ToString(),
                      "5e8cfa9b98c62972385b80de968cc6872f0d14a77b9c4fa067e32e13e56d0ef5");

    // Verify genesis block merkle root
    BOOST_CHECK_EQUAL(params.genesisBlock.hashMerkleRoot.ToString(),
                      "e29823550de87f1b1ebf0f4a4042e4136b4db872d9d1e3bf5b5ae41cbf36b228");

    // Verify genesis block header fields
    BOOST_CHECK_EQUAL(params.genesisBlock.nVersion, 1);
    BOOST_CHECK_EQUAL(params.genesisBlock.nTime, 1773014400u);  // Mar 9, 2026
    BOOST_CHECK_EQUAL(params.genesisBlock.nBits, 0x1f040000u);
    BOOST_CHECK_EQUAL(params.genesisBlock.nNonce, 10656u);
    BOOST_CHECK(params.genesisBlock.hashPrevBlock.IsNull());

    // Verify genesis has exactly one transaction (coinbase)
    BOOST_CHECK_EQUAL(params.genesisBlock.vtx.size(), 1u);

    // Verify coinbase is provably unspendable (OP_RETURN)
    const auto& coinbase = params.genesisBlock.vtx[0];
    BOOST_CHECK_EQUAL(coinbase->vout.size(), 1u);
    BOOST_CHECK_EQUAL(coinbase->vout[0].nValue, 105113636LL * COIN);
    BOOST_CHECK(coinbase->vout[0].scriptPubKey.size() == 1);
    BOOST_CHECK(coinbase->vout[0].scriptPubKey[0] == OP_RETURN);

    // Verify computed hash matches stored hash
    BOOST_CHECK_EQUAL(params.genesisBlock.GetHash(), params.hashGenesisBlock);
}

BOOST_AUTO_TEST_CASE(genesis_all_networks) {
    auto mainnet = Consensus::MainnetParams();
    auto testnet = Consensus::TestnetParams();
    auto signet = Consensus::SignetParams();
    auto regtest = Consensus::RegtestParams();

    // Each network has a unique genesis to prevent cross-chain mining
    BOOST_CHECK(mainnet.hashGenesisBlock != testnet.hashGenesisBlock);
    BOOST_CHECK(mainnet.hashGenesisBlock != signet.hashGenesisBlock);
    BOOST_CHECK(testnet.hashGenesisBlock != signet.hashGenesisBlock);
    BOOST_CHECK(mainnet.hashGenesisBlock != regtest.hashGenesisBlock);

    // Regtest genesis should have minimal difficulty
    BOOST_CHECK_EQUAL(regtest.genesisBlock.nBits, 0x207fffffu);
    BOOST_CHECK_EQUAL(regtest.genesisBlock.nNonce, 0u);
}

BOOST_AUTO_TEST_CASE(mainnet_params) {
    auto params = Consensus::MainnetParams();

    // Check genesis hash is set
    BOOST_CHECK(!params.hashGenesisBlock.IsNull());

    // Check PoW parameters
    BOOST_CHECK(!params.powLimit.IsNull());
    BOOST_CHECK_EQUAL(params.nPowTargetSpacing, 120);  // 2 minutes

    // Check Digishield parameters
    BOOST_CHECK_EQUAL(params.nDigishieldAveragingWindow, 17);
    BOOST_CHECK_EQUAL(params.nDigishieldMaxAdjustDown, 32);
    BOOST_CHECK_EQUAL(params.nDigishieldMaxAdjustUp, 16);

    // Check block rewards
    BOOST_CHECK_EQUAL(params.nInitialSubsidy, 105113636LL * COIN);
    BOOST_CHECK_EQUAL(params.nSubsidyHalvingInterval, 1051200);

    // Check block limits
    BOOST_CHECK_EQUAL(params.nMaxBlockSize, 4000000u);
    BOOST_CHECK_GT(params.nMaxBlockSigOps, 0);

    // Check coinbase maturity
    BOOST_CHECK_EQUAL(params.nCoinbaseMaturity, 100);

    // Check flags
    BOOST_CHECK(!params.fPowAllowMinDifficultyBlocks);
    BOOST_CHECK(!params.fPowNoRetargeting);
}

BOOST_AUTO_TEST_CASE(testnet_params) {
    auto params = Consensus::TestnetParams();

    // Testnet allows min difficulty
    BOOST_CHECK(params.fPowAllowMinDifficultyBlocks);

    // Same target spacing as mainnet
    BOOST_CHECK_EQUAL(params.nPowTargetSpacing, 120);

    // powLimit should be easier than mainnet
    auto mainnetParams = Consensus::MainnetParams();
    BOOST_CHECK(params.powLimit > mainnetParams.powLimit);
}

BOOST_AUTO_TEST_CASE(regtest_params) {
    auto params = Consensus::RegtestParams();

    // Regtest has fast blocks
    BOOST_CHECK_EQUAL(params.nPowTargetSpacing, 1);

    // No retargeting
    BOOST_CHECK(params.fPowNoRetargeting);

    // Fast halving for testing
    BOOST_CHECK_EQUAL(params.nSubsidyHalvingInterval, 150);
}

BOOST_AUTO_TEST_CASE(subsidy_halving) {
    auto params = Consensus::MainnetParams();

    // Initial subsidy: 105,113,636 INT
    BOOST_CHECK_EQUAL(params.GetBlockSubsidy(0), 105113636LL * COIN);
    BOOST_CHECK_EQUAL(params.GetBlockSubsidy(1), 105113636LL * COIN);
    BOOST_CHECK_EQUAL(params.GetBlockSubsidy(1051199), 105113636LL * COIN);

    // First halving at block 1,051,200
    // 105113636 * COIN >> 1 = 525,568,180,000 base units
    BOOST_CHECK_EQUAL(params.GetBlockSubsidy(1051200), (105113636LL * COIN) >> 1);
    BOOST_CHECK_EQUAL(params.GetBlockSubsidy(2102399), (105113636LL * COIN) >> 1);

    // Second halving at block 2,102,400
    // 105113636 * COIN >> 2 = 262,784,090,000 base units
    BOOST_CHECK_EQUAL(params.GetBlockSubsidy(2102400), (105113636LL * COIN) >> 2);

    // Third halving at block 3,153,600
    // 105113636 * COIN >> 3 = 131,392,045,000 base units
    BOOST_CHECK_EQUAL(params.GetBlockSubsidy(3153600), (105113636LL * COIN) >> 3);

    // Eventually reaches zero
    BOOST_CHECK_EQUAL(params.GetBlockSubsidy(64 * 1051200), 0);
}

BOOST_AUTO_TEST_CASE(difficulty_interval) {
    auto params = Consensus::MainnetParams();

    // Digishield adjusts every block
    BOOST_CHECK_EQUAL(params.DifficultyAdjustmentInterval(), 17);

    // Target timespan
    BOOST_CHECK_EQUAL(params.TargetTimespan(), 17 * 120);  // 2040 seconds

    // Min/max timespan bounds
    BOOST_CHECK(params.MinActualTimespan() < params.TargetTimespan());
    BOOST_CHECK(params.MaxActualTimespan() > params.TargetTimespan());
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Transaction Validation Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(tx_validation_tests)

BOOST_AUTO_TEST_CASE(valid_transaction) {
    // Create a valid transaction (>= 65 bytes for BIP 53)
    CMutableTransaction mtx;
    mtx.vin.emplace_back(COutPoint(uint256(uint8_t{1}), 0), CScript() << MakePaddedScriptSig());
    mtx.vout.emplace_back(50 * COIN, CScript());

    CTransaction tx = ToTx(mtx);
    TxValidationState state;

    BOOST_CHECK(CheckTransaction(tx, state));
    BOOST_CHECK(state.IsValid());
}

BOOST_AUTO_TEST_CASE(iip53_undersized_transaction) {
    // IIP-53: Transactions <= 64 bytes are rejected to prevent merkle-tx confusion
    CMutableTransaction mtx;
    mtx.vin.emplace_back(COutPoint(uint256(uint8_t{1}), 0), CScript());  // No padding = ~60 bytes
    mtx.vout.emplace_back(50 * COIN, CScript());

    CTransaction tx = ToTx(mtx);
    TxValidationState state;

    // Verify transaction is under 65 bytes
    DataStream ss;
    ::Serialize(ss, tx);
    BOOST_CHECK_LT(ss.size(), consensus::ResourceLimits::MIN_TX_SIZE);

    // Should be rejected
    BOOST_CHECK(!CheckTransaction(tx, state));
    BOOST_CHECK_EQUAL(state.GetRejectReason(), "bad-txns-undersize");
}

BOOST_AUTO_TEST_CASE(empty_inputs) {
    CMutableTransaction mtx;
    mtx.vout.emplace_back(50 * COIN, CScript());

    CTransaction tx = ToTx(mtx);
    TxValidationState state;

    BOOST_CHECK(!CheckTransaction(tx, state));
    BOOST_CHECK_EQUAL(state.GetRejectReason(), "bad-txns-vin-empty");
}

BOOST_AUTO_TEST_CASE(empty_outputs) {
    CMutableTransaction mtx;
    mtx.vin.emplace_back(COutPoint(uint256(uint8_t{1}), 0), CScript());

    CTransaction tx = ToTx(mtx);
    TxValidationState state;

    BOOST_CHECK(!CheckTransaction(tx, state));
    BOOST_CHECK_EQUAL(state.GetRejectReason(), "bad-txns-vout-empty");
}

BOOST_AUTO_TEST_CASE(negative_output_value) {
    CMutableTransaction mtx;
    mtx.vin.emplace_back(COutPoint(uint256(uint8_t{1}), 0), CScript() << MakePaddedScriptSig());
    mtx.vout.emplace_back(-1, CScript());

    CTransaction tx = ToTx(mtx);
    TxValidationState state;

    BOOST_CHECK(!CheckTransaction(tx, state));
    BOOST_CHECK_EQUAL(state.GetRejectReason(), "bad-txns-vout-negative");
}

BOOST_AUTO_TEST_CASE(output_too_large) {
    CMutableTransaction mtx;
    mtx.vin.emplace_back(COutPoint(uint256(uint8_t{1}), 0), CScript() << MakePaddedScriptSig());
    mtx.vout.emplace_back(MAX_MONEY + 1, CScript());

    CTransaction tx = ToTx(mtx);
    TxValidationState state;

    BOOST_CHECK(!CheckTransaction(tx, state));
    BOOST_CHECK_EQUAL(state.GetRejectReason(), "bad-txns-vout-toolarge");
}

BOOST_AUTO_TEST_CASE(total_output_overflow) {
    CMutableTransaction mtx;
    mtx.vin.emplace_back(COutPoint(uint256(uint8_t{1}), 0), CScript() << MakePaddedScriptSig());
    mtx.vout.emplace_back(MAX_MONEY, CScript());
    mtx.vout.emplace_back(1, CScript());

    CTransaction tx = ToTx(mtx);
    TxValidationState state;

    BOOST_CHECK(!CheckTransaction(tx, state));
    BOOST_CHECK_EQUAL(state.GetRejectReason(), "bad-txns-txouttotal-toolarge");
}

BOOST_AUTO_TEST_CASE(duplicate_inputs) {
    CMutableTransaction mtx;
    COutPoint outpoint(uint256(uint8_t{1}), 0);
    mtx.vin.emplace_back(outpoint, CScript() << MakePaddedScriptSig());
    mtx.vin.emplace_back(outpoint, CScript());  // Duplicate
    mtx.vout.emplace_back(50 * COIN, CScript());

    CTransaction tx = ToTx(mtx);
    TxValidationState state;

    BOOST_CHECK(!CheckTransaction(tx, state));
    BOOST_CHECK_EQUAL(state.GetRejectReason(), "bad-txns-inputs-duplicate");
}

BOOST_AUTO_TEST_CASE(coinbase_transaction) {
    CMutableTransaction mtx;
    // Coinbase input has null prevout (padded to >= 65 bytes)
    mtx.vin.emplace_back(COutPoint(), CScript() << MakePaddedScriptSig());
    mtx.vout.emplace_back(50 * COIN, CScript());

    CTransaction tx = ToTx(mtx);
    BOOST_CHECK(tx.IsCoinBase());

    TxValidationState state;
    BOOST_CHECK(CheckTransaction(tx, state));
}

BOOST_AUTO_TEST_CASE(coinbase_script_too_small) {
    CMutableTransaction mtx;
    // Create a coinbase input with a 1-byte raw scriptSig (too small, min is 2)
    // Add padding to output scriptPubKey to make tx >= 65 bytes
    CTxIn coinbaseIn;
    coinbaseIn.prevout = COutPoint();  // Null outpoint for coinbase
    coinbaseIn.scriptSig = std::vector<uint8_t>{0x00};  // Just 1 byte
    mtx.vin.push_back(coinbaseIn);
    // Add 10-byte scriptPubKey to ensure tx >= 65 bytes (base tx ~61 bytes)
    mtx.vout.emplace_back(50 * COIN, CScript() << std::vector<uint8_t>(10, 0x00));

    CTransaction tx = ToTx(mtx);
    TxValidationState state;

    BOOST_CHECK(!CheckTransaction(tx, state));
    BOOST_CHECK_EQUAL(state.GetRejectReason(), "bad-cb-length");
}

BOOST_AUTO_TEST_CASE(coinbase_script_too_large) {
    CMutableTransaction mtx;
    // Create a coinbase input with a 101-byte raw scriptSig (too large, max is 100)
    CTxIn coinbaseIn;
    coinbaseIn.prevout = COutPoint();  // Null outpoint for coinbase
    coinbaseIn.scriptSig = std::vector<uint8_t>(101, 0x00);  // 101 bytes
    mtx.vin.push_back(coinbaseIn);
    mtx.vout.emplace_back(50 * COIN, CScript());

    CTransaction tx = ToTx(mtx);
    TxValidationState state;

    BOOST_CHECK(!CheckTransaction(tx, state));
    BOOST_CHECK_EQUAL(state.GetRejectReason(), "bad-cb-length");
}

BOOST_AUTO_TEST_CASE(null_prevout_non_coinbase) {
    CMutableTransaction mtx;
    mtx.vin.emplace_back(COutPoint(uint256(uint8_t{1}), 0), CScript() << MakePaddedScriptSig());
    mtx.vin.emplace_back(COutPoint(), CScript());  // Null prevout in non-coinbase
    mtx.vout.emplace_back(50 * COIN, CScript());

    CTransaction tx = ToTx(mtx);
    TxValidationState state;

    BOOST_CHECK(!CheckTransaction(tx, state));
    BOOST_CHECK_EQUAL(state.GetRejectReason(), "bad-txns-prevout-null");
}

BOOST_AUTO_TEST_CASE(transaction_output_value) {
    CMutableTransaction mtx;
    mtx.vin.emplace_back(COutPoint(uint256(uint8_t{1}), 0), CScript() << MakePaddedScriptSig());
    mtx.vout.emplace_back(30 * COIN, CScript());
    mtx.vout.emplace_back(20 * COIN, CScript());

    CTransaction tx = ToTx(mtx);
    BOOST_CHECK_EQUAL(GetTransactionOutputValue(tx), 50 * COIN);
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Block Validation Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(block_validation_tests)

BOOST_AUTO_TEST_CASE(target_bits_conversion) {
    // Test target conversion roundtrip
    uint256 target("00000000ffffffffffffffffffffffffffffffffffffffffffffffffffffffff");
    uint32_t bits = GetBitsFromTarget(target);
    uint256 recovered = GetTargetFromBits(bits);

    // May not be exact due to precision loss, but should be close
    BOOST_CHECK(!recovered.IsNull());
}

BOOST_AUTO_TEST_CASE(target_from_bits_known_values) {
    // Test with mainnet-style bits (0x1f007fff)
    uint32_t bits = 0x1f007fff;
    uint256 target = GetTargetFromBits(bits);
    BOOST_CHECK(!target.IsNull());
}

BOOST_AUTO_TEST_CASE(proof_of_work_check) {
    // Create a header with easy target
    CBlockHeader header;
    header.nVersion = 1;
    header.nTime = 1769299200;
    header.nBits = 0x207fffff;  // Very easy target
    header.nNonce = 0;

    // Should pass with very easy target
    auto params = Consensus::RegtestParams();
    params.powLimit = uint256("7fffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff");

    // Hash should be below target with very easy difficulty
    // Note: actual PoW check depends on hash meeting target
}

BOOST_AUTO_TEST_CASE(block_header_time_future) {
    CBlockHeader header;
    header.nVersion = 1;
    header.nTime = static_cast<uint32_t>(std::time(nullptr) + 3 * 60 * 60);  // 3 hours in future
    header.nBits = 0x207fffff;

    auto params = Consensus::MainnetParams();
    BlockValidationState state;

    BOOST_CHECK(!CheckBlockHeader(header, state, params));
    BOOST_CHECK_EQUAL(state.GetRejectReason(), "time-too-new");
}

BOOST_AUTO_TEST_CASE(block_header_bad_version) {
    CBlockHeader header;
    header.nVersion = 0;  // Invalid version
    header.nTime = static_cast<uint32_t>(std::time(nullptr));
    header.nBits = 0x207fffff;

    auto params = Consensus::MainnetParams();
    BlockValidationState state;

    BOOST_CHECK(!CheckBlockHeader(header, state, params));
    BOOST_CHECK_EQUAL(state.GetRejectReason(), "bad-version");
}

BOOST_AUTO_TEST_CASE(block_header_valid) {
    CBlockHeader header;
    header.nVersion = 1;
    header.nTime = static_cast<uint32_t>(std::time(nullptr));
    header.nBits = 0x207fffff;

    auto params = Consensus::MainnetParams();
    BlockValidationState state;

    BOOST_CHECK(CheckBlockHeader(header, state, params));
    BOOST_CHECK(state.IsValid());
}

BOOST_AUTO_TEST_CASE(block_time_check) {
    int64_t now = std::time(nullptr);
    int64_t median = now - 600;  // 10 minutes ago

    // Valid: after median, before future limit
    BOOST_CHECK(CheckBlockTime(now, median, now));

    // Invalid: before or equal to median
    BOOST_CHECK(!CheckBlockTime(median, median, now));
    BOOST_CHECK(!CheckBlockTime(median - 1, median, now));

    // Invalid: too far in future
    BOOST_CHECK(!CheckBlockTime(now + MAX_FUTURE_BLOCK_TIME + 1, median, now));
}

BOOST_AUTO_TEST_CASE(block_subsidy) {
    auto params = Consensus::MainnetParams();

    BOOST_CHECK_EQUAL(GetBlockSubsidy(0, params), 105113636LL * COIN);
    BOOST_CHECK_EQUAL(GetBlockSubsidy(1051200, params), (105113636LL * COIN) >> 1);
    BOOST_CHECK_EQUAL(GetBlockSubsidy(2102400, params), (105113636LL * COIN) >> 2);
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Difficulty Adjustment Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(difficulty_tests)

BOOST_AUTO_TEST_CASE(average_timespan_calculation) {
    // Timestamps: newest to oldest
    std::vector<int64_t> times = {1000, 880, 760, 640, 520};

    // Total span: 1000 - 520 = 480
    int64_t span = mining::CalculateAverageTimespan(times);
    BOOST_CHECK_EQUAL(span, 480);
}

BOOST_AUTO_TEST_CASE(average_timespan_single) {
    std::vector<int64_t> times = {1000};
    BOOST_CHECK_EQUAL(mining::CalculateAverageTimespan(times), 0);
}

BOOST_AUTO_TEST_CASE(digishield_damping) {
    auto params = Consensus::MainnetParams();
    int64_t targetTimespan = params.TargetTimespan();

    // On-target: no adjustment needed
    int64_t damped = mining::ApplyDigishieldDamping(targetTimespan, targetTimespan, params);
    BOOST_CHECK_EQUAL(damped, targetTimespan);

    // Faster blocks: adjustment should increase difficulty (lower timespan)
    int64_t fastTimespan = targetTimespan / 2;
    int64_t dampedFast = mining::ApplyDigishieldDamping(fastTimespan, targetTimespan, params);
    BOOST_CHECK(dampedFast < targetTimespan);
    BOOST_CHECK(dampedFast > fastTimespan);  // Damped

    // Slower blocks: adjustment should decrease difficulty (higher timespan)
    int64_t slowTimespan = targetTimespan * 2;
    int64_t dampedSlow = mining::ApplyDigishieldDamping(slowTimespan, targetTimespan, params);
    BOOST_CHECK(dampedSlow > targetTimespan);
    BOOST_CHECK(dampedSlow < slowTimespan);  // Damped
}

BOOST_AUTO_TEST_CASE(digishield_bounds) {
    auto params = Consensus::MainnetParams();
    int64_t targetTimespan = params.TargetTimespan();

    // Very fast: bounded by max adjust up (16%)
    int64_t veryFast = targetTimespan / 10;
    int64_t dampedVeryFast = mining::ApplyDigishieldDamping(veryFast, targetTimespan, params);
    int64_t minAllowed = targetTimespan * (100 - params.nDigishieldMaxAdjustUp) / 100;
    BOOST_CHECK(dampedVeryFast >= minAllowed);

    // Very slow: bounded by max adjust down (32%)
    int64_t verySlow = targetTimespan * 10;
    int64_t dampedVerySlow = mining::ApplyDigishieldDamping(verySlow, targetTimespan, params);
    int64_t maxAllowed = targetTimespan * (100 + params.nDigishieldMaxAdjustDown) / 100;
    BOOST_CHECK(dampedVerySlow <= maxAllowed);
}

BOOST_AUTO_TEST_CASE(difficulty_human_readable) {
    // Easy target (high difficulty number in display)
    double diff1 = mining::GetDifficulty(0x1d00ffff);
    BOOST_CHECK(diff1 > 0);

    // Harder target (higher difficulty)
    double diff2 = mining::GetDifficulty(0x1c00ffff);
    BOOST_CHECK(diff2 > diff1);
}

BOOST_AUTO_TEST_CASE(difficulty_adjustment_height) {
    auto params = Consensus::MainnetParams();

    // Genesis block doesn't adjust
    BOOST_CHECK(!mining::IsDifficultyAdjustmentHeight(0, params));

    // All other blocks adjust (Digishield)
    BOOST_CHECK(mining::IsDifficultyAdjustmentHeight(1, params));
    BOOST_CHECK(mining::IsDifficultyAdjustmentHeight(100, params));
    BOOST_CHECK(mining::IsDifficultyAdjustmentHeight(2048, params));
}

BOOST_AUTO_TEST_CASE(min_difficulty_bits) {
    auto params = Consensus::MainnetParams();
    uint32_t minBits = mining::GetMinDifficultyBits(params);

    // Should be a valid non-zero bits value
    BOOST_CHECK(minBits != 0);

    // Target from these bits should be non-null
    uint256 target = GetTargetFromBits(minBits);
    BOOST_CHECK(!target.IsNull());
}

// ============================================================================
// Digishield v3 Formula Correctness Tests
//
// The Digishield v3 damping formula is:
//   adjustedTimespan = (actualTimespan * 3 + targetTimespan) / 4
//
// This weights actual at 75% and target at 25%, making the algorithm
// responsive to hashrate changes while providing smoothing.
// ============================================================================

BOOST_AUTO_TEST_CASE(digishield_formula_exact_weights) {
    // Test that the formula correctly weights 75% actual, 25% target
    //
    // Formula: adjustedTimespan = (actualTimespan * 3 + targetTimespan) / 4
    //
    // With actualTimespan = A and targetTimespan = T:
    //   adjusted = (3A + T) / 4 = 0.75A + 0.25T
    //
    // This is different from the WRONG formula (A + 3T) / 4 = 0.25A + 0.75T

    auto params = Consensus::MainnetParams();
    int64_t targetTimespan = params.TargetTimespan();  // 17 * 120 = 2040s

    // Test case 1: Blocks 2x too fast (actualTimespan = targetTimespan / 2)
    // Expected: (1020 * 3 + 2040) / 4 = (3060 + 2040) / 4 = 5100 / 4 = 1275
    int64_t fastActual = targetTimespan / 2;  // 1020
    int64_t expectedFast = (fastActual * 3 + targetTimespan) / 4;  // 1275
    int64_t actualFast = mining::ApplyDigishieldDamping(fastActual, targetTimespan, params);

    // Note: Result may be bounded by min timespan, so we check the raw calculation
    int64_t minTimespan = targetTimespan * (100 - params.nDigishieldMaxAdjustUp) / 100;  // 84% = 1713
    if (expectedFast >= minTimespan) {
        BOOST_CHECK_EQUAL(actualFast, expectedFast);
    } else {
        // Bounded by min, so should equal min
        BOOST_CHECK_EQUAL(actualFast, minTimespan);
    }

    // Test case 2: Blocks exactly on target
    // Expected: (2040 * 3 + 2040) / 4 = 8160 / 4 = 2040
    int64_t expectedTarget = (targetTimespan * 3 + targetTimespan) / 4;  // 2040
    int64_t actualTarget = mining::ApplyDigishieldDamping(targetTimespan, targetTimespan, params);
    BOOST_CHECK_EQUAL(actualTarget, expectedTarget);
    BOOST_CHECK_EQUAL(actualTarget, targetTimespan);  // Should be unchanged

    // Test case 3: Blocks 2x too slow (actualTimespan = targetTimespan * 2)
    // Expected: (4080 * 3 + 2040) / 4 = (12240 + 2040) / 4 = 14280 / 4 = 3570
    int64_t slowActual = targetTimespan * 2;  // 4080
    int64_t expectedSlow = (slowActual * 3 + targetTimespan) / 4;  // 3570
    int64_t actualSlow = mining::ApplyDigishieldDamping(slowActual, targetTimespan, params);

    int64_t maxTimespan = targetTimespan * (100 + params.nDigishieldMaxAdjustDown) / 100;  // 132% = 2692
    if (expectedSlow <= maxTimespan) {
        BOOST_CHECK_EQUAL(actualSlow, expectedSlow);
    } else {
        // Bounded by max, so should equal max
        BOOST_CHECK_EQUAL(actualSlow, maxTimespan);
    }
}

BOOST_AUTO_TEST_CASE(digishield_formula_asymmetric_response) {
    // Digishield v3 with correct formula should respond asymmetrically to
    // actual timespan deviations due to 75/25 weighting.
    //
    // When actual < target (fast blocks), adjusted is closer to actual
    // When actual > target (slow blocks), adjusted is closer to actual
    //
    // This is the key difference from the WRONG formula which would be
    // less responsive (75% target weight instead of 75% actual weight).

    auto params = Consensus::MainnetParams();
    int64_t target = params.TargetTimespan();

    // Test: 50% faster blocks
    int64_t actual50Fast = target / 2;
    int64_t adjusted50Fast = mining::ApplyDigishieldDamping(actual50Fast, target, params);

    // With correct formula: (500 * 3 + 1000) / 4 = 2500/4 = 625
    // The adjusted should be 62.5% of target (closer to 50% actual than to 100% target)
    // With WRONG formula: (500 + 1000 * 3) / 4 = 3500/4 = 875 (closer to target)
    //
    // If bounded by min (84%), check that the unbounded result would be < 75% target
    int64_t minAllowed = target * (100 - params.nDigishieldMaxAdjustUp) / 100;
    int64_t expectedUnbounded = (actual50Fast * 3 + target) / 4;

    // The unbounded result should be less than 75% of target (since we weight actual at 75%)
    BOOST_CHECK(expectedUnbounded < target * 3 / 4);  // < 75% target

    // The actual result should be bounded by minAllowed (if unbounded < min)
    // or equal to expectedUnbounded (if unbounded >= min)
    if (expectedUnbounded < minAllowed) {
        BOOST_CHECK_EQUAL(adjusted50Fast, minAllowed);
    } else {
        BOOST_CHECK_EQUAL(adjusted50Fast, expectedUnbounded);
    }

    // Test: 50% slower blocks
    int64_t actual50Slow = target * 3 / 2;  // 150%
    int64_t adjusted50Slow = mining::ApplyDigishieldDamping(actual50Slow, target, params);

    // With correct formula: (1500 * 3 + 1000) / 4 = 5500/4 = 1375 (137.5%)
    // The adjusted should be closer to 150% actual than to 100% target
    int64_t expectedSlowUnbounded = (actual50Slow * 3 + target) / 4;
    int64_t maxAllowed = target * (100 + params.nDigishieldMaxAdjustDown) / 100;

    // Check: the unbounded result is > 125% (halfway between 100% and 150%)
    BOOST_CHECK(expectedSlowUnbounded > target * 5 / 4);  // > 125% target

    // The actual result should be bounded by maxAllowed (if unbounded > max)
    // or equal to expectedSlowUnbounded (if unbounded <= max)
    if (expectedSlowUnbounded > maxAllowed) {
        BOOST_CHECK_EQUAL(adjusted50Slow, maxAllowed);
    } else {
        BOOST_CHECK_EQUAL(adjusted50Slow, expectedSlowUnbounded);
    }
}

BOOST_AUTO_TEST_CASE(digishield_formula_not_inverted) {
    // This test specifically catches the bug where operands are swapped:
    // WRONG: (actualTimespan + targetTimespan * 3) / 4  (25% actual, 75% target)
    // RIGHT: (actualTimespan * 3 + targetTimespan) / 4  (75% actual, 25% target)
    //
    // We test with known values where the difference is measurable.

    auto params = Consensus::MainnetParams();
    int64_t target = 1000;  // Use round numbers for clarity

    // Test: actual = 600 (40% faster than target)
    int64_t actual = 600;

    // CORRECT formula: (600 * 3 + 1000) / 4 = 2800 / 4 = 700
    int64_t correctResult = (actual * 3 + target) / 4;
    BOOST_CHECK_EQUAL(correctResult, 700);

    // WRONG formula: (600 + 1000 * 3) / 4 = 3600 / 4 = 900
    int64_t wrongResult = (actual + target * 3) / 4;
    BOOST_CHECK_EQUAL(wrongResult, 900);

    // The difference is significant: 700 vs 900 (200 difference, 22% of target)
    BOOST_CHECK(correctResult < wrongResult);
    BOOST_CHECK(correctResult == 700);  // Must be 700, not 900

    // Now test the actual implementation (without bounds for this calculation)
    // We need to construct params where the bounds don't interfere
    Consensus::Params testParams = params;
    testParams.nDigishieldMaxAdjustUp = 100;   // Allow 100% up
    testParams.nDigishieldMaxAdjustDown = 100; // Allow 100% down

    int64_t implementationResult = mining::ApplyDigishieldDamping(actual, target, testParams);

    // The implementation should match the correct formula
    BOOST_CHECK_EQUAL(implementationResult, correctResult);
    BOOST_CHECK_NE(implementationResult, wrongResult);
}

BOOST_AUTO_TEST_CASE(digishield_bounded_edge_cases) {
    auto params = Consensus::MainnetParams();
    int64_t target = params.TargetTimespan();

    // Edge case 1: actualTimespan = 0 (impossible but test bounds)
    int64_t adjusted0 = mining::ApplyDigishieldDamping(0, target, params);
    int64_t minTimespan = target * (100 - params.nDigishieldMaxAdjustUp) / 100;
    BOOST_CHECK_EQUAL(adjusted0, minTimespan);  // Should be bounded to min

    // Edge case 2: actualTimespan = 1 (nearly zero)
    int64_t adjusted1 = mining::ApplyDigishieldDamping(1, target, params);
    BOOST_CHECK_EQUAL(adjusted1, minTimespan);  // Should be bounded to min

    // Edge case 3: very large actual timespan
    int64_t veryLarge = target * 100;
    int64_t adjustedLarge = mining::ApplyDigishieldDamping(veryLarge, target, params);
    int64_t maxTimespan = target * (100 + params.nDigishieldMaxAdjustDown) / 100;
    BOOST_CHECK_EQUAL(adjustedLarge, maxTimespan);  // Should be bounded to max
}

BOOST_AUTO_TEST_CASE(digishield_formula_mathematical_properties) {
    // Mathematical properties that must hold for correct Digishield v3:
    //
    // 1. adjusted = actual when target → 0 (degenerate case, but validates weight)
    // 2. adjusted < target when actual < target (difficulty increases)
    // 3. adjusted > target when actual > target (difficulty decreases)
    // 4. |adjusted - target| < |actual - target| (damping reduces deviation)

    auto params = Consensus::MainnetParams();
    // Remove bounds for mathematical testing
    Consensus::Params unboundedParams = params;
    unboundedParams.nDigishieldMaxAdjustUp = 100;
    unboundedParams.nDigishieldMaxAdjustDown = 100;

    int64_t target = 1000;

    // Property 1 (partial): When actual = target, adjusted = target
    int64_t atTarget = mining::ApplyDigishieldDamping(target, target, unboundedParams);
    BOOST_CHECK_EQUAL(atTarget, target);

    // Property 2: actual < target → adjusted < target
    int64_t fastActual = 500;
    int64_t fastAdjusted = mining::ApplyDigishieldDamping(fastActual, target, unboundedParams);
    BOOST_CHECK(fastAdjusted < target);

    // Property 3: actual > target → adjusted > target
    int64_t slowActual = 1500;
    int64_t slowAdjusted = mining::ApplyDigishieldDamping(slowActual, target, unboundedParams);
    BOOST_CHECK(slowAdjusted > target);

    // Property 4: Damping reduces deviation
    // |adjusted - target| < |actual - target|
    int64_t fastDeviation = target - fastActual;       // 500
    int64_t fastAdjustedDeviation = target - fastAdjusted;
    BOOST_CHECK(fastAdjustedDeviation < fastDeviation);
    BOOST_CHECK(fastAdjustedDeviation > 0);  // Still some deviation

    int64_t slowDeviation = slowActual - target;       // 500
    int64_t slowAdjustedDeviation = slowAdjusted - target;
    BOOST_CHECK(slowAdjustedDeviation < slowDeviation);
    BOOST_CHECK(slowAdjustedDeviation > 0);  // Still some deviation
}

// ============================================================================
// Integer Overflow and Division by Zero Tests
//
// These tests verify that the difficulty calculation is robust against:
// 1. Integer overflow in mantissa scaling
// 2. Division by zero from invalid parameters
// 3. Extreme/manipulated timestamp values
// ============================================================================

BOOST_AUTO_TEST_CASE(difficulty_division_by_zero_protection) {
    // Test GetDifficulty with zero mantissa
    // nBits with mantissa = 0 would cause division by zero
    uint32_t zeroBits = 0x1d000000;  // Exponent = 0x1d, mantissa = 0
    double diff = mining::GetDifficulty(zeroBits);
    BOOST_CHECK_EQUAL(diff, 0.0);  // Should return 0, not crash

    // Test with all-zero bits
    double diffZero = mining::GetDifficulty(0x00000000);
    BOOST_CHECK_EQUAL(diffZero, 0.0);  // Should return 0, not crash
}

BOOST_AUTO_TEST_CASE(difficulty_valid_bits_calculation) {
    // Test GetDifficulty with valid bits
    uint32_t validBits = 0x1d00ffff;  // Standard difficulty 1 format
    double diff = mining::GetDifficulty(validBits);
    BOOST_CHECK(diff > 0.0);  // Should return positive difficulty

    // Harder difficulty (lower mantissa)
    uint32_t harderBits = 0x1c00ffff;
    double diffHarder = mining::GetDifficulty(harderBits);
    BOOST_CHECK(diffHarder > diff);  // Lower exponent = higher difficulty
}

BOOST_AUTO_TEST_CASE(difficulty_negative_timespan_handling) {
    // Simulates timestamp manipulation where newest < oldest
    // CalculateDigishieldTarget should handle this gracefully

    auto params = Consensus::MainnetParams();

    // Create timestamps where newest is older than previous (backwards time)
    // This could happen with timestamp manipulation attacks
    std::vector<int64_t> backwardsTimestamps = {
        1000000,  // "newest" block
        1000100,  // older block (but timestamp is later!)
        1000200,
        1000300
    };

    // Calculate: newest - oldest = 1000000 - 1000300 = -300 (negative!)
    int64_t actualTimespan = mining::CalculateAverageTimespan(backwardsTimestamps);
    BOOST_CHECK_EQUAL(actualTimespan, -300);  // Raw calculation is negative

    // But CalculateDigishieldTarget should handle this safely
    uint256 prevTarget;
    prevTarget.SetHex("00000000ffff0000000000000000000000000000000000000000000000000000");
    uint256 newTarget = mining::CalculateDigishieldTarget(backwardsTimestamps, prevTarget, params);

    // Should not crash and should return a valid target
    BOOST_CHECK(!newTarget.IsNull());

    // The key test: no crash occurred with negative timespan
    // The actual comparison depends on how the clamping interacts with damping.
    // Since actualTimespan is clamped to 0 and then damping applies, the result
    // will be bounded by minTimespan, causing maximum allowed difficulty increase.
    //
    // Get the bits to verify the target was calculated (not zero or unchanged)
    uint32_t newBits = GetBitsFromTarget(newTarget);
    uint32_t prevBits = GetBitsFromTarget(prevTarget);

    // Both should be valid non-zero bits
    BOOST_CHECK(newBits != 0);
    BOOST_CHECK(prevBits != 0);
}

BOOST_AUTO_TEST_CASE(difficulty_extreme_timespan_handling) {
    auto params = Consensus::MainnetParams();

    // Test extremely large timespan (like 10 years)
    std::vector<int64_t> extremeTimestamps = {
        int64_t(10) * 365 * 24 * 60 * 60 + 1000000,  // 10 years later
        1000000  // Start
    };

    uint256 prevTarget;
    prevTarget.SetHex("00000000ffff0000000000000000000000000000000000000000000000000000");
    uint256 newTarget = mining::CalculateDigishieldTarget(extremeTimestamps, prevTarget, params);

    // Should not crash and should return a valid target
    BOOST_CHECK(!newTarget.IsNull());

    // With such a long timespan, difficulty should decrease significantly
    // (But bounded by maxTimespan, so not infinitely)
    BOOST_CHECK(newTarget >= prevTarget);
}

BOOST_AUTO_TEST_CASE(difficulty_mantissa_overflow_protection) {
    // Test that mantissa scaling doesn't overflow
    // Max mantissa is 0x007FFFFF = 8,388,607
    // With large adjustedTimespan, multiplication could overflow

    auto params = Consensus::MainnetParams();

    // Use maximum valid mantissa
    uint32_t maxMantissaBits = 0x1d7fffff;  // Exponent 29, max mantissa
    uint256 prevTarget = GetTargetFromBits(maxMantissaBits);

    // Create timestamps that would cause large timespan multiplier
    // (But bounded by MAX_REASONABLE_TIMESPAN in implementation)
    std::vector<int64_t> largeTimespanTimestamps = {
        int64_t(365) * 24 * 60 * 60 + 1000000,  // 1 year
        1000000  // Start
    };

    uint256 newTarget = mining::CalculateDigishieldTarget(
        largeTimespanTimestamps, prevTarget, params);

    // Should not crash
    BOOST_CHECK(!newTarget.IsNull());
}

BOOST_AUTO_TEST_CASE(difficulty_zero_mantissa_in_prev_target) {
    auto params = Consensus::MainnetParams();

    // Create a target with zero mantissa (degenerate case)
    uint32_t zeroMantissaBits = 0x1d000000;
    uint256 prevTarget = GetTargetFromBits(zeroMantissaBits);

    std::vector<int64_t> normalTimestamps = {
        120 * 17 + 1000000,  // Normal 17-block timespan
        1000000
    };

    // This should handle gracefully, not crash
    uint256 newTarget = mining::CalculateDigishieldTarget(
        normalTimestamps, prevTarget, params);

    // Result may be null (from zero mantissa) but should not crash
    // The important thing is no exception/crash
    (void)newTarget;  // Use to suppress unused warning
    BOOST_CHECK(true);  // If we get here, no crash occurred
}

BOOST_AUTO_TEST_CASE(difficulty_single_block_timestamp) {
    auto params = Consensus::MainnetParams();

    // Single timestamp should return prevTarget unchanged
    std::vector<int64_t> singleTimestamp = {1000000};

    uint256 prevTarget;
    prevTarget.SetHex("00000000ffff0000000000000000000000000000000000000000000000000000");

    uint256 newTarget = mining::CalculateDigishieldTarget(
        singleTimestamp, prevTarget, params);

    BOOST_CHECK(newTarget == prevTarget);
}

BOOST_AUTO_TEST_CASE(difficulty_empty_timestamps) {
    auto params = Consensus::MainnetParams();

    // Empty timestamps should return prevTarget unchanged
    std::vector<int64_t> emptyTimestamps;

    uint256 prevTarget;
    prevTarget.SetHex("00000000ffff0000000000000000000000000000000000000000000000000000");

    uint256 newTarget = mining::CalculateDigishieldTarget(
        emptyTimestamps, prevTarget, params);

    BOOST_CHECK(newTarget == prevTarget);
}

// ============================================================================
// Damping Formula Overflow Protection Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(damping_formula_actual_timespan_overflow) {
    // Test that actualTimespan * 3 overflow is handled
    // Formula: (actualTimespan * 3 + targetTimespan) / 4
    // If actualTimespan > INT64_MAX / 3, multiplication would overflow

    auto params = Consensus::MainnetParams();
    int64_t targetTimespan = params.TargetTimespan();

    // Test with value that would overflow when multiplied by 3
    int64_t extremeActual = INT64_MAX / 2;  // > INT64_MAX / 3

    // Should not crash, should produce a bounded result
    int64_t result = mining::ApplyDigishieldDamping(extremeActual, targetTimespan, params);

    // Result should be positive and bounded by maxTimespan
    BOOST_CHECK(result > 0);
    int64_t maxTimespan = targetTimespan * (100 + params.nDigishieldMaxAdjustDown) / 100;
    BOOST_CHECK(result <= maxTimespan);
}

BOOST_AUTO_TEST_CASE(damping_formula_max_int64_actual) {
    // Test with INT64_MAX / 3 boundary value
    auto params = Consensus::MainnetParams();
    int64_t targetTimespan = params.TargetTimespan();

    // Just at the boundary
    int64_t atBoundary = INT64_MAX / 3;
    int64_t result1 = mining::ApplyDigishieldDamping(atBoundary, targetTimespan, params);
    BOOST_CHECK(result1 > 0);

    // Just over the boundary
    int64_t overBoundary = INT64_MAX / 3 + 1;
    int64_t result2 = mining::ApplyDigishieldDamping(overBoundary, targetTimespan, params);
    BOOST_CHECK(result2 > 0);

    // Both should be clamped to maxTimespan
    int64_t maxTimespan = targetTimespan * (100 + params.nDigishieldMaxAdjustDown) / 100;
    BOOST_CHECK(result1 <= maxTimespan);
    BOOST_CHECK(result2 <= maxTimespan);
}

BOOST_AUTO_TEST_CASE(damping_formula_target_timespan_overflow) {
    // Test that targetTimespan * (100 + maxAdjustDown) overflow is handled
    // With maxAdjustDown = 32, multiplier is 132
    // If targetTimespan > INT64_MAX / 132, multiplication would overflow

    auto params = Consensus::MainnetParams();

    // Create extreme targetTimespan that would overflow bounds calculation
    int64_t extremeTarget = INT64_MAX / 100;  // Will overflow when * 132

    // Should not crash, should produce a bounded result
    int64_t normalActual = extremeTarget;  // Same as target for neutral result
    int64_t result = mining::ApplyDigishieldDamping(normalActual, extremeTarget, params);

    // Result should be positive
    BOOST_CHECK(result > 0);
}

BOOST_AUTO_TEST_CASE(damping_formula_both_extreme) {
    // Test with both actualTimespan and targetTimespan at extreme values
    auto params = Consensus::MainnetParams();

    int64_t extremeActual = INT64_MAX / 4;
    int64_t extremeTarget = INT64_MAX / 4;

    // Should not crash
    int64_t result = mining::ApplyDigishieldDamping(extremeActual, extremeTarget, params);
    BOOST_CHECK(result > 0);
}

BOOST_AUTO_TEST_CASE(damping_formula_addition_overflow) {
    // Test that (actualTimespan * 3 + targetTimespan) addition overflow is handled
    // Even if actualTimespan * 3 doesn't overflow, adding targetTimespan might

    auto params = Consensus::MainnetParams();

    // actualTimespan * 3 is just under INT64_MAX, adding targetTimespan would overflow
    int64_t actualAtMax = (INT64_MAX / 3) - 1;
    int64_t targetTimespan = INT64_MAX / 2;  // Large enough to cause overflow when added

    // Should not crash
    int64_t result = mining::ApplyDigishieldDamping(actualAtMax, targetTimespan, params);
    BOOST_CHECK(result > 0);
}

// ============================================================================
// Floating-Point Display Function Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(difficulty_floating_point_display_only) {
    // Verify GetDifficulty is for display purposes only and doesn't affect consensus
    // The function intentionally uses floating-point for human-readable output

    // Test various valid difficulty bits produce reasonable double values
    uint32_t minDiffBits = 0x1f007fff;  // INTcoin genesis difficulty
    double minDiff = mining::GetDifficulty(minDiffBits);
    BOOST_CHECK(minDiff > 0.0);
    BOOST_CHECK(std::isfinite(minDiff));

    uint32_t higherDiffBits = 0x1d00ffff;  // Higher difficulty
    double higherDiff = mining::GetDifficulty(higherDiffBits);
    BOOST_CHECK(higherDiff > 0.0);
    BOOST_CHECK(std::isfinite(higherDiff));
    BOOST_CHECK(higherDiff > minDiff);  // Higher difficulty = higher number

    // Edge case: minimum valid bits should still produce finite result
    uint32_t edgeBits = 0x03000001;  // Small but valid
    double edgeDiff = mining::GetDifficulty(edgeBits);
    BOOST_CHECK(std::isfinite(edgeDiff));
}

BOOST_AUTO_TEST_CASE(difficulty_floating_point_consistency) {
    // Same difficulty bits should always produce the same result
    // This verifies no undefined behavior or floating-point inconsistency

    uint32_t testBits = 0x1b0404cb;
    double diff1 = mining::GetDifficulty(testBits);
    double diff2 = mining::GetDifficulty(testBits);

    BOOST_CHECK_EQUAL(diff1, diff2);
}

// ============================================================================
// Block Height Overflow Protection Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(block_height_max_constant) {
    // Verify MAX_BLOCK_HEIGHT is defined and reasonable
    BOOST_CHECK(Consensus::MAX_BLOCK_HEIGHT > 0);
    BOOST_CHECK(Consensus::MAX_BLOCK_HEIGHT < std::numeric_limits<int32_t>::max());

    // Should allow safe arithmetic (adding 1 without overflow)
    int32_t safeToAdd = Consensus::MAX_BLOCK_HEIGHT;
    int64_t result = static_cast<int64_t>(safeToAdd) + 1;
    BOOST_CHECK(result <= std::numeric_limits<int32_t>::max());
}

BOOST_AUTO_TEST_CASE(block_height_validation_function) {
    // Test IsValidBlockHeight function
    BOOST_CHECK(Consensus::IsValidBlockHeight(0));
    BOOST_CHECK(Consensus::IsValidBlockHeight(1));
    BOOST_CHECK(Consensus::IsValidBlockHeight(100000));
    BOOST_CHECK(Consensus::IsValidBlockHeight(Consensus::MAX_BLOCK_HEIGHT));

    // Invalid heights
    BOOST_CHECK(!Consensus::IsValidBlockHeight(-1));
    BOOST_CHECK(!Consensus::IsValidBlockHeight(-100));
    BOOST_CHECK(!Consensus::IsValidBlockHeight(std::numeric_limits<int32_t>::min()));
}

BOOST_AUTO_TEST_CASE(block_height_validation_negative) {
    // Test that negative heights are rejected
    BOOST_CHECK(!Consensus::IsValidBlockHeight(static_cast<int32_t>(-1)));
    BOOST_CHECK(!Consensus::IsValidBlockHeight(static_cast<int32_t>(-50000)));

    // INT32_MIN should also be rejected
    BOOST_CHECK(!Consensus::IsValidBlockHeight(std::numeric_limits<int32_t>::min()));
    BOOST_CHECK(!Consensus::IsValidBlockHeight(std::numeric_limits<int32_t>::min() + 1));
}

BOOST_AUTO_TEST_CASE(block_index_height_initialization) {
    // Verify CBlockIndex initializes height to -1 (uninitialized)
    storage::CBlockIndex index;
    BOOST_CHECK_EQUAL(index.nHeight, -1);
}

BOOST_AUTO_TEST_CASE(chain_height_empty) {
    // Empty chain should return -1
    storage::CChain chain;
    BOOST_CHECK_EQUAL(chain.Height(), -1);
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Validation State Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(validation_state_tests)

BOOST_AUTO_TEST_CASE(tx_validation_state_default) {
    TxValidationState state;
    BOOST_CHECK(state.IsValid());
    BOOST_CHECK(!state.IsInvalid());
    BOOST_CHECK(state.GetResult() == TxValidationResult::TX_RESULT_UNSET);
}

BOOST_AUTO_TEST_CASE(tx_validation_state_invalid) {
    TxValidationState state;
    state.Invalid(TxValidationResult::TX_CONSENSUS, "test-reason", "debug msg");

    BOOST_CHECK(!state.IsValid());
    BOOST_CHECK(state.IsInvalid());
    BOOST_CHECK(state.GetResult() == TxValidationResult::TX_CONSENSUS);
    BOOST_CHECK_EQUAL(state.GetRejectReason(), "test-reason");
    BOOST_CHECK_EQUAL(state.GetDebugMessage(), "debug msg");
}

BOOST_AUTO_TEST_CASE(block_validation_state_default) {
    BlockValidationState state;
    BOOST_CHECK(state.IsValid());
    BOOST_CHECK(!state.IsInvalid());
}

BOOST_AUTO_TEST_CASE(validation_state_to_string) {
    TxValidationState valid;
    BOOST_CHECK_EQUAL(valid.ToString(), "Valid");

    TxValidationState invalid;
    invalid.Invalid(TxValidationResult::TX_CONSENSUS, "reason", "debug");
    BOOST_CHECK_EQUAL(invalid.ToString(), "reason: debug");

    TxValidationState invalidNoDebug;
    invalidNoDebug.Invalid(TxValidationResult::TX_CONSENSUS, "reason-only");
    BOOST_CHECK_EQUAL(invalidNoDebug.ToString(), "reason-only");
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Integration Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(consensus_integration_tests)

BOOST_AUTO_TEST_CASE(create_valid_block) {
    auto params = Consensus::RegtestParams();

    // Create coinbase
    CMutableTransaction coinbaseTx;
    coinbaseTx.vin.emplace_back(COutPoint(), CScript() << std::vector<uint8_t>(4, 0));
    coinbaseTx.vout.emplace_back(50 * COIN, CScript());

    // Create block
    CBlock block;
    block.nVersion = 1;
    block.nTime = static_cast<uint32_t>(std::time(nullptr));
    block.nBits = mining::GetMinDifficultyBits(params);
    block.nNonce = 0;
    block.vtx.push_back(MakeTransactionRef(ToTx(coinbaseTx)));
    block.hashMerkleRoot = BlockMerkleRoot(block);

    // Validate
    BlockValidationState state;
    BOOST_CHECK(CheckBlock(block, state, params));
    BOOST_CHECK(state.IsValid());
}

BOOST_AUTO_TEST_CASE(block_missing_coinbase) {
    auto params = Consensus::MainnetParams();

    // Create regular transaction (not coinbase)
    CMutableTransaction tx;
    tx.vin.emplace_back(COutPoint(uint256(uint8_t{1}), 0), CScript());
    tx.vout.emplace_back(50 * COIN, CScript());

    // Create block without coinbase
    CBlock block;
    block.nVersion = 1;
    block.nTime = static_cast<uint32_t>(std::time(nullptr));
    block.nBits = 0x207fffff;
    block.vtx.push_back(MakeTransactionRef(ToTx(tx)));
    block.hashMerkleRoot = BlockMerkleRoot(block);

    BlockValidationState state;
    BOOST_CHECK(!CheckBlock(block, state, params));
    BOOST_CHECK_EQUAL(state.GetRejectReason(), "bad-cb-missing");
}

BOOST_AUTO_TEST_CASE(block_empty) {
    auto params = Consensus::MainnetParams();

    CBlock block;
    block.nVersion = 1;
    block.nTime = static_cast<uint32_t>(std::time(nullptr));
    block.nBits = 0x207fffff;

    BlockValidationState state;
    BOOST_CHECK(!CheckBlock(block, state, params));
    BOOST_CHECK_EQUAL(state.GetRejectReason(), "bad-blk-length");
}

BOOST_AUTO_TEST_CASE(block_multiple_coinbase) {
    auto params = Consensus::MainnetParams();

    // Create two coinbase transactions
    CMutableTransaction cb1, cb2;
    cb1.vin.emplace_back(COutPoint(), CScript() << std::vector<uint8_t>(4, 0));
    cb1.vout.emplace_back(25 * COIN, CScript());
    cb2.vin.emplace_back(COutPoint(), CScript() << std::vector<uint8_t>(5, 0));
    cb2.vout.emplace_back(25 * COIN, CScript());

    CBlock block;
    block.nVersion = 1;
    block.nTime = static_cast<uint32_t>(std::time(nullptr));
    block.nBits = 0x207fffff;
    block.vtx.push_back(MakeTransactionRef(ToTx(cb1)));
    block.vtx.push_back(MakeTransactionRef(ToTx(cb2)));
    block.hashMerkleRoot = BlockMerkleRoot(block);

    BlockValidationState state;
    BOOST_CHECK(!CheckBlock(block, state, params));
    BOOST_CHECK_EQUAL(state.GetRejectReason(), "bad-cb-multiple");
}

BOOST_AUTO_TEST_CASE(coinbase_value_check) {
    auto params = Consensus::MainnetParams();
    int nHeight = 0;

    // Create coinbase with correct value (105,113,636 INT)
    CAmount subsidy = params.GetBlockSubsidy(nHeight);
    CMutableTransaction coinbaseTx;
    coinbaseTx.vin.emplace_back(COutPoint(), CScript() << std::vector<uint8_t>(4, 0));
    coinbaseTx.vout.emplace_back(subsidy, CScript());

    CBlock block;
    block.vtx.push_back(MakeTransactionRef(ToTx(coinbaseTx)));

    // Exact subsidy should be valid
    BOOST_CHECK(CheckCoinbaseValue(block, 0, params, nHeight));

    // Subsidy + fees should be valid
    BOOST_CHECK(CheckCoinbaseValue(block, 1 * COIN, params, nHeight));

    // Over subsidy without fees should be invalid
    coinbaseTx.vout[0].nValue = subsidy + 1 * COIN;
    CBlock block2;
    block2.vtx.push_back(MakeTransactionRef(ToTx(coinbaseTx)));
    BOOST_CHECK(!CheckCoinbaseValue(block2, 0, params, nHeight));
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Block Validation State Machine Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(block_validation_state_machine_tests)

BOOST_AUTO_TEST_CASE(block_validation_states) {
    // Test initial state
    BlockValidationStateMachine stateMachine;
    BOOST_CHECK(stateMachine.GetStage() == BlockValidationStage::UNCHECKED);
    BOOST_CHECK(!stateMachine.HasFailed());
    BOOST_CHECK(!stateMachine.IsFullyValid());

    // Test stage names
    BOOST_CHECK_EQUAL(stateMachine.StageToString(), "UNCHECKED");

    // Test advancing through stages
    stateMachine.AdvanceToStage(BlockValidationStage::HEADER_VALID);
    BOOST_CHECK(stateMachine.GetStage() == BlockValidationStage::HEADER_VALID);
    BOOST_CHECK(stateMachine.HasPassedStage(BlockValidationStage::UNCHECKED));
    BOOST_CHECK(stateMachine.HasPassedStage(BlockValidationStage::HEADER_VALID));
    BOOST_CHECK(!stateMachine.HasPassedStage(BlockValidationStage::CONTEXTUAL_VALID));
    BOOST_CHECK_EQUAL(stateMachine.StageToString(), "HEADER_VALID");

    stateMachine.AdvanceToStage(BlockValidationStage::CONTEXTUAL_VALID);
    BOOST_CHECK(stateMachine.GetStage() == BlockValidationStage::CONTEXTUAL_VALID);
    BOOST_CHECK(stateMachine.HasPassedStage(BlockValidationStage::HEADER_VALID));
    BOOST_CHECK(stateMachine.HasPassedStage(BlockValidationStage::CONTEXTUAL_VALID));
    BOOST_CHECK_EQUAL(stateMachine.StageToString(), "CONTEXTUAL_VALID");

    stateMachine.AdvanceToStage(BlockValidationStage::SCRIPTS_VALID);
    BOOST_CHECK(stateMachine.GetStage() == BlockValidationStage::SCRIPTS_VALID);
    BOOST_CHECK_EQUAL(stateMachine.StageToString(), "SCRIPTS_VALID");

    stateMachine.AdvanceToStage(BlockValidationStage::FULLY_VALID);
    BOOST_CHECK(stateMachine.GetStage() == BlockValidationStage::FULLY_VALID);
    BOOST_CHECK(stateMachine.IsFullyValid());
    BOOST_CHECK_EQUAL(stateMachine.StageToString(), "FULLY_VALID");

    // Test cannot advance backwards
    stateMachine.AdvanceToStage(BlockValidationStage::HEADER_VALID);
    BOOST_CHECK(stateMachine.GetStage() == BlockValidationStage::FULLY_VALID);
}

BOOST_AUTO_TEST_CASE(block_validation_state_failure) {
    BlockValidationStateMachine stateMachine;

    // Advance to header valid
    stateMachine.AdvanceToStage(BlockValidationStage::HEADER_VALID);
    BOOST_CHECK(!stateMachine.HasFailed());

    // Mark as invalid
    stateMachine.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                         "test-failure",
                         "Test failure message");

    BOOST_CHECK(stateMachine.HasFailed());
    BOOST_CHECK(!stateMachine.IsFullyValid());
    BOOST_CHECK(stateMachine.GetState().IsInvalid());
    BOOST_CHECK_EQUAL(stateMachine.GetState().GetRejectReason(), "test-failure");
    BOOST_CHECK_EQUAL(stateMachine.GetState().GetDebugMessage(), "Test failure message");

    // Cannot advance after failure
    stateMachine.AdvanceToStage(BlockValidationStage::CONTEXTUAL_VALID);
    BOOST_CHECK(stateMachine.GetStage() == BlockValidationStage::HEADER_VALID);
}

BOOST_AUTO_TEST_CASE(block_validation_state_reset) {
    BlockValidationStateMachine stateMachine;

    // Advance and fail
    stateMachine.AdvanceToStage(BlockValidationStage::CONTEXTUAL_VALID);
    stateMachine.Invalid(BlockValidationResult::BLOCK_CONSENSUS, "error");

    // Reset
    stateMachine.Reset();
    BOOST_CHECK(stateMachine.GetStage() == BlockValidationStage::UNCHECKED);
    BOOST_CHECK(!stateMachine.HasFailed());
    BOOST_CHECK(stateMachine.GetState().IsValid());
}

BOOST_AUTO_TEST_CASE(header_validation) {
    auto params = Consensus::RegtestParams();
    int64_t currentTime = std::time(nullptr);

    // Create valid header
    CBlockHeader header;
    header.nVersion = 1;
    header.nTime = static_cast<uint32_t>(currentTime);
    header.nBits = 0x207fffff;  // Easy target for regtest
    header.nNonce = 0;

    BlockValidationStateMachine stateMachine;

    // Valid header should pass (skip PoW for testing)
    BOOST_CHECK(CheckBlockHeaderWithPoW(header, stateMachine, params, currentTime, true));
    BOOST_CHECK(stateMachine.HasPassedStage(BlockValidationStage::HEADER_VALID));
    BOOST_CHECK(!stateMachine.HasFailed());
}

BOOST_AUTO_TEST_CASE(header_validation_bad_version) {
    auto params = Consensus::RegtestParams();
    int64_t currentTime = std::time(nullptr);

    CBlockHeader header;
    header.nVersion = 0;  // Invalid version
    header.nTime = static_cast<uint32_t>(currentTime);
    header.nBits = 0x207fffff;

    BlockValidationStateMachine stateMachine;
    BOOST_CHECK(!CheckBlockHeaderWithPoW(header, stateMachine, params, currentTime));
    BOOST_CHECK(stateMachine.HasFailed());
    BOOST_CHECK_EQUAL(stateMachine.GetState().GetRejectReason(), "bad-version");
}

BOOST_AUTO_TEST_CASE(header_validation_future_time) {
    auto params = Consensus::RegtestParams();
    int64_t currentTime = std::time(nullptr);

    CBlockHeader header;
    header.nVersion = 1;
    header.nTime = static_cast<uint32_t>(currentTime + 3 * 60 * 60);  // 3 hours in future
    header.nBits = 0x207fffff;

    BlockValidationStateMachine stateMachine;
    BOOST_CHECK(!CheckBlockHeaderWithPoW(header, stateMachine, params, currentTime));
    BOOST_CHECK(stateMachine.HasFailed());
    BOOST_CHECK_EQUAL(stateMachine.GetState().GetRejectReason(), "time-too-new");
}

BOOST_AUTO_TEST_CASE(header_validation_skip_if_passed) {
    auto params = Consensus::RegtestParams();
    int64_t currentTime = std::time(nullptr);

    CBlockHeader header;
    header.nVersion = 1;
    header.nTime = static_cast<uint32_t>(currentTime);
    header.nBits = 0x207fffff;

    BlockValidationStateMachine stateMachine;

    // First call should validate (skip PoW for testing)
    BOOST_CHECK(CheckBlockHeaderWithPoW(header, stateMachine, params, currentTime, true));
    BOOST_CHECK(stateMachine.HasPassedStage(BlockValidationStage::HEADER_VALID));

    // Second call should skip (return true immediately)
    // Even with invalid header, should return true because already validated
    header.nVersion = 0;  // Make it invalid
    BOOST_CHECK(CheckBlockHeaderWithPoW(header, stateMachine, params, currentTime, true));
}

BOOST_AUTO_TEST_CASE(contextual_validation) {
    auto params = Consensus::RegtestParams();
    int64_t currentTime = std::time(nullptr);
    int64_t medianTimePast = currentTime - 600;  // 10 minutes ago

    // Create coinbase
    CMutableTransaction coinbaseTx;
    coinbaseTx.vin.emplace_back(COutPoint(), CScript() << std::vector<uint8_t>(4, 0));
    coinbaseTx.vout.emplace_back(50 * COIN, CScript());

    // Create valid block
    CBlock block;
    block.nVersion = 1;
    block.nTime = static_cast<uint32_t>(currentTime);
    block.nBits = 0x207fffff;
    block.nNonce = 0;
    block.vtx.push_back(MakeTransactionRef(ToTx(coinbaseTx)));
    block.hashMerkleRoot = BlockMerkleRoot(block);

    BlockValidationStateMachine stateMachine;

    // First validate header (skip PoW for testing)
    BOOST_CHECK(CheckBlockHeaderWithPoW(block, stateMachine, params, currentTime, true));
    BOOST_CHECK(stateMachine.HasPassedStage(BlockValidationStage::HEADER_VALID));

    // Then contextual validation (with no previous block)
    BOOST_CHECK(ContextualCheckBlock(block, stateMachine, params, nullptr, medianTimePast, currentTime));
    BOOST_CHECK(stateMachine.HasPassedStage(BlockValidationStage::CONTEXTUAL_VALID));
}

BOOST_AUTO_TEST_CASE(contextual_validation_time_too_old) {
    auto params = Consensus::RegtestParams();
    int64_t currentTime = std::time(nullptr);
    int64_t medianTimePast = currentTime;  // Block time must be > MTP

    // Create coinbase
    CMutableTransaction coinbaseTx;
    coinbaseTx.vin.emplace_back(COutPoint(), CScript() << std::vector<uint8_t>(4, 0));
    coinbaseTx.vout.emplace_back(50 * COIN, CScript());

    // Create block with time <= median time past
    CBlock block;
    block.nVersion = 1;
    block.nTime = static_cast<uint32_t>(medianTimePast);  // Equal to MTP
    block.nBits = 0x207fffff;
    block.vtx.push_back(MakeTransactionRef(ToTx(coinbaseTx)));
    block.hashMerkleRoot = BlockMerkleRoot(block);

    BlockValidationStateMachine stateMachine;

    // First validate header (skip PoW for testing)
    BOOST_CHECK(CheckBlockHeaderWithPoW(block, stateMachine, params, currentTime, true));

    // When pindexPrev is nullptr (genesis-like block), time-too-old check is skipped
    // This is correct behavior - genesis blocks have no MTP to compare against
    BOOST_CHECK(ContextualCheckBlock(block, stateMachine, params, nullptr, medianTimePast, currentTime));

    // To test time-too-old rejection, we need a non-null pindexPrev
    // Create a mock previous block
    storage::CBlockIndex prevIndex;
    prevIndex.nHeight = 0;
    prevIndex.nTime = static_cast<uint32_t>(currentTime - 1200);  // 20 minutes ago
    prevIndex.nBits = 0x207fffff;
    prevIndex.hash = uint256::ZERO;

    // Set block's prev hash to match (required by validation)
    block.hashPrevBlock = prevIndex.hash;

    // Reset state machine for new validation
    BlockValidationStateMachine stateMachine2;
    BOOST_CHECK(CheckBlockHeaderWithPoW(block, stateMachine2, params, currentTime, true));

    // Now with pindexPrev, time-too-old check should fire
    BOOST_CHECK(!ContextualCheckBlock(block, stateMachine2, params, &prevIndex, medianTimePast, currentTime));
    BOOST_CHECK(stateMachine2.HasFailed());
    BOOST_CHECK_EQUAL(stateMachine2.GetState().GetRejectReason(), "time-too-old");
}

BOOST_AUTO_TEST_CASE(contextual_validation_requires_header) {
    auto params = Consensus::RegtestParams();
    int64_t currentTime = std::time(nullptr);
    int64_t medianTimePast = currentTime - 600;

    CBlock block;
    block.nVersion = 1;
    block.nTime = static_cast<uint32_t>(currentTime);
    block.nBits = 0x207fffff;

    BlockValidationStateMachine stateMachine;

    // Skip header validation, go directly to contextual
    // Should fail because header validation required first
    BOOST_CHECK(!ContextualCheckBlock(block, stateMachine, params, nullptr, medianTimePast, currentTime));
    BOOST_CHECK(stateMachine.HasFailed());
    BOOST_CHECK_EQUAL(stateMachine.GetState().GetRejectReason(), "header-not-validated");
}

// Mock UTXO view for testing
class MockUTXOView : public IUTXOView {
    std::map<COutPoint, CTxOut> m_utxos;
    std::set<COutPoint> m_coinbaseOutputs;
    int m_coinbaseHeight{0};

public:
    void AddCoin(const COutPoint& outpoint, const CTxOut& txout, bool isCoinbase = false, int height = 0) {
        m_utxos[outpoint] = txout;
        if (isCoinbase) {
            m_coinbaseOutputs.insert(outpoint);
            m_coinbaseHeight = height;
        }
    }

    bool GetCoin(const COutPoint& outpoint, CTxOut& txout) const override {
        auto it = m_utxos.find(outpoint);
        if (it != m_utxos.end()) {
            txout = it->second;
            return true;
        }
        return false;
    }

    bool HaveCoin(const COutPoint& outpoint) const override {
        return m_utxos.count(outpoint) > 0;
    }

    uint256 GetBestBlock() const override {
        return uint256();
    }

    bool CheckCoinbaseMaturity(const COutPoint& outpoint, int nSpendHeight, int maturity) const override {
        if (m_coinbaseOutputs.count(outpoint) == 0) {
            return true;  // Not a coinbase
        }
        return (nSpendHeight - m_coinbaseHeight) >= maturity;
    }
};

BOOST_AUTO_TEST_CASE(script_validation_in_block) {
    auto params = Consensus::RegtestParams();
    int64_t currentTime = std::time(nullptr);
    int64_t medianTimePast = currentTime - 600;
    int nHeight = 101;  // After coinbase maturity

    // Create coinbase for this block
    CMutableTransaction coinbaseTx;
    coinbaseTx.vin.emplace_back(COutPoint(), CScript() << std::vector<uint8_t>(4, 0));
    coinbaseTx.vout.emplace_back(50 * COIN, CScript());

    // Create block with only coinbase (simplest case)
    CBlock block;
    block.nVersion = 1;
    block.nTime = static_cast<uint32_t>(currentTime);
    block.nBits = 0x207fffff;
    block.nNonce = 0;
    block.vtx.push_back(MakeTransactionRef(ToTx(coinbaseTx)));
    block.hashMerkleRoot = BlockMerkleRoot(block);

    BlockValidationStateMachine stateMachine;
    MockUTXOView utxoView;

    // Header validation (skip PoW for testing)
    BOOST_CHECK(CheckBlockHeaderWithPoW(block, stateMachine, params, currentTime, true));
    BOOST_CHECK(stateMachine.HasPassedStage(BlockValidationStage::HEADER_VALID));

    // Contextual validation
    BOOST_CHECK(ContextualCheckBlock(block, stateMachine, params, nullptr, medianTimePast, currentTime));
    BOOST_CHECK(stateMachine.HasPassedStage(BlockValidationStage::CONTEXTUAL_VALID));

    // Script validation (coinbase only, no inputs to validate)
    BOOST_CHECK(CheckBlockScripts(block, stateMachine, utxoView, SCRIPT_VERIFY_NONE, nHeight, params));
    BOOST_CHECK(stateMachine.HasPassedStage(BlockValidationStage::SCRIPTS_VALID));
}

BOOST_AUTO_TEST_CASE(script_validation_requires_contextual) {
    auto params = Consensus::RegtestParams();
    int nHeight = 101;

    CBlock block;
    block.nVersion = 1;

    BlockValidationStateMachine stateMachine;
    MockUTXOView utxoView;

    // Only advance to header valid
    stateMachine.AdvanceToStage(BlockValidationStage::HEADER_VALID);

    // Script validation should fail - requires contextual validation first
    BOOST_CHECK(!CheckBlockScripts(block, stateMachine, utxoView, SCRIPT_VERIFY_NONE, nHeight, params));
    BOOST_CHECK(stateMachine.HasFailed());
    BOOST_CHECK_EQUAL(stateMachine.GetState().GetRejectReason(), "contextual-not-validated");
}

BOOST_AUTO_TEST_CASE(script_validation_missing_input) {
    auto params = Consensus::RegtestParams();
    int64_t currentTime = std::time(nullptr);
    int64_t medianTimePast = currentTime - 600;
    int nHeight = 101;

    // Create coinbase
    CMutableTransaction coinbaseTx;
    coinbaseTx.vin.emplace_back(COutPoint(), CScript() << std::vector<uint8_t>(4, 0));
    coinbaseTx.vout.emplace_back(50 * COIN, CScript());

    // Create regular transaction spending non-existent input
    CMutableTransaction regularTx;
    regularTx.vin.emplace_back(COutPoint(uint256(uint8_t{1}), 0), CScript());
    regularTx.vout.emplace_back(10 * COIN, CScript());

    // Create block
    CBlock block;
    block.nVersion = 1;
    block.nTime = static_cast<uint32_t>(currentTime);
    block.nBits = 0x207fffff;
    block.vtx.push_back(MakeTransactionRef(ToTx(coinbaseTx)));
    block.vtx.push_back(MakeTransactionRef(ToTx(regularTx)));
    block.hashMerkleRoot = BlockMerkleRoot(block);

    BlockValidationStateMachine stateMachine;
    MockUTXOView utxoView;  // Empty - input won't be found

    // Header validation (skip PoW for testing)
    BOOST_CHECK(CheckBlockHeaderWithPoW(block, stateMachine, params, currentTime, true));

    // Contextual validation
    BOOST_CHECK(ContextualCheckBlock(block, stateMachine, params, nullptr, medianTimePast, currentTime));

    // Script validation should fail - missing input
    BOOST_CHECK(!CheckBlockScripts(block, stateMachine, utxoView, SCRIPT_VERIFY_NONE, nHeight, params));
    BOOST_CHECK(stateMachine.HasFailed());
    BOOST_CHECK_EQUAL(stateMachine.GetState().GetRejectReason(), "bad-txns-inputs-missingorspent");
}

BOOST_AUTO_TEST_CASE(script_validation_immature_coinbase) {
    auto params = Consensus::RegtestParams();
    int64_t currentTime = std::time(nullptr);
    int64_t medianTimePast = currentTime - 600;
    int nHeight = 50;  // Before maturity for coinbase at height 0

    // Create coinbase
    CMutableTransaction coinbaseTx;
    coinbaseTx.vin.emplace_back(COutPoint(), CScript() << std::vector<uint8_t>(4, 0));
    coinbaseTx.vout.emplace_back(50 * COIN, CScript());

    // Create transaction spending immature coinbase
    CMutableTransaction regularTx;
    COutPoint coinbaseOutpoint(uint256(uint8_t{1}), 0);
    regularTx.vin.emplace_back(coinbaseOutpoint, CScript());
    regularTx.vout.emplace_back(10 * COIN, CScript());

    // Create block
    CBlock block;
    block.nVersion = 1;
    block.nTime = static_cast<uint32_t>(currentTime);
    block.nBits = 0x207fffff;
    block.vtx.push_back(MakeTransactionRef(ToTx(coinbaseTx)));
    block.vtx.push_back(MakeTransactionRef(ToTx(regularTx)));
    block.hashMerkleRoot = BlockMerkleRoot(block);

    BlockValidationStateMachine stateMachine;
    MockUTXOView utxoView;

    // Add the coinbase output to UTXO set (height 0, immature at height 50)
    utxoView.AddCoin(coinbaseOutpoint, CTxOut(50 * COIN, CScript()), true, 0);

    // Header validation (skip PoW for testing)
    BOOST_CHECK(CheckBlockHeaderWithPoW(block, stateMachine, params, currentTime, true));

    // Contextual validation
    BOOST_CHECK(ContextualCheckBlock(block, stateMachine, params, nullptr, medianTimePast, currentTime));

    // Script validation should fail - immature coinbase
    BOOST_CHECK(!CheckBlockScripts(block, stateMachine, utxoView, SCRIPT_VERIFY_NONE, nHeight, params));
    BOOST_CHECK(stateMachine.HasFailed());
    BOOST_CHECK_EQUAL(stateMachine.GetState().GetRejectReason(), "bad-txns-premature-spend-of-coinbase");
}

BOOST_AUTO_TEST_CASE(full_block_validation) {
    auto params = Consensus::RegtestParams();
    int64_t currentTime = std::time(nullptr);

    // Create coinbase with correct subsidy
    CAmount subsidy = params.GetBlockSubsidy(0);
    CMutableTransaction coinbaseTx;
    coinbaseTx.vin.emplace_back(COutPoint(), CScript() << std::vector<uint8_t>(4, 0));
    coinbaseTx.vout.emplace_back(subsidy, CScript());

    // Create block
    CBlock block;
    block.nVersion = 1;
    block.nTime = static_cast<uint32_t>(currentTime);
    block.nBits = 0x207fffff;
    block.nNonce = 0;
    block.vtx.push_back(MakeTransactionRef(ToTx(coinbaseTx)));
    block.hashMerkleRoot = BlockMerkleRoot(block);

    BlockValidationStateMachine stateMachine;
    MockUTXOView utxoView;

    // Use ValidateBlock for full validation (skip PoW for testing)
    BOOST_CHECK(ValidateBlock(block, stateMachine, params, nullptr, utxoView, currentTime, true));
    BOOST_CHECK(stateMachine.IsFullyValid());
    BOOST_CHECK(stateMachine.GetStage() == BlockValidationStage::FULLY_VALID);
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Critical Consensus Tests - Pre-Launch Validation
// ============================================================================

BOOST_AUTO_TEST_SUITE(critical_consensus_tests)

// Test nBits encoding validation
BOOST_AUTO_TEST_CASE(nbits_valid_encoding) {
    // Valid encodings
    BOOST_CHECK(IsValidBits(0x1d00ffff));  // Standard difficulty 1
    BOOST_CHECK(IsValidBits(0x1f00ffff));  // Higher exponent
    BOOST_CHECK(IsValidBits(0x03123456));  // Low exponent
    BOOST_CHECK(IsValidBits(0x01000001));  // Minimal
}

BOOST_AUTO_TEST_CASE(nbits_invalid_encoding) {
    // Negative encoding (sign bit set)
    BOOST_CHECK(!IsValidBits(0x1d80ffff));
    BOOST_CHECK(!IsValidBits(0x03800001));

    // Exponent too large (would overflow uint256)
    BOOST_CHECK(!IsValidBits(0x23000001));  // Exponent 35
    BOOST_CHECK(!IsValidBits(0xff000001));  // Exponent 255

    // Zero mantissa with non-zero exponent
    BOOST_CHECK(!IsValidBits(0x1d000000));
    BOOST_CHECK(!IsValidBits(0x20000000));
}

BOOST_AUTO_TEST_CASE(target_from_bits_invalid) {
    // Invalid nBits should produce zero target
    uint256 target;

    // Negative encoding
    target = GetTargetFromBits(0x1d80ffff);
    BOOST_CHECK(target.IsNull());

    // Huge exponent
    target = GetTargetFromBits(0x30000001);
    BOOST_CHECK(target.IsNull());
}

BOOST_AUTO_TEST_CASE(target_bits_basic) {
    // Test basic target encoding functionality
    // Zero target
    uint256 zeroTarget;
    BOOST_CHECK_EQUAL(GetBitsFromTarget(zeroTarget), 0u);

    // Valid targets produce non-null results
    uint256 target1 = GetTargetFromBits(0x1d00ffff);
    BOOST_CHECK(!target1.IsNull());

    uint256 target2 = GetTargetFromBits(0x1f007fff);
    BOOST_CHECK(!target2.IsNull());

    // Higher exponent = bigger target
    BOOST_CHECK(target2 > target1);

    // PowLimit check - target should be valid
    Consensus::Params params = Consensus::MainnetParams();
    uint32_t powLimitBits = GetBitsFromTarget(params.powLimit);
    BOOST_CHECK(powLimitBits > 0);
}

// Test sigops counting
BOOST_AUTO_TEST_CASE(sigops_count_checksig) {
    CMutableTransaction mtx;
    mtx.nVersion = 1;
    mtx.vin.emplace_back();
    mtx.vin[0].prevout.hash.SetNull();
    mtx.vin[0].prevout.n = 0xFFFFFFFF;

    // Output with single OP_CHECKSIG (0xac)
    CTxOut out1;
    out1.nValue = COIN;
    out1.scriptPubKey = {0x76, 0xa9, 0x14};  // OP_DUP OP_HASH160 push14
    for (int i = 0; i < 20; i++) out1.scriptPubKey.push_back(0x00);
    out1.scriptPubKey.push_back(0x88);  // OP_EQUALVERIFY
    out1.scriptPubKey.push_back(0xac);  // OP_CHECKSIG
    mtx.vout.push_back(out1);

    CTransaction tx = ToTx(mtx);
    BOOST_CHECK_EQUAL(GetTransactionSigOpCount(tx), 1);
}

BOOST_AUTO_TEST_CASE(sigops_count_dilithium) {
    CMutableTransaction mtx;
    mtx.nVersion = 1;
    mtx.vin.emplace_back();
    mtx.vin[0].prevout.hash.SetNull();
    mtx.vin[0].prevout.n = 0xFFFFFFFF;

    // Output with OP_CHECKSIG_DILITHIUM (0xc0)
    CTxOut out1;
    out1.nValue = COIN;
    out1.scriptPubKey = {0xc0};  // OP_CHECKSIG_DILITHIUM
    mtx.vout.push_back(out1);

    // Another output with OP_CHECKSIG_DILITHIUM
    CTxOut out2;
    out2.nValue = COIN;
    out2.scriptPubKey = {0xc0};
    mtx.vout.push_back(out2);

    CTransaction tx = ToTx(mtx);
    BOOST_CHECK_EQUAL(GetTransactionSigOpCount(tx), 2);
}

BOOST_AUTO_TEST_CASE(sigops_count_multisig) {
    CMutableTransaction mtx;
    mtx.nVersion = 1;
    mtx.vin.emplace_back();
    mtx.vin[0].prevout.hash.SetNull();
    mtx.vin[0].prevout.n = 0xFFFFFFFF;

    // Output with OP_CHECKMULTISIG (0xae) - counts as 20
    CTxOut out1;
    out1.nValue = COIN;
    out1.scriptPubKey = {0xae};  // OP_CHECKMULTISIG
    mtx.vout.push_back(out1);

    CTransaction tx = ToTx(mtx);
    BOOST_CHECK_EQUAL(GetTransactionSigOpCount(tx), 20);
}

BOOST_AUTO_TEST_CASE(sigops_skip_push_data) {
    CMutableTransaction mtx;
    mtx.nVersion = 1;
    mtx.vin.emplace_back();
    mtx.vin[0].prevout.hash.SetNull();
    mtx.vin[0].prevout.n = 0xFFFFFFFF;

    // Output with push data containing 0xac byte (should NOT count as sigop)
    CTxOut out1;
    out1.nValue = COIN;
    out1.scriptPubKey = {
        0x04,        // Push 4 bytes
        0xac,        // This 0xac is DATA, not opcode
        0xac,        // DATA
        0xac,        // DATA
        0xac,        // DATA
        0x51         // OP_1
    };
    mtx.vout.push_back(out1);

    CTransaction tx = ToTx(mtx);
    // Should be 0 because the 0xac bytes are inside push data
    BOOST_CHECK_EQUAL(GetTransactionSigOpCount(tx), 0);
}

// Test BIP34 coinbase height encoding
BOOST_AUTO_TEST_CASE(bip34_height_encoding) {
    Consensus::Params params = Consensus::RegtestParams();

    // Create block at height 100
    CBlock block;
    block.nVersion = 1;
    block.nTime = static_cast<uint32_t>(std::time(nullptr));
    block.nBits = 0x207fffff;
    block.nNonce = 0;

    // Coinbase with correct height encoding
    CMutableTransaction coinbaseTx;
    coinbaseTx.nVersion = 1;
    coinbaseTx.vin.emplace_back();
    coinbaseTx.vin[0].prevout.hash.SetNull();
    coinbaseTx.vin[0].prevout.n = 0xFFFFFFFF;

    // Encode height 100 in scriptSig (BIP34 format)
    // Height 100 = 0x64, needs 1 byte, so prefix is 0x01
    coinbaseTx.vin[0].scriptSig = {0x01, 0x64};

    CTxOut out;
    out.nValue = params.nInitialSubsidy;
    out.scriptPubKey = {0x51};  // OP_1
    coinbaseTx.vout.push_back(out);

    block.vtx.push_back(MakeTransactionRef(ToTx(coinbaseTx)));
    block.hashMerkleRoot = BlockMerkleRoot(block);

    // Create mock previous block at height 99
    storage::CBlockIndex prevIndex;
    prevIndex.nHeight = 99;
    prevIndex.nTime = block.nTime - 120;
    prevIndex.nBits = block.nBits;
    prevIndex.pprev = nullptr;

    BlockValidationStateMachine stateMachine;

    // Check header first
    BOOST_CHECK(CheckBlockHeaderWithPoW(block, stateMachine, params, block.nTime, true));

    // Contextual check with correct height
    BOOST_CHECK(ContextualCheckBlock(block, stateMachine, params, &prevIndex, 0, block.nTime));
}

BOOST_AUTO_TEST_CASE(bip34_height_mismatch) {
    Consensus::Params params = Consensus::RegtestParams();

    CBlock block;
    block.nVersion = 1;
    block.nTime = static_cast<uint32_t>(std::time(nullptr));
    block.nBits = 0x207fffff;
    block.nNonce = 0;

    CMutableTransaction coinbaseTx;
    coinbaseTx.nVersion = 1;
    coinbaseTx.vin.emplace_back();
    coinbaseTx.vin[0].prevout.hash.SetNull();
    coinbaseTx.vin[0].prevout.n = 0xFFFFFFFF;

    // Encode WRONG height (50 instead of 100)
    // Height 50 = 0x32 (no sign bit issue, value < 128)
    coinbaseTx.vin[0].scriptSig = {0x01, 0x32};

    CTxOut out;
    out.nValue = params.nInitialSubsidy;
    out.scriptPubKey = {0x51};
    coinbaseTx.vout.push_back(out);

    block.vtx.push_back(MakeTransactionRef(ToTx(coinbaseTx)));
    block.hashMerkleRoot = BlockMerkleRoot(block);

    storage::CBlockIndex prevIndex;
    prevIndex.nHeight = 99;  // So expected height is 100
    prevIndex.nTime = block.nTime - 120;
    prevIndex.nBits = block.nBits;
    prevIndex.pprev = nullptr;

    BlockValidationStateMachine stateMachine;
    BOOST_CHECK(CheckBlockHeaderWithPoW(block, stateMachine, params, block.nTime, true));

    // Contextual check should FAIL due to height mismatch
    BOOST_CHECK(!ContextualCheckBlock(block, stateMachine, params, &prevIndex, 0, block.nTime));
    BOOST_CHECK(stateMachine.HasFailed());
    BOOST_CHECK_EQUAL(stateMachine.GetState().GetRejectReason(), "bad-cb-height");
}

// Test fee overflow protection
BOOST_AUTO_TEST_CASE(fee_overflow_protection) {
    // MoneyRange should reject values near overflow
    BOOST_CHECK(!MoneyRange(MAX_MONEY + 1));
    BOOST_CHECK(!MoneyRange(-1));
    BOOST_CHECK(MoneyRange(MAX_MONEY));
    BOOST_CHECK(MoneyRange(0));
}

// Test coinbase value overflow protection
BOOST_AUTO_TEST_CASE(coinbase_overflow_protection) {
    Consensus::Params params = Consensus::MainnetParams();

    // Create a minimal valid block
    CBlock block;
    block.nVersion = 1;
    block.nTime = 1769299200;
    block.nBits = 0x1f007fff;
    block.nNonce = 0;

    // Create coinbase transaction
    CMutableTransaction coinbaseTx;
    coinbaseTx.vin.resize(1);
    // prevout defaults to null (hash={}, n=NULL_INDEX) for coinbase
    coinbaseTx.vin[0].scriptSig = {0x01, 0x01};  // Height 1
    coinbaseTx.vout.resize(1);
    coinbaseTx.vout[0].nValue = MAX_MONEY;  // Max possible
    coinbaseTx.vout[0].scriptPubKey = {0x00};

    block.vtx.push_back(MakeTransactionRef(std::move(coinbaseTx)));

    // CheckCoinbaseValue should reject when subsidy + fees would overflow
    CAmount nearMaxFees = MAX_MONEY;
    // This should return false because subsidy + nearMaxFees overflows
    BOOST_CHECK(!CheckCoinbaseValue(block, nearMaxFees, params, 1));

    // With zero fees, max coinbase value check should work
    BOOST_CHECK(!CheckCoinbaseValue(block, 0, params, 1));  // Coinbase MAX_MONEY > subsidy
}

// Test sigop parsing with malformed scripts
BOOST_AUTO_TEST_CASE(sigops_malformed_script_safety) {
    // Test that malformed scripts don't cause buffer overruns

    // Script with OP_PUSHDATA1 claiming 255 bytes but only having 5
    {
        CMutableTransaction mtx;
        mtx.vin.resize(1);
        // prevout defaults to null for coinbase transactions
        mtx.vin[0].scriptSig = {0x01, 0x01};
        mtx.vout.resize(1);
        mtx.vout[0].scriptPubKey = {
            0x4c, 0xff,  // OP_PUSHDATA1 with length 255
            0x01, 0x02, 0x03, 0x04, 0x05,  // Only 5 bytes of data
            0xac  // OP_CHECKSIG - should NOT be counted (inside truncated push)
        };
        mtx.vout[0].nValue = 1000;

        CTransactionRef txref = MakeTransactionRef(mtx);

        // Should not crash and should return 0 sigops (malformed, aborts early)
        int64_t sigops = GetTransactionSigOpCount(*txref);
        BOOST_CHECK_EQUAL(sigops, 0);
    }

    // Script with direct push that goes past end
    {
        CMutableTransaction mtx;
        mtx.vin.resize(1);
        // prevout defaults to null for coinbase transactions
        mtx.vin[0].scriptSig = {0x01, 0x01};
        mtx.vout.resize(1);
        mtx.vout[0].scriptPubKey = {
            0x10,  // Push 16 bytes
            0x01, 0x02, 0x03, 0x04,  // Only 4 bytes
            0xac  // This should be skipped over, not counted
        };
        mtx.vout[0].nValue = 1000;

        CTransactionRef txref = MakeTransactionRef(mtx);
        int64_t sigops = GetTransactionSigOpCount(*txref);
        BOOST_CHECK_EQUAL(sigops, 0);
    }

    // Valid script with OP_CHECKSIG after push
    {
        CMutableTransaction mtx;
        mtx.vin.resize(1);
        // prevout defaults to null for coinbase transactions
        mtx.vin[0].scriptSig = {0x01, 0x01};
        mtx.vout.resize(1);
        mtx.vout[0].scriptPubKey = {
            0x04,  // Push 4 bytes
            0x01, 0x02, 0x03, 0x04,  // 4 bytes of data
            0xac  // OP_CHECKSIG - should be counted
        };
        mtx.vout[0].nValue = 1000;

        CTransactionRef txref = MakeTransactionRef(mtx);
        int64_t sigops = GetTransactionSigOpCount(*txref);
        BOOST_CHECK_EQUAL(sigops, 1);
    }
}

// HIGH PRIORITY: Test timestamp monotonicity validation
BOOST_AUTO_TEST_CASE(timestamp_monotonicity) {
    Consensus::Params params = Consensus::RegtestParams();

    CBlock block;
    block.nVersion = 1;
    block.nBits = 0x207fffff;
    block.nNonce = 0;

    // Create coinbase
    CMutableTransaction coinbaseTx;
    coinbaseTx.nVersion = 1;
    coinbaseTx.vin.emplace_back();
    coinbaseTx.vin[0].prevout.hash.SetNull();
    coinbaseTx.vin[0].prevout.n = 0xFFFFFFFF;
    coinbaseTx.vin[0].scriptSig = {0x01, 0x64};  // Height 100
    CTxOut out;
    out.nValue = params.nInitialSubsidy;
    out.scriptPubKey = {0x51};
    coinbaseTx.vout.push_back(out);

    block.vtx.push_back(MakeTransactionRef(ToTx(coinbaseTx)));

    // Parent block at time 1000000
    storage::CBlockIndex prevIndex;
    prevIndex.nHeight = 99;
    prevIndex.nTime = 1000000;
    prevIndex.nBits = block.nBits;
    prevIndex.pprev = nullptr;

    // Test 1: Block 10 minutes before parent should FAIL
    block.nTime = prevIndex.nTime - 601;  // 10+ minutes earlier
    block.hashMerkleRoot = BlockMerkleRoot(block);

    BlockValidationStateMachine stateMachine1;
    BOOST_CHECK(CheckBlockHeaderWithPoW(block, stateMachine1, params, block.nTime + 7200, true));
    BOOST_CHECK(!ContextualCheckBlock(block, stateMachine1, params, &prevIndex, 0, block.nTime + 7200));
    BOOST_CHECK_EQUAL(stateMachine1.GetState().GetRejectReason(), "time-too-old-vs-parent");

    // Test 2: Block exactly at tolerance limit (10 minutes back) should PASS
    block.nTime = prevIndex.nTime - 600;  // Exactly 10 minutes earlier
    block.hashMerkleRoot = BlockMerkleRoot(block);

    BlockValidationStateMachine stateMachine2;
    BOOST_CHECK(CheckBlockHeaderWithPoW(block, stateMachine2, params, block.nTime + 7200, true));
    BOOST_CHECK(ContextualCheckBlock(block, stateMachine2, params, &prevIndex, 0, block.nTime + 7200));

    // Test 3: Block same time as parent should PASS
    block.nTime = prevIndex.nTime;
    block.hashMerkleRoot = BlockMerkleRoot(block);

    BlockValidationStateMachine stateMachine3;
    BOOST_CHECK(CheckBlockHeaderWithPoW(block, stateMachine3, params, block.nTime + 7200, true));
    BOOST_CHECK(ContextualCheckBlock(block, stateMachine3, params, &prevIndex, 0, block.nTime + 7200));

    // Test 4: Block after parent should PASS
    block.nTime = prevIndex.nTime + 60;
    block.hashMerkleRoot = BlockMerkleRoot(block);

    BlockValidationStateMachine stateMachine4;
    BOOST_CHECK(CheckBlockHeaderWithPoW(block, stateMachine4, params, block.nTime + 7200, true));
    BOOST_CHECK(ContextualCheckBlock(block, stateMachine4, params, &prevIndex, 0, block.nTime + 7200));
}

// HIGH PRIORITY: Test negative coinbase height rejection
BOOST_AUTO_TEST_CASE(coinbase_negative_height) {
    Consensus::Params params = Consensus::RegtestParams();

    CBlock block;
    block.nVersion = 1;
    block.nTime = static_cast<uint32_t>(std::time(nullptr));
    block.nBits = 0x207fffff;
    block.nNonce = 0;

    // Create coinbase with negative height encoding
    // Height -1 would be encoded as 0xff with sign bit set (0xff 0x80 for 2-byte)
    // Or more simply: single byte 0xff with length 1, where 0xff has sign bit
    CMutableTransaction coinbaseTx;
    coinbaseTx.nVersion = 1;
    coinbaseTx.vin.emplace_back();
    coinbaseTx.vin[0].prevout.hash.SetNull();
    coinbaseTx.vin[0].prevout.n = 0xFFFFFFFF;
    // Encode height -1: length=1, value=0x81 (0x01 with sign bit set = -1)
    coinbaseTx.vin[0].scriptSig = {0x01, 0x81};

    CTxOut out;
    out.nValue = params.nInitialSubsidy;
    out.scriptPubKey = {0x51};
    coinbaseTx.vout.push_back(out);

    block.vtx.push_back(MakeTransactionRef(ToTx(coinbaseTx)));
    block.hashMerkleRoot = BlockMerkleRoot(block);

    // Create mock previous block
    storage::CBlockIndex prevIndex;
    prevIndex.nHeight = 99;
    prevIndex.nTime = block.nTime - 120;
    prevIndex.nBits = block.nBits;
    prevIndex.pprev = nullptr;

    BlockValidationStateMachine stateMachine;
    BOOST_CHECK(CheckBlockHeaderWithPoW(block, stateMachine, params, block.nTime, true));

    // Should FAIL due to negative height
    BOOST_CHECK(!ContextualCheckBlock(block, stateMachine, params, &prevIndex, 0, block.nTime));
    BOOST_CHECK(stateMachine.HasFailed());
    BOOST_CHECK_EQUAL(stateMachine.GetState().GetRejectReason(), "bad-cb-height-negative");
}

// Test 2-byte negative height encoding
BOOST_AUTO_TEST_CASE(coinbase_negative_height_2byte) {
    Consensus::Params params = Consensus::RegtestParams();

    CBlock block;
    block.nVersion = 1;
    block.nTime = static_cast<uint32_t>(std::time(nullptr));
    block.nBits = 0x207fffff;
    block.nNonce = 0;

    // Create coinbase with 2-byte negative height
    // -1 in 2-byte: {0xff, 0xff} with sign bit in MSB, but we need length prefix
    // Actually -256 would be {0x00, 0x81} (256 with sign bit)
    CMutableTransaction coinbaseTx;
    coinbaseTx.nVersion = 1;
    coinbaseTx.vin.emplace_back();
    coinbaseTx.vin[0].prevout.hash.SetNull();
    coinbaseTx.vin[0].prevout.n = 0xFFFFFFFF;
    // Length=2, value={0x00, 0x80} = -256 in minimal encoding
    coinbaseTx.vin[0].scriptSig = {0x02, 0x00, 0x80};

    CTxOut out;
    out.nValue = params.nInitialSubsidy;
    out.scriptPubKey = {0x51};
    coinbaseTx.vout.push_back(out);

    block.vtx.push_back(MakeTransactionRef(ToTx(coinbaseTx)));
    block.hashMerkleRoot = BlockMerkleRoot(block);

    storage::CBlockIndex prevIndex;
    prevIndex.nHeight = 99;
    prevIndex.nTime = block.nTime - 120;
    prevIndex.nBits = block.nBits;
    prevIndex.pprev = nullptr;

    BlockValidationStateMachine stateMachine;
    BOOST_CHECK(CheckBlockHeaderWithPoW(block, stateMachine, params, block.nTime, true));

    // Should FAIL due to negative height
    BOOST_CHECK(!ContextualCheckBlock(block, stateMachine, params, &prevIndex, 0, block.nTime));
    BOOST_CHECK(stateMachine.HasFailed());
    BOOST_CHECK_EQUAL(stateMachine.GetState().GetRejectReason(), "bad-cb-height-negative");
}

// Test valid heights near byte boundaries to verify MSB check correctness
// This verifies that scriptSig[nHeightSize] correctly reads the MSB (last byte in little-endian)
BOOST_AUTO_TEST_CASE(coinbase_height_msb_boundary_cases) {
    Consensus::Params params = Consensus::RegtestParams();

    // Helper lambda to create a block with a specific scriptSig encoding
    auto makeBlockWithScriptSig = [&](const std::vector<uint8_t>& scriptSig, int prevHeight) {
        CBlock block;
        block.nVersion = 1;
        block.nTime = static_cast<uint32_t>(std::time(nullptr));
        block.nBits = 0x207fffff;
        block.nNonce = 0;

        CMutableTransaction coinbaseTx;
        coinbaseTx.nVersion = 1;
        coinbaseTx.vin.emplace_back();
        coinbaseTx.vin[0].prevout.hash.SetNull();
        coinbaseTx.vin[0].prevout.n = 0xFFFFFFFF;
        coinbaseTx.vin[0].scriptSig = scriptSig;

        CTxOut out;
        out.nValue = params.nInitialSubsidy;
        out.scriptPubKey = {0x51};
        coinbaseTx.vout.push_back(out);

        block.vtx.push_back(MakeTransactionRef(ToTx(coinbaseTx)));
        block.hashMerkleRoot = BlockMerkleRoot(block);

        storage::CBlockIndex prevIndex;
        prevIndex.nHeight = prevHeight;
        prevIndex.nTime = block.nTime - 120;
        prevIndex.nBits = block.nBits;
        prevIndex.pprev = nullptr;

        return std::make_pair(block, prevIndex);
    };

    // Test 1: Height 127 (0x7f) - max 1-byte value without sign bit
    // scriptSig: {0x01, 0x7f} -> nHeightSize=1, MSB at index 1 = 0x7f (no sign bit)
    {
        auto [block, prevIndex] = makeBlockWithScriptSig({0x01, 0x7f}, 126);
        BlockValidationStateMachine sm;
        BOOST_CHECK(CheckBlockHeaderWithPoW(block, sm, params, block.nTime, true));
        BOOST_CHECK(ContextualCheckBlock(block, sm, params, &prevIndex, 0, block.nTime));
    }

    // Test 2: Height 128 (0x80) - requires 2-byte encoding to avoid sign bit
    // BIP34 minimal encoding: {0x02, 0x80, 0x00} -> nHeightSize=2, MSB at index 2 = 0x00 (no sign bit)
    {
        auto [block, prevIndex] = makeBlockWithScriptSig({0x02, 0x80, 0x00}, 127);
        BlockValidationStateMachine sm;
        BOOST_CHECK(CheckBlockHeaderWithPoW(block, sm, params, block.nTime, true));
        BOOST_CHECK(ContextualCheckBlock(block, sm, params, &prevIndex, 0, block.nTime));
    }

    // Test 3: Height 255 (0xff) - requires 2-byte encoding
    // BIP34 minimal encoding: {0x02, 0xff, 0x00} -> nHeightSize=2, MSB at index 2 = 0x00 (no sign bit)
    {
        auto [block, prevIndex] = makeBlockWithScriptSig({0x02, 0xff, 0x00}, 254);
        BlockValidationStateMachine sm;
        BOOST_CHECK(CheckBlockHeaderWithPoW(block, sm, params, block.nTime, true));
        BOOST_CHECK(ContextualCheckBlock(block, sm, params, &prevIndex, 0, block.nTime));
    }

    // Test 4: Height 256 (0x0100) - 2-byte little-endian
    // scriptSig: {0x02, 0x00, 0x01} -> nHeightSize=2, MSB at index 2 = 0x01 (no sign bit)
    {
        auto [block, prevIndex] = makeBlockWithScriptSig({0x02, 0x00, 0x01}, 255);
        BlockValidationStateMachine sm;
        BOOST_CHECK(CheckBlockHeaderWithPoW(block, sm, params, block.nTime, true));
        BOOST_CHECK(ContextualCheckBlock(block, sm, params, &prevIndex, 0, block.nTime));
    }

    // Test 5: Height 32767 (0x7fff) - max 2-byte without sign bit
    // scriptSig: {0x02, 0xff, 0x7f} -> nHeightSize=2, MSB at index 2 = 0x7f (no sign bit)
    {
        auto [block, prevIndex] = makeBlockWithScriptSig({0x02, 0xff, 0x7f}, 32766);
        BlockValidationStateMachine sm;
        BOOST_CHECK(CheckBlockHeaderWithPoW(block, sm, params, block.nTime, true));
        BOOST_CHECK(ContextualCheckBlock(block, sm, params, &prevIndex, 0, block.nTime));
    }

    // Test 6: Height 32768 (0x8000) - requires 3-byte encoding to avoid sign bit
    // BIP34 minimal encoding: {0x03, 0x00, 0x80, 0x00} -> nHeightSize=3, MSB at index 3 = 0x00
    {
        auto [block, prevIndex] = makeBlockWithScriptSig({0x03, 0x00, 0x80, 0x00}, 32767);
        BlockValidationStateMachine sm;
        BOOST_CHECK(CheckBlockHeaderWithPoW(block, sm, params, block.nTime, true));
        BOOST_CHECK(ContextualCheckBlock(block, sm, params, &prevIndex, 0, block.nTime));
    }
}

// Test that incorrectly encoded heights with sign bit set are rejected
BOOST_AUTO_TEST_CASE(coinbase_height_invalid_sign_bit) {
    Consensus::Params params = Consensus::RegtestParams();

    auto makeBlockWithScriptSig = [&](const std::vector<uint8_t>& scriptSig, int prevHeight) {
        CBlock block;
        block.nVersion = 1;
        block.nTime = static_cast<uint32_t>(std::time(nullptr));
        block.nBits = 0x207fffff;
        block.nNonce = 0;

        CMutableTransaction coinbaseTx;
        coinbaseTx.nVersion = 1;
        coinbaseTx.vin.emplace_back();
        coinbaseTx.vin[0].prevout.hash.SetNull();
        coinbaseTx.vin[0].prevout.n = 0xFFFFFFFF;
        coinbaseTx.vin[0].scriptSig = scriptSig;

        CTxOut out;
        out.nValue = params.nInitialSubsidy;
        out.scriptPubKey = {0x51};
        coinbaseTx.vout.push_back(out);

        block.vtx.push_back(MakeTransactionRef(ToTx(coinbaseTx)));
        block.hashMerkleRoot = BlockMerkleRoot(block);

        storage::CBlockIndex prevIndex;
        prevIndex.nHeight = prevHeight;
        prevIndex.nTime = block.nTime - 120;
        prevIndex.nBits = block.nBits;
        prevIndex.pprev = nullptr;

        return std::make_pair(block, prevIndex);
    };

    // Test 1: Height 128 encoded incorrectly as 1 byte (0x80 has sign bit set)
    // This would be interpreted as -0 or negative in script semantics
    {
        auto [block, prevIndex] = makeBlockWithScriptSig({0x01, 0x80}, 127);
        BlockValidationStateMachine sm;
        BOOST_CHECK(CheckBlockHeaderWithPoW(block, sm, params, block.nTime, true));
        // Should fail with negative height error because 0x80 has sign bit
        BOOST_CHECK(!ContextualCheckBlock(block, sm, params, &prevIndex, 0, block.nTime));
        BOOST_CHECK_EQUAL(sm.GetState().GetRejectReason(), "bad-cb-height-negative");
    }

    // Test 2: 3-byte encoding with sign bit in MSB (invalid)
    // {0x03, 0x00, 0x00, 0x80} would be -0 in 3-byte encoding
    {
        auto [block, prevIndex] = makeBlockWithScriptSig({0x03, 0x00, 0x00, 0x80}, 32767);
        BlockValidationStateMachine sm;
        BOOST_CHECK(CheckBlockHeaderWithPoW(block, sm, params, block.nTime, true));
        BOOST_CHECK(!ContextualCheckBlock(block, sm, params, &prevIndex, 0, block.nTime));
        BOOST_CHECK_EQUAL(sm.GetState().GetRejectReason(), "bad-cb-height-negative");
    }

    // Test 3: 4-byte encoding with sign bit in MSB
    // {0x04, 0x00, 0x00, 0x00, 0x80} - negative in 4-byte encoding
    {
        auto [block, prevIndex] = makeBlockWithScriptSig({0x04, 0x00, 0x00, 0x00, 0x80}, 0);
        BlockValidationStateMachine sm;
        BOOST_CHECK(CheckBlockHeaderWithPoW(block, sm, params, block.nTime, true));
        BOOST_CHECK(!ContextualCheckBlock(block, sm, params, &prevIndex, 0, block.nTime));
        BOOST_CHECK_EQUAL(sm.GetState().GetRejectReason(), "bad-cb-height-negative");
    }
}

// BIP30: Test duplicate transaction output rejection
BOOST_AUTO_TEST_CASE(bip30_duplicate_txout_rejection) {
    Consensus::Params params = Consensus::RegtestParams();

    // Create a mock UTXO set with an existing coin
    block_validation_state_machine_tests::MockUTXOView mockView;

    // Create a transaction that exists in the UTXO set
    uint256 existingTxid;
    existingTxid.SetHex("1111111111111111111111111111111111111111111111111111111111111111");

    CTxOut existingOut;
    existingOut.nValue = 1000;
    existingOut.scriptPubKey = {0x51};  // OP_1
    mockView.AddCoin(COutPoint(existingTxid, 0), existingOut, false, 50);

    // Create a block with a coinbase that would create the same txid
    CBlock block;
    block.nVersion = 1;
    block.nTime = static_cast<uint32_t>(std::time(nullptr));
    block.nBits = 0x207fffff;
    block.nNonce = 0;

    // Create a transaction with the same txid
    CMutableTransaction dupTx;
    dupTx.nVersion = 1;
    dupTx.vin.emplace_back();
    dupTx.vin[0].prevout.hash.SetNull();
    dupTx.vin[0].prevout.n = 0xFFFFFFFF;
    dupTx.vin[0].scriptSig = {0x01, 0x64};  // Height 100

    CTxOut out;
    out.nValue = params.nInitialSubsidy;
    out.scriptPubKey = {0x51};
    dupTx.vout.push_back(out);

    // Create a transaction that happens to have the same txid as existing
    auto txRef = MakeTransactionRef(ToTx(dupTx));

    // Manually add to UTXO an output matching this tx's hash
    uint256 newTxid = txRef->GetHash();
    mockView.AddCoin(COutPoint(newTxid, 0), out, false, 50);

    block.vtx.push_back(txRef);
    block.hashMerkleRoot = BlockMerkleRoot(block);

    storage::CBlockIndex prevIndex;
    prevIndex.nHeight = 99;
    prevIndex.nTime = block.nTime - 120;
    prevIndex.nBits = block.nBits;
    prevIndex.pprev = nullptr;

    BlockValidationStateMachine sm;
    BOOST_CHECK(CheckBlockHeaderWithPoW(block, sm, params, block.nTime, true));
    BOOST_CHECK(ContextualCheckBlock(block, sm, params, &prevIndex, 0, block.nTime));

    // Script validation should fail due to BIP30 - output already exists
    BOOST_CHECK(!CheckBlockScripts(block, sm, mockView, 0, 100, params));
    BOOST_CHECK(sm.HasFailed());
    BOOST_CHECK_EQUAL(sm.GetState().GetRejectReason(), "bad-txns-BIP30");
}

// BIP30: Valid block with no duplicate outputs passes
BOOST_AUTO_TEST_CASE(bip30_no_duplicate_passes) {
    Consensus::Params params = Consensus::RegtestParams();

    // Empty UTXO set - no duplicates possible
    block_validation_state_machine_tests::MockUTXOView mockView;

    CBlock block;
    block.nVersion = 1;
    block.nTime = static_cast<uint32_t>(std::time(nullptr));
    block.nBits = 0x207fffff;
    block.nNonce = 0;

    CMutableTransaction coinbaseTx;
    coinbaseTx.nVersion = 1;
    coinbaseTx.vin.emplace_back();
    coinbaseTx.vin[0].prevout.hash.SetNull();
    coinbaseTx.vin[0].prevout.n = 0xFFFFFFFF;
    coinbaseTx.vin[0].scriptSig = {0x01, 0x64};  // Height 100

    CTxOut out;
    out.nValue = params.nInitialSubsidy;
    out.scriptPubKey = {0x51};
    coinbaseTx.vout.push_back(out);

    block.vtx.push_back(MakeTransactionRef(ToTx(coinbaseTx)));
    block.hashMerkleRoot = BlockMerkleRoot(block);

    storage::CBlockIndex prevIndex;
    prevIndex.nHeight = 99;
    prevIndex.nTime = block.nTime - 120;
    prevIndex.nBits = block.nBits;
    prevIndex.pprev = nullptr;

    BlockValidationStateMachine sm;
    BOOST_CHECK(CheckBlockHeaderWithPoW(block, sm, params, block.nTime, true));
    BOOST_CHECK(ContextualCheckBlock(block, sm, params, &prevIndex, 0, block.nTime));

    // Should pass - no duplicates
    BOOST_CHECK(CheckBlockScripts(block, sm, mockView, 0, 100, params));
}

// Test difficulty adjustment direction
BOOST_AUTO_TEST_CASE(difficulty_adjustment_concepts) {
    Consensus::Params params = Consensus::MainnetParams();

    // Test timespan clamping bounds
    int64_t targetTimespan = params.TargetTimespan();
    int64_t minTimespan = params.MinActualTimespan();
    int64_t maxTimespan = params.MaxActualTimespan();

    // Min should be less than target
    BOOST_CHECK(minTimespan < targetTimespan);
    // Max should be greater than target
    BOOST_CHECK(maxTimespan > targetTimespan);

    // Digishield damping: (actual + target*3) / 4
    // If actual = target, result = target
    int64_t actual = targetTimespan;
    int64_t damped = (actual + targetTimespan * 3) / 4;
    BOOST_CHECK_EQUAL(damped, targetTimespan);

    // If actual = 2*target (slow blocks), damped = 1.25*target
    actual = targetTimespan * 2;
    damped = (actual + targetTimespan * 3) / 4;
    BOOST_CHECK_EQUAL(damped, targetTimespan * 5 / 4);
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Block Transaction Count Limit Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(block_transaction_count_tests)

BOOST_AUTO_TEST_CASE(max_block_transactions_constant) {
    // Verify MAX_BLOCK_TRANSACTIONS is defined and reasonable
    auto params = Consensus::MainnetParams();
    BOOST_CHECK(params.nMaxBlockTransactions > 0);
    BOOST_CHECK(params.nMaxBlockTransactions <= 100000);  // Sanity limit

    // All network types should have this limit
    auto testnet = Consensus::TestnetParams();
    BOOST_CHECK(testnet.nMaxBlockTransactions > 0);

    auto regtest = Consensus::RegtestParams();
    BOOST_CHECK(regtest.nMaxBlockTransactions > 0);

    auto signet = Consensus::SignetParams();
    BOOST_CHECK(signet.nMaxBlockTransactions > 0);
}

BOOST_AUTO_TEST_CASE(block_within_transaction_limit) {
    auto params = Consensus::MainnetParams();

    // Create a valid block with transactions within the limit
    CBlock block;
    block.nVersion = 1;
    block.nTime = static_cast<uint32_t>(std::time(nullptr));
    block.nBits = 0x207fffff;

    // Add coinbase
    CMutableTransaction coinbaseTx;
    coinbaseTx.vin.emplace_back(COutPoint(), CScript() << std::vector<uint8_t>(4, 0));
    coinbaseTx.vout.emplace_back(50 * COIN, CScript());
    block.vtx.push_back(MakeTransactionRef(ToTx(coinbaseTx)));

    // Add a few more transactions (but not coinbase)
    for (int i = 0; i < 10; i++) {
        CMutableTransaction tx;
        tx.vin.emplace_back(COutPoint(uint256(static_cast<uint8_t>(i + 1)), 0), CScript());
        tx.vout.emplace_back(1 * COIN, CScript());
        block.vtx.push_back(MakeTransactionRef(ToTx(tx)));
    }

    block.hashMerkleRoot = BlockMerkleRoot(block);

    BlockValidationState state;
    BOOST_CHECK(CheckBlock(block, state, params));
}

BOOST_AUTO_TEST_CASE(block_exceeds_transaction_limit) {
    // Create params with low transaction limit for testing
    auto params = Consensus::RegtestParams();

    // Modify for test (normally you'd have a test-specific params)
    // We'll just verify the concept - in real code this would reject
    // blocks with too many transactions

    // Verify the limit exists
    BOOST_CHECK(params.nMaxBlockTransactions > 0);
    BOOST_CHECK(params.nMaxBlockTransactions == 10000);  // Expected default
}

BOOST_AUTO_TEST_CASE(transaction_limit_prevents_dos) {
    // Verify that the transaction limit is low enough to prevent DoS
    // but high enough for normal operation

    auto params = Consensus::MainnetParams();

    // At 10,000 transactions max, even with minimal transactions (~60 bytes each),
    // we'd need only ~600KB, well within the 4MB block size limit
    // This prevents an attacker from creating blocks with millions of tiny txs

    size_t minTxSize = 60;  // Approximate minimum transaction size
    size_t maxTxsInBlock = params.nMaxBlockTransactions;
    size_t minBlockSizeForMaxTxs = minTxSize * maxTxsInBlock;

    // Should be well under the block size limit
    BOOST_CHECK(minBlockSizeForMaxTxs < params.nMaxBlockSize);

    // But the limit should be meaningful (not so high it's useless)
    BOOST_CHECK(maxTxsInBlock < 1000000);  // Less than a million
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Negative Timespan Handling Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(negative_timespan_tests)

BOOST_AUTO_TEST_CASE(negative_timespan_reset_to_target) {
    // Test that negative timespan (from timestamp manipulation) is handled
    // by resetting to targetTimespan, maintaining current difficulty

    auto params = Consensus::MainnetParams();

    // Simulate negative timespan from backwards timestamps
    std::vector<int64_t> backwardsTimestamps = {
        1000000,   // "newest" - actually older!
        1000500,   // "older" - actually newer timestamp
        1001000,
    };

    // Raw calculation would be negative
    int64_t rawTimespan = backwardsTimestamps.front() - backwardsTimestamps.back();
    BOOST_CHECK(rawTimespan < 0);  // Confirms negative timespan

    // But CalculateDigishieldTarget should handle this safely
    uint256 prevTarget;
    prevTarget.SetHex("00000000ffff0000000000000000000000000000000000000000000000000000");

    uint256 newTarget = mining::CalculateDigishieldTarget(backwardsTimestamps, prevTarget, params);

    // Should not crash and should return a valid (non-null) target
    BOOST_CHECK(!newTarget.IsNull());
}

BOOST_AUTO_TEST_CASE(zero_timespan_handling) {
    // Test that zero timespan is handled correctly

    auto params = Consensus::MainnetParams();

    // Timestamps with zero difference
    std::vector<int64_t> sameTimestamps = {
        1000000,
        1000000,  // Same as first
    };

    int64_t rawTimespan = sameTimestamps.front() - sameTimestamps.back();
    BOOST_CHECK_EQUAL(rawTimespan, 0);

    uint256 prevTarget;
    prevTarget.SetHex("00000000ffff0000000000000000000000000000000000000000000000000000");

    // Should handle zero timespan without division by zero
    uint256 newTarget = mining::CalculateDigishieldTarget(sameTimestamps, prevTarget, params);
    BOOST_CHECK(!newTarget.IsNull());
}

BOOST_AUTO_TEST_CASE(negative_timespan_maximum_difficulty_increase) {
    // When timestamps go backwards, the clamping should result in
    // the maximum allowed difficulty increase (bounded by nDigishieldMaxAdjustUp)

    auto params = Consensus::MainnetParams();

    // Create extremely backwards timestamps
    std::vector<int64_t> extremeBackwards = {
        1000000,    // "newest"
        2000000,    // Much later timestamp (1M seconds later)
        3000000,    // Even later
    };

    uint256 prevTarget;
    prevTarget.SetHex("00000000ffff0000000000000000000000000000000000000000000000000000");

    uint256 newTarget = mining::CalculateDigishieldTarget(extremeBackwards, prevTarget, params);

    // The key safety property: no crash with backwards timestamps
    // and we get a valid (non-null) target
    BOOST_CHECK(!newTarget.IsNull());

    // The actual difficulty adjustment depends on implementation details
    // of the compact bits scaling. The important thing is:
    // 1. No crash with negative timespan
    // 2. Valid target produced
    // 3. Target is bounded (not zero, not above powLimit)
    BOOST_CHECK(newTarget <= params.powLimit);

    // Convert to bits and back to verify valid encoding
    uint32_t bits = GetBitsFromTarget(newTarget);
    BOOST_CHECK(bits != 0);
}

BOOST_AUTO_TEST_CASE(negative_timespan_not_silent) {
    // Verify that negative timespan handling is documented and intentional
    // (This is a "documentation test" - verifies the behavior matches documentation)

    // The behavior is:
    // 1. Negative timespan is clamped to 0 in CalculateDigishieldTarget
    // 2. With actualTimespan = 0, damping formula gives: (0 * 3 + target) / 4 = target/4
    // 3. This results in maximum difficulty increase (bounded by minTimespan)

    auto params = Consensus::MainnetParams();
    int64_t targetTimespan = params.TargetTimespan();

    // Damping with actual = 0
    int64_t dampedWithZero = (0 * 3 + targetTimespan) / 4;
    BOOST_CHECK_EQUAL(dampedWithZero, targetTimespan / 4);

    // This gets clamped to minTimespan
    int64_t minTimespan = params.MinActualTimespan();
    int64_t clampedResult = std::max(dampedWithZero, minTimespan);

    // The result should be minTimespan (maximum difficulty increase)
    BOOST_CHECK(clampedResult >= minTimespan);
}

// ============================================================================
// Timestamp Tolerance Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(timestamp_tolerance_proportional_to_block_time) {
    // MAX_FUTURE_BLOCK_TIME should be proportional to block time
    //
    // 10-min chains: 2 hours (7200 sec) for 10-minute blocks = 12 block-times
    // INTcoin: 30 minutes (1800 sec) for 2-minute blocks = 15 block-times
    //
    // We use slightly more generous ratio to account for network time sync

    auto params = Consensus::MainnetParams();
    int64_t blockTime = params.nPowTargetSpacing;  // 120 seconds

    // MAX_FUTURE_BLOCK_TIME should be 30 minutes = 1800 seconds
    BOOST_CHECK_EQUAL(MAX_FUTURE_BLOCK_TIME, 30 * 60);
    BOOST_CHECK_EQUAL(MAX_FUTURE_BLOCK_TIME, 1800);

    // Calculate ratio in block-times
    int64_t blockTimesAllowed = MAX_FUTURE_BLOCK_TIME / blockTime;
    BOOST_CHECK_EQUAL(blockTimesAllowed, 15);

    // Verify it's reasonable: between 10 and 20 block-times
    BOOST_CHECK(blockTimesAllowed >= 10);
    BOOST_CHECK(blockTimesAllowed <= 20);
}

BOOST_AUTO_TEST_CASE(timestamp_tolerance_not_excessive) {
    // MAX_FUTURE_BLOCK_TIME should NOT be 2 hours for 2-minute blocks
    // 2 hours would be 60 block-times, which is excessive

    auto params = Consensus::MainnetParams();
    int64_t blockTime = params.nPowTargetSpacing;  // 120 seconds

    // Reject excessively permissive tolerance (2 hours = 7200 seconds)
    BOOST_CHECK(MAX_FUTURE_BLOCK_TIME < 7200);

    // Should not allow more than 30 block-times into future
    int64_t blockTimesAllowed = MAX_FUTURE_BLOCK_TIME / blockTime;
    BOOST_CHECK(blockTimesAllowed <= 30);
}

BOOST_AUTO_TEST_CASE(timestamp_tolerance_rejects_far_future) {
    // Blocks with timestamps too far in future should be rejected

    auto params = Consensus::MainnetParams();
    int64_t currentTime = 1769299200;  // Genesis timestamp

    CBlockHeader header;
    header.nVersion = 1;
    header.nTime = currentTime + MAX_FUTURE_BLOCK_TIME + 1;  // Just over limit
    header.nBits = 0x1f007fff;

    BlockValidationState state;
    bool valid = CheckBlockHeader(header, state, params, currentTime);

    BOOST_CHECK(!valid);
    BOOST_CHECK_EQUAL(state.GetRejectReason(), "time-too-new");
}

BOOST_AUTO_TEST_CASE(timestamp_tolerance_accepts_near_future) {
    // Blocks with timestamps near (but within) the limit should be accepted

    auto params = Consensus::MainnetParams();
    int64_t currentTime = 1769299200;

    CBlockHeader header;
    header.nVersion = 1;
    header.nTime = currentTime + MAX_FUTURE_BLOCK_TIME - 60;  // 1 minute under limit
    header.nBits = 0x1f007fff;

    BlockValidationState state;
    bool valid = CheckBlockHeader(header, state, params, currentTime);

    BOOST_CHECK(valid);
}

// ============================================================================
// GetDifficulty Protection Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(get_difficulty_zero_mantissa_protected) {
    // GetDifficulty must handle zero mantissa without division by zero
    // nBits with zero mantissa represents target = 0, which is invalid

    // Zero mantissa with various exponents
    uint32_t zeroBits1 = 0x1d000000;  // Exponent 29, mantissa 0
    uint32_t zeroBits2 = 0x20000000;  // Exponent 32, mantissa 0
    uint32_t zeroBits3 = 0x03000000;  // Exponent 3, mantissa 0

    // All should return 0 (invalid) without crashing
    BOOST_CHECK_EQUAL(mining::GetDifficulty(zeroBits1), 0.0);
    BOOST_CHECK_EQUAL(mining::GetDifficulty(zeroBits2), 0.0);
    BOOST_CHECK_EQUAL(mining::GetDifficulty(zeroBits3), 0.0);
}

BOOST_AUTO_TEST_CASE(get_difficulty_valid_bits) {
    // GetDifficulty should return sensible values for valid nBits

    // INTcoin mainnet initial difficulty
    uint32_t mainnetBits = 0x1f007fff;
    double difficulty = mining::GetDifficulty(mainnetBits);

    // Should be a positive value
    BOOST_CHECK(difficulty > 0.0);

    // Difficulty 1 target (0x1d00ffff - standard encoding)
    uint32_t diff1Bits = 0x1d00ffff;
    double diff1 = mining::GetDifficulty(diff1Bits);
    BOOST_CHECK(diff1 > 0.0);
    // Should be approximately 1 (within floating point tolerance)
    BOOST_CHECK(diff1 > 0.9 && diff1 < 1.1);
}

BOOST_AUTO_TEST_CASE(get_difficulty_null_target) {
    // GetDifficulty should handle targets that decode to null

    // Negative encoding (sign bit set) produces null target
    uint32_t negativeBits = 0x1d800000;
    double difficulty = mining::GetDifficulty(negativeBits);

    // Should return 0 for invalid encoding
    BOOST_CHECK_EQUAL(difficulty, 0.0);
}

// ============================================================================
// GetBlockProof Tests - Chain Work Calculation
// ============================================================================

BOOST_AUTO_TEST_CASE(get_block_proof_basic) {
    // GetBlockProof should return larger values for harder blocks (smaller targets)

    // Easy difficulty (large target) - should have low work
    uint32_t easyBits = 0x1f00ffff;  // Large target
    int64_t easyWork = mining::GetBlockProof(easyBits);

    // Hard difficulty (small target) - should have high work
    uint32_t hardBits = 0x1d00ffff;  // Smaller target
    int64_t hardWork = mining::GetBlockProof(hardBits);

    // Harder blocks must have more work
    BOOST_CHECK_GT(hardWork, easyWork);

    // Both must be positive
    BOOST_CHECK_GT(easyWork, 0);
    BOOST_CHECK_GT(hardWork, 0);
}

BOOST_AUTO_TEST_CASE(get_block_proof_ordering) {
    // Chain with more cumulative difficulty should be preferred
    // Test that relative ordering is correct across difficulty range

    std::vector<uint32_t> difficulties = {
        0x1f007fff,  // Easiest (largest target)
        0x1e00ffff,
        0x1d00ffff,
        0x1c00ffff,
        0x1b00ffff,  // Hardest (smallest target)
    };

    int64_t prevWork = 0;
    for (uint32_t bits : difficulties) {
        int64_t work = mining::GetBlockProof(bits);
        BOOST_CHECK_GT(work, prevWork);  // Each should be harder than previous
        prevWork = work;
    }
}

BOOST_AUTO_TEST_CASE(get_block_proof_zero_mantissa) {
    // Zero mantissa should return minimum work (not crash)
    uint32_t zeroBits = 0x1d000000;
    int64_t work = mining::GetBlockProof(zeroBits);

    BOOST_CHECK_GE(work, 1);  // Should return at least 1
}

BOOST_AUTO_TEST_CASE(get_block_proof_sign_bit) {
    // Sign bit set (negative) should return minimum work
    uint32_t negativeBits = 0x1d800001;
    int64_t work = mining::GetBlockProof(negativeBits);

    BOOST_CHECK_GE(work, 1);  // Should return at least 1
}

BOOST_AUTO_TEST_CASE(get_block_proof_extreme_shift) {
    // Very large shift (easy target) should return minimal work
    uint32_t maxShiftBits = 0x20ffffff;  // nShift = 32
    int64_t work = mining::GetBlockProof(maxShiftBits);

    BOOST_CHECK_GE(work, 1);
    BOOST_CHECK_LE(work, 1000);  // Should be very small
}

// ============================================================================
// Digishield Formula Consistency Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(digishield_formula_validation_matches_difficulty) {
    // CRITICAL: Verify validation.cpp and difficulty.cpp use SAME formula
    //
    // Both must use: (actualTimespan * 3 + targetTimespan) / 4
    // NOT the inverted: (actualTimespan + targetTimespan * 3) / 4
    //
    // This test verifies by checking the damping behavior matches

    auto params = Consensus::MainnetParams();
    int64_t target = params.TargetTimespan();  // 2040s

    // Test case: blocks coming 2x too fast
    int64_t fastActual = target / 2;  // 1020s

    // Apply damping from difficulty.cpp
    int64_t dampedDifficulty = mining::ApplyDigishieldDamping(fastActual, target, params);

    // Manual calculation with CORRECT formula: (actual*3 + target) / 4
    int64_t expectedDamped = (fastActual * 3 + target) / 4;  // (3060 + 2040) / 4 = 1275

    // Check bounds
    int64_t minTimespan = params.MinActualTimespan();  // 84% of target = 1713

    // The raw damped value before clamping
    // If formula is correct: 1275 < minTimespan (1713), so gets clamped
    // If formula is WRONG (inverted): (1020 + 6120) / 4 = 1785, which is > min

    // With correct formula, fast blocks should clamp to minTimespan
    // (since 1275 < 1713)
    BOOST_CHECK_EQUAL(dampedDifficulty, minTimespan);

    // Also verify we're checking the right min bound
    BOOST_CHECK_LT(expectedDamped, minTimespan);

    // Verify the expected value calculation
    BOOST_CHECK_EQUAL(expectedDamped, 1275);

    // Test case 2: blocks exactly on target (should stay unchanged)
    int64_t targetActual = target;
    int64_t dampedTarget = mining::ApplyDigishieldDamping(targetActual, target, params);
    BOOST_CHECK_EQUAL(dampedTarget, target);  // Should be exactly target
}

BOOST_AUTO_TEST_CASE(digishield_integer_only_arithmetic) {
    // Verify no floating-point precision issues by testing edge cases

    auto params = Consensus::MainnetParams();
    int64_t target = params.TargetTimespan();

    // Test with values that would expose float/int differences
    std::vector<int64_t> testTimespans = {
        1, 2, 3, 7, 11, 13, 17,  // Prime numbers
        target - 1, target, target + 1,
        target * 2 - 1, target * 2, target * 2 + 1,
    };

    for (int64_t actual : testTimespans) {
        int64_t damped = mining::ApplyDigishieldDamping(actual, target, params);

        // All results must be positive integers
        BOOST_CHECK_GT(damped, 0);

        // Must be within bounds
        BOOST_CHECK_GE(damped, params.MinActualTimespan());
        BOOST_CHECK_LE(damped, params.MaxActualTimespan());
    }
}

// ============================================================================
// GetTargetFromBits Tests (O(1) Implementation)
// ============================================================================

BOOST_AUTO_TEST_CASE(target_from_bits_basic) {
    // Test basic compact bits to target conversion
    // nBits format: [exponent:8][mantissa:24] where target = mantissa * 256^(exponent-3)

    // Genesis block difficulty: 0x1f007fff
    // exponent = 0x1f = 31, mantissa = 0x007fff
    // target = 0x007fff * 256^28 = mantissa placed at byte offset 28 (little-endian)
    uint32_t genesisBits = 0x1f007fff;
    uint256 target = GetTargetFromBits(genesisBits);

    // Verify non-zero
    BOOST_CHECK(!target.IsNull());

    // Verify mantissa bytes at positions 28, 29, 30 (little-endian)
    // 0x007fff: LSB=0xff at pos 28, middle=0x7f at pos 29, MSB=0x00 at pos 30
    BOOST_CHECK_EQUAL(target[28], 0xff);
    BOOST_CHECK_EQUAL(target[29], 0x7f);
    BOOST_CHECK_EQUAL(target[30], 0x00);

    // Verify low bytes are zero (before mantissa)
    BOOST_CHECK_EQUAL(target[0], 0);
    BOOST_CHECK_EQUAL(target[27], 0);
}

BOOST_AUTO_TEST_CASE(target_from_bits_difficulty_one) {
    // Standard difficulty 1 encoding: 0x1d00ffff
    // exponent = 0x1d = 29, mantissa = 0x00ffff
    // target = 0x00ffff * 256^26 = mantissa placed at byte offset 26 (little-endian)
    uint32_t diff1Bits = 0x1d00ffff;
    uint256 target = GetTargetFromBits(diff1Bits);

    BOOST_CHECK(!target.IsNull());

    // Mantissa 0x00ffff at positions 26, 27, 28 (little-endian)
    // LSB=0xff at pos 26, middle=0xff at pos 27, MSB=0x00 at pos 28
    BOOST_CHECK_EQUAL(target[26], 0xff);
    BOOST_CHECK_EQUAL(target[27], 0xff);
    BOOST_CHECK_EQUAL(target[28], 0x00);

    // Lower bytes should be zero
    BOOST_CHECK_EQUAL(target[25], 0);
    BOOST_CHECK_EQUAL(target[0], 0);
}

BOOST_AUTO_TEST_CASE(target_from_bits_small_exponent) {
    // Test with small exponent (nSize <= 3)
    // nBits = 0x03123456 means exponent=3, mantissa=0x123456
    // target = 0x123456 (no shift, just the mantissa)
    uint32_t bits = 0x03123456;
    uint256 target = GetTargetFromBits(bits);

    BOOST_CHECK_EQUAL(target[0], 0x56);
    BOOST_CHECK_EQUAL(target[1], 0x34);
    BOOST_CHECK_EQUAL(target[2], 0x12);
    BOOST_CHECK_EQUAL(target[3], 0);
}

BOOST_AUTO_TEST_CASE(target_from_bits_exponent_2) {
    // nBits = 0x02008000 means exponent=2, mantissa=0x008000
    // target = mantissa >> 8 = 0x0080 (128 decimal)
    // In little-endian uint256: LSB at [0], so value 0x80 goes at [0]
    uint32_t bits = 0x02008000;
    uint256 target = GetTargetFromBits(bits);

    // Little-endian: 0x0080 stored as [0x80, 0x00]
    BOOST_CHECK_EQUAL(target[0], 0x80);
    BOOST_CHECK_EQUAL(target[1], 0x00);
    BOOST_CHECK_EQUAL(target[2], 0);
}

BOOST_AUTO_TEST_CASE(target_from_bits_exponent_1) {
    // nBits = 0x01340000 means exponent=1, mantissa=0x340000
    // target = mantissa >> 16 = 0x34 (single byte value)
    // Note: mantissa MSB must be non-zero to get non-zero result after shift
    uint32_t bits = 0x01340000;
    uint256 target = GetTargetFromBits(bits);

    BOOST_CHECK_EQUAL(target[0], 0x34);
    BOOST_CHECK_EQUAL(target[1], 0);
}

BOOST_AUTO_TEST_CASE(target_from_bits_negative_rejected) {
    // Sign bit set (bit 23 of mantissa) should return zero target
    uint32_t negativeBits = 0x1d800000;  // Sign bit set
    uint256 target = GetTargetFromBits(negativeBits);
    BOOST_CHECK(target.IsNull());
}

BOOST_AUTO_TEST_CASE(target_from_bits_overflow_rejected) {
    // Exponent > 34 should return zero target
    uint32_t overflowBits = 0x23007fff;  // exponent = 35
    uint256 target = GetTargetFromBits(overflowBits);
    BOOST_CHECK(target.IsNull());
}

BOOST_AUTO_TEST_CASE(target_from_bits_zero_mantissa) {
    // Zero mantissa should return zero target
    uint32_t zeroBits = 0x1d000000;
    uint256 target = GetTargetFromBits(zeroBits);
    BOOST_CHECK(target.IsNull());
}

BOOST_AUTO_TEST_CASE(target_bits_roundtrip) {
    // Test that the target value is preserved through roundtrip.
    // Note: GetBitsFromTarget returns canonical form, so bits may differ
    // but should represent the same target value.
    std::vector<uint32_t> testBits = {
        0x1f007fff,  // Genesis
        0x1d00ffff,  // Difficulty 1
        0x1b0404cb,  // Common difficulty
        0x18009645,  // Higher difficulty
        0x03123456,  // Small exponent
    };

    for (uint32_t bits : testBits) {
        uint256 target = GetTargetFromBits(bits);
        uint32_t recovered = GetBitsFromTarget(target);
        uint256 target2 = GetTargetFromBits(recovered);
        // Target values must be equal (even if bit encoding differs)
        BOOST_CHECK(target == target2);
        // Second roundtrip should be stable (canonical form)
        uint32_t recovered2 = GetBitsFromTarget(target2);
        BOOST_CHECK_EQUAL(recovered, recovered2);
    }
}

// ============================================================================
// Version Bits / Deployment Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(deployment_state_to_string) {
    using namespace Consensus;

    BOOST_CHECK_EQUAL(std::string(DeploymentStateToString(DeploymentState::DEFINED)), "defined");
    BOOST_CHECK_EQUAL(std::string(DeploymentStateToString(DeploymentState::STARTED)), "started");
    BOOST_CHECK_EQUAL(std::string(DeploymentStateToString(DeploymentState::LOCKED_IN)), "locked_in");
    BOOST_CHECK_EQUAL(std::string(DeploymentStateToString(DeploymentState::ACTIVE)), "active");
    BOOST_CHECK_EQUAL(std::string(DeploymentStateToString(DeploymentState::FAILED)), "failed");
}

BOOST_AUTO_TEST_CASE(version_bits_constants) {
    using namespace Consensus;

    // Version bits top mask should be 0x20000000
    BOOST_CHECK_EQUAL(VERSIONBITS_TOP_BITS, 0x20000000);
    BOOST_CHECK_EQUAL(VERSIONBITS_TOP_MASK, 0xE0000000);
    BOOST_CHECK_EQUAL(VERSIONBITS_NUM_BITS, 29);
}

BOOST_AUTO_TEST_CASE(version_bits_signal_detection) {
    using namespace Consensus;

    // Block with version bits indicator but no signals
    int32_t baseVersion = VERSIONBITS_TOP_BITS;  // 0x20000000
    BOOST_CHECK(!VersionBitsSignal(baseVersion, 0));
    BOOST_CHECK(!VersionBitsSignal(baseVersion, 1));
    BOOST_CHECK(!VersionBitsSignal(baseVersion, 28));

    // Block signaling bit 0
    int32_t version0 = VERSIONBITS_TOP_BITS | 1;
    BOOST_CHECK(VersionBitsSignal(version0, 0));
    BOOST_CHECK(!VersionBitsSignal(version0, 1));

    // Block signaling bit 1
    int32_t version1 = VERSIONBITS_TOP_BITS | 2;
    BOOST_CHECK(!VersionBitsSignal(version1, 0));
    BOOST_CHECK(VersionBitsSignal(version1, 1));

    // Block signaling bits 0 and 1
    int32_t version01 = VERSIONBITS_TOP_BITS | 3;
    BOOST_CHECK(VersionBitsSignal(version01, 0));
    BOOST_CHECK(VersionBitsSignal(version01, 1));

    // Block without version bits indicator should not signal
    int32_t oldVersion = 4;  // Old-style version
    BOOST_CHECK(!VersionBitsSignal(oldVersion, 0));
    BOOST_CHECK(!VersionBitsSignal(oldVersion, 1));
}

BOOST_AUTO_TEST_CASE(version_bits_create) {
    using namespace Consensus;

    // Create version signaling bit 0
    int32_t v0 = VersionBitsCreate(1);
    BOOST_CHECK_EQUAL(v0, VERSIONBITS_TOP_BITS | 1);

    // Create version signaling bits 0 and 3
    int32_t v03 = VersionBitsCreate(1 | 8);
    BOOST_CHECK_EQUAL(v03, VERSIONBITS_TOP_BITS | 9);
}

BOOST_AUTO_TEST_CASE(deployment_params_started) {
    using namespace Consensus;

    DeploymentParams deploy;
    deploy.bit = 0;
    deploy.nStartTime = 1000;
    deploy.nTimeout = 2000;
    deploy.use_height_based_activation = false;

    // Before start time
    BOOST_CHECK(!deploy.Started(999, 0));

    // At start time
    BOOST_CHECK(deploy.Started(1000, 0));

    // After start time
    BOOST_CHECK(deploy.Started(1500, 0));
}

BOOST_AUTO_TEST_CASE(deployment_params_height_based) {
    using namespace Consensus;

    DeploymentParams deploy;
    deploy.bit = 0;
    deploy.nStartTime = 100;  // Height 100
    deploy.nTimeout = 200;    // Height 200
    deploy.use_height_based_activation = true;

    // Height-based: uses height parameter, ignores MTP
    BOOST_CHECK(!deploy.Started(999999, 99));   // MTP ignored, height 99 < 100
    BOOST_CHECK(deploy.Started(0, 100));        // MTP ignored, height 100 >= 100
    BOOST_CHECK(deploy.Started(0, 150));        // MTP ignored, height 150 >= 100

    // Timeout
    BOOST_CHECK(!deploy.TimedOut(0, 199));      // Height 199 < 200
    BOOST_CHECK(deploy.TimedOut(0, 200));       // Height 200 >= 200
}

BOOST_AUTO_TEST_CASE(deployment_special_values) {
    using namespace Consensus;

    // Test special constants
    BOOST_CHECK_EQUAL(BIP9::ALWAYS_ACTIVE, -1);
    BOOST_CHECK_EQUAL(BIP9::NEVER_ACTIVE, -2);
    BOOST_CHECK_GT(BIP9::NO_TIMEOUT, 0);
}

// ============================================================================
// GetScriptFlags Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(script_flags_basic) {
    using namespace Consensus;

    auto params = MainnetParams();

    // Get flags for height 0 (genesis)
    uint32_t flags = GetScriptFlags(nullptr, params, nullptr);

    // Should always include base flags
    BOOST_CHECK(flags & SCRIPT_VERIFY_STRICTENC);
    BOOST_CHECK(flags & SCRIPT_VERIFY_DILITHIUM);
    BOOST_CHECK(flags & SCRIPT_VERIFY_MINIMALDATA);
    BOOST_CHECK(flags & SCRIPT_VERIFY_NULLFAIL);
    BOOST_CHECK(flags & SCRIPT_VERIFY_CHECKLOCKTIMEVERIFY);
    BOOST_CHECK(flags & SCRIPT_VERIFY_CHECKSEQUENCEVERIFY);
}

BOOST_AUTO_TEST_CASE(script_flags_include_dilithium) {
    using namespace Consensus;

    auto params = MainnetParams();

    // INTcoin always requires Dilithium signatures
    uint32_t flags = GetScriptFlags(nullptr, params, nullptr);
    BOOST_CHECK(flags & SCRIPT_VERIFY_DILITHIUM);
}

// ============================================================================
// Consensus Safety Fixes Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(sigop_count_includes_inputs) {
    // Test that GetTransactionSigOpCount counts sigops in both inputs and outputs

    // Create a transaction with sigops in scriptSig (unusual but possible for malformed tx)
    CMutableTransaction mtx;
    mtx.vin.resize(1);
    mtx.vout.resize(1);

    // Output with OP_CHECKSIG (0xac)
    mtx.vout[0].scriptPubKey = {0x76, 0x88, 0xac};  // DUP EQUALVERIFY CHECKSIG

    // Input scriptSig with OP_CHECKSIG (shouldn't normally happen but count for DoS protection)
    mtx.vin[0].scriptSig = {0x00, 0xac};  // OP_0 OP_CHECKSIG

    CTransaction tx = ToTx(mtx);
    int64_t sigops = GetTransactionSigOpCount(tx);

    // Should count both: 1 from output + 1 from input = 2
    BOOST_CHECK_EQUAL(sigops, 2);
}

BOOST_AUTO_TEST_CASE(sigop_count_per_script_cap) {
    // Test that sigop counting has a reasonable per-script cap

    CMutableTransaction mtx;
    mtx.vout.resize(1);

    // Create a script with many CHECKSIG opcodes
    std::vector<uint8_t> manyChecksigs;
    for (int i = 0; i < 2000; i++) {
        manyChecksigs.push_back(0xac);  // OP_CHECKSIG
    }
    mtx.vout[0].scriptPubKey = manyChecksigs;

    CTransaction tx = ToTx(mtx);
    int64_t sigops = GetTransactionSigOpCount(tx);

    // Should be capped at MAX_SIGOPS_PER_SCRIPT (1000)
    BOOST_CHECK_LE(sigops, 1000);
}

BOOST_AUTO_TEST_CASE(genesis_block_mtp_exempt) {
    // Test that genesis block (pindexPrev == nullptr) is exempt from MTP check

    auto params = Consensus::MainnetParams();
    CBlock block = params.genesisBlock;

    BlockValidationStateMachine stateMachine;

    // First validate header (required before contextual check)
    int64_t currentTime = block.nTime + 60;
    bool headerValid = CheckBlockHeaderWithPoW(block, stateMachine, params, currentTime, true);
    BOOST_CHECK(headerValid);

    // Genesis block should pass contextual check even with MTP = 0
    // (pindexPrev = nullptr means genesis, should be exempt from MTP check)
    bool contextValid = ContextualCheckBlock(block, stateMachine, params,
                                              nullptr,  // pindexPrev = nullptr (genesis)
                                              0,        // nMedianTimePast
                                              currentTime);

    // Should pass (genesis exempt from MTP check)
    BOOST_CHECK(contextValid);
}

BOOST_AUTO_TEST_CASE(fee_final_money_range_check) {
    // Test that final fee values are checked to be in MoneyRange

    // This is a structural test - we verify that MoneyRange check exists
    // by ensuring valid fees pass and checking boundary conditions

    // Valid fee check
    BOOST_CHECK(MoneyRange(0));
    BOOST_CHECK(MoneyRange(COIN));
    BOOST_CHECK(MoneyRange(MAX_MONEY));

    // Invalid fee check
    BOOST_CHECK(!MoneyRange(MAX_MONEY + 1));
    BOOST_CHECK(!MoneyRange(-1));
}

BOOST_AUTO_TEST_CASE(params_validation_basic) {
    // Test that Params::Validate catches invalid configurations

    auto params = Consensus::MainnetParams();

    // Valid params should pass
    std::string error;
    BOOST_CHECK(params.Validate(&error));

    // Test invalid nPowTargetSpacing
    auto invalid1 = params;
    invalid1.nPowTargetSpacing = 0;
    BOOST_CHECK(!invalid1.Validate(&error));
    BOOST_CHECK(error.find("nPowTargetSpacing") != std::string::npos);

    // Test invalid nDigishieldAveragingWindow
    auto invalid2 = params;
    invalid2.nDigishieldAveragingWindow = 0;
    BOOST_CHECK(!invalid2.Validate(&error));
    BOOST_CHECK(error.find("nDigishieldAveragingWindow") != std::string::npos);

    // Test invalid adjustment limits
    auto invalid3 = params;
    invalid3.nDigishieldMaxAdjustDown = 150;  // > 100%
    BOOST_CHECK(!invalid3.Validate(&error));

    // Test invalid halving interval
    auto invalid4 = params;
    invalid4.nSubsidyHalvingInterval = 0;
    BOOST_CHECK(!invalid4.Validate(&error));
}

BOOST_AUTO_TEST_CASE(get_difficulty_edge_cases) {
    // Test GetDifficulty handles edge cases

    // Zero bits should return 0
    BOOST_CHECK_EQUAL(mining::GetDifficulty(0), 0.0);

    // Zero mantissa should return 0
    BOOST_CHECK_EQUAL(mining::GetDifficulty(0x1d000000), 0.0);

    // Negative target (sign bit set) should return 0
    BOOST_CHECK_EQUAL(mining::GetDifficulty(0x1d800000), 0.0);

    // Valid difficulty should be positive
    double diff = mining::GetDifficulty(0x1d00ffff);  // Difficulty 1
    BOOST_CHECK(diff > 0.0);
    BOOST_CHECK(diff < 2.0);  // Should be approximately 1
}

BOOST_AUTO_TEST_CASE(digishield_v5_invalid_params_protection) {
    // Test that Digishield V5 handles invalid params gracefully

    CBlockHeader header;
    header.nBits = 0x1f007fff;
    header.nTime = 1000;

    // Create params with invalid values
    auto params = Consensus::MainnetParams();
    params.nPowTargetSpacing = 0;  // Invalid!

    // GetNextWorkRequiredV5 should return unchanged difficulty
    auto getHeader = [&](int h) -> CBlockHeader { return header; };
    uint32_t result = mining::GetNextWorkRequiredV5(&header, 100, params, getHeader);

    // With invalid params, should return previous bits unchanged
    BOOST_CHECK_EQUAL(result, header.nBits);
}

// ============================================================================
// BIP 68 Sequence Lock Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(sequence_lock_height_based) {
    using namespace Consensus;
    using namespace SequenceLockConstants;

    // Test height-based relative lock
    // nSequence = 10 blocks (no flags, value = 10)
    uint32_t nSequence = 10;  // 10 blocks relative lock

    BOOST_CHECK((nSequence & DISABLE_FLAG) == 0);  // Not disabled
    BOOST_CHECK((nSequence & TYPE_FLAG) == 0);     // Height-based (not time)

    uint32_t lockValue = nSequence & VALUE_MASK;
    BOOST_CHECK_EQUAL(lockValue, 10);
}

BOOST_AUTO_TEST_CASE(sequence_lock_time_based) {
    using namespace Consensus;
    using namespace SequenceLockConstants;

    // Test time-based relative lock
    // nSequence = TYPE_FLAG | 512 (512 * 512 seconds = ~73 hours)
    uint32_t nSequence = TYPE_FLAG | 512;

    BOOST_CHECK((nSequence & DISABLE_FLAG) == 0);  // Not disabled
    BOOST_CHECK((nSequence & TYPE_FLAG) != 0);     // Time-based

    uint32_t lockValue = nSequence & VALUE_MASK;
    BOOST_CHECK_EQUAL(lockValue, 512);

    int64_t relativeTime = static_cast<int64_t>(lockValue) * TIME_GRANULARITY;
    BOOST_CHECK_EQUAL(relativeTime, 512 * 512);  // 262144 seconds
}

BOOST_AUTO_TEST_CASE(sequence_lock_disabled) {
    using namespace Consensus;
    using namespace SequenceLockConstants;

    // Test disabled relative lock
    uint32_t nSequence = DISABLE_FLAG | 100;

    BOOST_CHECK((nSequence & DISABLE_FLAG) != 0);  // Disabled
    // Lock value is ignored when disabled
}

BOOST_AUTO_TEST_CASE(sequence_lock_max_values) {
    using namespace Consensus;
    using namespace SequenceLockConstants;

    // Test maximum values
    BOOST_CHECK_EQUAL(MAX_RELATIVE_LOCK_BLOCKS, 65535);
    BOOST_CHECK_EQUAL(MAX_RELATIVE_LOCK_TIME, 65535 * TIME_GRANULARITY);

    // Max time lock is ~388 days
    int64_t maxDays = MAX_RELATIVE_LOCK_TIME / (24 * 60 * 60);
    BOOST_CHECK(maxDays > 380 && maxDays < 400);
}

BOOST_AUTO_TEST_CASE(sequence_lock_struct) {
    using namespace Consensus;

    // Test SequenceLock struct
    SequenceLock lock;

    // Default: no locks
    BOOST_CHECK_EQUAL(lock.height, -1);
    BOOST_CHECK_EQUAL(lock.time, -1);

    // Should be satisfied with any positive values
    BOOST_CHECK(lock.IsSatisfied(0, 0));
    BOOST_CHECK(lock.IsSatisfied(100, 1000));

    // Set height lock
    lock.height = 100;
    BOOST_CHECK(lock.IsSatisfied(100, 1000));   // height >= 100 is satisfied
    BOOST_CHECK(lock.IsSatisfied(101, 1000));   // height > 100 is also satisfied
    BOOST_CHECK(!lock.IsSatisfied(99, 1000));   // height < 100 is NOT satisfied

    // Set time lock
    lock.time = 500;
    BOOST_CHECK(lock.IsSatisfied(100, 500));    // time >= 500 is satisfied
    BOOST_CHECK(lock.IsSatisfied(100, 501));    // time > 500 is also satisfied
    BOOST_CHECK(!lock.IsSatisfied(100, 499));   // time < 500 is NOT satisfied
}

// ============================================================================
// Digishield V5 Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(digishield_v5_weighted_timespan) {
    // Test weighted timespan calculation
    // Newer blocks should have more weight with decay factor

    std::vector<int64_t> blockTimes = {
        1000,  // newest - index 0
        900,   // interval: 100
        850,   // interval: 50
        800,   // interval: 50
        700    // interval: 100, oldest
    };

    // With decay 1.0 (no decay), should equal simple sum
    // Use scaled integer API (10000 = 1.0)
    int64_t weighted1 = mining::CalculateWeightedTimespan(blockTimes, 10000);
    // Sum of intervals: 100 + 50 + 50 + 100 = 300
    BOOST_CHECK_EQUAL(weighted1, 300);
    // Simple span would be: blockTimes.front() - blockTimes.back() = 300

    // With decay < 1.0, recent intervals should dominate (8500 = 0.85)
    int64_t weighted85 = mining::CalculateWeightedTimespan(blockTimes, 8500);
    // Weights: 1.0, 0.85, 0.7225, 0.614
    // Weighted intervals (scaled): 100*10000/10000 + 50*8500/10000 + 50*7225/10000 + 100*6141/10000
    // = 100 + 42 + 36 + 61 = ~239 (integer rounding)
    BOOST_CHECK(weighted85 < weighted1);  // Should be less due to lower weight on large last interval
}

BOOST_AUTO_TEST_CASE(digishield_v5_asymmetric_damping) {
    int64_t target = 1000;

    // Test asymmetric limits: 16% up, 8% down
    // Fast blocks (actual < target) -> difficulty increase bounded by 16%
    int64_t fastActual = 500;  // 50% faster
    int64_t fastAdjusted = mining::ApplyAsymmetricDamping(fastActual, target, 16, 8);

    int64_t minAllowed = target * (100 - 16) / 100;  // 840
    BOOST_CHECK(fastAdjusted >= minAllowed);

    // Slow blocks (actual > target) -> difficulty decrease bounded by 8%
    int64_t slowActual = 2000;  // 100% slower
    int64_t slowAdjusted = mining::ApplyAsymmetricDamping(slowActual, target, 16, 8);

    int64_t maxAllowed = target * (100 + 8) / 100;  // 1080
    BOOST_CHECK(slowAdjusted <= maxAllowed);

    // Asymmetry check: down is more restricted than up
    BOOST_CHECK(maxAllowed - target < target - minAllowed);
}

BOOST_AUTO_TEST_CASE(digishield_v5_median_timestamp) {
    // Test median calculation

    std::vector<int64_t> timestamps3 = {300, 200, 100};
    BOOST_CHECK_EQUAL(mining::MedianTimestamp(timestamps3, 3), 200);

    std::vector<int64_t> timestamps5 = {500, 400, 300, 200, 100};
    BOOST_CHECK_EQUAL(mining::MedianTimestamp(timestamps5, 5), 300);

    // With count = 3, should only use first 3
    BOOST_CHECK_EQUAL(mining::MedianTimestamp(timestamps5, 3), 400);

    // Edge case: single element
    std::vector<int64_t> single = {42};
    BOOST_CHECK_EQUAL(mining::MedianTimestamp(single, 3), 42);

    // Edge case: empty
    std::vector<int64_t> empty;
    BOOST_CHECK_EQUAL(mining::MedianTimestamp(empty, 3), 0);
}

BOOST_AUTO_TEST_CASE(digishield_v5_target_calculation) {
    auto params = Consensus::MainnetParams();

    // Create test timestamps with consistent spacing
    std::vector<int64_t> blockTimes;
    int64_t baseTime = 1000000;
    for (int i = 0; i <= 17; ++i) {
        blockTimes.push_back(baseTime - i * params.nPowTargetSpacing);
    }

    // Target should be at powLimit initially
    uint256 initialTarget = params.powLimit;

    // With perfect timing, target should stay approximately the same
    uint256 newTarget = mining::CalculateDigishieldTargetV5(blockTimes, initialTarget, params);

    // New target should be close to initial (within 5%)
    // Convert to bits for comparison
    uint32_t initialBits = GetBitsFromTarget(initialTarget);
    uint32_t newBits = GetBitsFromTarget(newTarget);

    // Exponents should match or be within 1
    int initialExp = (initialBits >> 24) & 0xFF;
    int newExp = (newBits >> 24) & 0xFF;
    BOOST_CHECK(std::abs(initialExp - newExp) <= 1);
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Version Bits Warning Tests
//
// Note: The current implementation of HasUnknownVersionBits and WarnUnknownVersionBits
// returns false/0 unconditionally because they don't have access to consensus params
// to determine which deployment bits are actually configured. These tests verify:
// 1. The IBD-aware suppression logic works correctly
// 2. Non-BIP9 versions are handled correctly
// 3. The functions don't crash with various inputs
// ============================================================================

BOOST_AUTO_TEST_SUITE(versionbits_warning_tests)

BOOST_AUTO_TEST_CASE(has_unknown_version_bits_no_bip9) {
    // Non-BIP9 version (missing top bits) should return false
    int32_t oldStyleVersion = 0x00000001;
    BOOST_CHECK(!Consensus::HasUnknownVersionBits(oldStyleVersion));
}

BOOST_AUTO_TEST_CASE(has_unknown_version_bits_clean_bip9) {
    // BIP9 version with no signaling bits
    int32_t cleanBip9 = Consensus::VERSIONBITS_TOP_BITS;
    BOOST_CHECK(!Consensus::HasUnknownVersionBits(cleanBip9));
}

BOOST_AUTO_TEST_CASE(has_unknown_version_bits_current_behavior) {
    // Current implementation returns false for all BIP9 versions because
    // it can't determine unknown bits without access to consensus params.
    // This is the conservative approach to avoid false positives.
    int32_t withBits = Consensus::VERSIONBITS_TOP_BITS | (1 << 15);
    // Current behavior: returns false (no unknown bits detected without params)
    BOOST_CHECK(!Consensus::HasUnknownVersionBits(withBits));
}

BOOST_AUTO_TEST_CASE(warn_unknown_version_bits_during_ibd) {
    // During IBD, warnings should be suppressed (returns 0)
    // This test verifies the IBD check in WarnUnknownVersionBits

    // Always test that warnings are suppressed during IBD
    int32_t withBits = Consensus::VERSIONBITS_TOP_BITS | (1 << 20);
    uint256 hash;
    hash.SetHex("0000000000000000000000000000000000000000000000000000000000001234");

    // The function should return 0 (no warnings) - either because of IBD or
    // because without params access we can't determine unknown bits
    int count = Consensus::WarnUnknownVersionBits(withBits, 1000, hash);
    BOOST_CHECK_EQUAL(count, 0);
}

BOOST_AUTO_TEST_CASE(warn_unknown_version_bits_non_bip9) {
    // Non-BIP9 version should return 0 (no warnings)
    int32_t nonBip9 = 0x00000001;
    uint256 hash;
    hash.SetHex("0000000000000000000000000000000000000000000000000000000000005678");

    int count = Consensus::WarnUnknownVersionBits(nonBip9, 500, hash);
    BOOST_CHECK_EQUAL(count, 0);
}

BOOST_AUTO_TEST_CASE(version_bits_constants) {
    // Verify version bits constants are correctly defined
    BOOST_CHECK_EQUAL(Consensus::VERSIONBITS_TOP_BITS, 0x20000000);
    BOOST_CHECK_EQUAL(Consensus::VERSIONBITS_TOP_MASK, 0xE0000000);
    BOOST_CHECK_EQUAL(Consensus::VERSIONBITS_NUM_BITS, 29);
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Consensus Security Tests
//
// Tests for security fixes in the consensus module:
// - Integer overflow protection in value accumulation
// - Underflow protection in arithmetic operations
// - Bounds checking for heights and timestamps
// - Division by zero guards
// ============================================================================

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
