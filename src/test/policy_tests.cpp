// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <policy/feerate.h>
#include <policy/rbf.h>

#include <consensus/amount.h>
#include <mempool/mempool.h>
#include <primitives/transaction.h>
#include <primitives/uint256.h>
#include <util/serialize.h>

#include <boost/test/unit_test.hpp>

#include <sstream>
#include <string>
#include <vector>

BOOST_AUTO_TEST_SUITE(policy_tests)

// ============================================================================
// CFeeRate Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(feerate_tests)

BOOST_AUTO_TEST_CASE(feerate_construction)
{
    // Default constructor - zero fee rate
    CFeeRate rate0;
    BOOST_CHECK_EQUAL(rate0.GetFeePerK(), 0);

    // Construct from fee per kvB
    CFeeRate rate1(1000);  // 1000 base units per kvB
    BOOST_CHECK_EQUAL(rate1.GetFeePerK(), 1000);

    // Construct with negative rate (should work, represents refund scenarios)
    CFeeRate rateNeg(-500);
    BOOST_CHECK_EQUAL(rateNeg.GetFeePerK(), -500);

    // Construct with large rate
    CFeeRate rateLarge(1000000);
    BOOST_CHECK_EQUAL(rateLarge.GetFeePerK(), 1000000);
}

BOOST_AUTO_TEST_CASE(feerate_from_fee_and_size)
{
    // Construct from total fee and virtual size
    // fee = 1000, size = 100 vB -> rate = (1000 * 1000) / 100 = 10000 per kvB
    CFeeRate rate1(1000, 100);
    BOOST_CHECK_EQUAL(rate1.GetFeePerK(), 10000);

    // fee = 500, size = 1000 vB -> rate = (500 * 1000) / 1000 = 500 per kvB
    CFeeRate rate2(500, 1000);
    BOOST_CHECK_EQUAL(rate2.GetFeePerK(), 500);

    // fee = 1, size = 1 vB -> rate = 1000 per kvB
    CFeeRate rate3(1, 1);
    BOOST_CHECK_EQUAL(rate3.GetFeePerK(), 1000);

    // Edge case: size = 0 -> rate = 0 (no division by zero)
    CFeeRate rate4(1000, 0);
    BOOST_CHECK_EQUAL(rate4.GetFeePerK(), 0);

    // Large transaction: fee = 10000, size = 5000 vB -> rate = 2000 per kvB
    CFeeRate rate5(10000, 5000);
    BOOST_CHECK_EQUAL(rate5.GetFeePerK(), 2000);

    // Rounding: fee = 1, size = 3 vB -> rate = (1 * 1000) / 3 = 333 per kvB
    CFeeRate rate6(1, 3);
    BOOST_CHECK_EQUAL(rate6.GetFeePerK(), 333);  // Integer division truncates
}

BOOST_AUTO_TEST_CASE(feerate_get_fee)
{
    // Fee rate of 1000 base units per kvB
    CFeeRate rate1(1000);

    // Fee for 1000 vB = (1000 * 1000 + 999) / 1000 = 1000
    BOOST_CHECK_EQUAL(rate1.GetFee(1000), 1000);

    // Fee for 500 vB = (1000 * 500 + 999) / 1000 = 500999 / 1000 = 500
    BOOST_CHECK_EQUAL(rate1.GetFee(500), 500);

    // Fee for 1 vB = (1000 * 1 + 999) / 1000 = 1999 / 1000 = 1
    BOOST_CHECK_EQUAL(rate1.GetFee(1), 1);

    // Fee for 0 vB = 0
    BOOST_CHECK_EQUAL(rate1.GetFee(0), 0);

    // Test rounding UP behavior
    // Rate = 1 per kvB, size = 1 vB -> (1 * 1 + 999) / 1000 = 1000/1000 = 1 (rounds up)
    CFeeRate rateSmall(1);
    BOOST_CHECK_EQUAL(rateSmall.GetFee(1), 1);

    // Rate = 1 per kvB, size = 999 vB -> (1 * 999 + 999) / 1000 = 1998/1000 = 1
    BOOST_CHECK_EQUAL(rateSmall.GetFee(999), 1);

    // Rate = 1 per kvB, size = 1000 vB -> (1 * 1000 + 999) / 1000 = 1999/1000 = 1
    BOOST_CHECK_EQUAL(rateSmall.GetFee(1000), 1);

    // Rate = 1 per kvB, size = 1001 vB -> (1 * 1001 + 999) / 1000 = 2000/1000 = 2
    BOOST_CHECK_EQUAL(rateSmall.GetFee(1001), 2);

    // High fee rate: 10000 per kvB = 10 per vB
    CFeeRate rateHigh(10000);
    BOOST_CHECK_EQUAL(rateHigh.GetFee(100), 1000);
    BOOST_CHECK_EQUAL(rateHigh.GetFee(250), 2500);
}

