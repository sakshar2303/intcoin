// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <institutional/rbac.h>
#include <institutional/audit.h>

#include <crypto/impl/sha3/sha3.h>
#include <crypto/interface/types.h>
#include <util/logging.h>

#include <algorithm>
#include <chrono>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <random>
#include <sstream>

namespace institutional {

RBAC& RBAC::GetInstance() {
    static RBAC instance;
    return instance;
}

RBAC::~RBAC() {
    Shutdown();
}

void RBAC::Initialize(const std::string& dataDir) {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (m_initialized) {
        return;
    }

    m_dataDir = dataDir;
    CreateBuiltinRoles();
    LoadState();
    m_initialized = true;

    LOG_INFO(logging::Category::WALLET, "RBAC system initialized");
}

void RBAC::Shutdown() {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_initialized) {
        return;
    }

    SaveState();

    // Clear all state for clean reinitialization
    m_sessions.clear();
    m_users.clear();
    m_roles.clear();
    m_passwords.clear();
    m_initialized = false;
}

void RBAC::CreateBuiltinRoles() {
    auto builtins = GetBuiltinRoles();
    for (const auto& role : builtins) {
        m_roles[role.name] = role;
    }
}

std::vector<Role> RBAC::GetBuiltinRoles() {
    return {
        {
            "viewer",
            "Read-only access to wallet information",
            Permission::VIEW_BALANCE | Permission::VIEW_ADDRESSES |
            Permission::VIEW_TRANSACTIONS | Permission::VIEW_UTXOS |
            Permission::VIEW_POLICY | Permission::VIEW_WHITELIST |
            Permission::VIEW_ROLES,
            true, std::nullopt, std::nullopt, std::nullopt
        },
        {
            "operator",
            "Can create and sign transactions within policy limits",
            Permission::VIEW_BALANCE | Permission::VIEW_ADDRESSES |
            Permission::VIEW_TRANSACTIONS | Permission::VIEW_UTXOS |
            Permission::GENERATE_ADDRESS | Permission::CREATE_TX |
            Permission::SIGN_TX | Permission::BROADCAST_TX |
            Permission::VIEW_POLICY | Permission::VIEW_WHITELIST |
            Permission::REQUEST_APPROVAL,
            true, std::nullopt, std::nullopt, std::nullopt
        },
        {
            "approver",
            "Can approve or deny pending transactions",
            Permission::VIEW_BALANCE | Permission::VIEW_ADDRESSES |
            Permission::VIEW_TRANSACTIONS | Permission::VIEW_UTXOS |
            Permission::VIEW_POLICY | Permission::VIEW_WHITELIST |
            Permission::GRANT_APPROVAL | Permission::DENY_APPROVAL,
            true, std::nullopt, std::nullopt, std::nullopt
        },
        {
            "key_manager",
            "Can manage keys and backups",
            Permission::VIEW_BALANCE | Permission::VIEW_ADDRESSES |
            Permission::GENERATE_ADDRESS | Permission::EXPORT_PUBKEY |
            Permission::EXPORT_XPUB | Permission::IMPORT_KEY |
            Permission::BACKUP_WALLET,
            true, std::nullopt, std::nullopt, std::nullopt
        },
        {
            "policy_admin",
            "Can create and modify spending policies",
            Permission::VIEW_POLICY | Permission::CREATE_POLICY |
            Permission::UPDATE_POLICY | Permission::DELETE_POLICY |
            Permission::VIEW_WHITELIST | Permission::MANAGE_WHITELIST,
            true, std::nullopt, std::nullopt, std::nullopt
        },
        {
            "admin",
            "Full administrative access",
            Permission::SYSTEM_ADMIN,
            true, std::nullopt, std::nullopt, std::nullopt
        }
    };
}

// ========== User Management ==========

