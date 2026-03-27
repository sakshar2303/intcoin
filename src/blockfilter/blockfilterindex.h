// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_BLOCKFILTER_BLOCKFILTERINDEX_H
#define INTCOIN_BLOCKFILTER_BLOCKFILTERINDEX_H

/**
 * Persistent Block Filter Index (BIP 157/158)
 *
 * Maintains a persistent index of compact block filters and filter headers.
 * This enables light clients to efficiently determine if a block contains
 * transactions relevant to them without downloading the full block.
 *
 * Storage Format:
 *   'F' + <filter_type> + <height_BE>  -> filter data (N || encoded_filter)
 *   'H' + <filter_type> + <height_BE>  -> filter_hash || filter_header
 *   'B' + <filter_type>                -> best_height || best_block_hash
 *
 * Thread Safety:
 *   All public methods are thread-safe via shared_mutex.
 */

#include <blockfilter/blockfilter.h>
#include <primitives/block.h>
#include <primitives/uint256.h>
#include <storage/db.h>

#include <filesystem>
#include <memory>
#include <optional>
#include <shared_mutex>

namespace blockfilter {

/**
 * Statistics for the block filter index.
 */
struct BlockFilterIndexStats {
    FilterType filter_type{FilterType::BASIC};
    bool synced{false};           // True if index matches chain tip
    int32_t best_height{-1};      // Highest indexed block height
    uint256 best_block_hash;      // Hash of highest indexed block
    uint64_t filter_count{0};     // Number of filters stored
};

/**
 * Persistent block filter index.
 *
 * Stores block filters and filter headers in LevelDB for efficient
 * retrieval and light client serving.
 */
class BlockFilterIndexDB {
public:
    /**
     * Construct a block filter index for a specific filter type.
     *
     * @param type Filter type (e.g., BASIC)
     * @param useMemoryDb If true, use in-memory database (for testing)
     */
    explicit BlockFilterIndexDB(FilterType type, bool useMemoryDb = false);
    ~BlockFilterIndexDB();

    // Non-copyable
    BlockFilterIndexDB(const BlockFilterIndexDB&) = delete;
    BlockFilterIndexDB& operator=(const BlockFilterIndexDB&) = delete;

    /**
     * Initialize the index.
     *
     * @param datadir Data directory path (index stored in datadir/indexes/blockfilter/)
     * @return true on success
     */
    bool Initialize(const std::filesystem::path& datadir);

    /**
     * Shutdown the index and flush to disk.
     */
    void Shutdown();

    /**
     * Check if initialized.
     */
    bool IsInitialized() const;

    /**
     * Index a new block.
     *
     * Creates and stores the block filter and updates the header chain.
     * Must be called in order (height must be best_height + 1).
     *
     * @param block Block to index
     * @param height Block height
     * @param undoData Spent scriptPubKeys for inputs (from block undo data)
     * @return true on success
     */
    bool AddBlock(const CBlock& block, int32_t height,
                  const std::vector<CScript>& undoData);

    /**
     * Remove a block from the index (for reorg handling).
     *
     * @param height Height of block to remove
     * @return true on success
     */
    bool RemoveBlock(int32_t height);

    /**
     * Get the block filter for a specific height.
     *
     * @param height Block height
     * @return Block filter, or nullopt if not found
     */
    std::optional<BlockFilter> GetFilter(int32_t height) const;

    /**
     * Get the block filter for a specific block hash.
     *
     * @param blockHash Block hash
     * @param height Known height (for efficiency), or -1 to search
     * @return Block filter, or nullopt if not found
     */
    std::optional<BlockFilter> GetFilter(const uint256& blockHash, int32_t height = -1) const;

    /**
     * Get the filter header at a specific height.
     *
     * @param height Block height
     * @return Filter header, or null hash if not found
     */
    uint256 GetFilterHeader(int32_t height) const;

    /**
     * Get the filter hash at a specific height.
     *
     * @param height Block height
     * @return Filter hash, or null hash if not found
     */
    uint256 GetFilterHash(int32_t height) const;

    /**
     * Get a range of filter headers (for getcfheaders message).
     *
     * @param startHeight Start height (inclusive)
     * @param stopHeight Stop height (inclusive)
     * @return Vector of (filterHash, filterHeader) pairs
     */
    std::vector<std::pair<uint256, uint256>> GetFilterHeaders(int32_t startHeight,
                                                               int32_t stopHeight) const;

    /**
     * Get best indexed block height.
     */
    int32_t GetBestBlockHeight() const;

    /**
     * Get best indexed block hash.
     */
    uint256 GetBestBlockHash() const;

    /**
     * Get filter type.
     */
    FilterType GetFilterType() const { return m_filterType; }

    /**
     * Get index statistics.
     */
    BlockFilterIndexStats GetStats() const;

    /**
     * Flush pending writes to disk.
     */
    void Flush();

    /**
     * Lookup a block hash for a given height (set by external chainstate).
     *
     * This callback must be set for GetFilter(blockHash) to work.
     */
    using HeightLookupFn = std::function<int32_t(const uint256&)>;
    void SetHeightLookup(HeightLookupFn fn) { m_heightLookup = std::move(fn); }

private:
    // Database key prefixes
    static constexpr uint8_t DB_FILTER = 'F';     // Filter data
    static constexpr uint8_t DB_HEADER = 'H';     // Filter hash + header
    static constexpr uint8_t DB_BEST = 'B';       // Best block info

    /**
     * Make key for filter data.
     */
    std::vector<uint8_t> MakeFilterKey(int32_t height) const;

    /**
     * Make key for filter header.
     */
    std::vector<uint8_t> MakeHeaderKey(int32_t height) const;

    /**
     * Make key for best block info.
     */
    std::vector<uint8_t> MakeBestKey() const;

    /**
     * Load best block info from database.
     */
    void LoadBestBlock();

    /**
     * Save best block info to database.
     */
    void SaveBestBlock(const uint256& hash, int32_t height);

    FilterType m_filterType;
    bool m_useMemoryDb{false};
    bool m_initialized{false};

    std::unique_ptr<storage::IDatabase> m_db;
    std::filesystem::path m_indexDir;
    mutable std::shared_mutex m_mutex;

    // Cached best block info
    int32_t m_bestHeight{-1};
    uint256 m_bestBlockHash;

    // External callback for hash->height lookup
    HeightLookupFn m_heightLookup;
};

// ============================================================================
// Global Instance Management
// ============================================================================

/**
 * Get the global basic filter index.
 */
BlockFilterIndexDB& GetBasicBlockFilterIndex();

/**
 * Initialize the global basic filter index.
 *
 * @param datadir Data directory
 * @param useMemoryDb Use in-memory database (for testing)
 * @return true on success
 */
bool InitializeBlockFilterIndex(const std::filesystem::path& datadir,
                                 bool useMemoryDb = false);

/**
 * Shutdown the global block filter index.
 */
void ShutdownBlockFilterIndex();

/**
 * Check if the global block filter index is enabled and initialized.
 */
bool IsBlockFilterIndexEnabled();

} // namespace blockfilter

#endif // INTCOIN_BLOCKFILTER_BLOCKFILTERINDEX_H
