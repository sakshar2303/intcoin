// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <institutional/audit.h>

#include <util/logging.h>

#include <chrono>
#include <ctime>
#include <iomanip>
#include <sstream>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace institutional {

namespace {

std::string EscapeJson(const std::string& str) {
    std::string result;
    result.reserve(str.size() + str.size() / 4);
    for (char c : str) {
        switch (c) {
            case '"':  result += "\\\""; break;
            case '\\': result += "\\\\"; break;
            case '\b': result += "\\b"; break;
            case '\f': result += "\\f"; break;
            case '\n': result += "\\n"; break;
            case '\r': result += "\\r"; break;
            case '\t': result += "\\t"; break;
            default:
                if (static_cast<unsigned char>(c) < 0x20) {
                    std::ostringstream oss;
                    oss << "\\u" << std::hex << std::setfill('0') << std::setw(4)
                        << static_cast<int>(static_cast<unsigned char>(c));
                    result += oss.str();
                } else {
                    result += c;
                }
        }
    }
    return result;
}

std::string EscapeCsv(const std::string& str) {
    if (str.find_first_of(",\"\n\r") == std::string::npos) {
        return str;
    }
    std::string result = "\"";
    for (char c : str) {
        if (c == '"') {
            result += "\"\"";
        } else {
            result += c;
        }
    }
    result += "\"";
    return result;
}

std::string FormatTimestamp(const std::chrono::system_clock::time_point& tp) {
    auto time_t_val = std::chrono::system_clock::to_time_t(tp);
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        tp.time_since_epoch()) % 1000;

    std::tm tm_val{};
#ifdef _WIN32
    gmtime_s(&tm_val, &time_t_val);
#else
    gmtime_r(&time_t_val, &tm_val);
#endif

    std::ostringstream oss;
    oss << std::put_time(&tm_val, "%Y-%m-%dT%H:%M:%S")
        << '.' << std::setfill('0') << std::setw(3) << ms.count() << "Z";
    return oss.str();
}

} // anonymous namespace

// AuditEvent implementation

std::string AuditEvent::ToJson() const {
    std::ostringstream oss;
    oss << "{";
    oss << "\"id\":" << id << ",";
    oss << "\"timestamp\":\"" << FormatTimestamp(timestamp) << "\",";
    oss << "\"category\":\"" << AuditCategoryToString(category) << "\",";
    oss << "\"severity\":\"" << AuditSeverityToString(severity) << "\",";
    oss << "\"action\":\"" << EscapeJson(action) << "\",";
    oss << "\"actor\":\"" << EscapeJson(actor) << "\",";
    oss << "\"source_ip\":\"" << EscapeJson(sourceIp) << "\",";
    oss << "\"wallet_id\":\"" << EscapeJson(walletId) << "\",";
    oss << "\"resource_id\":\"" << EscapeJson(resourceId) << "\",";
    oss << "\"result\":\"" << EscapeJson(result) << "\"";

    if (!errorMessage.empty()) {
        oss << ",\"error\":\"" << EscapeJson(errorMessage) << "\"";
    }

    if (!details.empty()) {
        oss << ",\"details\":{";
        bool first = true;
        for (const auto& [key, value] : details) {
            if (!first) oss << ",";
            first = false;
            oss << "\"" << EscapeJson(key) << "\":\"" << EscapeJson(value) << "\"";
        }
        oss << "}";
    }

    oss << "}";
    return oss.str();
}

