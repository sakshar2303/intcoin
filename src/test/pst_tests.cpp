// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <pst/pst.h>

#include <crypto/crypto.h>
#include <primitives/transaction.h>
#include <script/interpreter.h>
#include <wallet/wallet.h>
#include <test/util/setup_common.h>

#include <boost/test/unit_test.hpp>

#include <memory>

BOOST_AUTO_TEST_SUITE(pst_tests)

// =============================================================================
// Test Fixtures
// =============================================================================

struct PSTTestFixture {
    PSTTestFixture() {
        crypto::Initialize();
    }

    ~PSTTestFixture() {
        crypto::Shutdown();
    }

    // Create a simple test transaction
    CMutableTransaction CreateTestTx() {
        CMutableTransaction mtx;
        mtx.nVersion = 2;
        mtx.nLockTime = 0;

        // Add a dummy input
        CTxIn input;
        input.prevout.hash = uint256::ONE;
        input.prevout.n = 0;
        input.nSequence = 0xfffffffe;
        mtx.vin.push_back(input);

        // Add a dummy output
        CTxOut output;
        output.nValue = 50000;
        output.scriptPubKey = std::vector<uint8_t>{OP_DUP, OP_HASH160};
        // Add 20 bytes for pubkey hash
        for (int i = 0; i < 20; ++i) {
            output.scriptPubKey.push_back(static_cast<uint8_t>(i));
        }
        output.scriptPubKey.push_back(OP_EQUALVERIFY);
        output.scriptPubKey.push_back(OP_CHECKSIG);
        mtx.vout.push_back(output);

        return mtx;
    }

    // Generate a test key pair
    wallet::CKey GenerateKey() {
        wallet::CKey key;
        key.MakeNewKey();
        return key;
    }
};

// =============================================================================
// Basic PST Tests
// =============================================================================

BOOST_FIXTURE_TEST_CASE(pst_creation, PSTTestFixture) {
    CMutableTransaction mtx = CreateTestTx();
    pst::PartiallySignedTransaction pst(mtx);

    BOOST_CHECK(!pst.IsNull());
    BOOST_CHECK_EQUAL(pst.inputs.size(), mtx.vin.size());
    BOOST_CHECK_EQUAL(pst.outputs.size(), mtx.vout.size());
    BOOST_CHECK(!pst.IsComplete());
}

BOOST_FIXTURE_TEST_CASE(pst_create_from_outpoints, PSTTestFixture) {
    std::vector<COutPoint> inputs;
    inputs.emplace_back(uint256::ONE, 0);
    inputs.emplace_back(uint256::ONE, 1);

    std::vector<CTxOut> outputs;
    CTxOut out1, out2;
    out1.nValue = 50000;
    out2.nValue = 40000;
    outputs.push_back(out1);
    outputs.push_back(out2);

    auto pst = pst::CreatePST(inputs, outputs, 0, 2);

    BOOST_CHECK(!pst.IsNull());
    BOOST_CHECK_EQUAL(pst.inputs.size(), 2);
    BOOST_CHECK_EQUAL(pst.outputs.size(), 2);
    BOOST_CHECK(pst.tx.has_value());
    BOOST_CHECK_EQUAL(pst.tx->vin.size(), 2);
    BOOST_CHECK_EQUAL(pst.tx->vout.size(), 2);
}

BOOST_FIXTURE_TEST_CASE(pst_input_has_utxo, PSTTestFixture) {
    pst::PSTInput input;

    // Initially no UTXO
    BOOST_CHECK(!input.HasUTXO());

    // Add witness UTXO
    CTxOut utxo;
    utxo.nValue = 100000;
    input.witness_utxo = utxo;

    BOOST_CHECK(input.HasUTXO());
}

BOOST_FIXTURE_TEST_CASE(pst_input_finalization, PSTTestFixture) {
    pst::PSTInput input;

    // Initially not finalized
    BOOST_CHECK(!input.IsFinalized());

    // Add final script
    CScript finalScript;
    finalScript << std::vector<uint8_t>(72, 0x30);  // Dummy signature
    input.final_script_sig = finalScript;

    BOOST_CHECK(input.IsFinalized());
}

