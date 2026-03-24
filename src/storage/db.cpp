// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <storage/db.h>

#include <algorithm>
#include <filesystem>
#include <random>

#ifdef USE_LEVELDB
#include <leveldb/db.h>
#include <leveldb/cache.h>
#include <leveldb/filter_policy.h>
#include <leveldb/write_batch.h>
#endif

namespace storage {

// Database metadata keys (stored without obfuscation)
// Use high byte values (0xFE, 0xFF) so metadata sorts after normal data keys
static constexpr uint8_t DB_META_OBFUSCATION_KEY = 0xFE;  // -> obfuscation key
static constexpr uint8_t DB_META_FORMAT_VERSION = 0xFF;   // -> format version

/**
 * Check if a key is a metadata key (should not be obfuscated).
 */
static bool IsMetadataKey(std::span<const uint8_t> key)
{
    return !key.empty() && (key[0] == DB_META_OBFUSCATION_KEY || key[0] == DB_META_FORMAT_VERSION);
}

/**
 * Generate a random obfuscation key.
 */
static std::vector<uint8_t> GenerateObfuscationKey()
{
    std::vector<uint8_t> key(OBFUSCATION_KEY_SIZE);
    std::random_device rd;
    std::mt19937 gen(rd());
    std::uniform_int_distribution<unsigned int> dist(0, 255);
    for (auto& byte : key) {
        byte = static_cast<uint8_t>(dist(gen));
    }
    return key;
}

/**
 * XOR a value with the obfuscation key.
 */
static void XorWithKey(std::vector<uint8_t>& value, const std::vector<uint8_t>& key)
{
    if (key.empty()) return;
    for (size_t i = 0; i < value.size(); ++i) {
        value[i] ^= key[i % key.size()];
    }
}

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

// LevelDB batch wrapper with obfuscation support
class LevelDBBatch : public DBBatch {
public:
    explicit LevelDBBatch(const std::vector<uint8_t>& obfuscationKey = {})
        : m_obfuscationKey(obfuscationKey) {}

