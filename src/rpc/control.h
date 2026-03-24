// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_RPC_CONTROL_H
#define INTCOIN_RPC_CONTROL_H

#include <rpc/server.h>

#include <functional>

namespace rpc {

/**
 * Register control RPC commands.
 */
void RegisterControlRPCCommands(RPCServer& server);

/**
 * Set shutdown callback.
 */
void SetShutdownCallback(std::function<void()> callback);

// Individual RPC handlers
JSONValue help(const JSONRPCRequest& request);
JSONValue stop(const JSONRPCRequest& request);
JSONValue uptime(const JSONRPCRequest& request);
JSONValue getmemoryinfo(const JSONRPCRequest& request);
JSONValue logging(const JSONRPCRequest& request);
JSONValue echo(const JSONRPCRequest& request);

} // namespace rpc

#endif // INTCOIN_RPC_CONTROL_H
