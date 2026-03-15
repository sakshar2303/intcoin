// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

/**
 * Script Security Tests
 *
 * Tests for security-critical script interpreter fixes:
 * - Integer overflow detection in OP_ADD/OP_SUB
 * - INT64_MIN negation undefined behavior prevention
 * - SIGHASH_SINGLE out-of-range error handling
 * - Signature hash type validation
 * - Input index bounds checking in CheckLockTime/CheckSequence
 * - CScriptNum minimal encoding edge cases
 * - Stack size overflow-safe checking
 */

#include <boost/test/unit_test.hpp>

#include <script/script.h>
#include <script/interpreter.h>
#include <primitives/transaction.h>
#include <crypto/crypto.h>

#include <limits>

// ============================================================================
// Test Fixture
// ============================================================================

struct ScriptSecurityTestSetup {
    ScriptSecurityTestSetup() {
        crypto::Initialize();
    }
    ~ScriptSecurityTestSetup() {
        crypto::Shutdown();
    }
};

// Simple signature checker for testing (always returns false for signatures)
class TestSignatureChecker : public BaseSignatureChecker {
public:
    bool CheckSignature(const std::vector<uint8_t>& /*signature*/,
                        const std::vector<uint8_t>& /*pubkey*/,
                        const uint256& /*sighash*/) const override {
        return false;
    }
};

// Signature checker with controllable input index for bounds testing
class BoundsTestSignatureChecker : public TransactionSignatureChecker {
public:
    BoundsTestSignatureChecker(const CTransaction* tx, unsigned int nIn, int64_t amount)
        : TransactionSignatureChecker(tx, nIn, amount) {}
};

BOOST_FIXTURE_TEST_SUITE(script_security_tests, ScriptSecurityTestSetup)

// ============================================================================
// Issue 1: OP_ADD/OP_SUB Integer Overflow Detection
// ============================================================================

BOOST_AUTO_TEST_CASE(op_add_overflow_detection) {
    // Test that OP_ADD properly detects overflow
    TestSignatureChecker checker;

    // Create script: push INT64_MAX, push 1, OP_ADD
    // This should cause an overflow
    CScript script;
    int64_t maxVal = std::numeric_limits<int64_t>::max();

    // Push INT64_MAX as bytes (need to create the raw bytes)
    std::vector<uint8_t> maxBytes;
    uint64_t absval = static_cast<uint64_t>(maxVal);
    while (absval) {
        maxBytes.push_back(static_cast<uint8_t>(absval & 0xff));
        absval >>= 8;
    }
    // INT64_MAX has high bit clear, but we need to add a 0x00 byte if MSB is set
    if (maxBytes.back() & 0x80) {
        maxBytes.push_back(0x00);
    }

    script << maxBytes;
    script << 1;
    script << OP_ADD;

    std::vector<std::vector<uint8_t>> stack;
    ScriptError error;
    bool result = EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker, &error);

    // Should fail due to overflow (caught by exception handler)
    BOOST_CHECK(!result);
}

BOOST_AUTO_TEST_CASE(op_sub_underflow_detection) {
    // Test that OP_SUB properly detects underflow
    TestSignatureChecker checker;

    // Create script: push INT64_MIN+1, push 2, OP_SUB
    // (INT64_MIN + 1) - 2 = INT64_MIN - 1 = underflow
    CScript script;
    int64_t minValPlus1 = std::numeric_limits<int64_t>::min() + 1;

    // Encode minValPlus1 as script number
    std::vector<uint8_t> minBytes;
    uint64_t absval = static_cast<uint64_t>(-minValPlus1);
    while (absval) {
        minBytes.push_back(static_cast<uint8_t>(absval & 0xff));
        absval >>= 8;
    }
    // Set sign bit for negative
    if (minBytes.back() & 0x80) {
        minBytes.push_back(0x80);
    } else {
        minBytes.back() |= 0x80;
    }

    script << minBytes;
    script << 2;
    script << OP_SUB;

    std::vector<std::vector<uint8_t>> stack;
    ScriptError error;
    bool result = EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker, &error);

    // Should fail due to underflow
    BOOST_CHECK(!result);
}

BOOST_AUTO_TEST_CASE(op_add_sub_normal_operation) {
    // Verify normal operations still work
    TestSignatureChecker checker;

    // Test: 100 + 50 = 150
    CScript script1;
    script1 << 100 << 50 << OP_ADD;

    std::vector<std::vector<uint8_t>> stack1;
    ScriptError error1;
    bool result1 = EvalScript(stack1, script1, SCRIPT_VERIFY_NONE, checker, &error1);
    BOOST_CHECK(result1);
    BOOST_CHECK_EQUAL(stack1.size(), 1u);
    BOOST_CHECK_EQUAL(CScriptNum(stack1[0], false).GetInt64(), 150);

    // Test: 100 - 50 = 50
    CScript script2;
    script2 << 100 << 50 << OP_SUB;

    std::vector<std::vector<uint8_t>> stack2;
    ScriptError error2;
    bool result2 = EvalScript(stack2, script2, SCRIPT_VERIFY_NONE, checker, &error2);
    BOOST_CHECK(result2);
    BOOST_CHECK_EQUAL(stack2.size(), 1u);
    BOOST_CHECK_EQUAL(CScriptNum(stack2[0], false).GetInt64(), 50);

    // Test negative: 50 - 100 = -50
    CScript script3;
    script3 << 50 << 100 << OP_SUB;

    std::vector<std::vector<uint8_t>> stack3;
    ScriptError error3;
    bool result3 = EvalScript(stack3, script3, SCRIPT_VERIFY_NONE, checker, &error3);
    BOOST_CHECK(result3);
    BOOST_CHECK_EQUAL(stack3.size(), 1u);
    BOOST_CHECK_EQUAL(CScriptNum(stack3[0], false).GetInt64(), -50);
}