    void Put(std::span<const uint8_t> key, std::span<const uint8_t> value) override
    {
        // Store key for metadata check
        std::vector<uint8_t> keyVec(key.begin(), key.end());
        std::vector<uint8_t> valueVec(value.begin(), value.end());

        // Obfuscate unless it's a metadata key
        if (!IsMetadataKey(key) && !m_obfuscationKey.empty()) {
            XorWithKey(valueVec, m_obfuscationKey);
        }

        m_batch.Put(
            ::leveldb::Slice(reinterpret_cast<const char*>(keyVec.data()), keyVec.size()),
            ::leveldb::Slice(reinterpret_cast<const char*>(valueVec.data()), valueVec.size())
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
    std::vector<uint8_t> m_obfuscationKey;
};

// LevelDB iterator wrapper with deobfuscation support
class LevelDBIterator : public DBIterator {
public:
    explicit LevelDBIterator(::leveldb::Iterator* it, const std::vector<uint8_t>& obfuscationKey = {})
        : m_it{it}, m_obfuscationKey(obfuscationKey) {}
    ~LevelDBIterator() override { delete m_it; }

    bool Valid() const override
    {
        return m_it && m_it->Valid();
    }

    void Seek(std::span<const uint8_t> target) override
    {
        if (m_it) {
            m_it->Seek(::leveldb::Slice(reinterpret_cast<const char*>(target.data()), target.size()));
            m_valueCache.clear();  // Invalidate cached value
        }
    }

    void SeekToFirst() override
    {
        if (m_it) {
            m_it->SeekToFirst();
            m_valueCache.clear();
        }
    }

    void SeekToLast() override
    {
        if (m_it) {
            m_it->SeekToLast();
            m_valueCache.clear();
        }
    }

    void Next() override
    {
        if (m_it && m_it->Valid()) {
            m_it->Next();
            m_valueCache.clear();
        }
    }

    void Prev() override
    {
        if (m_it && m_it->Valid()) {
            m_it->Prev();
            m_valueCache.clear();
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
            // Cache deobfuscated value
            if (m_valueCache.empty()) {
                ::leveldb::Slice value = m_it->value();
                m_valueCache.assign(
                    reinterpret_cast<const uint8_t*>(value.data()),
                    reinterpret_cast<const uint8_t*>(value.data()) + value.size());

                // Deobfuscate unless it's a metadata key
                ::leveldb::Slice key = m_it->key();
                std::span<const uint8_t> keySpan(
                    reinterpret_cast<const uint8_t*>(key.data()), key.size());
                if (!IsMetadataKey(keySpan) && !m_obfuscationKey.empty()) {
                    XorWithKey(m_valueCache, m_obfuscationKey);
                }
            }
            return std::span<const uint8_t>(m_valueCache);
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
    std::vector<uint8_t> m_obfuscationKey;
    mutable std::vector<uint8_t> m_valueCache;  // Cache deobfuscated value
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
    if (!s.ok()) {
        return LevelDBStatusToError(s);
    }

    // Load or create obfuscation key
    std::vector<uint8_t> obfuscationKeyKey = {DB_META_OBFUSCATION_KEY};
    std::string existingKey;
    s = m_impl->db->Get(::leveldb::ReadOptions(),
        ::leveldb::Slice(reinterpret_cast<const char*>(obfuscationKeyKey.data()), obfuscationKeyKey.size()),
        &existingKey);

    if (s.ok()) {
        // Use existing obfuscation key
        m_obfuscationKey.assign(existingKey.begin(), existingKey.end());
    } else if (s.IsNotFound()) {
        // New database - set up obfuscation
        if (!options.obfuscation_key.empty()) {
            m_obfuscationKey = options.obfuscation_key;
        } else if (options.obfuscate) {
            m_obfuscationKey = GenerateObfuscationKey();
        }

        // Store obfuscation key if we have one
        if (!m_obfuscationKey.empty()) {
            ::leveldb::WriteOptions write_opts;
            write_opts.sync = true;
            m_impl->db->Put(write_opts,
                ::leveldb::Slice(reinterpret_cast<const char*>(obfuscationKeyKey.data()), obfuscationKeyKey.size()),
                ::leveldb::Slice(reinterpret_cast<const char*>(m_obfuscationKey.data()), m_obfuscationKey.size()));
        }
    }

    // Load format version (written only when obfuscation is enabled or for upgrades)
    std::vector<uint8_t> formatVersionKey = {DB_META_FORMAT_VERSION};
    std::string versionStr;
    s = m_impl->db->Get(::leveldb::ReadOptions(),
        ::leveldb::Slice(reinterpret_cast<const char*>(formatVersionKey.data()), formatVersionKey.size()),
        &versionStr);

    if (s.ok() && versionStr.size() == 4) {
        m_formatVersion = static_cast<uint32_t>(static_cast<uint8_t>(versionStr[0])) |
                         (static_cast<uint32_t>(static_cast<uint8_t>(versionStr[1])) << 8) |
                         (static_cast<uint32_t>(static_cast<uint8_t>(versionStr[2])) << 16) |
                         (static_cast<uint32_t>(static_cast<uint8_t>(versionStr[3])) << 24);
    } else {
        // New database or no version stored - use current version
        // Only write format version if obfuscation is enabled (to track the db format)
        m_formatVersion = DB_FORMAT_VERSION;

        if (!m_obfuscationKey.empty()) {
            std::vector<uint8_t> versionData = {
                static_cast<uint8_t>(m_formatVersion & 0xFF),
                static_cast<uint8_t>((m_formatVersion >> 8) & 0xFF),
                static_cast<uint8_t>((m_formatVersion >> 16) & 0xFF),
                static_cast<uint8_t>((m_formatVersion >> 24) & 0xFF)
            };
            ::leveldb::WriteOptions write_opts;
            write_opts.sync = true;
            m_impl->db->Put(write_opts,
                ::leveldb::Slice(reinterpret_cast<const char*>(formatVersionKey.data()), formatVersionKey.size()),
                ::leveldb::Slice(reinterpret_cast<const char*>(versionData.data()), versionData.size()));
        }
    }

    return DBError::OK;
}

void LevelDBDatabase::ObfuscateValue(std::vector<uint8_t>& value) const
{
    XorWithKey(value, m_obfuscationKey);
}

void LevelDBDatabase::DeobfuscateValue(std::vector<uint8_t>& value) const
{
    XorWithKey(value, m_obfuscationKey);  // XOR is symmetric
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
        // Deobfuscate unless it's a metadata key
        if (!IsMetadataKey(key)) {
            DeobfuscateValue(value);
        }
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
    write_options.sync = sync || m_options.sync_writes;

    // Obfuscate value unless it's a metadata key
    std::vector<uint8_t> obfuscatedValue(value.begin(), value.end());
    if (!IsMetadataKey(key)) {
        ObfuscateValue(obfuscatedValue);
    }

    ::leveldb::Status s = m_impl->db->Put(
        write_options,
        ::leveldb::Slice(reinterpret_cast<const char*>(key.data()), key.size()),
        ::leveldb::Slice(reinterpret_cast<const char*>(obfuscatedValue.data()), obfuscatedValue.size())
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
    return std::make_unique<LevelDBBatch>(m_obfuscationKey);
}

std::unique_ptr<DBIterator> LevelDBDatabase::NewIterator() const
{
    if (!m_impl->db) {
        return nullptr;
    }

    ::leveldb::Iterator* it = m_impl->db->NewIterator(::leveldb::ReadOptions());
    return std::make_unique<LevelDBIterator>(it, m_obfuscationKey);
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

bool LevelDBDatabase::ResizeCache(size_t newSize)
{
    if (!m_impl->db) {
        return false;
    }

    // LevelDB doesn't support dynamic cache resizing directly.
    // We need to close and reopen the database with new options.
    // For now, we just update the option and it takes effect on next open.
    m_options.block_cache_size = newSize;

    // Create new cache and swap
    ::leveldb::Cache* newCache = ::leveldb::NewLRUCache(newSize);
    if (!newCache) {
        return false;
    }

    // Note: LevelDB doesn't support swapping cache at runtime.
    // The new cache size takes effect on next database open.
    // For dynamic resize, we'd need to close/reopen which is disruptive.
    delete newCache;

    return true;  // Option updated for next open
}

std::vector<uint8_t> LevelDBDatabase::GetObfuscationKey() const
{
    return m_obfuscationKey;
}

uint32_t LevelDBDatabase::GetFormatVersion() const
{
    return m_formatVersion;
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
