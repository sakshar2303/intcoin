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

// ============================================================================
// PSBT Commands (BIP-174 adapted for Dilithium signatures)
// Note: PSBT for post-quantum signatures is under development.
// ============================================================================

/**
 * createpsbt - Create an unsigned PSBT from inputs/outputs.
 *
 * Arguments:
 *   1. inputs      (array, required) [{\"txid\":\"id\",\"vout\":n}, ...]
 *   2. outputs     (array, required) [{\"address\": amount}, ...]
 *   3. locktime    (number, optional) Lock time (default: 0)
 *   4. replaceable (bool, optional) Enable RBF (default: true)
 *
 * Returns: (string) Base64-encoded PSBT
 */
JSONValue createpsbt(const JSONRPCRequest& request);

/**
 * converttopsbt - Convert a signed or unsigned transaction to PSBT.
 *
 * Arguments:
 *   1. hexstring     (string, required) Raw transaction hex
 *   2. permitsigdata (bool, optional) Keep existing signatures (default: false)
 *
 * Returns: (string) Base64-encoded PSBT
 */
JSONValue converttopsbt(const JSONRPCRequest& request);

/**
 * decodepsbt - Decode a PSBT to JSON.
 *
 * Arguments:
 *   1. psbt       (string, required) Base64-encoded PSBT
 *
 * Returns: (object) Decoded PSBT
 */
JSONValue decodepsbt(const JSONRPCRequest& request);

/**
 * analyzepsbt - Analyze a PSBT to determine what's needed.
 *
 * Arguments:
 *   1. psbt       (string, required) Base64-encoded PSBT
 *
 * Returns: (object) Analysis result
 */
JSONValue analyzepsbt(const JSONRPCRequest& request);

/**
 * finalizepsbt - Finalize a signed PSBT.
 *
 * Arguments:
 *   1. psbt      (string, required) Base64-encoded PSBT
 *   2. extract   (bool, optional) Extract final tx hex (default: true)
 *
 * Returns: (object) {psbt, hex, complete}
 */
JSONValue finalizepsbt(const JSONRPCRequest& request);

/**
 * combinepsbt - Combine multiple PSBTs.
 *
 * Arguments:
 *   1. psbts      (array, required) Base64-encoded PSBTs
 *
 * Returns: (string) Combined PSBT
 */
JSONValue combinepsbt(const JSONRPCRequest& request);

/**
 * joinpsbts - Join multiple PSBTs into one.
 *
 * Arguments:
 *   1. psbts      (array, required) Base64-encoded PSBTs
 *
 * Returns: (string) Joined PSBT
 */
JSONValue joinpsbts(const JSONRPCRequest& request);

/**
 * utxoupdatepsbt - Update a PSBT with UTXO info.
 *
 * Arguments:
 *   1. psbt        (string, required) Base64-encoded PSBT
 *   2. descriptors (array, optional) Output descriptors
 *
 * Returns: (string) Updated PSBT
 */
JSONValue utxoupdatepsbt(const JSONRPCRequest& request);

/**
 * Register raw transaction RPC commands with the server.
 */
void RegisterRawTransactionRPCCommands(RPCServer& server);

} // namespace rpc

#endif // INTCOIN_RPC_RAWTRANSACTION_H