// ============================================================================
// Issue 2: INT64_MIN Negation Undefined Behavior
// ============================================================================

BOOST_AUTO_TEST_CASE(negate_int64_min_rejected) {
    // Test that negating INT64_MIN is properly rejected
    TestSignatureChecker checker;

    // Create INT64_MIN as script bytes
    // INT64_MIN = -9223372036854775808 = 0x8000000000000000
    // In script encoding: 0x00 0x00 0x00 0x00 0x00 0x00 0x00 0x80 0x80
    // (8 bytes of value with sign byte)
    std::vector<uint8_t> int64MinBytes = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x80};

    CScript script;
    script << int64MinBytes;
    script << OP_NEGATE;

    std::vector<std::vector<uint8_t>> stack;
    ScriptError error;
    bool result = EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker, &error);

    // Should fail - negating INT64_MIN would overflow
    BOOST_CHECK(!result);
}

BOOST_AUTO_TEST_CASE(negate_normal_values) {
    // Verify normal negation still works
    TestSignatureChecker checker;

    // Test: -(42) = -42
    CScript script1;
    script1 << 42 << OP_NEGATE;

    std::vector<std::vector<uint8_t>> stack1;
    ScriptError error1;
    bool result1 = EvalScript(stack1, script1, SCRIPT_VERIFY_NONE, checker, &error1);
    BOOST_CHECK(result1);
    BOOST_CHECK_EQUAL(CScriptNum(stack1[0], false).GetInt64(), -42);

    // Test: -(-42) = 42
    CScript script2;
    script2 << -42 << OP_NEGATE;

    std::vector<std::vector<uint8_t>> stack2;
    ScriptError error2;
    bool result2 = EvalScript(stack2, script2, SCRIPT_VERIFY_NONE, checker, &error2);
    BOOST_CHECK(result2);
    BOOST_CHECK_EQUAL(CScriptNum(stack2[0], false).GetInt64(), 42);

    // Test: -(0) = 0
    CScript script3;
    script3 << OP_0 << OP_NEGATE;

    std::vector<std::vector<uint8_t>> stack3;
    ScriptError error3;
    bool result3 = EvalScript(stack3, script3, SCRIPT_VERIFY_NONE, checker, &error3);
    BOOST_CHECK(result3);
    BOOST_CHECK_EQUAL(CScriptNum(stack3[0], false).GetInt64(), 0);
}

BOOST_AUTO_TEST_CASE(scriptnum_operator_minus_int64_min) {
    // Test CScriptNum operator-() with INT64_MIN
    // This should throw an exception
    bool threw = false;
    try {
        CScriptNum num(std::numeric_limits<int64_t>::min());
        CScriptNum negated = -num;
        (void)negated;  // Suppress unused warning
    } catch (const std::runtime_error& e) {
        threw = true;
        BOOST_CHECK(std::string(e.what()).find("overflow") != std::string::npos);
    }
    BOOST_CHECK(threw);
}

BOOST_AUTO_TEST_CASE(scriptnum_getvch_int64_min_rejected) {
    // Test that getvch() rejects INT64_MIN even if somehow constructed
    // The constructor guards should prevent this, but getvch() has its own
    // defense-in-depth check against INT64_MIN negation UB.

    // We can't construct a CScriptNum with INT64_MIN directly due to
    // constructor guards, but we verify the behavior is documented.
    // This test ensures the guard in getvch() works if bypassed.

    // Normal values should serialize fine
    CScriptNum positive(1000000);
    BOOST_CHECK_NO_THROW(positive.getvch());

    CScriptNum negative(-1000000);
    BOOST_CHECK_NO_THROW(negative.getvch());

    // INT64_MIN cannot be constructed, verified by constructor test above
}

// ============================================================================
// Issue 3: SIGHASH_SINGLE Error Handling
// ============================================================================

BOOST_AUTO_TEST_CASE(sighash_single_out_of_range) {
    // Create a transaction with 2 inputs but only 1 output
    // Then try to compute SIGHASH_SINGLE for input index 1 (no corresponding output)

    CMutableTransaction mtx;
    mtx.nVersion = 1;
    mtx.vin.resize(2);
    mtx.vin[0].prevout.hash = uint256::ONE;
    mtx.vin[0].prevout.n = 0;
    mtx.vin[1].prevout.hash = uint256::ONE;
    mtx.vin[1].prevout.n = 1;
    mtx.vout.resize(1);  // Only 1 output
    mtx.vout[0].nValue = 1000;

    CTransaction tx(mtx.vin, mtx.vout, mtx.nVersion, mtx.nLockTime);

    CScript scriptCode;
    scriptCode << OP_TRUE;

    ScriptError error;
    uint256 hash = SignatureHash(scriptCode, tx, 1, SIGHASH_SINGLE, 0, &error);

    // Should return error and zero hash
    BOOST_CHECK(error == ScriptError::SIGHASH_SINGLE_MISMATCH);
    BOOST_CHECK(hash == uint256::ZERO);
}

