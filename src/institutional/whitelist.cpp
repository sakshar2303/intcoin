// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <institutional/whitelist.h>
#include <institutional/audit.h>

#include <util/logging.h>

#include <algorithm>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <random>
#include <sstream>

namespace institutional {

namespace {
std::string EscapeJson(const std::string& str) {
    std::string result;
    result.reserve(str.size());
    for (char c : str) {
        switch (c) {
            case '"':  result += "\\\""; break;
            case '\\': result += "\\\\"; break;
            case '\n': result += "\\n";  break;
            case '\r': result += "\\r";  break;
            case '\t': result += "\\t";  break;
            default:   result += c;      break;
        }
    }
    return result;
}
} // anonymous namespace

WhitelistManager& WhitelistManager::GetInstance() {
    static WhitelistManager instance;
    return instance;
}

WhitelistManager::~WhitelistManager() {
    Shutdown();
}

void WhitelistManager::Initialize(const std::string& dataDir) {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (m_initialized) {
        return;
    }

    m_dataDir = dataDir;
    LoadState();
    m_initialized = true;

    LOG_INFO(logging::Category::WALLET, "Whitelist manager initialized");
}

void WhitelistManager::Shutdown() {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_initialized) {
        return;
    }

    SaveState();

    // Clear all state for clean reinitialization
    m_entries.clear();
    m_dailyUsage.clear();
    m_initialized = false;
}

void WhitelistManager::SetConfig(const WhitelistConfig& config) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_config = config;
    SaveState();
}

WhitelistConfig WhitelistManager::GetConfig() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_config;
}

// ========== Entry Management ==========

std::string WhitelistManager::GenerateId() const {
    std::random_device rd;
    std::mt19937_64 gen(rd());
    std::uniform_int_distribution<uint64_t> dist;

    std::ostringstream oss;
    oss << "wl_" << std::hex << dist(gen);
    return oss.str();
}

bool WhitelistManager::ValidateAddress(const std::string& address) const {
    // Basic validation - check for INT address format
    if (address.empty()) return false;
    if (address.size() < 10) return false;
    // More comprehensive validation would decode the address
    return true;
}

std::string WhitelistManager::AddAddress(const std::string& address,
                                         const std::string& label,
                                         const std::string& addedBy,
                                         const std::string& walletId,
                                         const std::string& description) {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_config.enabled) {
        return "";
    }

    if (!ValidateAddress(address)) {
        return "";
    }

    // Check limits
    size_t walletCount = 0;
    for (const auto& [id, entry] : m_entries) {
        if (entry.status != WhitelistStatus::REMOVED) {
            if (entry.walletId == walletId) {
                walletCount++;
            }
        }
    }

    if (!walletId.empty() && walletCount >= m_config.maxEntriesPerWallet) {
        return "";
    }

    if (m_entries.size() >= m_config.maxGlobalEntries) {
        return "";
    }

    // Check for duplicate
    auto existingEntryIds = m_addressIndex[address];
    for (const auto& existingId : existingEntryIds) {
        auto it = m_entries.find(existingId);
        if (it != m_entries.end() &&
            it->second.status != WhitelistStatus::REMOVED &&
            it->second.walletId == walletId) {
            return "";  // Already exists
        }
    }

    WhitelistEntry entry;
    entry.id = GenerateId();
    entry.address = address;
    entry.label = label;
    entry.description = description;
    entry.addedBy = addedBy;
    entry.walletId = walletId;
    entry.createdAt = std::chrono::system_clock::now();
    entry.updatedAt = entry.createdAt;

    if (m_config.requireApproval) {
        entry.status = WhitelistStatus::PENDING;
        entry.requiredApprovals = m_config.requiredApprovals;
        entry.activatesAt = entry.createdAt + m_config.cooldownPeriod;
    } else {
        entry.status = WhitelistStatus::ACTIVE;
        entry.activatesAt = entry.createdAt;
    }

    m_entries[entry.id] = entry;
    m_addressIndex[address].insert(entry.id);

    m_stats.totalEntries++;
    if (entry.status == WhitelistStatus::PENDING) {
        m_stats.pendingEntries++;
    } else {
        m_stats.activeEntries++;
    }

    AuditLog::GetInstance().LogSuccess(
        AuditCategory::WHITELIST_ADDED, "address_added", addedBy,
        {{"entry_id", entry.id}, {"address", address}, {"label", label},
         {"wallet_id", walletId}, {"requires_approval",
          m_config.requireApproval ? "true" : "false"}});

    SaveState();
    return entry.id;
}

