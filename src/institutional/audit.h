// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_INSTITUTIONAL_AUDIT_H
#define INTCOIN_INSTITUTIONAL_AUDIT_H

#include <primitives/uint256.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace institutional {

/**
 * Audit event categories for compliance tracking.
 */
enum class AuditCategory {
    // Authentication & Access
    AUTH_LOGIN,
    AUTH_LOGOUT,
    AUTH_FAILED,
    AUTH_WALLET_UNLOCK,
    AUTH_WALLET_LOCK,

    // Key Management
    KEY_GENERATED,
    KEY_IMPORTED,
    KEY_EXPORTED,
    KEY_DERIVED,
    KEY_ROTATED,

    // Transaction Operations
    TX_CREATED,
    TX_SIGNED,
    TX_BROADCAST,
    TX_RECEIVED,
    TX_ABANDONED,

    // Approval Workflow
    APPROVAL_REQUESTED,
    APPROVAL_GRANTED,
    APPROVAL_DENIED,
    APPROVAL_EXPIRED,

    // Policy & Configuration
    POLICY_CREATED,
    POLICY_UPDATED,
    POLICY_DELETED,
    POLICY_VIOLATION,

    // Whitelist Management
    WHITELIST_ADDED,
    WHITELIST_REMOVED,
    WHITELIST_BLOCKED,

    // Role Management
    ROLE_ASSIGNED,
    ROLE_REVOKED,
    PERMISSION_DENIED,

    // Administrative
    CONFIG_CHANGED,
    BACKUP_CREATED,
    BACKUP_RESTORED,

    // System Events
    SYSTEM_STARTUP,
    SYSTEM_SHUTDOWN,
    SYSTEM_ERROR
};

/**
 * Severity levels for audit events.
 */
enum class AuditSeverity {
    INFO,       // Normal operations
    WARNING,    // Potential issues
    ERROR,      // Operation failures
    CRITICAL,   // Security-related failures
    ALERT       // Immediate attention required
};

/**
 * Structure representing a single audit event.
 */
struct AuditEvent {
    uint64_t id{0};
    std::chrono::system_clock::time_point timestamp;
    AuditCategory category;
    AuditSeverity severity;
    std::string action;
    std::string actor;              // User/role that performed the action
    std::string sourceIp;           // Source IP if RPC
    std::string walletId;           // Wallet identifier if applicable
    std::string resourceId;         // Transaction ID, address, etc.
    std::map<std::string, std::string> details;
    std::string result;             // "success", "failure", "pending"
    std::string errorMessage;       // If result is failure

    /**
     * Serialize to JSON for logging.
     */
    std::string ToJson() const;

    /**
     * Serialize to CSV format.
     */
    std::string ToCsv() const;
};

/**
 * Audit log sink interface.
 * Implement this to send audit events to different destinations.
 */
class IAuditSink {
public:
    virtual ~IAuditSink() = default;
    virtual void Write(const AuditEvent& event) = 0;
    virtual void Flush() = 0;
    virtual std::string GetName() const = 0;
};

/**
 * File-based audit sink with rotation support.
 */
class FileAuditSink : public IAuditSink {
public:
    struct Config {
        std::filesystem::path basePath;
        std::string filePrefix{"audit"};
        bool jsonFormat{true};          // JSON or CSV
        size_t maxFileSizeBytes{100 * 1024 * 1024};  // 100 MB
        size_t maxFiles{90};             // Keep 90 days
        bool compressRotated{true};
    };

    explicit FileAuditSink(const Config& config);
    ~FileAuditSink() override;

    void Write(const AuditEvent& event) override;
    void Flush() override;
    std::string GetName() const override { return "file"; }

private:
    void RotateIfNeeded();
    void OpenNewFile();
    void CompressOldFiles();

    Config m_config;
    std::ofstream m_file;
    std::filesystem::path m_currentPath;
    size_t m_currentSize{0};
    std::mutex m_mutex;
};

/**
 * Syslog audit sink for enterprise SIEM integration.
 */
class SyslogAuditSink : public IAuditSink {
public:
    struct Config {
        std::string host{"localhost"};
        uint16_t port{514};
        std::string facility{"local0"};
        std::string appName{"intcoind"};
        bool useTls{false};
    };

    explicit SyslogAuditSink(const Config& config);
    ~SyslogAuditSink() override;

    void Write(const AuditEvent& event) override;
    void Flush() override;
    std::string GetName() const override { return "syslog"; }

private:
    Config m_config;
    int m_socket{-1};
    std::mutex m_mutex;
};

/**
 * Callback-based audit sink for custom integrations.
 */
class CallbackAuditSink : public IAuditSink {
public:
    using Callback = std::function<void(const AuditEvent&)>;

