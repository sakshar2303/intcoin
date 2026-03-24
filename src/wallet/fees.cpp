// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <wallet/fees.h>

#include <mempool/mempool.h>
#include <script/script.h>
#include <sync/ibd.h>
#include <wallet/coincontrol.h>

#include <algorithm>
#include <cmath>

namespace wallet {

// ============================================================================
// FeeReason String Conversion
// ============================================================================

const char* FeeReasonToString(FeeReason reason) {
    switch (reason) {
        case FeeReason::NONE:
            return "None";
        case FeeReason::HALF_ESTIMATE:
            return "Half estimate";
        case FeeReason::FULL_ESTIMATE:
            return "Full estimate";
        case FeeReason::DOUBLE_ESTIMATE:
            return "Double estimate";
        case FeeReason::CONSERVATIVE:
            return "Conservative";
        case FeeReason::MEMPOOL_MIN:
            return "Mempool min fee";
        case FeeReason::PAYTXFEE:
            return "User set paytxfee";
        case FeeReason::FALLBACK:
            return "Fallback fee";
        case FeeReason::REQUIRED:
            return "Required fee";
        default:
            return "Unknown";
    }
}

// ============================================================================
// DefaultFeeEstimation Implementation
// ============================================================================

CFeeRate DefaultFeeEstimation::estimateSmartFee(int conf_target, bool conservative,
                                                  FeeCalculation* calc) const {
    // Default implementation returns zero (no estimate available)
    // Real implementation would query mempool historical data
    if (calc) {
        calc->reason = FeeReason::FALLBACK;
        calc->desiredTarget = conf_target;
        calc->actualTarget = conf_target;
        calc->est.reliable = false;
        calc->est.error = "No fee estimation data available";
    }
    return CFeeRate(0);
}

CFeeRate DefaultFeeEstimation::mempoolMinFee() const {
    // Default to relay minimum
    return CFeeRate(MIN_RELAY_FEE_PER_KB);
}

CFeeRate DefaultFeeEstimation::relayMinFee() const {
    return CFeeRate(MIN_RELAY_FEE_PER_KB);
}

CFeeRate DefaultFeeEstimation::relayDustFee() const {
    // Use a reasonable dust fee rate
    // For INTcoin with large signatures, dust threshold should be higher
    return CFeeRate(MIN_RELAY_FEE_PER_KB * 3);
}

unsigned int DefaultFeeEstimation::estimateMaxBlocks() const {
    return MAX_FEE_ESTIMATION_BLOCKS;
}

// ============================================================================
// MempoolFeeEstimation Implementation
// ============================================================================

CFeeRate MempoolFeeEstimation::estimateSmartFee(int conf_target, bool conservative,
                                                  FeeCalculation* calc) const {
    if (!m_mempool) {
        if (calc) {
            calc->reason = FeeReason::FALLBACK;
            calc->desiredTarget = conf_target;
            calc->actualTarget = conf_target;
            calc->est.reliable = false;
            calc->est.error = "No mempool available";
        }
        return CFeeRate(0);
    }

    // Get estimate from mempool
    ::mempool::FeeEstimate estimate = m_mempool->EstimateSmartFee(conf_target, conservative);

    if (calc) {
        calc->desiredTarget = conf_target;
        calc->actualTarget = conf_target;
        calc->est.data_points = 0;  // Could be enhanced with histogram data
        calc->est.error = estimate.error;
    }

    if (!estimate.found || estimate.fee_rate <= 0) {
        if (calc) {
            calc->reason = FeeReason::FALLBACK;
            calc->est.reliable = false;
        }
        return CFeeRate(0);
    }

    // Convert from sat/vB to sat/kvB and create CFeeRate
    CAmount fee_per_kvb = static_cast<CAmount>(estimate.fee_rate * 1000);

    if (calc) {
        calc->reason = conservative ? FeeReason::CONSERVATIVE : FeeReason::FULL_ESTIMATE;
        calc->est.reliable = true;
    }

    // Apply conservative multiplier if requested (1.5x for safety margin)
    if (conservative) {
        fee_per_kvb = static_cast<CAmount>(fee_per_kvb * 1.5);
    }

    return CFeeRate(fee_per_kvb);
}

CFeeRate MempoolFeeEstimation::mempoolMinFee() const {
    if (!m_mempool) {
        return CFeeRate(MIN_RELAY_FEE_PER_KB);
    }

    // Get mempool statistics to find the minimum fee
    ::mempool::MempoolStats stats = m_mempool->GetStats();

    // Use the 10th percentile fee rate as the effective minimum
    // This accounts for the fact that very low fee txs might be evicted
    CAmount min_fee_per_kvb = static_cast<CAmount>(stats.percentile_10_fee_rate * 1000);

    // Ensure at least the relay minimum
    return CFeeRate(std::max(min_fee_per_kvb, MIN_RELAY_FEE_PER_KB));
}

CFeeRate MempoolFeeEstimation::relayMinFee() const {
    return CFeeRate(MIN_RELAY_FEE_PER_KB);
}

CFeeRate MempoolFeeEstimation::relayDustFee() const {
    // For INTcoin with large signatures, use higher dust fee
    return CFeeRate(MIN_RELAY_FEE_PER_KB * 3);
}

unsigned int MempoolFeeEstimation::estimateMaxBlocks() const {
    return MAX_FEE_ESTIMATION_BLOCKS;
}

// ============================================================================
// Fee Calculation Functions
// ============================================================================

CAmount GetRequiredFee(const WalletFeeSettings& settings,
                        const FeeEstimationInterface& chain,
                        unsigned int nTxBytes) {
    return GetRequiredFeeRate(settings, chain).GetFee(nTxBytes);
}

CFeeRate GetRequiredFeeRate(const WalletFeeSettings& settings,
                             const FeeEstimationInterface& chain) {
    return std::max(settings.m_min_fee, chain.relayMinFee());
}

CAmount GetMinimumFee(const WalletFeeSettings& settings,
                       const FeeEstimationInterface& chain,
                       unsigned int nTxBytes,
                       const CCoinControl& coin_control,
                       FeeCalculation* feeCalc) {
    return GetMinimumFeeRate(settings, chain, coin_control, feeCalc).GetFee(nTxBytes);
}

CFeeRate GetMinimumFeeRate(const WalletFeeSettings& settings,
                            const FeeEstimationInterface& chain,
                            const CCoinControl& coin_control,
                            FeeCalculation* feeCalc) {
    /*
     * User control of how to calculate fee uses the following parameter precedence:
     * 1. coin_control.m_feerate (explicit fee rate override)
     * 2. coin_control.m_confirm_target (confirmation target override)
     * 3. settings.m_pay_tx_fee (user-set paytxfee)
     * 4. settings.m_confirm_target (default confirmation target)
     * The first parameter that is set is used.
     */

    CFeeRate feerate_needed;

    // 1. Check for explicit fee rate override
    if (coin_control.m_feerate) {
        feerate_needed = *coin_control.m_feerate;
        if (feeCalc) {
            feeCalc->reason = FeeReason::PAYTXFEE;
            feeCalc->desiredTarget = 0;
            feeCalc->actualTarget = 0;
        }
        // Allow to override automatic min/max check if flag is set
        if (coin_control.fOverrideFeeRate) {
            return feerate_needed;
        }
    }
    // 2. Check for user-set paytxfee
    else if (settings.m_pay_tx_fee != CFeeRate(0)) {
        feerate_needed = settings.m_pay_tx_fee;
        if (feeCalc) {
            feeCalc->reason = FeeReason::PAYTXFEE;
            feeCalc->desiredTarget = 0;
            feeCalc->actualTarget = 0;
        }
    }
    // 3. Use smart fee estimation
    else {
        // Get confirmation target (coin_control override or wallet default)
        unsigned int target = coin_control.m_confirm_target.value_or(settings.m_confirm_target);

        // Determine if we should use conservative estimation
        // By default, conservative iff we are NOT signaling opt-in-RBF
        bool conservative_estimate = !coin_control.m_signal_bip125_rbf.value_or(settings.m_signal_rbf);

        // Allow coin control to override estimation mode
        if (coin_control.m_fee_mode == FeeEstimateMode::CONSERVATIVE) {
            conservative_estimate = true;
        } else if (coin_control.m_fee_mode == FeeEstimateMode::ECONOMICAL) {
            conservative_estimate = false;
        }

        // Get the smart fee estimate
        FeeCalculation temp_calc;
        feerate_needed = chain.estimateSmartFee(
            static_cast<int>(target),
            conservative_estimate,
            feeCalc ? feeCalc : &temp_calc
        );

        if (feeCalc) {
            feeCalc->desiredTarget = static_cast<int>(target);
            feeCalc->actualTarget = static_cast<int>(target);
        }

        // If smart fee estimation fails (returns 0), use fallback fee
        if (feerate_needed == CFeeRate(0)) {
            feerate_needed = settings.m_fallback_fee;
            if (feeCalc) {
                feeCalc->reason = FeeReason::FALLBACK;
            }

            // If fallback fee is also disabled (0), return 0 to signal failure
            if (settings.m_fallback_fee == CFeeRate(0)) {
                return feerate_needed;
            }
        }

        // Obey mempool min fee when using smart fee estimation
        CFeeRate min_mempool_feerate = chain.mempoolMinFee();
        if (feerate_needed < min_mempool_feerate) {
            feerate_needed = min_mempool_feerate;
            if (feeCalc) {
                feeCalc->reason = FeeReason::MEMPOOL_MIN;
            }
        }
    }

    // Prevent user from paying a fee below the required fee rate
    CFeeRate required_feerate = GetRequiredFeeRate(settings, chain);
    if (required_feerate > feerate_needed) {
        feerate_needed = required_feerate;
        if (feeCalc) {
            feeCalc->reason = FeeReason::REQUIRED;
        }
    }

    return feerate_needed;
}

CFeeRate GetDiscardRate(const WalletFeeSettings& settings,
                         const FeeEstimationInterface& chain) {
    // Get the highest confirmation target estimate (most economical)
    unsigned int highest_target = chain.estimateMaxBlocks();
    CFeeRate discard_rate = chain.estimateSmartFee(
        static_cast<int>(highest_target),
        /*conservative=*/false
    );

    // Don't let discard_rate be greater than the wallet's configured discard rate
    // if we got a valid fee estimate
    if (discard_rate == CFeeRate(0)) {
        discard_rate = settings.m_discard_rate;
    } else {
        discard_rate = std::min(discard_rate, settings.m_discard_rate);
    }

    // Discard rate must be at least dust relay fee rate
    discard_rate = std::max(discard_rate, chain.relayDustFee());

    return discard_rate;
}

bool ExceedsMaxTxFee(const WalletFeeSettings& settings, CAmount fee) {
    return fee > settings.m_max_tx_fee;
}

bool ShouldWarnAboutFee(const WalletFeeSettings& settings, CAmount fee) {
    return fee > settings.m_warn_fee;
}

// ============================================================================
// Dust Calculation
// ============================================================================

CAmount GetDustThreshold(const CTxOut& txout, const CFeeRate& dust_relay_fee) {
    // "Dust" is defined in terms of the cost to spend an output.
    // If spending the output costs more than the output itself,
    // it's economically irrational to spend it, hence "dust."

    // For INTcoin with Dilithium5 signatures:
    // Input overhead:
    //   - 32 bytes: previous txid
    //   - 4 bytes: output index (vout)
    //   - 4 bytes: sequence number
    //   - 4 bytes: scriptsig length (varint)
    //   - 4627 bytes: signature
    //   - 2592 bytes: pubkey
    // Total: 32 + 4 + 4 + 4 + 4627 + 2592 = 7263 bytes
    //
    // Adding a small buffer for script overhead:
    static constexpr size_t INPUT_SPEND_SIZE = 7300;

    // The output itself also has some size (value + scriptPubKey)
    // but we ignore it for dust threshold calculation since
    // the output already exists.

    // Calculate the minimum value needed to not be dust:
    // value >= cost_to_spend = fee_rate * INPUT_SPEND_SIZE / 1000
    // We use 3x the cost as the threshold to ensure outputs are
    // economically viable even if fee rates increase.
    CAmount nSize = static_cast<CAmount>(INPUT_SPEND_SIZE);
    CAmount nFee = dust_relay_fee.GetFee(static_cast<uint32_t>(nSize));

    // Use 3x multiplier for dust threshold (common convention)
    return 3 * nFee;
}

bool IsDust(const CTxOut& txout, const CFeeRate& dust_relay_fee) {
    // OP_RETURN outputs and other unspendable outputs are not dust
    CScript script(txout.scriptPubKey.begin(), txout.scriptPubKey.end());
    if (script.IsUnspendable()) {
        return false;
    }

    return txout.nValue < GetDustThreshold(txout, dust_relay_fee);
}

// ============================================================================
// IBD-Aware Fee Estimation
// ============================================================================

bool IsCurrentForFeeEstimation() {
    // Fee estimation is unreliable during IBD - tip may be old/behind
    // and mempool contents may not reflect current network state
    if (blocksync::IsInitialBlockDownload()) {
        return false;
    }

    // Additional checks could be added here:
    // - Check tip age (e.g., tip should be within 1 hour)
    // - Check mempool size (empty mempool = no data)
    // For now, IBD check is sufficient

    return true;
}

} // namespace wallet