bool WhitelistManager::UpdateEntry(const std::string& entryId,
                                   const WhitelistEntry& updates) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_entries.find(entryId);
    if (it == m_entries.end()) {
        return false;
    }

    auto& entry = it->second;

    if (!updates.label.empty()) {
        entry.label = updates.label;
    }
    if (!updates.description.empty()) {
        entry.description = updates.description;
    }
    entry.maxAmount = updates.maxAmount;
    entry.dailyLimit = updates.dailyLimit;
    entry.dailyTxLimit = updates.dailyTxLimit;
    entry.expiresAt = updates.expiresAt;
    entry.tags = updates.tags;
    entry.updatedAt = std::chrono::system_clock::now();

    AuditLog::GetInstance().LogSuccess(
        AuditCategory::WHITELIST_ADDED, "entry_updated", "system",
        {{"entry_id", entryId}});

    SaveState();
    return true;
}

bool WhitelistManager::RemoveAddress(const std::string& entryId,
                                     const std::string& removedBy) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_entries.find(entryId);
    if (it == m_entries.end()) {
        return false;
    }

    auto& entry = it->second;
    WhitelistStatus oldStatus = entry.status;
    entry.status = WhitelistStatus::REMOVED;
    entry.updatedAt = std::chrono::system_clock::now();

    // Update stats
    if (oldStatus == WhitelistStatus::ACTIVE) {
        m_stats.activeEntries--;
    } else if (oldStatus == WhitelistStatus::PENDING) {
        m_stats.pendingEntries--;
    } else if (oldStatus == WhitelistStatus::SUSPENDED) {
        m_stats.suspendedEntries--;
    }

    AuditLog::GetInstance().LogSuccess(
        AuditCategory::WHITELIST_REMOVED, "address_removed", removedBy,
        {{"entry_id", entryId}, {"address", entry.address}});

    SaveState();
    return true;
}

bool WhitelistManager::SetEntrySuspended(const std::string& entryId,
                                         bool suspended,
                                         const std::string& reason) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_entries.find(entryId);
    if (it == m_entries.end()) {
        return false;
    }

    auto& entry = it->second;

    if (entry.status == WhitelistStatus::REMOVED) {
        return false;
    }

    WhitelistStatus oldStatus = entry.status;

    if (suspended) {
        entry.status = WhitelistStatus::SUSPENDED;
    } else {
        // Restore to active (assuming it was approved)
        entry.status = WhitelistStatus::ACTIVE;
    }
    entry.updatedAt = std::chrono::system_clock::now();

    // Update stats
    if (oldStatus == WhitelistStatus::ACTIVE && suspended) {
        m_stats.activeEntries--;
        m_stats.suspendedEntries++;
    } else if (oldStatus == WhitelistStatus::SUSPENDED && !suspended) {
        m_stats.suspendedEntries--;
        m_stats.activeEntries++;
    }

    AuditLog::GetInstance().LogSuccess(
        suspended ? AuditCategory::WHITELIST_REMOVED : AuditCategory::WHITELIST_ADDED,
        suspended ? "entry_suspended" : "entry_unsuspended", "system",
        {{"entry_id", entryId}, {"reason", reason}});

    SaveState();
    return true;
}

std::optional<WhitelistEntry> WhitelistManager::GetEntry(
    const std::string& entryId) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_entries.find(entryId);
    if (it == m_entries.end()) {
        return std::nullopt;
    }
    return it->second;
}

std::optional<WhitelistEntry> WhitelistManager::GetEntryByAddress(
    const std::string& address, const std::string& walletId) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto indexIt = m_addressIndex.find(address);
    if (indexIt == m_addressIndex.end()) {
        return std::nullopt;
    }

    for (const auto& entryId : indexIt->second) {
        auto entryIt = m_entries.find(entryId);
        if (entryIt != m_entries.end() &&
            entryIt->second.status != WhitelistStatus::REMOVED) {
            // Match wallet-specific or global entry
            if (walletId.empty() || entryIt->second.walletId.empty() ||
                entryIt->second.walletId == walletId) {
                return entryIt->second;
            }
        }
    }

    return std::nullopt;
}

