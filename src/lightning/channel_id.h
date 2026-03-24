// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_LIGHTNING_CHANNEL_ID_H
#define INTCOIN_LIGHTNING_CHANNEL_ID_H

#include <primitives/transaction.h>
#include <primitives/uint256.h>

#include <string>

namespace lightning {

/**
 * Channel identifier.
 */
struct ChannelId {
    uint256 id;

    ChannelId() = default;
    explicit ChannelId(const uint256& id_) : id(id_) {}

    /**
     * Compute channel ID from funding outpoint.
     * channel_id = funding_txid XOR funding_output_index
     */
    static ChannelId FromFundingOutpoint(const COutPoint& outpoint);

    /**
     * Temporary channel ID (random).
     */
    static ChannelId GenerateTemporary();

    bool operator==(const ChannelId& other) const { return id == other.id; }
    bool operator!=(const ChannelId& other) const { return id != other.id; }
    bool operator<(const ChannelId& other) const { return id < other.id; }

    std::string ToString() const { return id.ToString(); }
    bool IsNull() const { return id.IsNull(); }
};

} // namespace lightning

#endif // INTCOIN_LIGHTNING_CHANNEL_ID_H
