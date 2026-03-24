// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_STORAGE_BLOCKSTORE_H
#define INTCOIN_STORAGE_BLOCKSTORE_H

#include <primitives/block.h>
#include <primitives/uint256.h>
#include <storage/db.h>

#include <filesystem>
#include <memory>
#include <optional>
#include <shared_mutex>
#include <vector>

namespace storage {

/**
 * Block location in a block file.
 */
struct BlockLocation {
    int32_t nFile{-1};        // Block file number
    uint32_t nPos{0};         // Position in file
    uint32_t nSize{0};        // Serialized block size

    bool IsNull() const { return nFile < 0; }
    void SetNull() { nFile = -1; nPos = 0; nSize = 0; }

    SERIALIZE_METHODS(BlockLocation, obj)
    {
        READWRITE(obj.nFile, obj.nPos, obj.nSize);
    }
};

/**
 * Undo data for a block (for reorgs).
 *
 * Includes SHA256 checksum for integrity verification.
 */
struct BlockUndo {
    std::vector<std::vector<uint8_t>> vtxundo;  // Serialized spent outputs

    SERIALIZE_METHODS(BlockUndo, obj)
    {
        READWRITE(obj.vtxundo);
    }

    /**
     * Calculate checksum of undo data.
     */
    uint256 GetChecksum() const;
};

/**
 * Undo data wrapper with checksum.
 *
 * Version 2 format includes:
 * - 4 bytes: version (0x02)
 * - 4 bytes: undo data size
 * - N bytes: serialized BlockUndo
 * - 32 bytes: SHA256 checksum
 */
struct UndoDataWrapper {
    static constexpr uint32_t VERSION_WITH_CHECKSUM = 2;
    static constexpr uint32_t VERSION_LEGACY = 1;

    uint32_t version{VERSION_WITH_CHECKSUM};
    BlockUndo undo;
    uint256 checksum;

    /**
     * Serialize with checksum.
     */
    template<typename Stream>
    void Serialize(Stream& s) const
    {
        ::Serialize(s, version);
        ::Serialize(s, undo);
        ::Serialize(s, undo.GetChecksum());
    }

    /**
     * Deserialize and verify checksum.
     *
     * @throws std::runtime_error if checksum doesn't match
     */
    template<typename Stream>
    void Unserialize(Stream& s)
    {
        ::Unserialize(s, version);
        ::Unserialize(s, undo);

        if (version >= VERSION_WITH_CHECKSUM) {
            ::Unserialize(s, checksum);
            uint256 computed = undo.GetChecksum();
            if (checksum != computed) {
                throw std::runtime_error("Undo data checksum mismatch");
            }
        }
    }
};

/**
 * Block file info.
 */
struct BlockFileInfo {
    int32_t nFile{0};           // File number
    uint32_t nSize{0};          // Current file size
    uint32_t nBlocks{0};        // Number of blocks
    int64_t nTimeFirst{0};      // Earliest block time
    int64_t nTimeLast{0};       // Latest block time
    int32_t nHeightFirst{0};    // Lowest block height
    int32_t nHeightLast{0};     // Highest block height
    int64_t nLastAccess{0};     // Last access time (for LRU)
    bool pruned{false};         // Whether this file has been pruned

    void AddBlock(int32_t height, int64_t time)
    {
        if (nBlocks == 0 || height < nHeightFirst) {
            nHeightFirst = height;
            nTimeFirst = time;
        }
        if (nBlocks == 0 || height > nHeightLast) {
            nHeightLast = height;
            nTimeLast = time;
        }
        ++nBlocks;
    }

    /**
     * Check if this file can be pruned.
     *
     * A file can be pruned if all its blocks are below the prune height
     * and we have the undo data for any blocks that might need to be
     * disconnected during a reorg.
     */
    bool CanPrune(int32_t pruneHeight) const {
        return !pruned && nHeightLast < pruneHeight;
    }