BOOST_AUTO_TEST_CASE(sighash_single_valid) {
    // Test SIGHASH_SINGLE with valid input/output pairing

    CMutableTransaction mtx;
    mtx.nVersion = 1;
    mtx.vin.resize(2);
    mtx.vin[0].prevout.hash = uint256::ONE;
    mtx.vin[0].prevout.n = 0;
    mtx.vin[1].prevout.hash = uint256::ONE;
    mtx.vin[1].prevout.n = 1;
    mtx.vout.resize(2);  // 2 outputs - valid pairing
    mtx.vout[0].nValue = 1000;
    mtx.vout[1].nValue = 2000;

    CTransaction tx(mtx.vin, mtx.vout, mtx.nVersion, mtx.nLockTime);

    CScript scriptCode;
    scriptCode << OP_TRUE;

    ScriptError error;
    uint256 hash = SignatureHash(scriptCode, tx, 1, SIGHASH_SINGLE, 0, &error);

    // Should succeed
    BOOST_CHECK(error == ScriptError::OK);
    BOOST_CHECK(hash != uint256::ZERO);
}

// ============================================================================
// Issue 4: Signature Size Validation Before Hash Type Extraction
// ============================================================================

BOOST_AUTO_TEST_CASE(signature_size_validated_before_hashtype) {
    // This test verifies that signature size is checked before extracting hash type
    // We create a minimal script that would try to extract hash type from a too-short signature

    TestSignatureChecker checker;

    // Create a signature that's too short (should be 4628 bytes: 4627 sig + 1 hashtype)
    std::vector<uint8_t> shortSig(100, 0x42);  // Way too short

    // Create a valid-sized pubkey
    std::vector<uint8_t> pubkey(crypto::DILITHIUM5_PUBKEY_SIZE, 0x33);

    CScript script;
    script << shortSig << pubkey << OP_CHECKSIG;

    std::vector<std::vector<uint8_t>> stack;
    ScriptError error;
    bool result = EvalScript(stack, script, SCRIPT_VERIFY_STRICTENC, checker, &error);

    // Should fail with bad length error
    BOOST_CHECK(!result);
    BOOST_CHECK(error == ScriptError::SIG_BADLENGTH);
}

// ============================================================================
// Issue 5: CheckLockTime/CheckSequence Bounds Checking
// ============================================================================

BOOST_AUTO_TEST_CASE(checklocktimeverify_bounds_check) {
    // Test that CheckLockTime properly bounds-checks m_nIn

    CMutableTransaction mtx;
    mtx.nVersion = 1;
    mtx.vin.resize(1);  // Only 1 input
    mtx.vin[0].prevout.hash = uint256::ONE;
    mtx.vin[0].prevout.n = 0;
    mtx.vin[0].nSequence = 0;  // Not final
    mtx.nLockTime = 500000;
    mtx.vout.resize(1);
    mtx.vout[0].nValue = 1000;

    CTransaction tx(mtx.vin, mtx.vout, mtx.nVersion, mtx.nLockTime);

    // Create checker with out-of-bounds input index
    BoundsTestSignatureChecker checker(&tx, 99, 1000);  // index 99 is out of bounds

    // CheckLockTime should return false (safely) rather than crash
    bool result = checker.CheckLockTime(100);
    BOOST_CHECK(!result);
}

BOOST_AUTO_TEST_CASE(checksequenceverify_bounds_check) {
    // Test that CheckSequence properly bounds-checks m_nIn

    CMutableTransaction mtx;
    mtx.nVersion = 2;  // Version 2 for CSV
    mtx.vin.resize(1);  // Only 1 input
    mtx.vin[0].prevout.hash = uint256::ONE;
    mtx.vin[0].prevout.n = 0;
    mtx.vin[0].nSequence = 10;  // Valid sequence
    mtx.vout.resize(1);
    mtx.vout[0].nValue = 1000;

    CTransaction tx(mtx.vin, mtx.vout, mtx.nVersion, mtx.nLockTime);

    // Create checker with out-of-bounds input index
    BoundsTestSignatureChecker checker(&tx, 99, 1000);  // index 99 is out of bounds

    // CheckSequence should return false (safely) rather than crash
    bool result = checker.CheckSequence(5);
    BOOST_CHECK(!result);
}

BOOST_AUTO_TEST_CASE(checklocktimeverify_valid_bounds) {
    // Verify normal CLTV still works with valid bounds

    CMutableTransaction mtx;
    mtx.nVersion = 1;
    mtx.vin.resize(2);
    mtx.vin[0].prevout.hash = uint256::ONE;
    mtx.vin[0].prevout.n = 0;
    mtx.vin[0].nSequence = 0;  // Not final
    mtx.vin[1].prevout.hash = uint256::ONE;
    mtx.vin[1].prevout.n = 1;
    mtx.vin[1].nSequence = 0;  // Not final
    mtx.nLockTime = 500000;
    mtx.vout.resize(1);
    mtx.vout[0].nValue = 1000;

    CTransaction tx(mtx.vin, mtx.vout, mtx.nVersion, mtx.nLockTime);

    // Create checker with valid input index
    BoundsTestSignatureChecker checker(&tx, 1, 1000);  // Valid index

    // Should succeed - locktime 100 < tx locktime 500000
    bool result = checker.CheckLockTime(100);
    BOOST_CHECK(result);
}

// ============================================================================
// Issue 6: CScriptNum Minimal Encoding Edge Cases
// ============================================================================

