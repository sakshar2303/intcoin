// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_RPC_BLOCKFILTER_H
#define INTCOIN_RPC_BLOCKFILTER_H

namespace rpc {

class RPCServer;

/**
 * Register block filter RPC commands.
 *
 * Commands:
 * - getblockfilter: Get block filter for a specific block
 * - getblockfilterheaders: Get range of filter headers
 * - getblockfiltercheckpoints: Get filter checkpoints for sync
 */
void RegisterBlockFilterRPCCommands(RPCServer& server);

} // namespace rpc

#endif // INTCOIN_RPC_BLOCKFILTER_H
