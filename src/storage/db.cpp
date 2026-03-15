// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <storage/db.h>

#include <algorithm>
#include <filesystem>

#ifdef USE_LEVELDB
#include <leveldb/db.h>
#include <leveldb/cache.h>
#include <leveldb/filter_policy.h>
#include <leveldb/write_batch.h>
#endif

namespace storage {

const char* DBErrorString(DBError err)
{
    switch (err) {
        case DBError::OK:               return "OK";
        case DBError::NOT_FOUND:        return "Not found";
        case DBError::CORRUPTION:       return "Database corruption";
        case DBError::IO_ERROR:         return "I/O error";
        case DBError::NOT_OPEN:         return "Database not open";
        case DBError::INVALID_ARGUMENT: return "Invalid argument";
        case DBError::INTERNAL_ERROR:   return "Internal error";
        default:                        return "Unknown error";
    }
}

// ============================================================================
// MemoryBatch implementation
// ============================================================================

class MemoryBatch : public DBBatch {
public:
    struct Operation {
        enum class Type { PUT, DELETE };
        Type type;
        std::vector<uint8_t> key;
        std::vector<uint8_t> value;
    };

    void Put(std::span<const uint8_t> key, std::span<const uint8_t> value) override
    {
        // SECURITY: Check batch size limit before adding
        size_t opSize = key.size() + value.size() + sizeof(Operation::Type);
        if (m_totalSize + opSize > MAX_BATCH_SIZE) {
            // Silently reject to match LevelDB behavior (no exception)
            // Caller should check ApproximateSize() if needed
            return;
        }

        m_ops.push_back({
            Operation::Type::PUT,
            std::vector<uint8_t>(key.begin(), key.end()),
            std::vector<uint8_t>(value.begin(), value.end())
        });
        m_totalSize += opSize;
    }

    void Delete(std::span<const uint8_t> key) override
    {
        size_t opSize = key.size() + sizeof(Operation::Type);
        if (m_totalSize + opSize > MAX_BATCH_SIZE) {
            return;
        }

        m_ops.push_back({
            Operation::Type::DELETE,
            std::vector<uint8_t>(key.begin(), key.end()),
            {}
        });
        m_totalSize += opSize;
    }

    void Clear() override
    {
        m_ops.clear();
        m_totalSize = 0;
    }

    size_t ApproximateSize() const override
    {
        return m_totalSize;
    }

    const std::vector<Operation>& GetOperations() const { return m_ops; }

    /**
     * Check if batch has reached size limit.
     */
    bool IsFull() const { return m_totalSize >= MAX_BATCH_SIZE; }

private:
    std::vector<Operation> m_ops;
    size_t m_totalSize{0};
};

// ============================================================================
// MemoryIterator implementation
// ============================================================================

class MemoryIterator : public DBIterator {
public:
    using DataMap = std::map<std::vector<uint8_t>, std::vector<uint8_t>>;

    explicit MemoryIterator(const DataMap& data)
        : m_data{data}
        , m_it{m_data.end()}
    {
    }

    bool Valid() const override
    {
        return m_it != m_data.end();
    }

    void Seek(std::span<const uint8_t> target) override
    {
        std::vector<uint8_t> key(target.begin(), target.end());
        m_it = m_data.lower_bound(key);
    }

    void SeekToFirst() override
    {
        m_it = m_data.begin();
    }

    void SeekToLast() override
    {
        if (m_data.empty()) {
            m_it = m_data.end();
        } else {
            m_it = std::prev(m_data.end());
        }
    }

    void Next() override
    {
        if (m_it != m_data.end()) {
            ++m_it;
        }
    }

    void Prev() override
    {
        if (m_it == m_data.begin()) {
            m_it = m_data.end();
        } else if (m_it != m_data.end()) {
            --m_it;
        }
    }

    std::span<const uint8_t> Key() const override
    {
        if (m_it != m_data.end()) {
            return std::span<const uint8_t>(m_it->first);
        }
        return {};
    }

