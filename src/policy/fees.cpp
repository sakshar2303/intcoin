// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <policy/fees.h>

#include <consensus/amount.h>
#include <util/logging.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <limits>
#include <numeric>

namespace policy {

// ============================================================================
// Fee rate bucket setup
// ============================================================================

/** Build logarithmically-spaced fee rate bucket boundaries.
 *  Covers 1 sat/vB to 10000 sat/vB in ~40 steps.
 */
static std::vector<double> MakeBuckets()
{
    std::vector<double> buckets;
    double bucketBound = 1.0;

    // ~1.05x growth per step gives ~40 buckets from 1 to ~10000
    while (bucketBound <= 10000.0) {
        buckets.push_back(bucketBound);
        // Grow by ~5% each step, minimum 0.05 to keep low-end granularity
        double step = std::max(0.05, bucketBound * 0.05);
        bucketBound += step;
    }
    // Final sentinel bucket
    buckets.push_back(std::numeric_limits<double>::infinity());

    return buckets;
}

// ============================================================================
// TxConfirmStats
// ============================================================================

void TxConfirmStats::Initialize(const std::vector<double>& buckets,
                                unsigned int maxPeriods, double decay)
{
    m_buckets = buckets;
    m_maxPeriods = maxPeriods;
    m_decay = decay;

    size_t numBuckets = m_buckets.size();

    m_confAvg.assign(maxPeriods, std::vector<double>(numBuckets, 0.0));
    m_txCtAvg.assign(numBuckets, 0.0);
    m_failAvg.assign(maxPeriods, std::vector<double>(numBuckets, 0.0));
    m_unconfTxs.assign(numBuckets, 0.0);
    m_oldUnconfTxs.assign(numBuckets, 0.0);
}

void TxConfirmStats::ClearCurrent(unsigned int /*blockHeight*/)
{
    for (auto& v : m_unconfTxs) v = 0.0;
    for (auto& v : m_oldUnconfTxs) v = 0.0;
}

unsigned int TxConfirmStats::BucketIndex(double feeRate) const
{
    // Binary search for the bucket containing feeRate
    auto it = std::lower_bound(m_buckets.begin(), m_buckets.end(), feeRate);
    if (it == m_buckets.end()) {
        return static_cast<unsigned int>(m_buckets.size() - 1);
    }
    unsigned int idx = static_cast<unsigned int>(std::distance(m_buckets.begin(), it));
    // If feeRate < first bucket, use bucket 0
    return idx;
}

void TxConfirmStats::Record(int periodsToConfirm, double feeRate)
{
    if (periodsToConfirm < 1) return;

    unsigned int bucketIdx = BucketIndex(feeRate);
    unsigned int period = static_cast<unsigned int>(periodsToConfirm - 1);

    // Record in the confirmed bucket for the period it took
    for (unsigned int p = period; p < m_maxPeriods; ++p) {
        m_confAvg[p][bucketIdx] += 1.0;
    }
    m_txCtAvg[bucketIdx] += 1.0;
}

void TxConfirmStats::UpdateMovingAverages()
{
    // Apply exponential decay to all counters
    for (unsigned int p = 0; p < m_maxPeriods; ++p) {
        for (size_t b = 0; b < m_buckets.size(); ++b) {
            m_confAvg[p][b] *= m_decay;
            m_failAvg[p][b] *= m_decay;
        }
    }
    for (size_t b = 0; b < m_buckets.size(); ++b) {
        m_txCtAvg[b] *= m_decay;
    }
}

double TxConfirmStats::EstimateMedianVal(int confTarget, double sufficientTxs,
                                          double successBreakPoint,
                                          unsigned int /*nBlockHeight*/,
                                          EstimatorBucket* bucket) const
{
    if (confTarget < 1 || static_cast<unsigned int>(confTarget) > m_maxPeriods) {
        return -1.0;
    }

    unsigned int period = static_cast<unsigned int>(confTarget - 1);

    // Walk fee rate buckets from highest to lowest, find the lowest
    // bucket with a sufficient confirmation success rate.
    double bestNearBucket = -1.0;
    double bestFarBucket = -1.0;
    double totalConfirmed = 0.0;
    double totalFailed = 0.0;
    double totalExtra = 0.0;
    bool foundAnswer = false;

    // Accumulate from highest bucket downward
    double curNearBucket = -1.0;
    double curFarBucket = -1.0;
    double confirmed = 0.0;
    double failed = 0.0;
    double extra = 0.0;

    for (int b = static_cast<int>(m_buckets.size()) - 1; b >= 0; --b) {
        confirmed += m_confAvg[period][b];
        failed += m_failAvg[period][b];
        extra += m_unconfTxs[b] + m_oldUnconfTxs[b];

        double total = confirmed + failed + extra;
        if (total >= sufficientTxs) {
            double successRate = confirmed / total;
            if (successRate >= successBreakPoint) {
                curNearBucket = m_buckets[b];
                curFarBucket = (b + 1 < static_cast<int>(m_buckets.size()))
                    ? m_buckets[b + 1] : m_buckets[b];

                bestNearBucket = curNearBucket;
                bestFarBucket = curFarBucket;
                totalConfirmed = confirmed;
                totalFailed = failed;
                totalExtra = extra;
                foundAnswer = true;
                break;
            }
        }
    }

    if (bucket) {
        bucket->start = bestNearBucket;
        bucket->end = bestFarBucket;
        bucket->withinTarget = (totalConfirmed + totalFailed + totalExtra > 0)
            ? totalConfirmed / (totalConfirmed + totalFailed + totalExtra) : 0.0;
        bucket->totalConfirmed = totalConfirmed;
        bucket->inMempool = totalExtra;
        bucket->leftMempool = totalFailed;
    }

    if (foundAnswer) {
        // Return the lower bound of the bucket
        return bestNearBucket;
    }
    return -1.0;
}

unsigned int TxConfirmStats::NewTx(unsigned int /*blockHeight*/, double feeRate)
{
    unsigned int bucketIdx = BucketIndex(feeRate);
    m_unconfTxs[bucketIdx] += 1.0;
    return bucketIdx;
}

void TxConfirmStats::RemoveTx(unsigned int entryHeight, unsigned int bestHeight,
                               unsigned int bucketIndex, bool inBlock)
{
    if (bucketIndex >= m_buckets.size()) return;

    // If the tx was confirmed, the Record() call has already counted it.
    // If it left the mempool unconfirmed, count it as a failure.
    if (!inBlock) {
        unsigned int periodsWaited = bestHeight >= entryHeight
            ? bestHeight - entryHeight : 0;
        if (periodsWaited > 0) {
            unsigned int period = std::min(periodsWaited - 1, m_maxPeriods - 1);
            m_failAvg[period][bucketIndex] += 1.0;
        }
    }

    // Remove from unconfirmed tracking
    if (m_unconfTxs[bucketIndex] > 0) {
        m_unconfTxs[bucketIndex] -= 1.0;
    }
}

size_t TxConfirmStats::GetTotalTracked() const
{
    double total = 0.0;
    for (const auto& v : m_txCtAvg) {
        total += v;
    }
    return static_cast<size_t>(total);
}

template<typename Stream>
void TxConfirmStats::Serialize(Stream& s) const
{
    // Write decay, buckets, periods, then all arrays
    uint32_t nBuckets = static_cast<uint32_t>(m_buckets.size());
    uint32_t nPeriods = m_maxPeriods;

    s.write(reinterpret_cast<const char*>(&m_decay), sizeof(m_decay));
    s.write(reinterpret_cast<const char*>(&nBuckets), sizeof(nBuckets));
    for (const auto& b : m_buckets) {
        s.write(reinterpret_cast<const char*>(&b), sizeof(b));
    }
    s.write(reinterpret_cast<const char*>(&nPeriods), sizeof(nPeriods));

    // confAvg
    for (unsigned int p = 0; p < nPeriods; ++p) {
        for (unsigned int b = 0; b < nBuckets; ++b) {
            s.write(reinterpret_cast<const char*>(&m_confAvg[p][b]), sizeof(double));
        }
    }

    // txCtAvg
    for (unsigned int b = 0; b < nBuckets; ++b) {
        s.write(reinterpret_cast<const char*>(&m_txCtAvg[b]), sizeof(double));
    }

    // failAvg
    for (unsigned int p = 0; p < nPeriods; ++p) {
        for (unsigned int b = 0; b < nBuckets; ++b) {
            s.write(reinterpret_cast<const char*>(&m_failAvg[p][b]), sizeof(double));
        }
    }
}

template<typename Stream>
void TxConfirmStats::Unserialize(Stream& s)
{
    uint32_t nBuckets = 0;
    uint32_t nPeriods = 0;

    s.read(reinterpret_cast<char*>(&m_decay), sizeof(m_decay));
    s.read(reinterpret_cast<char*>(&nBuckets), sizeof(nBuckets));

    // Sanity limits
    if (nBuckets > 10000) {
        throw std::runtime_error("Fee estimator: too many buckets");
    }

    m_buckets.resize(nBuckets);
    for (uint32_t b = 0; b < nBuckets; ++b) {
        s.read(reinterpret_cast<char*>(&m_buckets[b]), sizeof(double));
    }

    s.read(reinterpret_cast<char*>(&nPeriods), sizeof(nPeriods));
    if (nPeriods > 10000) {
        throw std::runtime_error("Fee estimator: too many periods");
    }
    m_maxPeriods = nPeriods;

    // confAvg
    m_confAvg.assign(nPeriods, std::vector<double>(nBuckets, 0.0));
    for (uint32_t p = 0; p < nPeriods; ++p) {
        for (uint32_t b = 0; b < nBuckets; ++b) {
            s.read(reinterpret_cast<char*>(&m_confAvg[p][b]), sizeof(double));
        }
    }

    // txCtAvg
    m_txCtAvg.resize(nBuckets);
    for (uint32_t b = 0; b < nBuckets; ++b) {
        s.read(reinterpret_cast<char*>(&m_txCtAvg[b]), sizeof(double));
    }

    // failAvg
    m_failAvg.assign(nPeriods, std::vector<double>(nBuckets, 0.0));
    for (uint32_t p = 0; p < nPeriods; ++p) {
        for (uint32_t b = 0; b < nBuckets; ++b) {
            s.read(reinterpret_cast<char*>(&m_failAvg[p][b]), sizeof(double));
        }
    }

    // Reconstruct unconfTxs and oldUnconfTxs as empty
    m_unconfTxs.assign(nBuckets, 0.0);
    m_oldUnconfTxs.assign(nBuckets, 0.0);
}

// ============================================================================
// CBlockPolicyEstimator
// ============================================================================

CBlockPolicyEstimator::CBlockPolicyEstimator()
{
    m_buckets = MakeBuckets();

    m_shortStats.Initialize(m_buckets, SHORT_BLOCK_PERIODS, SHORT_DECAY);
    m_medStats.Initialize(m_buckets, MED_BLOCK_PERIODS, MED_DECAY);
    m_longStats.Initialize(m_buckets, LONG_BLOCK_PERIODS, LONG_DECAY);
}

CBlockPolicyEstimator::~CBlockPolicyEstimator() = default;

unsigned int CBlockPolicyEstimator::BucketIndex(double feeRate) const
{
    auto it = std::lower_bound(m_buckets.begin(), m_buckets.end(), feeRate);
    if (it == m_buckets.end()) {
        return static_cast<unsigned int>(m_buckets.size() - 1);
    }
    return static_cast<unsigned int>(std::distance(m_buckets.begin(), it));
}

void CBlockPolicyEstimator::processTransaction(const TxFeeInfo& entry,
                                                bool validFeeEstimate)
{
    std::lock_guard<std::mutex> lock(m_cs);

    unsigned int txHeight = static_cast<unsigned int>(entry.entryHeight);

    // Only track txs that entered at or after our best seen height
    if (txHeight < m_nBestSeenHeight) {
        return;
    }

    // Don't track invalid fee estimates (e.g. priority txs, 0-fee txs)
    if (!validFeeEstimate || entry.feeRate <= 0.0) {
        m_untrackedTxs++;
        return;
    }

    m_trackedTxs++;

    // Add to each horizon's unconfirmed tracking
    unsigned int bucketIdx = m_shortStats.NewTx(txHeight, entry.feeRate);
    m_medStats.NewTx(txHeight, entry.feeRate);
    m_longStats.NewTx(txHeight, entry.feeRate);

    // Track for later removal
    m_mapMemPoolTxs[entry.hash] = {bucketIdx, txHeight};
}

void CBlockPolicyEstimator::processBlockTx(unsigned int blockHeight,
                                            const TxFeeInfo& entry)
{
    // Already under lock from processBlock()

    if (entry.feeRate <= 0.0) return;
    if (entry.entryHeight < 0) return;

    unsigned int txHeight = static_cast<unsigned int>(entry.entryHeight);
    if (blockHeight < txHeight) return;

    unsigned int blocksToConfirm = blockHeight - txHeight + 1;

    // Record in each horizon using its own scale factor
    if (blocksToConfirm <= SHORT_BLOCK_PERIODS * SHORT_SCALE) {
        unsigned int periods = (blocksToConfirm + SHORT_SCALE - 1) / SHORT_SCALE;
        m_shortStats.Record(static_cast<int>(periods), entry.feeRate);
    }

    if (blocksToConfirm <= MED_BLOCK_PERIODS * MED_SCALE) {
        unsigned int periods = (blocksToConfirm + MED_SCALE - 1) / MED_SCALE;
        m_medStats.Record(static_cast<int>(periods), entry.feeRate);
    }

    if (blocksToConfirm <= LONG_BLOCK_PERIODS * LONG_SCALE) {
        unsigned int periods = (blocksToConfirm + LONG_SCALE - 1) / LONG_SCALE;
        m_longStats.Record(static_cast<int>(periods), entry.feeRate);
    }

    // Remove from unconfirmed tracking
    auto it = m_mapMemPoolTxs.find(entry.hash);
    if (it != m_mapMemPoolTxs.end()) {
        m_shortStats.RemoveTx(it->second.blockHeight, blockHeight,
                              it->second.bucketIndex, true);
        m_medStats.RemoveTx(it->second.blockHeight, blockHeight,
                            it->second.bucketIndex, true);
        m_longStats.RemoveTx(it->second.blockHeight, blockHeight,
                             it->second.bucketIndex, true);
        m_mapMemPoolTxs.erase(it);
    }
}

void CBlockPolicyEstimator::processBlock(unsigned int blockHeight,
                                          std::vector<TxFeeInfo>& entries)
{
    std::lock_guard<std::mutex> lock(m_cs);

    if (blockHeight <= m_nBestSeenHeight) {
        // Already processed this height or a reorg to a lower height
        return;
    }

    // Decay all horizons for each block since the last one we processed
    unsigned int blocksSinceLast = blockHeight - m_nBestSeenHeight;
    for (unsigned int i = 0; i < blocksSinceLast; ++i) {
        m_shortStats.UpdateMovingAverages();
        m_medStats.UpdateMovingAverages();
        m_longStats.UpdateMovingAverages();
    }

    m_nBestSeenHeight = blockHeight;

    if (m_firstRecordedHeight == 0) {
        m_firstRecordedHeight = blockHeight;
    }

    // Record each confirmed transaction
    for (const auto& entry : entries) {
        processBlockTx(blockHeight, entry);
    }

    logging::GetLogger().Debug(logging::Category::MEMPOOL, "fees.cpp:processBlock",
        "Processed block " + std::to_string(blockHeight) +
        " with " + std::to_string(entries.size()) + " fee-tracked txs" +
        ", total tracked=" + std::to_string(m_trackedTxs) +
        ", untracked=" + std::to_string(m_untrackedTxs) +
        ", mempool map size=" + std::to_string(m_mapMemPoolTxs.size()));
}

void CBlockPolicyEstimator::removeTx(uint256 hash, bool inBlock)
{
    std::lock_guard<std::mutex> lock(m_cs);

    auto it = m_mapMemPoolTxs.find(hash);
    if (it == m_mapMemPoolTxs.end()) {
        return;
    }

    m_shortStats.RemoveTx(it->second.blockHeight, m_nBestSeenHeight,
                          it->second.bucketIndex, inBlock);
    m_medStats.RemoveTx(it->second.blockHeight, m_nBestSeenHeight,
                        it->second.bucketIndex, inBlock);
    m_longStats.RemoveTx(it->second.blockHeight, m_nBestSeenHeight,
                         it->second.bucketIndex, inBlock);

    m_mapMemPoolTxs.erase(it);
}

double CBlockPolicyEstimator::estimateCombinedFee(unsigned int confTarget,
                                                   double successThreshold,
                                                   bool checkShorterHorizon,
                                                   EstimatorBucket* bucket) const
{
    double estimate = -1.0;

    // Try the most appropriate horizon for the target
    if (confTarget <= SHORT_BLOCK_PERIODS * SHORT_SCALE) {
        unsigned int periods = (confTarget + SHORT_SCALE - 1) / SHORT_SCALE;
        estimate = m_shortStats.EstimateMedianVal(
            static_cast<int>(periods), SUFFICIENT_TXS_SHORT,
            successThreshold, m_nBestSeenHeight, bucket);

        if (checkShorterHorizon) {
            // Also check medium for cross-validation
            EstimatorBucket medBucket;
            unsigned int medPeriods = (confTarget + MED_SCALE - 1) / MED_SCALE;
            if (medPeriods <= MED_BLOCK_PERIODS) {
                double medEstimate = m_medStats.EstimateMedianVal(
                    static_cast<int>(medPeriods), SUFFICIENT_FEETXS,
                    successThreshold, m_nBestSeenHeight, &medBucket);
                if (medEstimate > estimate) {
                    estimate = medEstimate;
                    if (bucket) *bucket = medBucket;
                }
            }
        }
    } else if (confTarget <= MED_BLOCK_PERIODS * MED_SCALE) {
        unsigned int periods = (confTarget + MED_SCALE - 1) / MED_SCALE;
        estimate = m_medStats.EstimateMedianVal(
            static_cast<int>(periods), SUFFICIENT_FEETXS,
            successThreshold, m_nBestSeenHeight, bucket);

        if (checkShorterHorizon) {
            EstimatorBucket longBucket;
            unsigned int longPeriods = (confTarget + LONG_SCALE - 1) / LONG_SCALE;
            if (longPeriods <= LONG_BLOCK_PERIODS) {
                double longEstimate = m_longStats.EstimateMedianVal(
                    static_cast<int>(longPeriods), SUFFICIENT_FEETXS,
                    successThreshold, m_nBestSeenHeight, &longBucket);
                if (longEstimate > estimate) {
                    estimate = longEstimate;
                    if (bucket) *bucket = longBucket;
                }
            }
        }
    } else {
        unsigned int periods = (confTarget + LONG_SCALE - 1) / LONG_SCALE;
        periods = std::min(periods, LONG_BLOCK_PERIODS);
        estimate = m_longStats.EstimateMedianVal(
            static_cast<int>(periods), SUFFICIENT_FEETXS,
            successThreshold, m_nBestSeenHeight, bucket);
    }

    return estimate;
}

double CBlockPolicyEstimator::estimateConservativeFee(unsigned int confTarget,
                                                       EstimatorBucket* bucket) const
{
    // Conservative: use highest estimate across all applicable horizons
    double estimate = -1.0;

    // Short horizon
    if (confTarget <= SHORT_BLOCK_PERIODS * SHORT_SCALE) {
        unsigned int periods = (confTarget + SHORT_SCALE - 1) / SHORT_SCALE;
        double shortEst = m_shortStats.EstimateMedianVal(
            static_cast<int>(periods), SUFFICIENT_TXS_SHORT,
            SUCCESS_PCT, m_nBestSeenHeight, bucket);
        if (shortEst > estimate) estimate = shortEst;
    }

    // Medium horizon
    if (confTarget <= MED_BLOCK_PERIODS * MED_SCALE) {
        EstimatorBucket medBucket;
        unsigned int periods = (confTarget + MED_SCALE - 1) / MED_SCALE;
        double medEst = m_medStats.EstimateMedianVal(
            static_cast<int>(periods), SUFFICIENT_FEETXS,
            SUCCESS_PCT, m_nBestSeenHeight, &medBucket);
        if (medEst > estimate) {
            estimate = medEst;
            if (bucket) *bucket = medBucket;
        }
    }

    // Long horizon
    {
        EstimatorBucket longBucket;
        unsigned int periods = (confTarget + LONG_SCALE - 1) / LONG_SCALE;
        periods = std::min(periods, LONG_BLOCK_PERIODS);
        double longEst = m_longStats.EstimateMedianVal(
            static_cast<int>(periods), SUFFICIENT_FEETXS,
            SUCCESS_PCT, m_nBestSeenHeight, &longBucket);
        if (longEst > estimate) {
            estimate = longEst;
            if (bucket) *bucket = longBucket;
        }
    }

    return estimate;
}

CFeeRate CBlockPolicyEstimator::estimateRawFee(int confTarget,
                                                double successThreshold,
                                                EstimatorBucket* result) const
{
    std::lock_guard<std::mutex> lock(m_cs);

    if (confTarget < 1) confTarget = 1;

    double feeRate = estimateCombinedFee(
        static_cast<unsigned int>(confTarget), successThreshold, true, result);

    if (feeRate < 0.0) {
        return CFeeRate(0);
    }

    // Convert int/vB to base units per kvB
    // feeRate is in int/vB (base units per virtual byte)
    // CFeeRate stores base units per 1000 vB
    CAmount feePerK = static_cast<CAmount>(feeRate * 1000.0);
    return CFeeRate(std::max(feePerK, static_cast<CAmount>(MIN_RELAY_FEE_PER_KB)));
}

FeeEstimateResult CBlockPolicyEstimator::estimateSmartFee(int confTarget,
                                                           FeeEstimateMode mode) const
{
    std::lock_guard<std::mutex> lock(m_cs);

    FeeEstimateResult result;
    result.confirmedBlocks = confTarget;

    // Validate target range
    if (confTarget < 1) confTarget = 1;
    if (confTarget > 1008) confTarget = 1008;

    // Check if we have enough data
    unsigned int blocksOfData = m_nBestSeenHeight - m_firstRecordedHeight + 1;
    if (m_firstRecordedHeight == 0 || blocksOfData < 1) {
        result.errors.push_back("Insufficient data for fee estimation");
        // Return minimum relay fee
        result.feeRate = CFeeRate(MIN_RELAY_FEE_PER_KB);
        return result;
    }

    // Determine if we should be conservative
    bool conservative = (mode == FeeEstimateMode::CONSERVATIVE ||
                         mode == FeeEstimateMode::UNSET);

    double feeRate = -1.0;
    EstimatorBucket bucket;

    if (conservative) {
        feeRate = estimateConservativeFee(static_cast<unsigned int>(confTarget), &bucket);
    } else {
        feeRate = estimateCombinedFee(static_cast<unsigned int>(confTarget),
                                       SUCCESS_PCT, true, &bucket);
    }

    // If primary estimation failed, try progressively longer targets
    if (feeRate < 0.0) {
        int extendedTarget = confTarget;

        while (feeRate < 0.0 && extendedTarget <= 1008) {  // NOLINT(readability-simplify-boolean-expr) lgtm[cpp/constant-comparison]: feeRate is updated by estimation functions inside loop
            extendedTarget = std::min(extendedTarget * 2, 1008);

            if (conservative) {
                feeRate = estimateConservativeFee(
                    static_cast<unsigned int>(extendedTarget), &bucket);
            } else {
                feeRate = estimateCombinedFee(
                    static_cast<unsigned int>(extendedTarget),
                    SUCCESS_PCT, true, &bucket);
            }

            if (feeRate > 0.0) {
                result.confirmedBlocks = extendedTarget;
                result.errors.push_back(
                    "Insufficient data, extended target to " +
                    std::to_string(extendedTarget) + " blocks");
            }

            if (extendedTarget >= 1008) break;
        }
    }

    if (feeRate < 0.0) {
        // Fall back to minimum relay fee
        result.feeRate = CFeeRate(MIN_RELAY_FEE_PER_KB);
        result.errors.push_back("Insufficient data for reliable fee estimation");
        return result;
    }

    // Convert int/vB to base units per kvB for CFeeRate
    CAmount feePerK = static_cast<CAmount>(feeRate * 1000.0);
    feePerK = std::max(feePerK, static_cast<CAmount>(MIN_RELAY_FEE_PER_KB));
    result.feeRate = CFeeRate(feePerK);

    return result;
}

void CBlockPolicyEstimator::FlushUnconfirmed()
{
    std::lock_guard<std::mutex> lock(m_cs);

    // On reorg, flush all unconfirmed tracking data.
    // Confirmed data is still valid (was observed in blocks).
    m_shortStats.ClearCurrent(m_nBestSeenHeight);
    m_medStats.ClearCurrent(m_nBestSeenHeight);
    m_longStats.ClearCurrent(m_nBestSeenHeight);

    m_mapMemPoolTxs.clear();

    logging::GetLogger().Info(logging::Category::MEMPOOL, "fees.cpp:FlushUnconfirmed",
        "Flushed unconfirmed fee estimation data at height " +
        std::to_string(m_nBestSeenHeight));
}

unsigned int CBlockPolicyEstimator::HighestTargetTracked() const
{
    std::lock_guard<std::mutex> lock(m_cs);

    // Return the longest target we could possibly estimate
    if (m_longStats.GetTotalTracked() > 0) {
        return LONG_BLOCK_PERIODS * LONG_SCALE;
    }
    if (m_medStats.GetTotalTracked() > 0) {
        return MED_BLOCK_PERIODS * MED_SCALE;
    }
    if (m_shortStats.GetTotalTracked() > 0) {
        return SHORT_BLOCK_PERIODS * SHORT_SCALE;
    }
    return 0;
}

size_t CBlockPolicyEstimator::GetTrackedTxCount() const
{
    std::lock_guard<std::mutex> lock(m_cs);
    return m_trackedTxs;
}

// ============================================================================
// Persistence
// ============================================================================

bool CBlockPolicyEstimator::Write(const std::filesystem::path& path) const
{
    if (path.empty() || path.string().find("..") != std::string::npos) {
        return false;
    }

    std::lock_guard<std::mutex> lock(m_cs);

    std::filesystem::path tmpPath = path;
    tmpPath += ".new";

    std::ofstream file(tmpPath, std::ios::binary);
    if (!file) {
        logging::GetLogger().Error(logging::Category::MEMPOOL, "fees.cpp:Write",
            "Failed to open " + tmpPath.string() + " for writing");
        return false;
    }

    // Header
    uint32_t magic = FEE_ESTIMATE_FILE_MAGIC;
    uint32_t version = FEE_ESTIMATE_FILE_VERSION;
    file.write(reinterpret_cast<const char*>(&magic), sizeof(magic));
    file.write(reinterpret_cast<const char*>(&version), sizeof(version));

    // State
    file.write(reinterpret_cast<const char*>(&m_nBestSeenHeight), sizeof(m_nBestSeenHeight));
    file.write(reinterpret_cast<const char*>(&m_firstRecordedHeight), sizeof(m_firstRecordedHeight));
    file.write(reinterpret_cast<const char*>(&m_trackedTxs), sizeof(m_trackedTxs));
    file.write(reinterpret_cast<const char*>(&m_untrackedTxs), sizeof(m_untrackedTxs));

    // Bucket boundaries
    uint32_t nBuckets = static_cast<uint32_t>(m_buckets.size());
    file.write(reinterpret_cast<const char*>(&nBuckets), sizeof(nBuckets));
    for (const auto& b : m_buckets) {
        file.write(reinterpret_cast<const char*>(&b), sizeof(b));
    }

    // Stats for each horizon (uses a simple file-stream wrapper)
    struct FileStreamAdapter {
        std::ofstream& f;
        void write(const char* data, size_t len) { f.write(data, len); }
    } adapter{file};

    m_shortStats.Serialize(adapter);
    m_medStats.Serialize(adapter);
    m_longStats.Serialize(adapter);

    file.flush();
    if (!file) {
        logging::GetLogger().Error(logging::Category::MEMPOOL, "fees.cpp:Write",
            "Write error while saving fee estimates");
        return false;
    }
    file.close();

    // Atomic rename
    std::error_code ec;
    std::filesystem::rename(tmpPath, path, ec);
    if (ec) {
        logging::GetLogger().Error(logging::Category::MEMPOOL, "fees.cpp:Write",
            "Failed to rename fee estimates file: " + ec.message());
        std::filesystem::remove(tmpPath, ec);
        return false;
    }

    logging::GetLogger().Info(logging::Category::MEMPOOL, "fees.cpp:Write",
        "Saved fee estimates to " + path.string() +
        " (height=" + std::to_string(m_nBestSeenHeight) +
        ", tracked=" + std::to_string(m_trackedTxs) + ")");

    return true;
}

bool CBlockPolicyEstimator::Read(const std::filesystem::path& path)
{
    if (path.empty() || path.string().find("..") != std::string::npos) {
        return false;
    }

    std::lock_guard<std::mutex> lock(m_cs);

    std::ifstream file(path, std::ios::binary);
    if (!file) {
        logging::GetLogger().Debug(logging::Category::MEMPOOL, "fees.cpp:Read",
            "No fee estimates file at " + path.string());
        return false;
    }

    try {
        // Read and validate header
        uint32_t magic = 0;
        uint32_t version = 0;
        file.read(reinterpret_cast<char*>(&magic), sizeof(magic));
        file.read(reinterpret_cast<char*>(&version), sizeof(version));

        if (!file || magic != FEE_ESTIMATE_FILE_MAGIC) {
            logging::GetLogger().Error(logging::Category::MEMPOOL, "fees.cpp:Read",
                "Invalid fee estimates file magic");
            return false;
        }
        if (version > FEE_ESTIMATE_FILE_VERSION) {
            logging::GetLogger().Error(logging::Category::MEMPOOL, "fees.cpp:Read",
                "Unsupported fee estimates version " + std::to_string(version));
            return false;
        }

        // State
        file.read(reinterpret_cast<char*>(&m_nBestSeenHeight), sizeof(m_nBestSeenHeight));
        file.read(reinterpret_cast<char*>(&m_firstRecordedHeight), sizeof(m_firstRecordedHeight));
        file.read(reinterpret_cast<char*>(&m_trackedTxs), sizeof(m_trackedTxs));
        file.read(reinterpret_cast<char*>(&m_untrackedTxs), sizeof(m_untrackedTxs));

        // Bucket boundaries
        uint32_t nBuckets = 0;
        file.read(reinterpret_cast<char*>(&nBuckets), sizeof(nBuckets));
        if (nBuckets > 10000) {
            logging::GetLogger().Error(logging::Category::MEMPOOL, "fees.cpp:Read",
                "Too many buckets in fee estimates file: " + std::to_string(nBuckets));
            return false;
        }

        m_buckets.resize(nBuckets);
        for (uint32_t b = 0; b < nBuckets; ++b) {
            file.read(reinterpret_cast<char*>(&m_buckets[b]), sizeof(double));
        }

        // Stats
        struct FileReadAdapter {
            std::ifstream& f;
            void read(char* data, size_t len) {
                f.read(data, len);
                if (!f) throw std::runtime_error("Unexpected end of fee estimates file");
            }
        } adapter{file};

        m_shortStats.Unserialize(adapter);
        m_medStats.Unserialize(adapter);
        m_longStats.Unserialize(adapter);

        // Clear runtime-only state
        m_mapMemPoolTxs.clear();

        logging::GetLogger().Info(logging::Category::MEMPOOL, "fees.cpp:Read",
            "Loaded fee estimates from " + path.string() +
            " (height=" + std::to_string(m_nBestSeenHeight) +
            ", tracked=" + std::to_string(m_trackedTxs) + ")");

        return true;

    } catch (const std::exception& e) {
        logging::GetLogger().Error(logging::Category::MEMPOOL, "fees.cpp:Read",
            "Error reading fee estimates: " + std::string(e.what()));

        // Reset to fresh state on error
        m_nBestSeenHeight = 0;
        m_firstRecordedHeight = 0;
        m_trackedTxs = 0;
        m_untrackedTxs = 0;
        m_buckets = MakeBuckets();
        m_shortStats.Initialize(m_buckets, SHORT_BLOCK_PERIODS, SHORT_DECAY);
        m_medStats.Initialize(m_buckets, MED_BLOCK_PERIODS, MED_DECAY);
        m_longStats.Initialize(m_buckets, LONG_BLOCK_PERIODS, LONG_DECAY);
        m_mapMemPoolTxs.clear();

        return false;
    }
}

std::filesystem::path CBlockPolicyEstimator::GetDefaultPath(
    const std::filesystem::path& datadir)
{
    return datadir / "fee_estimates.dat";
}

// ============================================================================
// Mode string utilities
// ============================================================================

bool FeeModeFromString(const std::string& mode_string, FeeEstimateMode& fee_estimate_mode)
{
    // Case-insensitive comparison
    std::string lower;
    lower.reserve(mode_string.size());
    for (char c : mode_string) {
        lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }

    if (lower == "unset") {
        fee_estimate_mode = FeeEstimateMode::UNSET;
        return true;
    }
    if (lower == "economical") {
        fee_estimate_mode = FeeEstimateMode::ECONOMICAL;
        return true;
    }
    if (lower == "conservative") {
        fee_estimate_mode = FeeEstimateMode::CONSERVATIVE;
        return true;
    }
    return false;
}

std::string StringFromFeeEstimateMode(FeeEstimateMode mode)
{
    switch (mode) {
        case FeeEstimateMode::UNSET:        return "unset";
        case FeeEstimateMode::ECONOMICAL:   return "economical";
        case FeeEstimateMode::CONSERVATIVE: return "conservative";
    }
    return "unknown";
}

} // namespace policy