    SERIALIZE_METHODS(BlockFileInfo, obj)
    {
        READWRITE(obj.nFile, obj.nSize, obj.nBlocks);
        READWRITE(obj.nTimeFirst, obj.nTimeLast);
        READWRITE(obj.nHeightFirst, obj.nHeightLast);
        READWRITE(obj.nLastAccess, obj.pruned);
    }
};

/**
 * Constants for block storage.
 */
static constexpr size_t MAX_BLOCKFILE_SIZE = 128 * 1024 * 1024;  // 128 MiB
static constexpr size_t BLOCKFILE_CHUNK_SIZE = 16 * 1024 * 1024; // 16 MiB
static constexpr const char* BLOCKS_DIR = "blocks";
static constexpr const char* BLOCK_FILE_PREFIX = "blk";
static constexpr const char* UNDO_FILE_PREFIX = "rev";

/**
 * SECURITY: Maximum undo data size per block.
 *
 * Undo data contains serialized spent outputs. Even for a block with
 * maximum transactions, undo data should not exceed 4MB:
 * - ~4000 transactions per block (at 1MB block size)
 * - ~2 inputs per transaction average
 * - ~500 bytes per serialized Coin
 * = ~4MB maximum
 *
 * This limit prevents memory exhaustion from corrupted/malicious undo files.
 */
static constexpr size_t MAX_UNDO_DATA_SIZE = 4 * 1024 * 1024;  // 4 MiB

/**
 * SECURITY: Maximum reasonable file number.
 *
 * At 128MB per file and 2-minute blocks with ~1KB average block size,
 * we'd need ~100,000 years to reach 1 million files. This limit prevents
 * path traversal attacks and catches corrupted file numbers.
 */
static constexpr int32_t MAX_BLOCK_FILE_NUMBER = 1000000;

/**
 * Block store interface.
 *
 * Stores blocks in flat files (blkNNNNN.dat) with an index database.
 */
class IBlockStore {
public:
    virtual ~IBlockStore() = default;

    /**
     * Initialize block store.
     *
     * @param datadir  Data directory path
     * @return true on success
     */
    virtual bool Init(const std::filesystem::path& datadir) = 0;

    /**
     * Shutdown block store.
     */
    virtual void Shutdown() = 0;

    /**
     * Store a block.
     *
     * @param block  Block to store
     * @param height  Block height
     * @param location  Output: where the block was stored
     * @return true on success
     */
    virtual bool WriteBlock(const CBlock& block, int32_t height, BlockLocation& location) = 0;

    /**
     * Read a block.
     *
     * @param location  Block location
     * @param block  Output: the block
     * @return true on success
     */
    virtual bool ReadBlock(const BlockLocation& location, CBlock& block) const = 0;

    /**
     * Store undo data.
     *
     * @param hash  Block hash
     * @param undo  Undo data
     * @return true on success
     */
    virtual bool WriteUndo(const uint256& hash, const BlockUndo& undo) = 0;

    /**
     * Read undo data.
     *
     * @param hash  Block hash
     * @param undo  Output: undo data
     * @return true on success
     */
    virtual bool ReadUndo(const uint256& hash, BlockUndo& undo) const = 0;

    /**
     * Check if a block exists.
     */
    virtual bool HasBlock(const uint256& hash) const = 0;

    /**
     * Get block location by hash.
     */
    virtual std::optional<BlockLocation> GetBlockLocation(const uint256& hash) const = 0;

    /**
     * Set block location (for index).
     */
    virtual bool SetBlockLocation(const uint256& hash, const BlockLocation& location) = 0;

    /**
     * Get current block file info.
     */
    virtual BlockFileInfo GetFileInfo(int32_t fileNumber) const = 0;

    /**
     * Get total number of block files.
     */
    virtual int32_t GetFileCount() const = 0;

    /**
     * Get total size of all block files.
     */
    virtual uint64_t GetTotalSize() const = 0;

    /**
     * Flush pending writes.
     */
    virtual void Flush() = 0;

    // =========================================================================
    // Pruning Support
    // =========================================================================

    /**
     * Prune block files up to the given height.
     *
     * Deletes block data files that only contain blocks below pruneHeight.
     * Undo files are kept for blocks that might be disconnected during reorg.
     *
     * @param pruneHeight  Prune blocks below this height
     * @param keepBlocks   Number of recent blocks to keep (min 288 for reorg safety)
     * @return Number of files pruned
     */
    virtual int32_t PruneBlockFiles(int32_t pruneHeight, int32_t keepBlocks = 288) { return 0; }

    /**
     * Get list of files that can be pruned.
     */
    virtual std::vector<int32_t> GetPrunableFiles(int32_t pruneHeight) const { return {}; }

    /**
     * Get total size of prunable files.
     */
    virtual uint64_t GetPrunableSize(int32_t pruneHeight) const { return 0; }

    /**
     * Check if a block file has been pruned.
     */
    virtual bool IsPruned(int32_t fileNumber) const { return false; }

    /**
     * Get the prune target (maximum disk space to use).
     * Returns 0 if pruning is disabled.
     */
    virtual uint64_t GetPruneTarget() const { return 0; }

    /**
     * Set the prune target.
     *
     * @param target  Maximum disk space in bytes (0 to disable)
     */
    virtual void SetPruneTarget(uint64_t target) {}