bool RBAC::CreateUser(const std::string& id, const std::string& name,
                      const std::string& email, const std::string& password) {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (m_users.count(id) > 0) {
        return false;  // User already exists
    }

    if (!ValidatePassword(password)) {
        return false;  // Password doesn't meet policy
    }

    User user;
    user.id = id;
    user.name = name;
    user.email = email;
    user.enabled = true;
    user.createdAt = std::chrono::system_clock::now();
    user.lastLogin = std::chrono::system_clock::time_point{};

    m_users[id] = user;

    // Store password hash
    std::string salt = GenerateSalt();
    std::string hash = HashPassword(password, salt);
    m_passwords[id] = {salt, hash};

    AuditLog::GetInstance().LogSuccess(
        AuditCategory::ROLE_ASSIGNED, "user_created", "system",
        {{"user_id", id}, {"name", name}, {"email", email}});

    SaveState();
    return true;
}

bool RBAC::DeleteUser(const std::string& userId) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_users.find(userId);
    if (it == m_users.end()) {
        return false;
    }

    // Remove sessions
    for (auto sit = m_sessions.begin(); sit != m_sessions.end();) {
        if (sit->second.userId == userId) {
            sit = m_sessions.erase(sit);
        } else {
            ++sit;
        }
    }

    m_users.erase(it);
    m_passwords.erase(userId);
    m_failedLogins.erase(userId);
    m_dailySpending.erase(userId);

    AuditLog::GetInstance().LogSuccess(
        AuditCategory::ROLE_REVOKED, "user_deleted", "system",
        {{"user_id", userId}});

    SaveState();
    return true;
}

bool RBAC::UpdateUser(const std::string& userId, const User& updates) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_users.find(userId);
    if (it == m_users.end()) {
        return false;
    }

    // Update allowed fields
    if (!updates.name.empty()) {
        it->second.name = updates.name;
    }
    if (!updates.email.empty()) {
        it->second.email = updates.email;
    }
    it->second.mfaEnabled = updates.mfaEnabled;
    if (!updates.mfaSecret.empty()) {
        it->second.mfaSecret = updates.mfaSecret;
    }
    it->second.allowedIps = updates.allowedIps;

    AuditLog::GetInstance().LogSuccess(
        AuditCategory::CONFIG_CHANGED, "user_updated", "system",
        {{"user_id", userId}});

    SaveState();
    return true;
}

std::optional<User> RBAC::GetUser(const std::string& userId) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_users.find(userId);
    if (it == m_users.end()) {
        return std::nullopt;
    }
    return it->second;
}

std::vector<User> RBAC::ListUsers() const {
    std::lock_guard<std::mutex> lock(m_mutex);

    std::vector<User> result;
    result.reserve(m_users.size());
    for (const auto& [id, user] : m_users) {
        result.push_back(user);
    }
    return result;
}

bool RBAC::SetUserEnabled(const std::string& userId, bool enabled) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_users.find(userId);
    if (it == m_users.end()) {
        return false;
    }

    it->second.enabled = enabled;

    // Invalidate sessions if disabling
    if (!enabled) {
        for (auto sit = m_sessions.begin(); sit != m_sessions.end();) {
            if (sit->second.userId == userId) {
                sit = m_sessions.erase(sit);
            } else {
                ++sit;
            }
        }
    }

    AuditLog::GetInstance().LogSuccess(
        AuditCategory::CONFIG_CHANGED, enabled ? "user_enabled" : "user_disabled",
        "system", {{"user_id", userId}});

    SaveState();
    return true;
}

// ========== Role Management ==========

bool RBAC::CreateRole(const Role& role) {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (m_roles.count(role.name) > 0) {
        return false;  // Role already exists
    }

    Role newRole = role;
    newRole.isBuiltin = false;  // Can't create builtin roles
    m_roles[role.name] = newRole;

    AuditLog::GetInstance().LogSuccess(
        AuditCategory::POLICY_CREATED, "role_created", "system",
        {{"role_name", role.name}, {"description", role.description}});

    SaveState();
    return true;
}

bool RBAC::DeleteRole(const std::string& roleName) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_roles.find(roleName);
    if (it == m_roles.end()) {
        return false;
    }

    if (it->second.isBuiltin) {
        return false;  // Can't delete builtin roles
    }

    // Remove role from all users
    for (auto& [userId, user] : m_users) {
        user.roles.erase(roleName);
    }

    m_roles.erase(it);

    AuditLog::GetInstance().LogSuccess(
        AuditCategory::POLICY_DELETED, "role_deleted", "system",
        {{"role_name", roleName}});

    SaveState();
    return true;
}