BOOST_AUTO_TEST_CASE(feerate_comparison)
{
    CFeeRate rate0;
    CFeeRate rate1(1000);
    CFeeRate rate2(2000);
    CFeeRate rate3(1000);  // Same as rate1

    // Less than
    BOOST_CHECK(rate0 < rate1);
    BOOST_CHECK(rate1 < rate2);
    BOOST_CHECK(!(rate1 < rate3));  // Equal
    BOOST_CHECK(!(rate2 < rate1));

    // Greater than
    BOOST_CHECK(rate2 > rate1);
    BOOST_CHECK(rate1 > rate0);
    BOOST_CHECK(!(rate1 > rate3));  // Equal
    BOOST_CHECK(!(rate1 > rate2));

    // Equality
    BOOST_CHECK(rate1 == rate3);
    BOOST_CHECK(!(rate1 == rate2));
    BOOST_CHECK(!(rate1 == rate0));

    // Inequality
    BOOST_CHECK(rate1 != rate2);
    BOOST_CHECK(rate1 != rate0);
    BOOST_CHECK(!(rate1 != rate3));

    // Less than or equal
    BOOST_CHECK(rate0 <= rate1);
    BOOST_CHECK(rate1 <= rate2);
    BOOST_CHECK(rate1 <= rate3);  // Equal
    BOOST_CHECK(!(rate2 <= rate1));

    // Greater than or equal
    BOOST_CHECK(rate2 >= rate1);
    BOOST_CHECK(rate1 >= rate0);
    BOOST_CHECK(rate1 >= rate3);  // Equal
    BOOST_CHECK(!(rate1 >= rate2));
}

BOOST_AUTO_TEST_CASE(feerate_arithmetic)
{
    CFeeRate rate1(1000);
    CFeeRate rate2(500);

    // Addition assignment
    CFeeRate rateSum = rate1;
    rateSum += rate2;
    BOOST_CHECK_EQUAL(rateSum.GetFeePerK(), 1500);

    // Addition operator
    CFeeRate rateAdd = rate1 + rate2;
    BOOST_CHECK_EQUAL(rateAdd.GetFeePerK(), 1500);

    // Multiple additions
    CFeeRate rateMulti(100);
    rateMulti += rate1;
    rateMulti += rate2;
    BOOST_CHECK_EQUAL(rateMulti.GetFeePerK(), 1600);

    // Multiplication by factor
    CFeeRate rateMul = rate1 * 3;
    BOOST_CHECK_EQUAL(rateMul.GetFeePerK(), 3000);

    // Multiplication with factor on left
    CFeeRate rateMulLeft = 2 * rate2;
    BOOST_CHECK_EQUAL(rateMulLeft.GetFeePerK(), 1000);

    // Multiplication by zero
    CFeeRate rateZeroMul = rate1 * 0;
    BOOST_CHECK_EQUAL(rateZeroMul.GetFeePerK(), 0);

    // Multiplication by negative
    CFeeRate rateNegMul = rate1 * -2;
    BOOST_CHECK_EQUAL(rateNegMul.GetFeePerK(), -2000);
}

