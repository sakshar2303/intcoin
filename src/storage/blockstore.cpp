// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <storage/blockstore.h>

#include <crypto/interface/hash.h>
#include <storage/ibd_optimizations.h>
#include <util/serialize.h>

#include <chrono>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace storage {

// ============================================================================
// BlockUndo implementation
// ============================================================================

uint256 BlockUndo::GetChecksum() const
{
    auto hasher = crypto::CreateSHA3_256();
    hasher->Init();

    for (const auto& txundo : vtxundo) {
        hasher->Update(crypto::ByteSpan{txundo.data(), txundo.size()});
    }

    auto result = hasher->Finalize();
    uint256 hash;
    std::copy(result.begin(), result.end(), hash.begin());
    return hash;
}

// Key prefixes for block index database
static constexpr uint8_t DB_BLOCK_LOCATION = 'b';  // hash -> BlockLocation
static constexpr uint8_t DB_FILE_INFO = 'f';       // filenum -> BlockFileInfo
static constexpr uint8_t DB_LAST_FILE = 'l';       // -> last file number
static constexpr uint8_t DB_UNDO_LOCATION = 'u';   // hash -> undo file:pos

// ============================================================================
// BlockStore implementation
// ============================================================================

BlockStore::BlockStore(bool useMemoryDb) : m_useMemoryDb{useMemoryDb} {}

BlockStore::~BlockStore()
{
    Shutdown();
}

bool BlockStore::Init(const std::filesystem::path& datadir)
{
    std::unique_lock lock(m_mutex);

    if (m_initialized) {
        return true;
    }

    m_blocksDir = datadir / BLOCKS_DIR;

    // Create blocks directory
    std::error_code ec;
    std::filesystem::create_directories(m_blocksDir, ec);
    if (ec) {
        return false;
    }

    // Open index database
    if (m_useMemoryDb) {
        m_db = CreateDatabase("memory");
    } else {
#ifdef USE_LEVELDB
        m_db = CreateDatabase("leveldb");
#else
        m_db = CreateDatabase("memory");
#endif
    }
    if (!m_db) {
        return false;
    }

    DBOptions options;
    options.create_if_missing = true;
    if (m_db->Open((m_blocksDir / "index").string(), options) != DBError::OK) {
        return false;
    }

    // Load last file number
    std::vector<uint8_t> key = {DB_LAST_FILE};
    std::vector<uint8_t> value;
    if (m_db->Get(key, value) == DBError::OK && value.size() == 4) {
        m_lastFileNumber = static_cast<int32_t>(value[0]) |
                          (static_cast<int32_t>(value[1]) << 8) |
                          (static_cast<int32_t>(value[2]) << 16) |
                          (static_cast<int32_t>(value[3]) << 24);
    }

    m_initialized = true;
    return true;
}

void BlockStore::Shutdown()
{
    std::unique_lock lock(m_mutex);

    if (!m_initialized) {
        return;
    }

    Flush();

    if (m_db) {
        m_db->Close();
        m_db.reset();
    }

    m_initialized = false;
}

std::filesystem::path BlockStore::GetBlockFilePath(int32_t fileNumber) const
{
    std::ostringstream filename;
    filename << BLOCK_FILE_PREFIX << std::setw(5) << std::setfill('0') << fileNumber << ".dat";
    return m_blocksDir / filename.str();
}

std::filesystem::path BlockStore::GetUndoFilePath(int32_t fileNumber) const
{
    std::ostringstream filename;
    filename << UNDO_FILE_PREFIX << std::setw(5) << std::setfill('0') << fileNumber << ".dat";
    return m_blocksDir / filename.str();
}

bool BlockStore::AllocateFileSpace(int32_t fileNumber, size_t minSize)
{
    auto filepath = GetBlockFilePath(fileNumber);

    // Check current file size
    std::error_code ec;
    auto currentSize = std::filesystem::file_size(filepath, ec);
    if (ec) {
        currentSize = 0;
    }

    if (currentSize >= minSize) {
        return true;
    }

    // Allocate in chunks
    size_t targetSize = ((minSize / BLOCKFILE_CHUNK_SIZE) + 1) * BLOCKFILE_CHUNK_SIZE;
    if (targetSize > MAX_BLOCKFILE_SIZE) {
        targetSize = MAX_BLOCKFILE_SIZE;
    }

    // Pre-allocate file (resize)
    std::ofstream file(filepath, std::ios::binary | std::ios::app);
    if (!file) {
        return false;
    }

    file.seekp(targetSize - 1);
    file.put('\0');
    return file.good();
}