std::string AuditEvent::ToCsv() const {
    std::ostringstream oss;
    oss << id << ",";
    oss << FormatTimestamp(timestamp) << ",";
    oss << AuditCategoryToString(category) << ",";
    oss << AuditSeverityToString(severity) << ",";
    oss << EscapeCsv(action) << ",";
    oss << EscapeCsv(actor) << ",";
    oss << EscapeCsv(sourceIp) << ",";
    oss << EscapeCsv(walletId) << ",";
    oss << EscapeCsv(resourceId) << ",";
    oss << EscapeCsv(result) << ",";
    oss << EscapeCsv(errorMessage);

    // Flatten details into key=value pairs
    if (!details.empty()) {
        oss << ",";
        bool first = true;
        for (const auto& [key, value] : details) {
            if (!first) oss << ";";
            first = false;
            oss << key << "=" << value;
        }
    }

    return oss.str();
}

// FileAuditSink implementation

FileAuditSink::FileAuditSink(const Config& config) : m_config(config) {
    if (!std::filesystem::exists(m_config.basePath)) {
        std::filesystem::create_directories(m_config.basePath);
    }
    OpenNewFile();
}

FileAuditSink::~FileAuditSink() {
    Flush();
    if (m_file.is_open()) {
        m_file.close();
    }
}

void FileAuditSink::Write(const AuditEvent& event) {
    std::lock_guard<std::mutex> lock(m_mutex);

    RotateIfNeeded();

    std::string line = m_config.jsonFormat ? event.ToJson() : event.ToCsv();
    line += "\n";

    m_file << line;
    m_currentSize += line.size();
}

void FileAuditSink::Flush() {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_file.is_open()) {
        m_file.flush();
    }
}

void FileAuditSink::RotateIfNeeded() {
    if (m_currentSize >= m_config.maxFileSizeBytes) {
        m_file.close();

        if (m_config.compressRotated) {
            CompressOldFiles();
        }

        OpenNewFile();
    }
}

void FileAuditSink::OpenNewFile() {
    auto now = std::chrono::system_clock::now();
    auto time_t_val = std::chrono::system_clock::to_time_t(now);

    std::tm tm_val{};
#ifdef _WIN32
    localtime_s(&tm_val, &time_t_val);
#else
    localtime_r(&time_t_val, &tm_val);
#endif

    std::ostringstream filename;
    filename << m_config.filePrefix << "_"
             << std::put_time(&tm_val, "%Y%m%d_%H%M%S");

    if (m_config.jsonFormat) {
        filename << ".jsonl";
    } else {
        filename << ".csv";
    }

    m_currentPath = m_config.basePath / filename.str();
    m_file.open(m_currentPath, std::ios::out | std::ios::app);
    m_currentSize = 0;

    // Write CSV header if new file
    if (!m_config.jsonFormat && m_file.tellp() == 0) {
        m_file << "id,timestamp,category,severity,action,actor,source_ip,"
               << "wallet_id,resource_id,result,error,details\n";
    }

    // Clean up old files
    std::vector<std::filesystem::path> auditFiles;
    for (const auto& entry : std::filesystem::directory_iterator(m_config.basePath)) {
        if (entry.is_regular_file()) {
            auto name = entry.path().filename().string();
            if (name.find(m_config.filePrefix) == 0) {
                auditFiles.push_back(entry.path());
            }
        }
    }

    if (auditFiles.size() > m_config.maxFiles) {
        std::sort(auditFiles.begin(), auditFiles.end());
        size_t toDelete = auditFiles.size() - m_config.maxFiles;
        for (size_t i = 0; i < toDelete; ++i) {
            std::filesystem::remove(auditFiles[i]);
        }
    }
}

void FileAuditSink::CompressOldFiles() {
    // Simple implementation - in production would use zlib/gzip
    // For now, just rename with .old suffix to indicate it should be compressed
    if (std::filesystem::exists(m_currentPath)) {
        auto newPath = m_currentPath;
        newPath += ".old";
        std::filesystem::rename(m_currentPath, newPath);
    }
}

// SyslogAuditSink implementation

SyslogAuditSink::SyslogAuditSink(const Config& config) : m_config(config) {
#ifdef _WIN32
    WSADATA wsaData;
    WSAStartup(MAKEWORD(2, 2), &wsaData);
#endif

    m_socket = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (m_socket < 0) {
        LOG_ERROR(logging::Category::WALLET, "Failed to create syslog socket");
    }
}

