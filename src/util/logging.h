// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_UTIL_LOGGING_H
#define INTCOIN_UTIL_LOGGING_H

#include <atomic>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace logging {

/**
 * Log severity levels.
 */
enum class Level : uint8_t {
    TRACE = 0,     // Detailed tracing (disabled in release)
    DBG = 1,       // Debug information (not DEBUG - conflicts with build macro)
    INFO = 2,      // General informational messages
    WARNING = 3,   // Warning conditions
    ERR = 4,       // Error conditions (not ERROR - conflicts with Windows macro)
    CRITICAL = 5   // Critical failures
};

/**
 * Log categories for filtering.
 */
enum class Category : uint32_t {
    NONE        = 0,
    NET         = (1 << 0),   // Network/P2P
    MEMPOOL     = (1 << 1),   // Transaction mempool
    VALIDATION  = (1 << 2),   // Block/tx validation
    MINING      = (1 << 3),   // Mining operations
    WALLET      = (1 << 4),   // Wallet operations
    RPC         = (1 << 5),   // RPC requests
    SYNC        = (1 << 6),   // Block synchronization
    FORK        = (1 << 7),   // Fork protection/reorg
    CONSENSUS   = (1 << 8),   // Consensus rules
    DB          = (1 << 9),   // Database operations
    LOCK        = (1 << 10),  // Lock acquisition
    POW         = (1 << 11),  // Proof of work
    ALL         = 0xFFFFFFFF
};

inline Category operator|(Category a, Category b) {
    return static_cast<Category>(static_cast<uint32_t>(a) | static_cast<uint32_t>(b));
}

inline Category operator&(Category a, Category b) {
    return static_cast<Category>(static_cast<uint32_t>(a) & static_cast<uint32_t>(b));
}

inline bool HasCategory(Category mask, Category cat) {
    return (static_cast<uint32_t>(mask) & static_cast<uint32_t>(cat)) != 0;
}

/**
 * Log entry structure.
 */
struct LogEntry {
    std::chrono::system_clock::time_point timestamp;
    Level level;
    Category category;
    std::string source;     // Source file:line
    std::string message;
};

/**
 * Log sink interface for custom output handling.
 */
class ILogSink {
public:
    virtual ~ILogSink() = default;
    virtual void Write(const LogEntry& entry) = 0;
    virtual void Flush() = 0;
};

/**
 * Console log sink (stderr).
 */
class ConsoleSink : public ILogSink {
public:
    void Write(const LogEntry& entry) override;
    void Flush() override;

    void SetColorEnabled(bool enabled) { m_color_enabled = enabled; }

private:
    bool m_color_enabled{true};
    std::mutex m_mutex;
};

/**
 * File log sink.
 */
class FileSink : public ILogSink {
public:
    explicit FileSink(const std::string& path);
    ~FileSink() override;

    void Write(const LogEntry& entry) override;
    void Flush() override;

    bool IsOpen() const { return m_file.is_open(); }
    const std::string& GetPath() const { return m_path; }

    /** Rotate log file if it exceeds max size */
    void RotateIfNeeded(size_t maxBytes = 10 * 1024 * 1024);

private:
    std::string m_path;
    std::ofstream m_file;
    std::mutex m_mutex;
    size_t m_bytes_written{0};
};

/**
 * Callback log sink for custom handling.
 */
class CallbackSink : public ILogSink {
public:
    using Callback = std::function<void(const LogEntry&)>;

    explicit CallbackSink(Callback cb) : m_callback(std::move(cb)) {}

    void Write(const LogEntry& entry) override {
        if (m_callback) m_callback(entry);
    }
    void Flush() override {}

private:
    Callback m_callback;
};

/**
 * Ring buffer log sink for storing recent log entries.
 * Thread-safe circular buffer with configurable capacity.
 */
class RingBufferSink : public ILogSink {
public:
    explicit RingBufferSink(size_t capacity = 1000) : m_capacity(capacity) {
        m_entries.reserve(capacity);
    }

    void Write(const LogEntry& entry) override {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_entries.size() < m_capacity) {
            m_entries.push_back(entry);
        } else {
            m_entries[m_write_pos] = entry;
        }
        m_write_pos = (m_write_pos + 1) % m_capacity;
    }

    void Flush() override {}

    /** Get recent log entries (newest first) */
    std::vector<LogEntry> GetRecentEntries(size_t count = 100) const {
        std::lock_guard<std::mutex> lock(m_mutex);
        std::vector<LogEntry> result;
        size_t available = std::min(count, m_entries.size());
        result.reserve(available);

        // Read entries in reverse order (newest first)
        for (size_t i = 0; i < available; ++i) {
            size_t idx = (m_write_pos + m_capacity - 1 - i) % m_capacity;
            if (idx < m_entries.size()) {
                result.push_back(m_entries[idx]);
            }
        }
        return result;
    }

    /** Clear all entries */
    void Clear() {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_entries.clear();
        m_write_pos = 0;
    }

    size_t Size() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_entries.size();
    }

