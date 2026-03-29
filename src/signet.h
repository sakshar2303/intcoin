// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_SIGNET_H
#define INTCOIN_SIGNET_H

#include <consensus/params.h>
#include <primitives/block.h>
#include <primitives/transaction.h>

#include <optional>
#include <vector>

/**
 * Signet block validation (BIP 325 adapted for INTcoin).
 *
 * Signet blocks must contain a valid signature in the coinbase that
 * satisfies the signet challenge script. This restricts block production
 * to the holder(s) of the challenge key(s).
 *
 * The signet solution is stored in the coinbase's witness commitment
 * output, identified by the SIGNET_HEADER magic bytes.
 */

/** Magic bytes identifying signet data in coinbase commitment */
static constexpr uint8_t SIGNET_HEADER[] = {0xec, 0xc7, 0xda, 0xa2};
static constexpr size_t SIGNET_HEADER_LEN = 4;

/**
 * Virtual transaction pair for signet validation.
 *
 * Signet validation constructs two virtual transactions:
 * - m_to_spend: A "funding" tx whose output is the challenge script
 * - m_to_sign: A "spending" tx that must satisfy the challenge
 *
 * The block is valid if m_to_sign's scriptSig/witness satisfies
 * m_to_spend's output script (the challenge).
 */
struct SignetTxs {
    CTransaction m_to_spend;
    CTransaction m_to_sign;

    /**
     * Create the virtual transaction pair from a block and challenge.
     *
     * @param block      The block to validate
     * @param challenge  The signet challenge script bytes
     * @return The virtual transactions, or nullopt if the block format is invalid
     */
    static std::optional<SignetTxs> Create(const CBlock& block, const std::vector<uint8_t>& challenge);
};

/**
 * Check that a signet block's solution is valid.
 *
 * Validates that the coinbase contains a valid signature satisfying
 * the signet challenge script. The genesis block is always valid.
 *
 * @param block   The block to check
 * @param params  Consensus parameters (contains signet_challenge)
 * @return true if the block has a valid signet solution
 */
bool CheckSignetBlockSolution(const CBlock& block, const Consensus::Params& params);

#endif // INTCOIN_SIGNET_H
