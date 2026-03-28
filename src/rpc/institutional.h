// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_RPC_INSTITUTIONAL_H
#define INTCOIN_RPC_INSTITUTIONAL_H

namespace rpc {

class RPCServer;

/**
 * Register institutional RPC commands.
 *
 * Commands include:
 * - Audit: getauditlog, getauditstats
 * - RBAC: rbac_createuser, rbac_listusers, rbac_listroles, rbac_assignrole
 * - Policy: policy_list, policy_evaluate, policy_pendingapprovals, policy_approve
 * - Whitelist: whitelist_add, whitelist_list, whitelist_check
 * - Signers: signer_list, signer_enumeratekeys
 */
void RegisterInstitutionalRPCCommands(RPCServer& server);

} // namespace rpc

#endif // INTCOIN_RPC_INSTITUTIONAL_H
