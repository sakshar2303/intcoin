// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <index/coinstatsindex.h>

#include <consensus/amount.h>
#include <primitives/block.h>
#include <primitives/transaction.h>
#include <storage/db.h>
#include <util/logging.h>

#include <cstring>
#include <memory>

namespace indexing {

// ============================================================================
// Global singleton
// ============================================================================

static std::unique_ptr<CoinStatsIndex> g_coin_stats_index;

CoinStatsIndex* GetCoinStatsIndex()
{
    return g_coin_stats_index.get();
}

void InitCoinStatsIndex()
{
    g_coin_stats_index = std::make_unique<CoinStatsIndex>();
}

void DestroyCoinStatsIndex()
{
    if (g_coin_stats_index) {
        g_coin_stats_index->Stop();
        g_coin_stats_index.reset();
    }
}

// ============================================================================
// Serialization helpers
// ============================================================================

namespace {

/**
 * Build the database key for stats at a given height.
 * Format: "S" + 4-byte height (big-endian for sorted iteration).
 */
std::string MakeStatsKey(int32_t height)
{
    std::string key(CoinStatsIndex::DB_KEY_STATS);
    // Big-endian height for lexicographic ordering
    uint32_t be = __builtin_bswap32(static_cast<uint32_t>(height));
    key.append(reinterpret_cast<const char*>(&be), sizeof(be));
    return key;
}

/**
 * Serialize CoinStats to a byte vector for database storage.
 *
 * Format (fixed-size, 88 bytes):
 *   [4] height (little-endian int32)
 *   [32] blockhash
 *   [8] nTransactions
 *   [8] nTransactionOutputs
 *   [8] nUnspentOutputs
 *   [8] totalAmount (int64)
 *   [32] hashSerialized (reserved, zeroed for now)
 */
std::vector<uint8_t> SerializeStats(const CoinStats& stats)
{
    std::vector<uint8_t> data(4 + 32 + 8 + 8 + 8 + 8 + 32, 0);
    uint8_t* p = data.data();

    std::memcpy(p, &stats.height, 4); p += 4;
    std::memcpy(p, stats.blockhash.begin(), 32); p += 32;
    std::memcpy(p, &stats.nTransactions, 8); p += 8;
    std::memcpy(p, &stats.nTransactionOutputs, 8); p += 8;
    std::memcpy(p, &stats.nUnspentOutputs, 8); p += 8;
    std::memcpy(p, &stats.totalAmount, 8); p += 8;
    std::memcpy(p, stats.hashSerialized.begin(), 32);

    return data;
}

/**
 * Deserialize CoinStats from a byte vector.
 */
bool DeserializeStats(const std::vector<uint8_t>& data, CoinStats& stats)
{
    constexpr size_t EXPECTED_SIZE = 4 + 32 + 8 + 8 + 8 + 8 + 32;
    if (data.size() < EXPECTED_SIZE) {
        return false;
    }

    const uint8_t* p = data.data();

    std::memcpy(&stats.height, p, 4); p += 4;
    std::memcpy(stats.blockhash.begin(), p, 32); p += 32;
    std::memcpy(&stats.nTransactions, p, 8); p += 8;
    std::memcpy(&stats.nTransactionOutputs, p, 8); p += 8;
    std::memcpy(&stats.nUnspentOutputs, p, 8); p += 8;
    std::memcpy(&stats.totalAmount, p, 8); p += 8;
    std::memcpy(stats.hashSerialized.begin(), p, 32);

    return true;
}

} // anonymous namespace

// ============================================================================
// CoinStatsIndex Implementation
// ============================================================================

bool CoinStatsIndex::CustomInit()
{
    // Load running totals from the best indexed block
    int bestHeight = GetBestBlockHeight();
    if (bestHeight >= 0) {
        CoinStats stats;
        if (LoadStats(bestHeight, stats)) {
            std::lock_guard<std::mutex> lock(m_stats_mutex);
            m_totalTxs = stats.nTransactions;
            m_totalOutputs = stats.nTransactionOutputs;
            m_totalUnspent = stats.nUnspentOutputs;
            m_totalAmount = stats.totalAmount;
            LogIndex("Loaded running totals at height " + std::to_string(bestHeight) +
                     ": txs=" + std::to_string(m_totalTxs) +
                     ", utxos=" + std::to_string(m_totalUnspent) +
                     ", amount=" + std::to_string(m_totalAmount));
        } else {
            // Stats missing for best height, reset to zero and resync
            LogIndex("No stats found at best height " + std::to_string(bestHeight) +
                     ", will resync");
        }
    }

    return true;
}

bool CoinStatsIndex::WriteBlock(const CBlock& block, int height)
{
    std::lock_guard<std::mutex> lock(m_stats_mutex);

    // Process each transaction in the block
    for (size_t txIdx = 0; txIdx < block.vtx.size(); ++txIdx) {
        const auto& tx = block.vtx[txIdx];
        bool isCoinbase = (txIdx == 0);

        // Count the transaction
        m_totalTxs++;

        // Count new outputs and add their values
        for (const auto& out : tx->vout) {
            m_totalOutputs++;
            m_totalUnspent++;
            m_totalAmount += out.nValue;
        }

        // For non-coinbase transactions, count spent inputs
        // Each input spends one output, reducing unspent count
        if (!isCoinbase) {
            for (const auto& in : tx->vin) {
                (void)in;  // Input value not available without undo data
                m_totalUnspent--;
                // Note: We cannot subtract exact input values without undo data,
                // but the UTXO set total is maintained by the UTXO set itself.
                // We track output count changes accurately.
            }

            // Approximate total amount adjustment:
            // For non-coinbase txs, total UTXO amount changes by:
            //   sum(outputs) - sum(inputs) = -(fee)
            // We don't have input values, so we approximate by adding outputs
            // and relying on the UTXO set for accurate totals.
            // The totalAmount tracked here adds all output values cumulatively,
            // making it an upper bound. For accurate totals, use the UTXO set.
        }
    }

    // Write stats for this height
    return WriteStats(static_cast<int32_t>(height), block.GetHash());
}

bool CoinStatsIndex::Rewind(int height)
{
    // Delete stats above the rewind height
    if (!DeleteStatsAbove(height)) {
        LogIndexError("Failed to delete stats above height " + std::to_string(height));
        return false;
    }

    // Reload running totals from the target height
    if (height >= 0) {
        CoinStats stats;
        if (LoadStats(height, stats)) {
            std::lock_guard<std::mutex> lock(m_stats_mutex);
            m_totalTxs = stats.nTransactions;
            m_totalOutputs = stats.nTransactionOutputs;
            m_totalUnspent = stats.nUnspentOutputs;
            m_totalAmount = stats.totalAmount;
        } else {
            // No stats at rewind target, reset to zero
            std::lock_guard<std::mutex> lock(m_stats_mutex);
            m_totalTxs = 0;
            m_totalOutputs = 0;
            m_totalUnspent = 0;
            m_totalAmount = 0;
        }
    } else {
        // Rewinding to before genesis
        std::lock_guard<std::mutex> lock(m_stats_mutex);
        m_totalTxs = 0;
        m_totalOutputs = 0;
        m_totalUnspent = 0;
        m_totalAmount = 0;
    }

    return true;
}

bool CoinStatsIndex::LookupStats(int32_t height, CoinStats& stats) const
{
    return LoadStats(height, stats);
}

bool CoinStatsIndex::WriteStats(int32_t height, const uint256& blockhash)
{
    auto* db = GetDB();
    if (!db || !db->IsOpen()) {
        return false;
    }

    CoinStats stats;
    stats.height = height;
    stats.blockhash = blockhash;

    // m_stats_mutex must already be held by caller
    stats.nTransactions = m_totalTxs;
    stats.nTransactionOutputs = m_totalOutputs;
    stats.nUnspentOutputs = m_totalUnspent;
    stats.totalAmount = m_totalAmount;

    std::string key = MakeStatsKey(height);
    std::vector<uint8_t> value = SerializeStats(stats);

    auto err = db->Put(storage::ToSpan(key), value);
    return err == storage::DBError::OK;
}

bool CoinStatsIndex::LoadStats(int32_t height, CoinStats& stats) const
{
    const auto* db = GetDB();
    if (!db || !db->IsOpen()) {
        return false;
    }

    std::string key = MakeStatsKey(height);
    std::vector<uint8_t> data;

    auto err = db->Get(storage::ToSpan(key), data);
    if (err != storage::DBError::OK) {
        return false;
    }

    return DeserializeStats(data, stats);
}

bool CoinStatsIndex::DeleteStatsAbove(int32_t height)
{
    auto* db = GetDB();
    if (!db || !db->IsOpen()) {
        return false;
    }

    // Delete entries from height+1 up to the best indexed height
    int bestHeight = GetBestBlockHeight();
    auto batch = db->NewBatch();

    for (int32_t h = height + 1; h <= bestHeight; ++h) {
        std::string key = MakeStatsKey(h);
        batch->Delete(storage::ToSpan(key));
    }

    auto err = db->Write(*batch, true);
    return err == storage::DBError::OK;
}

} // namespace indexing