BOOST_AUTO_TEST_CASE(feerate_serialization)
{
    CFeeRate original(12345);

    // Serialize
    std::vector<uint8_t> data;
    VectorWriter vw(data);
    ::Serialize(vw, original);

    // Verify data was written
    BOOST_CHECK(!data.empty());
    BOOST_CHECK_EQUAL(data.size(), sizeof(CAmount));  // 8 bytes for int64_t

    // Deserialize
    CFeeRate restored;
    VectorReader vr(data);
    ::Unserialize(vr, restored);

    // Verify roundtrip
    BOOST_CHECK_EQUAL(restored.GetFeePerK(), original.GetFeePerK());
    BOOST_CHECK(restored == original);
}

BOOST_AUTO_TEST_CASE(feerate_serialization_edge_cases)
{
    // Test serialization of zero rate
    CFeeRate zeroRate;
    std::vector<uint8_t> data1;
    VectorWriter vw1(data1);
    ::Serialize(vw1, zeroRate);
    CFeeRate restored1;
    VectorReader vr1(data1);
    ::Unserialize(vr1, restored1);
    BOOST_CHECK_EQUAL(restored1.GetFeePerK(), 0);

    // Test serialization of negative rate
    CFeeRate negRate(-5000);
    std::vector<uint8_t> data2;
    VectorWriter vw2(data2);
    ::Serialize(vw2, negRate);
    CFeeRate restored2;
    VectorReader vr2(data2);
    ::Unserialize(vr2, restored2);
    BOOST_CHECK_EQUAL(restored2.GetFeePerK(), -5000);

    // Test serialization of large rate
    CFeeRate largeRate(MAX_MONEY);
    std::vector<uint8_t> data3;
    VectorWriter vw3(data3);
    ::Serialize(vw3, largeRate);
    CFeeRate restored3;
    VectorReader vr3(data3);
    ::Unserialize(vr3, restored3);
    BOOST_CHECK_EQUAL(restored3.GetFeePerK(), MAX_MONEY);
}

BOOST_AUTO_TEST_CASE(feerate_tostring)
{
    // Test INT/kvB format
    CFeeRate rate1(10000);  // 1 INT per kvB (COIN = 10000)
    std::string str1 = rate1.ToString(FeeRateFormat::INT_KVB);
    BOOST_CHECK(str1.find("1.0000") != std::string::npos);
    BOOST_CHECK(str1.find("INT/kvB") != std::string::npos);

    // Test int/vB format
    CFeeRate rate2(1000);  // 1000 base units per kvB = 1 int per vB
    std::string str2 = rate2.ToString(FeeRateFormat::INT_VB);
    BOOST_CHECK(str2.find("1") != std::string::npos);
    BOOST_CHECK(str2.find("int/vB") != std::string::npos);

    // Default format should be INT_KVB
    std::string strDefault = rate1.ToString();
    BOOST_CHECK(strDefault.find("INT/kvB") != std::string::npos);

    // Zero rate
    CFeeRate rateZero;
    std::string strZero = rateZero.ToString(FeeRateFormat::INT_KVB);
    BOOST_CHECK(strZero.find("0.0000") != std::string::npos);

    // Small rate
    CFeeRate rateSmall(100);  // 0.01 INT per kvB
    std::string strSmall = rateSmall.ToString(FeeRateFormat::INT_KVB);
    BOOST_CHECK(strSmall.find("0.0100") != std::string::npos);
}

BOOST_AUTO_TEST_SUITE_END() // feerate_tests

// ============================================================================
// RBF Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(rbf_tests)

