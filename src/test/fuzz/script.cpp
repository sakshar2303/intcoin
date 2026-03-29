// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <test/fuzz/fuzz.h>

#include <script/script.h>
#include <script/interpreter.h>
#include <util/memory_safety.h>

#include <vector>

// ============================================================================
// Script Evaluation Fuzz Targets
// ============================================================================

/**
 * A no-op signature checker that always fails signature verification.
 * Used for fuzzing script evaluation without needing valid signatures.
 */
class FuzzSignatureChecker : public BaseSignatureChecker {
public:
    bool CheckSignature(const std::vector<uint8_t>& signature,
                        const std::vector<uint8_t>& pubkey,
                        const uint256& sighash) const override {
        // Always fail - we're testing script logic, not signatures
        return false;
    }

    bool CheckLockTime(const CScriptNum& nLockTime) const override {
        return true;
    }

    bool CheckSequence(const CScriptNum& nSequence) const override {
        return true;
    }
};

/**
 * Fuzz script evaluation with random scripts.
 */
FUZZ_TARGET(script_eval) {
    auto data = fdp.ConsumeRemainingBytes();

    // Limit script size to prevent excessive computation
    if (data.size() > 10000) {
        data.resize(10000);
    }

    try {
        CScript script(data.begin(), data.end());
        std::vector<std::vector<uint8_t>> stack;
        FuzzSignatureChecker checker;
        ScriptError error;

        // Test with various flag combinations
        uint32_t flags = fdp.ConsumeIntegralInRange<uint32_t>(0, 0x3F);

        bool result = EvalScript(stack, script, flags, checker, &error);
        (void)result;
        (void)error;

    } catch (const std::exception&) {
        // Expected for malformed scripts
    }
}

/**
 * Fuzz script verification (scriptSig + scriptPubKey pair).
 */
FUZZ_TARGET(script_verify) {
    if (fdp.RemainingBytes() < 4) return;

    try {
        // Create scriptSig from fuzz data
        size_t sigLen = fdp.ConsumeIntegralInRange<size_t>(0, 5000);
        auto sigData = fdp.ConsumeBytes(sigLen);
        CScript scriptSig(sigData.begin(), sigData.end());

        // Create scriptPubKey from remaining data
        auto pubKeyData = fdp.ConsumeRemainingBytes();
        if (pubKeyData.size() > 10000) {
            pubKeyData.resize(10000);
        }
        CScript scriptPubKey(pubKeyData.begin(), pubKeyData.end());

        FuzzSignatureChecker checker;
        ScriptError error;

        bool result = VerifyScript(scriptSig, scriptPubKey,
                                   SCRIPT_VERIFY_STANDARD, checker, &error);
        (void)result;
        (void)error;

    } catch (const std::exception&) {
        // Expected for malformed scripts
    }
}

/**
 * Fuzz script opcode parsing.
 */
FUZZ_TARGET(script_parse_ops) {
    auto data = fdp.ConsumeRemainingBytes();
    if (data.size() > 10000) {
        data.resize(10000);
    }

    try {
        CScript script(data.begin(), data.end());

        // Iterate all opcodes - should not crash
        CScript::const_iterator it = script.begin();
        int opCount = 0;
        while (it < script.end() && opCount < 10000) {
            opcodetype opcode;
            std::vector<uint8_t> vch;

            if (!GetOp(it, script.end(), opcode, &vch)) {
                break;
            }
            ++opCount;
        }

        // Test script type detection
        bool p2pkh = script.IsPayToPublicKeyHash();
        bool p2sh = script.IsPayToScriptHash();
        bool unspendable = script.IsUnspendable();
        (void)p2pkh;
        (void)p2sh;
        (void)unspendable;

    } catch (const std::exception&) {
        // Expected for malformed scripts
    }
}

/**
 * Fuzz script builder operations.
 */
FUZZ_TARGET(script_builder) {
    if (fdp.RemainingBytes() < 4) return;

    try {
        CScript script;

        int opCount = fdp.ConsumeIntegralInRange<int>(0, 100);
        for (int i = 0; i < opCount && fdp.RemainingBytes() >= 1; ++i) {
            uint8_t action = fdp.ConsumeIntegral<uint8_t>() % 4;

            switch (action) {
            case 0: {
                // Add opcode
                opcodetype op = static_cast<opcodetype>(
                    fdp.ConsumeIntegralInRange<uint8_t>(0, 0xFF));
                script << op;
                break;
            }
            case 1: {
                // Add data push
                size_t len = fdp.ConsumeIntegralInRange<size_t>(0, 520);
                auto data = fdp.ConsumeBytes(len);
                script << data;
                break;
            }
            case 2: {
                // Add script number
                int64_t num = fdp.ConsumeIntegral<int64_t>();
                if (num >= -1 && num <= 16) {
                    script << CScriptNum(num);
                }
                break;
            }
            case 3: {
                // Add hash
                auto hash = fdp.ConsumeBytes(32);
                script << hash;
                break;
            }
            }
        }

        // Parsing the built script should not crash
        CScript::const_iterator it = script.begin();
        while (it < script.end()) {
            opcodetype opcode;
            std::vector<uint8_t> vch;
            if (!GetOp(it, script.end(), opcode, &vch)) break;
        }

    } catch (const std::exception&) {
        // Expected for some combinations
    }
}
