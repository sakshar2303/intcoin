// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_RPC_NET_H
#define INTCOIN_RPC_NET_H

#include <net/connman.h>
#include <rpc/server.h>

namespace net {
class AddrMan;
class BanMan;
}

namespace rpc {

/**
 * Register network RPC commands.
 */
void RegisterNetworkRPCCommands(RPCServer& server);

/**
 * Set the connection manager for network RPC.
 */
void SetConnectionManager(net::ConnectionManager* connman);

/**
 * Set the ban manager for network RPC.
 */
void SetBanManager(net::BanMan* banman);

/**
 * Set the address manager for network RPC.
 */
void SetAddrManager(net::AddrMan* addrman);

// Individual RPC handlers
JSONValue getnetworkinfo(const JSONRPCRequest& request);
JSONValue getpeerinfo(const JSONRPCRequest& request);
JSONValue getconnectioncount(const JSONRPCRequest& request);
JSONValue ping(const JSONRPCRequest& request);
JSONValue addnode(const JSONRPCRequest& request);
JSONValue disconnectnode(const JSONRPCRequest& request);
JSONValue getaddednodeinfo(const JSONRPCRequest& request);
JSONValue getnettotals(const JSONRPCRequest& request);
JSONValue setban(const JSONRPCRequest& request);
JSONValue listbanned(const JSONRPCRequest& request);
JSONValue clearbanned(const JSONRPCRequest& request);
JSONValue getaddrmaninfo(const JSONRPCRequest& request);
JSONValue addpeeraddress(const JSONRPCRequest& request);
JSONValue getnodeaddresses(const JSONRPCRequest& request);

} // namespace rpc

#endif // INTCOIN_RPC_NET_H
