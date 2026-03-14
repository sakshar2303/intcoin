// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_RPC_RAWTRANSACTION_H
#define INTCOIN_RPC_RAWTRANSACTION_H

#include <rpc/server.h>

namespace rpc {

// Forward declarations
class RPCServer;

/**
 * getrawtransaction - Get raw transaction data.
 *
 * Arguments:
 *   1. txid        (string, required) Transaction ID
 *   2. verbose     (bool, optional) Return JSON instead of hex (default: false)
 *   3. blockhash   (string, optional) Block hash to search in
 *
 * Returns: (string|object) Hex string or transaction object
 */
JSONValue getrawtransaction(const JSONRPCRequest& request);

/**
 * decoderawtransaction - Decode a raw transaction hex.
 *
 * Arguments:
 *   1. hexstring   (string, required) Raw transaction hex
 *
 * Returns: (object) Decoded transaction
 */
JSONValue decoderawtransaction(const JSONRPCRequest& request);

/**
 * decodescript - Decode a script hex.
 *
 * Arguments:
 *   1. hexstring   (string, required) Script hex
 *
 * Returns: (object) Decoded script
 */
JSONValue decodescript(const JSONRPCRequest& request);

/**
 * createrawtransaction - Create a raw transaction.
 *
 * Arguments:
 *   1. inputs      (array, required) [{\"txid\":\"id\",\"vout\":n}, ...]
 *   2. outputs     (object, required) {\"address\": amount, ...}
 *   3. locktime    (number, optional) Lock time (default: 0)
 *
 * Returns: (string) Hex-encoded raw transaction
 */
JSONValue createrawtransaction(const JSONRPCRequest& request);

/**
 * signrawtransactionwithkey - Sign a raw transaction with provided keys.
 *
 * Arguments:
 *   1. hexstring   (string, required) Raw transaction hex
 *   2. privkeys    (array, required) Array of private keys in hex
 *   3. prevtxs     (array, optional) Previous transaction outputs
 *
 * Returns: (object) {hex, complete}
 */
JSONValue signrawtransactionwithkey(const JSONRPCRequest& request);

/**
 * sendrawtransaction - Submit a raw transaction to the network.
 *
 * Arguments:
 *   1. hexstring   (string, required) Raw transaction hex
 *   2. maxfeerate  (number, optional) Maximum fee rate (default: 0.10)
 *
 * Returns: (string) Transaction ID
 */
JSONValue sendrawtransaction(const JSONRPCRequest& request);

/**
 * testmempoolaccept - Test if raw transactions would be accepted.
 *
 * Arguments:
 *   1. rawtxs      (array, required) Array of raw transaction hexes
 *   2. maxfeerate  (number, optional) Maximum fee rate
 *
 * Returns: (array) Array of test results
 */
JSONValue testmempoolaccept(const JSONRPCRequest& request);

/**
 * combinepsbt - Combine multiple PSBTs.
 *
 * Arguments:
 *   1. psbts       (array, required) Array of PSBTs
 *
 * Returns: (string) Combined PSBT
 */
JSONValue combinepsbt(const JSONRPCRequest& request);

/**
 * Register raw transaction RPC commands with the server.
 */
void RegisterRawTransactionRPCCommands(RPCServer& server);

} // namespace rpc

#endif // INTCOIN_RPC_RAWTRANSACTION_H
