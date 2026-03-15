// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <boost/test/unit_test.hpp>

#include <script/script.h>
#include <script/interpreter.h>
#include <script/sign.h>
#include <primitives/transaction.h>
#include <consensus/validation.h>
#include <crypto/crypto.h>
#include <crypto/impl/sha3/sha3.h>

// ============================================================================
// Test Fixture
// ============================================================================

struct ScriptTestSetup {
    ScriptTestSetup() {
        crypto::Initialize();
    }
    ~ScriptTestSetup() {
        crypto::Shutdown();
    }
};

BOOST_FIXTURE_TEST_SUITE(script_interpreter_tests, ScriptTestSetup)

// ============================================================================
// CScriptNum Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(scriptnum_basic) {
    CScriptNum zero(0);
    BOOST_CHECK_EQUAL(zero.getint(), 0);
    BOOST_CHECK(zero.getvch().empty());

    CScriptNum positive(42);
    BOOST_CHECK_EQUAL(positive.getint(), 42);
    auto vch = positive.getvch();
    BOOST_CHECK(!vch.empty());

    CScriptNum negative(-42);
    BOOST_CHECK_EQUAL(negative.getint(), -42);
}

BOOST_AUTO_TEST_CASE(scriptnum_from_vector) {
    // Test decoding from vector
    std::vector<uint8_t> v1 = {0x01};  // 1
    CScriptNum n1(v1);
    BOOST_CHECK_EQUAL(n1.getint(), 1);

    std::vector<uint8_t> v2 = {0x81};  // -1
    CScriptNum n2(v2);
    BOOST_CHECK_EQUAL(n2.getint(), -1);

    std::vector<uint8_t> v3 = {0x00, 0x01};  // 256
    CScriptNum n3(v3);
    BOOST_CHECK_EQUAL(n3.getint(), 256);
}

BOOST_AUTO_TEST_CASE(scriptnum_roundtrip) {
    for (int64_t i = -1000; i <= 1000; i++) {
        CScriptNum num(i);
        auto vch = num.getvch();
        if (i == 0) {
            BOOST_CHECK(vch.empty());
        } else {
            CScriptNum decoded(vch);
            BOOST_CHECK_EQUAL(decoded.GetInt64(), i);
        }
    }
}

BOOST_AUTO_TEST_CASE(scriptnum_operations) {
    CScriptNum a(10);
    CScriptNum b(3);

    BOOST_CHECK_EQUAL((a + b.GetInt64()).getint(), 13);
    BOOST_CHECK_EQUAL((a - b.GetInt64()).getint(), 7);
    BOOST_CHECK_EQUAL((-a).getint(), -10);

    BOOST_CHECK(a > b.GetInt64());
    BOOST_CHECK(a >= b.GetInt64());
    BOOST_CHECK(b < a.GetInt64());
    BOOST_CHECK(b <= a.GetInt64());
}

// ============================================================================
// GetOp Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(getop_simple) {
    CScript script;
    script << OP_DUP << OP_DROP;

    CScript::const_iterator pc = script.cbegin();
    CScript::const_iterator pend = script.cend();
    opcodetype opcode;
    std::vector<uint8_t> data;

    BOOST_CHECK(GetOp(pc, pend, opcode, &data));
    BOOST_CHECK_EQUAL(opcode, OP_DUP);
    BOOST_CHECK(data.empty());

    BOOST_CHECK(GetOp(pc, pend, opcode, &data));
    BOOST_CHECK_EQUAL(opcode, OP_DROP);
    BOOST_CHECK(data.empty());

    BOOST_CHECK(!GetOp(pc, pend, opcode, &data));  // End of script
}

BOOST_AUTO_TEST_CASE(getop_push_data) {
    CScript script;
    std::vector<uint8_t> testData = {0x01, 0x02, 0x03, 0x04, 0x05};
    script << testData;

    CScript::const_iterator pc = script.cbegin();
    CScript::const_iterator pend = script.cend();
    opcodetype opcode;
    std::vector<uint8_t> data;

    BOOST_CHECK(GetOp(pc, pend, opcode, &data));
    BOOST_CHECK_EQUAL(static_cast<int>(opcode), 5);  // Push 5 bytes
    BOOST_CHECK(data == testData);
}

BOOST_AUTO_TEST_CASE(getop_pushdata1) {
    CScript script;
    std::vector<uint8_t> testData(100, 0xAA);  // 100 bytes
    script << testData;

    CScript::const_iterator pc = script.cbegin();
    CScript::const_iterator pend = script.cend();
    opcodetype opcode;
    std::vector<uint8_t> data;

    BOOST_CHECK(GetOp(pc, pend, opcode, &data));
    BOOST_CHECK_EQUAL(opcode, OP_PUSHDATA1);
    BOOST_CHECK_EQUAL(data.size(), 100u);
}

BOOST_AUTO_TEST_CASE(getop_pushdata2) {
    CScript script;
    std::vector<uint8_t> testData(300, 0xBB);  // > 255 bytes
    script << testData;

    CScript::const_iterator pc = script.cbegin();
    CScript::const_iterator pend = script.cend();
    opcodetype opcode;
    std::vector<uint8_t> data;

    BOOST_CHECK(GetOp(pc, pend, opcode, &data));
    BOOST_CHECK_EQUAL(opcode, OP_PUSHDATA2);
    BOOST_CHECK_EQUAL(data.size(), 300u);
}

// ============================================================================
// Basic EvalScript Tests
// ============================================================================

// Dummy signature checker for testing
class DummySignatureChecker : public BaseSignatureChecker {
public:
    bool m_result = false;
    mutable uint256 m_lastSigHash;  // Capture the last sighash used

    bool CheckSignature(const std::vector<uint8_t>& signature,
                        const std::vector<uint8_t>& pubkey,
                        const uint256& sighash) const override {
        m_lastSigHash = sighash;
        return m_result;
    }

    uint256 ComputeSigHash(const CScript& scriptCode,
                           uint32_t nHashType) const override {
        // Return a deterministic hash based on the script and hash type
        // This allows testing without a real transaction
        crypto::SHA3_256 hasher;
        hasher.Init();
        std::vector<uint8_t> data(scriptCode.begin(), scriptCode.end());
        data.push_back(static_cast<uint8_t>(nHashType));
        hasher.Update(crypto::ByteSpan{data.data(), data.size()});
        return uint256(hasher.Finalize());
    }

    bool CheckLockTime(int64_t nLockTime) const override { return true; }
    bool CheckSequence(int64_t nSequence) const override { return true; }
};

BOOST_AUTO_TEST_CASE(eval_empty_script) {
    std::vector<std::vector<uint8_t>> stack;
    CScript script;
    DummySignatureChecker checker;
    ScriptError err;

    BOOST_CHECK(EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker, &err));
    BOOST_CHECK_EQUAL(static_cast<int>(err), static_cast<int>(ScriptError::OK));
}

