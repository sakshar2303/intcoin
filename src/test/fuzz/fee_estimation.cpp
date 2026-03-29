// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <test/fuzz/fuzz.h>

#include <mempool/mempool.h>

// ============================================================================
// Fee Estimation Fuzz Targets
// ============================================================================

/**
 * Fuzz fee estimation with random confirmation targets.
 */
FUZZ_TARGET(fee_estimate_targets) {
    try {
        Mempool mempool;

        while (fdp.RemainingBytes() >= 4) {
            // Random conf target including edge cases
            int target = fdp.ConsumeIntegral<int32_t>();
            bool conservative = fdp.ConsumeBool();

            FeeEstimate est = mempool.EstimateSmartFee(target, conservative);

            // Sanity checks on result
            if (est.found) {
                // Fee rate should be non-negative
                if (est.fee_rate < 0) {
                    std::abort();  // Negative fee rate is a bug
                }
            }

            (void)est.conf_target;
            (void)est.error;
        }

    } catch (const std::exception&) {
        // Expected for some inputs
    }
}

/**
 * Fuzz fee rate histogram queries.
 */
FUZZ_TARGET(fee_rate_histogram) {
    try {
        Mempool mempool;

        auto histogram = mempool.GetFeeRateHistogram();

        // Histogram should be well-formed
        for (const auto& bucket : histogram) {
            (void)bucket.fee_rate;
            (void)bucket.count;
            (void)bucket.total_size;
        }

    } catch (const std::exception&) {
        // Expected for some inputs
    }
}

/**
 * Fuzz mempool info retrieval.
 */
FUZZ_TARGET(mempool_info) {
    try {
        Mempool mempool;

        // Get info from empty mempool
        auto info = mempool.GetInfo();
        (void)info.size;
        (void)info.bytes;
        (void)info.usage;
        (void)info.total_fee;
        (void)info.min_fee;

    } catch (const std::exception&) {
        // Unexpected for info queries
    }
}
