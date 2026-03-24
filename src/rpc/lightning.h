// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_RPC_LIGHTNING_H
#define INTCOIN_RPC_LIGHTNING_H

#include <rpc/server.h>
#include <memory>

namespace lightning {
class LightningNode;
class OfferManager;
}

namespace rpc {

/**
 * Register Lightning Network RPC commands.
 */
void RegisterLightningRPCCommands(RPCServer& server);

/**
 * Set the Lightning node for RPC commands.
 */
void SetLightningNode(lightning::LightningNode* node);

/**
 * Get the Lightning node for RPC commands.
 */
lightning::LightningNode* GetLightningNode();

/**
 * Set the Offer manager for BOLT 12 RPC commands.
 */
void SetOfferManager(std::unique_ptr<lightning::OfferManager> manager);

/**
 * Get the Offer manager for BOLT 12 RPC commands.
 */
lightning::OfferManager* GetOfferManager();

} // namespace rpc

#endif // INTCOIN_RPC_LIGHTNING_H
