// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_INSTITUTIONAL_RBAC_H
#define INTCOIN_INSTITUTIONAL_RBAC_H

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
 * Permission flags for fine-grained access control.
 */
enum class Permission : uint64_t {
    NONE = 0,

    // Wallet read permissions
    VIEW_BALANCE      = 1ULL << 0,
    VIEW_ADDRESSES    = 1ULL << 1,
    VIEW_TRANSACTIONS = 1ULL << 2,
    VIEW_UTXOS        = 1ULL << 3,

    // Wallet write permissions
    GENERATE_ADDRESS  = 1ULL << 8,
    CREATE_TX         = 1ULL << 9,
    SIGN_TX           = 1ULL << 10,
    BROADCAST_TX      = 1ULL << 11,

    // Key management
    EXPORT_PUBKEY     = 1ULL << 16,
    EXPORT_XPUB       = 1ULL << 17,
    EXPORT_PRIVKEY    = 1ULL << 18,  // Dangerous
    IMPORT_KEY        = 1ULL << 19,
    BACKUP_WALLET     = 1ULL << 20,

    // Policy management
    VIEW_POLICY       = 1ULL << 24,
    CREATE_POLICY     = 1ULL << 25,
    UPDATE_POLICY     = 1ULL << 26,
    DELETE_POLICY     = 1ULL << 27,

    // Whitelist management
    VIEW_WHITELIST    = 1ULL << 28,
    MANAGE_WHITELIST  = 1ULL << 29,

    // Approval workflow
    REQUEST_APPROVAL  = 1ULL << 32,
    GRANT_APPROVAL    = 1ULL << 33,
    DENY_APPROVAL     = 1ULL << 34,

    // Role management
    VIEW_ROLES        = 1ULL << 40,
    ASSIGN_ROLE       = 1ULL << 41,
    REVOKE_ROLE       = 1ULL << 42,
    CREATE_ROLE       = 1ULL << 43,
    DELETE_ROLE       = 1ULL << 44,

    // Administrative
    VIEW_AUDIT        = 1ULL << 48,
    MANAGE_CONFIG     = 1ULL << 49,
    SYSTEM_ADMIN      = 1ULL << 63,  // Full access
};

/**
 * Combine permissions using bitwise OR.
 */
inline Permission operator|(Permission a, Permission b) {
    return static_cast<Permission>(
        static_cast<uint64_t>(a) | static_cast<uint64_t>(b));
}

inline Permission& operator|=(Permission& a, Permission b) {
    a = a | b;
    return a;
}

inline Permission operator&(Permission a, Permission b) {
    return static_cast<Permission>(
        static_cast<uint64_t>(a) & static_cast<uint64_t>(b));
}

inline bool HasPermission(Permission granted, Permission required) {
    if ((granted & Permission::SYSTEM_ADMIN) != Permission::NONE) {
        return true;  // Admin has all permissions
    }
    return (granted & required) == required;
}

/**
 * Predefined roles with standard permission sets.
 */
struct Role {
    std::string name;
    std::string description;
    Permission permissions{Permission::NONE};
    bool isBuiltin{false};

    // Optional constraints
    std::optional<int64_t> maxDailyAmount;   // Max daily spending in base units
    std::optional<int64_t> maxTxAmount;      // Max per-transaction amount
    std::optional<int> maxDailyTxCount;      // Max transactions per day
};

/**
 * User identity with role assignments.
 */
struct User {
    std::string id;               // Unique identifier
    std::string name;             // Display name
    std::string email;            // Email for notifications
    std::set<std::string> roles;  // Assigned role names
    bool enabled{true};
    std::chrono::system_clock::time_point createdAt;
    std::chrono::system_clock::time_point lastLogin;

    // Optional MFA
    bool mfaEnabled{false};
    std::string mfaSecret;

    // IP restrictions
    std::vector<std::string> allowedIps;  // Empty = no restriction

    // Session management
    std::string currentSessionId;
    std::chrono::system_clock::time_point sessionExpiry;
};

/**
 * Authentication result.
 */
struct AuthResult {
    bool success{false};
    std::string userId;
    std::string sessionId;
    std::string error;
    std::chrono::system_clock::time_point expiry;
};

/**
 * Session information.
 */
struct Session {
    std::string sessionId;
    std::string userId;
    std::string sourceIp;
    std::chrono::system_clock::time_point createdAt;
    std::chrono::system_clock::time_point expiresAt;
    std::chrono::system_clock::time_point lastActivity;
    Permission effectivePermissions{Permission::NONE};
};

/**
 * Role-Based Access Control manager.
 *
 * Thread-safe singleton for managing users, roles, and permissions.
 * Integrates with AuditLog for compliance tracking.
 *
 * Usage:
 *   auto& rbac = RBAC::GetInstance();
 *   rbac.Initialize(dataDir);
 *
 *   // Authenticate
 *   auto result = rbac.Authenticate("user@example.com", "password", "192.168.1.1");
 *   if (result.success) {
 *       // Check permission
 *       if (rbac.HasPermission(result.sessionId, Permission::CREATE_TX)) {
 *           // Allow operation
 *       }
 *   }
 */
