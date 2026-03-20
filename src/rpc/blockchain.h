// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_RPC_BLOCKCHAIN_H
#define INTCOIN_RPC_BLOCKCHAIN_H

#include <rpc/server.h>
#include <storage/chainstate.h>

namespace node {
class Node;
}

namespace rpc {

/**
 * Register blockchain RPC commands.
 */
void RegisterBlockchainRPCCommands(RPCServer& server);

/**
 * Set the chain state manager for blockchain RPC.
 */
void SetChainStateManager(storage::ChainStateManager* chainman);

/**
 * Set the node for blockchain RPC.
 * Required for invalidateblock/reconsiderblock.
 */
void SetNode(node::Node* node);

// Individual RPC handlers
JSONValue getblockchaininfo(const JSONRPCRequest& request);
JSONValue getbestblockhash(const JSONRPCRequest& request);
JSONValue getblockcount(const JSONRPCRequest& request);
JSONValue getblockhash(const JSONRPCRequest& request);
JSONValue getblock(const JSONRPCRequest& request);
JSONValue getblockheader(const JSONRPCRequest& request);
JSONValue getchaintips(const JSONRPCRequest& request);
JSONValue getdifficulty(const JSONRPCRequest& request);
JSONValue gettxout(const JSONRPCRequest& request);
JSONValue gettxoutsetinfo(const JSONRPCRequest& request);
JSONValue verifychain(const JSONRPCRequest& request);

} // namespace rpc

#endif // INTCOIN_RPC_BLOCKCHAIN_H