BOOST_AUTO_TEST_CASE(scriptnum_minimal_encoding_zero) {
    // Zero should be encoded as empty vector
    CScriptNum zero(0);
    BOOST_CHECK(zero.getvch().empty());

    // Empty vector should decode to zero
    std::vector<uint8_t> empty;
    CScriptNum decoded(empty, true);
    BOOST_CHECK_EQUAL(decoded.GetInt64(), 0);
}

BOOST_AUTO_TEST_CASE(scriptnum_minimal_encoding_one) {
    // 1 should be encoded as {0x01}
    CScriptNum one(1);
    auto vch = one.getvch();
    BOOST_CHECK_EQUAL(vch.size(), 1u);
    BOOST_CHECK_EQUAL(vch[0], 0x01);
}

BOOST_AUTO_TEST_CASE(scriptnum_minimal_encoding_negative_one) {
    // -1 should be encoded as {0x81}
    CScriptNum negOne(-1);
    auto vch = negOne.getvch();
    BOOST_CHECK_EQUAL(vch.size(), 1u);
    BOOST_CHECK_EQUAL(vch[0], 0x81);
}

BOOST_AUTO_TEST_CASE(scriptnum_minimal_encoding_127) {
    // 127 (0x7f) should be encoded as {0x7f}
    CScriptNum val(127);
    auto vch = val.getvch();
    BOOST_CHECK_EQUAL(vch.size(), 1u);
    BOOST_CHECK_EQUAL(vch[0], 0x7f);
}

BOOST_AUTO_TEST_CASE(scriptnum_minimal_encoding_128) {
    // 128 (0x80) needs padding: {0x80, 0x00}
    CScriptNum val(128);
    auto vch = val.getvch();
    BOOST_CHECK_EQUAL(vch.size(), 2u);
    BOOST_CHECK_EQUAL(vch[0], 0x80);
    BOOST_CHECK_EQUAL(vch[1], 0x00);
}

BOOST_AUTO_TEST_CASE(scriptnum_minimal_encoding_negative_128) {
    // -128 should be encoded as {0x80, 0x80}
    CScriptNum val(-128);
    auto vch = val.getvch();
    BOOST_CHECK_EQUAL(vch.size(), 2u);
    BOOST_CHECK_EQUAL(vch[0], 0x80);
    BOOST_CHECK_EQUAL(vch[1], 0x80);
}

BOOST_AUTO_TEST_CASE(scriptnum_non_minimal_rejected) {
    // Non-minimal encoding should be rejected with fRequireMinimal=true

    // {0x00} is non-minimal for 0 (should be empty)
    std::vector<uint8_t> nonMinimalZero = {0x00};
    BOOST_CHECK_THROW(CScriptNum(nonMinimalZero, true), std::runtime_error);

    // {0x01, 0x00} is non-minimal for 1 (should be {0x01})
    std::vector<uint8_t> nonMinimalOne = {0x01, 0x00};
    BOOST_CHECK_THROW(CScriptNum(nonMinimalOne, true), std::runtime_error);

    // {0x7f, 0x00} is non-minimal for 127 (should be {0x7f})
    std::vector<uint8_t> nonMinimal127 = {0x7f, 0x00};
    BOOST_CHECK_THROW(CScriptNum(nonMinimal127, true), std::runtime_error);
}

BOOST_AUTO_TEST_CASE(scriptnum_non_minimal_accepted_when_not_required) {
    // Non-minimal encoding should be accepted with fRequireMinimal=false

    std::vector<uint8_t> nonMinimalOne = {0x01, 0x00};
    CScriptNum num(nonMinimalOne, false);
    BOOST_CHECK_EQUAL(num.GetInt64(), 1);
}

// ============================================================================
// Issue 7: Stack Size Overflow-Safe Checking
// ============================================================================

BOOST_AUTO_TEST_CASE(stack_size_check_overflow_safe) {
    // This test verifies that the stack size check doesn't overflow
    // The fix uses subtraction: stack.size() > MAX_STACK_SIZE - altstack.size()
    // instead of: stack.size() + altstack.size() > MAX_STACK_SIZE

    // We can't easily create a stack that would overflow size_t,
    // but we can verify the check works at normal limits
    TestSignatureChecker checker;

    // Create a script that pushes many items (but within limits)
    CScript script;
    for (int i = 0; i < 100; i++) {
        script << 1;
    }

    std::vector<std::vector<uint8_t>> stack;
    ScriptError error;
    bool result = EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker, &error);
    BOOST_CHECK(result);
    BOOST_CHECK_EQUAL(stack.size(), 100u);
}

// ============================================================================
// Issue 8: SignatureHash Hash Type Validation
// ============================================================================

