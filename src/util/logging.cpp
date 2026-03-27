// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <util/logging.h>

#include <cstdarg>
#include <cstdio>
#include <ctime>
#include <iomanip>
#include <iostream>
#include <sstream>

namespace logging {

// ============================================================================
// String Conversion Helpers
// ============================================================================

const char* LevelToString(Level level) {
    switch (level) {
        case Level::TRACE:    return "TRACE";
        case Level::DBG:    return "DEBUG";
        case Level::INFO:     return "INFO";
        case Level::WARNING:  return "WARN";
        case Level::ERR:      return "ERROR";
        case Level::CRITICAL: return "CRIT";
        default:              return "???";
    }
}

const char* CategoryToString(Category category) {
    switch (category) {
        case Category::NONE:       return "NONE";
        case Category::NET:        return "NET";
        case Category::MEMPOOL:    return "MEMPOOL";
        case Category::VALIDATION: return "VALID";
        case Category::MINING:     return "MINING";
        case Category::WALLET:     return "WALLET";
        case Category::RPC:        return "RPC";
        case Category::SYNC:       return "SYNC";
        case Category::FORK:       return "FORK";
        case Category::CONSENSUS:  return "CONSENSUS";
        case Category::DB:         return "DB";
        case Category::LOCK:       return "LOCK";
        case Category::POW:        return "POW";
        case Category::ALL:        return "ALL";
        default:                   return "???";
    }
}

std::string FormatLogMessage(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);

    // Determine required size
    va_list args_copy;
    va_copy(args_copy, args);
    int size = std::vsnprintf(nullptr, 0, fmt, args_copy);
    va_end(args_copy);

    if (size < 0) {
        va_end(args);
        return "[format error]";
    }

    // Format the string
    std::string result(static_cast<size_t>(size) + 1, '\0');
    std::vsnprintf(result.data(), result.size(), fmt, args);
    va_end(args);

    // Remove trailing null
    result.resize(static_cast<size_t>(size));
    return result;
}

// ============================================================================
// Format Log Entry
// ============================================================================

static std::string FormatTimestamp(const std::chrono::system_clock::time_point& tp) {
    auto time_t_val = std::chrono::system_clock::to_time_t(tp);
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        tp.time_since_epoch()) % 1000;

    std::tm tm_val;
#ifdef _WIN32
    localtime_s(&tm_val, &time_t_val);
#else
    localtime_r(&time_t_val, &tm_val);
#endif

    std::ostringstream oss;
    oss << std::put_time(&tm_val, "%Y-%m-%d %H:%M:%S")
        << '.' << std::setfill('0') << std::setw(3) << ms.count();
    return oss.str();
}

static std::string FormatEntry(const LogEntry& entry, bool color) {
    std::ostringstream oss;

    // ANSI color codes
    const char* level_color = "";
    const char* reset = "";

    if (color) {
        reset = "\033[0m";
        switch (entry.level) {
            case Level::TRACE:    level_color = "\033[90m"; break;  // Gray
            case Level::DBG:    level_color = "\033[36m"; break;  // Cyan
            case Level::INFO:     level_color = "\033[32m"; break;  // Green
            case Level::WARNING:  level_color = "\033[33m"; break;  // Yellow
            case Level::ERR:      level_color = "\033[31m"; break;  // Red
            case Level::CRITICAL: level_color = "\033[35m"; break;  // Magenta
            default: break;
        }
    }

    oss << FormatTimestamp(entry.timestamp) << " "
        << level_color << "[" << LevelToString(entry.level) << "]" << reset << " "
        << "[" << CategoryToString(entry.category) << "] "
        << entry.message;

    return oss.str();
}

// ============================================================================
// Console Sink
// ============================================================================

void ConsoleSink::Write(const LogEntry& entry) {
    std::lock_guard<std::mutex> lock(m_mutex);
    std::cerr << FormatEntry(entry, m_color_enabled) << std::endl;
}

void ConsoleSink::Flush() {
    std::lock_guard<std::mutex> lock(m_mutex);
    std::cerr.flush();
}

// ============================================================================
// File Sink
// ============================================================================

