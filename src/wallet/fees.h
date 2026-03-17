// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_WALLET_FEES_H
#define INTCOIN_WALLET_FEES_H

#include <consensus/amount.h>
#include <policy/feerate.h>
#include <primitives/transaction.h>

#include <optional>
#include <string>

namespace wallet {

// Forward declarations
class CCoinControl;
enum class FeeEstimateMode;

// ============================================================================
// Fee Reason
// ============================================================================

/**
 * Reason for the selected fee rate.
 *
 * Indicates why a particular fee rate was chosen, useful for
 * debugging and user feedback.
 */
enum class FeeReason {
    /**
     * No specific reason (default).
     */
    NONE,

    /**
     * Half estimate - used when fee estimation has limited data.
     */
    HALF_ESTIMATE,

    /**
     * Full estimate - fee estimation had sufficient data.
     */
    FULL_ESTIMATE,

    /**
     * Double estimate - using double the normal estimate (conservative).
     */
    DOUBLE_ESTIMATE,

    /**
     * Conservative mode was explicitly requested.
     */
    CONSERVATIVE,

    /**
     * Mempool minimum fee rate was used.
     *
     * The mempool rejected transactions below this rate, so we
     * had to use this as the minimum.
     */
    MEMPOOL_MIN,

    /**
     * Paytxfee (user-specified fee) was used.
     *
     * User set a specific fee rate via configuration or API.
     */
    PAYTXFEE,

    /**
     * Fallback fee was used.
     *
     * Fee estimation failed or returned zero, so we fell back
     * to the configured fallback fee rate.
     */
    FALLBACK,

    /**
     * Required minimum fee rate was used.
     *
     * The computed fee was below the required minimum, so we
     * used the required rate instead.
     */
    REQUIRED,
};

/**
 * Convert FeeReason to human-readable string.
 */
const char* FeeReasonToString(FeeReason reason);

// Output operator for FeeReason (needed for Boost.Test comparisons)
inline std::ostream& operator<<(std::ostream& os, FeeReason reason) {
    return os << FeeReasonToString(reason);
}

// ============================================================================
// Fee Estimation Result
// ============================================================================

/**
 * Details about the fee estimation process.
 *
 * Contains information about the estimation target, data quality,
 * and any adjustments made.
 */
struct FeeEstimation {
    /**
     * Decay factor used in estimation.
     * Higher values weight recent data more heavily.
     */
    double decay{0.0};

    /**
     * Scale factor applied to the estimate.
     */
    double scale{1.0};

    /**
     * Number of data points used for estimation.
     */
    size_t data_points{0};

    /**
     * Percentage of transactions that confirmed within target.
     */
    double pass_percentage{0.0};

    /**
     * Average confirmation time in blocks.
     */
    double avg_confirm_blocks{0.0};

    /**
     * Whether the estimate should be considered reliable.
     */
    bool reliable{false};

    /**
     * Error message if estimation failed.
     */
    std::string error;
};

/**
 * Complete fee calculation result.
 *
 * Contains all information about how a fee was calculated,
 * including the estimation details and the reason for the
 * final fee rate selection.
 */
struct FeeCalculation {
    /**
     * Detailed estimation information.
     */
    FeeEstimation est;

    /**
     * Why this fee rate was selected.
     */
    FeeReason reason{FeeReason::NONE};

    /**
     * Desired confirmation target (blocks).
     */
    int desiredTarget{0};

    /**
     * Actual target used (may differ if adjusted).
     */
    int actualTarget{0};
};

// ============================================================================
// Wallet Fee Settings
// ============================================================================

/**
 * Wallet fee configuration.
 *
 * Contains all fee-related settings for a wallet. These can be
 * set via configuration file, command line, or RPC.
 */
struct WalletFeeSettings {
    /**
     * Minimum fee rate the wallet will pay.
     * Default: 1000 sat/kvB (0.1 INT/kvB)
     */
    CFeeRate m_min_fee{DEFAULT_FEE_PER_KB};

    /**
     * Fallback fee rate when estimation fails.
     * Set to 0 to disable fallback (fail instead).
     * Default: 1000 sat/kvB
     */
    CFeeRate m_fallback_fee{DEFAULT_FEE_PER_KB};

    /**
     * Maximum fee rate for discarding change.
     * Change outputs below this rate * size are dropped.
     * Default: 10000 sat/kvB (1 INT/kvB)
     */
    CFeeRate m_discard_rate{10000};

    /**
     * User-specified transaction fee rate (-paytxfee).
     * If non-zero, use this rate instead of estimation.
     * Default: 0 (use estimation)
     */
    CFeeRate m_pay_tx_fee{0};

    /**
     * Default confirmation target in blocks.
     * Default: 6 blocks
     */
    unsigned int m_confirm_target{6};