// Helper to create a transaction with specific sequence number
static CTransactionRef MakeTxWithSequence(uint32_t sequence, uint32_t prevout_n = 0)
{
    CMutableTransaction mtx;
    mtx.nVersion = 2;

    uint256 prevhash;
    prevhash.SetHex("1234567890abcdef1234567890abcdef1234567890abcdef1234567890abcdef");
    CTxIn txin(COutPoint(prevhash, prevout_n), std::vector<uint8_t>{0x00});
    txin.nSequence = sequence;
    mtx.vin.push_back(std::move(txin));

    mtx.vout.emplace_back(50 * COIN, std::vector<uint8_t>{0x76, 0xa9});

    return MakeTransactionRef(mtx);
}

// Helper to create a transaction with multiple inputs
static CTransactionRef MakeTxWithMultipleInputs(
    const std::vector<std::pair<uint256, uint32_t>>& inputs,
    const std::vector<uint32_t>& sequences)
{
    CMutableTransaction mtx;
    mtx.nVersion = 2;

    for (size_t i = 0; i < inputs.size(); ++i) {
        CTxIn txin(COutPoint(inputs[i].first, inputs[i].second), std::vector<uint8_t>{0x00});
        txin.nSequence = (i < sequences.size()) ? sequences[i] : CTxIn::SEQUENCE_FINAL;
        mtx.vin.push_back(std::move(txin));
    }

    mtx.vout.emplace_back(100 * COIN, std::vector<uint8_t>{0x76, 0xa9});

    return MakeTransactionRef(mtx);
}

BOOST_AUTO_TEST_CASE(rbf_sequence_final)
{
    // SEQUENCE_FINAL (0xFFFFFFFF) should NOT signal RBF
    auto txFinal = MakeTxWithSequence(CTxIn::SEQUENCE_FINAL);
    BOOST_CHECK(!policy::IsRBFOptInEmptyMempool(*txFinal));

    // Sequence 0xFFFFFFFE (MAX - 1) also should NOT signal RBF
    // This is used for relative time locks
    auto txTimeLock = MakeTxWithSequence(0xFFFFFFFE);
    BOOST_CHECK(!policy::IsRBFOptInEmptyMempool(*txTimeLock));
}

BOOST_AUTO_TEST_CASE(rbf_sequence_replaceable)
{
    // Sequence < 0xFFFFFFFE should signal RBF

    // 0xFFFFFFFD signals RBF
    auto txRBF1 = MakeTxWithSequence(0xFFFFFFFD);
    BOOST_CHECK(policy::IsRBFOptInEmptyMempool(*txRBF1));

    // 0x00000000 signals RBF
    auto txRBF2 = MakeTxWithSequence(0x00000000);
    BOOST_CHECK(policy::IsRBFOptInEmptyMempool(*txRBF2));

    // Any value < 0xFFFFFFFE signals RBF
    auto txRBF3 = MakeTxWithSequence(0x80000000);
    BOOST_CHECK(policy::IsRBFOptInEmptyMempool(*txRBF3));

    auto txRBF4 = MakeTxWithSequence(1);
    BOOST_CHECK(policy::IsRBFOptInEmptyMempool(*txRBF4));
}

BOOST_AUTO_TEST_CASE(rbf_opt_in_empty_mempool)
{
    // Test with multiple inputs - any input signaling RBF makes tx replaceable

    uint256 hash1, hash2;
    hash1.SetHex("1111111111111111111111111111111111111111111111111111111111111111");
    hash2.SetHex("2222222222222222222222222222222222222222222222222222222222222222");

    // All inputs final - not RBF
    auto txAllFinal = MakeTxWithMultipleInputs(
        {{hash1, 0}, {hash2, 1}},
        {CTxIn::SEQUENCE_FINAL, CTxIn::SEQUENCE_FINAL});
    BOOST_CHECK(!policy::IsRBFOptInEmptyMempool(*txAllFinal));

    // First input signals RBF - is RBF
    auto txFirstRBF = MakeTxWithMultipleInputs(
        {{hash1, 0}, {hash2, 1}},
        {0xFFFFFFFD, CTxIn::SEQUENCE_FINAL});
    BOOST_CHECK(policy::IsRBFOptInEmptyMempool(*txFirstRBF));

    // Second input signals RBF - is RBF
    auto txSecondRBF = MakeTxWithMultipleInputs(
        {{hash1, 0}, {hash2, 1}},
        {CTxIn::SEQUENCE_FINAL, 0xFFFFFFFD});
    BOOST_CHECK(policy::IsRBFOptInEmptyMempool(*txSecondRBF));

    // Both inputs signal RBF - is RBF
    auto txBothRBF = MakeTxWithMultipleInputs(
        {{hash1, 0}, {hash2, 1}},
        {0x00000000, 0xFFFFFFFD});
    BOOST_CHECK(policy::IsRBFOptInEmptyMempool(*txBothRBF));
}

