// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <test/fuzz/fuzz.h>

#include <mempool/mempool.h>
#include <primitives/transaction.h>
#include <script/script.h>

#include <cstring>

// ============================================================================
// Mempool Acceptance Fuzz Targets
// ============================================================================

/**
 * Fuzz transaction creation for mempool submission.
 * Tests that malformed transactions don't crash mempool operations.
 */
FUZZ_TARGET(mempool_tx_create) {
    if (fdp.RemainingBytes() < 16) return;

    try {
        CMutableTransaction mtx;
        mtx.nVersion = fdp.ConsumeIntegral<int32_t>();
        mtx.nLockTime = fdp.ConsumeIntegral<uint32_t>();

        // Add random inputs (limited)
        int numInputs = fdp.ConsumeIntegralInRange<int>(0, 10);
        for (int i = 0; i < numInputs && fdp.RemainingBytes() >= 40; ++i) {
            COutPoint prevout;
            auto hashBytes = fdp.ConsumeBytes(32);
            std::memcpy(prevout.hash.begin(), hashBytes.data(), 32);
            prevout.n = fdp.ConsumeIntegral<uint32_t>();

            CTxIn input;
            input.prevout = prevout;
            input.nSequence = fdp.ConsumeIntegral<uint32_t>();

            // Random scriptSig
            auto sigBytes = fdp.ConsumeBytes(fdp.ConsumeIntegralInRange<size_t>(0, 100));
            input.scriptSig = CScript(sigBytes.begin(), sigBytes.end());

            mtx.vin.push_back(input);
        }

        // Add random outputs (limited)
        int numOutputs = fdp.ConsumeIntegralInRange<int>(0, 10);
        for (int i = 0; i < numOutputs && fdp.RemainingBytes() >= 12; ++i) {
            CTxOut output;
            output.nValue = fdp.ConsumeIntegralInRange<int64_t>(0, 2210000000LL * 10000);

            auto scriptBytes = fdp.ConsumeBytes(fdp.ConsumeIntegralInRange<size_t>(0, 64));
            output.scriptPubKey = CScript(scriptBytes.begin(), scriptBytes.end());

            mtx.vout.push_back(output);
        }

        // Create immutable transaction - should not crash
        auto tx = MakeTransactionRef(std::move(mtx));

        // Basic accessors should not crash
        uint256 txid = tx->GetHash();
        (void)txid;

        bool isCoinbase = tx->IsCoinBase();
        (void)isCoinbase;

        size_t inputCount = tx->vin.size();
        size_t outputCount = tx->vout.size();
        (void)inputCount;
        (void)outputCount;

    } catch (const std::exception&) {
        // Expected for some inputs
    }
}

/**
 * Fuzz fee estimation queries.
 */
FUZZ_TARGET(mempool_fee_estimation) {
    try {
        Mempool mempool;

        // Query fee estimation with random targets
        while (fdp.RemainingBytes() >= 2) {
            int confTarget = fdp.ConsumeIntegralInRange<int>(-10, 2000);
            bool conservative = fdp.ConsumeBool();

            // Should not crash even with out-of-range targets
            FeeEstimate estimate = mempool.EstimateSmartFee(confTarget, conservative);
            (void)estimate.fee_rate;
            (void)estimate.found;
        }

    } catch (const std::exception&) {
        // Expected for some inputs
    }
}

/**
 * Fuzz mempool entry creation and priority operations.
 */
FUZZ_TARGET(mempool_priority) {
    if (fdp.RemainingBytes() < 40) return;

    try {
        Mempool mempool;

        // Create and prioritize transactions
        int count = fdp.ConsumeIntegralInRange<int>(1, 20);
        for (int i = 0; i < count && fdp.RemainingBytes() >= 36; ++i) {
            // Create a txid
            uint256 txid;
            auto hashBytes = fdp.ConsumeBytes(32);
            std::memcpy(txid.begin(), hashBytes.data(), 32);

            // Prioritize with random delta
            CAmount delta = fdp.ConsumeIntegral<int64_t>();
            mempool.PrioritiseTx(txid, delta);

            // Check delta
            CAmount readDelta = mempool.GetPriorityDelta(txid);
            (void)readDelta;
        }

    } catch (const std::exception&) {
        // Expected for some inputs
    }
}