BOOST_AUTO_TEST_CASE(eval_push_only) {
    std::vector<std::vector<uint8_t>> stack;
    CScript script;
    script << std::vector<uint8_t>{0x01, 0x02, 0x03};
    script << std::vector<uint8_t>{0x04, 0x05};

    DummySignatureChecker checker;
    ScriptError err;

    BOOST_CHECK(EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker, &err));
    BOOST_CHECK_EQUAL(stack.size(), 2u);
    BOOST_CHECK_EQUAL(stack[0].size(), 3u);
    BOOST_CHECK_EQUAL(stack[1].size(), 2u);
}

BOOST_AUTO_TEST_CASE(eval_op_true_false) {
    std::vector<std::vector<uint8_t>> stack;
    CScript script;
    script << OP_1 << OP_0;

    DummySignatureChecker checker;
    BOOST_CHECK(EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker));

    BOOST_CHECK_EQUAL(stack.size(), 2u);
    BOOST_CHECK(!stack[0].empty());  // OP_1 is true
    BOOST_CHECK(stack[1].empty());   // OP_0 is false (empty)
}

BOOST_AUTO_TEST_CASE(eval_op_dup) {
    std::vector<std::vector<uint8_t>> stack;
    CScript script;
    script << std::vector<uint8_t>{0x42} << OP_DUP;

    DummySignatureChecker checker;
    BOOST_CHECK(EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker));

    BOOST_CHECK_EQUAL(stack.size(), 2u);
    BOOST_CHECK(stack[0] == stack[1]);
}

BOOST_AUTO_TEST_CASE(eval_op_drop) {
    std::vector<std::vector<uint8_t>> stack;
    CScript script;
    script << std::vector<uint8_t>{0x01} << std::vector<uint8_t>{0x02} << OP_DROP;

    DummySignatureChecker checker;
    BOOST_CHECK(EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker));

    BOOST_CHECK_EQUAL(stack.size(), 1u);
    BOOST_CHECK_EQUAL(stack[0][0], 0x01);
}

BOOST_AUTO_TEST_CASE(eval_op_swap) {
    std::vector<std::vector<uint8_t>> stack;
    CScript script;
    script << std::vector<uint8_t>{0x01} << std::vector<uint8_t>{0x02} << OP_SWAP;

    DummySignatureChecker checker;
    BOOST_CHECK(EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker));

    BOOST_CHECK_EQUAL(stack.size(), 2u);
    BOOST_CHECK_EQUAL(stack[0][0], 0x02);
    BOOST_CHECK_EQUAL(stack[1][0], 0x01);
}

BOOST_AUTO_TEST_CASE(eval_op_equal) {
    DummySignatureChecker checker;

    // Equal values
    {
        std::vector<std::vector<uint8_t>> stack;
        CScript script;
        script << std::vector<uint8_t>{0x42} << std::vector<uint8_t>{0x42} << OP_EQUAL;
        BOOST_CHECK(EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker));
        BOOST_CHECK_EQUAL(stack.size(), 1u);
        BOOST_CHECK(!stack[0].empty());  // True
    }

    // Different values
    {
        std::vector<std::vector<uint8_t>> stack;
        CScript script;
        script << std::vector<uint8_t>{0x42} << std::vector<uint8_t>{0x43} << OP_EQUAL;
        BOOST_CHECK(EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker));
        BOOST_CHECK_EQUAL(stack.size(), 1u);
        BOOST_CHECK(stack[0].empty());  // False
    }
}

BOOST_AUTO_TEST_CASE(eval_op_equalverify) {
    DummySignatureChecker checker;
    ScriptError err;

    // Equal values - should succeed
    {
        std::vector<std::vector<uint8_t>> stack;
        CScript script;
        script << std::vector<uint8_t>{0x42} << std::vector<uint8_t>{0x42} << OP_EQUALVERIFY;
        BOOST_CHECK(EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker, &err));
        BOOST_CHECK(stack.empty());  // Stack consumed
    }

    // Different values - should fail
    {
        std::vector<std::vector<uint8_t>> stack;
        CScript script;
        script << std::vector<uint8_t>{0x42} << std::vector<uint8_t>{0x43} << OP_EQUALVERIFY;
        BOOST_CHECK(!EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker, &err));
        BOOST_CHECK_EQUAL(static_cast<int>(err), static_cast<int>(ScriptError::EQUALVERIFY));
    }
}

BOOST_AUTO_TEST_CASE(eval_op_verify) {
    DummySignatureChecker checker;
    ScriptError err;

    // True value
    {
        std::vector<std::vector<uint8_t>> stack;
        CScript script;
        script << OP_1 << OP_VERIFY;
        BOOST_CHECK(EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker, &err));
        BOOST_CHECK(stack.empty());
    }

    // False value
    {
        std::vector<std::vector<uint8_t>> stack;
        CScript script;
        script << OP_0 << OP_VERIFY;
        BOOST_CHECK(!EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker, &err));
        BOOST_CHECK_EQUAL(static_cast<int>(err), static_cast<int>(ScriptError::VERIFY));
    }
}

BOOST_AUTO_TEST_CASE(eval_op_return) {
    std::vector<std::vector<uint8_t>> stack;
    CScript script;
    script << OP_RETURN << std::vector<uint8_t>{0x01, 0x02, 0x03};

    DummySignatureChecker checker;
    ScriptError err;

    BOOST_CHECK(!EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker, &err));
    BOOST_CHECK_EQUAL(static_cast<int>(err), static_cast<int>(ScriptError::OP_RETURN));
}

// ============================================================================
// Numeric Operation Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(eval_numeric_ops) {
    DummySignatureChecker checker;

    // OP_1ADD
    {
        std::vector<std::vector<uint8_t>> stack;
        CScript script;
        script << CScriptNum(5).getvch() << OP_1ADD;
        BOOST_CHECK(EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker));
        BOOST_CHECK_EQUAL(CScriptNum(stack[0], false).getint(), 6);
    }

    // OP_1SUB
    {
        std::vector<std::vector<uint8_t>> stack;
        CScript script;
        script << CScriptNum(5).getvch() << OP_1SUB;
        BOOST_CHECK(EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker));
        BOOST_CHECK_EQUAL(CScriptNum(stack[0], false).getint(), 4);
    }

    // OP_ADD
    {
        std::vector<std::vector<uint8_t>> stack;
        CScript script;
        script << CScriptNum(10).getvch() << CScriptNum(5).getvch() << OP_ADD;
        BOOST_CHECK(EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker));
        BOOST_CHECK_EQUAL(CScriptNum(stack[0], false).getint(), 15);
    }

    // OP_SUB
    {
        std::vector<std::vector<uint8_t>> stack;
        CScript script;
        script << CScriptNum(10).getvch() << CScriptNum(3).getvch() << OP_SUB;
        BOOST_CHECK(EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker));
        BOOST_CHECK_EQUAL(CScriptNum(stack[0], false).getint(), 7);
    }

    // OP_NEGATE
    {
        std::vector<std::vector<uint8_t>> stack;
        CScript script;
        script << CScriptNum(42).getvch() << OP_NEGATE;
        BOOST_CHECK(EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker));
        BOOST_CHECK_EQUAL(CScriptNum(stack[0], false).getint(), -42);
    }

    // OP_ABS
    {
        std::vector<std::vector<uint8_t>> stack;
        CScript script;
        script << CScriptNum(-42).getvch() << OP_ABS;
        BOOST_CHECK(EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker));
        BOOST_CHECK_EQUAL(CScriptNum(stack[0], false).getint(), 42);
    }
}