SyslogAuditSink::~SyslogAuditSink() {
    if (m_socket >= 0) {
#ifdef _WIN32
        closesocket(m_socket);
        WSACleanup();
#else
        close(m_socket);
#endif
    }
}

void SyslogAuditSink::Write(const AuditEvent& event) {
    if (m_socket < 0) return;

    std::lock_guard<std::mutex> lock(m_mutex);

    // Calculate syslog priority (facility * 8 + severity)
    int facility = 16; // local0 = 16
    if (m_config.facility == "local1") facility = 17;
    else if (m_config.facility == "local2") facility = 18;
    else if (m_config.facility == "local3") facility = 19;
    else if (m_config.facility == "local4") facility = 20;
    else if (m_config.facility == "local5") facility = 21;
    else if (m_config.facility == "local6") facility = 22;
    else if (m_config.facility == "local7") facility = 23;

    int syslogSeverity = 6; // info
    switch (event.severity) {
        case AuditSeverity::ALERT:    syslogSeverity = 1; break;
        case AuditSeverity::CRITICAL: syslogSeverity = 2; break;
        case AuditSeverity::ERR:    syslogSeverity = 3; break;
        case AuditSeverity::WARNING:  syslogSeverity = 4; break;
        case AuditSeverity::INFO:     syslogSeverity = 6; break;
    }

    int priority = facility * 8 + syslogSeverity;

    // Format syslog message (RFC 5424)
    std::ostringstream msg;
    msg << "<" << priority << ">1 "
        << FormatTimestamp(event.timestamp) << " "
        << m_config.host << " "
        << m_config.appName << " - - - "
        << event.ToJson();

    std::string message = msg.str();

    struct sockaddr_in server{};
    server.sin_family = AF_INET;
    server.sin_port = htons(m_config.port);
    inet_pton(AF_INET, m_config.host.c_str(), &server.sin_addr);

    sendto(m_socket, message.c_str(), message.size(), 0,
           reinterpret_cast<struct sockaddr*>(&server), sizeof(server));
}

void SyslogAuditSink::Flush() {
    // UDP is connectionless, no flushing needed
}

// CallbackAuditSink implementation

CallbackAuditSink::CallbackAuditSink(Callback callback, const std::string& name)
    : m_callback(std::move(callback)), m_name(name) {}

void CallbackAuditSink::Write(const AuditEvent& event) {
    if (m_callback) {
        m_callback(event);
    }
}

void CallbackAuditSink::Flush() {
    // No buffering in callback sink
}

// AuditLog implementation

AuditLog& AuditLog::GetInstance() {
    static AuditLog instance;
    return instance;
}

AuditLog::~AuditLog() {
    Shutdown();
}

void AuditLog::Initialize(const std::filesystem::path& dataDir, bool enableSyslog) {
    {
        std::lock_guard<std::mutex> lock(m_mutex);

        if (m_initialized) {
            return;
        }

        // Create file sink
        FileAuditSink::Config fileConfig;
        fileConfig.basePath = dataDir / "audit";
        fileConfig.jsonFormat = true;
        fileConfig.maxFileSizeBytes = 100 * 1024 * 1024; // 100 MB
        fileConfig.maxFiles = 90; // 90 days

        m_sinks.push_back(std::make_shared<FileAuditSink>(fileConfig));

        // Optionally create syslog sink
        if (enableSyslog) {
            SyslogAuditSink::Config syslogConfig;
            m_sinks.push_back(std::make_shared<SyslogAuditSink>(syslogConfig));
        }

        m_initialized = true;
    }

    // Log startup (outside lock to avoid deadlock - Log() acquires m_mutex)
    Log(AuditCategory::SYSTEM_STARTUP, "audit_initialized", "", "", "", "",
        {{"version", "1.0"}}, AuditSeverity::INFO);
}

