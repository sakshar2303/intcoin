// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_INSTITUTIONAL_POLICY_H
#define INTCOIN_INSTITUTIONAL_POLICY_H

#include <primitives/uint256.h>

#include <chrono>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace institutional {

/**
 * Policy rule types for spending controls.
 */
enum class PolicyRuleType {
    AMOUNT_LIMIT,        // Maximum transaction/daily/weekly amount
    APPROVAL_REQUIRED,   // Requires N-of-M approval
    TIME_RESTRICTION,    // Only allow during certain hours/days
    VELOCITY_LIMIT,      // Maximum transactions per time period
    DESTINATION_FILTER,  // Whitelist/blacklist destinations
    COOLDOWN,            // Minimum time between transactions
};

/**
 * Time window for limits.
 */
enum class TimeWindow {
    PER_TRANSACTION,
    HOURLY,
    DAILY,
    WEEKLY,
    MONTHLY,
};

/**
 * Policy action when rule triggers.
 */
enum class PolicyAction {
    ALLOW,          // Allow the transaction
    DENY,           // Deny the transaction
    REQUIRE_APPROVAL, // Require approval workflow
    ALERT,          // Allow but generate alert
};

/**
 * Individual policy rule.
 */
struct PolicyRule {
    std::string id;
    std::string name;
    PolicyRuleType type;
    bool enabled{true};
    int priority{0};  // Higher priority rules evaluated first

    // Amount limit parameters
    std::optional<int64_t> amountThreshold;
    std::optional<TimeWindow> amountWindow;

    // Approval parameters
    std::optional<int> requiredApprovals;
    std::optional<int> totalApprovers;
    std::vector<std::string> approverRoles;

    // Time restriction parameters
    std::optional<int> allowedStartHour;  // 0-23
    std::optional<int> allowedEndHour;    // 0-23
    std::set<int> allowedDays;            // 0=Sunday, 6=Saturday

    // Velocity limit parameters
    std::optional<int> maxTransactions;
    std::optional<TimeWindow> velocityWindow;

    // Destination filter parameters
    std::set<std::string> allowedDestinations;
    std::set<std::string> blockedDestinations;
    bool whitelistMode{false};  // true = only allowed, false = only check blocked

    // Cooldown parameters
    std::optional<std::chrono::seconds> cooldownPeriod;

    // Action when rule triggers
    PolicyAction action{PolicyAction::DENY};
    std::string message;  // Custom message for denials
};

/**
 * Spending policy - collection of rules.
 */
struct SpendingPolicy {
    std::string id;
    std::string name;
    std::string description;
    bool enabled{true};
    std::chrono::system_clock::time_point createdAt;
    std::chrono::system_clock::time_point updatedAt;
    std::string createdBy;

    std::vector<PolicyRule> rules;

    // Policy scope
    std::set<std::string> appliedToUsers;   // Empty = all users
    std::set<std::string> appliedToRoles;   // Empty = all roles
    std::set<std::string> appliedToWallets; // Empty = all wallets
};

/**
 * Approval request for pending transactions.
 */
struct ApprovalRequest {
    std::string id;
    std::string txHash;           // Transaction hash (empty if not yet created)
    std::string policyId;         // Policy that triggered approval
    std::string ruleId;           // Rule that triggered approval
    std::string requesterId;      // User who initiated
    std::string walletId;

    int64_t amount;
    std::string destination;
    std::string memo;

    int requiredApprovals;
    int currentApprovals{0};

    std::map<std::string, bool> approverDecisions;  // userId -> approved
    std::map<std::string, std::string> approverComments;

    std::chrono::system_clock::time_point createdAt;
    std::chrono::system_clock::time_point expiresAt;

    enum class Status {
        PENDING,
        APPROVED,
        DENIED,
        EXPIRED,
        CANCELLED
    } status{Status::PENDING};
};

/**
 * Result of policy evaluation.
 */
struct PolicyEvaluation {
    bool allowed{true};
    PolicyAction action{PolicyAction::ALLOW};
    std::string triggeredPolicyId;
    std::string triggeredRuleId;
    std::string message;
    std::optional<std::string> approvalRequestId;  // If approval required
};

/**
 * Transaction context for policy evaluation.
 */
struct TransactionContext {
    std::string userId;
    std::string walletId;
    int64_t amount;
    std::vector<std::string> destinations;
    std::chrono::system_clock::time_point timestamp;

    // Historical data for velocity checks
    int64_t amountLastHour{0};
    int64_t amountLastDay{0};
    int64_t amountLastWeek{0};
    int64_t amountLastMonth{0};
    int txCountLastHour{0};
    int txCountLastDay{0};
    int txCountLastWeek{0};
    std::optional<std::chrono::system_clock::time_point> lastTxTime;
};

/**
 * Policy manager for spending controls.
 *
 * Thread-safe singleton managing spending policies, rules, and approvals.
 *
 * Usage:
 *   auto& pm = PolicyManager::GetInstance();
 *   pm.Initialize(dataDir);
 *
 *   // Evaluate transaction
 *   TransactionContext ctx{...};
 *   auto result = pm.Evaluate(ctx);
 *   if (!result.allowed) {
 *       if (result.action == PolicyAction::REQUIRE_APPROVAL) {
 *           // Handle approval workflow
 *       } else {
 *           // Transaction denied
 *       }
 *   }
 */