bool BlockStore::WriteBlock(const CBlock& block, int32_t height, BlockLocation& location)
{
    std::unique_lock lock(m_mutex);

    if (!m_initialized) {
        return false;
    }

    // Serialize block
    DataStream ss;
    ss << block;
    std::vector<uint8_t> data(ss.begin(), ss.end());

    // Get current file info
    auto& fileInfo = m_fileInfoCache[m_lastFileNumber];
    fileInfo.nFile = m_lastFileNumber;

    // Check if we need a new file
    if (fileInfo.nSize + data.size() > MAX_BLOCKFILE_SIZE) {
        ++m_lastFileNumber;
        fileInfo = BlockFileInfo{};
        fileInfo.nFile = m_lastFileNumber;

        // Update last file number in database
        std::vector<uint8_t> key = {DB_LAST_FILE};
        std::vector<uint8_t> value = {
            static_cast<uint8_t>(m_lastFileNumber & 0xFF),
            static_cast<uint8_t>((m_lastFileNumber >> 8) & 0xFF),
            static_cast<uint8_t>((m_lastFileNumber >> 16) & 0xFF),
            static_cast<uint8_t>((m_lastFileNumber >> 24) & 0xFF)
        };
        m_db->Put(key, value);
    }

    // Write to file
    auto filepath = GetBlockFilePath(m_lastFileNumber);
    std::ofstream file(filepath, std::ios::binary | std::ios::app);
    if (!file) {
        return false;
    }

    // Get current position
    file.seekp(0, std::ios::end);
    if (!file) {
        return false;
    }

    auto tellResult = file.tellp();
    if (tellResult == std::ofstream::pos_type(-1)) {
        return false;  // tellp() failed
    }

    // Safety: Check for position overflow before casting
    if (static_cast<uint64_t>(tellResult) > std::numeric_limits<uint32_t>::max()) {
        return false;  // File too large for 32-bit position
    }
    uint32_t pos = static_cast<uint32_t>(tellResult);

    // Write block data
    file.write(reinterpret_cast<const char*>(data.data()), data.size());
    if (!file.good()) {
        return false;
    }

    // Update location
    location.nFile = m_lastFileNumber;
    location.nPos = pos;
    location.nSize = static_cast<uint32_t>(data.size());

    // Update file info
    fileInfo.nSize = pos + static_cast<uint32_t>(data.size());
    fileInfo.AddBlock(height, block.GetBlockTime());

    // Store location in index
    uint256 hash = block.GetHash();
    SetBlockLocation(hash, location);

    return true;
}

bool BlockStore::ReadBlock(const BlockLocation& location, CBlock& block) const
{
    std::shared_lock lock(m_mutex);

    if (!m_initialized || location.IsNull()) {
        return false;
    }

    // Check if file has been pruned
    auto infoIt = m_fileInfoCache.find(location.nFile);
    if (infoIt != m_fileInfoCache.end() && infoIt->second.pruned) {
        return false;  // Block data has been pruned
    }

    auto filepath = GetBlockFilePath(location.nFile);
    std::ifstream file(filepath, std::ios::binary);
    if (!file) {
        return false;
    }

    file.seekg(location.nPos);
    if (!file) {
        return false;
    }

    std::vector<uint8_t> data(location.nSize);
    file.read(reinterpret_cast<char*>(data.data()), location.nSize);
    if (!file) {
        return false;
    }

    // Update last access time for LRU tracking
    if (infoIt != m_fileInfoCache.end()) {
        const_cast<BlockFileInfo&>(infoIt->second).nLastAccess =
            std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::system_clock::now().time_since_epoch()).count();
    }

    try {
        DataStream ss(data);
        ss >> block;
        return true;
    } catch (const std::ios_base::failure&) {
        // Block data is corrupted or malformed
        return false;
    } catch (const std::exception&) {
        // Other deserialization errors
        return false;
    }
}