std::vector<WhitelistEntry> WhitelistManager::ListEntries(
    const std::string& walletId,
    std::optional<WhitelistStatus> statusFilter) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    std::vector<WhitelistEntry> result;

    for (const auto& [id, entry] : m_entries) {
        if (!walletId.empty() && entry.walletId != walletId) {
            continue;
        }
        if (statusFilter && entry.status != *statusFilter) {
            continue;
        }
        result.push_back(entry);
    }

    // Sort by label
    std::sort(result.begin(), result.end(),
              [](const WhitelistEntry& a, const WhitelistEntry& b) {
                  return a.label < b.label;
              });

    return result;
}

std::vector<WhitelistEntry> WhitelistManager::Search(
    const std::string& query) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    std::vector<WhitelistEntry> result;
    std::string lowerQuery = query;
    std::transform(lowerQuery.begin(), lowerQuery.end(), lowerQuery.begin(),
                   ::tolower);

    for (const auto& [id, entry] : m_entries) {
        if (entry.status == WhitelistStatus::REMOVED) continue;

        std::string lowerLabel = entry.label;
        std::transform(lowerLabel.begin(), lowerLabel.end(), lowerLabel.begin(),
                       ::tolower);
        std::string lowerAddr = entry.address;
        std::transform(lowerAddr.begin(), lowerAddr.end(), lowerAddr.begin(),
                       ::tolower);

        if (lowerLabel.find(lowerQuery) != std::string::npos ||
            lowerAddr.find(lowerQuery) != std::string::npos) {
            result.push_back(entry);
        }
    }

    return result;
}

// ========== Approval Workflow ==========

bool WhitelistManager::ApproveEntry(const std::string& entryId,
                                    const std::string& approverId,
                                    bool approved,
                                    const std::string& comment) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_entries.find(entryId);
    if (it == m_entries.end()) {
        return false;
    }

    auto& entry = it->second;

    if (entry.status != WhitelistStatus::PENDING) {
        return false;
    }

    // Check if already decided
    if (entry.approverDecisions.count(approverId) > 0) {
        return false;
    }

    entry.approverDecisions[approverId] = approved;
    if (!comment.empty()) {
        entry.approverComments[approverId] = comment;
    }
    entry.updatedAt = std::chrono::system_clock::now();

    if (approved) {
        entry.currentApprovals++;

        if (entry.currentApprovals >= entry.requiredApprovals) {
            // Check if still in cooldown
            auto now = std::chrono::system_clock::now();
            if (now >= entry.activatesAt) {
                entry.status = WhitelistStatus::ACTIVE;
                m_stats.pendingEntries--;
                m_stats.activeEntries++;

                if (m_onEntryActivated) {
                    m_onEntryActivated(entry);
                }
            }
            // Otherwise stays pending until cooldown expires

            AuditLog::GetInstance().LogSuccess(
                AuditCategory::WHITELIST_ADDED, "entry_approved", approverId,
                {{"entry_id", entryId}, {"address", entry.address}});
        }
    } else {
        // Single denial removes the entry
        entry.status = WhitelistStatus::REMOVED;
        m_stats.pendingEntries--;

        AuditLog::GetInstance().LogSuccess(
            AuditCategory::WHITELIST_REMOVED, "entry_denied", approverId,
            {{"entry_id", entryId}, {"comment", comment}});
    }

    SaveState();
    return true;
}

std::vector<WhitelistEntry> WhitelistManager::ListPendingApprovals(
    const std::string& approverId) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    std::vector<WhitelistEntry> result;

    for (const auto& [id, entry] : m_entries) {
        if (entry.status != WhitelistStatus::PENDING) continue;

        if (approverId.empty()) {
            result.push_back(entry);
        } else if (entry.approverDecisions.count(approverId) == 0) {
            result.push_back(entry);
        }
    }

    return result;
}

// ========== Whitelist Checking ==========