    std::span<const uint8_t> Value() const override
    {
        if (m_it != m_data.end()) {
            return std::span<const uint8_t>(m_it->second);
        }
        return {};
    }

    DBError Status() const override
    {
        return DBError::OK;
    }

private:
    const DataMap& m_data;
    DataMap::const_iterator m_it;
};

// ============================================================================
// MemoryDatabase implementation
// ============================================================================

MemoryDatabase::~MemoryDatabase()
{
    Close();
}

DBError MemoryDatabase::Open(const std::string& path, const DBOptions& options)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (m_open) {
        return DBError::OK;
    }

    if (options.error_if_exists && !m_data.empty()) {
        return DBError::INVALID_ARGUMENT;
    }

    m_path = path;
    m_open = true;
    return DBError::OK;
}

void MemoryDatabase::Close()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_open = false;
    m_data.clear();
    m_totalSize = 0;
}

DBError MemoryDatabase::Get(std::span<const uint8_t> key, std::vector<uint8_t>& value) const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_open) {
        return DBError::NOT_OPEN;
    }

    std::vector<uint8_t> keyVec(key.begin(), key.end());
    auto it = m_data.find(keyVec);

    if (it == m_data.end()) {
        return DBError::NOT_FOUND;
    }

    value = it->second;
    return DBError::OK;
}

DBError MemoryDatabase::Put(std::span<const uint8_t> key, std::span<const uint8_t> value, bool /*sync*/)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_open) {
        return DBError::NOT_OPEN;
    }

    // SECURITY: Check entry count limit
    if (m_data.size() >= MAX_MEMORY_DB_ENTRIES) {
        return DBError::IO_ERROR;  // Use IO_ERROR to indicate resource limit
    }

    // SECURITY: Check total size limit
    size_t newEntrySize = key.size() + value.size();
    if (m_totalSize + newEntrySize > MAX_MEMORY_DB_SIZE) {
        return DBError::IO_ERROR;
    }

    std::vector<uint8_t> keyVec(key.begin(), key.end());
    std::vector<uint8_t> valueVec(value.begin(), value.end());

    // Adjust size tracking for overwrites
    auto it = m_data.find(keyVec);
    if (it != m_data.end()) {
        m_totalSize -= it->first.size() + it->second.size();
    }

    m_data[keyVec] = valueVec;
    m_totalSize += newEntrySize;

    return DBError::OK;
}

DBError MemoryDatabase::Delete(std::span<const uint8_t> key, bool /*sync*/)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_open) {
        return DBError::NOT_OPEN;
    }

    std::vector<uint8_t> keyVec(key.begin(), key.end());

    // SECURITY: Update size tracking on delete
    auto it = m_data.find(keyVec);
    if (it != m_data.end()) {
        m_totalSize -= it->first.size() + it->second.size();
        m_data.erase(it);
    }

    return DBError::OK;
}

bool MemoryDatabase::Exists(std::span<const uint8_t> key) const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_open) {
        return false;
    }

    std::vector<uint8_t> keyVec(key.begin(), key.end());
    return m_data.count(keyVec) > 0;
}