bool BlockStore::WriteUndo(const uint256& hash, const BlockUndo& undo)
{
    std::unique_lock lock(m_mutex);

    if (!m_initialized) {
        return false;
    }

    // Get block location to determine file number
    auto locOpt = GetBlockLocationUnlocked(hash);
    if (!locOpt) {
        return false;
    }

    // SECURITY: Validate file number to prevent path traversal and catch corruption
    if (locOpt->nFile < 0 || locOpt->nFile > MAX_BLOCK_FILE_NUMBER) {
        return false;
    }

    // Serialize undo data with checksum (v2 format)
    UndoDataWrapper wrapper;
    wrapper.version = UndoDataWrapper::VERSION_WITH_CHECKSUM;
    wrapper.undo = undo;
    wrapper.checksum = undo.GetChecksum();

    DataStream ss;
    ss << wrapper;

    // SECURITY: Validate undo data size
    if (ss.size() > MAX_UNDO_DATA_SIZE) {
        return false;
    }

    auto filepath = GetUndoFilePath(locOpt->nFile);
    std::ofstream file(filepath, std::ios::binary | std::ios::app);
    if (!file) {
        return false;
    }

    // Get current position for undo location
    file.seekp(0, std::ios::end);
    if (!file) {
        return false;
    }

    auto tellResult = file.tellp();
    if (tellResult == std::ofstream::pos_type(-1)) {
        return false;  // tellp() failed
    }

    // SECURITY: Check for position overflow before casting to uint32_t
    // Same protection as WriteBlock to prevent truncated positions
    if (static_cast<uint64_t>(tellResult) > std::numeric_limits<uint32_t>::max()) {
        return false;  // File too large for 32-bit position
    }
    uint32_t undoPos = static_cast<uint32_t>(tellResult);

    // Write with size prefix
    uint32_t size = static_cast<uint32_t>(ss.size());
    file.write(reinterpret_cast<const char*>(&size), sizeof(size));
    file.write(reinterpret_cast<const char*>(ss.data()), ss.size());

    if (!file.good()) {
        return false;
    }

    // Store undo location in database (hash -> file:pos)
    std::vector<uint8_t> key;
    key.push_back(DB_UNDO_LOCATION);
    key.insert(key.end(), hash.begin(), hash.end());

    // Store file number and position
    std::vector<uint8_t> value;
    value.push_back(static_cast<uint8_t>(locOpt->nFile & 0xFF));
    value.push_back(static_cast<uint8_t>((locOpt->nFile >> 8) & 0xFF));
    value.push_back(static_cast<uint8_t>((locOpt->nFile >> 16) & 0xFF));
    value.push_back(static_cast<uint8_t>((locOpt->nFile >> 24) & 0xFF));
    value.push_back(static_cast<uint8_t>(undoPos & 0xFF));
    value.push_back(static_cast<uint8_t>((undoPos >> 8) & 0xFF));
    value.push_back(static_cast<uint8_t>((undoPos >> 16) & 0xFF));
    value.push_back(static_cast<uint8_t>((undoPos >> 24) & 0xFF));

    return m_db->Put(key, value) == DBError::OK;
}