WhitelistCheckResult WhitelistManager::Check(const std::string& address,
                                             int64_t amount,
                                             const std::string& walletId) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    WhitelistCheckResult result;

    const_cast<WhitelistManager*>(this)->m_stats.totalChecks++;

    if (!m_config.enabled || !m_config.enforceWhitelist) {
        result.allowed = true;
        const_cast<WhitelistManager*>(this)->m_stats.allowedChecks++;
        return result;
    }

    // Look for matching entry
    auto indexIt = m_addressIndex.find(address);
    if (indexIt == m_addressIndex.end()) {
        result.allowed = false;
        result.reason = "Address not in whitelist";
        const_cast<WhitelistManager*>(this)->m_stats.blockedChecks++;

        AuditLog::GetInstance().Log(
            AuditCategory::WHITELIST_BLOCKED, "address_not_whitelisted",
            "", "", walletId, "",
            {{"address", address}, {"amount", std::to_string(amount)}},
            AuditSeverity::WARNING, "blocked");

        if (m_onTransactionBlocked) {
            m_onTransactionBlocked(address, amount);
        }

        return result;
    }

    // Check each entry for the address
    for (const auto& entryId : indexIt->second) {
        auto entryIt = m_entries.find(entryId);
        if (entryIt == m_entries.end()) continue;

        const auto& entry = entryIt->second;

        // Check wallet scope
        if (!walletId.empty() && !entry.walletId.empty() &&
            entry.walletId != walletId) {
            continue;
        }

        // Whitelist status handler requires comprehensive case coverage for each status type
        switch (entry.status) {
            case WhitelistStatus::PENDING:
                result.pendingApproval = true;
                result.reason = "Address pending approval";
                break;

            case WhitelistStatus::ACTIVE: {
                // Check if still in cooldown
                auto now = std::chrono::system_clock::now();
                if (now < entry.activatesAt) {
                    result.inCooldown = true;
                    result.reason = "Address in cooldown period";
                    break;
                }

                // Check expiry
                if (entry.expiresAt && now >= *entry.expiresAt) {
                    result.reason = "Whitelist entry expired";
                    break;
                }

                // Check per-transaction limit
                if (entry.maxAmount && amount > *entry.maxAmount) {
                    result.reason = "Amount exceeds per-transaction limit";
                    break;
                }

                // Check daily limit
                if (entry.dailyLimit) {
                    auto usageIt = m_dailyUsage.find(entryId);
                    if (usageIt != m_dailyUsage.end()) {
                        // Get current date
                        auto time_t_now = std::chrono::system_clock::to_time_t(now);
                        std::tm tm_now{};
#ifdef _WIN32
                        localtime_s(&tm_now, &time_t_now);
#else
                        localtime_r(&time_t_now, &tm_now);
#endif
                        std::ostringstream oss;
                        oss << std::put_time(&tm_now, "%Y-%m-%d");
                        std::string today = oss.str();

                        const auto& [date, usedAmount, txCount] = usageIt->second;
                        if (date == today) {
                            int64_t remaining = *entry.dailyLimit - usedAmount;
                            if (amount > remaining) {
                                result.reason = "Daily limit exceeded";
                                result.remainingDailyLimit = remaining;
                                break;
                            }

                            if (entry.dailyTxLimit && txCount >= *entry.dailyTxLimit) {
                                result.reason = "Daily transaction limit exceeded";
                                break;
                            }

                            result.remainingDailyLimit = remaining - amount;
                        }
                    }
                }

                // All checks passed
                result.allowed = true;
                result.entryId = entryId;
                const_cast<WhitelistManager*>(this)->m_stats.allowedChecks++;
                return result;
            }

            case WhitelistStatus::SUSPENDED:
                result.reason = "Whitelist entry suspended";
                break;

            case WhitelistStatus::REMOVED:
                continue;  // Skip removed entries

            default:
                break;
        }
    }

    // No valid entry found
    if (result.reason.empty()) {
        result.reason = "Address not in whitelist";
    }

    const_cast<WhitelistManager*>(this)->m_stats.blockedChecks++;

    if (m_onTransactionBlocked && !result.pendingApproval && !result.inCooldown) {
        m_onTransactionBlocked(address, amount);
    }

    return result;
}

bool WhitelistManager::IsEnforced(const std::string& walletId) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_config.enabled && m_config.enforceWhitelist;
}

void WhitelistManager::RecordUsage(const std::string& entryId, int64_t amount) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_entries.find(entryId);
    if (it == m_entries.end()) return;

    auto& entry = it->second;
    entry.totalSent += amount;
    entry.txCount++;
    entry.lastUsed = std::chrono::system_clock::now();

    // Update daily usage
    auto time_t_now = std::chrono::system_clock::to_time_t(entry.lastUsed);
    std::tm tm_now{};
#ifdef _WIN32
    localtime_s(&tm_now, &time_t_now);
#else
    localtime_r(&time_t_now, &tm_now);
#endif
    std::ostringstream oss;
    oss << std::put_time(&tm_now, "%Y-%m-%d");
    std::string today = oss.str();

    auto& [date, usedAmount, txCount] = m_dailyUsage[entryId];
    if (date != today) {
        date = today;
        usedAmount = 0;
        txCount = 0;
    }
    usedAmount += amount;
    txCount++;

    m_stats.totalAmountSent += amount;

    SaveState();
}

