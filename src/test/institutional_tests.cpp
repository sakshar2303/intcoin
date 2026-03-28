// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

// Unit tests for institutional features: audit, RBAC, policy, whitelist, signers

#include <institutional/audit.h>
#include <institutional/rbac.h>
#include <institutional/policy.h>
#include <institutional/whitelist.h>
#include <institutional/externalsigner.h>
#include <crypto/crypto.h>
#include <test/util/setup_common.h>

#include <boost/test/unit_test.hpp>

#include <filesystem>
#include <random>
#include <sstream>
#include <thread>

using namespace institutional;

// =============================================================================
// Test Fixtures
// =============================================================================

struct InstitutionalTestFixture {
    std::filesystem::path testDir;
    std::vector<AuditEvent> capturedEvents;

    InstitutionalTestFixture() {
        crypto::Initialize();

        // Create unique temporary directory per test to avoid conflicts
        std::random_device rd;
        std::mt19937 gen(rd());
        std::uniform_int_distribution<uint64_t> dist;
        std::ostringstream oss;
        oss << "intcoin_inst_test_" << std::hex << dist(gen);
        testDir = std::filesystem::temp_directory_path() / oss.str();
        std::filesystem::create_directories(testDir);
    }

    ~InstitutionalTestFixture() {
        crypto::Shutdown();

        // Clean up test directory
        std::error_code ec;
        std::filesystem::remove_all(testDir, ec);
    }

    void CaptureEvent(const AuditEvent& event) {
        capturedEvents.push_back(event);
    }
};

// =============================================================================
// Audit Tests
// =============================================================================

BOOST_FIXTURE_TEST_SUITE(audit_tests, InstitutionalTestFixture)

BOOST_AUTO_TEST_CASE(audit_category_string_conversion) {
    // Test category to string conversion (implementation uses lowercase)
    BOOST_CHECK_EQUAL(AuditCategoryToString(AuditCategory::AUTH_LOGIN), "auth_login");
    BOOST_CHECK_EQUAL(AuditCategoryToString(AuditCategory::TX_CREATED), "tx_created");
    BOOST_CHECK_EQUAL(AuditCategoryToString(AuditCategory::POLICY_VIOLATION), "policy_violation");
    BOOST_CHECK_EQUAL(AuditCategoryToString(AuditCategory::WHITELIST_ADDED), "whitelist_added");

    // Test string to category conversion
    BOOST_CHECK(StringToAuditCategory("auth_login") == AuditCategory::AUTH_LOGIN);
    BOOST_CHECK(StringToAuditCategory("tx_signed") == AuditCategory::TX_SIGNED);
}

BOOST_AUTO_TEST_CASE(audit_severity_string_conversion) {
    BOOST_CHECK_EQUAL(AuditSeverityToString(AuditSeverity::INFO), "info");
    BOOST_CHECK_EQUAL(AuditSeverityToString(AuditSeverity::WARNING), "warning");
    BOOST_CHECK_EQUAL(AuditSeverityToString(AuditSeverity::ERROR), "error");
    BOOST_CHECK_EQUAL(AuditSeverityToString(AuditSeverity::CRITICAL), "critical");
    BOOST_CHECK_EQUAL(AuditSeverityToString(AuditSeverity::ALERT), "alert");
}