BOOST_AUTO_TEST_CASE(eval_comparison_ops) {
    DummySignatureChecker checker;

    // OP_LESSTHAN
    {
        std::vector<std::vector<uint8_t>> stack;
        CScript script;
        script << CScriptNum(5).getvch() << CScriptNum(10).getvch() << OP_LESSTHAN;
        BOOST_CHECK(EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker));
        BOOST_CHECK(!stack[0].empty());  // True: 5 < 10
    }

    // OP_GREATERTHAN
    {
        std::vector<std::vector<uint8_t>> stack;
        CScript script;
        script << CScriptNum(10).getvch() << CScriptNum(5).getvch() << OP_GREATERTHAN;
        BOOST_CHECK(EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker));
        BOOST_CHECK(!stack[0].empty());  // True: 10 > 5
    }

    // OP_MIN
    {
        std::vector<std::vector<uint8_t>> stack;
        CScript script;
        script << CScriptNum(10).getvch() << CScriptNum(5).getvch() << OP_MIN;
        BOOST_CHECK(EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker));
        BOOST_CHECK_EQUAL(CScriptNum(stack[0], false).getint(), 5);
    }

    // OP_MAX
    {
        std::vector<std::vector<uint8_t>> stack;
        CScript script;
        script << CScriptNum(10).getvch() << CScriptNum(5).getvch() << OP_MAX;
        BOOST_CHECK(EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker));
        BOOST_CHECK_EQUAL(CScriptNum(stack[0], false).getint(), 10);
    }
}

// ============================================================================
// Control Flow Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(eval_if_else_endif) {
    DummySignatureChecker checker;

    // True branch taken
    {
        std::vector<std::vector<uint8_t>> stack;
        CScript script;
        script << OP_1 << OP_IF << std::vector<uint8_t>{0x01} << OP_ELSE << std::vector<uint8_t>{0x02} << OP_ENDIF;
        BOOST_CHECK(EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker));
        BOOST_CHECK_EQUAL(stack.size(), 1u);
        BOOST_CHECK_EQUAL(stack[0][0], 0x01);
    }

    // False branch taken
    {
        std::vector<std::vector<uint8_t>> stack;
        CScript script;
        script << OP_0 << OP_IF << std::vector<uint8_t>{0x01} << OP_ELSE << std::vector<uint8_t>{0x02} << OP_ENDIF;
        BOOST_CHECK(EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker));
        BOOST_CHECK_EQUAL(stack.size(), 1u);
        BOOST_CHECK_EQUAL(stack[0][0], 0x02);
    }
}

BOOST_AUTO_TEST_CASE(eval_notif) {
    DummySignatureChecker checker;

    // OP_NOTIF with false (should execute)
    {
        std::vector<std::vector<uint8_t>> stack;
        CScript script;
        script << OP_0 << OP_NOTIF << std::vector<uint8_t>{0x42} << OP_ENDIF;
        BOOST_CHECK(EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker));
        BOOST_CHECK_EQUAL(stack.size(), 1u);
        BOOST_CHECK_EQUAL(stack[0][0], 0x42);
    }

    // OP_NOTIF with true (should not execute)
    {
        std::vector<std::vector<uint8_t>> stack;
        CScript script;
        script << OP_1 << OP_NOTIF << std::vector<uint8_t>{0x42} << OP_ENDIF;
        BOOST_CHECK(EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker));
        BOOST_CHECK(stack.empty());
    }
}

BOOST_AUTO_TEST_CASE(eval_unbalanced_conditional) {
    DummySignatureChecker checker;
    ScriptError err;

    // Missing ENDIF
    {
        std::vector<std::vector<uint8_t>> stack;
        CScript script;
        script << OP_1 << OP_IF << std::vector<uint8_t>{0x01};
        BOOST_CHECK(!EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker, &err));
        BOOST_CHECK_EQUAL(static_cast<int>(err), static_cast<int>(ScriptError::UNBALANCED_CONDITIONAL));
    }

    // Extra ENDIF
    {
        std::vector<std::vector<uint8_t>> stack;
        CScript script;
        script << OP_ENDIF;
        BOOST_CHECK(!EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker, &err));
        BOOST_CHECK_EQUAL(static_cast<int>(err), static_cast<int>(ScriptError::UNBALANCED_CONDITIONAL));
    }
}

// ============================================================================
// Hash Operation Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(eval_hash160) {
    DummySignatureChecker checker;

    std::vector<std::vector<uint8_t>> stack;
    std::vector<uint8_t> data = {0x01, 0x02, 0x03, 0x04};
    CScript script;
    script << data << OP_HASH160;

    BOOST_CHECK(EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker));
    BOOST_CHECK_EQUAL(stack.size(), 1u);
    BOOST_CHECK_EQUAL(stack[0].size(), 20u);  // Hash160 output
}

BOOST_AUTO_TEST_CASE(eval_hash256) {
    DummySignatureChecker checker;

    std::vector<std::vector<uint8_t>> stack;
    std::vector<uint8_t> data = {0x01, 0x02, 0x03, 0x04};
    CScript script;
    script << data << OP_HASH256;

    BOOST_CHECK(EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker));
    BOOST_CHECK_EQUAL(stack.size(), 1u);
    BOOST_CHECK_EQUAL(stack[0].size(), 32u);  // SHA3-256 output
}

// ============================================================================
// Disabled Opcode Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(eval_disabled_opcodes) {
    DummySignatureChecker checker;
    ScriptError err;

    std::vector<opcodetype> disabled = {
        OP_CAT, OP_SUBSTR, OP_LEFT, OP_RIGHT,
        OP_INVERT, OP_AND, OP_OR, OP_XOR,
        OP_2MUL, OP_2DIV, OP_MUL, OP_DIV, OP_MOD,
        OP_LSHIFT, OP_RSHIFT
    };

    for (opcodetype op : disabled) {
        std::vector<std::vector<uint8_t>> stack;
        stack.push_back({0x01});
        stack.push_back({0x02});
        CScript script;
        script << op;

        BOOST_CHECK(!EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker, &err));
        BOOST_CHECK_EQUAL(static_cast<int>(err), static_cast<int>(ScriptError::DISABLED_OPCODE));
    }
}

