// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_RPC_WALLET_BSMS_H
#define INTCOIN_RPC_WALLET_BSMS_H

#include <rpc/server.h>
#include <wallet/bsms.h>
#include <wallet/bsms_session.h>
#include <wallet/timelock_recovery.h>

namespace rpc {

// Forward declarations
class RPCServer;

// ============================================================================
// BIP-129 BSMS Commands
// ============================================================================

/**
 * bsms_coordinator_init - Create new BSMS coordinator session.
 *
 * Arguments:
 *   1. threshold     (numeric, required) Required signatures (k in k-of-n)
 *   2. total_signers (numeric, required) Total signers (n in k-of-n)
 *   3. multisig_type (string, optional) "sortedmulti" (default), "multi", or "wsh"
 *
 * Returns: (object) Session info including TOKEN
 */
JSONValue bsms_coordinator_init(const JSONRPCRequest& request);

/**
 * bsms_coordinator_addkey - Add signer key record to coordinator session.
 *
 * Arguments:
 *   1. session_id     (string, required) Session identifier
 *   2. key_record_file (string, required) Path to key record file (.bsms or .dat)
 *
 * Returns: (object) Updated session status
 */
JSONValue bsms_coordinator_addkey(const JSONRPCRequest& request);

/**
 * bsms_coordinator_generate - Generate descriptor record after all keys received.
 *
 * Arguments:
 *   1. session_id (string, required) Session identifier
 *   2. output_file (string, optional) Output path for descriptor file
 *
 * Returns: (object) Descriptor record info
 */
JSONValue bsms_coordinator_generate(const JSONRPCRequest& request);

/**
 * bsms_coordinator_status - Get coordinator session status.
 *
 * Arguments:
 *   1. session_id (string, required) Session identifier
 *
 * Returns: (object) Session status
 */
JSONValue bsms_coordinator_status(const JSONRPCRequest& request);

/**
 * bsms_signer_init - Initialize signer session with TOKEN.
 *
 * Arguments:
 *   1. token    (string, required) TOKEN from coordinator (64 hex chars)
 *   2. key_name (string, optional) Human-readable name for this signer
 *
 * Returns: (object) Session info
 */
JSONValue bsms_signer_init(const JSONRPCRequest& request);

/**
 * bsms_signer_export - Export signer key record.
 *
 * Arguments:
 *   1. session_id   (string, required) Session identifier
 *   2. output_file  (string, required) Output file path
 *   3. encrypt      (bool, optional) Encrypt with TOKEN (default: true)
 *
 * Returns: (object) Export result
 */
JSONValue bsms_signer_export(const JSONRPCRequest& request);

/**
 * bsms_signer_import - Import descriptor from coordinator.
 *
 * Arguments:
 *   1. session_id      (string, required) Session identifier
 *   2. descriptor_file (string, required) Path to descriptor file
 *   3. encrypted       (bool, optional) File is encrypted (default: true)
 *
 * Returns: (object) Import result with first address for verification
 */
JSONValue bsms_signer_import(const JSONRPCRequest& request);

/**
 * bsms_signer_confirm - Verify and confirm multisig setup.
 *
 * Arguments:
 *   1. session_id (string, required) Session identifier
 *
 * Returns: (object) Confirmation result
 */
JSONValue bsms_signer_confirm(const JSONRPCRequest& request);

// ============================================================================
// BIP-128 Timelock Recovery Commands
// ============================================================================

/**
 * recovery_create - Create new BIP-128 timelock recovery plan.
 *
 * Arguments:
 *   1. recovery_address (string, required) Address to receive funds
 *   2. timelock_days    (numeric, optional) Days until recovery (default: 90)
 *
 * Returns: (object) Plan info
 */
JSONValue recovery_create(const JSONRPCRequest& request);

/**
 * recovery_list - List all recovery plans.
 *
 * Returns: (array) Array of plan summaries
 */
JSONValue recovery_list(const JSONRPCRequest& request);

/**
 * recovery_info - Get recovery plan details.
 *
 * Arguments:
 *   1. plan_id (string, required) Plan identifier
 *
 * Returns: (object) Plan details
 */
JSONValue recovery_info(const JSONRPCRequest& request);

/**
 * recovery_trigger - Trigger alert transaction (start recovery countdown).
 *
 * Arguments:
 *   1. plan_id (string, required) Plan identifier
 *
 * Returns: (object) Alert transaction info
 */
JSONValue recovery_trigger(const JSONRPCRequest& request);

/**
 * recovery_execute - Execute recovery (after timelock expires).
 *
 * Arguments:
 *   1. plan_id (string, required) Plan identifier
 *
 * Returns: (object) Recovery transaction info
 */
JSONValue recovery_execute(const JSONRPCRequest& request);

/**
 * recovery_cancel - Cancel/delete recovery plan.
 *
 * Arguments:
 *   1. plan_id (string, required) Plan identifier
 *
 * Returns: (object) Cancellation result
 */
JSONValue recovery_cancel(const JSONRPCRequest& request);

/**
 * recovery_status - Get recovery plan status.
 *
 * Arguments:
 *   1. plan_id (string, required) Plan identifier
 *
 * Returns: (object) Status info
 */
JSONValue recovery_status(const JSONRPCRequest& request);

// ============================================================================
// Registration
// ============================================================================

/**
 * Register BSMS (BIP-129) RPC commands with the server.
 */
void RegisterBSMSRPCCommands(RPCServer& server);

/**
 * Register timelock recovery (BIP-128) RPC commands with the server.
 */
void RegisterTimelockRecoveryRPCCommands(RPCServer& server);

} // namespace rpc

#endif // INTCOIN_RPC_WALLET_BSMS_H