BOOST_AUTO_TEST_CASE(rbf_pays_for_replacement)
{
    // Test PaysForRBF function

    // Replacement with higher absolute fee
    // Replacement fee = 2000, conflict fees = 1000, replacement size = 200 vB
    // Required: fee > conflict_fees AND fee covers relay bandwidth
    auto result1 = policy::PaysForRBF(2000, 200, 1000, MIN_RELAY_FEE_PER_KB);
    BOOST_CHECK(result1.sufficient);
    BOOST_CHECK_EQUAL(result1.actual_fee, 2000);

    // Exact calculation:
    // Rule 3: Must pay > conflict_fees -> 2000 > 1000 OK
    // Rule 4: Must cover own bandwidth -> fee >= (size * relay_rate / 1000)
    //         For size=200, relay=100/kvB -> min = (200 * 100) / 1000 = 20
    //         2000 >= 20 OK

    // Replacement with exactly equal fee should fail
    // Rule 3 passes (1000 >= 1000), but rule 4 fails because additional_fee = 0
    // which is less than the incremental relay fee (20 for size=200, rate=100)
    auto result2 = policy::PaysForRBF(1000, 200, 1000, MIN_RELAY_FEE_PER_KB);
    BOOST_CHECK(!result2.sufficient);

    // Replacement with higher fee but insufficient for relay
    // High relay rate scenario
    CAmount highRelayRate = 1000000;  // 100 INT per kvB
    // size = 200, relay = 1000000/kvB -> min = (200 * 1000000) / 1000 = 200000
    auto result3 = policy::PaysForRBF(5000, 200, 1000, highRelayRate);
    BOOST_CHECK(!result3.sufficient);
    BOOST_CHECK_GT(result3.required_fee, result3.actual_fee);
}

BOOST_AUTO_TEST_CASE(rbf_pays_insufficient)
{
    // Test cases where replacement does not pay enough

    // Lower absolute fee than conflicts
    auto result1 = policy::PaysForRBF(500, 100, 1000, MIN_RELAY_FEE_PER_KB);
    BOOST_CHECK(!result1.sufficient);
    BOOST_CHECK(!result1.error.empty());

    // Zero fee
    auto result2 = policy::PaysForRBF(0, 100, 1000, MIN_RELAY_FEE_PER_KB);
    BOOST_CHECK(!result2.sufficient);

    // Negative fee (invalid)
    auto result3 = policy::PaysForRBF(-100, 100, 1000, MIN_RELAY_FEE_PER_KB);
    BOOST_CHECK(!result3.sufficient);

    // Large replacement that doesn't cover bandwidth
    // size = 10000 vB, relay = 1000/kvB -> min incremental = (10000 * 1000) / 1000 = 10000
    // Need: conflict_fees + incremental = 1000 + 10000 = 11000
    auto result4 = policy::PaysForRBF(5000, 10000, 1000, 1000);
    BOOST_CHECK(!result4.sufficient);
    BOOST_CHECK_GE(result4.required_fee, 11000);
}

