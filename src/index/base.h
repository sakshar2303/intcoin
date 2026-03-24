// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_INDEX_BASE_H
#define INTCOIN_INDEX_BASE_H

#include <primitives/block.h>
#include <primitives/uint256.h>
#include <storage/db.h>

#include <atomic>
#include <condition_variable>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

// Forward declarations
namespace storage {
class ChainStateManager;
class CBlockIndex;
}

namespace indexing {

/**
 * State of an index.
 */
enum class IndexState {
    INITIALIZING,  // Starting up, not yet syncing
    SYNCING,       // Catching up to chain tip
    SYNCED,        // Fully synced with chain tip
    INDEX_ERROR    // Fatal error, index stopped (renamed to avoid Windows ERROR macro)
};

/**
 * Convert IndexState to string.
 */
const char* IndexStateToString(IndexState state);

/**
 * Base class for blockchain indexes.
 *
 * Provides common infrastructure for building indexes over the blockchain:
 * - Background sync thread that catches up to chain tip
 * - LevelDB storage for index data
 * - Block connection/disconnection notifications
 * - Clean shutdown with interrupt support
 *
 * Subclasses implement the actual indexing logic by overriding:
 * - GetName() - Index name for logging
 * - CustomInit() - One-time initialization
 * - WriteBlock() - Index a new block
 * - Rewind() - Handle chain reorganization
 *
 * Thread Safety:
 *   The base class manages thread safety for state transitions and
 *   sync thread coordination. Subclasses are responsible for their
 *   own data structure synchronization if needed.
 *
 * Usage:
 *   1. Create index instance
 *   2. Call Start(chainstate) to begin syncing
 *   3. Node calls BlockConnected()/BlockDisconnected() on chain updates
 *   4. Call Stop() on shutdown
 */
class BaseIndex {
public:
    BaseIndex();
    virtual ~BaseIndex();

    // Non-copyable
    BaseIndex(const BaseIndex&) = delete;
    BaseIndex& operator=(const BaseIndex&) = delete;

    // =========================================================================
    // Public Interface
    // =========================================================================

    /**
     * Start the index.
     *
     * Initializes the index database and starts the sync thread.
     * The sync thread will catch up to the current chain tip.
     *
     * @param chainstate  Reference to the chain state manager
     * @param datadir     Data directory for index storage
     * @return true on success
     */
    bool Start(storage::ChainStateManager& chainstate,
               const std::filesystem::path& datadir);

    /**
     * Stop the index.
     *
     * Signals the sync thread to stop and waits for it to finish.
     * Flushes any pending data to disk.
     */
    void Stop();

    /**
     * Get the current state of the index.
     */
    IndexState GetState() const { return m_state.load(); }

    /**
     * Check if the index is fully synced.
     */
    bool IsSynced() const { return m_state.load() == IndexState::SYNCED; }

    /**
     * Get the best block height indexed.
     *
     * @return Height of the last indexed block, or -1 if none
     */
    int GetBestBlockHeight() const;

    /**
     * Get the best block hash indexed.
     *
     * @return Hash of the last indexed block, or null hash if none
     */
    uint256 GetBestBlockHash() const;

    /**
     * Notification that a block was connected to the chain.
     *
     * Called by the node when a new block is connected. If the index
     * is synced, this immediately indexes the block. Otherwise, it
     * wakes the sync thread.
     *
     * @param block   The connected block
     * @param height  Height of the block
     */
    void BlockConnected(const CBlock& block, int height);

    /**
     * Notification that a block was disconnected (reorg).
     *
     * Called by the node during a chain reorganization. The index
     * rewinds to handle the disconnected block.
     *
     * @param block   The disconnected block
     * @param height  Height of the block that was disconnected
     */
    void BlockDisconnected(const CBlock& block, int height);

    /**
     * Get sync progress as a fraction [0.0, 1.0].
     *
     * @return Progress value, or 1.0 if synced
     */
    double GetProgress() const;

protected:
    // =========================================================================
    // Methods for Subclasses to Override
    // =========================================================================

    /**
     * Get the name of this index (for logging).
     */
    virtual std::string GetName() const = 0;

