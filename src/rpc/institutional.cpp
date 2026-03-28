// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <institutional/audit.h>
#include <institutional/rbac.h>
#include <institutional/policy.h>
#include <institutional/whitelist.h>
#include <institutional/externalsigner.h>

#include <rpc/server.h>
#include <rpc/util.h>

namespace rpc {

// ========== Audit RPC Commands ==========

static JSONValue getauditlog(const JSONRPCRequest& request) {
    size_t count = 100;
    if (request.params.size() > 0 && !request.params[0].isNull()) {
        count = static_cast<size_t>(request.params[0].getInt());
    }

    std::optional<institutional::AuditCategory> categoryFilter;
    if (request.params.size() > 1 && !request.params[1].isNull()) {
        categoryFilter = institutional::StringToAuditCategory(request.params[1].getString());
    }

    std::optional<std::string> actorFilter;
    if (request.params.size() > 2 && !request.params[2].isNull()) {
        actorFilter = request.params[2].getString();
    }

    auto& audit = institutional::AuditLog::GetInstance();
    auto events = audit.GetRecentEvents(count, categoryFilter, actorFilter);

    JSONArray result;
    for (const auto& event : events) {
        JSONObject entry;
        entry.emplace_back("id", JSONValue(static_cast<int64_t>(event.id)));
        entry.emplace_back("category", JSONValue(institutional::AuditCategoryToString(event.category)));
        entry.emplace_back("severity", JSONValue(institutional::AuditSeverityToString(event.severity)));
        entry.emplace_back("action", JSONValue(event.action));
        entry.emplace_back("actor", JSONValue(event.actor));
        entry.emplace_back("source_ip", JSONValue(event.sourceIp));
        entry.emplace_back("wallet_id", JSONValue(event.walletId));
        entry.emplace_back("resource_id", JSONValue(event.resourceId));
        entry.emplace_back("result", JSONValue(event.result));
        if (!event.errorMessage.empty()) {
            entry.emplace_back("error", JSONValue(event.errorMessage));
        }

        JSONObject details;
        for (const auto& [key, value] : event.details) {
            details.emplace_back(key, JSONValue(value));
        }
        entry.emplace_back("details", JSONValue(std::move(details)));

        result.push_back(JSONValue(std::move(entry)));
    }

    return JSONValue(std::move(result));
}

static JSONValue getauditstats(const JSONRPCRequest& request) {
    auto& audit = institutional::AuditLog::GetInstance();
    auto stats = audit.GetStats();

    JSONObject result;
    result.emplace_back("total_events", JSONValue(static_cast<int64_t>(stats.totalEvents)));
    result.emplace_back("error_count", JSONValue(static_cast<int64_t>(stats.errorCount)));
    result.emplace_back("warning_count", JSONValue(static_cast<int64_t>(stats.warningCount)));
    result.emplace_back("enabled", JSONValue(audit.IsEnabled()));

    return JSONValue(std::move(result));
}

// ========== RBAC RPC Commands ==========

static JSONValue rbac_createuser(const JSONRPCRequest& request) {
    if (request.params.size() < 4) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing required parameters");
    }

    auto& rbac = institutional::RBAC::GetInstance();
    bool success = rbac.CreateUser(
        request.params[0].getString(),
        request.params[1].getString(),
        request.params[2].getString(),
        request.params[3].getString()
    );

    return JSONValue(success);
}

static JSONValue rbac_listusers(const JSONRPCRequest& request) {
    auto& rbac = institutional::RBAC::GetInstance();
    auto users = rbac.ListUsers();

    JSONArray result;
    for (const auto& user : users) {
        JSONObject entry;
        entry.emplace_back("id", JSONValue(user.id));
        entry.emplace_back("name", JSONValue(user.name));
        entry.emplace_back("email", JSONValue(user.email));
        entry.emplace_back("enabled", JSONValue(user.enabled));
        entry.emplace_back("mfa_enabled", JSONValue(user.mfaEnabled));

        JSONArray roles;
        for (const auto& role : user.roles) {
            roles.push_back(JSONValue(role));
        }
        entry.emplace_back("roles", JSONValue(std::move(roles)));

        result.push_back(JSONValue(std::move(entry)));
    }

    return JSONValue(std::move(result));
}