    /**
     * Get the IBD-aware effective prune target.
     *
     * During Initial Block Download (IBD), returns an increased prune target
     * (base target * 1.10) to reduce prune frequency and improve dbcache
     * effectiveness. This reduces disk I/O that would negate caching benefits.
     *
     * After IBD completes, returns the base prune target.
     *
     * @return Effective prune target considering IBD state
     */
    virtual uint64_t GetEffectivePruneTarget() const { return GetPruneTarget(); }
};

/**
 * Block store implementation.
 *
 * Thread Safety:
 *   All public methods are thread-safe. Uses a shared_mutex (m_mutex):
 *   - Read operations acquire shared locks
 *   - Write operations acquire unique locks
 *
 *   Private methods assume the caller holds the appropriate lock.
 *   Methods ending in "Unlocked" require caller to hold m_mutex.
 *
 * Lock Ordering:
 *   This class should be locked AFTER ChainStateManager::m_mutex.
 *   See ChainStateManager documentation for full ordering.
 */
class BlockStore : public IBlockStore {
public:
    /**
     * Construct a block store.
     *
     * @param useMemoryDb  If true, use in-memory database (for testing).
     *                     If false, use LevelDB for persistent storage.
     */
    explicit BlockStore(bool useMemoryDb = false);
    ~BlockStore() override;

    bool Init(const std::filesystem::path& datadir) override;
    void Shutdown() override;

    bool WriteBlock(const CBlock& block, int32_t height, BlockLocation& location) override;
    bool ReadBlock(const BlockLocation& location, CBlock& block) const override;

    bool WriteUndo(const uint256& hash, const BlockUndo& undo) override;
    bool ReadUndo(const uint256& hash, BlockUndo& undo) const override;

    bool HasBlock(const uint256& hash) const override;
    std::optional<BlockLocation> GetBlockLocation(const uint256& hash) const override;
    bool SetBlockLocation(const uint256& hash, const BlockLocation& location) override;

    BlockFileInfo GetFileInfo(int32_t fileNumber) const override;
    int32_t GetFileCount() const override;
    uint64_t GetTotalSize() const override;

    void Flush() override;

    // Pruning support
    int32_t PruneBlockFiles(int32_t pruneHeight, int32_t keepBlocks = 288) override;
    std::vector<int32_t> GetPrunableFiles(int32_t pruneHeight) const override;
    uint64_t GetPrunableSize(int32_t pruneHeight) const override;
    bool IsPruned(int32_t fileNumber) const override;
    uint64_t GetPruneTarget() const override { return m_pruneTarget; }
    void SetPruneTarget(uint64_t target) override { m_pruneTarget = target; }
    uint64_t GetEffectivePruneTarget() const override;

private:
    std::filesystem::path GetBlockFilePath(int32_t fileNumber) const;
    std::filesystem::path GetUndoFilePath(int32_t fileNumber) const;
    bool AllocateFileSpace(int32_t fileNumber, size_t minSize);
    std::optional<BlockLocation> GetBlockLocationUnlocked(const uint256& hash) const;

    std::filesystem::path m_blocksDir;
    std::unique_ptr<IDatabase> m_db;
    mutable std::shared_mutex m_mutex;

    int32_t m_lastFileNumber{0};
    std::map<int32_t, BlockFileInfo> m_fileInfoCache;
    bool m_initialized{false};
    bool m_useMemoryDb{false};
    uint64_t m_pruneTarget{0};  // Pruning target in bytes (0 = disabled)
};

/**
 * In-memory block store (for testing).
 */
class MemoryBlockStore : public IBlockStore {
public:
    MemoryBlockStore() = default;
    ~MemoryBlockStore() override = default;

    bool Init(const std::filesystem::path& datadir) override;
    void Shutdown() override;

    bool WriteBlock(const CBlock& block, int32_t height, BlockLocation& location) override;
    bool ReadBlock(const BlockLocation& location, CBlock& block) const override;

    bool WriteUndo(const uint256& hash, const BlockUndo& undo) override;
    bool ReadUndo(const uint256& hash, BlockUndo& undo) const override;

    bool HasBlock(const uint256& hash) const override;
    std::optional<BlockLocation> GetBlockLocation(const uint256& hash) const override;
    bool SetBlockLocation(const uint256& hash, const BlockLocation& location) override;

    BlockFileInfo GetFileInfo(int32_t fileNumber) const override;
    int32_t GetFileCount() const override;
    uint64_t GetTotalSize() const override;

    void Flush() override {}

private:
    mutable std::mutex m_mutex;
    std::map<uint256, std::vector<uint8_t>> m_blocks;   // hash -> serialized block
    std::map<uint256, BlockLocation> m_locations;       // hash -> location
    std::map<uint256, BlockUndo> m_undos;              // hash -> undo data
    bool m_initialized{false};
};

/**
 * Create a block store.
 *
 * @param type  "disk" or "memory"
 */
std::unique_ptr<IBlockStore> CreateBlockStore(const std::string& type = "disk");

} // namespace storage

#endif // INTCOIN_STORAGE_BLOCKSTORE_H