bool BlockStore::ReadUndo(const uint256& hash, BlockUndo& undo) const
{
    std::shared_lock lock(m_mutex);

    if (!m_initialized) {
        return false;
    }

    // Get undo location from database
    std::vector<uint8_t> key;
    key.push_back(DB_UNDO_LOCATION);
    key.insert(key.end(), hash.begin(), hash.end());

    std::vector<uint8_t> value;
    if (m_db->Get(key, value) != DBError::OK || value.size() < 8) {
        return false;
    }

    // Extract file number and position
    int32_t fileNum = static_cast<int32_t>(value[0]) |
                      (static_cast<int32_t>(value[1]) << 8) |
                      (static_cast<int32_t>(value[2]) << 16) |
                      (static_cast<int32_t>(value[3]) << 24);
    uint32_t pos = static_cast<uint32_t>(value[4]) |
                   (static_cast<uint32_t>(value[5]) << 8) |
                   (static_cast<uint32_t>(value[6]) << 16) |
                   (static_cast<uint32_t>(value[7]) << 24);

    // SECURITY: Validate file number to prevent path traversal and catch corruption
    if (fileNum < 0 || fileNum > MAX_BLOCK_FILE_NUMBER) {
        return false;
    }

    // Read from undo file
    auto filepath = GetUndoFilePath(fileNum);
    std::ifstream file(filepath, std::ios::binary);
    if (!file) {
        return false;
    }

    file.seekg(pos);
    if (!file) {
        return false;
    }

    // Read size prefix
    uint32_t size = 0;
    file.read(reinterpret_cast<char*>(&size), sizeof(size));
    // SECURITY: Use MAX_UNDO_DATA_SIZE (4MB) instead of MAX_BLOCKFILE_SIZE (128MB)
    // Undo data for a single block should never exceed 4MB even for full blocks
    if (!file || size == 0 || size > MAX_UNDO_DATA_SIZE) {
        return false;
    }

    // Read undo data
    std::vector<uint8_t> data(size);
    file.read(reinterpret_cast<char*>(data.data()), size);
    if (!file) {
        return false;
    }

    try {
        DataStream ss(data);

        // Peek at first 4 bytes to determine format version
        if (data.size() >= 4) {
            uint32_t version = static_cast<uint32_t>(data[0]) |
                              (static_cast<uint32_t>(data[1]) << 8) |
                              (static_cast<uint32_t>(data[2]) << 16) |
                              (static_cast<uint32_t>(data[3]) << 24);

            if (version == UndoDataWrapper::VERSION_WITH_CHECKSUM) {
                // v2 format with checksum - deserialize wrapper (validates checksum)
                UndoDataWrapper wrapper;
                ss >> wrapper;
                undo = std::move(wrapper.undo);
                return true;
            }
        }

        // Legacy v1 format or unknown - deserialize directly
        ss >> undo;
        return true;
    } catch (const std::ios_base::failure&) {
        // Undo data is corrupted or malformed
        return false;
    } catch (const std::runtime_error&) {
        // Checksum mismatch
        return false;
    } catch (const std::exception&) {
        // Other deserialization errors
        return false;
    }
}

bool BlockStore::HasBlock(const uint256& hash) const
{
    return GetBlockLocation(hash).has_value();
}

std::optional<BlockLocation> BlockStore::GetBlockLocation(const uint256& hash) const
{
    std::shared_lock lock(m_mutex);
    return GetBlockLocationUnlocked(hash);
}

std::optional<BlockLocation> BlockStore::GetBlockLocationUnlocked(const uint256& hash) const
{
    // Note: Caller must hold lock (shared or unique)
    if (!m_initialized) {
        return std::nullopt;
    }

    std::vector<uint8_t> key;
    key.push_back(DB_BLOCK_LOCATION);
    key.insert(key.end(), hash.begin(), hash.end());

    std::vector<uint8_t> value;
    if (m_db->Get(key, value) != DBError::OK) {
        return std::nullopt;
    }

    try {
        DataStream ss(value);
        BlockLocation location;
        ss >> location;
        return location;
    } catch (const std::ios_base::failure&) {
        // Block location data is corrupted
        return std::nullopt;
    } catch (const std::exception&) {
        // Other deserialization errors
        return std::nullopt;
    }
}

bool BlockStore::SetBlockLocation(const uint256& hash, const BlockLocation& location)
{
    // Note: Caller must hold lock
    if (!m_initialized) {
        return false;
    }

    std::vector<uint8_t> key;
    key.push_back(DB_BLOCK_LOCATION);
    key.insert(key.end(), hash.begin(), hash.end());

    DataStream ss;
    ss << location;
    std::vector<uint8_t> value(ss.begin(), ss.end());

    return m_db->Put(key, value) == DBError::OK;
}

BlockFileInfo BlockStore::GetFileInfo(int32_t fileNumber) const
{
    std::shared_lock lock(m_mutex);

    auto it = m_fileInfoCache.find(fileNumber);
    if (it != m_fileInfoCache.end()) {
        return it->second;
    }

    // Try to load from database
    if (m_db) {
        std::vector<uint8_t> key;
        key.push_back(DB_FILE_INFO);
        key.push_back(static_cast<uint8_t>(fileNumber & 0xFF));
        key.push_back(static_cast<uint8_t>((fileNumber >> 8) & 0xFF));
        key.push_back(static_cast<uint8_t>((fileNumber >> 16) & 0xFF));
        key.push_back(static_cast<uint8_t>((fileNumber >> 24) & 0xFF));

        std::vector<uint8_t> value;
        if (m_db->Get(key, value) == DBError::OK) {
            try {
                DataStream ss(value);
                BlockFileInfo info;
                ss >> info;
                return info;
            } catch (const std::ios_base::failure&) {
                // File info is corrupted, return default
            } catch (const std::exception&) {
                // Other deserialization errors, return default
            }
        }
    }

    return BlockFileInfo{};
}

