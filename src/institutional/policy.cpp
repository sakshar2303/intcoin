// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <institutional/policy.h>
#include <institutional/audit.h>

#include <util/logging.h>

#include <algorithm>
#include <ctime>
#include <fstream>
#include <random>
#include <sstream>

namespace institutional {

PolicyManager& PolicyManager::GetInstance() {
    static PolicyManager instance;
    return instance;
}

PolicyManager::~PolicyManager() {
    Shutdown();
}

void PolicyManager::Initialize(const std::string& dataDir) {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (m_initialized) {
        return;
    }

    m_dataDir = dataDir;
    LoadState();
    m_initialized = true;

    LOG_INFO(logging::Category::WALLET, "Policy manager initialized");
}

void PolicyManager::Shutdown() {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_initialized) {
        return;
    }

    SaveState();

    // Clear all state for clean reinitialization
    m_policies.clear();
    m_approvalRequests.clear();
    m_stats = PolicyStats{};
    m_initialized = false;
}

// ========== Policy Management ==========

bool PolicyManager::CreatePolicy(const SpendingPolicy& policy) {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (m_policies.count(policy.id) > 0) {
        return false;
    }

    SpendingPolicy newPolicy = policy;
    newPolicy.createdAt = std::chrono::system_clock::now();
    newPolicy.updatedAt = newPolicy.createdAt;

    m_policies[policy.id] = newPolicy;

    AuditLog::GetInstance().LogSuccess(
        AuditCategory::POLICY_CREATED, "policy_created", policy.createdBy,
        {{"policy_id", policy.id}, {"name", policy.name}});

    SaveState();
    return true;
}

bool PolicyManager::UpdatePolicy(const std::string& policyId,
                                 const SpendingPolicy& updates) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_policies.find(policyId);
    if (it == m_policies.end()) {
        return false;
    }

    if (!updates.name.empty()) {
        it->second.name = updates.name;
    }
    if (!updates.description.empty()) {
        it->second.description = updates.description;
    }
    it->second.enabled = updates.enabled;
    it->second.appliedToUsers = updates.appliedToUsers;
    it->second.appliedToRoles = updates.appliedToRoles;
    it->second.appliedToWallets = updates.appliedToWallets;
    it->second.updatedAt = std::chrono::system_clock::now();

    AuditLog::GetInstance().LogSuccess(
        AuditCategory::POLICY_UPDATED, "policy_updated", "system",
        {{"policy_id", policyId}});

    SaveState();
    return true;
}

bool PolicyManager::DeletePolicy(const std::string& policyId) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_policies.find(policyId);
    if (it == m_policies.end()) {
        return false;
    }

    m_policies.erase(it);

    AuditLog::GetInstance().LogSuccess(
        AuditCategory::POLICY_DELETED, "policy_deleted", "system",
        {{"policy_id", policyId}});

    SaveState();
    return true;
}

std::optional<SpendingPolicy> PolicyManager::GetPolicy(
    const std::string& policyId) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_policies.find(policyId);
    if (it == m_policies.end()) {
        return std::nullopt;
    }
    return it->second;
}

std::vector<SpendingPolicy> PolicyManager::ListPolicies() const {
    std::lock_guard<std::mutex> lock(m_mutex);

    std::vector<SpendingPolicy> result;
    result.reserve(m_policies.size());
    for (const auto& [id, policy] : m_policies) {
        result.push_back(policy);
    }
    return result;
}

bool PolicyManager::SetPolicyEnabled(const std::string& policyId, bool enabled) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_policies.find(policyId);
    if (it == m_policies.end()) {
        return false;
    }

    it->second.enabled = enabled;
    it->second.updatedAt = std::chrono::system_clock::now();

    AuditLog::GetInstance().LogSuccess(
        AuditCategory::POLICY_UPDATED,
        enabled ? "policy_enabled" : "policy_disabled", "system",
        {{"policy_id", policyId}});

    SaveState();
    return true;
}

// ========== Rule Management ==========