void AuditLog::Shutdown() {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_initialized) {
        return;
    }

    // Log shutdown before closing sinks
    AuditEvent event;
    event.id = m_nextEventId++;
    event.timestamp = std::chrono::system_clock::now();
    event.category = AuditCategory::SYSTEM_SHUTDOWN;
    event.severity = AuditSeverity::INFO;
    event.action = "audit_shutdown";
    event.result = "success";

    for (auto& sink : m_sinks) {
        sink->Write(event);
        sink->Flush();
    }

    // Clear all state for clean reinitialization
    m_sinks.clear();
    m_recentEvents.clear();
    m_nextEventId = 1;
    m_stats = Stats{};
    m_initialized = false;
}

void AuditLog::AddSink(std::shared_ptr<IAuditSink> sink) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_sinks.push_back(std::move(sink));
}

void AuditLog::RemoveSink(const std::string& name) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_sinks.erase(
        std::remove_if(m_sinks.begin(), m_sinks.end(),
            [&name](const auto& sink) { return sink->GetName() == name; }),
        m_sinks.end());
}

void AuditLog::Log(AuditCategory category,
                   const std::string& action,
                   const std::string& actor,
                   const std::string& sourceIp,
                   const std::string& walletId,
                   const std::string& resourceId,
                   const std::map<std::string, std::string>& details,
                   AuditSeverity severity,
                   const std::string& result,
                   const std::string& errorMessage) {
    if (!m_enabled) {
        return;
    }

    AuditEvent event;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        event.id = m_nextEventId++;
    }

    event.timestamp = std::chrono::system_clock::now();
    event.category = category;
    event.severity = severity;
    event.action = action;
    event.actor = actor;
    event.sourceIp = sourceIp;
    event.walletId = walletId;
    event.resourceId = resourceId;
    event.details = details;
    event.result = result;
    event.errorMessage = errorMessage;

    std::lock_guard<std::mutex> lock(m_mutex);

    // Update stats
    m_stats.totalEvents++;
    m_stats.lastEvent = event.timestamp;
    m_stats.eventsByCategory[category]++;

    if (severity == AuditSeverity::ERR || severity == AuditSeverity::CRITICAL ||
        severity == AuditSeverity::ALERT) {
        m_stats.errorCount++;
    } else if (severity == AuditSeverity::WARNING) {
        m_stats.warningCount++;
    }

    // Store in recent events
    m_recentEvents.push_back(event);
    if (m_recentEvents.size() > MAX_RECENT_EVENTS) {
        m_recentEvents.erase(m_recentEvents.begin());
    }

    // Write to all sinks
    for (auto& sink : m_sinks) {
        sink->Write(event);
    }
}

void AuditLog::LogSuccess(AuditCategory category, const std::string& action,
                          const std::string& actor,
                          const std::map<std::string, std::string>& details) {
    Log(category, action, actor, "", "", "", details, AuditSeverity::INFO, "success");
}

void AuditLog::LogFailure(AuditCategory category, const std::string& action,
                          const std::string& error,
                          const std::string& actor,
                          const std::map<std::string, std::string>& details) {
    Log(category, action, actor, "", "", "", details, AuditSeverity::ERR, "failure", error);
}

void AuditLog::LogWarning(AuditCategory category, const std::string& action,
                          const std::string& actor,
                          const std::map<std::string, std::string>& details) {
    Log(category, action, actor, "", "", "", details, AuditSeverity::WARNING, "warning");
}

void AuditLog::LogCritical(AuditCategory category, const std::string& action,
                           const std::string& actor,
                           const std::map<std::string, std::string>& details) {
    Log(category, action, actor, "", "", "", details, AuditSeverity::CRITICAL, "critical");
}