// =============================================================================
// Serialization Tests
// =============================================================================

BOOST_FIXTURE_TEST_CASE(pst_serialization_roundtrip, PSTTestFixture) {
    // Create a PST
    CMutableTransaction mtx = CreateTestTx();
    pst::PartiallySignedTransaction pst(mtx);

    // Add some UTXO data
    CTxOut utxo;
    utxo.nValue = 100000;
    utxo.scriptPubKey = std::vector<uint8_t>{0x00, 0x14};
    for (int i = 0; i < 20; ++i) {
        utxo.scriptPubKey.push_back(static_cast<uint8_t>(i));
    }
    pst.inputs[0].witness_utxo = utxo;

    // Serialize
    auto serialized = pst.Serialize();
    BOOST_CHECK(!serialized.empty());

    // Check magic bytes
    BOOST_CHECK_EQUAL(serialized[0], 'p');
    BOOST_CHECK_EQUAL(serialized[1], 's');
    BOOST_CHECK_EQUAL(serialized[2], 't');
    BOOST_CHECK_EQUAL(serialized[3], 0xff);

    // Deserialize
    pst::PSTError error;
    auto deserialized = pst::PartiallySignedTransaction::Deserialize(serialized, &error);

    BOOST_CHECK(deserialized.has_value());
    BOOST_CHECK(error == pst::PSTError::OK);
}

BOOST_FIXTURE_TEST_CASE(pst_base64_roundtrip, PSTTestFixture) {
    CMutableTransaction mtx = CreateTestTx();
    pst::PartiallySignedTransaction pst(mtx);

    // To base64
    std::string base64 = pst.ToBase64();
    BOOST_CHECK(!base64.empty());

    // Check it starts with PST magic in base64 ("cHN0" = "pst")
    BOOST_CHECK(base64.substr(0, 4) == "cHN0");

    // From base64
    pst::PSTError error;
    auto decoded = pst::PartiallySignedTransaction::FromBase64(base64, &error);

    BOOST_CHECK(decoded.has_value());
    BOOST_CHECK(error == pst::PSTError::OK);
}

BOOST_FIXTURE_TEST_CASE(pst_invalid_magic, PSTTestFixture) {
    std::vector<uint8_t> invalid = {'b', 'a', 'd', 0x00, 0x00};

    pst::PSTError error;
    auto result = pst::PartiallySignedTransaction::Deserialize(invalid, &error);

    BOOST_CHECK(!result.has_value());
    BOOST_CHECK(error == pst::PSTError::INVALID_MAGIC);
}

// =============================================================================
// Merge Tests
// =============================================================================

BOOST_FIXTURE_TEST_CASE(pst_input_merge, PSTTestFixture) {
    pst::PSTInput input1, input2;

    // Input 1 has UTXO
    CTxOut utxo;
    utxo.nValue = 100000;
    input1.witness_utxo = utxo;

    // Input 2 has partial signature
    wallet::CKey key;
    key.MakeNewKey();
    wallet::CPubKey pubkey = key.GetPubKey();
    std::vector<uint8_t> sig(4627, 0x42);  // Dummy Dilithium signature
    input2.partial_sigs[pubkey] = sig;

    // Merge
    input1.Merge(input2);

    // Check merged result
    BOOST_CHECK(input1.HasUTXO());
    BOOST_CHECK_EQUAL(input1.partial_sigs.size(), 1);
    BOOST_CHECK(input1.partial_sigs.count(pubkey) == 1);
}