bool PolicyManager::AddRule(const std::string& policyId, const PolicyRule& rule) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_policies.find(policyId);
    if (it == m_policies.end()) {
        return false;
    }

    // Check for duplicate rule ID
    for (const auto& existingRule : it->second.rules) {
        if (existingRule.id == rule.id) {
            return false;
        }
    }

    it->second.rules.push_back(rule);
    it->second.updatedAt = std::chrono::system_clock::now();

    // Sort by priority
    std::sort(it->second.rules.begin(), it->second.rules.end(),
              [](const PolicyRule& a, const PolicyRule& b) {
                  return a.priority > b.priority;
              });

    AuditLog::GetInstance().LogSuccess(
        AuditCategory::POLICY_UPDATED, "rule_added", "system",
        {{"policy_id", policyId}, {"rule_id", rule.id}, {"rule_name", rule.name}});

    SaveState();
    return true;
}

bool PolicyManager::UpdateRule(const std::string& policyId,
                               const std::string& ruleId,
                               const PolicyRule& updates) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto policyIt = m_policies.find(policyId);
    if (policyIt == m_policies.end()) {
        return false;
    }

    for (auto& rule : policyIt->second.rules) {
        if (rule.id == ruleId) {
            // Update fields
            if (!updates.name.empty()) rule.name = updates.name;
            rule.type = updates.type;
            rule.enabled = updates.enabled;
            rule.priority = updates.priority;
            rule.amountThreshold = updates.amountThreshold;
            rule.amountWindow = updates.amountWindow;
            rule.requiredApprovals = updates.requiredApprovals;
            rule.totalApprovers = updates.totalApprovers;
            rule.approverRoles = updates.approverRoles;
            rule.allowedStartHour = updates.allowedStartHour;
            rule.allowedEndHour = updates.allowedEndHour;
            rule.allowedDays = updates.allowedDays;
            rule.maxTransactions = updates.maxTransactions;
            rule.velocityWindow = updates.velocityWindow;
            rule.allowedDestinations = updates.allowedDestinations;
            rule.blockedDestinations = updates.blockedDestinations;
            rule.whitelistMode = updates.whitelistMode;
            rule.cooldownPeriod = updates.cooldownPeriod;
            rule.action = updates.action;
            rule.message = updates.message;

            policyIt->second.updatedAt = std::chrono::system_clock::now();

            AuditLog::GetInstance().LogSuccess(
                AuditCategory::POLICY_UPDATED, "rule_updated", "system",
                {{"policy_id", policyId}, {"rule_id", ruleId}});

            SaveState();
            return true;
        }
    }

    return false;
}

bool PolicyManager::RemoveRule(const std::string& policyId,
                               const std::string& ruleId) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto policyIt = m_policies.find(policyId);
    if (policyIt == m_policies.end()) {
        return false;
    }

    auto& rules = policyIt->second.rules;
    auto it = std::find_if(rules.begin(), rules.end(),
                           [&ruleId](const PolicyRule& r) { return r.id == ruleId; });

    if (it == rules.end()) {
        return false;
    }

    rules.erase(it);
    policyIt->second.updatedAt = std::chrono::system_clock::now();

    AuditLog::GetInstance().LogSuccess(
        AuditCategory::POLICY_UPDATED, "rule_removed", "system",
        {{"policy_id", policyId}, {"rule_id", ruleId}});

    SaveState();
    return true;
}

// ========== Policy Evaluation ==========

std::vector<SpendingPolicy> PolicyManager::GetApplicablePolicies(
    const TransactionContext& ctx) const {
    std::vector<SpendingPolicy> applicable;

    for (const auto& [id, policy] : m_policies) {
        if (!policy.enabled) continue;

        bool userMatch = policy.appliedToUsers.empty() ||
                         policy.appliedToUsers.count(ctx.userId) > 0;
        bool walletMatch = policy.appliedToWallets.empty() ||
                           policy.appliedToWallets.count(ctx.walletId) > 0;
        // Note: Role matching would require access to RBAC

        if (userMatch && walletMatch) {
            applicable.push_back(policy);
        }
    }

    return applicable;
}