DBError MemoryDatabase::Write(const DBBatch& batch, bool /*sync*/)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_open) {
        return DBError::NOT_OPEN;
    }

    const auto* memBatch = dynamic_cast<const MemoryBatch*>(&batch);
    if (!memBatch) {
        return DBError::INVALID_ARGUMENT;
    }

    // SECURITY: Pre-calculate size change to check limits
    size_t sizeIncrease = 0;
    size_t newEntries = 0;
    for (const auto& op : memBatch->GetOperations()) {
        if (op.type == MemoryBatch::Operation::Type::PUT) {
            auto it = m_data.find(op.key);
            if (it == m_data.end()) {
                sizeIncrease += op.key.size() + op.value.size();
                newEntries++;
            } else {
                // Overwrite - account for value size change
                if (op.value.size() > it->second.size()) {
                    sizeIncrease += op.value.size() - it->second.size();
                }
            }
        }
    }

    // Check limits
    if (m_data.size() + newEntries > MAX_MEMORY_DB_ENTRIES) {
        return DBError::IO_ERROR;
    }
    if (m_totalSize + sizeIncrease > MAX_MEMORY_DB_SIZE) {
        return DBError::IO_ERROR;
    }

    // Apply operations
    for (const auto& op : memBatch->GetOperations()) {
        if (op.type == MemoryBatch::Operation::Type::PUT) {
            auto it = m_data.find(op.key);
            if (it != m_data.end()) {
                m_totalSize -= it->first.size() + it->second.size();
            }
            m_data[op.key] = op.value;
            m_totalSize += op.key.size() + op.value.size();
        } else {
            auto it = m_data.find(op.key);
            if (it != m_data.end()) {
                m_totalSize -= it->first.size() + it->second.size();
                m_data.erase(it);
            }
        }
    }

    return DBError::OK;
}

std::unique_ptr<DBBatch> MemoryDatabase::NewBatch()
{
    return std::make_unique<MemoryBatch>();
}

std::unique_ptr<DBIterator> MemoryDatabase::NewIterator() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return std::make_unique<MemoryIterator>(m_data);
}

size_t MemoryDatabase::ApproximateSize() const
{
    std::lock_guard<std::mutex> lock(m_mutex);

    size_t size = 0;
    for (const auto& [key, value] : m_data) {
        size += key.size() + value.size();
    }
    return size;
}

// ============================================================================
// LevelDB implementation
// ============================================================================

#ifdef USE_LEVELDB

// LevelDB batch wrapper
class LevelDBBatch : public DBBatch {
public:
    void Put(std::span<const uint8_t> key, std::span<const uint8_t> value) override
    {
        m_batch.Put(
            ::leveldb::Slice(reinterpret_cast<const char*>(key.data()), key.size()),
            ::leveldb::Slice(reinterpret_cast<const char*>(value.data()), value.size())
        );
        m_size += key.size() + value.size();
    }

    void Delete(std::span<const uint8_t> key) override
    {
        m_batch.Delete(
            ::leveldb::Slice(reinterpret_cast<const char*>(key.data()), key.size())
        );
        m_size += key.size();
    }

    void Clear() override
    {
        m_batch.Clear();
        m_size = 0;
    }

    size_t ApproximateSize() const override
    {
        return m_size;
    }

    ::leveldb::WriteBatch& GetBatch() { return m_batch; }
    const ::leveldb::WriteBatch& GetBatch() const { return m_batch; }

private:
    ::leveldb::WriteBatch m_batch;
    size_t m_size{0};
};

// LevelDB iterator wrapper
class LevelDBIterator : public DBIterator {
public:
    explicit LevelDBIterator(::leveldb::Iterator* it) : m_it{it} {}
    ~LevelDBIterator() override { delete m_it; }

    bool Valid() const override
    {
        return m_it && m_it->Valid();
    }

    void Seek(std::span<const uint8_t> target) override
    {
        if (m_it) {
            m_it->Seek(::leveldb::Slice(reinterpret_cast<const char*>(target.data()), target.size()));
        }
    }

    void SeekToFirst() override
    {
        if (m_it) {
            m_it->SeekToFirst();
        }
    }

    void SeekToLast() override
    {
        if (m_it) {
            m_it->SeekToLast();
        }
    }

    void Next() override
    {
        if (m_it && m_it->Valid()) {
            m_it->Next();
        }
    }

    void Prev() override
    {
        if (m_it && m_it->Valid()) {
            m_it->Prev();
        }
    }