// ============================================================================
// Alt Stack Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(eval_altstack) {
    DummySignatureChecker checker;

    std::vector<std::vector<uint8_t>> stack;
    CScript script;
    script << std::vector<uint8_t>{0x01};
    script << std::vector<uint8_t>{0x02};
    script << OP_TOALTSTACK;     // Move 0x02 to altstack
    script << std::vector<uint8_t>{0x03};
    script << OP_FROMALTSTACK;   // Bring 0x02 back

    BOOST_CHECK(EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker));
    BOOST_CHECK_EQUAL(stack.size(), 3u);
    BOOST_CHECK_EQUAL(stack[0][0], 0x01);
    BOOST_CHECK_EQUAL(stack[1][0], 0x03);
    BOOST_CHECK_EQUAL(stack[2][0], 0x02);
}

// ============================================================================
// VerifyScript Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(verify_simple_success) {
    DummySignatureChecker checker;
    ScriptError err;

    // scriptSig pushes OP_1, scriptPubKey checks for true
    CScript scriptSig;
    scriptSig << OP_1;

    CScript scriptPubKey;
    // No opcodes - just check top of stack is true

    BOOST_CHECK(VerifyScript(scriptSig, scriptPubKey, SCRIPT_VERIFY_NONE, checker, &err));
}

BOOST_AUTO_TEST_CASE(verify_simple_failure) {
    DummySignatureChecker checker;
    ScriptError err;

    // scriptSig pushes OP_0
    CScript scriptSig;
    scriptSig << OP_0;

    CScript scriptPubKey;
    // Empty scriptPubKey - checks top of stack

    BOOST_CHECK(!VerifyScript(scriptSig, scriptPubKey, SCRIPT_VERIFY_NONE, checker, &err));
    BOOST_CHECK_EQUAL(static_cast<int>(err), static_cast<int>(ScriptError::EVAL_FALSE));
}

BOOST_AUTO_TEST_CASE(verify_p2pkh_pattern) {
    DummySignatureChecker checker;
    checker.m_result = true;  // Signature always valid

    // Generate key pair
    auto& sig_scheme = crypto::GetSignatureScheme();
    crypto::SecretKeyBytes sk;
    crypto::PublicKeyBytes pk;
    sig_scheme.GenerateKeyPair(sk, pk);

    // Create P2PKH scriptPubKey
    auto pkHash = crypto::Hash160(crypto::ByteSpan{pk.data(), pk.size()});
    std::vector<uint8_t> pkHashVec(pkHash.begin(), pkHash.end());

    CScript scriptPubKey;
    scriptPubKey << OP_DUP << OP_HASH160 << pkHashVec << OP_EQUALVERIFY << OP_CHECKSIG;

    // Create scriptSig with signature and pubkey
    // For this test, use a dummy signature since checker always returns true
    std::vector<uint8_t> dummySig(crypto::DILITHIUM5_SIGNATURE_SIZE + 1, 0);
    dummySig.back() = SIGHASH_ALL;  // Hash type

    CScript scriptSig;
    scriptSig << dummySig << pk;

    ScriptError err;
    BOOST_CHECK(VerifyScript(scriptSig, scriptPubKey, SCRIPT_VERIFY_NONE, checker, &err));
}

// ============================================================================
// Standard Script Creation Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(standard_scripts) {
    // P2PKH
    std::vector<uint8_t> pkHash(20, 0xAB);
    CScript p2pkh = GetP2PKHScript(pkHash);
    BOOST_CHECK(p2pkh.IsPayToPublicKeyHash());

    // P2SH
    std::vector<uint8_t> scriptHash(20, 0xCD);
    CScript p2sh = GetP2SHScript(scriptHash);
    BOOST_CHECK(p2sh.IsPayToScriptHash());

    // OP_RETURN
    std::vector<uint8_t> data = {0x01, 0x02, 0x03};
    CScript nullData = GetNullDataScript(data);
    BOOST_CHECK(nullData.IsUnspendable());
}

// ============================================================================
// SignatureHash Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(sighash_basic) {
    // Create a simple transaction
    CMutableTransaction mtx;
    mtx.vin.emplace_back(uint256("0000000000000000000000000000000000000000000000000000000000000001"), 0);
    mtx.vout.emplace_back(1000, std::vector<uint8_t>{0x51});

    CTransaction tx(std::vector<CTxIn>(mtx.vin),
                    std::vector<CTxOut>(mtx.vout),
                    mtx.nVersion, mtx.nLockTime);

    CScript scriptCode;
    scriptCode << OP_DUP << OP_HASH160;
    std::vector<uint8_t> hash(20, 0xAB);
    scriptCode << hash;
    scriptCode << OP_EQUALVERIFY << OP_CHECKSIG;

    uint256 sighash = SignatureHash(scriptCode, tx, 0, SIGHASH_ALL, 0);
    BOOST_CHECK(!sighash.IsNull());

    // Same inputs should produce same hash
    uint256 sighash2 = SignatureHash(scriptCode, tx, 0, SIGHASH_ALL, 0);
    BOOST_CHECK_EQUAL(sighash, sighash2);
}

BOOST_AUTO_TEST_CASE(sighash_different_types) {
    CMutableTransaction mtx;
    mtx.vin.emplace_back(uint256("0000000000000000000000000000000000000000000000000000000000000001"), 0);
    mtx.vout.emplace_back(1000, std::vector<uint8_t>{0x51});
    mtx.vout.emplace_back(500, std::vector<uint8_t>{0x52});

    CTransaction tx(std::vector<CTxIn>(mtx.vin),
                    std::vector<CTxOut>(mtx.vout),
                    mtx.nVersion, mtx.nLockTime);

    CScript scriptCode;
    scriptCode << OP_1;

    uint256 hashAll = SignatureHash(scriptCode, tx, 0, SIGHASH_ALL, 0);
    uint256 hashNone = SignatureHash(scriptCode, tx, 0, SIGHASH_NONE, 0);
    uint256 hashSingle = SignatureHash(scriptCode, tx, 0, SIGHASH_SINGLE, 0);
    uint256 hashAnyoneCanPay = SignatureHash(scriptCode, tx, 0, SIGHASH_ALL | SIGHASH_ANYONECANPAY, 0);

    // All should be different
    BOOST_CHECK(hashAll != hashNone);
    BOOST_CHECK(hashAll != hashSingle);
    BOOST_CHECK(hashAll != hashAnyoneCanPay);
    BOOST_CHECK(hashNone != hashSingle);
}

