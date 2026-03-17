// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_RPC_DESCRIPTOR_H
#define INTCOIN_RPC_DESCRIPTOR_H

#include <rpc/server.h>

namespace rpc {

/**
 * Register BIP-32 HD key and BIP-380 descriptor RPC commands.
 *
 * Commands:
 * - getdescriptorinfo: Analyze a descriptor
 * - deriveaddresses: Derive addresses from a descriptor
 * - createmultisig: Create multisig address and descriptor
 * - derivekey: Derive key at BIP-32 path
 * - getmasterxpub: Get wallet's master extended public key
 * - listdescriptors: List wallet descriptors
 * - importdescriptors: Import descriptors to wallet
 */
void RegisterDescriptorRPCCommands(RPCServer& server);

/**
 * Get all descriptor RPC commands.
 */
std::vector<RPCCommand> GetDescriptorRPCCommands();

} // namespace rpc

#endif // INTCOIN_RPC_DESCRIPTOR_H