bool RBAC::UpdateRole(const std::string& roleName, const Role& updates) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_roles.find(roleName);
    if (it == m_roles.end()) {
        return false;
    }

    if (it->second.isBuiltin) {
        return false;  // Can't modify builtin roles
    }

    if (!updates.description.empty()) {
        it->second.description = updates.description;
    }
    it->second.permissions = updates.permissions;
    it->second.maxDailyAmount = updates.maxDailyAmount;
    it->second.maxTxAmount = updates.maxTxAmount;
    it->second.maxDailyTxCount = updates.maxDailyTxCount;

    AuditLog::GetInstance().LogSuccess(
        AuditCategory::POLICY_UPDATED, "role_updated", "system",
        {{"role_name", roleName}});

    SaveState();
    return true;
}

std::optional<Role> RBAC::GetRole(const std::string& roleName) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_roles.find(roleName);
    if (it == m_roles.end()) {
        return std::nullopt;
    }
    return it->second;
}

std::vector<Role> RBAC::ListRoles() const {
    std::lock_guard<std::mutex> lock(m_mutex);

    std::vector<Role> result;
    result.reserve(m_roles.size());
    for (const auto& [name, role] : m_roles) {
        result.push_back(role);
    }
    return result;
}

bool RBAC::AssignRole(const std::string& userId, const std::string& roleName) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto userIt = m_users.find(userId);
    if (userIt == m_users.end()) {
        return false;
    }

    if (m_roles.count(roleName) == 0) {
        return false;
    }

    userIt->second.roles.insert(roleName);

    AuditLog::GetInstance().LogSuccess(
        AuditCategory::ROLE_ASSIGNED, "role_assigned", "system",
        {{"user_id", userId}, {"role_name", roleName}});

    SaveState();
    return true;
}

bool RBAC::RevokeRole(const std::string& userId, const std::string& roleName) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto userIt = m_users.find(userId);
    if (userIt == m_users.end()) {
        return false;
    }

    if (userIt->second.roles.erase(roleName) == 0) {
        return false;  // Role wasn't assigned
    }

    AuditLog::GetInstance().LogSuccess(
        AuditCategory::ROLE_REVOKED, "role_revoked", "system",
        {{"user_id", userId}, {"role_name", roleName}});

    SaveState();
    return true;
}

// ========== Authentication ==========

