// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <index/base.h>

#include <storage/chainstate.h>
#include <util/logging.h>

#include <algorithm>
#include <chrono>

namespace indexing {

const char* IndexStateToString(IndexState state) {
    switch (state) {
        case IndexState::INITIALIZING: return "initializing";
        case IndexState::SYNCING:      return "syncing";
        case IndexState::SYNCED:       return "synced";
        case IndexState::INDEX_ERROR:        return "error";
    }
    return "unknown";
}

// ============================================================================
// BaseIndex Implementation
// ============================================================================

BaseIndex::BaseIndex() = default;

BaseIndex::~BaseIndex() {
    // Ensure stopped before destruction
    // Note: GetName() is pure virtual and the derived class has already been destroyed,
    // so logging methods use m_cached_name instead.
    if (m_sync_thread.joinable()) {
        // Signal stop
        {
            std::lock_guard<std::mutex> lock(m_sync_mutex);
            m_stop_requested = true;
        }
        m_sync_cv.notify_one();

        // Wait for thread
        m_sync_thread.join();

        // Save state silently (logging disabled during destruction)
        SaveBestBlock();
        if (m_db) {
            m_db->Close();
        }
    }
}

bool BaseIndex::Start(storage::ChainStateManager& chainstate,
                      const std::filesystem::path& datadir) {
    // Cache name immediately to avoid calling pure virtual during destruction
    m_cached_name = GetName();

    LogIndex("Starting index");

    m_chainstate = &chainstate;
    m_datadir = datadir;

    // Initialize database
    if (!InitDB(datadir)) {
        LogIndexError("Failed to initialize database");
        SetState(IndexState::INDEX_ERROR);
        return false;
    }

    // Load best block from database
    if (!LoadBestBlock()) {
        LogIndexError("Failed to load best block");
        SetState(IndexState::INDEX_ERROR);
        return false;
    }

    // Call subclass initialization
    if (!CustomInit()) {
        LogIndexError("Custom initialization failed");
        SetState(IndexState::INDEX_ERROR);
        return false;
    }

    // Start sync thread
    // lgtm [cpp/unsafe-use-of-this] - Safe: Stop() joins the thread in destructor,
    // guaranteeing `this` outlives the thread. See ~BaseIndex() and Stop().
    m_stop_requested = false;
    m_sync_thread = std::thread(&BaseIndex::SyncLoop, this);

    return true;
}

void BaseIndex::Stop() {
    if (!m_sync_thread.joinable()) {
        return;
    }

    LogIndex("Stopping index");

    // Signal stop
    {
        std::lock_guard<std::mutex> lock(m_sync_mutex);
        m_stop_requested = true;
    }
    m_sync_cv.notify_one();

    // Wait for thread to finish
    if (m_sync_thread.joinable()) {
        m_sync_thread.join();
    }

    // Custom shutdown
    CustomShutdown();

    // Save state and close database
    SaveBestBlock();
    if (m_db) {
        m_db->Close();
    }

    LogIndex("Index stopped");
}

int BaseIndex::GetBestBlockHeight() const {
    std::lock_guard<std::mutex> lock(m_best_block_mutex);
    return m_best_block_height;
}

uint256 BaseIndex::GetBestBlockHash() const {
    std::lock_guard<std::mutex> lock(m_best_block_mutex);
    return m_best_block_hash;
}

void BaseIndex::BlockConnected(const CBlock& block, int height) {
    // If synced, directly index the block
    if (m_state.load() == IndexState::SYNCED) {
        // Verify this is the expected next block
        {
            std::lock_guard<std::mutex> lock(m_best_block_mutex);
            if (height != m_best_block_height + 1) {
                // Out of order, need to resync
                LogIndex("Block " + std::to_string(height) +
                         " received out of order (expected " +
                         std::to_string(m_best_block_height + 1) + "), resyncing");
                SetState(IndexState::SYNCING);
                WakeSyncThread();
                return;
            }
        }

        // Index the block
        if (!WriteBlock(block, height)) {
            LogIndexError("Failed to write block " + std::to_string(height));
            SetState(IndexState::INDEX_ERROR);
            return;
        }

        // Update best block
        {
            std::lock_guard<std::mutex> lock(m_best_block_mutex);
            m_best_block_height = height;
            m_best_block_hash = block.GetHash();
        }

        // Persist periodically (every 1000 blocks or immediately for new tips)
        if (height % 1000 == 0) {
            SaveBestBlock();
        }
    } else {
        // Wake sync thread to process
        WakeSyncThread();
    }
}

void BaseIndex::BlockDisconnected(const CBlock& block, int height) {
    // Rewind the index
    int rewindHeight = height - 1;

    LogIndex("Block disconnected at height " + std::to_string(height) +
             ", rewinding to " + std::to_string(rewindHeight));

    if (!Rewind(rewindHeight)) {
        LogIndexError("Failed to rewind to height " + std::to_string(rewindHeight));
        SetState(IndexState::INDEX_ERROR);
        return;
    }

    // Update best block
    {
        std::lock_guard<std::mutex> lock(m_best_block_mutex);
        m_best_block_height = rewindHeight;
        // Hash will be updated on next sync
        m_best_block_hash.SetNull();
    }

    // Need to resync to get correct hash
    SetState(IndexState::SYNCING);
    WakeSyncThread();
}

double BaseIndex::GetProgress() const {
    if (m_state.load() == IndexState::SYNCED) {
        return 1.0;
    }

    if (!m_chainstate) {
        return 0.0;
    }

    int chainHeight = m_chainstate->ActiveHeight();
    if (chainHeight <= 0) {
        return 0.0;
    }

    int indexHeight = GetBestBlockHeight();
    if (indexHeight < 0) {
        return 0.0;
    }

    return std::min(1.0, static_cast<double>(indexHeight) / chainHeight);
}

std::string BaseIndex::GetDBName() const {
    // Use cached name if available (set in Start()), otherwise call GetName()
    // This is safe because GetDBName() is only called during Start() before
    // the name is cached, or from InitDB() which is called from Start()
    std::string name = m_cached_name.empty() ? GetName() : m_cached_name;
    // Convert to lowercase
    std::transform(name.begin(), name.end(), name.begin(),
                   [](unsigned char c) { return std::tolower(c); });
    return name;
}

void BaseIndex::LogIndex(const std::string& message) const {
    // Use cached name to avoid calling pure virtual GetName() during destruction
    const std::string& name = m_cached_name.empty() ? "Index" : m_cached_name;
    LOG_INFO(logging::Category::DB, "[" + name + "] " + message);
}

void BaseIndex::LogIndexError(const std::string& message) const {
    // Use cached name to avoid calling pure virtual GetName() during destruction
    const std::string& name = m_cached_name.empty() ? "Index" : m_cached_name;
    LOG_ERROR(logging::Category::DB, "[" + name + "] " + message);
}

void BaseIndex::LogIndexDebug(const std::string& message) const {
    // Use cached name to avoid calling pure virtual GetName() during destruction
    const std::string& name = m_cached_name.empty() ? "Index" : m_cached_name;
    LOG_DEBUG(logging::Category::DB, "[" + name + "] " + message);
}

void BaseIndex::SyncLoop() {
    LogIndex("Sync thread started");
    SetState(IndexState::SYNCING);

    while (!m_stop_requested.load()) {
        // Try to sync to tip
        bool synced = SyncToTip();

        if (m_stop_requested.load()) {
            break;
        }

        if (synced) {
            SetState(IndexState::SYNCED);
            LogIndex("Index synced to height " + std::to_string(GetBestBlockHeight()));
        }

        // Wait for notification or timeout
        std::unique_lock<std::mutex> lock(m_sync_mutex);
        m_sync_cv.wait_for(lock, std::chrono::seconds(10), [this] {
            return m_stop_requested.load() ||
                   m_state.load() != IndexState::SYNCED;
        });
    }

    LogIndex("Sync thread exiting");
}

bool BaseIndex::SyncToTip() {
    if (!m_chainstate) {
        return false;
    }

    int chainHeight = m_chainstate->ActiveHeight();
    int startHeight = GetBestBlockHeight() + 1;

    // Already synced?
    if (startHeight > chainHeight) {
        return true;
    }

    LogIndex("Syncing from height " + std::to_string(startHeight) +
             " to " + std::to_string(chainHeight));

    auto startTime = std::chrono::steady_clock::now();
    int blocksProcessed = 0;

    for (int height = startHeight; height <= chainHeight && !m_stop_requested.load(); ++height) {
        // Get block at height
        const storage::CBlockIndex* pindex = m_chainstate->ActiveChain()[height];
        if (!pindex) {
            LogIndexError("Failed to get block index at height " + std::to_string(height));
            return false;
        }

        // Read block from disk
        CBlock block;
        if (!m_chainstate->GetBlockStore().ReadBlock(pindex->location, block)) {
            LogIndexError("Failed to read block at height " + std::to_string(height));
            return false;
        }

        // Index the block
        if (!WriteBlock(block, height)) {
            LogIndexError("Failed to write block at height " + std::to_string(height));
            return false;
        }

        // Update best block
        {
            std::lock_guard<std::mutex> lock(m_best_block_mutex);
            m_best_block_height = height;
            m_best_block_hash = block.GetHash();
        }

        ++blocksProcessed;

        // Log progress periodically
        if (blocksProcessed % 10000 == 0) {
            auto elapsed = std::chrono::steady_clock::now() - startTime;
            auto elapsedSec = std::chrono::duration_cast<std::chrono::seconds>(elapsed).count();
            double rate = elapsedSec > 0 ? static_cast<double>(blocksProcessed) / elapsedSec : 0;

            LogIndex("Progress: height " + std::to_string(height) +
                     "/" + std::to_string(chainHeight) +
                     " (" + std::to_string(static_cast<int>(GetProgress() * 100)) + "%)" +
                     ", " + std::to_string(static_cast<int>(rate)) + " blocks/sec");

            // Persist progress
            SaveBestBlock();
        }

        // Check if chain tip changed (new blocks arrived)
        int newChainHeight = m_chainstate->ActiveHeight();
        if (newChainHeight > chainHeight) {
            chainHeight = newChainHeight;
        }
    }

    // Final persist
    SaveBestBlock();

    if (blocksProcessed > 0) {
        auto elapsed = std::chrono::steady_clock::now() - startTime;
        auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count();
        LogIndex("Synced " + std::to_string(blocksProcessed) + " blocks in " +
                 std::to_string(elapsedMs) + "ms");
    }

    return !m_stop_requested.load();
}

bool BaseIndex::InitDB(const std::filesystem::path& datadir) {
    // Create index subdirectory
    std::filesystem::path indexDir = datadir / "indexes" / GetDBName();

    try {
        std::filesystem::create_directories(indexDir);
    } catch (const std::filesystem::filesystem_error& e) {
        LogIndexError("Failed to create directory: " + std::string(e.what()));
        return false;
    }

    // Create database
    m_db = storage::CreateDatabase("leveldb");
    if (!m_db) {
        // Fall back to memory database for testing
        m_db = storage::CreateDatabase("memory");
        if (!m_db) {
            return false;
        }
        LogIndex("Warning: Using in-memory database");
    }

    // Open database
    storage::DBOptions opts;
    opts.create_if_missing = true;
    opts.obfuscate = true;  // Privacy

    auto err = m_db->Open(indexDir.string(), opts);
    if (err != storage::DBError::OK) {
        LogIndexError("Failed to open database: " + std::string(storage::DBErrorString(err)));
        return false;
    }

    LogIndex("Database opened at " + indexDir.string());
    return true;
}

bool BaseIndex::LoadBestBlock() {
    if (!m_db || !m_db->IsOpen()) {
        return false;
    }

    // Load height
    std::vector<uint8_t> heightData;
    auto err = m_db->Get(storage::ToSpan(DB_KEY_BEST_HEIGHT), heightData);

    if (err == storage::DBError::NOT_FOUND) {
        // No data yet, start from genesis
        std::lock_guard<std::mutex> lock(m_best_block_mutex);
        m_best_block_height = -1;
        m_best_block_hash.SetNull();
        return true;
    }

    if (err != storage::DBError::OK) {
        return false;
    }

    if (heightData.size() != sizeof(int32_t)) {
        LogIndexError("Invalid height data size");
        return false;
    }

    // Load hash
    std::vector<uint8_t> hashData;
    err = m_db->Get(storage::ToSpan(DB_KEY_BEST_HASH), hashData);

    if (err != storage::DBError::OK || hashData.size() != 32) {
        LogIndexError("Failed to load best block hash");
        return false;
    }

    // Parse data
    int32_t height;
    std::memcpy(&height, heightData.data(), sizeof(height));

    uint256 hash;
    std::memcpy(hash.begin(), hashData.data(), 32);

    // Update state
    {
        std::lock_guard<std::mutex> lock(m_best_block_mutex);
        m_best_block_height = height;
        m_best_block_hash = hash;
    }

    LogIndex("Loaded best block: height=" + std::to_string(height) +
             ", hash=" + hash.ToString().substr(0, 16) + "...");

    return true;
}

bool BaseIndex::SaveBestBlock() {
    if (!m_db || !m_db->IsOpen()) {
        return false;
    }

    int32_t height;
    uint256 hash;

    {
        std::lock_guard<std::mutex> lock(m_best_block_mutex);
        height = m_best_block_height;
        hash = m_best_block_hash;
    }

    if (height < 0) {
        return true;  // Nothing to save
    }

    // Create batch for atomic write
    auto batch = m_db->NewBatch();

    // Write height
    std::vector<uint8_t> heightData(sizeof(int32_t));
    std::memcpy(heightData.data(), &height, sizeof(height));
    batch->Put(storage::ToSpan(DB_KEY_BEST_HEIGHT), heightData);

    // Write hash
    std::vector<uint8_t> hashData(hash.begin(), hash.end());
    batch->Put(storage::ToSpan(DB_KEY_BEST_HASH), hashData);

    auto err = m_db->Write(*batch, true);  // sync write
    if (err != storage::DBError::OK) {
        LogIndexError("Failed to save best block");
        return false;
    }

    return true;
}

void BaseIndex::SetState(IndexState state) {
    IndexState oldState = m_state.exchange(state);
    if (oldState != state) {
        LogIndexDebug("State changed: " + std::string(IndexStateToString(oldState)) +
                      " -> " + std::string(IndexStateToString(state)));
    }
}

void BaseIndex::WakeSyncThread() {
    m_sync_cv.notify_one();
}

} // namespace indexing