    /**
     * Whether to signal RBF by default.
     * Default: true
     */
    bool m_signal_rbf{true};

    /**
     * Maximum transaction fee to ever pay.
     * Default: 1 INT (10000 base units)
     */
    CAmount m_max_tx_fee{COIN};

    /**
     * Warn if fee exceeds this amount.
     * Default: 0.1 INT (1000 base units)
     */
    CAmount m_warn_fee{1000};
};

// ============================================================================
// Fee Estimation Interface
// ============================================================================

/**
 * Interface for accessing chain state for fee calculation.
 *
 * This abstraction allows the wallet fee functions to access
 * mempool and chain data without direct dependencies.
 */
class FeeEstimationInterface {
public:
    virtual ~FeeEstimationInterface() = default;

    /**
     * Estimate smart fee for a given confirmation target.
     *
     * @param conf_target Desired confirmation target in blocks
     * @param conservative Use conservative (higher) estimate
     * @param calc Output fee calculation details (optional)
     * @return Estimated fee rate, or CFeeRate(0) if estimation failed
     */
    virtual CFeeRate estimateSmartFee(int conf_target, bool conservative,
                                       FeeCalculation* calc = nullptr) const = 0;

    /**
     * Get the current mempool minimum fee rate.
     *
     * @return Minimum fee rate to enter the mempool
     */
    virtual CFeeRate mempoolMinFee() const = 0;

    /**
     * Get the relay minimum fee rate.
     *
     * @return Minimum fee rate for transaction relay
     */
    virtual CFeeRate relayMinFee() const = 0;

    /**
     * Get the dust relay fee rate.
     *
     * Outputs smaller than dustRelayFee * output_size are considered dust.
     *
     * @return Dust relay fee rate
     */
    virtual CFeeRate relayDustFee() const = 0;

    /**
     * Get the maximum number of blocks for fee estimation.
     *
     * @return Maximum estimation target
     */
    virtual unsigned int estimateMaxBlocks() const = 0;
};

/**
 * Default fee estimation interface using INTcoin defaults.
 *
 * Provides sensible defaults when no mempool/chain data is available.
 */
class DefaultFeeEstimation : public FeeEstimationInterface {
public:
    CFeeRate estimateSmartFee(int conf_target, bool conservative,
                               FeeCalculation* calc = nullptr) const override;
    CFeeRate mempoolMinFee() const override;
    CFeeRate relayMinFee() const override;
    CFeeRate relayDustFee() const override;
    unsigned int estimateMaxBlocks() const override;
};

} // namespace wallet

// Forward declaration in global scope
namespace mempool { class Mempool; }

namespace wallet {

/**
 * Mempool-backed fee estimation.
 *
 * Uses actual mempool data and confirmation history to provide
 * accurate fee estimates. This is the production implementation
 * that should be used when a mempool is available.
 */
class MempoolFeeEstimation : public FeeEstimationInterface {
public:
    explicit MempoolFeeEstimation(const ::mempool::Mempool* mempool)
        : m_mempool(mempool) {}