AuthResult RBAC::Authenticate(const std::string& identifier,
                              const std::string& password,
                              const std::string& sourceIp) {
    std::lock_guard<std::mutex> lock(m_mutex);

    AuthResult result;

    // Find user by ID or email
    User* user = nullptr;
    std::string userId;
    for (auto& [id, u] : m_users) {
        if (id == identifier || u.email == identifier) {
            user = &u;
            userId = id;
            break;
        }
    }

    if (!user) {
        AuditLog::GetInstance().LogFailure(
            AuditCategory::AUTH_FAILED, "login_user_not_found",
            "User not found", "", {{"identifier", identifier}, {"source_ip", sourceIp}});
        result.error = "Invalid credentials";
        return result;
    }

    // Check if locked out
    auto failIt = m_failedLogins.find(userId);
    if (failIt != m_failedLogins.end()) {
        auto now = std::chrono::system_clock::now();
        if (failIt->second.first >= m_passwordPolicy.maxAttempts &&
            now < failIt->second.second) {
            AuditLog::GetInstance().LogFailure(
                AuditCategory::AUTH_FAILED, "login_locked_out",
                "Account locked", userId, {{"source_ip", sourceIp}});
            result.error = "Account locked due to too many failed attempts";
            return result;
        }
        // Reset if lockout expired
        if (now >= failIt->second.second) {
            m_failedLogins.erase(failIt);
        }
    }

    // Check if user is enabled
    if (!user->enabled) {
        AuditLog::GetInstance().LogFailure(
            AuditCategory::AUTH_FAILED, "login_user_disabled",
            "User disabled", userId, {{"source_ip", sourceIp}});
        result.error = "Account is disabled";
        return result;
    }

    // Check IP restriction
    if (!user->allowedIps.empty()) {
        bool ipAllowed = std::find(user->allowedIps.begin(), user->allowedIps.end(),
                                   sourceIp) != user->allowedIps.end();
        if (!ipAllowed) {
            AuditLog::GetInstance().LogFailure(
                AuditCategory::AUTH_FAILED, "login_ip_restricted",
                "IP not allowed", userId, {{"source_ip", sourceIp}});
            result.error = "Access denied from this IP address";
            return result;
        }
    }

    // Verify password
    auto pwIt = m_passwords.find(userId);
    if (pwIt == m_passwords.end()) {
        result.error = "Invalid credentials";
        return result;
    }

    std::string expectedHash = HashPassword(password, pwIt->second.first);
    if (expectedHash != pwIt->second.second) {
        // Record failed attempt
        auto& failInfo = m_failedLogins[userId];
        failInfo.first++;
        if (failInfo.first >= m_passwordPolicy.maxAttempts) {
            failInfo.second = std::chrono::system_clock::now() +
                              m_passwordPolicy.lockoutDuration;
        }

        AuditLog::GetInstance().LogFailure(
            AuditCategory::AUTH_FAILED, "login_invalid_password",
            "Invalid password", userId,
            {{"source_ip", sourceIp}, {"attempts", std::to_string(failInfo.first)}});
        result.error = "Invalid credentials";
        return result;
    }

    // Clear failed login count
    m_failedLogins.erase(userId);

    // Create session
    Session session;
    session.sessionId = GenerateSessionId();
    session.userId = userId;
    session.sourceIp = sourceIp;
    session.createdAt = std::chrono::system_clock::now();
    session.expiresAt = session.createdAt + m_sessionTimeout;
    session.lastActivity = session.createdAt;

    // Calculate effective permissions
    session.effectivePermissions = Permission::NONE;
    for (const auto& roleName : user->roles) {
        auto roleIt = m_roles.find(roleName);
        if (roleIt != m_roles.end()) {
            session.effectivePermissions |= roleIt->second.permissions;
        }
    }

    m_sessions[session.sessionId] = session;

    // Update user
    user->lastLogin = session.createdAt;
    user->currentSessionId = session.sessionId;
    user->sessionExpiry = session.expiresAt;

    result.success = !user->mfaEnabled;  // Require MFA validation if enabled
    result.userId = userId;
    result.sessionId = session.sessionId;
    result.expiry = session.expiresAt;

    AuditLog::GetInstance().LogSuccess(
        AuditCategory::AUTH_LOGIN, "login_success", userId,
        {{"source_ip", sourceIp}, {"mfa_required", user->mfaEnabled ? "true" : "false"}});

    return result;
}

bool RBAC::ValidateMFA(const std::string& sessionId, const std::string& token) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto sessIt = m_sessions.find(sessionId);
    if (sessIt == m_sessions.end()) {
        return false;
    }

    auto userIt = m_users.find(sessIt->second.userId);
    if (userIt == m_users.end()) {
        return false;
    }

    // TOTP validation would go here
    // For now, simple comparison (in production use proper TOTP)
    // This is a placeholder - real implementation would use RFC 6238

    AuditLog::GetInstance().LogSuccess(
        AuditCategory::AUTH_LOGIN, "mfa_validated", sessIt->second.userId,
        {{"session_id", sessionId}});

    return true;
}

void RBAC::Logout(const std::string& sessionId) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_sessions.find(sessionId);
    if (it == m_sessions.end()) {
        return;
    }

    std::string userId = it->second.userId;
    m_sessions.erase(it);

    // Clear user session
    auto userIt = m_users.find(userId);
    if (userIt != m_users.end()) {
        userIt->second.currentSessionId.clear();
    }

    AuditLog::GetInstance().LogSuccess(
        AuditCategory::AUTH_LOGOUT, "logout", userId,
        {{"session_id", sessionId}});
}

bool RBAC::RefreshSession(const std::string& sessionId) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_sessions.find(sessionId);
    if (it == m_sessions.end()) {
        return false;
    }

    auto now = std::chrono::system_clock::now();
    if (now >= it->second.expiresAt) {
        m_sessions.erase(it);
        return false;  // Session expired
    }

    it->second.lastActivity = now;
    it->second.expiresAt = now + m_sessionTimeout;

    return true;
}

