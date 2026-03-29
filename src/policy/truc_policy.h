// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_POLICY_TRUC_POLICY_H
#define INTCOIN_POLICY_TRUC_POLICY_H

/**
 * TRUC (Topologically Restricted Until Confirmation) transaction policy.
 *
 * Transactions with nVersion=3 opt into TRUC rules which restrict their
 * topology in the mempool to a simple parent-child relationship. This
 * enables more reliable fee bumping via RBF and CPFP by ensuring that
 * v3 transaction packages are small and predictable.
 *
 * Rules:
 * - A v3 transaction can have at most 1 unconfirmed ancestor (its parent)
 * - A v3 transaction can have at most 1 unconfirmed descendant (its child)
 * - Both parent and child must be v3
 * - v3 parent max virtual size: 10000 vB
 * - v3 child max virtual size: 1000 vB
 * - v3 child must signal RBF (nSequence < 0xfffffffe on at least one input)
 * - Non-v3 transactions cannot spend unconfirmed v3 outputs
 */

#include <primitives/transaction.h>

#include <cstddef>
#include <string>

namespace mempool {
class Mempool;
class MempoolEntry;
}

namespace policy {

// ============================================================================
// TRUC Constants
// ============================================================================

/** TRUC transaction version number */
static constexpr int32_t TRUC_VERSION = 3;

/** Maximum virtual size of a v3 parent transaction (10 kvB) */
static constexpr size_t TRUC_MAX_VSIZE = 10000;

/** Maximum virtual size of a v3 child transaction (1 kvB) */
static constexpr size_t TRUC_CHILD_MAX_VSIZE = 1000;

/** Maximum number of ancestors for a v3 transaction (parent + child only) */
static constexpr size_t TRUC_MAX_ANCESTORS = 2;

/** Maximum number of descendants for a v3 transaction (parent + child only) */
static constexpr size_t TRUC_MAX_DESCENDANTS = 2;

// ============================================================================
// TRUC Policy Functions
// ============================================================================

/**
 * Check if a transaction is TRUC (v3).
 *
 * @param tx Transaction to check
 * @return true if tx.nVersion == TRUC_VERSION
 */
bool IsTruc(const CTransaction& tx);

/**
 * Validate TRUC rules for a transaction entering the mempool.
 *
 * Checks:
 * 1. Size limits (parent vs child)
 * 2. RBF signaling requirement for children
 * 3. Version compatibility with unconfirmed parents/children
 *
 * @param tx Transaction to validate
 * @param mempool Mempool to check for existing relationships
 * @param isChild Whether this transaction is being validated as a child
 *                (spending unconfirmed v3 output)
 * @return Empty string if valid, error description if TRUC rule violated
 */
std::string CheckTrucPolicy(
    const CTransaction& tx,
    const mempool::Mempool& mempool,
    bool isChild);

/**
 * Check TRUC ancestor/descendant limits for a transaction.
 *
 * Verifies that adding this transaction to the mempool would not
 * violate the v3 topology constraints:
 * - A v3 tx can have at most 1 unconfirmed parent
 * - A v3 tx can have at most 1 unconfirmed child
 * - Non-v3 txs cannot spend unconfirmed v3 outputs
 *
 * @param tx Transaction to check
 * @param mempool Mempool to check ancestor/descendant counts
 * @return Empty string if limits are satisfied, error description otherwise
 */
std::string CheckTrucLimits(
    const CTransaction& tx,
    const mempool::Mempool& mempool);

} // namespace policy

#endif // INTCOIN_POLICY_TRUC_POLICY_H
