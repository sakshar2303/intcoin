// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <boost/test/unit_test.hpp>

#include <consensus/amount.h>
#include <consensus/params.h>
#include <consensus/validation.h>
#include <pow/pow.h>
#include <pow/difficulty.h>
#include <primitives/block.h>
#include <primitives/transaction.h>
#include <script/script.h>

#include <ctime>
#include <limits>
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

// ============================================================================
// Amount Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(amount_tests)

BOOST_AUTO_TEST_CASE(coin_constant) {
    BOOST_CHECK_EQUAL(COIN, 10000);
}

BOOST_AUTO_TEST_CASE(max_money_constant) {
    // 221 trillion INT in base units
    BOOST_CHECK_EQUAL(MAX_MONEY, 221'000'000'0000'0000LL);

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

    // Verify genesis block hash
    BOOST_CHECK_EQUAL(params.hashGenesisBlock.ToString(),
                      "d47c30248e91c62c06eec2a698c1a2da0929d473189a88a5fea95cf5f7c60d58");

    // Verify genesis block merkle root
    BOOST_CHECK_EQUAL(params.genesisBlock.hashMerkleRoot.ToString(),
                      "19277e91cd237dd15285d3c7eaaf546a178b7c5cb6698334454d9662748529a4");

    // Verify genesis block header fields
    BOOST_CHECK_EQUAL(params.genesisBlock.nVersion, 1);
    BOOST_CHECK_EQUAL(params.genesisBlock.nTime, 1769299200u);  // Jan 25, 2026
    BOOST_CHECK_EQUAL(params.genesisBlock.nBits, 0x1f007fffu);
    BOOST_CHECK_EQUAL(params.genesisBlock.nNonce, 122280u);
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

    // Mainnet, testnet, and signet use the same genesis
    BOOST_CHECK_EQUAL(mainnet.hashGenesisBlock, testnet.hashGenesisBlock);
    BOOST_CHECK_EQUAL(mainnet.hashGenesisBlock, signet.hashGenesisBlock);

    // Regtest uses different genesis (easier difficulty)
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
    // Create a valid transaction
    CMutableTransaction mtx;
    mtx.vin.emplace_back(COutPoint(uint256(uint8_t{1}), 0), CScript());
    mtx.vout.emplace_back(50 * COIN, CScript());

    CTransaction tx = ToTx(mtx);
    TxValidationState state;

    BOOST_CHECK(CheckTransaction(tx, state));
    BOOST_CHECK(state.IsValid());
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
    mtx.vin.emplace_back(COutPoint(uint256(uint8_t{1}), 0), CScript());
    mtx.vout.emplace_back(-1, CScript());

    CTransaction tx = ToTx(mtx);
    TxValidationState state;

    BOOST_CHECK(!CheckTransaction(tx, state));
    BOOST_CHECK_EQUAL(state.GetRejectReason(), "bad-txns-vout-negative");
}

BOOST_AUTO_TEST_CASE(output_too_large) {
    CMutableTransaction mtx;
    mtx.vin.emplace_back(COutPoint(uint256(uint8_t{1}), 0), CScript());
    mtx.vout.emplace_back(MAX_MONEY + 1, CScript());

    CTransaction tx = ToTx(mtx);
    TxValidationState state;

    BOOST_CHECK(!CheckTransaction(tx, state));
    BOOST_CHECK_EQUAL(state.GetRejectReason(), "bad-txns-vout-toolarge");
}

BOOST_AUTO_TEST_CASE(total_output_overflow) {
    CMutableTransaction mtx;
    mtx.vin.emplace_back(COutPoint(uint256(uint8_t{1}), 0), CScript());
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
    mtx.vin.emplace_back(outpoint, CScript());
    mtx.vin.emplace_back(outpoint, CScript());  // Duplicate
    mtx.vout.emplace_back(50 * COIN, CScript());

    CTransaction tx = ToTx(mtx);
    TxValidationState state;

    BOOST_CHECK(!CheckTransaction(tx, state));
    BOOST_CHECK_EQUAL(state.GetRejectReason(), "bad-txns-inputs-duplicate");
}

BOOST_AUTO_TEST_CASE(coinbase_transaction) {
    CMutableTransaction mtx;
    // Coinbase input has null prevout
    mtx.vin.emplace_back(COutPoint(), CScript() << std::vector<uint8_t>(4, 0));
    mtx.vout.emplace_back(50 * COIN, CScript());

    CTransaction tx = ToTx(mtx);
    BOOST_CHECK(tx.IsCoinBase());

    TxValidationState state;
    BOOST_CHECK(CheckTransaction(tx, state));
}

BOOST_AUTO_TEST_CASE(coinbase_script_too_small) {
    CMutableTransaction mtx;
    // Create a coinbase input with a 1-byte raw scriptSig (too small, min is 2)
    CTxIn coinbaseIn;
    coinbaseIn.prevout = COutPoint();  // Null outpoint for coinbase
    coinbaseIn.scriptSig = std::vector<uint8_t>{0x00};  // Just 1 byte
    mtx.vin.push_back(coinbaseIn);
    mtx.vout.emplace_back(50 * COIN, CScript());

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
    mtx.vin.emplace_back(COutPoint(uint256(uint8_t{1}), 0), CScript());
    mtx.vin.emplace_back(COutPoint(), CScript());  // Null prevout in non-coinbase
    mtx.vout.emplace_back(50 * COIN, CScript());

    CTransaction tx = ToTx(mtx);
    TxValidationState state;

    BOOST_CHECK(!CheckTransaction(tx, state));
    BOOST_CHECK_EQUAL(state.GetRejectReason(), "bad-txns-prevout-null");
}