static JSONValue rbac_listroles(const JSONRPCRequest& request) {
    auto& rbac = institutional::RBAC::GetInstance();
    auto roles = rbac.ListRoles();

    JSONArray result;
    for (const auto& role : roles) {
        JSONObject entry;
        entry.emplace_back("name", JSONValue(role.name));
        entry.emplace_back("description", JSONValue(role.description));
        entry.emplace_back("builtin", JSONValue(role.isBuiltin));
        entry.emplace_back("permissions", JSONValue(institutional::PermissionToString(role.permissions)));

        if (role.maxDailyAmount) {
            entry.emplace_back("max_daily_amount", JSONValue(*role.maxDailyAmount));
        }
        if (role.maxTxAmount) {
            entry.emplace_back("max_tx_amount", JSONValue(*role.maxTxAmount));
        }

        result.push_back(JSONValue(std::move(entry)));
    }

    return JSONValue(std::move(result));
}

static JSONValue rbac_assignrole(const JSONRPCRequest& request) {
    if (request.params.size() < 2) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing required parameters");
    }

    auto& rbac = institutional::RBAC::GetInstance();
    bool success = rbac.AssignRole(
        request.params[0].getString(),
        request.params[1].getString()
    );

    return JSONValue(success);
}

// ========== Policy RPC Commands ==========

static JSONValue policy_list(const JSONRPCRequest& request) {
    auto& pm = institutional::PolicyManager::GetInstance();
    auto policies = pm.ListPolicies();

    JSONArray result;
    for (const auto& policy : policies) {
        JSONObject entry;
        entry.emplace_back("id", JSONValue(policy.id));
        entry.emplace_back("name", JSONValue(policy.name));
        entry.emplace_back("description", JSONValue(policy.description));
        entry.emplace_back("enabled", JSONValue(policy.enabled));
        entry.emplace_back("rules_count", JSONValue(static_cast<int64_t>(policy.rules.size())));
        entry.emplace_back("created_by", JSONValue(policy.createdBy));

        result.push_back(JSONValue(std::move(entry)));
    }

    return JSONValue(std::move(result));
}

static JSONValue policy_evaluate(const JSONRPCRequest& request) {
    if (request.params.size() < 2) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing required parameters");
    }

    institutional::TransactionContext ctx;
    ctx.amount = request.params[0].getInt();
    ctx.destinations.push_back(request.params[1].getString());
    ctx.timestamp = std::chrono::system_clock::now();

    if (request.params.size() > 2 && !request.params[2].isNull()) {
        ctx.userId = request.params[2].getString();
    }
    if (request.params.size() > 3 && !request.params[3].isNull()) {
        ctx.walletId = request.params[3].getString();
    }

    auto& pm = institutional::PolicyManager::GetInstance();
    auto eval = pm.Evaluate(ctx);

    JSONObject result;
    result.emplace_back("allowed", JSONValue(eval.allowed));

    std::string actionStr;
    switch (eval.action) {
        case institutional::PolicyAction::ALLOW: actionStr = "allow"; break;
        case institutional::PolicyAction::DENY: actionStr = "deny"; break;
        case institutional::PolicyAction::REQUIRE_APPROVAL: actionStr = "require_approval"; break;
        case institutional::PolicyAction::ALERT: actionStr = "alert"; break;
    }
    result.emplace_back("action", JSONValue(actionStr));
    result.emplace_back("message", JSONValue(eval.message));

    if (!eval.triggeredPolicyId.empty()) {
        result.emplace_back("triggered_policy", JSONValue(eval.triggeredPolicyId));
        result.emplace_back("triggered_rule", JSONValue(eval.triggeredRuleId));
    }

    return JSONValue(std::move(result));
}

static JSONValue policy_pendingapprovals(const JSONRPCRequest& request) {
    std::string approverId;
    if (request.params.size() > 0 && !request.params[0].isNull()) {
        approverId = request.params[0].getString();
    }

    auto& pm = institutional::PolicyManager::GetInstance();
    auto pending = pm.ListPendingApprovals(approverId);

    JSONArray result;
    for (const auto& req : pending) {
        JSONObject entry;
        entry.emplace_back("id", JSONValue(req.id));
        entry.emplace_back("amount", JSONValue(req.amount));
        entry.emplace_back("destination", JSONValue(req.destination));
        entry.emplace_back("requester", JSONValue(req.requesterId));
        entry.emplace_back("approvals", JSONValue(req.currentApprovals));
        entry.emplace_back("required", JSONValue(req.requiredApprovals));

        result.push_back(JSONValue(std::move(entry)));
    }

    return JSONValue(std::move(result));
}