// ============================================================================
// Signing Provider Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(basic_signing_provider) {
    BasicSigningProvider provider;

    // Generate key pair
    auto& sig_scheme = crypto::GetSignatureScheme();
    crypto::SecretKeyBytes sk;
    crypto::PublicKeyBytes pk;
    sig_scheme.GenerateKeyPair(sk, pk);

    // Add key to provider
    provider.AddKey(pk, sk);

    // Check we have the key
    BOOST_CHECK(provider.HaveKey(pk));

    // Retrieve the key
    std::vector<uint8_t> retrievedKey;
    BOOST_CHECK(provider.GetKey(pk, retrievedKey));
    BOOST_CHECK(retrievedKey == sk);

    // Check lookup by hash
    auto pkHash = crypto::Hash160(crypto::ByteSpan{pk.data(), pk.size()});
    std::vector<uint8_t> pkHashVec(pkHash.begin(), pkHash.end());

    std::vector<uint8_t> retrievedPk;
    BOOST_CHECK(provider.GetPubKeyByHash(pkHashVec, retrievedPk));
    BOOST_CHECK(retrievedPk == pk);
}

// ============================================================================
// Full Signing Test
// ============================================================================

BOOST_AUTO_TEST_CASE(full_transaction_signing) {
    // Generate key pair
    auto& sig_scheme = crypto::GetSignatureScheme();
    crypto::SecretKeyBytes sk;
    crypto::PublicKeyBytes pk;
    sig_scheme.GenerateKeyPair(sk, pk);

    // Create signing provider
    BasicSigningProvider provider;
    provider.AddKey(pk, sk);

    // Create P2PK scriptPubKey
    CScript scriptPubKey = GetP2PKScript(pk);

    // Create transaction to sign
    CMutableTransaction mtx;
    mtx.vin.emplace_back(uint256("0000000000000000000000000000000000000000000000000000000000000001"), 0);
    mtx.vout.emplace_back(1000, std::vector<uint8_t>{0x51});

    // Create previous outputs
    std::vector<CTxOut> prevOutputs;
    prevOutputs.emplace_back(2000, std::vector<uint8_t>(scriptPubKey.begin(), scriptPubKey.end()));

    // Sign
    bool success = SignTransaction(provider, mtx, prevOutputs, SIGHASH_ALL);
    BOOST_CHECK(success);

    // Verify scriptSig was created
    BOOST_CHECK(!mtx.vin[0].scriptSig.empty());
}

// ============================================================================
// Error String Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(script_error_strings) {
    BOOST_CHECK_EQUAL(std::string(ScriptErrorString(ScriptError::OK)), "No error");
    BOOST_CHECK_EQUAL(std::string(ScriptErrorString(ScriptError::EVAL_FALSE)),
                      "Script evaluated without error but finished with a false/empty top stack element");
    BOOST_CHECK_EQUAL(std::string(ScriptErrorString(ScriptError::OP_RETURN)), "OP_RETURN was encountered");
    BOOST_CHECK_EQUAL(std::string(ScriptErrorString(ScriptError::SIG_VERIFY)), "Signature verification failed");
}

// ============================================================================
// SigHash Computation Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(sighash_computation_deterministic) {
    // Verify that sighash computation is deterministic
    CMutableTransaction mtx;
    mtx.vin.emplace_back(uint256("0000000000000000000000000000000000000000000000000000000000000001"), 0);
    mtx.vout.emplace_back(1000, std::vector<uint8_t>{0x51});

    CTransaction tx(std::vector<CTxIn>(mtx.vin),
                    std::vector<CTxOut>(mtx.vout),
                    mtx.nVersion, mtx.nLockTime);

    TransactionSignatureChecker checker(&tx, 0, 2000);

    CScript scriptCode;
    scriptCode << OP_DUP << OP_HASH160;
    std::vector<uint8_t> hash(20, 0xAB);
    scriptCode << hash;
    scriptCode << OP_EQUALVERIFY << OP_CHECKSIG;

    // Compute sighash multiple times
    uint256 hash1 = checker.ComputeSigHash(scriptCode, SIGHASH_ALL);
    uint256 hash2 = checker.ComputeSigHash(scriptCode, SIGHASH_ALL);
    uint256 hash3 = checker.ComputeSigHash(scriptCode, SIGHASH_ALL);

    // All should be identical
    BOOST_CHECK_EQUAL(hash1, hash2);
    BOOST_CHECK_EQUAL(hash2, hash3);
    BOOST_CHECK(!hash1.IsNull());
}

BOOST_AUTO_TEST_CASE(sighash_different_inputs_different_hash) {
    // Different input indices should produce different hashes
    CMutableTransaction mtx;
    mtx.vin.emplace_back(uint256("0000000000000000000000000000000000000000000000000000000000000001"), 0);
    mtx.vin.emplace_back(uint256("0000000000000000000000000000000000000000000000000000000000000002"), 0);
    mtx.vout.emplace_back(1000, std::vector<uint8_t>{0x51});

    CTransaction tx(std::vector<CTxIn>(mtx.vin),
                    std::vector<CTxOut>(mtx.vout),
                    mtx.nVersion, mtx.nLockTime);

    TransactionSignatureChecker checker0(&tx, 0, 2000);
    TransactionSignatureChecker checker1(&tx, 1, 2000);

    CScript scriptCode;
    scriptCode << OP_1;

    uint256 hash0 = checker0.ComputeSigHash(scriptCode, SIGHASH_ALL);
    uint256 hash1 = checker1.ComputeSigHash(scriptCode, SIGHASH_ALL);

    // Different input indices should produce different hashes
    BOOST_CHECK(hash0 != hash1);
}

