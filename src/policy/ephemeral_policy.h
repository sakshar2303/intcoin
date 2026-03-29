// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_POLICY_EPHEMERAL_POLICY_H
#define INTCOIN_POLICY_EPHEMERAL_POLICY_H

/**
 * Ephemeral dust policy for zero-value outputs.
 *
 * Normally, outputs with value below the dust threshold are rejected
 * by standardness rules. The ephemeral dust policy relaxes this for
 * TRUC (v3) transactions: zero-value outputs are permitted if they
 * are immediately spent by a child transaction in the same package.
 *
 * This enables anchor outputs for fee bumping via CPFP without
 * locking up funds in dust outputs.
 *
 * Rules:
 * - Only v3 (TRUC) transactions may have ephemeral dust outputs
 * - Ephemeral dust outputs must have value == 0
 * - All ephemeral dust outputs must be spent by a child transaction
 * - The child must be in the mempool (unconfirmed) or in the same package
 * - Partial spending is not allowed: all zero-value outputs must be spent
 */

#include <primitives/transaction.h>

#include <cstddef>
#include <string>
#include <vector>

namespace mempool {
class Mempool;
}

namespace policy {

// ============================================================================
// Ephemeral Dust Functions
// ============================================================================

/**
 * Check if a transaction has ephemeral dust outputs.
 *
 * An ephemeral dust output is any output with value == 0.
 *
 * @param tx Transaction to check
 * @return true if the transaction has at least one zero-value output
 */
bool HasEphemeralDust(const CTransaction& tx);

/**
 * Get the indices of all ephemeral dust (zero-value) outputs.
 *
 * @param tx Transaction to check
 * @return Vector of output indices with value == 0
 */
std::vector<size_t> GetEphemeralDustOutputs(const CTransaction& tx);

/**
 * Validate ephemeral dust policy for a transaction.
 *
 * If the transaction has zero-value outputs, checks that:
 * 1. The transaction is v3 (TRUC) - only v3 txs may have ephemeral dust
 * 2. All zero-value outputs are spent by an existing child in the mempool
 *
 * If the transaction has no zero-value outputs, this always succeeds.
 *
 * Note: When validating a package (parent + child together), the caller
 * should use CheckEphemeralSpends() to verify that the child spends all
 * ephemeral dust from its parent, since the parent may not yet be in
 * the mempool at validation time.
 *
 * @param tx Transaction to validate
 * @param mempool Mempool to check for spending children
 * @return Empty string if valid, error description if policy violated
 */
std::string CheckEphemeralDustPolicy(
    const CTransaction& tx,
    const mempool::Mempool& mempool);

/**
 * Check that a child transaction spends all ephemeral dust from its parent.
 *
 * Verifies that every zero-value output in the parent is consumed by
 * an input in the child. Partial spending (leaving some zero-value
 * outputs unspent) is not permitted.
 *
 * @param parent The parent transaction containing ephemeral dust
 * @param child The child transaction that should spend the dust
 * @return Empty string if all dust is spent, error description otherwise
 */
std::string CheckEphemeralSpends(
    const CTransaction& parent,
    const CTransaction& child);

} // namespace policy

#endif // INTCOIN_POLICY_EPHEMERAL_POLICY_H