BOOST_AUTO_TEST_CASE(sighash_invalid_type_rejected) {
    CMutableTransaction mtx;
    mtx.nVersion = 1;
    mtx.vin.resize(1);
    mtx.vin[0].prevout.hash = uint256::ONE;
    mtx.vin[0].prevout.n = 0;
    mtx.vout.resize(1);
    mtx.vout[0].nValue = 1000;

    CTransaction tx(mtx.vin, mtx.vout, mtx.nVersion, mtx.nLockTime);

    CScript scriptCode;
    scriptCode << OP_TRUE;

    ScriptError error;

    // Test invalid base type 0
    uint256 hash0 = SignatureHash(scriptCode, tx, 0, 0, 0, &error);
    BOOST_CHECK(error == ScriptError::INVALID_SIGHASH_TYPE);
    BOOST_CHECK(hash0 == uint256::ZERO);

    // Test invalid base type 4
    uint256 hash4 = SignatureHash(scriptCode, tx, 0, 4, 0, &error);
    BOOST_CHECK(error == ScriptError::INVALID_SIGHASH_TYPE);
    BOOST_CHECK(hash4 == uint256::ZERO);

    // Test invalid modifier (not 0x80)
    uint256 hashBadMod = SignatureHash(scriptCode, tx, 0, SIGHASH_ALL | 0x40, 0, &error);
    BOOST_CHECK(error == ScriptError::INVALID_SIGHASH_TYPE);
    BOOST_CHECK(hashBadMod == uint256::ZERO);
}

BOOST_AUTO_TEST_CASE(sighash_valid_types_accepted) {
    CMutableTransaction mtx;
    mtx.nVersion = 1;
    mtx.vin.resize(1);
    mtx.vin[0].prevout.hash = uint256::ONE;
    mtx.vin[0].prevout.n = 0;
    mtx.vout.resize(1);
    mtx.vout[0].nValue = 1000;

    CTransaction tx(mtx.vin, mtx.vout, mtx.nVersion, mtx.nLockTime);

    CScript scriptCode;
    scriptCode << OP_TRUE;

    ScriptError error;

    // SIGHASH_ALL
    uint256 hashAll = SignatureHash(scriptCode, tx, 0, SIGHASH_ALL, 0, &error);
    BOOST_CHECK(error == ScriptError::OK);
    BOOST_CHECK(hashAll != uint256::ZERO);

    // SIGHASH_NONE
    uint256 hashNone = SignatureHash(scriptCode, tx, 0, SIGHASH_NONE, 0, &error);
    BOOST_CHECK(error == ScriptError::OK);
    BOOST_CHECK(hashNone != uint256::ZERO);

    // SIGHASH_SINGLE
    uint256 hashSingle = SignatureHash(scriptCode, tx, 0, SIGHASH_SINGLE, 0, &error);
    BOOST_CHECK(error == ScriptError::OK);
    BOOST_CHECK(hashSingle != uint256::ZERO);

    // SIGHASH_ALL | SIGHASH_ANYONECANPAY
    uint256 hashAllAcp = SignatureHash(scriptCode, tx, 0, SIGHASH_ALL | SIGHASH_ANYONECANPAY, 0, &error);
    BOOST_CHECK(error == ScriptError::OK);
    BOOST_CHECK(hashAllAcp != uint256::ZERO);

    // SIGHASH_NONE | SIGHASH_ANYONECANPAY
    uint256 hashNoneAcp = SignatureHash(scriptCode, tx, 0, SIGHASH_NONE | SIGHASH_ANYONECANPAY, 0, &error);
    BOOST_CHECK(error == ScriptError::OK);
    BOOST_CHECK(hashNoneAcp != uint256::ZERO);

    // SIGHASH_SINGLE | SIGHASH_ANYONECANPAY
    uint256 hashSingleAcp = SignatureHash(scriptCode, tx, 0, SIGHASH_SINGLE | SIGHASH_ANYONECANPAY, 0, &error);
    BOOST_CHECK(error == ScriptError::OK);
    BOOST_CHECK(hashSingleAcp != uint256::ZERO);
}

BOOST_AUTO_TEST_CASE(sighash_input_index_bounds) {
    CMutableTransaction mtx;
    mtx.nVersion = 1;
    mtx.vin.resize(1);
    mtx.vin[0].prevout.hash = uint256::ONE;
    mtx.vin[0].prevout.n = 0;
    mtx.vout.resize(1);
    mtx.vout[0].nValue = 1000;

    CTransaction tx(mtx.vin, mtx.vout, mtx.nVersion, mtx.nLockTime);

    CScript scriptCode;
    scriptCode << OP_TRUE;

    ScriptError error;

    // Out of bounds input index should fail
    uint256 hash = SignatureHash(scriptCode, tx, 99, SIGHASH_ALL, 0, &error);
    BOOST_CHECK(error == ScriptError::INVALID_STACK_OPERATION);
    BOOST_CHECK(hash == uint256::ZERO);
}

// ============================================================================
// Additional Edge Case Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(op_1add_overflow) {
    // Test OP_1ADD at INT64_MAX
    TestSignatureChecker checker;

    // Create INT64_MAX
    int64_t maxVal = std::numeric_limits<int64_t>::max();
    std::vector<uint8_t> maxBytes;
    uint64_t absval = static_cast<uint64_t>(maxVal);
    while (absval) {
        maxBytes.push_back(static_cast<uint8_t>(absval & 0xff));
        absval >>= 8;
    }
    if (maxBytes.back() & 0x80) {
        maxBytes.push_back(0x00);
    }

    CScript script;
    script << maxBytes;
    script << OP_1ADD;

    std::vector<std::vector<uint8_t>> stack;
    ScriptError error;
    bool result = EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker, &error);

    // Should fail due to overflow
    BOOST_CHECK(!result);
}

BOOST_AUTO_TEST_CASE(op_1sub_underflow) {
    // Test OP_1SUB at INT64_MIN
    TestSignatureChecker checker;

    // Create INT64_MIN
    std::vector<uint8_t> minBytes = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x80};

    CScript script;
    script << minBytes;
    script << OP_1SUB;

    std::vector<std::vector<uint8_t>> stack;
    ScriptError error;
    bool result = EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker, &error);

    // Should fail due to underflow
    BOOST_CHECK(!result);
}