int32_t BlockStore::GetFileCount() const
{
    std::shared_lock lock(m_mutex);
    return m_lastFileNumber + 1;
}

uint64_t BlockStore::GetTotalSize() const
{
    std::shared_lock lock(m_mutex);

    uint64_t total = 0;
    for (const auto& [num, info] : m_fileInfoCache) {
        total += info.nSize;
    }
    return total;
}

void BlockStore::Flush()
{
    // Note: Caller must hold lock or be in Shutdown
    if (!m_db) {
        return;
    }

    // Write file info to database
    for (const auto& [num, info] : m_fileInfoCache) {
        std::vector<uint8_t> key;
        key.push_back(DB_FILE_INFO);
        key.push_back(static_cast<uint8_t>(num & 0xFF));
        key.push_back(static_cast<uint8_t>((num >> 8) & 0xFF));
        key.push_back(static_cast<uint8_t>((num >> 16) & 0xFF));
        key.push_back(static_cast<uint8_t>((num >> 24) & 0xFF));

        DataStream ss;
        ss << info;
        std::vector<uint8_t> value(ss.begin(), ss.end());

        m_db->Put(key, value);
    }

    m_db->Compact();
}

// ============================================================================
// BlockStore pruning support
// ============================================================================

int32_t BlockStore::PruneBlockFiles(int32_t pruneHeight, int32_t keepBlocks)
{
    std::unique_lock lock(m_mutex);

    if (!m_initialized) {
        return 0;
    }

    // Minimum safe reorg depth
    if (keepBlocks < 288) {
        keepBlocks = 288;
    }

    int32_t pruned = 0;
    std::vector<int32_t> filesToPrune;

    // Find files that can be pruned
    for (auto& [fileNum, info] : m_fileInfoCache) {
        if (info.CanPrune(pruneHeight) && info.nHeightLast < pruneHeight - keepBlocks) {
            filesToPrune.push_back(fileNum);
        }
    }

    // Prune files
    for (int32_t fileNum : filesToPrune) {
        auto blockPath = GetBlockFilePath(fileNum);

        std::error_code ec;
        if (std::filesystem::exists(blockPath, ec)) {
            std::filesystem::remove(blockPath, ec);
            if (!ec) {
                m_fileInfoCache[fileNum].pruned = true;
                ++pruned;
            }
        }
    }

    return pruned;
}

std::vector<int32_t> BlockStore::GetPrunableFiles(int32_t pruneHeight) const
{
    std::shared_lock lock(m_mutex);

    std::vector<int32_t> result;
    for (const auto& [fileNum, info] : m_fileInfoCache) {
        if (info.CanPrune(pruneHeight)) {
            result.push_back(fileNum);
        }
    }
    return result;
}

uint64_t BlockStore::GetPrunableSize(int32_t pruneHeight) const
{
    std::shared_lock lock(m_mutex);

    uint64_t size = 0;
    for (const auto& [fileNum, info] : m_fileInfoCache) {
        if (info.CanPrune(pruneHeight)) {
            size += info.nSize;
        }
    }
    return size;
}

bool BlockStore::IsPruned(int32_t fileNumber) const
{
    std::shared_lock lock(m_mutex);

    auto it = m_fileInfoCache.find(fileNumber);
    if (it != m_fileInfoCache.end()) {
        return it->second.pruned;
    }
    return false;
}

uint64_t BlockStore::GetEffectivePruneTarget() const
{
    // Use IBD-aware prune target calculation
    // During IBD, this returns m_pruneTarget * 1.10 to reduce prune frequency
    // and improve dbcache effectiveness. After IBD, returns base target.
    return CalculateIBDAwarePruneTarget(m_pruneTarget);
}

// ============================================================================
// MemoryBlockStore implementation
// ============================================================================