// ========== Maintenance ==========

void WhitelistManager::ProcessCooldowns() {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto now = std::chrono::system_clock::now();
    bool changed = false;

    for (auto& [id, entry] : m_entries) {
        if (entry.status == WhitelistStatus::PENDING &&
            entry.currentApprovals >= entry.requiredApprovals &&
            now >= entry.activatesAt) {
            entry.status = WhitelistStatus::ACTIVE;
            m_stats.pendingEntries--;
            m_stats.activeEntries++;
            changed = true;

            AuditLog::GetInstance().LogSuccess(
                AuditCategory::WHITELIST_ADDED, "entry_activated", "system",
                {{"entry_id", id}, {"address", entry.address}});

            if (m_onEntryActivated) {
                m_onEntryActivated(entry);
            }
        }
    }

    if (changed) {
        SaveState();
    }
}

void WhitelistManager::ExpireEntries() {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto now = std::chrono::system_clock::now();
    bool changed = false;

    for (auto& [id, entry] : m_entries) {
        if (entry.status == WhitelistStatus::ACTIVE &&
            entry.expiresAt && now >= *entry.expiresAt) {
            entry.status = WhitelistStatus::REMOVED;
            m_stats.activeEntries--;
            changed = true;

            AuditLog::GetInstance().LogSuccess(
                AuditCategory::WHITELIST_REMOVED, "entry_expired", "system",
                {{"entry_id", id}, {"address", entry.address}});
        }
    }

    if (changed) {
        SaveState();
    }
}

void WhitelistManager::ResetDailyCounters() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_dailyUsage.clear();
}

// ========== Import/Export ==========

std::string WhitelistManager::ExportToJson(const std::string& walletId) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    std::ostringstream oss;
    oss << "[\n";

    bool first = true;
    for (const auto& [id, entry] : m_entries) {
        if (entry.status == WhitelistStatus::REMOVED) continue;
        if (!walletId.empty() && entry.walletId != walletId) continue;

        if (!first) oss << ",\n";
        first = false;

        oss << "  {";
        oss << "\"address\":\"" << EscapeJson(entry.address) << "\",";
        oss << "\"label\":\"" << EscapeJson(entry.label) << "\",";
        oss << "\"description\":\"" << EscapeJson(entry.description) << "\"";
        oss << "}";
    }

    oss << "\n]";
    return oss.str();
}

bool WhitelistManager::ImportFromJson(const std::string& json,
                                      const std::string& importedBy) {
    // Simplified JSON parsing - in production would use proper JSON library
    // For now, just log the import attempt
    AuditLog::GetInstance().LogSuccess(
        AuditCategory::WHITELIST_ADDED, "whitelist_imported", importedBy,
        {{"size", std::to_string(json.size())}});

    return true;
}

// ========== Callbacks ==========

void WhitelistManager::SetOnEntryActivated(EntryCallback callback) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_onEntryActivated = std::move(callback);
}

void WhitelistManager::SetOnTransactionBlocked(
    std::function<void(const std::string&, int64_t)> callback) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_onTransactionBlocked = std::move(callback);
}

// ========== Statistics ==========

WhitelistManager::WhitelistStats WhitelistManager::GetStats(
    const std::string& walletId) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (walletId.empty()) {
        return m_stats;
    }

    // Calculate stats for specific wallet
    WhitelistStats stats;
    for (const auto& [id, entry] : m_entries) {
        if (entry.walletId != walletId) continue;

        stats.totalEntries++;
        switch (entry.status) {
            case WhitelistStatus::ACTIVE:    stats.activeEntries++; break;
            case WhitelistStatus::PENDING:   stats.pendingEntries++; break;
            case WhitelistStatus::SUSPENDED: stats.suspendedEntries++; break;
            default: break;
        }
        stats.totalAmountSent += entry.totalSent;
    }

    return stats;
}

// ========== Persistence ==========

void WhitelistManager::LoadState() {
    std::ifstream file(m_dataDir + "/whitelist.json");
    if (!file.is_open()) {
        return;
    }
    // Parse JSON and populate m_entries, m_config
}

void WhitelistManager::SaveState() {
    std::ofstream file(m_dataDir + "/whitelist.json");
    if (!file.is_open()) {
        return;
    }
    // Serialize m_entries, m_config to JSON
}

} // namespace institutional
