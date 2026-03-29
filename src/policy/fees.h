// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_POLICY_FEES_H
#define INTCOIN_POLICY_FEES_H

#include <consensus/amount.h>
#include <policy/feerate.h>
#include <primitives/uint256.h>

#include <array>
#include <filesystem>
#include <map>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace policy {

/** Fee estimation modes */
enum class FeeEstimateMode {
    UNSET,         //!< Use default (economical below threshold, conservative above)
    ECONOMICAL,    //!< Minimize fee, accept longer wait if fees are dropping
    CONSERVATIVE,  //!< Overpay to reduce risk of confirmation delay
};

/** Information about a transaction for fee estimation */
struct TxFeeInfo {
    uint256 hash;
    double feeRate;        //!< int/vB
    int64_t entryHeight;   //!< Height when entered mempool
};

/** Summary of a fee rate bucket for RPC display */
struct EstimatorBucket {
    double start;          //!< Lower bound fee rate (int/vB)
    double end;            //!< Upper bound fee rate (int/vB)
    double withinTarget;   //!< Percentage confirmed within target
    double totalConfirmed; //!< Count of confirmed txs in this bucket
    double inMempool;      //!< Txs currently in mempool at this fee rate
    double leftMempool;    //!< Txs that left mempool without confirming
};

/** Result of a smart fee estimation */
struct FeeEstimateResult {
    CFeeRate feeRate;             //!< Estimated fee rate
    int confirmedBlocks;          //!< Actual target used (may differ from requested)
    std::vector<std::string> errors;  //!< Warnings or errors during estimation
};

/**
 * Track confirmation statistics for a single fee rate bucket across
 * a range of confirmation targets.
 *
 * Each bucket accumulates weighted counts of:
 * - transactions confirmed within N blocks
 * - transactions still unconfirmed (in mempool)
 * - transactions that left mempool without confirming
 *
 * Counts decay exponentially so recent data is weighted more heavily.
 */
class TxConfirmStats {
public:
    /**
     * @param buckets     Sorted fee rate bucket boundaries
     * @param maxPeriods  Maximum confirmation periods to track
     * @param decay       Exponential decay per block (e.g. 0.998)
     */
    void Initialize(const std::vector<double>& buckets, unsigned int maxPeriods, double decay);

    /** Clear all tracked data */
    void ClearCurrent(unsigned int blockHeight);

    /** Record a confirmed transaction */
    void Record(int periodsToConfirm, double feeRate);

    /** Update decayed counters for a new block */
    void UpdateMovingAverages();

    /**
     * Estimate the minimum fee rate needed to achieve the given
     * confirmation target with the required success threshold.
     *
     * @param confTarget   Desired confirmation in number of periods
     * @param sufficientTxs Minimum sample size to trust the estimate
     * @param successBreakPoint Required success fraction (e.g. 0.85)
     * @param nBlockHeight Current block height
     * @param bucket       Optional output: bucket details
     * @return fee rate estimate, or -1 if insufficient data
     */
    double EstimateMedianVal(int confTarget, double sufficientTxs,
                             double successBreakPoint, unsigned int nBlockHeight,
                             EstimatorBucket* bucket = nullptr) const;

    /** Track a new unconfirmed transaction entering the mempool */
    unsigned int NewTx(unsigned int blockHeight, double feeRate);

    /** Remove an unconfirmed transaction that left mempool without confirming */
    void RemoveTx(unsigned int entryHeight, unsigned int bestHeight,
                  unsigned int bucketIndex, bool inBlock);

    /** Get the total number of tracked data points */
    size_t GetTotalTracked() const;

    /** Serialization */
    template<typename Stream>
    void Serialize(Stream& s) const;

    template<typename Stream>
    void Unserialize(Stream& s);

private:
    double m_decay{0.998};

    /** Fee rate bucket boundaries (sorted ascending) */
    std::vector<double> m_buckets;

    /**
     * m_confAvg[p][b] = decayed count of txs confirmed in period p at bucket b.
     * Period 0 means confirmed within 1 period, etc.
     */
    std::vector<std::vector<double>> m_confAvg;

    /** m_txCtAvg[b] = decayed count of all txs that entered at bucket b */
    std::vector<double> m_txCtAvg;

    /** m_failAvg[p][b] = decayed count of txs that left mempool unconfirmed
     *  after waiting p periods at bucket b */
    std::vector<std::vector<double>> m_failAvg;

    /** Decayed count of txs currently unconfirmed in each bucket */
    std::vector<double> m_unconfTxs;

    /** Track old unconfirmed txs: m_oldUnconfTxs[b] = count still unconfirmed
     *  that entered before the current tracking window */
    std::vector<double> m_oldUnconfTxs;

    unsigned int m_maxPeriods{0};

    /** Map from fee rate to bucket index */
    unsigned int BucketIndex(double feeRate) const;
};

/**
 * Multi-horizon block policy fee estimator.
 *
 * Tracks confirmation latency across three time horizons:
 * - Short:  12-block scale, fast decay (0.962), for 1-12 block targets
 * - Medium: 48-block scale, medium decay (0.9952), for 13-48 block targets
 * - Long:   1008-block scale, slow decay (0.99931), for 49-1008 block targets
 *
 * Uses logarithmic fee rate buckets from ~1 sat/vB to ~10000 sat/vB.
 * Thread-safe: all public methods lock an internal mutex.
 *
 * Persists estimation data to fee_estimates.dat.
 */