std::vector<AuditEvent> AuditLog::GetRecentEvents(
    size_t count,
    std::optional<AuditCategory> categoryFilter,
    std::optional<std::string> actorFilter) const {

    std::lock_guard<std::mutex> lock(m_mutex);

    std::vector<AuditEvent> result;
    result.reserve(std::min(count, m_recentEvents.size()));

    for (auto it = m_recentEvents.rbegin(); it != m_recentEvents.rend() && result.size() < count; ++it) {
        bool include = true;

        if (categoryFilter && it->category != *categoryFilter) {
            include = false;
        }

        if (actorFilter && it->actor != *actorFilter) {
            include = false;
        }

        if (include) {
            result.push_back(*it);
        }
    }

    return result;
}

AuditLog::Stats AuditLog::GetStats() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_stats;
}

// Helper functions

std::string AuditCategoryToString(AuditCategory category) {
    switch (category) {
        case AuditCategory::AUTH_LOGIN:        return "auth_login";
        case AuditCategory::AUTH_LOGOUT:       return "auth_logout";
        case AuditCategory::AUTH_FAILED:       return "auth_failed";
        case AuditCategory::AUTH_WALLET_UNLOCK: return "auth_wallet_unlock";
        case AuditCategory::AUTH_WALLET_LOCK:  return "auth_wallet_lock";
        case AuditCategory::KEY_GENERATED:     return "key_generated";
        case AuditCategory::KEY_IMPORTED:      return "key_imported";
        case AuditCategory::KEY_EXPORTED:      return "key_exported";
        case AuditCategory::KEY_DERIVED:       return "key_derived";
        case AuditCategory::KEY_ROTATED:       return "key_rotated";
        case AuditCategory::TX_CREATED:        return "tx_created";
        case AuditCategory::TX_SIGNED:         return "tx_signed";
        case AuditCategory::TX_BROADCAST:      return "tx_broadcast";
        case AuditCategory::TX_RECEIVED:       return "tx_received";
        case AuditCategory::TX_ABANDONED:      return "tx_abandoned";
        case AuditCategory::APPROVAL_REQUESTED: return "approval_requested";
        case AuditCategory::APPROVAL_GRANTED:  return "approval_granted";
        case AuditCategory::APPROVAL_DENIED:   return "approval_denied";
        case AuditCategory::APPROVAL_EXPIRED:  return "approval_expired";
        case AuditCategory::POLICY_CREATED:    return "policy_created";
        case AuditCategory::POLICY_UPDATED:    return "policy_updated";
        case AuditCategory::POLICY_DELETED:    return "policy_deleted";
        case AuditCategory::POLICY_VIOLATION:  return "policy_violation";
        case AuditCategory::WHITELIST_ADDED:   return "whitelist_added";
        case AuditCategory::WHITELIST_REMOVED: return "whitelist_removed";
        case AuditCategory::WHITELIST_BLOCKED: return "whitelist_blocked";
        case AuditCategory::ROLE_ASSIGNED:     return "role_assigned";
        case AuditCategory::ROLE_REVOKED:      return "role_revoked";
        case AuditCategory::PERMISSION_DENIED: return "permission_denied";
        case AuditCategory::CONFIG_CHANGED:    return "config_changed";
        case AuditCategory::BACKUP_CREATED:    return "backup_created";
        case AuditCategory::BACKUP_RESTORED:   return "backup_restored";
        case AuditCategory::SYSTEM_STARTUP:    return "system_startup";
        case AuditCategory::SYSTEM_SHUTDOWN:   return "system_shutdown";
        case AuditCategory::SYSTEM_ERROR:      return "system_error";
        default:                               return "unknown";
    }
}