BOOST_AUTO_TEST_CASE(sighash_used_in_checksig) {
    // Verify that EvalScript calls ComputeSigHash and passes result to CheckSignature

    // Create a transaction for testing
    CMutableTransaction mtx;
    mtx.vin.emplace_back(uint256("0000000000000000000000000000000000000000000000000000000000000001"), 0);
    mtx.vout.emplace_back(1000, std::vector<uint8_t>{0x51});

    CTransaction tx(std::vector<CTxIn>(mtx.vin),
                    std::vector<CTxOut>(mtx.vout),
                    mtx.nVersion, mtx.nLockTime);

    // Create a signature checker that records the sighash it verifies
    class RecordingSignatureChecker : public TransactionSignatureChecker {
    public:
        mutable uint256 m_recordedSigHash;
        mutable bool m_checkSignatureCalled = false;

        RecordingSignatureChecker(const CTransaction* txIn, unsigned int nIn, int64_t amount)
            : TransactionSignatureChecker(txIn, nIn, amount) {}

        bool CheckSignature(const std::vector<uint8_t>& signature,
                            const std::vector<uint8_t>& pubkey,
                            const uint256& sighash) const override {
            m_recordedSigHash = sighash;
            m_checkSignatureCalled = true;
            // Return true for testing purposes
            return true;
        }
    };

    RecordingSignatureChecker checker(&tx, 0, 2000);

    // Create P2PK scriptPubKey with a dummy pubkey
    std::vector<uint8_t> dummyPubKey(crypto::DILITHIUM5_PUBKEY_SIZE, 0x42);

    CScript scriptPubKey;
    scriptPubKey << dummyPubKey << OP_CHECKSIG;

    // Create scriptSig with dummy signature + hashtype
    std::vector<uint8_t> dummySig(crypto::DILITHIUM5_SIGNATURE_SIZE, 0x00);
    dummySig.push_back(SIGHASH_ALL);

    CScript scriptSig;
    scriptSig << dummySig;

    // Build stack from scriptSig
    std::vector<std::vector<uint8_t>> stack;
    ScriptError err;
    BOOST_REQUIRE(EvalScript(stack, scriptSig, SCRIPT_VERIFY_NONE, checker, &err));

    // Execute scriptPubKey
    BOOST_CHECK(EvalScript(stack, scriptPubKey, SCRIPT_VERIFY_NONE, checker, &err));

    // Verify CheckSignature was called with a real sighash
    BOOST_CHECK(checker.m_checkSignatureCalled);
    BOOST_CHECK(!checker.m_recordedSigHash.IsNull());
    BOOST_CHECK(checker.m_recordedSigHash != uint256::ONE);  // Not the old placeholder

    // Verify the sighash matches what ComputeSigHash returns
    uint256 expectedSigHash = checker.ComputeSigHash(scriptPubKey, SIGHASH_ALL);
    BOOST_CHECK_EQUAL(checker.m_recordedSigHash, expectedSigHash);
}

BOOST_AUTO_TEST_CASE(full_sign_and_verify) {
    // End-to-end test: sign a transaction and verify the signature

    // Generate key pair
    auto& sig_scheme = crypto::GetSignatureScheme();
    crypto::SecretKeyBytes sk;
    crypto::PublicKeyBytes pk;
    sig_scheme.GenerateKeyPair(sk, pk);

    // Create signing provider
    BasicSigningProvider provider;
    provider.AddKey(pk, sk);

    // Create P2PK scriptPubKey
    CScript scriptPubKey = GetP2PKScript(pk);

    // Create transaction to sign
    CMutableTransaction mtx;
    mtx.vin.emplace_back(uint256("0000000000000000000000000000000000000000000000000000000000000001"), 0);
    mtx.vout.emplace_back(1000, std::vector<uint8_t>{0x51});

    // Create previous outputs
    std::vector<CTxOut> prevOutputs;
    prevOutputs.emplace_back(2000, std::vector<uint8_t>(scriptPubKey.begin(), scriptPubKey.end()));

    // Sign the transaction
    bool signSuccess = SignTransaction(provider, mtx, prevOutputs, SIGHASH_ALL);
    BOOST_REQUIRE(signSuccess);

    // Verify scriptSig was created
    BOOST_REQUIRE(!mtx.vin[0].scriptSig.empty());

    // Now verify the signature using script execution
    CTransaction signedTx(std::vector<CTxIn>(mtx.vin),
                          std::vector<CTxOut>(mtx.vout),
                          mtx.nVersion, mtx.nLockTime);

    TransactionSignatureChecker checker(&signedTx, 0, 2000);

    CScript scriptSig(mtx.vin[0].scriptSig.begin(), mtx.vin[0].scriptSig.end());

    ScriptError err;
    bool verifySuccess = VerifyScript(scriptSig, scriptPubKey,
                                       SCRIPT_VERIFY_STANDARD, checker, &err);
    BOOST_CHECK_MESSAGE(verifySuccess, "Signature verification failed: " << ScriptErrorString(err));
}

BOOST_AUTO_TEST_CASE(full_sign_and_verify_p2pkh) {
    // End-to-end test for P2PKH (pay to public key hash)

    // Generate key pair
    auto& sig_scheme = crypto::GetSignatureScheme();
    crypto::SecretKeyBytes sk;
    crypto::PublicKeyBytes pk;
    sig_scheme.GenerateKeyPair(sk, pk);

    // Create signing provider
    BasicSigningProvider provider;
    provider.AddKey(pk, sk);

    // Create P2PKH scriptPubKey
    auto pkHash = crypto::Hash160(crypto::ByteSpan{pk.data(), pk.size()});
    std::vector<uint8_t> pkHashVec(pkHash.begin(), pkHash.end());
    CScript scriptPubKey = GetP2PKHScript(pkHashVec);

    // Create transaction to sign
    CMutableTransaction mtx;
    mtx.vin.emplace_back(uint256("0000000000000000000000000000000000000000000000000000000000000001"), 0);
    mtx.vout.emplace_back(1000, std::vector<uint8_t>{0x51});

    // Create previous outputs
    std::vector<CTxOut> prevOutputs;
    prevOutputs.emplace_back(2000, std::vector<uint8_t>(scriptPubKey.begin(), scriptPubKey.end()));

    // Sign the transaction
    bool signSuccess = SignTransaction(provider, mtx, prevOutputs, SIGHASH_ALL);
    BOOST_REQUIRE(signSuccess);

    // Verify scriptSig was created
    BOOST_REQUIRE(!mtx.vin[0].scriptSig.empty());

    // Now verify the signature using script execution
    CTransaction signedTx(std::vector<CTxIn>(mtx.vin),
                          std::vector<CTxOut>(mtx.vout),
                          mtx.nVersion, mtx.nLockTime);

    TransactionSignatureChecker checker(&signedTx, 0, 2000);

    CScript scriptSig(mtx.vin[0].scriptSig.begin(), mtx.vin[0].scriptSig.end());

    ScriptError err;
    bool verifySuccess = VerifyScript(scriptSig, scriptPubKey,
                                       SCRIPT_VERIFY_STANDARD, checker, &err);
    BOOST_CHECK_MESSAGE(verifySuccess, "P2PKH signature verification failed: " << ScriptErrorString(err));
}

BOOST_AUTO_TEST_CASE(sighash_all_commits_to_outputs) {
    // Verify that SIGHASH_ALL produces different hashes when outputs change

    CMutableTransaction mtx;
    mtx.vin.emplace_back(uint256("0000000000000000000000000000000000000000000000000000000000000001"), 0);
    mtx.vout.emplace_back(1000, std::vector<uint8_t>{0x51});

    CTransaction tx1(std::vector<CTxIn>(mtx.vin),
                     std::vector<CTxOut>(mtx.vout),
                     mtx.nVersion, mtx.nLockTime);

    // Modify the output
    mtx.vout[0].nValue = 2000;

    CTransaction tx2(std::vector<CTxIn>(mtx.vin),
                     std::vector<CTxOut>(mtx.vout),
                     mtx.nVersion, mtx.nLockTime);

    TransactionSignatureChecker checker1(&tx1, 0, 5000);
    TransactionSignatureChecker checker2(&tx2, 0, 5000);

    CScript scriptCode;
    scriptCode << OP_1;

    uint256 hash1 = checker1.ComputeSigHash(scriptCode, SIGHASH_ALL);
    uint256 hash2 = checker2.ComputeSigHash(scriptCode, SIGHASH_ALL);

    // Different outputs should produce different hashes with SIGHASH_ALL
    BOOST_CHECK(hash1 != hash2);
}

