// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_RPC_LIGHTNING_H
#define INTCOIN_RPC_LIGHTNING_H

#include <rpc/server.h>

namespace lightning {
class LightningNode;
}

/**
 * Register Lightning Network RPC commands.
 */
void RegisterLightningRPCCommands(CRPCTable& table);

/**
 * Set the Lightning node for RPC commands.
 */
void SetLightningNode(lightning::LightningNode* node);

/**
 * Get the Lightning node for RPC commands.
 */
lightning::LightningNode* GetLightningNode();

#endif // INTCOIN_RPC_LIGHTNING_H
