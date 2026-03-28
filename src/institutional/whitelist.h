// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_INSTITUTIONAL_WHITELIST_H
#define INTCOIN_INSTITUTIONAL_WHITELIST_H

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace institutional {

/**
 * Whitelist entry status.
 */
enum class WhitelistStatus {
    PENDING,    // Waiting for approval/cooldown
    ACTIVE,     // Approved and can be used
    SUSPENDED,  // Temporarily disabled
    REMOVED,    // Soft deleted
};

/**
 * Whitelist entry for an approved address.
 */
struct WhitelistEntry {
    std::string id;
    std::string address;           // The whitelisted address
    std::string label;             // Human-readable label
    std::string description;       // Additional details
    WhitelistStatus status{WhitelistStatus::PENDING};

    // Metadata
    std::string addedBy;           // User who added
    std::string walletId;          // Associated wallet (empty = global)
    std::chrono::system_clock::time_point createdAt;
    std::chrono::system_clock::time_point updatedAt;
    std::chrono::system_clock::time_point activatesAt;  // After cooldown

    // Approval tracking (if required)
    int requiredApprovals{0};
    int currentApprovals{0};
    std::map<std::string, bool> approverDecisions;
    std::map<std::string, std::string> approverComments;

    // Usage limits (optional)
    std::optional<int64_t> maxAmount;       // Max per transaction
    std::optional<int64_t> dailyLimit;      // Max per day
    std::optional<int> dailyTxLimit;        // Max transactions per day

    // Usage tracking
    int64_t totalSent{0};
    int txCount{0};
    std::chrono::system_clock::time_point lastUsed;

    // Expiry (optional)
    std::optional<std::chrono::system_clock::time_point> expiresAt;

    // Tags for organization
    std::set<std::string> tags;
};

/**
 * Whitelist configuration.
 */
struct WhitelistConfig {
    bool enabled{true};
    bool enforceWhitelist{true};     // Block sends to non-whitelisted addresses
    bool requireApproval{true};      // Require approval for new entries
    int requiredApprovals{1};        // Default approvers needed
    std::chrono::hours cooldownPeriod{24};  // Delay before new entry is active

    // Global limits
    size_t maxEntriesPerWallet{100};
    size_t maxGlobalEntries{1000};
};

/**
 * Result of whitelist check.
 */
struct WhitelistCheckResult {
    bool allowed{false};
    std::string entryId;             // Matching entry ID if allowed
    std::string reason;              // Reason if not allowed
    bool pendingApproval{false};     // Entry exists but pending
    bool inCooldown{false};          // Entry exists but in cooldown
    std::optional<int64_t> remainingDailyLimit;
};

/**
 * Address whitelist manager.
 *
 * Thread-safe singleton for managing approved withdrawal addresses.
 * Supports approval workflows, cooldown periods, and usage limits.
 *
 * Usage:
 *   auto& wl = WhitelistManager::GetInstance();
 *   wl.Initialize(dataDir);
 *
 *   // Add address
 *   wl.AddAddress("int1q...", "Exchange Hot Wallet", userId);
 *
 *   // Check before sending
 *   auto result = wl.Check("int1q...", amount, walletId);
 *   if (!result.allowed) {
 *       // Block transaction or request approval
 *   }
 */
class WhitelistManager {
public:
    /**
     * Get the singleton instance.
     */
    static WhitelistManager& GetInstance();

    /**
     * Initialize with data directory.
     */
    void Initialize(const std::string& dataDir);

    /**
     * Shutdown and persist state.
     */
    void Shutdown();

    /**
     * Set configuration.
     */
    void SetConfig(const WhitelistConfig& config);

    /**
     * Get current configuration.
     */
    WhitelistConfig GetConfig() const;

    // ========== Entry Management ==========

    /**
     * Add address to whitelist.
     * Returns entry ID or empty string on failure.
     */
    std::string AddAddress(const std::string& address,
                           const std::string& label,
                           const std::string& addedBy,
                           const std::string& walletId = "",
                           const std::string& description = "");

    /**
     * Update whitelist entry.
     */
    bool UpdateEntry(const std::string& entryId, const WhitelistEntry& updates);

    /**
     * Remove address from whitelist.
     */
    bool RemoveAddress(const std::string& entryId, const std::string& removedBy);

    /**
     * Suspend/unsuspend entry.
     */
    bool SetEntrySuspended(const std::string& entryId, bool suspended,
                           const std::string& reason = "");

    /**
     * Get entry by ID.
     */
    std::optional<WhitelistEntry> GetEntry(const std::string& entryId) const;

    /**
     * Get entry by address.
     */
    std::optional<WhitelistEntry> GetEntryByAddress(
        const std::string& address, const std::string& walletId = "") const;

    /**
     * List all entries.
     */
    std::vector<WhitelistEntry> ListEntries(
        const std::string& walletId = "",
        std::optional<WhitelistStatus> statusFilter = std::nullopt) const;

    /**
     * Search entries by label or address.
     */
    std::vector<WhitelistEntry> Search(const std::string& query) const;

    // ========== Approval Workflow ==========

    /**
     * Submit approval for pending entry.
     */
    bool ApproveEntry(const std::string& entryId,
                      const std::string& approverId,
                      bool approved,
                      const std::string& comment = "");

    /**
     * List entries pending approval.
     */
    std::vector<WhitelistEntry> ListPendingApprovals(
        const std::string& approverId = "") const;

    // ========== Whitelist Checking ==========

    /**
     * Check if address is whitelisted and can receive funds.
     */
    WhitelistCheckResult Check(const std::string& address,
                               int64_t amount,
                               const std::string& walletId = "") const;

    /**
     * Check if whitelist is enforced for wallet.
     */
    bool IsEnforced(const std::string& walletId = "") const;

    /**
     * Record usage for rate limiting.
     */
    void RecordUsage(const std::string& entryId, int64_t amount);

    // ========== Maintenance ==========

    /**
     * Activate entries past cooldown.
     */
    void ProcessCooldowns();

    /**
     * Expire old entries.
     */
    void ExpireEntries();

    /**
     * Reset daily usage counters.
     */
    void ResetDailyCounters();

    // ========== Import/Export ==========

    /**
     * Export whitelist to JSON.
     */
    std::string ExportToJson(const std::string& walletId = "") const;

    /**
     * Import whitelist from JSON.
     */
    bool ImportFromJson(const std::string& json, const std::string& importedBy);

    // ========== Callbacks ==========

    using EntryCallback = std::function<void(const WhitelistEntry&)>;

    /**
     * Set callback for entry activation.
     */
    void SetOnEntryActivated(EntryCallback callback);

    /**
     * Set callback for blocked transactions.
     */
    void SetOnTransactionBlocked(
        std::function<void(const std::string& address, int64_t amount)> callback);

    // ========== Statistics ==========

    struct WhitelistStats {
        size_t totalEntries{0};
        size_t activeEntries{0};
        size_t pendingEntries{0};
        size_t suspendedEntries{0};
        uint64_t totalChecks{0};
        uint64_t allowedChecks{0};
        uint64_t blockedChecks{0};
        int64_t totalAmountSent{0};
    };

    WhitelistStats GetStats(const std::string& walletId = "") const;

private:
    WhitelistManager() = default;
    ~WhitelistManager();

    WhitelistManager(const WhitelistManager&) = delete;
    WhitelistManager& operator=(const WhitelistManager&) = delete;

    std::string GenerateId() const;
    bool ValidateAddress(const std::string& address) const;
    void LoadState();
    void SaveState();

    mutable std::mutex m_mutex;
    std::string m_dataDir;
    bool m_initialized{false};

    WhitelistConfig m_config;
    std::map<std::string, WhitelistEntry> m_entries;

    // Index by address for fast lookups
    std::map<std::string, std::set<std::string>> m_addressIndex;

    // Daily usage tracking: entryId -> {date, amount, txCount}
    std::map<std::string, std::tuple<std::string, int64_t, int>> m_dailyUsage;

    EntryCallback m_onEntryActivated;
    std::function<void(const std::string&, int64_t)> m_onTransactionBlocked;

    WhitelistStats m_stats;
};

} // namespace institutional

#endif // INTCOIN_INSTITUTIONAL_WHITELIST_H