BOOST_AUTO_TEST_CASE(sighash_none_ignores_outputs) {
    // Verify that SIGHASH_NONE produces same hash when only outputs change

    CMutableTransaction mtx;
    mtx.vin.emplace_back(uint256("0000000000000000000000000000000000000000000000000000000000000001"), 0);
    mtx.vout.emplace_back(1000, std::vector<uint8_t>{0x51});

    CTransaction tx1(std::vector<CTxIn>(mtx.vin),
                     std::vector<CTxOut>(mtx.vout),
                     mtx.nVersion, mtx.nLockTime);

    // Modify the output
    mtx.vout[0].nValue = 2000;

    CTransaction tx2(std::vector<CTxIn>(mtx.vin),
                     std::vector<CTxOut>(mtx.vout),
                     mtx.nVersion, mtx.nLockTime);

    TransactionSignatureChecker checker1(&tx1, 0, 5000);
    TransactionSignatureChecker checker2(&tx2, 0, 5000);

    CScript scriptCode;
    scriptCode << OP_1;

    uint256 hash1 = checker1.ComputeSigHash(scriptCode, SIGHASH_NONE);
    uint256 hash2 = checker2.ComputeSigHash(scriptCode, SIGHASH_NONE);

    // SIGHASH_NONE should produce same hash when only outputs differ
    BOOST_CHECK_EQUAL(hash1, hash2);
}

// ============================================================================
// CHECKMULTISIG Unsupported Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(checkmultisig_unsupported) {
    // Verify that OP_CHECKMULTISIG returns CHECKMULTISIG_UNSUPPORTED error
    // INTcoin uses post-quantum single signatures only (Dilithium5)

    DummySignatureChecker checker;
    ScriptError err;

    // Test OP_CHECKMULTISIG
    {
        std::vector<std::vector<uint8_t>> stack;
        // Push some dummy data for multisig
        stack.push_back({0x01});  // Number of sigs
        stack.push_back(std::vector<uint8_t>(crypto::DILITHIUM5_SIGNATURE_SIZE, 0));  // Dummy sig
        stack.push_back({0x01});  // Number of keys
        stack.push_back(std::vector<uint8_t>(crypto::DILITHIUM5_PUBKEY_SIZE, 0));  // Dummy pubkey

        CScript script;
        script << OP_CHECKMULTISIG;

        BOOST_CHECK(!EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker, &err));
        BOOST_CHECK_EQUAL(static_cast<int>(err), static_cast<int>(ScriptError::CHECKMULTISIG_UNSUPPORTED));
    }

    // Test OP_CHECKMULTISIGVERIFY
    {
        std::vector<std::vector<uint8_t>> stack;
        stack.push_back({0x01});
        stack.push_back(std::vector<uint8_t>(crypto::DILITHIUM5_SIGNATURE_SIZE, 0));
        stack.push_back({0x01});
        stack.push_back(std::vector<uint8_t>(crypto::DILITHIUM5_PUBKEY_SIZE, 0));

        CScript script;
        script << OP_CHECKMULTISIGVERIFY;

        BOOST_CHECK(!EvalScript(stack, script, SCRIPT_VERIFY_NONE, checker, &err));
        BOOST_CHECK_EQUAL(static_cast<int>(err), static_cast<int>(ScriptError::CHECKMULTISIG_UNSUPPORTED));
    }
}