AuditCategory StringToAuditCategory(const std::string& str) {
    static const std::map<std::string, AuditCategory> mapping = {
        {"auth_login", AuditCategory::AUTH_LOGIN},
        {"auth_logout", AuditCategory::AUTH_LOGOUT},
        {"auth_failed", AuditCategory::AUTH_FAILED},
        {"auth_wallet_unlock", AuditCategory::AUTH_WALLET_UNLOCK},
        {"auth_wallet_lock", AuditCategory::AUTH_WALLET_LOCK},
        {"key_generated", AuditCategory::KEY_GENERATED},
        {"key_imported", AuditCategory::KEY_IMPORTED},
        {"key_exported", AuditCategory::KEY_EXPORTED},
        {"key_derived", AuditCategory::KEY_DERIVED},
        {"key_rotated", AuditCategory::KEY_ROTATED},
        {"tx_created", AuditCategory::TX_CREATED},
        {"tx_signed", AuditCategory::TX_SIGNED},
        {"tx_broadcast", AuditCategory::TX_BROADCAST},
        {"tx_received", AuditCategory::TX_RECEIVED},
        {"tx_abandoned", AuditCategory::TX_ABANDONED},
        {"approval_requested", AuditCategory::APPROVAL_REQUESTED},
        {"approval_granted", AuditCategory::APPROVAL_GRANTED},
        {"approval_denied", AuditCategory::APPROVAL_DENIED},
        {"approval_expired", AuditCategory::APPROVAL_EXPIRED},
        {"policy_created", AuditCategory::POLICY_CREATED},
        {"policy_updated", AuditCategory::POLICY_UPDATED},
        {"policy_deleted", AuditCategory::POLICY_DELETED},
        {"policy_violation", AuditCategory::POLICY_VIOLATION},
        {"whitelist_added", AuditCategory::WHITELIST_ADDED},
        {"whitelist_removed", AuditCategory::WHITELIST_REMOVED},
        {"whitelist_blocked", AuditCategory::WHITELIST_BLOCKED},
        {"role_assigned", AuditCategory::ROLE_ASSIGNED},
        {"role_revoked", AuditCategory::ROLE_REVOKED},
        {"permission_denied", AuditCategory::PERMISSION_DENIED},
        {"config_changed", AuditCategory::CONFIG_CHANGED},
        {"backup_created", AuditCategory::BACKUP_CREATED},
        {"backup_restored", AuditCategory::BACKUP_RESTORED},
        {"system_startup", AuditCategory::SYSTEM_STARTUP},
        {"system_shutdown", AuditCategory::SYSTEM_SHUTDOWN},
        {"system_error", AuditCategory::SYSTEM_ERROR},
    };

    auto it = mapping.find(str);
    return it != mapping.end() ? it->second : AuditCategory::SYSTEM_ERROR;
}

std::string AuditSeverityToString(AuditSeverity severity) {
    switch (severity) {
        case AuditSeverity::INFO:     return "info";
        case AuditSeverity::WARNING:  return "warning";
        case AuditSeverity::ERR:    return "error";
        case AuditSeverity::CRITICAL: return "critical";
        case AuditSeverity::ALERT:    return "alert";
        default:                      return "unknown";
    }
}

// AuditScope implementation

AuditScope::AuditScope(AuditCategory category, const std::string& action,
                       const std::string& actor,
                       const std::map<std::string, std::string>& details)
    : m_category(category), m_action(action), m_actor(actor), m_details(details),
      m_start(std::chrono::steady_clock::now()) {}

AuditScope::~AuditScope() {
    auto duration = std::chrono::steady_clock::now() - m_start;
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(duration).count();
    m_details["duration_ms"] = std::to_string(ms);

    AuditLog::GetInstance().Log(
        m_category, m_action, m_actor, "", "", "",
        m_details,
        m_result == "success" ? AuditSeverity::INFO : AuditSeverity::ERR,
        m_result, m_error);
}

void AuditScope::SetResult(const std::string& result, const std::string& error) {
    m_result = result;
    m_error = error;
}

void AuditScope::AddDetail(const std::string& key, const std::string& value) {
    m_details[key] = value;
}

} // namespace institutional