static JSONValue policy_approve(const JSONRPCRequest& request) {
    if (request.params.size() < 3) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing required parameters");
    }

    std::string comment;
    if (request.params.size() > 3 && !request.params[3].isNull()) {
        comment = request.params[3].getString();
    }

    auto& pm = institutional::PolicyManager::GetInstance();
    bool success = pm.SubmitApproval(
        request.params[0].getString(),
        request.params[1].getString(),
        request.params[2].getBool(),
        comment
    );

    return JSONValue(success);
}

// ========== Whitelist RPC Commands ==========

static JSONValue whitelist_add(const JSONRPCRequest& request) {
    if (request.params.size() < 3) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing required parameters");
    }

    std::string walletId;
    if (request.params.size() > 3 && !request.params[3].isNull()) {
        walletId = request.params[3].getString();
    }

    std::string description;
    if (request.params.size() > 4 && !request.params[4].isNull()) {
        description = request.params[4].getString();
    }

    auto& wl = institutional::WhitelistManager::GetInstance();
    std::string entryId = wl.AddAddress(
        request.params[0].getString(),
        request.params[1].getString(),
        request.params[2].getString(),
        walletId,
        description
    );

    return JSONValue(entryId);
}

static JSONValue whitelist_list(const JSONRPCRequest& request) {
    std::string walletId;
    if (request.params.size() > 0 && !request.params[0].isNull()) {
        walletId = request.params[0].getString();
    }

    auto& wl = institutional::WhitelistManager::GetInstance();
    auto entries = wl.ListEntries(walletId);

    JSONArray result;
    for (const auto& entry : entries) {
        JSONObject obj;
        obj.emplace_back("id", JSONValue(entry.id));
        obj.emplace_back("address", JSONValue(entry.address));
        obj.emplace_back("label", JSONValue(entry.label));

        std::string statusStr;
        switch (entry.status) {
            case institutional::WhitelistStatus::PENDING: statusStr = "pending"; break;
            case institutional::WhitelistStatus::ACTIVE: statusStr = "active"; break;
            case institutional::WhitelistStatus::SUSPENDED: statusStr = "suspended"; break;
            case institutional::WhitelistStatus::REMOVED: statusStr = "removed"; break;
        }
        obj.emplace_back("status", JSONValue(statusStr));
        obj.emplace_back("added_by", JSONValue(entry.addedBy));

        result.push_back(JSONValue(std::move(obj)));
    }

    return JSONValue(std::move(result));
}

static JSONValue whitelist_check(const JSONRPCRequest& request) {
    if (request.params.size() < 2) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing required parameters");
    }

    std::string walletId;
    if (request.params.size() > 2 && !request.params[2].isNull()) {
        walletId = request.params[2].getString();
    }

    auto& wl = institutional::WhitelistManager::GetInstance();
    auto check = wl.Check(
        request.params[0].getString(),
        request.params[1].getInt(),
        walletId
    );

    JSONObject result;
    result.emplace_back("allowed", JSONValue(check.allowed));
    result.emplace_back("reason", JSONValue(check.reason));
    result.emplace_back("pending_approval", JSONValue(check.pendingApproval));
    result.emplace_back("in_cooldown", JSONValue(check.inCooldown));

    if (check.remainingDailyLimit) {
        result.emplace_back("remaining_daily_limit", JSONValue(*check.remainingDailyLimit));
    }

    return JSONValue(std::move(result));
}

// ========== External Signer RPC Commands ==========

static JSONValue signer_list(const JSONRPCRequest& request) {
    auto& esm = institutional::ExternalSignerManager::GetInstance();
    auto signers = esm.ListSigners();

    JSONArray result;
    for (const auto& [id, signer] : signers) {
        JSONObject entry;
        entry.emplace_back("id", JSONValue(id));
        entry.emplace_back("name", JSONValue(signer->GetName()));

        std::string typeStr;
        switch (signer->GetType()) {
            case institutional::SignerType::HSM: typeStr = "hsm"; break;
            case institutional::SignerType::HARDWARE_WALLET: typeStr = "hardware_wallet"; break;
            case institutional::SignerType::REMOTE_SIGNER: typeStr = "remote"; break;
            case institutional::SignerType::AIR_GAPPED: typeStr = "air_gapped"; break;
        }
        entry.emplace_back("type", JSONValue(typeStr));

        std::string statusStr;
        switch (signer->GetStatus()) {
            case institutional::SignerStatus::DISCONNECTED: statusStr = "disconnected"; break;
            case institutional::SignerStatus::CONNECTING: statusStr = "connecting"; break;
            case institutional::SignerStatus::CONNECTED: statusStr = "connected"; break;
            case institutional::SignerStatus::BUSY: statusStr = "busy"; break;
            case institutional::SignerStatus::ERROR: statusStr = "error"; break;
            case institutional::SignerStatus::LOCKED: statusStr = "locked"; break;
        }
        entry.emplace_back("status", JSONValue(statusStr));

        result.push_back(JSONValue(std::move(entry)));
    }

    return JSONValue(std::move(result));
}