BOOST_FIXTURE_TEST_CASE(pst_merge, PSTTestFixture) {
    CMutableTransaction mtx = CreateTestTx();

    pst::PartiallySignedTransaction pst1(mtx);
    pst::PartiallySignedTransaction pst2(mtx);

    // PST1 has UTXO
    CTxOut utxo;
    utxo.nValue = 100000;
    pst1.inputs[0].witness_utxo = utxo;

    // PST2 has signature
    wallet::CKey key;
    key.MakeNewKey();
    wallet::CPubKey pubkey = key.GetPubKey();
    std::vector<uint8_t> sig(4627, 0x42);
    pst2.inputs[0].partial_sigs[pubkey] = sig;

    // Merge
    auto error = pst1.Merge(pst2);
    BOOST_CHECK(error == pst::PSTError::OK);

    // Check merged result
    BOOST_CHECK(pst1.inputs[0].HasUTXO());
    BOOST_CHECK_EQUAL(pst1.inputs[0].partial_sigs.size(), 1);
}

BOOST_FIXTURE_TEST_CASE(pst_combine_function, PSTTestFixture) {
    CMutableTransaction mtx = CreateTestTx();

    pst::PartiallySignedTransaction pst1(mtx);
    pst::PartiallySignedTransaction pst2(mtx);

    // Add different data to each
    CTxOut utxo;
    utxo.nValue = 100000;
    pst1.inputs[0].witness_utxo = utxo;

    pst2.inputs[0].sighash_type = 1;  // SIGHASH_ALL

    // Combine
    std::vector<pst::PartiallySignedTransaction> psts = {pst1, pst2};
    pst::PSTError error;
    auto combined = pst::CombinePSTs(psts, &error);

    BOOST_CHECK(combined.has_value());
    BOOST_CHECK(error == pst::PSTError::OK);
    BOOST_CHECK(combined->inputs[0].HasUTXO());
    BOOST_CHECK(combined->inputs[0].sighash_type.has_value());
    BOOST_CHECK_EQUAL(*combined->inputs[0].sighash_type, 1);
}

// =============================================================================
// Analysis Tests
// =============================================================================

BOOST_FIXTURE_TEST_CASE(pst_analysis, PSTTestFixture) {
    CMutableTransaction mtx = CreateTestTx();
    pst::PartiallySignedTransaction pst(mtx);

    auto analysis = pst::AnalyzePST(pst);

    BOOST_CHECK_EQUAL(analysis.inputs_total, 1);
    BOOST_CHECK_EQUAL(analysis.inputs_signed, 0);
    BOOST_CHECK_EQUAL(analysis.inputs_finalized, 0);
    BOOST_CHECK(!analysis.is_complete);
    BOOST_CHECK(!analysis.is_signable);  // No UTXO
    BOOST_CHECK_EQUAL(analysis.missing_utxo.size(), 1);
    BOOST_CHECK_EQUAL(analysis.missing_sigs.size(), 1);
}

BOOST_FIXTURE_TEST_CASE(pst_analysis_with_utxo, PSTTestFixture) {
    CMutableTransaction mtx = CreateTestTx();
    pst::PartiallySignedTransaction pst(mtx);

    // Add UTXO
    CTxOut utxo;
    utxo.nValue = 100000;
    pst.inputs[0].witness_utxo = utxo;

    auto analysis = pst::AnalyzePST(pst);

    BOOST_CHECK(analysis.is_signable);
    BOOST_CHECK(analysis.missing_utxo.empty());
}

BOOST_FIXTURE_TEST_CASE(pst_analysis_complete, PSTTestFixture) {
    CMutableTransaction mtx = CreateTestTx();
    pst::PartiallySignedTransaction pst(mtx);

    // Mark as finalized
    CScript finalScript;
    finalScript << std::vector<uint8_t>(4627, 0x30);
    pst.inputs[0].final_script_sig = finalScript;

    auto analysis = pst::AnalyzePST(pst);

    BOOST_CHECK(analysis.is_complete);
    BOOST_CHECK_EQUAL(analysis.inputs_finalized, 1);
}

// =============================================================================
// Fee Calculation Tests
// =============================================================================