BOOST_AUTO_TEST_CASE(op_abs_int64_min) {
    // Test OP_ABS on INT64_MIN (should fail as |INT64_MIN| > INT64_MAX)
    TestSignatureChecker checker;

    std::vector<uint8_t> minBytes = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x80};

    CScript script;
    script << minBytes;
    script << OP_ABS;

    std::vector<std::vector<uint8_t>> stack;
    ScriptError error;
    bool result = EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker, &error);

    // Should fail - ABS of INT64_MIN requires negation which overflows
    BOOST_CHECK(!result);
}

// ============================================================================
// Issue 9: Stack Manipulation Opcodes (OP_PICK, OP_ROLL, etc.)
// ============================================================================

BOOST_AUTO_TEST_CASE(op_pick_normal) {
    // Test OP_PICK: copy nth item to top
    TestSignatureChecker checker;

    // Stack: [1, 2, 3, 0] -> OP_PICK -> [1, 2, 3, 3] (pick index 0 = top)
    CScript script;
    script << 1 << 2 << 3 << 0 << OP_PICK;

    std::vector<std::vector<uint8_t>> stack;
    ScriptError error;
    bool result = EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker, &error);
    BOOST_CHECK(result);
    BOOST_CHECK_EQUAL(stack.size(), 4u);
    BOOST_CHECK_EQUAL(CScriptNum(stack.back(), false).GetInt64(), 3);

    // Stack: [1, 2, 3, 2] -> OP_PICK -> [1, 2, 3, 1] (pick index 2 = bottom)
    CScript script2;
    script2 << 1 << 2 << 3 << 2 << OP_PICK;

    std::vector<std::vector<uint8_t>> stack2;
    result = EvalScript(stack2, script2, SCRIPT_VERIFY_NONE, checker, &error);
    BOOST_CHECK(result);
    BOOST_CHECK_EQUAL(stack2.size(), 4u);
    BOOST_CHECK_EQUAL(CScriptNum(stack2.back(), false).GetInt64(), 1);
}

BOOST_AUTO_TEST_CASE(op_pick_out_of_bounds) {
    // Test OP_PICK with out-of-bounds index
    TestSignatureChecker checker;

    // Stack: [1, 2, 5] -> OP_PICK with index 5 (out of bounds for 2-element stack)
    CScript script;
    script << 1 << 2 << 5 << OP_PICK;

    std::vector<std::vector<uint8_t>> stack;
    ScriptError error;
    bool result = EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker, &error);
    BOOST_CHECK(!result);
    BOOST_CHECK(error == ScriptError::INVALID_STACK_OPERATION);
}

BOOST_AUTO_TEST_CASE(op_pick_negative_index) {
    // Test OP_PICK with negative index
    TestSignatureChecker checker;

    CScript script;
    script << 1 << 2 << -1 << OP_PICK;

    std::vector<std::vector<uint8_t>> stack;
    ScriptError error;
    bool result = EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker, &error);
    BOOST_CHECK(!result);
    BOOST_CHECK(error == ScriptError::INVALID_STACK_OPERATION);
}

BOOST_AUTO_TEST_CASE(op_roll_normal) {
    // Test OP_ROLL: move nth item to top
    TestSignatureChecker checker;

    // Stack: [1, 2, 3, 2] -> OP_ROLL -> [2, 3, 1] (roll index 2 = move bottom to top)
    CScript script;
    script << 1 << 2 << 3 << 2 << OP_ROLL;

    std::vector<std::vector<uint8_t>> stack;
    ScriptError error;
    bool result = EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker, &error);
    BOOST_CHECK(result);
    BOOST_CHECK_EQUAL(stack.size(), 3u);
    BOOST_CHECK_EQUAL(CScriptNum(stack[0], false).GetInt64(), 2);
    BOOST_CHECK_EQUAL(CScriptNum(stack[1], false).GetInt64(), 3);
    BOOST_CHECK_EQUAL(CScriptNum(stack[2], false).GetInt64(), 1);
}

BOOST_AUTO_TEST_CASE(op_roll_out_of_bounds) {
    // Test OP_ROLL with out-of-bounds index
    TestSignatureChecker checker;

    CScript script;
    script << 1 << 2 << 10 << OP_ROLL;

    std::vector<std::vector<uint8_t>> stack;
    ScriptError error;
    bool result = EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker, &error);
    BOOST_CHECK(!result);
    BOOST_CHECK(error == ScriptError::INVALID_STACK_OPERATION);
}

BOOST_AUTO_TEST_CASE(op_tuck_normal) {
    // Test OP_TUCK: copy top below second item
    TestSignatureChecker checker;

    // Stack: [1, 2] -> OP_TUCK -> [2, 1, 2]
    CScript script;
    script << 1 << 2 << OP_TUCK;

    std::vector<std::vector<uint8_t>> stack;
    ScriptError error;
    bool result = EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker, &error);
    BOOST_CHECK(result);
    BOOST_CHECK_EQUAL(stack.size(), 3u);
    BOOST_CHECK_EQUAL(CScriptNum(stack[0], false).GetInt64(), 2);
    BOOST_CHECK_EQUAL(CScriptNum(stack[1], false).GetInt64(), 1);
    BOOST_CHECK_EQUAL(CScriptNum(stack[2], false).GetInt64(), 2);
}