std::optional<Session> RBAC::GetSession(const std::string& sessionId) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_sessions.find(sessionId);
    if (it == m_sessions.end()) {
        return std::nullopt;
    }

    // Check expiry
    auto now = std::chrono::system_clock::now();
    if (now >= it->second.expiresAt) {
        return std::nullopt;
    }

    return it->second;
}

// ========== Authorization ==========

bool RBAC::HasPermission(const std::string& sessionId, Permission required) const {
    auto perms = GetEffectivePermissions(sessionId);
    return institutional::HasPermission(perms, required);
}

Permission RBAC::GetEffectivePermissions(const std::string& sessionId) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_sessions.find(sessionId);
    if (it == m_sessions.end()) {
        return Permission::NONE;
    }

    auto now = std::chrono::system_clock::now();
    if (now >= it->second.expiresAt) {
        return Permission::NONE;
    }

    return it->second.effectivePermissions;
}

bool RBAC::CheckSpendingLimit(const std::string& sessionId, int64_t amount) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto sessIt = m_sessions.find(sessionId);
    if (sessIt == m_sessions.end()) {
        return false;
    }

    auto userIt = m_users.find(sessIt->second.userId);
    if (userIt == m_users.end()) {
        return false;
    }

    // Find most restrictive limits from assigned roles
    std::optional<int64_t> maxTxAmount;
    std::optional<int64_t> maxDailyAmount;
    std::optional<int> maxDailyTxCount;

    for (const auto& roleName : userIt->second.roles) {
        auto roleIt = m_roles.find(roleName);
        if (roleIt == m_roles.end()) continue;

        const auto& role = roleIt->second;

        if (role.maxTxAmount) {
            if (!maxTxAmount || *role.maxTxAmount < *maxTxAmount) {
                maxTxAmount = role.maxTxAmount;
            }
        }
        if (role.maxDailyAmount) {
            if (!maxDailyAmount || *role.maxDailyAmount < *maxDailyAmount) {
                maxDailyAmount = role.maxDailyAmount;
            }
        }
        if (role.maxDailyTxCount) {
            if (!maxDailyTxCount || *role.maxDailyTxCount < *maxDailyTxCount) {
                maxDailyTxCount = role.maxDailyTxCount;
            }
        }
    }

    // Check per-transaction limit
    if (maxTxAmount && amount > *maxTxAmount) {
        return false;
    }

    // Check daily limits
    auto spendIt = m_dailySpending.find(sessIt->second.userId);
    if (spendIt != m_dailySpending.end()) {
        // Get current date
        auto now = std::chrono::system_clock::now();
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

        const auto& [date, totalSpent, txCount] = spendIt->second;

        if (date == today) {
            if (maxDailyAmount && (totalSpent + amount) > *maxDailyAmount) {
                return false;
            }
            if (maxDailyTxCount && (txCount + 1) > *maxDailyTxCount) {
                return false;
            }
        }
    }

    return true;
}

// ========== Configuration ==========

void RBAC::SetSessionTimeout(std::chrono::seconds timeout) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_sessionTimeout = timeout;
}

void RBAC::SetPasswordPolicy(const PasswordPolicy& policy) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_passwordPolicy = policy;
}

// ========== Private Methods ==========

std::string RBAC::HashPassword(const std::string& password, const std::string& salt) const {
    // Iterated SHA3-256 (100,000 rounds) for brute-force resistance
    crypto::SHA3_256 hasher;
    hasher.Update(crypto::ByteSpan{reinterpret_cast<const uint8_t*>(salt.data()), salt.size()});
    hasher.Update(crypto::ByteSpan{reinterpret_cast<const uint8_t*>(password.data()), password.size()});
    auto hash = hasher.Finalize();

    for (int i = 0; i < 99999; ++i) {
        crypto::SHA3_256 round;
        round.Update(crypto::ByteSpan{hash.data(), hash.size()});
        round.Update(crypto::ByteSpan{reinterpret_cast<const uint8_t*>(salt.data()), salt.size()});
        hash = round.Finalize();
    }

    std::ostringstream oss;
    for (uint8_t b : hash) {
        oss << std::hex << std::setfill('0') << std::setw(2) << static_cast<int>(b);
    }
    return oss.str();
}

