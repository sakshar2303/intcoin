// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <blockfilter/blockfilterindex.h>

#include <util/logging.h>
#include <util/serialize.h>

#include <cstring>

namespace blockfilter {

// ============================================================================
// BlockFilterIndexDB Implementation
// ============================================================================

BlockFilterIndexDB::BlockFilterIndexDB(FilterType type, bool useMemoryDb)
    : m_filterType(type)
    , m_useMemoryDb(useMemoryDb)
{
}

BlockFilterIndexDB::~BlockFilterIndexDB()
{
    Shutdown();
}

bool BlockFilterIndexDB::Initialize(const std::filesystem::path& datadir)
{
    std::unique_lock lock(m_mutex);

    if (m_initialized) {
        return true;
    }

    // Create indexes/blockfilter/<type> directory
    std::string typeStr = GetFilterTypeName(m_filterType);
    m_indexDir = datadir / "indexes" / "blockfilter" / typeStr;

    std::error_code ec;
    std::filesystem::create_directories(m_indexDir, ec);
    if (ec) {
        LOG_ERROR(logging::Category::DB,
            logging::FormatLogMessage("BlockFilterIndex: Failed to create directory %s: %s",
                                      m_indexDir.string().c_str(), ec.message().c_str()));
        return false;
    }

    // Open database
    if (m_useMemoryDb) {
        m_db = storage::CreateDatabase("memory");
    } else {
#ifdef USE_LEVELDB
        m_db = storage::CreateDatabase("leveldb");
#else
        m_db = storage::CreateDatabase("memory");
#endif
    }

    if (!m_db) {
        LOG_ERROR(logging::Category::DB, "BlockFilterIndex: Failed to create database");
        return false;
    }

    storage::DBOptions options;
    options.create_if_missing = true;
    options.obfuscate = true;

    if (m_db->Open(m_indexDir.string(), options) != storage::DBError::OK) {
        LOG_ERROR(logging::Category::DB,
            logging::FormatLogMessage("BlockFilterIndex: Failed to open database at %s",
                                      m_indexDir.string().c_str()));
        return false;
    }

    m_initialized = true;

    // Load cached state
    LoadBestBlock();

    LOG_INFO(logging::Category::DB,
        logging::FormatLogMessage("BlockFilterIndex: Initialized %s filter index at height %d",
                                  typeStr.c_str(), m_bestHeight));

    return true;
}

void BlockFilterIndexDB::Shutdown()
{
    std::unique_lock lock(m_mutex);

    if (!m_initialized) {
        return;
    }

    if (m_db) {
        m_db->Compact();
        m_db->Close();
        m_db.reset();
    }

    m_initialized = false;

    LOG_INFO(logging::Category::DB, "BlockFilterIndex: Shutdown complete");
}

bool BlockFilterIndexDB::IsInitialized() const
{
    std::shared_lock lock(m_mutex);
    return m_initialized;
}

bool BlockFilterIndexDB::AddBlock(const CBlock& block, int32_t height,
                                   const std::vector<CScript>& undoData)
{
    std::unique_lock lock(m_mutex);

    if (!m_initialized) {
        return false;
    }

    // Must add blocks in order
    if (height != m_bestHeight + 1) {
        LOG_ERROR(logging::Category::DB,
            logging::FormatLogMessage("BlockFilterIndex: Height mismatch. Expected %d, got %d",
                                      m_bestHeight + 1, height));
        return false;
    }

    // Create the block filter
    BlockFilter filter(m_filterType, block, undoData);

    // Compute filter hash and header
    uint256 filterHash = filter.ComputeFilterHash();

    // Get previous header (for genesis, use null hash)
    uint256 prevHeader;
    if (height > 0) {
        prevHeader = GetFilterHeader(height - 1);
    }
    uint256 filterHeader = filter.ComputeHeader(prevHeader);

    // Serialize filter data
    std::vector<uint8_t> filterData = filter.Serialize();

    // Write filter to database
    auto filterKey = MakeFilterKey(height);
    if (m_db->Put(filterKey, filterData) != storage::DBError::OK) {
        LOG_ERROR(logging::Category::DB, "BlockFilterIndex: Failed to write filter");
        return false;
    }

    // Write header entry (filterHash || filterHeader)
    std::vector<uint8_t> headerData(64);
    std::memcpy(headerData.data(), filterHash.begin(), 32);
    std::memcpy(headerData.data() + 32, filterHeader.begin(), 32);

    auto headerKey = MakeHeaderKey(height);
    if (m_db->Put(headerKey, headerData) != storage::DBError::OK) {
        LOG_ERROR(logging::Category::DB, "BlockFilterIndex: Failed to write header");
        return false;
    }

    // Update best block
    uint256 blockHash = block.GetHash();
    SaveBestBlock(blockHash, height);

    m_bestHeight = height;
    m_bestBlockHash = blockHash;

    return true;
}

bool BlockFilterIndexDB::RemoveBlock(int32_t height)
{
    std::unique_lock lock(m_mutex);

    if (!m_initialized) {
        return false;
    }

    if (height != m_bestHeight) {
        LOG_ERROR(logging::Category::DB,
            logging::FormatLogMessage("BlockFilterIndex: Cannot remove height %d, best is %d",
                                      height, m_bestHeight));
        return false;
    }

    if (height < 0) {
        return false;
    }

    // Delete filter and header
    auto filterKey = MakeFilterKey(height);
    auto headerKey = MakeHeaderKey(height);

    m_db->Delete(filterKey);
    m_db->Delete(headerKey);

    // Update best block to previous
    if (height > 0) {
        // We need the previous block hash - this requires external lookup
        // For now, store null and let sync re-determine
        m_bestHeight = height - 1;
        m_bestBlockHash = uint256();  // Will be corrected on next AddBlock

        SaveBestBlock(m_bestBlockHash, m_bestHeight);
    } else {
        m_bestHeight = -1;
        m_bestBlockHash = uint256();
        // Delete best block entry
        m_db->Delete(MakeBestKey());
    }

    LOG_DEBUG(logging::Category::DB,
        logging::FormatLogMessage("BlockFilterIndex: Removed block at height %d", height));

    return true;
}

std::optional<BlockFilter> BlockFilterIndexDB::GetFilter(int32_t height) const
{
    std::shared_lock lock(m_mutex);

    if (!m_initialized || height < 0 || height > m_bestHeight) {
        return std::nullopt;
    }

    auto filterKey = MakeFilterKey(height);
    std::vector<uint8_t> data;

    if (m_db->Get(filterKey, data) != storage::DBError::OK) {
        return std::nullopt;
    }

    // We need the block hash - get it from header entry or lookup
    auto headerKey = MakeHeaderKey(height);
    std::vector<uint8_t> headerData;

    // The filter doesn't directly store block hash, so we need to reconstruct
    // For now, return a filter with null block hash (caller can set it)
    // A better approach would be to store the block hash with the filter
    return BlockFilter::Deserialize(m_filterType, uint256(), data);
}

std::optional<BlockFilter> BlockFilterIndexDB::GetFilter(const uint256& blockHash,
                                                          int32_t height) const
{
    if (height < 0 && m_heightLookup) {
        height = m_heightLookup(blockHash);
    }

    if (height < 0) {
        return std::nullopt;
    }

    auto filter = GetFilter(height);
    if (filter) {
        // Reconstruct with correct block hash
        auto data = filter->Serialize();
        return BlockFilter::Deserialize(m_filterType, blockHash, data);
    }

    return std::nullopt;
}

uint256 BlockFilterIndexDB::GetFilterHeader(int32_t height) const
{
    std::shared_lock lock(m_mutex);

    if (!m_initialized || height < 0 || height > m_bestHeight) {
        return uint256();
    }

    auto key = MakeHeaderKey(height);
    std::vector<uint8_t> data;

    if (m_db->Get(key, data) != storage::DBError::OK || data.size() < 64) {
        return uint256();
    }

    uint256 header;
    std::memcpy(header.begin(), data.data() + 32, 32);
    return header;
}

uint256 BlockFilterIndexDB::GetFilterHash(int32_t height) const
{
    std::shared_lock lock(m_mutex);

    if (!m_initialized || height < 0 || height > m_bestHeight) {
        return uint256();
    }

    auto key = MakeHeaderKey(height);
    std::vector<uint8_t> data;

    if (m_db->Get(key, data) != storage::DBError::OK || data.size() < 64) {
        return uint256();
    }

    uint256 hash;
    std::memcpy(hash.begin(), data.data(), 32);
    return hash;
}

std::vector<std::pair<uint256, uint256>> BlockFilterIndexDB::GetFilterHeaders(
    int32_t startHeight, int32_t stopHeight) const
{
    std::shared_lock lock(m_mutex);

    std::vector<std::pair<uint256, uint256>> result;

    if (!m_initialized) {
        return result;
    }

    // Clamp to valid range
    startHeight = std::max(0, startHeight);
    stopHeight = std::min(stopHeight, m_bestHeight);

    if (startHeight > stopHeight) {
        return result;
    }

    result.reserve(stopHeight - startHeight + 1);

    for (int32_t h = startHeight; h <= stopHeight; ++h) {
        auto key = MakeHeaderKey(h);
        std::vector<uint8_t> data;

        if (m_db->Get(key, data) == storage::DBError::OK && data.size() >= 64) {
            uint256 filterHash, filterHeader;
            std::memcpy(filterHash.begin(), data.data(), 32);
            std::memcpy(filterHeader.begin(), data.data() + 32, 32);
            result.emplace_back(filterHash, filterHeader);
        } else {
            // Gap in index
            break;
        }
    }

    return result;
}

int32_t BlockFilterIndexDB::GetBestBlockHeight() const
{
    std::shared_lock lock(m_mutex);
    return m_bestHeight;
}

uint256 BlockFilterIndexDB::GetBestBlockHash() const
{
    std::shared_lock lock(m_mutex);
    return m_bestBlockHash;
}

BlockFilterIndexStats BlockFilterIndexDB::GetStats() const
{
    std::shared_lock lock(m_mutex);

    BlockFilterIndexStats stats;
    stats.filter_type = m_filterType;
    stats.synced = m_initialized && m_bestHeight >= 0;
    stats.best_height = m_bestHeight;
    stats.best_block_hash = m_bestBlockHash;
    stats.filter_count = m_bestHeight >= 0 ? static_cast<uint64_t>(m_bestHeight + 1) : 0;

    return stats;
}

void BlockFilterIndexDB::Flush()
{
    std::unique_lock lock(m_mutex);

    if (m_initialized && m_db) {
        // LevelDB flushes automatically; Compact() ensures data is written to disk
        m_db->Compact();
    }
}

// ============================================================================
// Private Methods
// ============================================================================

std::vector<uint8_t> BlockFilterIndexDB::MakeFilterKey(int32_t height) const
{
    std::vector<uint8_t> key;
    key.reserve(6);

    key.push_back(DB_FILTER);
    key.push_back(static_cast<uint8_t>(m_filterType));

    // Height in big-endian for proper ordering
    key.push_back(static_cast<uint8_t>((height >> 24) & 0xFF));
    key.push_back(static_cast<uint8_t>((height >> 16) & 0xFF));
    key.push_back(static_cast<uint8_t>((height >> 8) & 0xFF));
    key.push_back(static_cast<uint8_t>(height & 0xFF));

    return key;
}

std::vector<uint8_t> BlockFilterIndexDB::MakeHeaderKey(int32_t height) const
{
    std::vector<uint8_t> key;
    key.reserve(6);

    key.push_back(DB_HEADER);
    key.push_back(static_cast<uint8_t>(m_filterType));

    // Height in big-endian for proper ordering
    key.push_back(static_cast<uint8_t>((height >> 24) & 0xFF));
    key.push_back(static_cast<uint8_t>((height >> 16) & 0xFF));
    key.push_back(static_cast<uint8_t>((height >> 8) & 0xFF));
    key.push_back(static_cast<uint8_t>(height & 0xFF));

    return key;
}

std::vector<uint8_t> BlockFilterIndexDB::MakeBestKey() const
{
    std::vector<uint8_t> key;
    key.push_back(DB_BEST);
    key.push_back(static_cast<uint8_t>(m_filterType));
    return key;
}

void BlockFilterIndexDB::LoadBestBlock()
{
    auto key = MakeBestKey();
    std::vector<uint8_t> data;

    if (m_db->Get(key, data) == storage::DBError::OK && data.size() >= 36) {
        // Format: 4 bytes height (BE) + 32 bytes block hash
        m_bestHeight = (static_cast<int32_t>(data[0]) << 24) |
                       (static_cast<int32_t>(data[1]) << 16) |
                       (static_cast<int32_t>(data[2]) << 8) |
                       static_cast<int32_t>(data[3]);
        std::memcpy(m_bestBlockHash.begin(), data.data() + 4, 32);
    } else {
        m_bestHeight = -1;
        m_bestBlockHash = uint256();
    }
}

void BlockFilterIndexDB::SaveBestBlock(const uint256& hash, int32_t height)
{
    std::vector<uint8_t> data;
    data.reserve(36);

    // Height in big-endian
    data.push_back(static_cast<uint8_t>((height >> 24) & 0xFF));
    data.push_back(static_cast<uint8_t>((height >> 16) & 0xFF));
    data.push_back(static_cast<uint8_t>((height >> 8) & 0xFF));
    data.push_back(static_cast<uint8_t>(height & 0xFF));

    // Block hash
    data.insert(data.end(), hash.begin(), hash.end());

    m_db->Put(MakeBestKey(), data);
}

// ============================================================================
// Global Instance Management
// ============================================================================

namespace {
    std::unique_ptr<BlockFilterIndexDB> g_basicFilterIndex;
    std::mutex g_initMutex;
}

BlockFilterIndexDB& GetBasicBlockFilterIndex()
{
    if (!g_basicFilterIndex) {
        throw std::runtime_error("Block filter index not initialized");
    }
    return *g_basicFilterIndex;
}

bool InitializeBlockFilterIndex(const std::filesystem::path& datadir, bool useMemoryDb)
{
    std::lock_guard lock(g_initMutex);

    if (g_basicFilterIndex) {
        return true;  // Already initialized
    }

    g_basicFilterIndex = std::make_unique<BlockFilterIndexDB>(FilterType::BASIC, useMemoryDb);

    if (!g_basicFilterIndex->Initialize(datadir)) {
        g_basicFilterIndex.reset();
        return false;
    }

    return true;
}

void ShutdownBlockFilterIndex()
{
    std::lock_guard lock(g_initMutex);

    if (g_basicFilterIndex) {
        g_basicFilterIndex->Shutdown();
        g_basicFilterIndex.reset();
    }
}

bool IsBlockFilterIndexEnabled()
{
    std::lock_guard lock(g_initMutex);
    return g_basicFilterIndex && g_basicFilterIndex->IsInitialized();
}

} // namespace blockfilter
