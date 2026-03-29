// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <test/fuzz/fuzz.h>

#include <primitives/transaction.h>
#include <script/script.h>
#include <consensus/amount.h>
#include <util/memory_safety.h>

#include <cstring>
#include <limits>

// ============================================================================
// Transaction Fuzz Targets
// ============================================================================

/**
 * Fuzz transaction construction from random fields.
 */
FUZZ_TARGET(transaction_construct) {
    if (fdp.RemainingBytes() < 12) return;

    try {
        CMutableTransaction mtx;
        mtx.nVersion = fdp.ConsumeIntegral<int32_t>();
        mtx.nLockTime = fdp.ConsumeIntegral<uint32_t>();

        // Inputs
        int numIn = fdp.ConsumeIntegralInRange<int>(0, 20);
        for (int i = 0; i < numIn && fdp.RemainingBytes() >= 36; ++i) {
            CTxIn input;
            auto hash = fdp.ConsumeBytes(32);
            std::memcpy(input.prevout.hash.begin(), hash.data(), 32);
            input.prevout.n = fdp.ConsumeIntegral<uint32_t>();
            input.nSequence = fdp.ConsumeIntegral<uint32_t>();

            auto sig = fdp.ConsumeBytes(fdp.ConsumeIntegralInRange<size_t>(0, 200));
            input.scriptSig = CScript(sig.begin(), sig.end());

            mtx.vin.push_back(std::move(input));
        }

        // Outputs
        int numOut = fdp.ConsumeIntegralInRange<int>(0, 20);
        for (int i = 0; i < numOut && fdp.RemainingBytes() >= 8; ++i) {
            CTxOut output;
            output.nValue = fdp.ConsumeIntegral<int64_t>();

            auto script = fdp.ConsumeBytes(fdp.ConsumeIntegralInRange<size_t>(0, 100));
            output.scriptPubKey = CScript(script.begin(), script.end());

            mtx.vout.push_back(std::move(output));
        }

        // Finalize
        auto tx = MakeTransactionRef(std::move(mtx));

        // Accessors should not crash
        (void)tx->GetHash();
        (void)tx->IsCoinBase();

        // Total output value
        CAmount total = 0;
        bool overflow = false;
        for (const auto& out : tx->vout) {
            if (out.nValue < 0 || out.nValue > MAX_MONEY) {
                overflow = true;
                break;
            }
            if (total > MAX_MONEY - out.nValue) {
                overflow = true;
                break;
            }
            total += out.nValue;
        }
        (void)total;
        (void)overflow;

    } catch (const std::exception&) {
        // Expected for some inputs
    }
}

/**
 * Fuzz transaction value overflow checks.
 */
FUZZ_TARGET(transaction_value_overflow) {
    if (fdp.RemainingBytes() < 16) return;

    try {
        // Create outputs with edge-case values
        std::vector<CAmount> values;
        int count = fdp.ConsumeIntegralInRange<int>(1, 10);
        for (int i = 0; i < count && fdp.RemainingBytes() >= 8; ++i) {
            values.push_back(fdp.ConsumeIntegral<int64_t>());
        }

        // Test MoneyRange on each value
        for (CAmount v : values) {
            bool inRange = MoneyRange(v);
            // MoneyRange should be: 0 <= v <= MAX_MONEY
            bool expected = (v >= 0 && v <= MAX_MONEY);
            if (inRange != expected) {
                std::abort();  // MoneyRange bug
            }
        }

        // Test safe accumulation
        CAmount total = 0;
        for (CAmount v : values) {
            if (!MoneyRange(v)) continue;

            int64_t result;
            bool safeAdd = memory_safety::SafeAdd(total, v, result);
            if (safeAdd && MoneyRange(result)) {
                total = result;
            }
        }
        (void)total;

    } catch (const std::exception&) {
        // Expected for some inputs
    }
}

/**
 * Fuzz COutPoint operations.
 */
FUZZ_TARGET(transaction_outpoint) {
    if (fdp.RemainingBytes() < 36) return;

    try {
        // Create random outpoints
        COutPoint op1, op2;

        auto h1 = fdp.ConsumeBytes(32);
        std::memcpy(op1.hash.begin(), h1.data(), 32);
        op1.n = fdp.ConsumeIntegral<uint32_t>();

        auto h2 = fdp.ConsumeBytes(32);
        std::memcpy(op2.hash.begin(), h2.data(), 32);
        op2.n = fdp.ConsumeIntegral<uint32_t>();

        // Comparisons
        bool eq = (op1 == op2);
        bool neq = (op1 != op2);
        bool lt = (op1 < op2);
        (void)eq;
        (void)neq;
        (void)lt;

        // Consistency
        if (eq && neq) std::abort();
        if (eq && lt) std::abort();

        // IsNull
        bool null1 = op1.IsNull();
        bool null2 = op2.IsNull();
        (void)null1;
        (void)null2;

    } catch (const std::exception&) {
        // Unexpected for outpoint ops
    }
}

/**
 * Fuzz RBF detection (BIP125 signaling via nSequence).
 */
FUZZ_TARGET(transaction_rbf_signal) {
    if (fdp.RemainingBytes() < 12) return;

    try {
        CMutableTransaction mtx;
        mtx.nVersion = 2;

        int numIn = fdp.ConsumeIntegralInRange<int>(1, 10);
        for (int i = 0; i < numIn && fdp.RemainingBytes() >= 4; ++i) {
            CTxIn input;
            input.nSequence = fdp.ConsumeIntegral<uint32_t>();
            mtx.vin.push_back(input);
        }

        // Add a dummy output
        CTxOut output;
        output.nValue = 1000;
        mtx.vout.push_back(output);

        auto tx = MakeTransactionRef(std::move(mtx));

        // Check RBF signaling
        bool rbfSignaled = false;
        for (const auto& vin : tx->vin) {
            if (vin.nSequence < 0xfffffffe) {
                rbfSignaled = true;
                break;
            }
        }
        (void)rbfSignaled;

    } catch (const std::exception&) {
        // Expected for some inputs
    }
}
