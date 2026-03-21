// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_STORAGE_DB_H
#define INTCOIN_STORAGE_DB_H

// GCC 14 false positive: std::map with vector keys triggers spurious warning
#if defined(__GNUC__) && __GNUC__ >= 14
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wstringop-overread"
#endif

#include <version.h>

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace storage {

/**
 * SECURITY: Maximum size limits for in-memory database structures.
 *
 * These limits prevent memory exhaustion from unbounded data growth.
 * In-memory databases are primarily used for testing, but limits
 * provide defense-in-depth if accidentally used in production.
 */
static constexpr size_t MAX_MEMORY_DB_SIZE = 512 * 1024 * 1024;    // 512 MiB
static constexpr size_t MAX_BATCH_SIZE = 64 * 1024 * 1024;         // 64 MiB
static constexpr size_t MAX_MEMORY_DB_ENTRIES = 10000000;          // 10 million entries

/**
 * Database error codes.
 */
enum class DBError {
    OK = 0,
    NOT_FOUND,
    CORRUPTION,
    IO_ERROR,
    NOT_OPEN,
    INVALID_ARGUMENT,
    INTERNAL_ERROR,
};

/**
 * Convert error to string.
 */
const char* DBErrorString(DBError err);

/**
 * Database options.
 */
struct DBOptions {
    bool create_if_missing{true};
    bool error_if_exists{false};
    size_t write_buffer_size{4 * 1024 * 1024};  // 4MB
    size_t max_open_files{1000};
    size_t block_cache_size{8 * 1024 * 1024};   // 8MB
    bool compression{true};
    bool sync_writes{false};  // fsync on every write (slow but safe)

    // Database obfuscation - XOR all values with this key for privacy.
    // Empty key disables obfuscation. Key is stored in DB on creation.
    std::vector<uint8_t> obfuscation_key;

    // If true, generate a random obfuscation key on DB creation.
    // Ignored if obfuscation_key is already set.
    bool obfuscate{false};
};

// Database format version is defined in version.h
static constexpr uint32_t DB_FORMAT_VERSION = version::DB_FORMAT_VERSION;

/**
 * Obfuscation key size in bytes.
 */
static constexpr size_t OBFUSCATION_KEY_SIZE = 8;

/**
 * Database batch for atomic writes.
 */
class DBBatch {
public:
    virtual ~DBBatch() = default;

    /**
     * Put a key-value pair.
     */
    virtual void Put(std::span<const uint8_t> key, std::span<const uint8_t> value) = 0;

    /**
     * Delete a key.
     */
    virtual void Delete(std::span<const uint8_t> key) = 0;

    /**
     * Clear all operations.
     */
    virtual void Clear() = 0;

    /**
     * Get approximate size.
     */
    virtual size_t ApproximateSize() const = 0;
};

/**
 * Database iterator.
 */
class DBIterator {
public:
    virtual ~DBIterator() = default;

    /**
     * Check if iterator is valid.
     */
    virtual bool Valid() const = 0;

    /**
     * Seek to first key >= target.
     */
    virtual void Seek(std::span<const uint8_t> target) = 0;

    /**
     * Seek to first key.
     */
    virtual void SeekToFirst() = 0;

    /**
     * Seek to last key.
     */
    virtual void SeekToLast() = 0;

    /**
     * Move to next key.
     */
    virtual void Next() = 0;

    /**
     * Move to previous key.
     */
    virtual void Prev() = 0;

    /**
     * Get current key.
     */
    virtual std::span<const uint8_t> Key() const = 0;

    /**
     * Get current value.
     */
    virtual std::span<const uint8_t> Value() const = 0;

    /**
     * Get any error status.
     */
    virtual DBError Status() const = 0;
};

/**
 * Abstract database interface.
 *
 * Provides a key-value store abstraction that can be backed by
 * different implementations (LevelDB, in-memory for testing, etc.).
 */
class IDatabase {
public:
    virtual ~IDatabase() = default;

    /**
     * Open the database.
     *
     * @param path  Path to database directory
     * @param options  Database options
     * @return DBError::OK on success
     */
    virtual DBError Open(const std::string& path, const DBOptions& options = {}) = 0;

    /**
     * Close the database.
     */
    virtual void Close() = 0;

    /**
     * Check if database is open.
     */
    virtual bool IsOpen() const = 0;

    /**
     * Get a value by key.
     *
     * @param key  Key to look up
     * @param value  Output value
     * @return DBError::OK on success, DBError::NOT_FOUND if not found
     */
    virtual DBError Get(std::span<const uint8_t> key, std::vector<uint8_t>& value) const = 0;

    /**
     * Put a key-value pair.
     *
     * @param key  Key
     * @param value  Value
     * @param sync  Force fsync after write
     * @return DBError::OK on success
     */
    virtual DBError Put(std::span<const uint8_t> key, std::span<const uint8_t> value, bool sync = false) = 0;

    /**
     * Delete a key.
     *
     * @param key  Key to delete
     * @param sync  Force fsync after write
     * @return DBError::OK on success
     */
    virtual DBError Delete(std::span<const uint8_t> key, bool sync = false) = 0;

    /**
     * Check if a key exists.
     *
     * @param key  Key to check
     * @return true if key exists
     */
    virtual bool Exists(std::span<const uint8_t> key) const = 0;

    /**
     * Write a batch atomically.
     *
     * @param batch  Batch to write
     * @param sync  Force fsync after write
     * @return DBError::OK on success
     */
    virtual DBError Write(const DBBatch& batch, bool sync = false) = 0;

    /**
     * Create a new batch.
     */
    virtual std::unique_ptr<DBBatch> NewBatch() = 0;

    /**
     * Create a new iterator.
     */
    virtual std::unique_ptr<DBIterator> NewIterator() const = 0;

    /**
     * Compact the database.
     */
    virtual void Compact() = 0;

    /**
     * Get approximate database size in bytes.
     */
    virtual size_t ApproximateSize() const = 0;

    /**
     * Get database path.
     */
    virtual const std::string& GetPath() const = 0;

    /**
     * Resize the block cache dynamically.
     *
     * @param newSize  New cache size in bytes
     * @return true if resize succeeded (LevelDB only, others return false)
     */
    virtual bool ResizeCache(size_t newSize) { return false; }

    /**
     * Get the obfuscation key used by this database.
     * Returns empty vector if obfuscation is disabled.
     */
    virtual std::vector<uint8_t> GetObfuscationKey() const { return {}; }

    /**
     * Get the database format version.
     */
    virtual uint32_t GetFormatVersion() const { return DB_FORMAT_VERSION; }
};

/**
 * In-memory database implementation (for testing).
 */
class MemoryDatabase : public IDatabase {
public:
    MemoryDatabase() = default;
    ~MemoryDatabase() override;

    DBError Open(const std::string& path, const DBOptions& options = {}) override;
    void Close() override;
    bool IsOpen() const override { return m_open; }

    DBError Get(std::span<const uint8_t> key, std::vector<uint8_t>& value) const override;
    DBError Put(std::span<const uint8_t> key, std::span<const uint8_t> value, bool sync = false) override;
    DBError Delete(std::span<const uint8_t> key, bool sync = false) override;
    bool Exists(std::span<const uint8_t> key) const override;

    DBError Write(const DBBatch& batch, bool sync = false) override;
    std::unique_ptr<DBBatch> NewBatch() override;
    std::unique_ptr<DBIterator> NewIterator() const override;

    void Compact() override {}
    size_t ApproximateSize() const override;
    const std::string& GetPath() const override { return m_path; }

private:
    bool m_open{false};
    std::string m_path;
    std::map<std::vector<uint8_t>, std::vector<uint8_t>> m_data;
    mutable std::mutex m_mutex;
    size_t m_totalSize{0};  // Track total data size for memory limits
};

#ifdef USE_LEVELDB
/**
 * LevelDB database implementation (for production).
 *
 * Provides persistent key-value storage using Google's LevelDB.
 * Features:
 * - Sorted key-value store
 * - Atomic batch writes
 * - Compression (Snappy)
 * - Bloom filters for fast negative lookups
 */
class LevelDBDatabase : public IDatabase {
public:
    LevelDBDatabase();
    ~LevelDBDatabase() override;

    // Non-copyable
    LevelDBDatabase(const LevelDBDatabase&) = delete;
    LevelDBDatabase& operator=(const LevelDBDatabase&) = delete;

    DBError Open(const std::string& path, const DBOptions& options = {}) override;
    void Close() override;
    bool IsOpen() const override;

    DBError Get(std::span<const uint8_t> key, std::vector<uint8_t>& value) const override;
    DBError Put(std::span<const uint8_t> key, std::span<const uint8_t> value, bool sync = false) override;
    DBError Delete(std::span<const uint8_t> key, bool sync = false) override;
    bool Exists(std::span<const uint8_t> key) const override;

    DBError Write(const DBBatch& batch, bool sync = false) override;
    std::unique_ptr<DBBatch> NewBatch() override;
    std::unique_ptr<DBIterator> NewIterator() const override;

    void Compact() override;
    size_t ApproximateSize() const override;
    const std::string& GetPath() const override { return m_path; }

    bool ResizeCache(size_t newSize) override;
    std::vector<uint8_t> GetObfuscationKey() const override;
    uint32_t GetFormatVersion() const override;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
    std::string m_path;
    DBOptions m_options;
    std::vector<uint8_t> m_obfuscationKey;
    uint32_t m_formatVersion{DB_FORMAT_VERSION};

    // Apply obfuscation to value
    void ObfuscateValue(std::vector<uint8_t>& value) const;
    void DeobfuscateValue(std::vector<uint8_t>& value) const;
};
#endif // USE_LEVELDB

/**
 * Create a database instance.
 *
 * @param type  "memory" for in-memory, "leveldb" for LevelDB (future)
 */
std::unique_ptr<IDatabase> CreateDatabase(const std::string& type = "memory");

/**
 * Helper: convert string to byte span.
 */
inline std::span<const uint8_t> ToSpan(const std::string& str) {
    return std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(str.data()), str.size());
}

/**
 * Helper: convert byte span to string.
 */
inline std::string ToString(std::span<const uint8_t> span) {
    return std::string(reinterpret_cast<const char*>(span.data()), span.size());
}

} // namespace storage

#if defined(__GNUC__) && __GNUC__ >= 14
#pragma GCC diagnostic pop
#endif

#endif // INTCOIN_STORAGE_DB_H