BOOST_FIXTURE_TEST_CASE(pst_fee_calculation, PSTTestFixture) {
    CMutableTransaction mtx;
    mtx.nVersion = 2;

    // Input
    CTxIn input;
    input.prevout.hash = uint256::ONE;
    input.prevout.n = 0;
    mtx.vin.push_back(input);

    // Output
    CTxOut output;
    output.nValue = 90000;  // 90000 base units
    mtx.vout.push_back(output);

    pst::PartiallySignedTransaction pst(mtx);

    // Without UTXO, fee is unknown
    BOOST_CHECK(!pst.GetFee().has_value());

    // Add UTXO with 100000 base units
    CTxOut utxo;
    utxo.nValue = 100000;
    pst.inputs[0].witness_utxo = utxo;

    // Now fee should be 10000 base units
    auto fee = pst.GetFee();
    BOOST_CHECK(fee.has_value());
    BOOST_CHECK_EQUAL(*fee, 10000);
}

// =============================================================================
// Error Handling Tests
// =============================================================================

BOOST_FIXTURE_TEST_CASE(pst_error_strings, PSTTestFixture) {
    // Test that all error codes have strings
    BOOST_CHECK(strlen(pst::PSTErrorString(pst::PSTError::OK)) > 0);
    BOOST_CHECK(strlen(pst::PSTErrorString(pst::PSTError::INVALID_MAGIC)) > 0);
    BOOST_CHECK(strlen(pst::PSTErrorString(pst::PSTError::INVALID_FORMAT)) > 0);
    BOOST_CHECK(strlen(pst::PSTErrorString(pst::PSTError::MISSING_UTXO)) > 0);
    BOOST_CHECK(strlen(pst::PSTErrorString(pst::PSTError::SIGNING_FAILED)) > 0);
}

// =============================================================================
// Utility Function Tests
// =============================================================================

BOOST_FIXTURE_TEST_CASE(pst_is_pst_string, PSTTestFixture) {
    // Valid PST base64 header
    BOOST_CHECK(pst::IsPSTString("cHN0ff00..."));

    // Valid PST hex header
    BOOST_CHECK(pst::IsPSTString("70737401ff..."));

    // Invalid
    BOOST_CHECK(!pst::IsPSTString("hello"));
    BOOST_CHECK(!pst::IsPSTString(""));
}

BOOST_FIXTURE_TEST_CASE(pst_decode_pst, PSTTestFixture) {
    CMutableTransaction mtx = CreateTestTx();
    pst::PartiallySignedTransaction pst(mtx);

    // Test base64 decode
    std::string base64 = pst.ToBase64();
    pst::PSTError error;
    auto decoded = pst::DecodePST(base64, &error);

    BOOST_CHECK(decoded.has_value());
    BOOST_CHECK(error == pst::PSTError::OK);

    // Test hex decode
    auto serialized = pst.Serialize();
    std::string hex = test_util::HexStr(serialized);
    auto decodedHex = pst::DecodePST(hex, &error);

    BOOST_CHECK(decodedHex.has_value());
    BOOST_CHECK(error == pst::PSTError::OK);
}

// =============================================================================
// Key Origin Tests
// =============================================================================

BOOST_FIXTURE_TEST_CASE(key_origin_info, PSTTestFixture) {
    pst::KeyOriginInfo origin;

    // Set fingerprint
    origin.fingerprint[0] = 0x12;
    origin.fingerprint[1] = 0x34;
    origin.fingerprint[2] = 0x56;
    origin.fingerprint[3] = 0x78;

    // Set path m/44'/2210'/0'/0/0
    origin.path = {
        0x8000002c,  // 44'
        0x800008a2,  // 2210'
        0x80000000,  // 0'
        0,           // 0
        0            // 0
    };

    // Test equality
    pst::KeyOriginInfo origin2 = origin;
    BOOST_CHECK(origin == origin2);

    // Test inequality
    origin2.fingerprint[0] = 0x00;
    BOOST_CHECK(!(origin == origin2));
}

BOOST_AUTO_TEST_SUITE_END()