class PolicyManager {
public:
    /**
     * Get the singleton instance.
     */
    static PolicyManager& GetInstance();

    /**
     * Initialize with data directory.
     */
    void Initialize(const std::string& dataDir);

    /**
     * Shutdown and persist state.
     */
    void Shutdown();

    // ========== Policy Management ==========

    /**
     * Create a new policy.
     */
    bool CreatePolicy(const SpendingPolicy& policy);

    /**
     * Update an existing policy.
     */
    bool UpdatePolicy(const std::string& policyId, const SpendingPolicy& updates);

    /**
     * Delete a policy.
     */
    bool DeletePolicy(const std::string& policyId);

    /**
     * Get policy by ID.
     */
    std::optional<SpendingPolicy> GetPolicy(const std::string& policyId) const;

    /**
     * List all policies.
     */
    std::vector<SpendingPolicy> ListPolicies() const;

    /**
     * Enable/disable a policy.
     */
    bool SetPolicyEnabled(const std::string& policyId, bool enabled);

    // ========== Rule Management ==========

    /**
     * Add rule to policy.
     */
    bool AddRule(const std::string& policyId, const PolicyRule& rule);

    /**
     * Update a rule.
     */
    bool UpdateRule(const std::string& policyId, const std::string& ruleId,
                    const PolicyRule& updates);

    /**
     * Remove rule from policy.
     */
    bool RemoveRule(const std::string& policyId, const std::string& ruleId);

    // ========== Policy Evaluation ==========

    /**
     * Evaluate transaction against all applicable policies.
     */
    PolicyEvaluation Evaluate(const TransactionContext& ctx) const;

    /**
     * Check if specific rule would trigger for context.
     */
    bool WouldTrigger(const PolicyRule& rule, const TransactionContext& ctx) const;

    // ========== Approval Workflow ==========

    /**
     * Create approval request.
     */
    std::string CreateApprovalRequest(const ApprovalRequest& request);

    /**
     * Get approval request.
     */
    std::optional<ApprovalRequest> GetApprovalRequest(const std::string& requestId) const;

    /**
     * List pending approval requests.
     */
    std::vector<ApprovalRequest> ListPendingApprovals(
        const std::string& approverId = "") const;

    /**
     * Submit approval decision.
     */
    bool SubmitApproval(const std::string& requestId,
                        const std::string& approverId,
                        bool approved,
                        const std::string& comment = "");

    /**
     * Cancel approval request.
     */
    bool CancelApprovalRequest(const std::string& requestId,
                               const std::string& userId);

    /**
     * Check if request is fully approved.
     */
    bool IsFullyApproved(const std::string& requestId) const;

    /**
     * Clean up expired requests.
     */
    void ExpireOldRequests();

    // ========== Statistics ==========

    struct PolicyStats {
        uint64_t totalEvaluations{0};
        uint64_t deniedCount{0};
        uint64_t approvalRequiredCount{0};
        uint64_t alertCount{0};
        std::map<std::string, uint64_t> triggersByPolicy;
        std::map<std::string, uint64_t> triggersByRule;
    };

    PolicyStats GetStats() const;
    void ResetStats();

private:
    PolicyManager() = default;
    ~PolicyManager();

    PolicyManager(const PolicyManager&) = delete;
    PolicyManager& operator=(const PolicyManager&) = delete;

    std::vector<SpendingPolicy> GetApplicablePolicies(
        const TransactionContext& ctx) const;
    std::string GenerateId() const;
    void LoadState();
    void SaveState();

    mutable std::mutex m_mutex;
    std::string m_dataDir;
    bool m_initialized{false};

    std::map<std::string, SpendingPolicy> m_policies;
    std::map<std::string, ApprovalRequest> m_approvalRequests;
    PolicyStats m_stats;

    std::chrono::hours m_approvalExpiry{std::chrono::hours(72)};
};

/**
 * Helper to create common policy rules.
 */
namespace PolicyRules {

/**
 * Create daily amount limit rule.
 */
PolicyRule DailyAmountLimit(int64_t amount, PolicyAction action = PolicyAction::DENY);

/**
 * Create per-transaction amount limit rule.
 */
PolicyRule TransactionAmountLimit(int64_t amount, PolicyAction action = PolicyAction::DENY);

/**
 * Create approval requirement rule.
 */
PolicyRule RequireApproval(int required, int total,
                           const std::vector<std::string>& approverRoles = {});

/**
 * Create business hours only rule.
 */
PolicyRule BusinessHoursOnly(int startHour = 9, int endHour = 17);

/**
 * Create weekdays only rule.
 */
PolicyRule WeekdaysOnly();

/**
 * Create velocity limit rule.
 */
PolicyRule VelocityLimit(int maxTx, TimeWindow window);

/**
 * Create cooldown rule.
 */
PolicyRule Cooldown(std::chrono::seconds period);

/**
 * Create whitelist rule.
 */
PolicyRule WhitelistDestinations(const std::set<std::string>& addresses);

/**
 * Create blacklist rule.
 */
PolicyRule BlacklistDestinations(const std::set<std::string>& addresses);

} // namespace PolicyRules

} // namespace institutional

#endif // INTCOIN_INSTITUTIONAL_POLICY_H