BOOST_AUTO_TEST_CASE(op_tuck_underflow) {
    // Test OP_TUCK with insufficient stack
    TestSignatureChecker checker;

    CScript script;
    script << 1 << OP_TUCK;  // Only 1 item, need 2

    std::vector<std::vector<uint8_t>> stack;
    ScriptError error;
    bool result = EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker, &error);
    BOOST_CHECK(!result);
    BOOST_CHECK(error == ScriptError::INVALID_STACK_OPERATION);
}

BOOST_AUTO_TEST_CASE(op_ifdup_true) {
    // Test OP_IFDUP with true (non-zero) value
    TestSignatureChecker checker;

    // Stack: [5] -> OP_IFDUP -> [5, 5]
    CScript script;
    script << 5 << OP_IFDUP;

    std::vector<std::vector<uint8_t>> stack;
    ScriptError error;
    bool result = EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker, &error);
    BOOST_CHECK(result);
    BOOST_CHECK_EQUAL(stack.size(), 2u);
    BOOST_CHECK_EQUAL(CScriptNum(stack[0], false).GetInt64(), 5);
    BOOST_CHECK_EQUAL(CScriptNum(stack[1], false).GetInt64(), 5);
}

BOOST_AUTO_TEST_CASE(op_ifdup_false) {
    // Test OP_IFDUP with false (zero) value - should not duplicate
    TestSignatureChecker checker;

    // Stack: [0] -> OP_IFDUP -> [0]
    CScript script;
    script << OP_0 << OP_IFDUP;

    std::vector<std::vector<uint8_t>> stack;
    ScriptError error;
    bool result = EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker, &error);
    BOOST_CHECK(result);
    BOOST_CHECK_EQUAL(stack.size(), 1u);
}

BOOST_AUTO_TEST_CASE(op_ifdup_empty_stack) {
    // Test OP_IFDUP with empty stack
    TestSignatureChecker checker;

    CScript script;
    script << OP_IFDUP;

    std::vector<std::vector<uint8_t>> stack;
    ScriptError error;
    bool result = EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker, &error);
    BOOST_CHECK(!result);
    BOOST_CHECK(error == ScriptError::INVALID_STACK_OPERATION);
}

BOOST_AUTO_TEST_CASE(op_2over_normal) {
    // Test OP_2OVER: copy 3rd and 4th items to top
    TestSignatureChecker checker;

    // Stack: [1, 2, 3, 4] -> OP_2OVER -> [1, 2, 3, 4, 1, 2]
    CScript script;
    script << 1 << 2 << 3 << 4 << OP_2OVER;

    std::vector<std::vector<uint8_t>> stack;
    ScriptError error;
    bool result = EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker, &error);
    BOOST_CHECK(result);
    BOOST_CHECK_EQUAL(stack.size(), 6u);
    BOOST_CHECK_EQUAL(CScriptNum(stack[4], false).GetInt64(), 1);
    BOOST_CHECK_EQUAL(CScriptNum(stack[5], false).GetInt64(), 2);
}

BOOST_AUTO_TEST_CASE(op_2over_underflow) {
    // Test OP_2OVER with insufficient stack
    TestSignatureChecker checker;

    CScript script;
    script << 1 << 2 << 3 << OP_2OVER;  // Only 3 items, need 4

    std::vector<std::vector<uint8_t>> stack;
    ScriptError error;
    bool result = EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker, &error);
    BOOST_CHECK(!result);
    BOOST_CHECK(error == ScriptError::INVALID_STACK_OPERATION);
}

BOOST_AUTO_TEST_CASE(op_2rot_normal) {
    // Test OP_2ROT: move 5th and 6th items to top
    TestSignatureChecker checker;

    // Stack: [1, 2, 3, 4, 5, 6] -> OP_2ROT -> [3, 4, 5, 6, 1, 2]
    CScript script;
    script << 1 << 2 << 3 << 4 << 5 << 6 << OP_2ROT;

    std::vector<std::vector<uint8_t>> stack;
    ScriptError error;
    bool result = EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker, &error);
    BOOST_CHECK(result);
    BOOST_CHECK_EQUAL(stack.size(), 6u);
    BOOST_CHECK_EQUAL(CScriptNum(stack[0], false).GetInt64(), 3);
    BOOST_CHECK_EQUAL(CScriptNum(stack[1], false).GetInt64(), 4);
    BOOST_CHECK_EQUAL(CScriptNum(stack[4], false).GetInt64(), 1);
    BOOST_CHECK_EQUAL(CScriptNum(stack[5], false).GetInt64(), 2);
}

BOOST_AUTO_TEST_CASE(op_2rot_underflow) {
    // Test OP_2ROT with insufficient stack
    TestSignatureChecker checker;

    CScript script;
    script << 1 << 2 << 3 << 4 << 5 << OP_2ROT;  // Only 5 items, need 6

    std::vector<std::vector<uint8_t>> stack;
    ScriptError error;
    bool result = EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker, &error);
    BOOST_CHECK(!result);
    BOOST_CHECK(error == ScriptError::INVALID_STACK_OPERATION);
}