    std::span<const uint8_t> Key() const override
    {
        if (m_it && m_it->Valid()) {
            ::leveldb::Slice key = m_it->key();
            return std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(key.data()), key.size());
        }
        return {};
    }

    std::span<const uint8_t> Value() const override
    {
        if (m_it && m_it->Valid()) {
            ::leveldb::Slice value = m_it->value();
            return std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(value.data()), value.size());
        }
        return {};
    }

    DBError Status() const override
    {
        if (!m_it) {
            return DBError::INTERNAL_ERROR;
        }
        ::leveldb::Status s = m_it->status();
        if (s.ok()) {
            return DBError::OK;
        } else if (s.IsNotFound()) {
            return DBError::NOT_FOUND;
        } else if (s.IsCorruption()) {
            return DBError::CORRUPTION;
        } else if (s.IsIOError()) {
            return DBError::IO_ERROR;
        }
        return DBError::INTERNAL_ERROR;
    }

private:
    ::leveldb::Iterator* m_it;
};

// Convert LevelDB status to DBError
static DBError LevelDBStatusToError(const ::leveldb::Status& s)
{
    if (s.ok()) {
        return DBError::OK;
    } else if (s.IsNotFound()) {
        return DBError::NOT_FOUND;
    } else if (s.IsCorruption()) {
        return DBError::CORRUPTION;
    } else if (s.IsIOError()) {
        return DBError::IO_ERROR;
    } else if (s.IsInvalidArgument()) {
        return DBError::INVALID_ARGUMENT;
    }
    return DBError::INTERNAL_ERROR;
}

// Pimpl for LevelDB types
struct LevelDBDatabase::Impl {
    ::leveldb::DB* db{nullptr};
    ::leveldb::Cache* cache{nullptr};
    const ::leveldb::FilterPolicy* filter_policy{nullptr};

    ~Impl() {
        delete db;
        delete cache;
        delete filter_policy;
    }
};

LevelDBDatabase::LevelDBDatabase() : m_impl(std::make_unique<Impl>()) {}

LevelDBDatabase::~LevelDBDatabase()
{
    Close();
}

bool LevelDBDatabase::IsOpen() const
{
    return m_impl && m_impl->db != nullptr;
}

DBError LevelDBDatabase::Open(const std::string& path, const DBOptions& options)
{
    if (m_impl->db) {
        return DBError::OK;  // Already open
    }

    m_path = path;
    m_options = options;

    // Create directory if it doesn't exist
    if (options.create_if_missing) {
        std::filesystem::create_directories(path);
    }

    // Set up LevelDB options
    ::leveldb::Options leveldb_options;
    leveldb_options.create_if_missing = options.create_if_missing;
    leveldb_options.error_if_exists = options.error_if_exists;
    leveldb_options.write_buffer_size = options.write_buffer_size;
    leveldb_options.max_open_files = static_cast<int>(options.max_open_files);

    // Set up block cache
    if (options.block_cache_size > 0) {
        m_impl->cache = ::leveldb::NewLRUCache(options.block_cache_size);
        leveldb_options.block_cache = m_impl->cache;
    }

    // Set up bloom filter (10 bits per key is a good default)
    m_impl->filter_policy = ::leveldb::NewBloomFilterPolicy(10);
    leveldb_options.filter_policy = m_impl->filter_policy;

    // Enable compression
    leveldb_options.compression = options.compression ?
        ::leveldb::kSnappyCompression : ::leveldb::kNoCompression;

    // Open database
    ::leveldb::Status s = ::leveldb::DB::Open(leveldb_options, path, &m_impl->db);

    return LevelDBStatusToError(s);
}

void LevelDBDatabase::Close()
{
    if (m_impl) {
        delete m_impl->db;
        m_impl->db = nullptr;

        delete m_impl->cache;
        m_impl->cache = nullptr;

        delete m_impl->filter_policy;
        m_impl->filter_policy = nullptr;
    }
}