bool MemoryBlockStore::Init(const std::filesystem::path& /*datadir*/)
{
    std::lock_guard lock(m_mutex);
    m_initialized = true;
    return true;
}

void MemoryBlockStore::Shutdown()
{
    std::lock_guard lock(m_mutex);
    m_blocks.clear();
    m_locations.clear();
    m_undos.clear();
    m_initialized = false;
}

bool MemoryBlockStore::WriteBlock(const CBlock& block, int32_t /*height*/, BlockLocation& location)
{
    std::lock_guard lock(m_mutex);

    if (!m_initialized) {
        return false;
    }

    uint256 hash = block.GetHash();

    // Serialize block
    DataStream ss;
    ss << block;
    m_blocks[hash] = std::vector<uint8_t>(ss.begin(), ss.end());

    // Create virtual location
    location.nFile = 0;
    location.nPos = static_cast<uint32_t>(m_blocks.size() - 1);
    location.nSize = static_cast<uint32_t>(ss.size());

    m_locations[hash] = location;

    return true;
}

bool MemoryBlockStore::ReadBlock(const BlockLocation& location, CBlock& block) const
{
    std::lock_guard lock(m_mutex);

    if (!m_initialized) {
        return false;
    }

    // Find block by location (search through locations)
    for (const auto& [hash, loc] : m_locations) {
        if (loc.nFile == location.nFile && loc.nPos == location.nPos) {
            auto it = m_blocks.find(hash);
            if (it != m_blocks.end()) {
                try {
                    DataStream ss(it->second);
                    ss >> block;
                    return true;
                } catch (const std::ios_base::failure&) {
                    // Stored block data is corrupted
                    return false;
                } catch (const std::exception&) {
                    // Other deserialization errors
                    return false;
                }
            }
        }
    }

    return false;
}

bool MemoryBlockStore::WriteUndo(const uint256& hash, const BlockUndo& undo)
{
    std::lock_guard lock(m_mutex);

    if (!m_initialized) {
        return false;
    }

    m_undos[hash] = undo;
    return true;
}

bool MemoryBlockStore::ReadUndo(const uint256& hash, BlockUndo& undo) const
{
    std::lock_guard lock(m_mutex);

    if (!m_initialized) {
        return false;
    }

    auto it = m_undos.find(hash);
    if (it == m_undos.end()) {
        return false;
    }

    undo = it->second;
    return true;
}

bool MemoryBlockStore::HasBlock(const uint256& hash) const
{
    std::lock_guard lock(m_mutex);
    return m_blocks.count(hash) > 0;
}

std::optional<BlockLocation> MemoryBlockStore::GetBlockLocation(const uint256& hash) const
{
    std::lock_guard lock(m_mutex);

    auto it = m_locations.find(hash);
    if (it == m_locations.end()) {
        return std::nullopt;
    }

    return it->second;
}

bool MemoryBlockStore::SetBlockLocation(const uint256& hash, const BlockLocation& location)
{
    std::lock_guard lock(m_mutex);
    m_locations[hash] = location;
    return true;
}

BlockFileInfo MemoryBlockStore::GetFileInfo(int32_t /*fileNumber*/) const
{
    std::lock_guard lock(m_mutex);

    BlockFileInfo info;
    info.nFile = 0;
    info.nBlocks = static_cast<uint32_t>(m_blocks.size());

    for (const auto& [hash, data] : m_blocks) {
        info.nSize += static_cast<uint32_t>(data.size());
    }

    return info;
}

int32_t MemoryBlockStore::GetFileCount() const
{
    return 1;
}

uint64_t MemoryBlockStore::GetTotalSize() const
{
    std::lock_guard lock(m_mutex);

    uint64_t total = 0;
    for (const auto& [hash, data] : m_blocks) {
        total += data.size();
    }
    return total;
}

// ============================================================================
// Factory function
// ============================================================================

std::unique_ptr<IBlockStore> CreateBlockStore(const std::string& type)
{
    if (type == "memory") {
        // Use pure in-memory block store (no database at all)
        return std::make_unique<MemoryBlockStore>();
    }
    if (type == "leveldb") {
        // Use LevelDB-backed block store (persists to disk)
        return std::make_unique<BlockStore>(false);
    }
    // Default: use LevelDB if available, otherwise memory database
    return std::make_unique<BlockStore>();
}

} // namespace storage