bool PolicyManager::WouldTrigger(const PolicyRule& rule,
                                 const TransactionContext& ctx) const {
    if (!rule.enabled) return false;

    // Policy rule evaluation requires comprehensive case coverage for all rule types
    switch (rule.type) {
        case PolicyRuleType::AMOUNT_LIMIT: {
            if (!rule.amountThreshold) return false;

            int64_t threshold = *rule.amountThreshold;
            TimeWindow window = rule.amountWindow.value_or(TimeWindow::PER_TRANSACTION);

            switch (window) {
                case TimeWindow::PER_TRANSACTION:
                    return ctx.amount > threshold;
                case TimeWindow::HOURLY:
                    return (ctx.amountLastHour + ctx.amount) > threshold;
                case TimeWindow::DAILY:
                    return (ctx.amountLastDay + ctx.amount) > threshold;
                case TimeWindow::WEEKLY:
                    return (ctx.amountLastWeek + ctx.amount) > threshold;
                case TimeWindow::MONTHLY:
                    return (ctx.amountLastMonth + ctx.amount) > threshold;
            }
            break;
        }

        case PolicyRuleType::APPROVAL_REQUIRED: {
            // Always triggers to require approval
            return true;
        }

        case PolicyRuleType::TIME_RESTRICTION: {
            auto time_t_now = std::chrono::system_clock::to_time_t(ctx.timestamp);
            std::tm tm_now{};
#ifdef _WIN32
            localtime_s(&tm_now, &time_t_now);
#else
            localtime_r(&time_t_now, &tm_now);
#endif

            // Check day of week
            if (!rule.allowedDays.empty() &&
                rule.allowedDays.count(tm_now.tm_wday) == 0) {
                return true;  // Day not allowed
            }

            // Check time of day
            if (rule.allowedStartHour && rule.allowedEndHour) {
                int hour = tm_now.tm_hour;
                if (*rule.allowedStartHour <= *rule.allowedEndHour) {
                    // Normal range (e.g., 9-17)
                    if (hour < *rule.allowedStartHour || hour >= *rule.allowedEndHour) {
                        return true;  // Outside allowed hours
                    }
                } else {
                    // Overnight range (e.g., 22-6)
                    if (hour < *rule.allowedStartHour && hour >= *rule.allowedEndHour) {
                        return true;
                    }
                }
            }
            return false;
        }

        case PolicyRuleType::VELOCITY_LIMIT: {
            if (!rule.maxTransactions) return false;

            int maxTx = *rule.maxTransactions;
            TimeWindow window = rule.velocityWindow.value_or(TimeWindow::DAILY);

            switch (window) {
                case TimeWindow::PER_TRANSACTION:
                    return true;  // Always triggers
                case TimeWindow::HOURLY:
                    return ctx.txCountLastHour >= maxTx;
                case TimeWindow::DAILY:
                    return ctx.txCountLastDay >= maxTx;
                case TimeWindow::WEEKLY:
                    return ctx.txCountLastWeek >= maxTx;
                case TimeWindow::MONTHLY:
                    return false;  // Not tracking monthly tx count
            }
            break;
        }

        case PolicyRuleType::DESTINATION_FILTER: {
            for (const auto& dest : ctx.destinations) {
                if (rule.whitelistMode) {
                    // Whitelist mode: must be in allowed list
                    if (rule.allowedDestinations.count(dest) == 0) {
                        return true;  // Destination not whitelisted
                    }
                } else {
                    // Blacklist mode: must not be in blocked list
                    if (rule.blockedDestinations.count(dest) > 0) {
                        return true;  // Destination blacklisted
                    }
                }
            }
            return false;
        }

        case PolicyRuleType::COOLDOWN: {
            if (!rule.cooldownPeriod || !ctx.lastTxTime) return false;

            auto timeSinceLastTx = ctx.timestamp - *ctx.lastTxTime;
            return timeSinceLastTx < *rule.cooldownPeriod;
        }

        default:
            break;
    }

    return false;
}