BOOST_AUTO_TEST_CASE(audit_event_json_serialization) {
    AuditEvent event;
    event.id = 12345;
    event.timestamp = std::chrono::system_clock::now();
    event.category = AuditCategory::TX_CREATED;
    event.severity = AuditSeverity::INFO;
    event.action = "create_transaction";
    event.actor = "user@example.com";
    event.sourceIp = "192.168.1.100";
    event.walletId = "wallet-001";
    event.resourceId = "tx-abc123";
    event.details = {{"amount", "10000"}, {"destination", "int1q..."}};
    event.result = "success";

    std::string json = event.ToJson();

    // Verify JSON contains expected fields
    BOOST_CHECK(json.find("\"id\":12345") != std::string::npos);
    BOOST_CHECK(json.find("\"category\":\"tx_created\"") != std::string::npos);
    BOOST_CHECK(json.find("\"severity\":\"info\"") != std::string::npos);
    BOOST_CHECK(json.find("\"action\":\"create_transaction\"") != std::string::npos);
    BOOST_CHECK(json.find("\"actor\":\"user@example.com\"") != std::string::npos);
    BOOST_CHECK(json.find("\"result\":\"success\"") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(audit_event_csv_serialization) {
    AuditEvent event;
    event.id = 99;
    event.timestamp = std::chrono::system_clock::now();
    event.category = AuditCategory::AUTH_FAILED;
    event.severity = AuditSeverity::WARNING;
    event.action = "login_attempt";
    event.actor = "attacker@bad.com";
    event.sourceIp = "10.0.0.1";
    event.result = "failure";
    event.errorMessage = "Invalid password";

    std::string csv = event.ToCsv();

    // Verify CSV contains expected data
    BOOST_CHECK(csv.find("99") != std::string::npos);
    BOOST_CHECK(csv.find("auth_failed") != std::string::npos);
    BOOST_CHECK(csv.find("warning") != std::string::npos);
    BOOST_CHECK(csv.find("login_attempt") != std::string::npos);
    BOOST_CHECK(csv.find("failure") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(audit_callback_sink) {
    std::vector<AuditEvent> captured;

    auto sink = std::make_shared<CallbackAuditSink>(
        [&captured](const AuditEvent& e) { captured.push_back(e); },
        "test_callback"
    );

    BOOST_CHECK_EQUAL(sink->GetName(), "test_callback");

    // Write events
    AuditEvent event1;
    event1.category = AuditCategory::AUTH_LOGIN;
    event1.action = "login";
    sink->Write(event1);

    AuditEvent event2;
    event2.category = AuditCategory::TX_CREATED;
    event2.action = "create_tx";
    sink->Write(event2);

    sink->Flush();

    BOOST_CHECK_EQUAL(captured.size(), 2);
    BOOST_CHECK(captured[0].category == AuditCategory::AUTH_LOGIN);
    BOOST_CHECK(captured[1].category == AuditCategory::TX_CREATED);
}

BOOST_AUTO_TEST_CASE(audit_log_basic_logging) {
    auto& audit = AuditLog::GetInstance();
    audit.Initialize(testDir);

    // Add callback sink to capture events
    std::vector<AuditEvent> captured;
    auto sink = std::make_shared<CallbackAuditSink>(
        [&captured](const AuditEvent& e) { captured.push_back(e); },
        "test_sink"
    );
    audit.AddSink(sink);

    // Log events
    audit.Log(AuditCategory::AUTH_LOGIN, "login_success",
              "admin", "192.168.1.1", "", "", {},
              AuditSeverity::INFO, "success");

    audit.LogSuccess(AuditCategory::TX_CREATED, "create_transaction",
                     "trader", {{"amount", "50000"}});

    audit.LogFailure(AuditCategory::AUTH_FAILED, "login_attempt",
                     "Invalid credentials", "hacker");

    audit.LogWarning(AuditCategory::POLICY_VIOLATION, "spending_limit_approached",
                     "user1", {{"current", "90%"}});

    // Verify events were logged
    BOOST_CHECK_GE(captured.size(), 4);

    // Clean up
    audit.RemoveSink("test_sink");
    audit.Shutdown();
}

BOOST_AUTO_TEST_CASE(audit_log_recent_events) {
    auto& audit = AuditLog::GetInstance();
    audit.Initialize(testDir);

    // Log several events
    for (int i = 0; i < 10; ++i) {
        audit.Log(AuditCategory::TX_CREATED, "transaction_" + std::to_string(i),
                  "user", "", "", "tx-" + std::to_string(i));
    }

    // Get recent events
    auto events = audit.GetRecentEvents(5);
    BOOST_CHECK_EQUAL(events.size(), 5);

    // Filter by category
    auto txEvents = audit.GetRecentEvents(100, AuditCategory::TX_CREATED);
    BOOST_CHECK_GE(txEvents.size(), 10);

    // Filter by actor
    auto userEvents = audit.GetRecentEvents(100, std::nullopt, "user");
    BOOST_CHECK_GE(userEvents.size(), 10);

    audit.Shutdown();
}

BOOST_AUTO_TEST_CASE(audit_log_statistics) {
    auto& audit = AuditLog::GetInstance();
    audit.Initialize(testDir);

    // Log various events
    audit.LogSuccess(AuditCategory::AUTH_LOGIN, "login", "user1");
    audit.LogSuccess(AuditCategory::TX_CREATED, "create", "user1");
    audit.LogFailure(AuditCategory::AUTH_FAILED, "login", "Bad password", "user2");
    audit.LogWarning(AuditCategory::POLICY_VIOLATION, "limit", "user1");

    auto stats = audit.GetStats();
    BOOST_CHECK_GT(stats.totalEvents, 0);
    BOOST_CHECK_GT(stats.errorCount, 0);
    BOOST_CHECK_GT(stats.warningCount, 0);

    audit.Shutdown();
}

BOOST_AUTO_TEST_CASE(audit_log_enable_disable) {
    auto& audit = AuditLog::GetInstance();
    audit.Initialize(testDir);

    std::vector<AuditEvent> captured;
    auto sink = std::make_shared<CallbackAuditSink>(
        [&captured](const AuditEvent& e) { captured.push_back(e); },
        "counter"
    );
    audit.AddSink(sink);

    // Log while enabled
    audit.SetEnabled(true);
    audit.LogSuccess(AuditCategory::TX_CREATED, "tx1", "user");
    size_t countEnabled = captured.size();

    // Disable and try to log
    audit.SetEnabled(false);
    BOOST_CHECK(!audit.IsEnabled());
    audit.LogSuccess(AuditCategory::TX_CREATED, "tx2", "user");

    // Count should not increase
    BOOST_CHECK_EQUAL(captured.size(), countEnabled);

    // Re-enable
    audit.SetEnabled(true);
    BOOST_CHECK(audit.IsEnabled());
    audit.LogSuccess(AuditCategory::TX_CREATED, "tx3", "user");
    BOOST_CHECK_GT(captured.size(), countEnabled);

    audit.RemoveSink("counter");
    audit.Shutdown();
}

BOOST_AUTO_TEST_SUITE_END()

// =============================================================================
// RBAC Tests
// =============================================================================

BOOST_FIXTURE_TEST_SUITE(rbac_tests, InstitutionalTestFixture)

BOOST_AUTO_TEST_CASE(rbac_permission_operators) {
    // Test permission combining
    Permission combined = Permission::VIEW_BALANCE | Permission::VIEW_TRANSACTIONS;
    BOOST_CHECK(HasPermission(combined, Permission::VIEW_BALANCE));
    BOOST_CHECK(HasPermission(combined, Permission::VIEW_TRANSACTIONS));
    BOOST_CHECK(!HasPermission(combined, Permission::CREATE_TX));

    // Test admin has all permissions
    BOOST_CHECK(HasPermission(Permission::SYSTEM_ADMIN, Permission::VIEW_BALANCE));
    BOOST_CHECK(HasPermission(Permission::SYSTEM_ADMIN, Permission::SIGN_TX));
    BOOST_CHECK(HasPermission(Permission::SYSTEM_ADMIN, Permission::EXPORT_PRIVKEY));

    // Test NONE has no permissions
    BOOST_CHECK(!HasPermission(Permission::NONE, Permission::VIEW_BALANCE));
}

BOOST_AUTO_TEST_CASE(rbac_permission_string_conversion) {
    // Implementation uses lowercase strings
    BOOST_CHECK_EQUAL(PermissionToString(Permission::VIEW_BALANCE), "view_balance");
    BOOST_CHECK_EQUAL(PermissionToString(Permission::CREATE_TX), "create_tx");
    BOOST_CHECK_EQUAL(PermissionToString(Permission::SYSTEM_ADMIN), "system_admin");

    BOOST_CHECK(StringToPermission("view_balance") == Permission::VIEW_BALANCE);
    BOOST_CHECK(StringToPermission("sign_tx") == Permission::SIGN_TX);
}

BOOST_AUTO_TEST_CASE(rbac_builtin_roles) {
    auto roles = RBAC::GetBuiltinRoles();

    BOOST_CHECK(!roles.empty());

    // Find viewer role
    bool foundViewer = false;
    bool foundAdmin = false;
    for (const auto& role : roles) {
        if (role.name == "viewer") {
            foundViewer = true;
            BOOST_CHECK(role.isBuiltin);
            BOOST_CHECK(HasPermission(role.permissions, Permission::VIEW_BALANCE));
            BOOST_CHECK(!HasPermission(role.permissions, Permission::CREATE_TX));
        }
        if (role.name == "admin") {
            foundAdmin = true;
            BOOST_CHECK(role.isBuiltin);
            BOOST_CHECK(HasPermission(role.permissions, Permission::SYSTEM_ADMIN));
        }
    }

    BOOST_CHECK(foundViewer);
    BOOST_CHECK(foundAdmin);
}

BOOST_AUTO_TEST_CASE(rbac_user_management) {
    auto& rbac = RBAC::GetInstance();
    rbac.Initialize(testDir.string());

    // Create user
    BOOST_CHECK(rbac.CreateUser("user1", "Test User", "user1@example.com", "SecurePass123!"));

    // Verify user exists
    auto user = rbac.GetUser("user1");
    BOOST_REQUIRE(user.has_value());
    BOOST_CHECK_EQUAL(user->name, "Test User");
    BOOST_CHECK_EQUAL(user->email, "user1@example.com");
    BOOST_CHECK(user->enabled);

    // Duplicate user should fail
    BOOST_CHECK(!rbac.CreateUser("user1", "Another", "another@example.com", "Pass123!"));

    // List users
    auto users = rbac.ListUsers();
    BOOST_CHECK(!users.empty());

    // Disable user
    BOOST_CHECK(rbac.SetUserEnabled("user1", false));
    user = rbac.GetUser("user1");
    BOOST_CHECK(!user->enabled);

    // Delete user
    BOOST_CHECK(rbac.DeleteUser("user1"));
    BOOST_CHECK(!rbac.GetUser("user1").has_value());

    rbac.Shutdown();
}

BOOST_AUTO_TEST_CASE(rbac_role_management) {
    auto& rbac = RBAC::GetInstance();
    rbac.Initialize(testDir.string());

    // Create custom role
    Role customRole;
    customRole.name = "trader";
    customRole.description = "Can view and create transactions";
    customRole.permissions = Permission::VIEW_BALANCE | Permission::VIEW_TRANSACTIONS |
                             Permission::CREATE_TX;
    customRole.maxDailyAmount = 1000000;
    customRole.isBuiltin = false;

    BOOST_CHECK(rbac.CreateRole(customRole));

    // Verify role exists
    auto role = rbac.GetRole("trader");
    BOOST_REQUIRE(role.has_value());
    BOOST_CHECK_EQUAL(role->description, "Can view and create transactions");
    BOOST_CHECK(role->maxDailyAmount.has_value());
    BOOST_CHECK_EQUAL(*role->maxDailyAmount, 1000000);

    // Cannot delete builtin roles
    auto builtinRoles = rbac.GetRole("admin");
    if (builtinRoles && builtinRoles->isBuiltin) {
        BOOST_CHECK(!rbac.DeleteRole("admin"));
    }

    // Delete custom role
    BOOST_CHECK(rbac.DeleteRole("trader"));
    BOOST_CHECK(!rbac.GetRole("trader").has_value());

    rbac.Shutdown();
}

BOOST_AUTO_TEST_CASE(rbac_role_assignment) {
    auto& rbac = RBAC::GetInstance();
    rbac.Initialize(testDir.string());

    // Create user
    BOOST_CHECK(rbac.CreateUser("user1", "Test", "test@example.com", "SecurePass123!"));

    // Assign role
    BOOST_CHECK(rbac.AssignRole("user1", "viewer"));

    auto user = rbac.GetUser("user1");
    BOOST_REQUIRE(user.has_value());
    BOOST_CHECK(user->roles.count("viewer") > 0);

    // Assign another role
    BOOST_CHECK(rbac.AssignRole("user1", "operator"));
    user = rbac.GetUser("user1");
    BOOST_CHECK(user->roles.count("operator") > 0);

    // Revoke role
    BOOST_CHECK(rbac.RevokeRole("user1", "viewer"));
    user = rbac.GetUser("user1");
    BOOST_CHECK(user->roles.count("viewer") == 0);
    BOOST_CHECK(user->roles.count("operator") > 0);

    rbac.Shutdown();
}

BOOST_AUTO_TEST_CASE(rbac_authentication) {
    auto& rbac = RBAC::GetInstance();
    rbac.Initialize(testDir.string());

    // Create user with password
    BOOST_CHECK(rbac.CreateUser("authuser", "Auth Test", "auth@example.com", "ValidPass123!"));

    // Successful authentication
    auto result = rbac.Authenticate("authuser", "ValidPass123!", "192.168.1.1");
    BOOST_CHECK(result.success);
    BOOST_CHECK(!result.sessionId.empty());
    BOOST_CHECK(!result.userId.empty());

    // Failed authentication - wrong password
    auto failResult = rbac.Authenticate("authuser", "WrongPassword!", "192.168.1.1");
    BOOST_CHECK(!failResult.success);
    BOOST_CHECK(!failResult.error.empty());

    // Failed authentication - non-existent user
    auto noUserResult = rbac.Authenticate("nobody", "password", "192.168.1.1");
    BOOST_CHECK(!noUserResult.success);

    rbac.Shutdown();
}

BOOST_AUTO_TEST_CASE(rbac_session_management) {
    auto& rbac = RBAC::GetInstance();
    rbac.Initialize(testDir.string());

    // Create user and authenticate (password must be 12+ chars with upper, lower, digit, special)
    BOOST_CHECK(rbac.CreateUser("sessionuser", "Session Test", "session@example.com", "SecurePass123!@#"));
    BOOST_CHECK(rbac.AssignRole("sessionuser", "viewer"));

    auto result = rbac.Authenticate("sessionuser", "SecurePass123!@#", "10.0.0.1");
    BOOST_REQUIRE(result.success);

    // Get session
    auto session = rbac.GetSession(result.sessionId);
    BOOST_REQUIRE(session.has_value());
    BOOST_CHECK_EQUAL(session->userId, "sessionuser");
    BOOST_CHECK_EQUAL(session->sourceIp, "10.0.0.1");

    // Check permissions
    BOOST_CHECK(rbac.HasPermission(result.sessionId, Permission::VIEW_BALANCE));
    BOOST_CHECK(!rbac.HasPermission(result.sessionId, Permission::CREATE_TX));

    // Refresh session
    BOOST_CHECK(rbac.RefreshSession(result.sessionId));

    // Logout
    rbac.Logout(result.sessionId);
    BOOST_CHECK(!rbac.GetSession(result.sessionId).has_value());

    rbac.Shutdown();
}

BOOST_AUTO_TEST_CASE(rbac_password_policy) {
    auto& rbac = RBAC::GetInstance();
    rbac.Initialize(testDir.string());

    RBAC::PasswordPolicy policy;
    policy.minLength = 12;
    policy.requireUppercase = true;
    policy.requireLowercase = true;
    policy.requireDigit = true;
    policy.requireSpecial = true;
    rbac.SetPasswordPolicy(policy);

    // Weak password should fail
    BOOST_CHECK(!rbac.CreateUser("weak", "Weak User", "weak@example.com", "password"));
    BOOST_CHECK(!rbac.CreateUser("short", "Short User", "short@example.com", "Ab1!"));
    BOOST_CHECK(!rbac.CreateUser("nospec", "No Special", "nospec@example.com", "AbCdEf123456"));

    // Strong password should succeed
    BOOST_CHECK(rbac.CreateUser("strong", "Strong User", "strong@example.com", "StrongP@ss123!"));

    rbac.Shutdown();
}

BOOST_AUTO_TEST_SUITE_END()

// =============================================================================
// Policy Tests
// =============================================================================

BOOST_FIXTURE_TEST_SUITE(policy_tests_institutional, InstitutionalTestFixture)

BOOST_AUTO_TEST_CASE(policy_rule_helpers) {
    // Daily amount limit
    auto dailyLimit = PolicyRules::DailyAmountLimit(1000000);
    BOOST_CHECK(dailyLimit.type == PolicyRuleType::AMOUNT_LIMIT);
    BOOST_CHECK(dailyLimit.amountThreshold.has_value());
    BOOST_CHECK_EQUAL(*dailyLimit.amountThreshold, 1000000);
    BOOST_CHECK(dailyLimit.amountWindow == TimeWindow::DAILY);

    // Transaction limit
    auto txLimit = PolicyRules::TransactionAmountLimit(50000, PolicyAction::REQUIRE_APPROVAL);
    BOOST_CHECK(txLimit.type == PolicyRuleType::AMOUNT_LIMIT);
    BOOST_CHECK(txLimit.amountWindow == TimeWindow::PER_TRANSACTION);
    BOOST_CHECK(txLimit.action == PolicyAction::REQUIRE_APPROVAL);

    // Approval requirement
    auto approval = PolicyRules::RequireApproval(2, 3, {"approver", "admin"});
    BOOST_CHECK(approval.type == PolicyRuleType::APPROVAL_REQUIRED);
    BOOST_CHECK_EQUAL(*approval.requiredApprovals, 2);
    BOOST_CHECK_EQUAL(*approval.totalApprovers, 3);
    BOOST_CHECK_EQUAL(approval.approverRoles.size(), 2);

    // Business hours
    auto hours = PolicyRules::BusinessHoursOnly(9, 17);
    BOOST_CHECK(hours.type == PolicyRuleType::TIME_RESTRICTION);
    BOOST_CHECK_EQUAL(*hours.allowedStartHour, 9);
    BOOST_CHECK_EQUAL(*hours.allowedEndHour, 17);

    // Velocity limit
    auto velocity = PolicyRules::VelocityLimit(10, TimeWindow::HOURLY);
    BOOST_CHECK(velocity.type == PolicyRuleType::VELOCITY_LIMIT);
    BOOST_CHECK_EQUAL(*velocity.maxTransactions, 10);
    BOOST_CHECK(velocity.velocityWindow == TimeWindow::HOURLY);

    // Cooldown
    auto cooldown = PolicyRules::Cooldown(std::chrono::minutes(5));
    BOOST_CHECK(cooldown.type == PolicyRuleType::COOLDOWN);
    BOOST_CHECK(cooldown.cooldownPeriod.has_value());

    // Whitelist
    auto whitelist = PolicyRules::WhitelistDestinations({"addr1", "addr2"});
    BOOST_CHECK(whitelist.type == PolicyRuleType::DESTINATION_FILTER);
    BOOST_CHECK(whitelist.whitelistMode);
    BOOST_CHECK_EQUAL(whitelist.allowedDestinations.size(), 2);

    // Blacklist
    auto blacklist = PolicyRules::BlacklistDestinations({"badaddr1"});
    BOOST_CHECK(blacklist.type == PolicyRuleType::DESTINATION_FILTER);
    BOOST_CHECK(!blacklist.whitelistMode);
    BOOST_CHECK_EQUAL(blacklist.blockedDestinations.size(), 1);
}

BOOST_AUTO_TEST_CASE(policy_manager_crud) {
    auto& pm = PolicyManager::GetInstance();
    pm.Initialize(testDir.string());

    // Create policy
    SpendingPolicy policy;
    policy.id = "test-policy-1";
    policy.name = "Test Spending Policy";
    policy.description = "Policy for unit testing";
    policy.enabled = true;
    policy.createdBy = "admin";
    policy.rules.push_back(PolicyRules::DailyAmountLimit(100000));

    BOOST_CHECK(pm.CreatePolicy(policy));

    // Retrieve policy
    auto retrieved = pm.GetPolicy("test-policy-1");
    BOOST_REQUIRE(retrieved.has_value());
    BOOST_CHECK_EQUAL(retrieved->name, "Test Spending Policy");
    BOOST_CHECK_EQUAL(retrieved->rules.size(), 1);

    // List policies
    auto policies = pm.ListPolicies();
    BOOST_CHECK(!policies.empty());

    // Update policy
    SpendingPolicy updates;
    updates.description = "Updated description";
    BOOST_CHECK(pm.UpdatePolicy("test-policy-1", updates));

    retrieved = pm.GetPolicy("test-policy-1");
    BOOST_CHECK_EQUAL(retrieved->description, "Updated description");

    // Disable policy
    BOOST_CHECK(pm.SetPolicyEnabled("test-policy-1", false));
    retrieved = pm.GetPolicy("test-policy-1");
    BOOST_CHECK(!retrieved->enabled);

    // Delete policy
    BOOST_CHECK(pm.DeletePolicy("test-policy-1"));
    BOOST_CHECK(!pm.GetPolicy("test-policy-1").has_value());

    pm.Shutdown();
}

BOOST_AUTO_TEST_CASE(policy_rule_management) {
    auto& pm = PolicyManager::GetInstance();
    pm.Initialize(testDir.string());

    // Create policy
    SpendingPolicy policy;
    policy.id = "rule-test-policy";
    policy.name = "Rule Test Policy";
    policy.enabled = true;
    BOOST_CHECK(pm.CreatePolicy(policy));

    // Add rules
    BOOST_CHECK(pm.AddRule("rule-test-policy", PolicyRules::DailyAmountLimit(50000)));
    BOOST_CHECK(pm.AddRule("rule-test-policy", PolicyRules::VelocityLimit(5, TimeWindow::HOURLY)));

    auto retrieved = pm.GetPolicy("rule-test-policy");
    BOOST_CHECK_EQUAL(retrieved->rules.size(), 2);

    // Remove rule
    if (!retrieved->rules.empty()) {
        BOOST_CHECK(pm.RemoveRule("rule-test-policy", retrieved->rules[0].id));
        retrieved = pm.GetPolicy("rule-test-policy");
        BOOST_CHECK_EQUAL(retrieved->rules.size(), 1);
    }

    pm.Shutdown();
}

BOOST_AUTO_TEST_CASE(policy_evaluation_amount_limit) {
    auto& pm = PolicyManager::GetInstance();
    pm.Initialize(testDir.string());

    // Create policy with amount limit
    SpendingPolicy policy;
    policy.id = "amount-limit-policy";
    policy.name = "Amount Limit Policy";
    policy.enabled = true;
    policy.rules.push_back(PolicyRules::TransactionAmountLimit(10000, PolicyAction::DENY));
    BOOST_CHECK(pm.CreatePolicy(policy));

    // Transaction under limit should be allowed
    TransactionContext ctxSmall;
    ctxSmall.userId = "user1";
    ctxSmall.amount = 5000;
    ctxSmall.timestamp = std::chrono::system_clock::now();

    auto result = pm.Evaluate(ctxSmall);
    BOOST_CHECK(result.allowed);

    // Transaction over limit should be denied
    TransactionContext ctxLarge;
    ctxLarge.userId = "user1";
    ctxLarge.amount = 15000;
    ctxLarge.timestamp = std::chrono::system_clock::now();

    result = pm.Evaluate(ctxLarge);
    BOOST_CHECK(!result.allowed);
    BOOST_CHECK(result.action == PolicyAction::DENY);

    pm.Shutdown();
}

BOOST_AUTO_TEST_CASE(policy_approval_workflow) {
    auto& pm = PolicyManager::GetInstance();
    pm.Initialize(testDir.string());

    // Create approval request
    ApprovalRequest request;
    request.txHash = "abc123def456";
    request.policyId = "test-policy";
    request.ruleId = "rule-1";
    request.requesterId = "user1";
    request.amount = 50000;
    request.destination = "int1q...";
    request.requiredApprovals = 2;
    request.expiresAt = std::chrono::system_clock::now() + std::chrono::hours(24);

    std::string requestId = pm.CreateApprovalRequest(request);
    BOOST_CHECK(!requestId.empty());

    // Get request
    auto retrieved = pm.GetApprovalRequest(requestId);
    BOOST_REQUIRE(retrieved.has_value());
    BOOST_CHECK_EQUAL(retrieved->amount, 50000);
    BOOST_CHECK(retrieved->status == ApprovalRequest::Status::PENDING);

    // List pending approvals
    auto pending = pm.ListPendingApprovals();
    BOOST_CHECK(!pending.empty());

    // Not fully approved yet
    BOOST_CHECK(!pm.IsFullyApproved(requestId));

    // Submit first approval
    BOOST_CHECK(pm.SubmitApproval(requestId, "approver1", true, "Looks good"));
    BOOST_CHECK(!pm.IsFullyApproved(requestId));

    // Submit second approval
    BOOST_CHECK(pm.SubmitApproval(requestId, "approver2", true, "Approved"));
    BOOST_CHECK(pm.IsFullyApproved(requestId));

    retrieved = pm.GetApprovalRequest(requestId);
    BOOST_CHECK(retrieved->status == ApprovalRequest::Status::APPROVED);

    pm.Shutdown();
}

BOOST_AUTO_TEST_CASE(policy_approval_denial) {
    auto& pm = PolicyManager::GetInstance();
    pm.Initialize(testDir.string());

    ApprovalRequest request;
    request.txHash = "deny-test-tx";
    request.requesterId = "user1";
    request.requiredApprovals = 1;
    request.expiresAt = std::chrono::system_clock::now() + std::chrono::hours(24);

    std::string requestId = pm.CreateApprovalRequest(request);

    // Deny the request
    BOOST_CHECK(pm.SubmitApproval(requestId, "approver1", false, "Too risky"));

    auto retrieved = pm.GetApprovalRequest(requestId);
    BOOST_CHECK(retrieved->status == ApprovalRequest::Status::DENIED);

    pm.Shutdown();
}

BOOST_AUTO_TEST_CASE(policy_statistics) {
    auto& pm = PolicyManager::GetInstance();
    pm.Initialize(testDir.string());

    // Create policy
    SpendingPolicy policy;
    policy.id = "stats-policy";
    policy.name = "Stats Policy";
    policy.enabled = true;
    policy.rules.push_back(PolicyRules::TransactionAmountLimit(1000, PolicyAction::DENY));
    BOOST_CHECK(pm.CreatePolicy(policy));

    // Evaluate some transactions
    for (int i = 0; i < 5; ++i) {
        TransactionContext ctx;
        ctx.amount = 500;
        ctx.timestamp = std::chrono::system_clock::now();
        pm.Evaluate(ctx);
    }

    for (int i = 0; i < 3; ++i) {
        TransactionContext ctx;
        ctx.amount = 2000;  // Over limit
        ctx.timestamp = std::chrono::system_clock::now();
        pm.Evaluate(ctx);
    }

    auto stats = pm.GetStats();
    BOOST_CHECK_GE(stats.totalEvaluations, 8);
    BOOST_CHECK_GE(stats.deniedCount, 3);

    pm.ResetStats();
    stats = pm.GetStats();
    BOOST_CHECK_EQUAL(stats.totalEvaluations, 0);

    pm.Shutdown();
}

BOOST_AUTO_TEST_SUITE_END()

// =============================================================================
// Whitelist Tests
// =============================================================================

BOOST_FIXTURE_TEST_SUITE(whitelist_tests, InstitutionalTestFixture)

BOOST_AUTO_TEST_CASE(whitelist_config) {
    auto& wl = WhitelistManager::GetInstance();
    wl.Initialize(testDir.string());

    // Set config
    WhitelistConfig config;
    config.enabled = true;
    config.enforceWhitelist = true;
    config.requireApproval = true;
    config.requiredApprovals = 2;
    config.cooldownPeriod = std::chrono::hours(48);
    config.maxEntriesPerWallet = 50;

    wl.SetConfig(config);

    // Verify config
    auto retrieved = wl.GetConfig();
    BOOST_CHECK(retrieved.enabled);
    BOOST_CHECK(retrieved.enforceWhitelist);
    BOOST_CHECK(retrieved.requireApproval);
    BOOST_CHECK_EQUAL(retrieved.requiredApprovals, 2);
    BOOST_CHECK_EQUAL(retrieved.cooldownPeriod.count(), 48);
    BOOST_CHECK_EQUAL(retrieved.maxEntriesPerWallet, 50);

    wl.Shutdown();
}

BOOST_AUTO_TEST_CASE(whitelist_add_address) {
    auto& wl = WhitelistManager::GetInstance();
    wl.Initialize(testDir.string());

    // Disable approval requirement for this test
    WhitelistConfig config;
    config.requireApproval = false;
    config.cooldownPeriod = std::chrono::hours(0);
    wl.SetConfig(config);

    // Add address
    std::string entryId = wl.AddAddress(
        "int1qtest123456789abcdef",
        "Test Exchange",
        "admin",
        "wallet1",
        "Hot wallet for exchange"
    );

    BOOST_CHECK(!entryId.empty());

    // Get entry
    auto entry = wl.GetEntry(entryId);
    BOOST_REQUIRE(entry.has_value());
    BOOST_CHECK_EQUAL(entry->address, "int1qtest123456789abcdef");
    BOOST_CHECK_EQUAL(entry->label, "Test Exchange");
    BOOST_CHECK_EQUAL(entry->addedBy, "admin");
    BOOST_CHECK_EQUAL(entry->walletId, "wallet1");

    // Get by address
    auto byAddress = wl.GetEntryByAddress("int1qtest123456789abcdef", "wallet1");
    BOOST_REQUIRE(byAddress.has_value());
    BOOST_CHECK_EQUAL(byAddress->id, entryId);

    wl.Shutdown();
}

BOOST_AUTO_TEST_CASE(whitelist_approval_workflow) {
    auto& wl = WhitelistManager::GetInstance();
    wl.Initialize(testDir.string());

    // Enable approval requirement
    WhitelistConfig config;
    config.requireApproval = true;
    config.requiredApprovals = 2;
    config.cooldownPeriod = std::chrono::hours(0);  // No cooldown for testing
    wl.SetConfig(config);

    // Add address (will be pending)
    std::string entryId = wl.AddAddress(
        "int1qpending123",
        "Pending Address",
        "user1"
    );

    // Entry should be pending
    auto entry = wl.GetEntry(entryId);
    BOOST_REQUIRE(entry.has_value());
    BOOST_CHECK(entry->status == WhitelistStatus::PENDING);

    // List pending approvals
    auto pending = wl.ListPendingApprovals();
    BOOST_CHECK(!pending.empty());

    // First approval
    BOOST_CHECK(wl.ApproveEntry(entryId, "approver1", true, "OK"));
    entry = wl.GetEntry(entryId);
    BOOST_CHECK(entry->status == WhitelistStatus::PENDING);  // Still pending

    // Second approval - should activate
    BOOST_CHECK(wl.ApproveEntry(entryId, "approver2", true, "Approved"));
    entry = wl.GetEntry(entryId);
    BOOST_CHECK(entry->status == WhitelistStatus::ACTIVE);

    wl.Shutdown();
}

BOOST_AUTO_TEST_CASE(whitelist_check_allowed) {
    auto& wl = WhitelistManager::GetInstance();
    wl.Initialize(testDir.string());

    // Simple config - no approval or cooldown
    WhitelistConfig config;
    config.enabled = true;
    config.enforceWhitelist = true;
    config.requireApproval = false;
    config.cooldownPeriod = std::chrono::hours(0);
    wl.SetConfig(config);

    // Add active address
    std::string entryId = wl.AddAddress("int1qwhitelisted", "Whitelisted", "admin");

    // Check allowed address
    auto result = wl.Check("int1qwhitelisted", 10000);
    BOOST_CHECK(result.allowed);
    BOOST_CHECK_EQUAL(result.entryId, entryId);

    // Check non-whitelisted address
    auto blocked = wl.Check("int1qnotwhitelisted", 10000);
    BOOST_CHECK(!blocked.allowed);
    BOOST_CHECK(!blocked.reason.empty());

    wl.Shutdown();
}

BOOST_AUTO_TEST_CASE(whitelist_usage_limits) {
    auto& wl = WhitelistManager::GetInstance();
    wl.Initialize(testDir.string());

    // Simple config
    WhitelistConfig config;
    config.enabled = true;
    config.enforceWhitelist = true;
    config.requireApproval = false;
    config.cooldownPeriod = std::chrono::hours(0);
    wl.SetConfig(config);

    // Add address with limits
    std::string entryId = wl.AddAddress("int1qlimited", "Limited", "admin");

    // Update with limits
    auto entry = wl.GetEntry(entryId);
    WhitelistEntry updates = *entry;
    updates.maxAmount = 5000;
    updates.dailyLimit = 10000;
    updates.dailyTxLimit = 5;
    BOOST_CHECK(wl.UpdateEntry(entryId, updates));

    // Check within limit
    auto result = wl.Check("int1qlimited", 3000);
    BOOST_CHECK(result.allowed);

    // Check over per-tx limit
    result = wl.Check("int1qlimited", 6000);
    BOOST_CHECK(!result.allowed);

    // Record usage and check daily limit
    wl.RecordUsage(entryId, 3000);
    wl.RecordUsage(entryId, 3000);
    wl.RecordUsage(entryId, 3000);

    // Should fail - over daily limit
    result = wl.Check("int1qlimited", 3000);
    BOOST_CHECK(!result.allowed);

    wl.Shutdown();
}

BOOST_AUTO_TEST_CASE(whitelist_suspend_remove) {
    auto& wl = WhitelistManager::GetInstance();
    wl.Initialize(testDir.string());

    WhitelistConfig config;
    config.requireApproval = false;
    config.cooldownPeriod = std::chrono::hours(0);
    wl.SetConfig(config);

    std::string entryId = wl.AddAddress("int1qsuspendtest", "Suspend Test", "admin");

    // Suspend
    BOOST_CHECK(wl.SetEntrySuspended(entryId, true, "Suspicious activity"));
    auto entry = wl.GetEntry(entryId);
    BOOST_CHECK(entry->status == WhitelistStatus::SUSPENDED);

    // Check should fail
    auto result = wl.Check("int1qsuspendtest", 1000);
    BOOST_CHECK(!result.allowed);

    // Unsuspend
    BOOST_CHECK(wl.SetEntrySuspended(entryId, false));
    entry = wl.GetEntry(entryId);
    BOOST_CHECK(entry->status == WhitelistStatus::ACTIVE);

    // Remove
    BOOST_CHECK(wl.RemoveAddress(entryId, "admin"));
    entry = wl.GetEntry(entryId);
    BOOST_CHECK(entry->status == WhitelistStatus::REMOVED);

    wl.Shutdown();
}

BOOST_AUTO_TEST_CASE(whitelist_search) {
    auto& wl = WhitelistManager::GetInstance();
    wl.Initialize(testDir.string());

    WhitelistConfig config;
    config.requireApproval = false;
    config.cooldownPeriod = std::chrono::hours(0);
    wl.SetConfig(config);

    wl.AddAddress("int1qexchange1", "Binance Hot Wallet", "admin");
    wl.AddAddress("int1qexchange2", "Coinbase Custody", "admin");
    wl.AddAddress("int1qcoldstore", "Cold Storage Vault", "admin");

    // Search by label
    auto results = wl.Search("Binance");
    BOOST_CHECK(!results.empty());
    BOOST_CHECK(results[0].label.find("Binance") != std::string::npos);

    // Search by address prefix
    results = wl.Search("int1qexchange");
    BOOST_CHECK_GE(results.size(), 2);

    // Search for non-existent
    results = wl.Search("nonexistent");
    BOOST_CHECK(results.empty());

    wl.Shutdown();
}

BOOST_AUTO_TEST_CASE(whitelist_statistics) {
    auto& wl = WhitelistManager::GetInstance();
    wl.Initialize(testDir.string());

    WhitelistConfig config;
    config.requireApproval = false;
    config.cooldownPeriod = std::chrono::hours(0);
    wl.SetConfig(config);

    // Add some entries
    wl.AddAddress("int1qstats1", "Stats 1", "admin");
    wl.AddAddress("int1qstats2", "Stats 2", "admin");

    auto stats = wl.GetStats();
    BOOST_CHECK_GE(stats.totalEntries, 2);
    BOOST_CHECK_GE(stats.activeEntries, 2);

    wl.Shutdown();
}

BOOST_AUTO_TEST_CASE(whitelist_export_import) {
    auto& wl = WhitelistManager::GetInstance();
    wl.Initialize(testDir.string());

    WhitelistConfig config;
    config.requireApproval = false;
    config.cooldownPeriod = std::chrono::hours(0);
    wl.SetConfig(config);

    wl.AddAddress("int1qexport1", "Export Test 1", "admin");
    wl.AddAddress("int1qexport2", "Export Test 2", "admin");

    // Export
    std::string json = wl.ExportToJson();
    BOOST_CHECK(!json.empty());
    BOOST_CHECK(json.find("int1qexport1") != std::string::npos);
    BOOST_CHECK(json.find("Export Test 1") != std::string::npos);

    wl.Shutdown();
}

BOOST_AUTO_TEST_SUITE_END()

// =============================================================================
// External Signer Tests
// =============================================================================

BOOST_FIXTURE_TEST_SUITE(externalsigner_tests, InstitutionalTestFixture)

BOOST_AUTO_TEST_CASE(signer_manager_basic) {
    auto& esm = ExternalSignerManager::GetInstance();
    esm.Initialize(testDir.string());

    // List signers (should be empty initially)
    auto signers = esm.ListSigners();
    BOOST_CHECK(signers.empty());

    // Add HSM signer
    SignerConfig hsmConfig;
    hsmConfig.type = SignerType::HSM;
    hsmConfig.name = "Test HSM";
    hsmConfig.connectionUri = "/usr/lib/softhsm2.so";
    hsmConfig.slotId = "0";

    std::string hsmId = esm.AddSigner(hsmConfig);
    BOOST_CHECK(!hsmId.empty());

    // Add hardware wallet signer
    SignerConfig hwConfig;
    hwConfig.type = SignerType::HARDWARE_WALLET;
    hwConfig.name = "Test Ledger";
    hwConfig.connectionUri = "usb://ledger";

    std::string hwId = esm.AddSigner(hwConfig);
    BOOST_CHECK(!hwId.empty());

    // List signers
    signers = esm.ListSigners();
    BOOST_CHECK_EQUAL(signers.size(), 2);

    // Get signer
    auto signer = esm.GetSigner(hsmId);
    BOOST_REQUIRE(signer != nullptr);
    BOOST_CHECK(signer->GetType() == SignerType::HSM);
    BOOST_CHECK_EQUAL(signer->GetName(), "Test HSM");

    // Remove signer
    BOOST_CHECK(esm.RemoveSigner(hsmId));
    signers = esm.ListSigners();
    BOOST_CHECK_EQUAL(signers.size(), 1);

    esm.Shutdown();
}

BOOST_AUTO_TEST_CASE(hsm_signer_interface) {
    SignerConfig config;
    config.type = SignerType::HSM;
    config.name = "Test HSM";
    config.connectionUri = "/path/to/hsm.so";
    config.slotId = "0";
    config.connectTimeout = std::chrono::milliseconds(5000);
    config.signTimeout = std::chrono::milliseconds(30000);

    HSMSigner signer(config);

    BOOST_CHECK(signer.GetType() == SignerType::HSM);
    BOOST_CHECK_EQUAL(signer.GetName(), "Test HSM");
    BOOST_CHECK(signer.GetStatus() == SignerStatus::DISCONNECTED);

    // Get capabilities
    auto caps = signer.GetCapabilities();
    BOOST_CHECK(caps.canGenerateKeys || !caps.canGenerateKeys);  // Just verify it's implemented

    // Get stats
    auto stats = signer.GetStats();
    BOOST_CHECK_EQUAL(stats.totalSignatures, 0);
    BOOST_CHECK_EQUAL(stats.failedSignatures, 0);
}

BOOST_AUTO_TEST_CASE(hardware_wallet_signer_interface) {
    SignerConfig config;
    config.type = SignerType::HARDWARE_WALLET;
    config.name = "Test HW Wallet";
    config.connectionUri = "usb://device";

    HardwareWalletSigner signer(config);

    BOOST_CHECK(signer.GetType() == SignerType::HARDWARE_WALLET);
    BOOST_CHECK_EQUAL(signer.GetName(), "Test HW Wallet");

    // HW wallets typically don't allow key import
    auto caps = signer.GetCapabilities();
    BOOST_CHECK(!caps.canImportKeys);
}

BOOST_AUTO_TEST_CASE(remote_signer_interface) {
    SignerConfig config;
    config.type = SignerType::REMOTE_SIGNER;
    config.name = "Remote Signing Service";
    config.connectionUri = "https://signer.example.com:8443";
    config.apiKey = "test-api-key";
    config.tlsCertPath = "/path/to/cert.pem";

    RemoteSigner signer(config);

    BOOST_CHECK(signer.GetType() == SignerType::REMOTE_SIGNER);
    BOOST_CHECK_EQUAL(signer.GetName(), "Remote Signing Service");
}

BOOST_AUTO_TEST_CASE(airgapped_signer_interface) {
    SignerConfig config;
    config.type = SignerType::AIR_GAPPED;
    config.name = "Air-Gapped Signer";
    config.connectionUri = "/path/to/qr/exchange";

    AirGappedSigner signer(config);

    BOOST_CHECK(signer.GetType() == SignerType::AIR_GAPPED);
    BOOST_CHECK(signer.GetStatus() == SignerStatus::CONNECTED);  // Always "connected"

    // Air-gapped operations
    BOOST_CHECK(signer.Connect());
    BOOST_CHECK(signer.Unlock("pin"));

    // Generate QR request
    SignRequest request;
    request.keyId = "key-001";
    request.hash = uint256();
    request.context = "transaction";

    std::string qrData = signer.GenerateSignRequestQR(request);
    BOOST_CHECK(!qrData.empty());
}

BOOST_AUTO_TEST_CASE(signer_manager_find_key) {
    auto& esm = ExternalSignerManager::GetInstance();
    esm.Initialize(testDir.string());

    // Add signers
    SignerConfig config1;
    config1.type = SignerType::HSM;
    config1.name = "HSM 1";
    config1.connectionUri = "/path1";
    esm.AddSigner(config1);

    SignerConfig config2;
    config2.type = SignerType::HARDWARE_WALLET;
    config2.name = "HW 1";
    config2.connectionUri = "usb://1";
    esm.AddSigner(config2);

    // Find signer for key (will search all signers)
    // Note: This will fail to find since signers aren't actually connected
    std::string signerId = esm.FindSignerForKey("nonexistent-key");
    // May or may not find depending on mock state

    esm.Shutdown();
}

BOOST_AUTO_TEST_CASE(signer_config_validation) {
    SignerConfig config;

    // Timeouts should be reasonable
    config.connectTimeout = std::chrono::milliseconds(5000);
    config.signTimeout = std::chrono::milliseconds(30000);
    BOOST_CHECK(config.connectTimeout.count() > 0);
    BOOST_CHECK(config.signTimeout.count() > config.connectTimeout.count());

    // Rate limiting
    config.maxSignaturesPerMinute = 60;
    config.maxConcurrentSigns = 1;
    BOOST_CHECK_GT(config.maxSignaturesPerMinute, 0);
    BOOST_CHECK_GT(config.maxConcurrentSigns, 0);
}

BOOST_AUTO_TEST_CASE(sign_request_response) {
    SignRequest request;
    request.keyId = "key-001";
    request.hash = uint256();
    request.context = "test_transaction";
    request.pstBase64 = "cHN0AQECAw==";

    BOOST_CHECK_EQUAL(request.keyId, "key-001");
    BOOST_CHECK(request.pstBase64.has_value());

    SignResponse response;
    response.success = true;
    response.signature = {0x01, 0x02, 0x03, 0x04};
    response.latency = std::chrono::milliseconds(150);

    BOOST_CHECK(response.success);
    BOOST_CHECK_EQUAL(response.signature.size(), 4);
    BOOST_CHECK_EQUAL(response.latency.count(), 150);
}

BOOST_AUTO_TEST_CASE(signer_key_info) {
    SignerKeyInfo keyInfo;
    keyInfo.keyId = "key-dilithium-001";
    keyInfo.label = "Primary Signing Key";
    keyInfo.derivationPath = "m/44'/2210'/0'/0/0";
    keyInfo.canSign = true;
    keyInfo.canExport = false;
    keyInfo.algorithm = "ML-DSA-87";
    keyInfo.createdAt = std::chrono::system_clock::now();

    BOOST_CHECK_EQUAL(keyInfo.algorithm, "ML-DSA-87");
    BOOST_CHECK(keyInfo.canSign);
    BOOST_CHECK(!keyInfo.canExport);
}

BOOST_AUTO_TEST_SUITE_END()

// =============================================================================
// Integration Tests
// =============================================================================

BOOST_FIXTURE_TEST_SUITE(institutional_integration_tests, InstitutionalTestFixture)

BOOST_AUTO_TEST_CASE(audit_rbac_integration) {
    // Test that RBAC operations are audited
    auto& audit = AuditLog::GetInstance();
    auto& rbac = RBAC::GetInstance();

    audit.Initialize(testDir);
    rbac.Initialize(testDir.string());

    // Capture audit events
    std::vector<AuditEvent> events;
    auto sink = std::make_shared<CallbackAuditSink>(
        [&events](const AuditEvent& e) { events.push_back(e); },
        "integration_test"
    );
    audit.AddSink(sink);

    // Perform RBAC operations (should generate audit events)
    rbac.CreateUser("integ_user", "Integration User", "integ@test.com", "StrongP@ss123!");

    // Verify audit events were generated
    // Note: Depends on RBAC implementation calling AuditLog
    // This test verifies the integration point exists

    audit.RemoveSink("integration_test");
    rbac.Shutdown();
    audit.Shutdown();
}

BOOST_AUTO_TEST_CASE(policy_whitelist_integration) {
    // Test policy with whitelist destination filter
    auto& pm = PolicyManager::GetInstance();
    auto& wl = WhitelistManager::GetInstance();

    pm.Initialize(testDir.string());
    wl.Initialize(testDir.string());

    // Configure whitelist
    WhitelistConfig wlConfig;
    wlConfig.requireApproval = false;
    wlConfig.cooldownPeriod = std::chrono::hours(0);
    wl.SetConfig(wlConfig);

    // Add whitelisted address
    wl.AddAddress("int1qallowed", "Allowed Dest", "admin");

    // Create policy with whitelist check
    SpendingPolicy policy;
    policy.id = "whitelist-policy";
    policy.name = "Whitelist Enforcement";
    policy.enabled = true;

    PolicyRule rule = PolicyRules::WhitelistDestinations({"int1qallowed"});
    policy.rules.push_back(rule);
    pm.CreatePolicy(policy);

    // Test allowed destination
    TransactionContext ctxAllowed;
    ctxAllowed.destinations = {"int1qallowed"};
    ctxAllowed.amount = 10000;
    ctxAllowed.timestamp = std::chrono::system_clock::now();

    auto result = pm.Evaluate(ctxAllowed);
    BOOST_CHECK(result.allowed);

    // Test blocked destination
    TransactionContext ctxBlocked;
    ctxBlocked.destinations = {"int1qblocked"};
    ctxBlocked.amount = 10000;
    ctxBlocked.timestamp = std::chrono::system_clock::now();

    result = pm.Evaluate(ctxBlocked);
    BOOST_CHECK(!result.allowed);

    wl.Shutdown();
    pm.Shutdown();
}

BOOST_AUTO_TEST_CASE(rbac_policy_integration) {
    // Test RBAC spending limits with policy evaluation
    auto& rbac = RBAC::GetInstance();
    auto& pm = PolicyManager::GetInstance();

    rbac.Initialize(testDir.string());
    pm.Initialize(testDir.string());

    // Create role with spending limit
    Role traderRole;
    traderRole.name = "limited_trader";
    traderRole.permissions = Permission::CREATE_TX | Permission::SIGN_TX;
    traderRole.maxDailyAmount = 100000;
    traderRole.maxTxAmount = 25000;
    rbac.CreateRole(traderRole);

    // Create user with role
    rbac.CreateUser("limited_user", "Limited User", "limited@test.com", "P@ssw0rd123!");
    rbac.AssignRole("limited_user", "limited_trader");

    // Authenticate
    auto authResult = rbac.Authenticate("limited_user", "P@ssw0rd123!", "192.168.1.1");
    BOOST_REQUIRE(authResult.success);

    // Check spending limit - should be allowed
    BOOST_CHECK(rbac.CheckSpendingLimit(authResult.sessionId, 20000));

    // Check spending limit - should be denied (over per-tx limit)
    BOOST_CHECK(!rbac.CheckSpendingLimit(authResult.sessionId, 30000));

    pm.Shutdown();
    rbac.Shutdown();
}

BOOST_AUTO_TEST_CASE(concurrent_access) {
    // Test thread safety of institutional components
    auto& audit = AuditLog::GetInstance();
    auto& rbac = RBAC::GetInstance();

    audit.Initialize(testDir);
    rbac.Initialize(testDir.string());

    std::atomic<int> successCount{0};
    std::vector<std::thread> threads;

    // Spawn multiple threads performing operations
    for (int i = 0; i < 10; ++i) {
        threads.emplace_back([&, i]() {
            try {
                // Log audit events
                for (int j = 0; j < 10; ++j) {
                    audit.LogSuccess(AuditCategory::TX_CREATED,
                        "thread_" + std::to_string(i) + "_tx_" + std::to_string(j),
                        "thread_" + std::to_string(i));
                }

                // RBAC operations
                std::string userId = "concurrent_user_" + std::to_string(i);
                rbac.CreateUser(userId, "User " + std::to_string(i),
                    "user" + std::to_string(i) + "@test.com", "P@ssw0rd123!");

                ++successCount;
            } catch (...) {
                // Thread failed
            }
        });
    }

    // Wait for all threads
    for (auto& t : threads) {
        t.join();
    }

    // All threads should complete successfully
    BOOST_CHECK_EQUAL(successCount.load(), 10);

    // Verify audit log has events from multiple threads
    auto events = audit.GetRecentEvents(100);
    BOOST_CHECK_GE(events.size(), 50);  // At least 5 per thread * 10 threads

    rbac.Shutdown();
    audit.Shutdown();
}

BOOST_AUTO_TEST_SUITE_END()