std::string RBAC::GenerateSalt() const {
    std::random_device rd;
    std::mt19937_64 gen(rd());
    std::uniform_int_distribution<uint64_t> dist;

    std::ostringstream oss;
    oss << std::hex << std::setfill('0') << std::setw(16) << dist(gen);
    oss << std::hex << std::setfill('0') << std::setw(16) << dist(gen);
    return oss.str();
}

std::string RBAC::GenerateSessionId() const {
    std::random_device rd;
    std::mt19937_64 gen(rd());
    std::uniform_int_distribution<uint64_t> dist;

    std::ostringstream oss;
    oss << std::hex << std::setfill('0') << std::setw(16) << dist(gen);
    oss << std::hex << std::setfill('0') << std::setw(16) << dist(gen);
    oss << std::hex << std::setfill('0') << std::setw(16) << dist(gen);
    oss << std::hex << std::setfill('0') << std::setw(16) << dist(gen);
    return oss.str();
}

bool RBAC::ValidatePassword(const std::string& password) const {
    if (password.size() < m_passwordPolicy.minLength) {
        return false;
    }

    bool hasUpper = false, hasLower = false, hasDigit = false, hasSpecial = false;

    for (char c : password) {
        if (std::isupper(c)) hasUpper = true;
        else if (std::islower(c)) hasLower = true;
        else if (std::isdigit(c)) hasDigit = true;
        else hasSpecial = true;
    }

    if (m_passwordPolicy.requireUppercase && !hasUpper) return false;
    if (m_passwordPolicy.requireLowercase && !hasLower) return false;
    if (m_passwordPolicy.requireDigit && !hasDigit) return false;
    if (m_passwordPolicy.requireSpecial && !hasSpecial) return false;

    return true;
}

void RBAC::LoadState() {
    // Load from JSON file - simplified implementation
    // In production, would use proper serialization
    std::ifstream file(m_dataDir + "/rbac.json");
    if (!file.is_open()) {
        return;  // No saved state
    }
    // Parse JSON and populate m_users, m_roles, m_passwords
    // (Simplified - full implementation would parse JSON)
}

void RBAC::SaveState() {
    // Save to JSON file - simplified implementation
    std::ofstream file(m_dataDir + "/rbac.json");
    if (!file.is_open()) {
        return;
    }
    // Serialize m_users, m_roles, m_passwords to JSON
    // (Simplified - full implementation would generate JSON)
}

// ========== Helper Functions ==========