BOOST_AUTO_TEST_CASE(checkmultisig_error_string) {
    // Verify the error message is informative
    const char* msg = ScriptErrorString(ScriptError::CHECKMULTISIG_UNSUPPORTED);
    BOOST_CHECK(msg != nullptr);

    std::string errStr(msg);
    // Should mention "CHECKMULTISIG", "post-quantum", and "single"
    BOOST_CHECK(errStr.find("CHECKMULTISIG") != std::string::npos);
    BOOST_CHECK(errStr.find("post-quantum") != std::string::npos);
    BOOST_CHECK(errStr.find("single") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(checkmultisig_sigop_counting) {
    // Verify that CHECKMULTISIG is still counted as 20 sigops for DoS protection
    // even though it's unsupported (prevents blocks with many CHECKMULTISIG opcodes)

    CMutableTransaction mtx;
    mtx.vin.emplace_back(uint256(), 0);

    // Create output with CHECKMULTISIG
    CScript scriptWithMultisig;
    scriptWithMultisig << OP_CHECKMULTISIG;
    mtx.vout.emplace_back(1000, std::vector<uint8_t>(scriptWithMultisig.begin(), scriptWithMultisig.end()));

    CTransaction tx(std::vector<CTxIn>(mtx.vin),
                    std::vector<CTxOut>(mtx.vout),
                    mtx.nVersion, mtx.nLockTime);

    int64_t sigops = GetTransactionSigOpCount(tx);
    // CHECKMULTISIG should count as 20 sigops
    BOOST_CHECK_EQUAL(sigops, 20);
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Signature Cache Tests
// ============================================================================

#include <script/signature_cache.h>

BOOST_FIXTURE_TEST_SUITE(signature_cache_tests, ScriptTestSetup)

BOOST_AUTO_TEST_CASE(cache_basic_operations) {
    // Test basic insert and contains operations
    script::SignatureCache cache(100);

    // Create test entry
    uint256 sighash;
    sighash.SetHex("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    std::vector<uint8_t> pubkey(2592, 0x42);  // Dilithium5 pubkey size
    std::vector<uint8_t> signature(4627, 0x99);  // Dilithium5 sig size

    auto entry = script::SignatureCache::ComputeEntry(sighash, pubkey, signature);

    // Initially not in cache
    BOOST_CHECK(!cache.Contains(entry));

    // Insert and verify
    cache.Insert(entry);
    BOOST_CHECK(cache.Contains(entry));

    // Check stats
    auto stats = cache.GetStats();
    BOOST_CHECK_EQUAL(stats.size, 1u);
    BOOST_CHECK_EQUAL(stats.hits, 1u);
    BOOST_CHECK_EQUAL(stats.misses, 1u);
}

BOOST_AUTO_TEST_CASE(cache_different_entries) {
    // Different inputs should produce different cache entries
    script::SignatureCache cache(100);

    uint256 sighash1, sighash2;
    sighash1.SetHex("1111111111111111111111111111111111111111111111111111111111111111");
    sighash2.SetHex("2222222222222222222222222222222222222222222222222222222222222222");

    std::vector<uint8_t> pubkey(2592, 0x42);
    std::vector<uint8_t> signature(4627, 0x99);

    auto entry1 = script::SignatureCache::ComputeEntry(sighash1, pubkey, signature);
    auto entry2 = script::SignatureCache::ComputeEntry(sighash2, pubkey, signature);

    // Entries should be different
    BOOST_CHECK(!(entry1 == entry2));

    cache.Insert(entry1);
    BOOST_CHECK(cache.Contains(entry1));
    BOOST_CHECK(!cache.Contains(entry2));

    cache.Insert(entry2);
    BOOST_CHECK(cache.Contains(entry1));
    BOOST_CHECK(cache.Contains(entry2));
}

BOOST_AUTO_TEST_CASE(cache_eviction) {
    // Test that cache evicts entries when full
    script::SignatureCache cache(10);

    std::vector<script::SignatureCacheEntry> entries;
    for (int i = 0; i < 20; ++i) {
        uint256 sighash;
        std::array<uint8_t, 32> data{};
        data[0] = static_cast<uint8_t>(i);
        std::memcpy(sighash.begin(), data.data(), 32);

        std::vector<uint8_t> pubkey(2592, static_cast<uint8_t>(i));
        std::vector<uint8_t> signature(4627, static_cast<uint8_t>(i + 100));

        entries.push_back(script::SignatureCache::ComputeEntry(sighash, pubkey, signature));
        cache.Insert(entries.back());
    }

    // Cache should not exceed max size
    auto stats = cache.GetStats();
    BOOST_CHECK_LE(stats.size, 10u);
}

BOOST_AUTO_TEST_CASE(cache_clear) {
    script::SignatureCache cache(100);

    uint256 sighash;
    sighash.SetHex("abcdef1234567890abcdef1234567890abcdef1234567890abcdef1234567890");
    std::vector<uint8_t> pubkey(100, 0x11);
    std::vector<uint8_t> signature(200, 0x22);

    auto entry = script::SignatureCache::ComputeEntry(sighash, pubkey, signature);
    cache.Insert(entry);
    BOOST_CHECK(cache.Contains(entry));

    cache.Clear();

    auto stats = cache.GetStats();
    BOOST_CHECK_EQUAL(stats.size, 0u);
    BOOST_CHECK_EQUAL(stats.hits, 0u);
    BOOST_CHECK_EQUAL(stats.misses, 0u);

    // Entry should no longer be found
    BOOST_CHECK(!cache.Contains(entry));
}

BOOST_AUTO_TEST_CASE(cache_entry_uniqueness) {
    // Same sighash but different pubkey or signature should be different entries
    uint256 sighash;
    sighash.SetHex("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");

    std::vector<uint8_t> pubkey1(100, 0x11);
    std::vector<uint8_t> pubkey2(100, 0x22);
    std::vector<uint8_t> signature(200, 0x33);

    auto entry1 = script::SignatureCache::ComputeEntry(sighash, pubkey1, signature);
    auto entry2 = script::SignatureCache::ComputeEntry(sighash, pubkey2, signature);

    BOOST_CHECK(!(entry1 == entry2));

    std::vector<uint8_t> signature2(200, 0x44);
    auto entry3 = script::SignatureCache::ComputeEntry(sighash, pubkey1, signature2);

    BOOST_CHECK(!(entry1 == entry3));
}

BOOST_AUTO_TEST_CASE(global_cache_initialization) {
    // Test global cache functions
    script::InitSignatureCache(500);

    auto& cache = script::GetSignatureCache();
    auto stats = cache.GetStats();
    BOOST_CHECK_EQUAL(stats.maxSize, 500u);

    script::ShutdownSignatureCache();
}

// ============================================================================
// P2SH Signing Tests (v1.6.0)
// ============================================================================

BOOST_AUTO_TEST_CASE(p2sh_redeem_script_storage) {
    // Test that BasicSigningProvider can store and retrieve redeem scripts
    BasicSigningProvider provider;

    // Create a simple redeem script (P2PK inside P2SH)
    std::vector<uint8_t> dummyPubkey(2592, 0x42);  // Dummy ML-DSA-87 pubkey
    CScript redeemScript;
    redeemScript << dummyPubkey << OP_CHECKSIG;

    // Add the redeem script
    provider.AddRedeemScript(redeemScript);

    // Compute the expected script hash
    auto hash = crypto::Hash160(crypto::ByteSpan{redeemScript.data(), redeemScript.size()});
    std::vector<uint8_t> hashVec(hash.begin(), hash.end());

    // Retrieve and verify
    CScript retrieved;
    BOOST_CHECK(provider.GetRedeemScript(hashVec, retrieved));
    BOOST_CHECK(retrieved == redeemScript);
}

BOOST_AUTO_TEST_CASE(p2sh_redeem_script_not_found) {
    BasicSigningProvider provider;

    // Try to get non-existent redeem script
    std::vector<uint8_t> randomHash(20, 0xDE);
    CScript notFound;
    BOOST_CHECK(!provider.GetRedeemScript(randomHash, notFound));
}

BOOST_AUTO_TEST_CASE(p2sh_multiple_redeem_scripts) {
    BasicSigningProvider provider;

    // Add multiple redeem scripts
    CScript script1;
    script1 << OP_DUP << OP_HASH160;
    script1.push_back(20);  // Push 20 bytes
    for (int i = 0; i < 20; i++) script1.push_back(static_cast<uint8_t>(i));
    script1 << OP_EQUALVERIFY << OP_CHECKSIG;

    CScript script2;
    script2 << OP_RETURN;
    script2.push_back(4);
    script2.push_back(0xDE);
    script2.push_back(0xAD);
    script2.push_back(0xBE);
    script2.push_back(0xEF);

    provider.AddRedeemScript(script1);
    provider.AddRedeemScript(script2);

    // Both should be retrievable
    auto hash1 = crypto::Hash160(crypto::ByteSpan{script1.data(), script1.size()});
    auto hash2 = crypto::Hash160(crypto::ByteSpan{script2.data(), script2.size()});

    CScript retrieved1, retrieved2;
    BOOST_CHECK(provider.GetRedeemScript(
        std::vector<uint8_t>(hash1.begin(), hash1.end()), retrieved1));
    BOOST_CHECK(provider.GetRedeemScript(
        std::vector<uint8_t>(hash2.begin(), hash2.end()), retrieved2));

    BOOST_CHECK(retrieved1 == script1);
    BOOST_CHECK(retrieved2 == script2);
}

BOOST_AUTO_TEST_SUITE_END()
