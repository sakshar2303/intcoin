// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_RPC_MEMPOOL_H
#define INTCOIN_RPC_MEMPOOL_H

#include <rpc/server.h>
#include <mempool/mempool.h>

// Forward declaration
namespace policy { class CBlockPolicyEstimator; }

namespace rpc {

// Forward declarations
class RPCServer;

/**
 * Set the mempool for RPC commands.
 */
void SetMempool(mempool::Mempool* mp);

/**
 * Get the mempool.
 */
mempool::Mempool* GetMempool();

/**
 * Set the block policy fee estimator for RPC commands.
 */
void SetFeeEstimator(policy::CBlockPolicyEstimator* estimator);

/**
 * Get the block policy fee estimator.
 */
policy::CBlockPolicyEstimator* GetFeeEstimator();

/**
 * getmempoolinfo - Get mempool information.
 *
 * Returns: (object) Mempool statistics
 */
JSONValue getmempoolinfo(const JSONRPCRequest& request);

/**
 * getrawmempool - Get all transaction IDs in the mempool.
 *
 * Arguments:
 *   1. verbose     (bool, optional) Include details (default: false)
 *
 * Returns: (array|object) Array of txids or object with details
 */
JSONValue getrawmempool(const JSONRPCRequest& request);

/**
 * getmempoolentry - Get mempool entry for a transaction.
 *
 * Arguments:
 *   1. txid        (string, required) Transaction ID
 *
 * Returns: (object) Mempool entry details
 */
JSONValue getmempoolentry(const JSONRPCRequest& request);

/**
 * getmempoolancestors - Get ancestors of a mempool transaction.
 *
 * Arguments:
 *   1. txid        (string, required) Transaction ID
 *   2. verbose     (bool, optional) Include details (default: false)
 *
 * Returns: (array|object) Ancestor transactions
 */
JSONValue getmempoolancestors(const JSONRPCRequest& request);

/**
 * getmempooldescendants - Get descendants of a mempool transaction.
 *
 * Arguments:
 *   1. txid        (string, required) Transaction ID
 *   2. verbose     (bool, optional) Include details (default: false)
 *
 * Returns: (array|object) Descendant transactions
 */
JSONValue getmempooldescendants(const JSONRPCRequest& request);

/**
 * estimatesmartfee - Estimate fee for confirmation target.
 *
 * Arguments:
 *   1. conf_target (number, required) Confirmation target in blocks
 *   2. estimate_mode (string, optional) "ECONOMICAL" or "CONSERVATIVE"
 *
 * Returns: (object) Fee estimate
 */
JSONValue estimatesmartfee(const JSONRPCRequest& request);

/**
 * savemempool - Save the mempool to disk.
 *
 * Returns: (null)
 */
JSONValue savemempool(const JSONRPCRequest& request);

/**
 * Register mempool RPC commands with the server.
 */
void RegisterMempoolRPCCommands(RPCServer& server);

} // namespace rpc

#endif // INTCOIN_RPC_MEMPOOL_H