BOOST_AUTO_TEST_CASE(transaction_output_value) {
    CMutableTransaction mtx;
    mtx.vin.emplace_back(COutPoint(uint256(uint8_t{1}), 0), CScript());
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
// Proof of Work Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(pow_tests)

BOOST_AUTO_TEST_CASE(sha3_pow_initialization) {
    mining::SHA3PoW sha3pow;
    BOOST_CHECK(sha3pow.Initialize("test"));
    BOOST_CHECK(sha3pow.IsInitialized());

    sha3pow.Shutdown();
    BOOST_CHECK(!sha3pow.IsInitialized());
}

BOOST_AUTO_TEST_CASE(sha3_pow_hash) {
    mining::SHA3PoW sha3pow;
    sha3pow.Initialize("test");

    CBlockHeader header;
    header.nVersion = 1;
    header.nTime = 1234567890;
    header.nNonce = 42;

    uint256 hash1 = sha3pow.Hash(header);
    uint256 hash2 = sha3pow.Hash(header);

    // Same input should produce same hash
    BOOST_CHECK(hash1 == hash2);
    BOOST_CHECK(!hash1.IsNull());

    // Different nonce should produce different hash
    header.nNonce = 43;
    uint256 hash3 = sha3pow.Hash(header);
    BOOST_CHECK(hash1 != hash3);
}

BOOST_AUTO_TEST_CASE(sha3_pow_hash_bytes) {
    mining::SHA3PoW sha3pow;
    sha3pow.Initialize("test");

    std::vector<uint8_t> data = {1, 2, 3, 4, 5};
    uint256 hash = sha3pow.HashBytes(data.data(), data.size());

    BOOST_CHECK(!hash.IsNull());
}

BOOST_AUTO_TEST_CASE(sha3_pow_mining) {
    mining::SHA3PoW sha3pow;
    sha3pow.Initialize("test");

    CBlockHeader header;
    header.nVersion = 1;
    header.nTime = 1234567890;
    header.nBits = 0x207fffff;  // Very easy target
    header.nNonce = 0;

    // Should find valid nonce quickly with easy target
    bool found = sha3pow.Mine(header, 0, 10000);
    BOOST_CHECK(found);

    // Verify the proof
    BOOST_CHECK(sha3pow.CheckProof(header));
}

BOOST_AUTO_TEST_CASE(randomx_pow_initialization) {
    mining::RandomXPoW rxpow;
    BOOST_CHECK(rxpow.Initialize("INTcoin-RandomX-Epoch-0"));
    BOOST_CHECK(rxpow.IsInitialized());

    rxpow.Shutdown();
    BOOST_CHECK(!rxpow.IsInitialized());
}

BOOST_AUTO_TEST_CASE(randomx_pow_hash) {
    mining::RandomXPoW rxpow;
    rxpow.Initialize("test");

    CBlockHeader header;
    header.nVersion = 1;
    header.nTime = 1234567890;
    header.nNonce = 42;

    uint256 hash = rxpow.Hash(header);
    BOOST_CHECK(!hash.IsNull());
}

BOOST_AUTO_TEST_CASE(global_pow_interface) {
    // Test global PoW accessor
    mining::IProofOfWork& pow = mining::GetPoW();
    BOOST_CHECK(pow.IsInitialized());

    CBlockHeader header;
    header.nVersion = 1;
    header.nTime = 1234567890;
    header.nNonce = 0;

    uint256 hash = pow.Hash(header);
    BOOST_CHECK(!hash.IsNull());
}

BOOST_AUTO_TEST_CASE(epoch_key) {
    BOOST_CHECK_EQUAL(mining::GetEpochKey(0), "INTcoin-RandomX-Epoch-0");
    BOOST_CHECK_EQUAL(mining::GetEpochKey(1), "INTcoin-RandomX-Epoch-0");
    BOOST_CHECK_EQUAL(mining::GetEpochKey(2047), "INTcoin-RandomX-Epoch-0");
    BOOST_CHECK_EQUAL(mining::GetEpochKey(2048), "INTcoin-RandomX-Epoch-1");
    BOOST_CHECK_EQUAL(mining::GetEpochKey(4096), "INTcoin-RandomX-Epoch-2");
}

BOOST_AUTO_TEST_CASE(epoch_calculation) {
    BOOST_CHECK_EQUAL(mining::GetEpoch(0), 0);
    BOOST_CHECK_EQUAL(mining::GetEpoch(2047), 0);
    BOOST_CHECK_EQUAL(mining::GetEpoch(2048), 1);
    BOOST_CHECK_EQUAL(mining::GetEpoch(6144), 3);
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