static JSONValue signer_enumeratekeys(const JSONRPCRequest& request) {
    if (request.params.size() < 1 || request.params[0].isNull()) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMS, "Missing signer ID");
    }

    auto& esm = institutional::ExternalSignerManager::GetInstance();
    auto signer = esm.GetSigner(request.params[0].getString());

    if (!signer) {
        throw JSONRPCError(RPCErrorCode::INVALID_PARAMETER, "Signer not found");
    }

    auto keys = signer->EnumerateKeys();

    JSONArray result;
    for (const auto& key : keys) {
        JSONObject entry;
        entry.emplace_back("key_id", JSONValue(key.keyId));
        entry.emplace_back("label", JSONValue(key.label));
        entry.emplace_back("derivation_path", JSONValue(key.derivationPath));
        entry.emplace_back("algorithm", JSONValue(key.algorithm));
        entry.emplace_back("can_sign", JSONValue(key.canSign));
        entry.emplace_back("can_export", JSONValue(key.canExport));

        result.push_back(JSONValue(std::move(entry)));
    }

    return JSONValue(std::move(result));
}

// Register RPC commands
void RegisterInstitutionalRPCCommands(RPCServer& server) {
    std::vector<RPCCommand> commands = {
        // Audit
        {
            "getauditlog",
            RPCCategory::UTIL,
            "Get recent audit log entries.",
            {
                {"count", RPCArg::Type::NUM, RPCArg::Flags::OPT, "Number of entries (default 100)"},
                {"category", RPCArg::Type::STR, RPCArg::Flags::OPT, "Filter by category"},
                {"actor", RPCArg::Type::STR, RPCArg::Flags::OPT, "Filter by actor"},
            },
            {RPCResult::Type::ARR, "audit events"},
            {"getauditlog", "getauditlog 50 \"tx_created\""},
            getauditlog
        },
        {
            "getauditstats",
            RPCCategory::UTIL,
            "Get audit log statistics.",
            {},
            {RPCResult::Type::OBJ, "stats"},
            {"getauditstats"},
            getauditstats
        },
        // RBAC
        {
            "rbac_createuser",
            RPCCategory::WALLET,
            "Create a new RBAC user.",
            {
                {"userid", RPCArg::Type::STR, RPCArg::Flags::NONE, "Unique user identifier"},
                {"name", RPCArg::Type::STR, RPCArg::Flags::NONE, "Display name"},
                {"email", RPCArg::Type::STR, RPCArg::Flags::NONE, "Email address"},
                {"password", RPCArg::Type::STR, RPCArg::Flags::NONE, "Password"},
            },
            {RPCResult::Type::BOOL, "success"},
            {"rbac_createuser \"alice\" \"Alice\" \"alice@example.com\" \"password123!\""},
            rbac_createuser
        },
        {
            "rbac_listusers",
            RPCCategory::WALLET,
            "List all RBAC users.",
            {},
            {RPCResult::Type::ARR, "users"},
            {"rbac_listusers"},
            rbac_listusers
        },
        {
            "rbac_listroles",
            RPCCategory::WALLET,
            "List all RBAC roles.",
            {},
            {RPCResult::Type::ARR, "roles"},
            {"rbac_listroles"},
            rbac_listroles
        },
        {
            "rbac_assignrole",
            RPCCategory::WALLET,
            "Assign a role to a user.",
            {
                {"userid", RPCArg::Type::STR, RPCArg::Flags::NONE, "User ID"},
                {"rolename", RPCArg::Type::STR, RPCArg::Flags::NONE, "Role name"},
            },
            {RPCResult::Type::BOOL, "success"},
            {"rbac_assignrole \"alice\" \"operator\""},
            rbac_assignrole
        },
        // Policy
        {
            "policy_list",
            RPCCategory::WALLET,
            "List all spending policies.",
            {},
            {RPCResult::Type::ARR, "policies"},
            {"policy_list"},
            policy_list
        },
        {
            "policy_evaluate",
            RPCCategory::WALLET,
            "Evaluate spending policies for a transaction.",
            {
                {"amount", RPCArg::Type::AMOUNT, RPCArg::Flags::NONE, "Transaction amount"},
                {"destination", RPCArg::Type::STR, RPCArg::Flags::NONE, "Destination address"},
                {"userid", RPCArg::Type::STR, RPCArg::Flags::OPT, "User ID"},
                {"walletid", RPCArg::Type::STR, RPCArg::Flags::OPT, "Wallet ID"},
            },
            {RPCResult::Type::OBJ, "evaluation result"},
            {"policy_evaluate 1000000 \"int1q...\""},
            policy_evaluate
        },
        {
            "policy_pendingapprovals",
            RPCCategory::WALLET,
            "List pending approval requests.",
            {
                {"approverid", RPCArg::Type::STR, RPCArg::Flags::OPT, "Filter by approver"},
            },
            {RPCResult::Type::ARR, "pending approvals"},
            {"policy_pendingapprovals"},
            policy_pendingapprovals
        },
        {
            "policy_approve",
            RPCCategory::WALLET,
            "Submit approval decision.",
            {
                {"requestid", RPCArg::Type::STR, RPCArg::Flags::NONE, "Request ID"},
                {"approverid", RPCArg::Type::STR, RPCArg::Flags::NONE, "Approver ID"},
                {"approved", RPCArg::Type::BOOL, RPCArg::Flags::NONE, "True to approve"},
                {"comment", RPCArg::Type::STR, RPCArg::Flags::OPT, "Comment"},
            },
            {RPCResult::Type::BOOL, "success"},
            {"policy_approve \"req123\" \"alice\" true \"Approved\""},
            policy_approve
        },
        // Whitelist
        {
            "whitelist_add",
            RPCCategory::WALLET,
            "Add address to whitelist.",
            {
                {"address", RPCArg::Type::STR, RPCArg::Flags::NONE, "Address"},
                {"label", RPCArg::Type::STR, RPCArg::Flags::NONE, "Label"},
                {"addedby", RPCArg::Type::STR, RPCArg::Flags::NONE, "User adding"},
                {"walletid", RPCArg::Type::STR, RPCArg::Flags::OPT, "Wallet scope"},
                {"description", RPCArg::Type::STR, RPCArg::Flags::OPT, "Description"},
            },
            {RPCResult::Type::STR, "entry ID"},
            {"whitelist_add \"int1q...\" \"Exchange\" \"admin\""},
            whitelist_add
        },
        {
            "whitelist_list",
            RPCCategory::WALLET,
            "List whitelisted addresses.",
            {
                {"walletid", RPCArg::Type::STR, RPCArg::Flags::OPT, "Filter by wallet"},
            },
            {RPCResult::Type::ARR, "whitelist entries"},
            {"whitelist_list"},
            whitelist_list
        },
        {
            "whitelist_check",
            RPCCategory::WALLET,
            "Check if address is whitelisted.",
            {
                {"address", RPCArg::Type::STR, RPCArg::Flags::NONE, "Address"},
                {"amount", RPCArg::Type::AMOUNT, RPCArg::Flags::NONE, "Amount"},
                {"walletid", RPCArg::Type::STR, RPCArg::Flags::OPT, "Wallet ID"},
            },
            {RPCResult::Type::OBJ, "check result"},
            {"whitelist_check \"int1q...\" 1000000"},
            whitelist_check
        },
        // External Signers
        {
            "signer_list",
            RPCCategory::WALLET,
            "List configured external signers.",
            {},
            {RPCResult::Type::ARR, "signers"},
            {"signer_list"},
            signer_list
        },
        {
            "signer_enumeratekeys",
            RPCCategory::WALLET,
            "Enumerate keys on an external signer.",
            {
                {"signerid", RPCArg::Type::STR, RPCArg::Flags::NONE, "Signer ID"},
            },
            {RPCResult::Type::ARR, "keys"},
            {"signer_enumeratekeys \"signer_1\""},
            signer_enumeratekeys
        },
    };

    server.RegisterCommands(std::move(commands));
}

} // namespace rpc