PolicyEvaluation PolicyManager::Evaluate(const TransactionContext& ctx) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    PolicyEvaluation result;
    result.allowed = true;
    result.action = PolicyAction::ALLOW;

    const_cast<PolicyManager*>(this)->m_stats.totalEvaluations++;

    auto applicable = GetApplicablePolicies(ctx);

    for (const auto& policy : applicable) {
        for (const auto& rule : policy.rules) {
            if (!rule.enabled) continue;

            if (WouldTrigger(rule, ctx)) {
                result.triggeredPolicyId = policy.id;
                result.triggeredRuleId = rule.id;
                result.message = rule.message.empty()
                    ? "Transaction blocked by policy"
                    : rule.message;

                switch (rule.action) {
                    case PolicyAction::DENY:
                        result.allowed = false;
                        result.action = PolicyAction::DENY;
                        const_cast<PolicyManager*>(this)->m_stats.deniedCount++;
                        const_cast<PolicyManager*>(this)->m_stats.triggersByPolicy[policy.id]++;
                        const_cast<PolicyManager*>(this)->m_stats.triggersByRule[rule.id]++;

                        AuditLog::GetInstance().Log(
                            AuditCategory::POLICY_VIOLATION, "transaction_denied",
                            ctx.userId, "", ctx.walletId, "",
                            {{"policy_id", policy.id}, {"rule_id", rule.id},
                             {"amount", std::to_string(ctx.amount)}},
                            AuditSeverity::WARNING, "denied");
                        return result;

                    case PolicyAction::REQUIRE_APPROVAL:
                        result.allowed = false;
                        result.action = PolicyAction::REQUIRE_APPROVAL;
                        const_cast<PolicyManager*>(this)->m_stats.approvalRequiredCount++;
                        const_cast<PolicyManager*>(this)->m_stats.triggersByPolicy[policy.id]++;
                        const_cast<PolicyManager*>(this)->m_stats.triggersByRule[rule.id]++;
                        return result;

                    case PolicyAction::ALERT:
                        // Allow but log alert
                        result.action = PolicyAction::ALERT;
                        const_cast<PolicyManager*>(this)->m_stats.alertCount++;

                        AuditLog::GetInstance().Log(
                            AuditCategory::POLICY_VIOLATION, "policy_alert",
                            ctx.userId, "", ctx.walletId, "",
                            {{"policy_id", policy.id}, {"rule_id", rule.id},
                             {"amount", std::to_string(ctx.amount)}},
                            AuditSeverity::WARNING, "alert");
                        // Continue evaluating other rules
                        break;

                    case PolicyAction::ALLOW:
                        // Explicitly allowed, skip further evaluation
                        return result;
                }
            }
        }
    }

    return result;
}

// ========== Approval Workflow ==========

std::string PolicyManager::GenerateId() const {
    std::random_device rd;
    std::mt19937_64 gen(rd());
    std::uniform_int_distribution<uint64_t> dist;

    std::ostringstream oss;
    oss << std::hex << dist(gen);
    return oss.str();
}

std::string PolicyManager::CreateApprovalRequest(const ApprovalRequest& request) {
    std::lock_guard<std::mutex> lock(m_mutex);

    ApprovalRequest newRequest = request;
    newRequest.id = GenerateId();
    newRequest.createdAt = std::chrono::system_clock::now();
    newRequest.expiresAt = newRequest.createdAt + m_approvalExpiry;
    newRequest.status = ApprovalRequest::Status::PENDING;
    newRequest.currentApprovals = 0;

    m_approvalRequests[newRequest.id] = newRequest;

    AuditLog::GetInstance().LogSuccess(
        AuditCategory::APPROVAL_REQUESTED, "approval_requested", request.requesterId,
        {{"request_id", newRequest.id},
         {"amount", std::to_string(request.amount)},
         {"destination", request.destination},
         {"required_approvals", std::to_string(request.requiredApprovals)}});

    SaveState();
    return newRequest.id;
}

std::optional<ApprovalRequest> PolicyManager::GetApprovalRequest(
    const std::string& requestId) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_approvalRequests.find(requestId);
    if (it == m_approvalRequests.end()) {
        return std::nullopt;
    }
    return it->second;
}

std::vector<ApprovalRequest> PolicyManager::ListPendingApprovals(
    const std::string& approverId) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    std::vector<ApprovalRequest> result;
    auto now = std::chrono::system_clock::now();

    for (const auto& [id, request] : m_approvalRequests) {
        if (request.status != ApprovalRequest::Status::PENDING) continue;
        if (now >= request.expiresAt) continue;

        if (approverId.empty()) {
            result.push_back(request);
        } else {
            // Check if approver hasn't already decided
            if (request.approverDecisions.count(approverId) == 0) {
                result.push_back(request);
            }
        }
    }

    return result;
}