FileSink::FileSink(const std::string& path) : m_path(path) {
    m_file.open(path, std::ios::app);
}

FileSink::~FileSink() {
    if (m_file.is_open()) {
        m_file.flush();
        m_file.close();
    }
}

void FileSink::Write(const LogEntry& entry) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_file.is_open()) return;

    std::string formatted = FormatEntry(entry, false);
    m_file << formatted << "\n";
    m_bytes_written += formatted.size() + 1;
}

void FileSink::Flush() {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_file.is_open()) {
        m_file.flush();
    }
}

void FileSink::RotateIfNeeded(size_t maxBytes) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_bytes_written < maxBytes) return;

    // Close current file
    if (m_file.is_open()) {
        m_file.close();
    }

    // Rename to .old (overwriting any existing .old)
    std::string old_path = m_path + ".old";
    std::remove(old_path.c_str());
    std::rename(m_path.c_str(), old_path.c_str());

    // Open new file
    m_file.open(m_path, std::ios::app);
    m_bytes_written = 0;
}

// ============================================================================
// Logger
// ============================================================================

Logger& Logger::Instance() {
    static Logger instance;
    return instance;
}

Logger::~Logger() {
    Shutdown();
}

void Logger::Initialize(Level minLevel, Category enabledCategories) {
    m_min_level = minLevel;
    m_enabled_categories = enabledCategories;

    // Create internal ring buffer for recent log access
    m_ring_buffer = std::make_shared<RingBufferSink>(1000);
    AddSink(m_ring_buffer);

    // Add default console sink
    AddSink(std::make_shared<ConsoleSink>());

    m_initialized = true;
}

void Logger::Shutdown() {
    if (!m_initialized.exchange(false)) return;

    Flush();

    std::lock_guard<std::mutex> lock(m_sinks_mutex);
    m_sinks.clear();
}

void Logger::AddSink(std::shared_ptr<ILogSink> sink) {
    std::lock_guard<std::mutex> lock(m_sinks_mutex);
    m_sinks.push_back(std::move(sink));
}

void Logger::RemoveSink(ILogSink* sink) {
    std::lock_guard<std::mutex> lock(m_sinks_mutex);
    m_sinks.erase(
        std::remove_if(m_sinks.begin(), m_sinks.end(),
                       [sink](const auto& s) { return s.get() == sink; }),
        m_sinks.end());
}

void Logger::ClearSinks() {
    std::lock_guard<std::mutex> lock(m_sinks_mutex);
    m_sinks.clear();
}

void Logger::EnableCategory(Category cat) {
    m_enabled_categories = m_enabled_categories.load() | cat;
}

void Logger::DisableCategory(Category cat) {
    auto current = static_cast<uint32_t>(m_enabled_categories.load());
    auto mask = ~static_cast<uint32_t>(cat);
    m_enabled_categories = static_cast<Category>(current & mask);
}

bool Logger::IsCategoryEnabled(Category cat) const {
    return HasCategory(m_enabled_categories.load(), cat);
}

void Logger::Log(Level level, Category category, const std::string& source,
                 const std::string& message) {
    // Quick filter checks
    if (level < m_min_level.load()) return;
    if (!IsCategoryEnabled(category)) return;

    // Create entry
    LogEntry entry;
    entry.timestamp = std::chrono::system_clock::now();
    entry.level = level;
    entry.category = category;
    entry.source = source;
    entry.message = message;

    // Write to all sinks
    {
        std::lock_guard<std::mutex> lock(m_sinks_mutex);
        for (auto& sink : m_sinks) {
            sink->Write(entry);
        }
    }

    ++m_log_count;
}

void Logger::Flush() {
    std::lock_guard<std::mutex> lock(m_sinks_mutex);
    for (auto& sink : m_sinks) {
        sink->Flush();
    }
}

std::vector<LogEntry> Logger::GetRecentLogs(size_t count) const {
    if (m_ring_buffer) {
        return m_ring_buffer->GetRecentEntries(count);
    }
    return {};
}

// Global access
Logger& GetLogger() {
    return Logger::Instance();
}

} // namespace logging