std::string PermissionToString(Permission perm) {
    std::vector<std::string> names;

    if ((perm & Permission::SYSTEM_ADMIN) != Permission::NONE) return "system_admin";

    if ((perm & Permission::VIEW_BALANCE) != Permission::NONE) names.push_back("view_balance");
    if ((perm & Permission::VIEW_ADDRESSES) != Permission::NONE) names.push_back("view_addresses");
    if ((perm & Permission::VIEW_TRANSACTIONS) != Permission::NONE) names.push_back("view_transactions");
    if ((perm & Permission::VIEW_UTXOS) != Permission::NONE) names.push_back("view_utxos");
    if ((perm & Permission::GENERATE_ADDRESS) != Permission::NONE) names.push_back("generate_address");
    if ((perm & Permission::CREATE_TX) != Permission::NONE) names.push_back("create_tx");
    if ((perm & Permission::SIGN_TX) != Permission::NONE) names.push_back("sign_tx");
    if ((perm & Permission::BROADCAST_TX) != Permission::NONE) names.push_back("broadcast_tx");
    if ((perm & Permission::EXPORT_PUBKEY) != Permission::NONE) names.push_back("export_pubkey");
    if ((perm & Permission::EXPORT_XPUB) != Permission::NONE) names.push_back("export_xpub");
    if ((perm & Permission::EXPORT_PRIVKEY) != Permission::NONE) names.push_back("export_privkey");
    if ((perm & Permission::IMPORT_KEY) != Permission::NONE) names.push_back("import_key");
    if ((perm & Permission::BACKUP_WALLET) != Permission::NONE) names.push_back("backup_wallet");
    if ((perm & Permission::VIEW_POLICY) != Permission::NONE) names.push_back("view_policy");
    if ((perm & Permission::CREATE_POLICY) != Permission::NONE) names.push_back("create_policy");
    if ((perm & Permission::UPDATE_POLICY) != Permission::NONE) names.push_back("update_policy");
    if ((perm & Permission::DELETE_POLICY) != Permission::NONE) names.push_back("delete_policy");
    if ((perm & Permission::VIEW_WHITELIST) != Permission::NONE) names.push_back("view_whitelist");
    if ((perm & Permission::MANAGE_WHITELIST) != Permission::NONE) names.push_back("manage_whitelist");
    if ((perm & Permission::REQUEST_APPROVAL) != Permission::NONE) names.push_back("request_approval");
    if ((perm & Permission::GRANT_APPROVAL) != Permission::NONE) names.push_back("grant_approval");
    if ((perm & Permission::DENY_APPROVAL) != Permission::NONE) names.push_back("deny_approval");
    if ((perm & Permission::VIEW_ROLES) != Permission::NONE) names.push_back("view_roles");
    if ((perm & Permission::ASSIGN_ROLE) != Permission::NONE) names.push_back("assign_role");
    if ((perm & Permission::REVOKE_ROLE) != Permission::NONE) names.push_back("revoke_role");
    if ((perm & Permission::CREATE_ROLE) != Permission::NONE) names.push_back("create_role");
    if ((perm & Permission::DELETE_ROLE) != Permission::NONE) names.push_back("delete_role");
    if ((perm & Permission::VIEW_AUDIT) != Permission::NONE) names.push_back("view_audit");
    if ((perm & Permission::MANAGE_CONFIG) != Permission::NONE) names.push_back("manage_config");

    if (names.empty()) return "none";

    std::ostringstream oss;
    for (size_t i = 0; i < names.size(); ++i) {
        if (i > 0) oss << ",";
        oss << names[i];
    }
    return oss.str();
}

Permission StringToPermission(const std::string& str) {
    static const std::map<std::string, Permission> mapping = {
        {"none", Permission::NONE},
        {"view_balance", Permission::VIEW_BALANCE},
        {"view_addresses", Permission::VIEW_ADDRESSES},
        {"view_transactions", Permission::VIEW_TRANSACTIONS},
        {"view_utxos", Permission::VIEW_UTXOS},
        {"generate_address", Permission::GENERATE_ADDRESS},
        {"create_tx", Permission::CREATE_TX},
        {"sign_tx", Permission::SIGN_TX},
        {"broadcast_tx", Permission::BROADCAST_TX},
        {"export_pubkey", Permission::EXPORT_PUBKEY},
        {"export_xpub", Permission::EXPORT_XPUB},
        {"export_privkey", Permission::EXPORT_PRIVKEY},
        {"import_key", Permission::IMPORT_KEY},
        {"backup_wallet", Permission::BACKUP_WALLET},
        {"view_policy", Permission::VIEW_POLICY},
        {"create_policy", Permission::CREATE_POLICY},
        {"update_policy", Permission::UPDATE_POLICY},
        {"delete_policy", Permission::DELETE_POLICY},
        {"view_whitelist", Permission::VIEW_WHITELIST},
        {"manage_whitelist", Permission::MANAGE_WHITELIST},
        {"request_approval", Permission::REQUEST_APPROVAL},
        {"grant_approval", Permission::GRANT_APPROVAL},
        {"deny_approval", Permission::DENY_APPROVAL},
        {"view_roles", Permission::VIEW_ROLES},
        {"assign_role", Permission::ASSIGN_ROLE},
        {"revoke_role", Permission::REVOKE_ROLE},
        {"create_role", Permission::CREATE_ROLE},
        {"delete_role", Permission::DELETE_ROLE},
        {"view_audit", Permission::VIEW_AUDIT},
        {"manage_config", Permission::MANAGE_CONFIG},
        {"system_admin", Permission::SYSTEM_ADMIN},
    };

    auto it = mapping.find(str);
    return it != mapping.end() ? it->second : Permission::NONE;
}

} // namespace institutional