class RBAC {
public:
    /**
     * Get the singleton instance.
     */
    static RBAC& GetInstance();

    /**
     * Initialize RBAC with data directory for persistence.
     */
    void Initialize(const std::string& dataDir);

    /**
     * Shutdown and persist state.
     */
    void Shutdown();

    // ========== User Management ==========

    /**
     * Create a new user.
     */
    bool CreateUser(const std::string& id, const std::string& name,
                    const std::string& email, const std::string& password);

    /**
     * Delete a user.
     */
    bool DeleteUser(const std::string& userId);

    /**
     * Update user details.
     */
    bool UpdateUser(const std::string& userId, const User& updates);

    /**
     * Get user by ID.
     */
    std::optional<User> GetUser(const std::string& userId) const;

    /**
     * List all users.
     */
    std::vector<User> ListUsers() const;

    /**
     * Enable/disable user.
     */
    bool SetUserEnabled(const std::string& userId, bool enabled);

    // ========== Role Management ==========

    /**
     * Create a new role.
     */
    bool CreateRole(const Role& role);

    /**
     * Delete a role.
     */
    bool DeleteRole(const std::string& roleName);

    /**
     * Update role permissions.
     */
    bool UpdateRole(const std::string& roleName, const Role& updates);

    /**
     * Get role by name.
     */
    std::optional<Role> GetRole(const std::string& roleName) const;

    /**
     * List all roles.
     */
    std::vector<Role> ListRoles() const;

    /**
     * Assign role to user.
     */
    bool AssignRole(const std::string& userId, const std::string& roleName);

    /**
     * Revoke role from user.
     */
    bool RevokeRole(const std::string& userId, const std::string& roleName);

    // ========== Authentication ==========

    /**
     * Authenticate user with password.
     */
    AuthResult Authenticate(const std::string& identifier,
                            const std::string& password,
                            const std::string& sourceIp);

    /**
     * Validate MFA token.
     */
    bool ValidateMFA(const std::string& sessionId, const std::string& token);

    /**
     * Logout and invalidate session.
     */
    void Logout(const std::string& sessionId);

    /**
     * Refresh session expiry.
     */
    bool RefreshSession(const std::string& sessionId);

    /**
     * Get session information.
     */
    std::optional<Session> GetSession(const std::string& sessionId) const;

    // ========== Authorization ==========

    /**
     * Check if session has permission.
     */
    bool HasPermission(const std::string& sessionId, Permission required) const;

    /**
     * Get effective permissions for session.
     */
    Permission GetEffectivePermissions(const std::string& sessionId) const;

    /**
     * Check spending limit for user.
     */
    bool CheckSpendingLimit(const std::string& sessionId, int64_t amount) const;

    // ========== Configuration ==========

    /**
     * Set session timeout.
     */
    void SetSessionTimeout(std::chrono::seconds timeout);

    /**
     * Set password requirements.
     */
    struct PasswordPolicy {
        size_t minLength{12};
        bool requireUppercase{true};
        bool requireLowercase{true};
        bool requireDigit{true};
        bool requireSpecial{true};
        int maxAttempts{5};
        std::chrono::seconds lockoutDuration{std::chrono::minutes(30)};
    };
    void SetPasswordPolicy(const PasswordPolicy& policy);

    /**
     * Get builtin roles.
     */
    static std::vector<Role> GetBuiltinRoles();

private:
    RBAC() = default;
    ~RBAC();

    RBAC(const RBAC&) = delete;
    RBAC& operator=(const RBAC&) = delete;

    void CreateBuiltinRoles();
    std::string HashPassword(const std::string& password, const std::string& salt) const;
    std::string GenerateSalt() const;
    std::string GenerateSessionId() const;
    bool ValidatePassword(const std::string& password) const;
    void LoadState();
    void SaveState();

    mutable std::mutex m_mutex;
    std::string m_dataDir;
    bool m_initialized{false};

    std::map<std::string, User> m_users;
    std::map<std::string, Role> m_roles;
    std::map<std::string, Session> m_sessions;

    // Password storage: userId -> {salt, hash}
    std::map<std::string, std::pair<std::string, std::string>> m_passwords;

    // Failed login tracking: userId -> {count, lockUntil}
    std::map<std::string, std::pair<int, std::chrono::system_clock::time_point>> m_failedLogins;

    // Daily spending tracking: userId -> {date, totalSpent, txCount}
    std::map<std::string, std::tuple<std::string, int64_t, int>> m_dailySpending;

    std::chrono::seconds m_sessionTimeout{std::chrono::hours(8)};
    PasswordPolicy m_passwordPolicy;
};

/**
 * Helper to convert permission to string.
 */
std::string PermissionToString(Permission perm);
Permission StringToPermission(const std::string& str);

} // namespace institutional

#endif // INTCOIN_INSTITUTIONAL_RBAC_H
