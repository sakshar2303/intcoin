// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_RPC_PST_H
#define INTCOIN_RPC_PST_H

#include <rpc/server.h>

namespace rpc {

/**
 * Register PST-related RPC commands.
 */
void RegisterPSTRPCCommands(RPCServer& server);

/**
 * Register wallet-integrated PST RPC commands.
 */
void RegisterWalletPSTRPCCommands(RPCServer& server);

/**
 * Get all PST RPC commands.
 */
std::vector<RPCCommand> GetPSTRPCCommands();

} // namespace rpc

#endif // INTCOIN_RPC_PST_H