DBError LevelDBDatabase::Get(std::span<const uint8_t> key, std::vector<uint8_t>& value) const
{
    if (!m_impl->db) {
        return DBError::NOT_OPEN;
    }

    std::string result;
    ::leveldb::Status s = m_impl->db->Get(
        ::leveldb::ReadOptions(),
        ::leveldb::Slice(reinterpret_cast<const char*>(key.data()), key.size()),
        &result
    );

    if (s.ok()) {
        value.assign(result.begin(), result.end());
        return DBError::OK;
    }

    return LevelDBStatusToError(s);
}

DBError LevelDBDatabase::Put(std::span<const uint8_t> key, std::span<const uint8_t> value, bool sync)
{
    if (!m_impl->db) {
        return DBError::NOT_OPEN;
    }

    ::leveldb::WriteOptions write_options;
    write_options.sync = sync;

    ::leveldb::Status s = m_impl->db->Put(
        write_options,
        ::leveldb::Slice(reinterpret_cast<const char*>(key.data()), key.size()),
        ::leveldb::Slice(reinterpret_cast<const char*>(value.data()), value.size())
    );

    return LevelDBStatusToError(s);
}

DBError LevelDBDatabase::Delete(std::span<const uint8_t> key, bool sync)
{
    if (!m_impl->db) {
        return DBError::NOT_OPEN;
    }

    ::leveldb::WriteOptions write_options;
    write_options.sync = sync;

    ::leveldb::Status s = m_impl->db->Delete(
        write_options,
        ::leveldb::Slice(reinterpret_cast<const char*>(key.data()), key.size())
    );

    return LevelDBStatusToError(s);
}

bool LevelDBDatabase::Exists(std::span<const uint8_t> key) const
{
    if (!m_impl->db) {
        return false;
    }

    std::string value;
    ::leveldb::Status s = m_impl->db->Get(
        ::leveldb::ReadOptions(),
        ::leveldb::Slice(reinterpret_cast<const char*>(key.data()), key.size()),
        &value
    );

    return s.ok();
}

DBError LevelDBDatabase::Write(const DBBatch& batch, bool sync)
{
    if (!m_impl->db) {
        return DBError::NOT_OPEN;
    }

    const auto* leveldbBatch = dynamic_cast<const LevelDBBatch*>(&batch);
    if (!leveldbBatch) {
        return DBError::INVALID_ARGUMENT;
    }

    ::leveldb::WriteOptions write_options;
    write_options.sync = sync;

    ::leveldb::Status s = m_impl->db->Write(
        write_options,
        const_cast<::leveldb::WriteBatch*>(&leveldbBatch->GetBatch())
    );

    return LevelDBStatusToError(s);
}

std::unique_ptr<DBBatch> LevelDBDatabase::NewBatch()
{
    return std::make_unique<LevelDBBatch>();
}

std::unique_ptr<DBIterator> LevelDBDatabase::NewIterator() const
{
    if (!m_impl->db) {
        return nullptr;
    }

    ::leveldb::Iterator* it = m_impl->db->NewIterator(::leveldb::ReadOptions());
    return std::make_unique<LevelDBIterator>(it);
}

void LevelDBDatabase::Compact()
{
    if (m_impl->db) {
        m_impl->db->CompactRange(nullptr, nullptr);
    }
}

size_t LevelDBDatabase::ApproximateSize() const
{
    if (!m_impl->db) {
        return 0;
    }

    // Get approximate size of entire database
    ::leveldb::Range range;
    range.start = "";
    range.limit = "\xff\xff\xff\xff\xff\xff\xff\xff";

    uint64_t size = 0;
    m_impl->db->GetApproximateSizes(&range, 1, &size);

    return static_cast<size_t>(size);
}

#endif // USE_LEVELDB

// ============================================================================
// Factory function
// ============================================================================

std::unique_ptr<IDatabase> CreateDatabase(const std::string& type)
{
    if (type == "memory") {
        return std::make_unique<MemoryDatabase>();
    }
#ifdef USE_LEVELDB
    if (type == "leveldb") {
        return std::make_unique<LevelDBDatabase>();
    }
#endif
    return nullptr;
}

} // namespace storage
