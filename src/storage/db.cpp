// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <storage/db.h>

#include <algorithm>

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
        m_ops.push_back({
            Operation::Type::PUT,
            std::vector<uint8_t>(key.begin(), key.end()),
            std::vector<uint8_t>(value.begin(), value.end())
        });
    }

    void Delete(std::span<const uint8_t> key) override
    {
        m_ops.push_back({
            Operation::Type::DELETE,
            std::vector<uint8_t>(key.begin(), key.end()),
            {}
        });
    }

    void Clear() override
    {
        m_ops.clear();
    }

    size_t ApproximateSize() const override
    {
        size_t size = 0;
        for (const auto& op : m_ops) {
            size += op.key.size() + op.value.size() + sizeof(Operation::Type);
        }
        return size;
    }

    const std::vector<Operation>& GetOperations() const { return m_ops; }

private:
    std::vector<Operation> m_ops;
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

    std::vector<uint8_t> keyVec(key.begin(), key.end());
    std::vector<uint8_t> valueVec(value.begin(), value.end());
    m_data[keyVec] = valueVec;

    return DBError::OK;
}

DBError MemoryDatabase::Delete(std::span<const uint8_t> key, bool /*sync*/)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_open) {
        return DBError::NOT_OPEN;
    }

    std::vector<uint8_t> keyVec(key.begin(), key.end());
    m_data.erase(keyVec);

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

    for (const auto& op : memBatch->GetOperations()) {
        if (op.type == MemoryBatch::Operation::Type::PUT) {
            m_data[op.key] = op.value;
        } else {
            m_data.erase(op.key);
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
// Factory function
// ============================================================================

std::unique_ptr<IDatabase> CreateDatabase(const std::string& type)
{
    if (type == "memory") {
        return std::make_unique<MemoryDatabase>();
    }
    // Future: add "leveldb" support
    return nullptr;
}

} // namespace storage