bool PolicyManager::SubmitApproval(const std::string& requestId,
                                   const std::string& approverId,
                                   bool approved,
                                   const std::string& comment) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_approvalRequests.find(requestId);
    if (it == m_approvalRequests.end()) {
        return false;
    }

    auto& request = it->second;

    if (request.status != ApprovalRequest::Status::PENDING) {
        return false;
    }

    auto now = std::chrono::system_clock::now();
    if (now >= request.expiresAt) {
        request.status = ApprovalRequest::Status::EXPIRED;
        return false;
    }

    // Check if already decided
    if (request.approverDecisions.count(approverId) > 0) {
        return false;
    }

    request.approverDecisions[approverId] = approved;
    if (!comment.empty()) {
        request.approverComments[approverId] = comment;
    }

    if (approved) {
        request.currentApprovals++;

        if (request.currentApprovals >= request.requiredApprovals) {
            request.status = ApprovalRequest::Status::APPROVED;

            AuditLog::GetInstance().LogSuccess(
                AuditCategory::APPROVAL_GRANTED, "approval_granted", approverId,
                {{"request_id", requestId},
                 {"total_approvals", std::to_string(request.currentApprovals)}});
        } else {
            AuditLog::GetInstance().LogSuccess(
                AuditCategory::APPROVAL_GRANTED, "approval_submitted", approverId,
                {{"request_id", requestId},
                 {"current", std::to_string(request.currentApprovals)},
                 {"required", std::to_string(request.requiredApprovals)}});
        }
    } else {
        request.status = ApprovalRequest::Status::DENIED;

        AuditLog::GetInstance().LogSuccess(
            AuditCategory::APPROVAL_DENIED, "approval_denied", approverId,
            {{"request_id", requestId}, {"comment", comment}});
    }

    SaveState();
    return true;
}

bool PolicyManager::CancelApprovalRequest(const std::string& requestId,
                                          const std::string& userId) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_approvalRequests.find(requestId);
    if (it == m_approvalRequests.end()) {
        return false;
    }

    auto& request = it->second;

    if (request.status != ApprovalRequest::Status::PENDING) {
        return false;
    }

    // Only requester can cancel
    if (request.requesterId != userId) {
        return false;
    }

    request.status = ApprovalRequest::Status::CANCELLED;

    AuditLog::GetInstance().LogSuccess(
        AuditCategory::APPROVAL_EXPIRED, "approval_cancelled", userId,
        {{"request_id", requestId}});

    SaveState();
    return true;
}

bool PolicyManager::IsFullyApproved(const std::string& requestId) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_approvalRequests.find(requestId);
    if (it == m_approvalRequests.end()) {
        return false;
    }

    return it->second.status == ApprovalRequest::Status::APPROVED;
}

void PolicyManager::ExpireOldRequests() {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto now = std::chrono::system_clock::now();
    bool changed = false;

    for (auto& [id, request] : m_approvalRequests) {
        if (request.status == ApprovalRequest::Status::PENDING &&
            now >= request.expiresAt) {
            request.status = ApprovalRequest::Status::EXPIRED;

            AuditLog::GetInstance().LogSuccess(
                AuditCategory::APPROVAL_EXPIRED, "approval_expired", "system",
                {{"request_id", id}});

            changed = true;
        }
    }

    if (changed) {
        SaveState();
    }
}

// ========== Statistics ==========

PolicyManager::PolicyStats PolicyManager::GetStats() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_stats;
}

void PolicyManager::ResetStats() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_stats = PolicyStats{};
}

// ========== Persistence ==========

void PolicyManager::LoadState() {
    // Load from JSON file - simplified implementation
    std::ifstream file(m_dataDir + "/policies.json");
    if (!file.is_open()) {
        return;
    }
    // Parse JSON and populate m_policies, m_approvalRequests
}

void PolicyManager::SaveState() {
    // Save to JSON file - simplified implementation
    std::ofstream file(m_dataDir + "/policies.json");
    if (!file.is_open()) {
        return;
    }
    // Serialize m_policies, m_approvalRequests to JSON
}

// ========== Policy Rule Helpers ==========