    /**
     * Get the subdirectory name for this index's database.
     *
     * Default implementation uses GetName() in lowercase.
     */
    virtual std::string GetDBName() const;

    /**
     * Perform custom initialization.
     *
     * Called once during Start() before the sync thread begins.
     * The database is already open when this is called.
     *
     * @return true on success
     */
    virtual bool CustomInit() { return true; }

    /**
     * Index a single block.
     *
     * Called for each block in sequence from sync thread or BlockConnected().
     *
     * @param block   The block to index
     * @param height  Height of the block
     * @return true on success
     */
    virtual bool WriteBlock(const CBlock& block, int height) = 0;

    /**
     * Handle chain reorganization by rewinding to a height.
     *
     * Called when blocks are disconnected. The index must remove
     * any data for blocks above the given height.
     *
     * @param height  Height to rewind to (blocks above this are invalid)
     * @return true on success
     */
    virtual bool Rewind(int height) = 0;

    /**
     * Custom shutdown cleanup.
     *
     * Called during Stop() before the database is closed.
     */
    virtual void CustomShutdown() {}

    // =========================================================================
    // Protected Utilities
    // =========================================================================

    /**
     * Get the database for subclass use.
     */
    storage::IDatabase* GetDB() { return m_db.get(); }
    const storage::IDatabase* GetDB() const { return m_db.get(); }

    /**
     * Get the chain state manager.
     */
    storage::ChainStateManager* GetChainState() { return m_chainstate; }
    const storage::ChainStateManager* GetChainState() const { return m_chainstate; }

    /**
     * Log a message with index name prefix.
     *
     * @param level    Log level
     * @param message  Message to log
     */
    void LogIndex(const std::string& message) const;
    void LogIndexError(const std::string& message) const;
    void LogIndexDebug(const std::string& message) const;

private:
    // =========================================================================
    // Internal Implementation
    // =========================================================================

    /**
     * Sync thread main loop.
     *
     * Catches up to chain tip, then waits for notifications.
     */
    void SyncLoop();

    /**
     * Process blocks from current height to chain tip.
     *
     * @return true if sync completed successfully
     */
    bool SyncToTip();

    /**
     * Initialize the database.
     *
     * @param datadir  Data directory for index storage
     * @return true on success
     */
    bool InitDB(const std::filesystem::path& datadir);

    /**
     * Load best block from database.
     *
     * @return true if loaded successfully (or no data yet)
     */
    bool LoadBestBlock();

    /**
     * Save best block to database.
     *
     * @return true on success
     */
    bool SaveBestBlock();

    /**
     * Set the index state.
     */
    void SetState(IndexState state);

    /**
     * Wake the sync thread.
     */
    void WakeSyncThread();

    // State
    std::atomic<IndexState> m_state{IndexState::INITIALIZING};
    std::atomic<bool> m_stop_requested{false};

    // Cached name to avoid calling pure virtual GetName() during destruction
    std::string m_cached_name;

    // Best block tracking
    mutable std::mutex m_best_block_mutex;
    int m_best_block_height{-1};
    uint256 m_best_block_hash;

    // Chain state reference (not owned)
    storage::ChainStateManager* m_chainstate{nullptr};

    // Database
    std::unique_ptr<storage::IDatabase> m_db;
    std::filesystem::path m_datadir;

    // Sync thread
    std::thread m_sync_thread;
    std::mutex m_sync_mutex;
    std::condition_variable m_sync_cv;

    // Database keys
    static constexpr const char* DB_KEY_BEST_HEIGHT = "B";
    static constexpr const char* DB_KEY_BEST_HASH = "H";
};

/**
 * Interface for index manager registration.
 *
 * Indexes can register with the node to receive block notifications.
 */
class IIndexManager {
public:
    virtual ~IIndexManager() = default;

    /**
     * Register an index to receive block notifications.
     */
    virtual void RegisterIndex(BaseIndex* index) = 0;

    /**
     * Unregister an index.
     */
    virtual void UnregisterIndex(BaseIndex* index) = 0;

    /**
     * Get all registered indexes.
     */
    virtual std::vector<BaseIndex*> GetIndexes() const = 0;
};

} // namespace indexing

#endif // INTCOIN_INDEX_BASE_H