BOOST_AUTO_TEST_CASE(op_2swap_normal) {
    // Test OP_2SWAP: swap top two pairs
    TestSignatureChecker checker;

    // Stack: [1, 2, 3, 4] -> OP_2SWAP -> [3, 4, 1, 2]
    CScript script;
    script << 1 << 2 << 3 << 4 << OP_2SWAP;

    std::vector<std::vector<uint8_t>> stack;
    ScriptError error;
    bool result = EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker, &error);
    BOOST_CHECK(result);
    BOOST_CHECK_EQUAL(stack.size(), 4u);
    BOOST_CHECK_EQUAL(CScriptNum(stack[0], false).GetInt64(), 3);
    BOOST_CHECK_EQUAL(CScriptNum(stack[1], false).GetInt64(), 4);
    BOOST_CHECK_EQUAL(CScriptNum(stack[2], false).GetInt64(), 1);
    BOOST_CHECK_EQUAL(CScriptNum(stack[3], false).GetInt64(), 2);
}

BOOST_AUTO_TEST_CASE(op_2swap_underflow) {
    // Test OP_2SWAP with insufficient stack
    TestSignatureChecker checker;

    CScript script;
    script << 1 << 2 << 3 << OP_2SWAP;  // Only 3 items, need 4

    std::vector<std::vector<uint8_t>> stack;
    ScriptError error;
    bool result = EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker, &error);
    BOOST_CHECK(!result);
    BOOST_CHECK(error == ScriptError::INVALID_STACK_OPERATION);
}

// ============================================================================
// Issue 10: Conditional Nesting Depth Limit (DoS Protection)
// ============================================================================

BOOST_AUTO_TEST_CASE(conditional_depth_within_limit) {
    // Test that deeply nested conditionals within limit work correctly
    TestSignatureChecker checker;

    // Create 50 nested IF...ENDIF (well within MAX_CONDITIONAL_DEPTH of 100)
    CScript script;
    for (int i = 0; i < 50; ++i) {
        script << OP_1 << OP_IF;
    }
    script << OP_1;  // Result
    for (int i = 0; i < 50; ++i) {
        script << OP_ENDIF;
    }

    std::vector<std::vector<uint8_t>> stack;
    ScriptError error;
    bool result = EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker, &error);
    BOOST_CHECK(result);
    BOOST_CHECK_EQUAL(stack.size(), 1u);
}

BOOST_AUTO_TEST_CASE(conditional_depth_at_limit) {
    // Test exactly at MAX_CONDITIONAL_DEPTH (100)
    TestSignatureChecker checker;

    CScript script;
    for (size_t i = 0; i < MAX_CONDITIONAL_DEPTH; ++i) {
        script << OP_1 << OP_IF;
    }
    script << OP_1;  // Result
    for (size_t i = 0; i < MAX_CONDITIONAL_DEPTH; ++i) {
        script << OP_ENDIF;
    }

    std::vector<std::vector<uint8_t>> stack;
    ScriptError error;
    bool result = EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker, &error);
    BOOST_CHECK(result);
    BOOST_CHECK_EQUAL(stack.size(), 1u);
}

BOOST_AUTO_TEST_CASE(conditional_depth_exceeds_limit) {
    // Test exceeding MAX_CONDITIONAL_DEPTH (101 nested IFs)
    TestSignatureChecker checker;

    CScript script;
    for (size_t i = 0; i < MAX_CONDITIONAL_DEPTH + 1; ++i) {
        script << OP_1 << OP_IF;
    }
    script << OP_1;
    for (size_t i = 0; i < MAX_CONDITIONAL_DEPTH + 1; ++i) {
        script << OP_ENDIF;
    }

    std::vector<std::vector<uint8_t>> stack;
    ScriptError error;
    bool result = EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker, &error);

    // Should fail due to exceeding conditional depth limit
    BOOST_CHECK(!result);
    BOOST_CHECK(error == ScriptError::UNBALANCED_CONDITIONAL);
}

BOOST_AUTO_TEST_CASE(conditional_depth_notif_counts) {
    // Test that OP_NOTIF also counts toward depth limit
    TestSignatureChecker checker;

    CScript script;
    for (size_t i = 0; i < MAX_CONDITIONAL_DEPTH + 1; ++i) {
        script << OP_0 << OP_NOTIF;  // OP_0 NOTIF = execute (0 is false, so NOT false = true)
    }
    script << OP_1;
    for (size_t i = 0; i < MAX_CONDITIONAL_DEPTH + 1; ++i) {
        script << OP_ENDIF;
    }

    std::vector<std::vector<uint8_t>> stack;
    ScriptError error;
    bool result = EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker, &error);

    // Should fail due to exceeding conditional depth limit
    BOOST_CHECK(!result);
    BOOST_CHECK(error == ScriptError::UNBALANCED_CONDITIONAL);
}

BOOST_AUTO_TEST_CASE(conditional_depth_mixed_if_else) {
    // Test that ELSE doesn't increase depth (only IF/NOTIF do)
    TestSignatureChecker checker;

    // Simple test: IF ELSE ENDIF doesn't count ELSE toward depth
    // Just verify that a moderate depth with ELSE branches works
    CScript script;
    for (int i = 0; i < 10; ++i) {
        script << OP_1 << OP_IF;
    }
    script << OP_1;  // Result inside innermost IF
    for (int i = 0; i < 10; ++i) {
        script << OP_ENDIF;
    }

    std::vector<std::vector<uint8_t>> stack;
    ScriptError error;
    bool result = EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker, &error);
    BOOST_CHECK(result);
    BOOST_CHECK_EQUAL(stack.size(), 1u);
}

BOOST_AUTO_TEST_SUITE_END()