BOOST_AUTO_TEST_CASE(rbf_virtual_transaction_size)
{
    // Test GetVirtualTransactionSize helper

    auto tx = MakeTxWithSequence(CTxIn::SEQUENCE_FINAL);
    size_t vsize = policy::GetVirtualTransactionSize(*tx);

    // Virtual size should be positive and reasonable
    BOOST_CHECK(vsize > 0);

    // For INTcoin (no witness discount), vsize equals serialized size
    size_t serializedSize = ::GetSerializeSize(*tx);
    BOOST_CHECK_EQUAL(vsize, serializedSize);
}

BOOST_AUTO_TEST_CASE(rbf_incremental_relay_fee)
{
    // Test GetIncrementalRelayFee helper

    // size = 1000 vB, relay = 1000/kvB -> (1000 * 1000) / 1000 = 1000
    CAmount fee1 = policy::GetIncrementalRelayFee(1000, 1000);
    BOOST_CHECK_EQUAL(fee1, 1000);

    // size = 100 vB, relay = 1000/kvB -> (100 * 1000) / 1000 = 100
    CAmount fee2 = policy::GetIncrementalRelayFee(100, 1000);
    BOOST_CHECK_EQUAL(fee2, 100);

    // size = 0 vB -> 0
    CAmount fee3 = policy::GetIncrementalRelayFee(0, 1000);
    BOOST_CHECK_EQUAL(fee3, 0);

    // Minimum relay fee
    CAmount fee4 = policy::GetIncrementalRelayFee(250, MIN_RELAY_FEE_PER_KB);
    // (250 * 100) / 1000 = 25
    BOOST_CHECK_EQUAL(fee4, 25);
}

BOOST_AUTO_TEST_CASE(rbf_with_mempool)
{
    // Test RBF checking with actual mempool

    mempool::Mempool pool;

    // Add a non-RBF transaction
    auto txNonRBF = MakeTxWithSequence(CTxIn::SEQUENCE_FINAL, 0);
    pool.AddTx(txNonRBF, 1000, 100);

    // Add an RBF transaction
    auto txRBF = MakeTxWithSequence(0xFFFFFFFD, 1);
    pool.AddTx(txRBF, 1000, 100);

    // Check RBF state with mempool
    auto stateNonRBF = policy::IsRBFOptIn(*txNonRBF, pool);
    BOOST_CHECK(stateNonRBF == policy::RBFTransactionState::FINAL);

    auto stateRBF = policy::IsRBFOptIn(*txRBF, pool);
    BOOST_CHECK(stateRBF == policy::RBFTransactionState::REPLACEABLE_BIP125);
}

BOOST_AUTO_TEST_CASE(rbf_entries_disjoint)
{
    // Test EntriesAndTxidsDisjoint

    uint256 hash1, hash2, hash3;
    hash1.SetHex("1111111111111111111111111111111111111111111111111111111111111111");
    hash2.SetHex("2222222222222222222222222222222222222222222222222222222222222222");
    hash3.SetHex("3333333333333333333333333333333333333333333333333333333333333333");

    // Disjoint sets
    std::set<uint256> ancestors = {hash1, hash2};
    std::set<uint256> conflicts = {hash3};
    std::string error;
    BOOST_CHECK(policy::EntriesAndTxidsDisjoint(ancestors, conflicts, error));
    BOOST_CHECK(error.empty());

    // Overlapping sets
    std::set<uint256> conflicts2 = {hash2, hash3};
    BOOST_CHECK(!policy::EntriesAndTxidsDisjoint(ancestors, conflicts2, error));
    BOOST_CHECK(!error.empty());

    // Both empty - trivially disjoint
    std::set<uint256> empty;
    error.clear();
    BOOST_CHECK(policy::EntriesAndTxidsDisjoint(empty, empty, error));
}

BOOST_AUTO_TEST_CASE(rbf_max_replacement_candidates)
{
    // Verify MAX_REPLACEMENT_CANDIDATES constant
    BOOST_CHECK_EQUAL(policy::MAX_REPLACEMENT_CANDIDATES, 100u);
}

BOOST_AUTO_TEST_SUITE_END() // rbf_tests

BOOST_AUTO_TEST_SUITE_END() // policy_tests
