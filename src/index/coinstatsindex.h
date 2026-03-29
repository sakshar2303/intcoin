// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_INDEX_COINSTATSINDEX_H
#define INTCOIN_INDEX_COINSTATSINDEX_H

#include <consensus/amount.h>
#include <index/base.h>
#include <primitives/uint256.h>

#include <mutex>

namespace indexing {

/**
 * UTXO set statistics at a specific block height.
 *
 * Tracks running totals of transactions, outputs, and total amount
 * in the UTXO set as blocks are processed.
 */
struct CoinStats {
    int32_t height{0};
    uint256 blockhash;
    uint64_t nTransactions{0};          // Cumulative transaction count
    uint64_t nTransactionOutputs{0};    // Cumulative outputs created
    uint64_t nUnspentOutputs{0};        // Current unspent output count
    CAmount totalAmount{0};             // Total value of all UTXOs
    uint256 hashSerialized;             // Hash of UTXO set state
};

/**
 * Index that tracks UTXO set statistics at every block height.
 *
 * This enables fast lookups of UTXO statistics for any historical block
 * without requiring a full UTXO set scan. Used by the gettxoutsetinfo
 * RPC when the index is available.
 *
 * Statistics tracked per block:
 * - Total transactions (cumulative)
 * - Total outputs created (cumulative)
 * - Current unspent outputs count
 * - Total value of all unspent outputs
 *
 * Thread Safety:
 *   Running totals are protected by m_stats_mutex. The base class
 *   handles sync thread coordination.
 */
class CoinStatsIndex : public BaseIndex {
public:
    CoinStatsIndex() = default;
    ~CoinStatsIndex() override = default;

    /**
     * Look up UTXO stats at a specific block height.
     *
     * @param[in]  height  Block height to query
     * @param[out] stats   Statistics at that height
     * @return true if stats found, false if height not indexed
     */
    bool LookupStats(int32_t height, CoinStats& stats) const;

protected:
    // BaseIndex interface
    std::string GetName() const override { return "CoinStatsIndex"; }
    bool CustomInit() override;
    bool WriteBlock(const CBlock& block, int height) override;
    bool Rewind(int height) override;

private:
    /**
     * Save current running totals to database at the given height.
     */
    bool WriteStats(int32_t height, const uint256& blockhash);

    /**
     * Load running totals from database for a given height.
     */
    bool LoadStats(int32_t height, CoinStats& stats) const;

    /**
     * Delete stats for heights above the given height.
     */
    bool DeleteStatsAbove(int32_t height);

    // Running totals updated per block, protected by mutex
    mutable std::mutex m_stats_mutex;
    uint64_t m_totalTxs{0};
    uint64_t m_totalOutputs{0};
    uint64_t m_totalUnspent{0};
    CAmount m_totalAmount{0};

    // Database key prefixes
    static constexpr const char* DB_KEY_STATS = "S";
};

/**
 * Get the global CoinStatsIndex instance.
 *
 * @return Pointer to the global instance, or nullptr if not initialized
 */
CoinStatsIndex* GetCoinStatsIndex();

/**
 * Initialize the global CoinStatsIndex.
 *
 * Creates the singleton instance. Must be called before GetCoinStatsIndex().
 */
void InitCoinStatsIndex();

/**
 * Destroy the global CoinStatsIndex.
 *
 * Stops and cleans up the singleton instance.
 */
void DestroyCoinStatsIndex();

} // namespace indexing

#endif // INTCOIN_INDEX_COINSTATSINDEX_H