private:
    size_t m_capacity;
    std::vector<LogEntry> m_entries;
    size_t m_write_pos{0};
    mutable std::mutex m_mutex;
};

/**
 * Main logger class.
 */
class Logger {
public:
    static Logger& Instance();

    // Initialization
    void Initialize(Level minLevel = Level::INFO,
                   Category enabledCategories = Category::ALL);
    void Shutdown();

    // Sink management
    void AddSink(std::shared_ptr<ILogSink> sink);
    void RemoveSink(ILogSink* sink);
    void ClearSinks();

    // Configuration
    void SetMinLevel(Level level) { m_min_level = level; }
    Level GetMinLevel() const { return m_min_level; }

    void SetEnabledCategories(Category cats) { m_enabled_categories = cats; }
    Category GetEnabledCategories() const { return m_enabled_categories; }

    void EnableCategory(Category cat);
    void DisableCategory(Category cat);
    bool IsCategoryEnabled(Category cat) const;

    // Logging methods
    void Log(Level level, Category category, const std::string& source,
             const std::string& message);

    // Convenience methods
    void Trace(Category cat, const std::string& src, const std::string& msg) {
        Log(Level::TRACE, cat, src, msg);
    }
    void Debug(Category cat, const std::string& src, const std::string& msg) {
        Log(Level::DBG, cat, src, msg);
    }
    void Info(Category cat, const std::string& src, const std::string& msg) {
        Log(Level::INFO, cat, src, msg);
    }
    void Warning(Category cat, const std::string& src, const std::string& msg) {
        Log(Level::WARNING, cat, src, msg);
    }
    void Error(Category cat, const std::string& src, const std::string& msg) {
        Log(Level::ERR, cat, src, msg);
    }
    void Critical(Category cat, const std::string& src, const std::string& msg) {
        Log(Level::CRITICAL, cat, src, msg);
    }

    // Flush all sinks
    void Flush();

    // Statistics
    uint64_t GetLogCount() const { return m_log_count.load(); }

    // Recent logs access (from internal ring buffer)
    std::vector<LogEntry> GetRecentLogs(size_t count = 100) const;

private:
    Logger() = default;
    ~Logger();

    std::vector<std::shared_ptr<ILogSink>> m_sinks;
    mutable std::mutex m_sinks_mutex;

    // Internal ring buffer for recent log access
    std::shared_ptr<RingBufferSink> m_ring_buffer;

    std::atomic<Level> m_min_level{Level::INFO};
    std::atomic<Category> m_enabled_categories{Category::ALL};
    std::atomic<uint64_t> m_log_count{0};
    std::atomic<bool> m_initialized{false};
};

// Global access
Logger& GetLogger();

// Helper macros for source location
#define LOG_SOURCE __FILE__ ":" + std::to_string(__LINE__)

// Convenience macros
#define LOG_TRACE(cat, msg) \
    logging::GetLogger().Trace(cat, LOG_SOURCE, msg)
#define LOG_DEBUG(cat, msg) \
    logging::GetLogger().Debug(cat, LOG_SOURCE, msg)
#define LOG_INFO(cat, msg) \
    logging::GetLogger().Info(cat, LOG_SOURCE, msg)
#define LOG_WARNING(cat, msg) \
    logging::GetLogger().Warning(cat, LOG_SOURCE, msg)
#define LOG_ERROR(cat, msg) \
    logging::GetLogger().Error(cat, LOG_SOURCE, msg)
#define LOG_CRITICAL(cat, msg) \
    logging::GetLogger().Critical(cat, LOG_SOURCE, msg)

// Category-specific convenience macros
#define LogFork(level, msg) \
    logging::GetLogger().Log(level, logging::Category::FORK, LOG_SOURCE, msg)
#define LogNet(level, msg) \
    logging::GetLogger().Log(level, logging::Category::NET, LOG_SOURCE, msg)
#define LogValidation(level, msg) \
    logging::GetLogger().Log(level, logging::Category::VALIDATION, LOG_SOURCE, msg)
#define LogMining(level, msg) \
    logging::GetLogger().Log(level, logging::Category::MINING, LOG_SOURCE, msg)

// Printf-style formatting helper
std::string FormatLogMessage(const char* fmt, ...);

// Convert level/category to string
const char* LevelToString(Level level);
const char* CategoryToString(Category category);

} // namespace logging

#endif // INTCOIN_UTIL_LOGGING_H