namespace PolicyRules {

PolicyRule DailyAmountLimit(int64_t amount, PolicyAction action) {
    PolicyRule rule;
    rule.id = "daily_limit";
    rule.name = "Daily Amount Limit";
    rule.type = PolicyRuleType::AMOUNT_LIMIT;
    rule.amountThreshold = amount;
    rule.amountWindow = TimeWindow::DAILY;
    rule.action = action;
    rule.message = "Transaction exceeds daily spending limit";
    return rule;
}

PolicyRule TransactionAmountLimit(int64_t amount, PolicyAction action) {
    PolicyRule rule;
    rule.id = "tx_limit";
    rule.name = "Transaction Amount Limit";
    rule.type = PolicyRuleType::AMOUNT_LIMIT;
    rule.amountThreshold = amount;
    rule.amountWindow = TimeWindow::PER_TRANSACTION;
    rule.action = action;
    rule.message = "Transaction exceeds maximum amount";
    return rule;
}

PolicyRule RequireApproval(int required, int total,
                           const std::vector<std::string>& approverRoles) {
    PolicyRule rule;
    rule.id = "require_approval";
    rule.name = "Require Approval";
    rule.type = PolicyRuleType::APPROVAL_REQUIRED;
    rule.requiredApprovals = required;
    rule.totalApprovers = total;
    rule.approverRoles = approverRoles;
    rule.action = PolicyAction::REQUIRE_APPROVAL;
    rule.message = "Transaction requires approval";
    return rule;
}

PolicyRule BusinessHoursOnly(int startHour, int endHour) {
    PolicyRule rule;
    rule.id = "business_hours";
    rule.name = "Business Hours Only";
    rule.type = PolicyRuleType::TIME_RESTRICTION;
    rule.allowedStartHour = startHour;
    rule.allowedEndHour = endHour;
    rule.allowedDays = {1, 2, 3, 4, 5};  // Monday-Friday
    rule.action = PolicyAction::DENY;
    rule.message = "Transactions only allowed during business hours";
    return rule;
}

PolicyRule WeekdaysOnly() {
    PolicyRule rule;
    rule.id = "weekdays_only";
    rule.name = "Weekdays Only";
    rule.type = PolicyRuleType::TIME_RESTRICTION;
    rule.allowedDays = {1, 2, 3, 4, 5};
    rule.action = PolicyAction::DENY;
    rule.message = "Transactions only allowed on weekdays";
    return rule;
}

PolicyRule VelocityLimit(int maxTx, TimeWindow window) {
    PolicyRule rule;
    rule.id = "velocity_limit";
    rule.name = "Transaction Velocity Limit";
    rule.type = PolicyRuleType::VELOCITY_LIMIT;
    rule.maxTransactions = maxTx;
    rule.velocityWindow = window;
    rule.action = PolicyAction::DENY;
    rule.message = "Too many transactions in time period";
    return rule;
}

PolicyRule Cooldown(std::chrono::seconds period) {
    PolicyRule rule;
    rule.id = "cooldown";
    rule.name = "Transaction Cooldown";
    rule.type = PolicyRuleType::COOLDOWN;
    rule.cooldownPeriod = period;
    rule.action = PolicyAction::DENY;
    rule.message = "Must wait before next transaction";
    return rule;
}

PolicyRule WhitelistDestinations(const std::set<std::string>& addresses) {
    PolicyRule rule;
    rule.id = "whitelist";
    rule.name = "Destination Whitelist";
    rule.type = PolicyRuleType::DESTINATION_FILTER;
    rule.allowedDestinations = addresses;
    rule.whitelistMode = true;
    rule.action = PolicyAction::DENY;
    rule.message = "Destination not in whitelist";
    return rule;
}

PolicyRule BlacklistDestinations(const std::set<std::string>& addresses) {
    PolicyRule rule;
    rule.id = "blacklist";
    rule.name = "Destination Blacklist";
    rule.type = PolicyRuleType::DESTINATION_FILTER;
    rule.blockedDestinations = addresses;
    rule.whitelistMode = false;
    rule.action = PolicyAction::DENY;
    rule.message = "Destination is blacklisted";
    return rule;
}

} // namespace PolicyRules

} // namespace institutional