    CFeeRate estimateSmartFee(int conf_target, bool conservative,
                               FeeCalculation* calc = nullptr) const override;
    CFeeRate mempoolMinFee() const override;
    CFeeRate relayMinFee() const override;
    CFeeRate relayDustFee() const override;
    unsigned int estimateMaxBlocks() const override;

private:
    const ::mempool::Mempool* m_mempool;
};

// ============================================================================
// Fee Calculation Functions
// ============================================================================

/**
 * Return the minimum required absolute fee for a given transaction size.
 *
 * Based on the required fee rate (relay minimum and wallet minimum).
 *
 * @param settings Wallet fee settings
 * @param chain Chain/mempool interface for fee data
 * @param nTxBytes Transaction size in virtual bytes
 * @return Minimum required fee in base units
 */
CAmount GetRequiredFee(const WalletFeeSettings& settings,
                        const FeeEstimationInterface& chain,
                        unsigned int nTxBytes);

/**
 * Return the minimum required fee rate.
 *
 * Takes the maximum of relay minimum fee and wallet minimum fee.
 *
 * @param settings Wallet fee settings
 * @param chain Chain/mempool interface for fee data
 * @return Minimum required fee rate
 */
CFeeRate GetRequiredFeeRate(const WalletFeeSettings& settings,
                             const FeeEstimationInterface& chain);

/**
 * Estimate the minimum fee considering user parameters and required fee.
 *
 * This is the main fee calculation function. It considers:
 * 1. User-specified fee rate (coin_control.m_feerate)
 * 2. User-specified confirmation target
 * 3. Wallet default settings
 * 4. Chain state (mempool min fee, relay fee)
 *
 * @param settings Wallet fee settings
 * @param chain Chain/mempool interface for fee data
 * @param nTxBytes Transaction size in virtual bytes
 * @param coin_control User overrides for fee calculation
 * @param feeCalc Output: details about the fee calculation
 * @return Estimated fee in base units
 */
CAmount GetMinimumFee(const WalletFeeSettings& settings,
                       const FeeEstimationInterface& chain,
                       unsigned int nTxBytes,
                       const CCoinControl& coin_control,
                       FeeCalculation* feeCalc = nullptr);

/**
 * Estimate the minimum fee rate considering user parameters.
 *
 * Similar to GetMinimumFee but returns a rate instead of absolute fee.
 *
 * @param settings Wallet fee settings
 * @param chain Chain/mempool interface for fee data
 * @param coin_control User overrides for fee calculation
 * @param feeCalc Output: details about the fee calculation
 * @return Estimated fee rate
 */
CFeeRate GetMinimumFeeRate(const WalletFeeSettings& settings,
                            const FeeEstimationInterface& chain,
                            const CCoinControl& coin_control,
                            FeeCalculation* feeCalc = nullptr);

/**
 * Return the maximum fee rate for discarding change.
 *
 * Change outputs with fee higher than this rate * their size are
 * economically wasteful and should be discarded (added to fees).
 *
 * @param settings Wallet fee settings
 * @param chain Chain/mempool interface for fee data
 * @return Maximum discard fee rate
 */
CFeeRate GetDiscardRate(const WalletFeeSettings& settings,
                         const FeeEstimationInterface& chain);

/**
 * Check if a transaction fee exceeds the maximum allowed.
 *
 * @param settings Wallet fee settings
 * @param fee Transaction fee to check
 * @return true if fee exceeds maximum
 */
bool ExceedsMaxTxFee(const WalletFeeSettings& settings, CAmount fee);

/**
 * Check if a transaction fee should trigger a warning.
 *
 * @param settings Wallet fee settings
 * @param fee Transaction fee to check
 * @return true if fee should warn user
 */
bool ShouldWarnAboutFee(const WalletFeeSettings& settings, CAmount fee);

// ============================================================================
// Dust Calculation
// ============================================================================

/**
 * Minimum output value threshold.
 *
 * Default dust threshold in base units.
 */
static constexpr CAmount DEFAULT_DUST_THRESHOLD = DUST_THRESHOLD;

/**
 * Calculate the dust threshold for an output.
 *
 * An output is considered dust if its value is less than the cost
 * to spend it (at the given fee rate). For INTcoin with Dilithium5,
 * the cost includes:
 * - Input overhead: 32 (txid) + 4 (vout) + 4 (sequence) + 4 (scriptsig len) = 44 bytes
 * - Signature: 4627 bytes
 * - Pubkey: 2592 bytes
 * Total spend cost: ~7263 bytes
 *
 * @param txout Output to check
 * @param dust_relay_fee Dust relay fee rate
 * @return Dust threshold for this output type
 */
CAmount GetDustThreshold(const CTxOut& txout, const CFeeRate& dust_relay_fee);

/**
 * Check if an output is dust.
 *
 * @param txout Output to check
 * @param dust_relay_fee Dust relay fee rate
 * @return true if output is dust
 */
bool IsDust(const CTxOut& txout, const CFeeRate& dust_relay_fee);

// ============================================================================
// Constants
// ============================================================================

/**
 * Maximum confirmation target for fee estimation (1 week of blocks).
 * At 5 minute blocks: 7 * 24 * 60 / 5 = 2016 blocks
 */
static constexpr unsigned int MAX_FEE_ESTIMATION_BLOCKS = 1008;

/**
 * Default discard fee rate (1 INT/kvB).
 * Change outputs costing more than this to spend are dropped.
 */
static constexpr CAmount DEFAULT_DISCARD_FEE = 10000;

/**
 * Default maximum transaction fee (1 INT).
 */
static constexpr CAmount DEFAULT_MAX_TX_FEE = COIN;

/**
 * Default fee warning threshold (0.1 INT).
 */
static constexpr CAmount DEFAULT_WARN_FEE = 1000;

// ============================================================================
// IBD-Aware Fee Estimation
// ============================================================================

/**
 * Check if we're in a state suitable for fee estimation.
 *
 * During Initial Block Download (IBD), fee estimation is unreliable because:
 * - The mempool may contain stale transactions
 * - We may not have accurate confirmation history
 * - Chain tip may be far behind current network state
 *
 * Fee estimation should only be trusted when:
 * 1. We're not in IBD
 * 2. The chain tip is reasonably recent
 *
 * @return true if fee estimation data can be trusted
 */
bool IsCurrentForFeeEstimation();

} // namespace wallet

#endif // INTCOIN_WALLET_FEES_H
