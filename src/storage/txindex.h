// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_STORAGE_TXINDEX_H
#define INTCOIN_STORAGE_TXINDEX_H

#include <primitives/block.h>
#include <primitives/uint256.h>
#include <storage/db.h>

#include <filesystem>
#include <memory>
#include <optional>
#include <shared_mutex>

namespace storage {

/**
 * Transaction location information.
 *
 * Stores the location of a transaction within the blockchain,
 * allowing fast lookup by txid.
 */
struct TxInfo {
    uint256 block_hash;      // Hash of the block containing this tx
    int32_t block_height;    // Height of the block
    uint32_t tx_index;       // Position of tx within the block (0 = coinbase)
    int64_t timestamp;       // Block timestamp

    TxInfo() : block_height{-1}, tx_index{0}, timestamp{0} {}

    TxInfo(const uint256& hash, int32_t height, uint32_t index, int64_t time)
        : block_hash{hash}, block_height{height}, tx_index{index}, timestamp{time} {}

    bool IsNull() const { return block_height < 0; }

    SERIALIZE_METHODS(TxInfo, obj)
    {
        READWRITE(obj.block_hash, obj.block_height, obj.tx_index, obj.timestamp);
    }
};

/**
 * Transaction index for fast txid -> block location lookups.
 *
 * This index is optional and can be enabled/disabled via configuration.
 * It maintains a mapping from transaction IDs to their location in the
 * blockchain (block hash, height, and position within the block).
 *
 * Thread Safety:
 *   All public methods are thread-safe. Uses a shared_mutex:
 *   - Read operations (GetTxInfo) acquire shared locks
 *   - Write operations (AddBlock, RemoveBlock) acquire unique locks
 *
 * Usage:
 *   storage::TxIndex txindex;
 *   txindex.Initialize(datadir);
 *
 *   // Index a new block
 *   txindex.AddBlock(block, height);
 *
 *   // Look up a transaction
 *   auto info = txindex.GetTxInfo(txid);
 *   if (info) {
 *       // Found: info->block_hash, info->block_height, etc.
 *   }
 *
 *   // Handle reorg
 *   txindex.RemoveBlock(block, height);
 */
class TxIndex {
public:
    /**
     * Construct a transaction index.
     *
     * @param useMemoryDb  If true, use in-memory database (for testing).
     *                     If false, use LevelDB for persistent storage.
     */
    explicit TxIndex(bool useMemoryDb = false);
    ~TxIndex();

    // Non-copyable
    TxIndex(const TxIndex&) = delete;
    TxIndex& operator=(const TxIndex&) = delete;

    /**
     * Initialize the transaction index.
     *
     * Opens the database and prepares for operation.
     *
     * @param datadir  Data directory path (index stored in datadir/indexes/txindex)
     * @return true on success
     */
    bool Initialize(const std::filesystem::path& datadir);

    /**
     * Shutdown the transaction index.
     *
     * Flushes pending writes and closes the database.
     */
    void Shutdown();

    /**
     * Check if the index is initialized.
     */
    bool IsInitialized() const;

    /**
     * Add all transactions from a block to the index.
     *
     * This should be called when a block is connected to the main chain.
     *
     * @param block   Block containing transactions to index
     * @param height  Height at which the block was connected
     * @return true on success
     */
    bool AddBlock(const CBlock& block, int32_t height);

    /**
     * Remove all transactions from a block from the index.
     *
     * This should be called when a block is disconnected during a reorg.
     *
     * @param block   Block containing transactions to remove
     * @param height  Height at which the block was disconnected
     * @return true on success
     */
    bool RemoveBlock(const CBlock& block, int32_t height);

    /**
     * Look up transaction information by txid.
     *
     * @param txid  Transaction ID to look up
     * @return TxInfo if found, std::nullopt if not found
     */
    std::optional<TxInfo> GetTxInfo(const uint256& txid) const;

    /**
     * Check if a transaction exists in the index.
     *
     * @param txid  Transaction ID to check
     * @return true if transaction is indexed
     */
    bool HasTx(const uint256& txid) const;

    /**
     * Flush pending writes to disk.
     *
     * Called automatically on shutdown, but can be called manually
     * for durability during operation.
     */
    void Flush();

    /**
     * Get the number of indexed transactions.
     *
     * @return Approximate count of indexed transactions
     */
    size_t GetTxCount() const;

    /**
     * Get the highest indexed block height.
     *
     * @return Highest height, or -1 if no blocks indexed
     */
    int32_t GetBestBlockHeight() const;

    /**
     * Get the hash of the highest indexed block.
     *
     * @return Block hash, or null hash if no blocks indexed
     */
    uint256 GetBestBlockHash() const;

private:
    // Database key prefixes
    static constexpr uint8_t DB_TX = 't';           // txid -> TxInfo
    static constexpr uint8_t DB_BEST_BLOCK = 'B';   // -> best block hash
    static constexpr uint8_t DB_BEST_HEIGHT = 'H';  // -> best block height
    static constexpr uint8_t DB_TX_COUNT = 'C';     // -> transaction count

    std::unique_ptr<IDatabase> m_db;
    mutable std::shared_mutex m_mutex;
    std::filesystem::path m_indexDir;
    bool m_initialized{false};
    bool m_useMemoryDb{false};

    // Cached state
    mutable int32_t m_bestHeight{-1};
    mutable uint256 m_bestHash;
    mutable size_t m_txCount{0};

    // Internal helpers
    bool WriteTxInfo(const uint256& txid, const TxInfo& info);
    bool DeleteTxInfo(const uint256& txid);
    void UpdateBestBlock(const uint256& hash, int32_t height);
    void LoadBestBlock();
};

/**
 * Create a transaction index.
 *
 * @param useMemoryDb  If true, use in-memory database (for testing)
 * @return Unique pointer to the transaction index
 */
std::unique_ptr<TxIndex> CreateTxIndex(bool useMemoryDb = false);

/**
 * Global transaction index instance.
 */
TxIndex& GetTxIndex();

/**
 * Initialize the global transaction index.
 */
bool InitializeTxIndex(const std::filesystem::path& datadir, bool useMemoryDb = false);

/**
 * Shutdown the global transaction index.
 */
void ShutdownTxIndex();

/**
 * Check if the global transaction index is enabled and initialized.
 */
bool IsTxIndexEnabled();

} // namespace storage

#endif // INTCOIN_STORAGE_TXINDEX_H