class CBlockPolicyEstimator {
public:
    CBlockPolicyEstimator();
    ~CBlockPolicyEstimator();

    /** Process a block: decay statistics and record confirmations */
    void processBlock(unsigned int blockHeight, std::vector<TxFeeInfo>& entries);

    /** Process a single confirmed transaction (called from processBlock) */
    void processBlockTx(unsigned int blockHeight, const TxFeeInfo& entry);

    /** A transaction entered the mempool */
    void processTransaction(const TxFeeInfo& entry, bool validFeeEstimate);

    /** A transaction left the mempool without being confirmed */
    void removeTx(uint256 hash, bool inBlock);

    /**
     * Estimate the fee rate needed for confirmation within confTarget blocks.
     *
     * @param confTarget  Desired confirmation target (1-1008)
     * @param mode        CONSERVATIVE, ECONOMICAL, or UNSET
     * @return Estimation result with fee rate and any warnings
     */
    FeeEstimateResult estimateSmartFee(int confTarget, FeeEstimateMode mode) const;

    /** Estimate raw fee rate for a specific horizon (no smart fallback) */
    CFeeRate estimateRawFee(int confTarget, double successThreshold,
                           EstimatorBucket* result = nullptr) const;

    /** Write estimation data to disk */
    bool Write(const std::filesystem::path& path) const;

    /** Read estimation data from disk */
    bool Read(const std::filesystem::path& path);

    /** Flush unconfirmed tx data (called on reorg) */
    void FlushUnconfirmed();

    /** Get the highest confirmation target we can estimate for */
    unsigned int HighestTargetTracked() const;

    /** Get the number of tracked transactions */
    size_t GetTrackedTxCount() const;

    /** Get recommended file path for fee estimates */
    static std::filesystem::path GetDefaultPath(const std::filesystem::path& datadir);

private:
    /** Fee rate bucket boundaries */
    std::vector<double> m_buckets;

    /** Map from fee rate to bucket index */
    unsigned int BucketIndex(double feeRate) const;

    /** Internal estimation on a specific stats horizon */
    double estimateCombinedFee(unsigned int confTarget, double successThreshold,
                               bool checkShorterHorizon,
                               EstimatorBucket* bucket) const;

    /** Median estimation at specific target */
    double estimateConservativeFee(unsigned int confTarget,
                                   EstimatorBucket* bucket) const;

    mutable std::mutex m_cs;

    unsigned int m_nBestSeenHeight{0};
    unsigned int m_firstRecordedHeight{0};

    /** Map from txid to (bucket_index, block_height) for unconfirmed txs */
    struct TxStatsInfo {
        unsigned int bucketIndex;
        unsigned int blockHeight;
    };

    struct Uint256Hasher {
        size_t operator()(const uint256& hash) const {
            return *reinterpret_cast<const size_t*>(hash.begin());
        }
    };
    std::unordered_map<uint256, TxStatsInfo, Uint256Hasher> m_mapMemPoolTxs;

    /** Three tracking horizons */
    TxConfirmStats m_shortStats;   //!< 12-block horizon, fast decay
    TxConfirmStats m_medStats;     //!< 48-block horizon, medium decay
    TxConfirmStats m_longStats;    //!< 1008-block horizon, slow decay

    /** Horizon parameters */
    static constexpr unsigned int SHORT_BLOCK_PERIODS = 12;
    static constexpr unsigned int MED_BLOCK_PERIODS = 48;
    static constexpr unsigned int LONG_BLOCK_PERIODS = 1008;

    static constexpr double SHORT_DECAY = 0.962;
    static constexpr double MED_DECAY = 0.9952;
    static constexpr double LONG_DECAY = 0.99931;

    /** Minimum number of transactions in a bucket to use it for estimation */
    static constexpr double SUFFICIENT_FEETXS = 0.1;
    static constexpr double SUFFICIENT_TXS_SHORT = 0.5;

    /** Required success rate for fee estimation */
    static constexpr double SUCCESS_PCT = 0.85;
    static constexpr double UNLIKELY_PCT = 0.5;

    /** Scale factor: how many blocks per period for each horizon */
    static constexpr unsigned int SHORT_SCALE = 1;
    static constexpr unsigned int MED_SCALE = 2;
    static constexpr unsigned int LONG_SCALE = 24;

    /** File format version */
    static constexpr uint32_t FEE_ESTIMATE_FILE_MAGIC = 0x46454553;  // "FEES"
    static constexpr uint32_t FEE_ESTIMATE_FILE_VERSION = 1;

    /** Count of blocks since estimation started */
    unsigned int m_trackedTxs{0};
    unsigned int m_untrackedTxs{0};
};

/**
 * Parse a fee estimation mode string.
 *
 * @param mode_string  "conservative", "economical", or "unset" (case-insensitive)
 * @param fee_estimate_mode  Output mode
 * @return true if parsed successfully
 */
bool FeeModeFromString(const std::string& mode_string, FeeEstimateMode& fee_estimate_mode);

/** Convert FeeEstimateMode to string */
std::string StringFromFeeEstimateMode(FeeEstimateMode mode);

} // namespace policy

#endif // INTCOIN_POLICY_FEES_H