    explicit CallbackAuditSink(Callback callback, const std::string& name = "callback");

    void Write(const AuditEvent& event) override;
    void Flush() override;
    std::string GetName() const override { return m_name; }

private:
    Callback m_callback;
    std::string m_name;
};

/**
 * Central audit logging manager.
 *
 * Thread-safe singleton for recording all security-relevant events.
 * Supports multiple output sinks (file, syslog, callback).
 *
 * Usage:
 *   auto& audit = AuditLog::GetInstance();
 *   audit.Log(AuditCategory::TX_CREATED, "create_transaction",
 *             "admin", "192.168.1.1", "wallet1", txid,
 *             {{"amount", "1000"}, {"destination", "addr1"}});
 */
class AuditLog {
public:
    /**
     * Get the singleton instance.
     */
    static AuditLog& GetInstance();

    /**
     * Initialize the audit log with configuration.
     */
    void Initialize(const std::filesystem::path& dataDir, bool enableSyslog = false);

    /**
     * Shutdown and flush all sinks.
     */
    void Shutdown();

    /**
     * Add a custom sink.
     */
    void AddSink(std::shared_ptr<IAuditSink> sink);

    /**
     * Remove a sink by name.
     */
    void RemoveSink(const std::string& name);

    /**
     * Log an audit event.
     */
    void Log(AuditCategory category,
             const std::string& action,
             const std::string& actor = "",
             const std::string& sourceIp = "",
             const std::string& walletId = "",
             const std::string& resourceId = "",
             const std::map<std::string, std::string>& details = {},
             AuditSeverity severity = AuditSeverity::INFO,
             const std::string& result = "success",
             const std::string& errorMessage = "");

    /**
     * Log with simplified interface.
     */
    void LogSuccess(AuditCategory category, const std::string& action,
                    const std::string& actor = "",
                    const std::map<std::string, std::string>& details = {});

    void LogFailure(AuditCategory category, const std::string& action,
                    const std::string& error,
                    const std::string& actor = "",
                    const std::map<std::string, std::string>& details = {});

    void LogWarning(AuditCategory category, const std::string& action,
                    const std::string& actor = "",
                    const std::map<std::string, std::string>& details = {});

    void LogCritical(AuditCategory category, const std::string& action,
                     const std::string& actor = "",
                     const std::map<std::string, std::string>& details = {});

    /**
     * Query recent audit events (for RPC).
     */
    std::vector<AuditEvent> GetRecentEvents(size_t count = 100,
                                             std::optional<AuditCategory> categoryFilter = std::nullopt,
                                             std::optional<std::string> actorFilter = std::nullopt) const;

    /**
     * Get statistics.
     */
    struct Stats {
        uint64_t totalEvents{0};
        uint64_t errorCount{0};
        uint64_t warningCount{0};
        std::chrono::system_clock::time_point lastEvent;
        std::map<AuditCategory, uint64_t> eventsByCategory;
    };
    Stats GetStats() const;

    /**
     * Check if audit logging is enabled.
     */
    bool IsEnabled() const { return m_enabled; }

    /**
     * Enable/disable audit logging.
     */
    void SetEnabled(bool enabled) { m_enabled = enabled; }

private:
    AuditLog() = default;
    ~AuditLog();

    AuditLog(const AuditLog&) = delete;
    AuditLog& operator=(const AuditLog&) = delete;

    mutable std::mutex m_mutex;
    std::vector<std::shared_ptr<IAuditSink>> m_sinks;
    std::vector<AuditEvent> m_recentEvents;
    static constexpr size_t MAX_RECENT_EVENTS = 10000;
    uint64_t m_nextEventId{1};
    bool m_enabled{true};
    bool m_initialized{false};
    Stats m_stats;
};

/**
 * Helper to convert category to string.
 */
std::string AuditCategoryToString(AuditCategory category);
AuditCategory StringToAuditCategory(const std::string& str);

/**
 * Helper to convert severity to string.
 */
std::string AuditSeverityToString(AuditSeverity severity);

/**
 * RAII helper for audit logging scope.
 */
class AuditScope {
public:
    AuditScope(AuditCategory category, const std::string& action,
               const std::string& actor = "",
               const std::map<std::string, std::string>& details = {});
    ~AuditScope();

    void SetResult(const std::string& result, const std::string& error = "");
    void AddDetail(const std::string& key, const std::string& value);

private:
    AuditCategory m_category;
    std::string m_action;
    std::string m_actor;
    std::map<std::string, std::string> m_details;
    std::string m_result{"success"};
    std::string m_error;
    std::chrono::steady_clock::time_point m_start;
};

} // namespace institutional

#endif // INTCOIN_INSTITUTIONAL_AUDIT_H
