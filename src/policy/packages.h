// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_POLICY_PACKAGES_H
#define INTCOIN_POLICY_PACKAGES_H

/**
 * Package validation for transaction relay and mempool acceptance.
 *
 * A package is an ordered list of related transactions submitted together
 * for validation. This enables Child-Pays-For-Parent (CPFP) fee bumping
 * where a child transaction with high fees can pay for a low-fee parent.
 *
 * Package validation follows BIP331 (Ancestor Package Relay) design principles:
 * - Packages must be topologically sorted (parents before children)
 * - No conflicting transactions (no double-spends within package)
 * - Size and count limits to prevent DoS
 * - Support for "child-with-parents" topology for CPFP
 *
 * See: https://github.com/bitcoin/bips/blob/master/bip-0331.mediawiki
 */

#include <consensus/validation.h>
#include <primitives/transaction.h>
#include <primitives/uint256.h>
#include <util/serialize.h>

#include <cstdint>
#include <unordered_set>
#include <vector>

namespace policy {

// ============================================================================
// Package Constants
// ============================================================================

/**
 * Maximum number of transactions in a package.
 *
 * This limit prevents DoS attacks through oversized packages and ensures
 * reasonable validation times. The value of 25 allows practical CPFP
 * scenarios while maintaining bounded resource usage.
 */
static constexpr uint32_t MAX_PACKAGE_COUNT = 25;

/**
 * Maximum total weight of transactions in a package (in weight units).
 *
 * Set to 404,000 WU (approximately 101 kvB) to allow context-less checks
 * without requiring chain state. This must be large enough to accommodate
 * any standard transaction that would be accepted individually.
 *
 * For INTcoin with Dilithium5 signatures (~4.6KB per signature), transactions
 * can be significantly larger than ECDSA-based chains. A typical 1-input,
 * 2-output transaction is ~5KB, so this allows ~80 such transactions or
 * a smaller number of larger multi-input transactions.
 */
static constexpr uint32_t MAX_PACKAGE_WEIGHT = 404'000;

// ============================================================================
// Package Validation Results
// ============================================================================

/**
 * Reason why a package was invalid.
 *
 * A package may be invalid due to package-level policy violations
 * (too many transactions, conflicts, etc.) or because individual
 * transactions within it are invalid.
 */
enum class PackageValidationResult {
    PCKG_RESULT_UNSET = 0,   //!< Initial value. Package has not been rejected.
    PCKG_POLICY,             //!< Package itself violates policy (size, sorting, conflicts).
    PCKG_TX,                 //!< At least one transaction in the package is invalid.
    PCKG_MEMPOOL_ERROR,      //!< Error during mempool operations.
};

// Output operator for PackageValidationResult (needed for Boost.Test comparisons)
inline std::ostream& operator<<(std::ostream& os, PackageValidationResult result) {
    switch (result) {
        case PackageValidationResult::PCKG_RESULT_UNSET: return os << "PCKG_RESULT_UNSET";
        case PackageValidationResult::PCKG_POLICY: return os << "PCKG_POLICY";
        case PackageValidationResult::PCKG_TX: return os << "PCKG_TX";
        case PackageValidationResult::PCKG_MEMPOOL_ERROR: return os << "PCKG_MEMPOOL_ERROR";
        default: return os << "Unknown(" << static_cast<int>(result) << ")";
    }
}

/**
 * Validation state for package-level errors.
 *
 * Extends the standard ValidationState template with PackageValidationResult.
 * Used to report why a package was rejected, with detailed reason strings
 * for debugging and logging.
 */
class PackageValidationState : public ValidationState<PackageValidationResult> {};

// ============================================================================
// Package Type Definition
// ============================================================================

/**
 * A package is an ordered list of transactions.
 *
 * Requirements:
 * - Topologically sorted (parents appear before children)
 * - No conflicting transactions (no duplicate input spends)
 * - No duplicate transactions
 *
 * The ordering requirement enables efficient validation: when processing
 * a transaction, all its in-package parents have already been validated.
 */
using Package = std::vector<CTransactionRef>;

// ============================================================================
// Hash Functions for Package Validation
// ============================================================================

/**
 * Salted hasher for transaction IDs.
 *
 * Uses a per-process random salt to prevent hash collision attacks
 * on unordered containers storing txids.
 */
struct SaltedTxidHasher {
    size_t operator()(const uint256& txid) const noexcept;
};

/**
 * Salted hasher for outpoints.
 *
 * Combines the txid hash with the output index for unique outpoint hashing.
 */
struct SaltedOutpointHasher {
    size_t operator()(const COutPoint& outpoint) const noexcept;
};

// ============================================================================
// Package Validation Functions
// ============================================================================

/**
 * Check if a package is topologically sorted.
 *
 * If any direct dependencies exist between transactions (a child spending
 * the output of a parent), verifies that all parents appear somewhere in
 * the list before their respective children. No other ordering is enforced.
 *
 * Note: This function cannot detect indirect dependencies (e.g., a
 * transaction's grandparent if its parent is not present in the package).
 *
 * @param[in] txns  The package to check
 * @return true if topologically sorted, false if any tx spends an output
 *         from a tx that appears later in the package
 */
bool IsTopoSortedPackage(const Package& txns);

/**
 * Internal overload with pre-populated txid set.
 *
 * @param[in]     txns       The package to check
 * @param[in,out] later_txids Set of txids; mutated during check
 * @return true if topologically sorted
 */
bool IsTopoSortedPackage(const Package& txns,
                         std::unordered_set<uint256, SaltedTxidHasher>& later_txids);

/**
 * Check that transactions don't conflict (spend the same inputs).
 *
 * Also checks that there are no duplicate transactions and no transactions
 * with empty inputs. Since these checks examine inputs, returns false
 * immediately if any transaction has empty vin.
 *
 * Does NOT check if a single transaction spends the same prevout multiple
 * times (that's caught by CheckTransaction's bad-txns-inputs-duplicate).
 *
 * @param[in] txns  The package to check
 * @return true if no conflicts, false if any two transactions spend
 *         the same prevout or any transaction has empty inputs
 */
bool IsConsistentPackage(const Package& txns);

/**
 * Context-free package policy checks.
 *
 * Validates:
 * 1. Number of transactions <= MAX_PACKAGE_COUNT
 * 2. Total weight <= MAX_PACKAGE_WEIGHT
 * 3. Topologically sorted (parents before children)
 * 4. No duplicate transactions
 * 5. No conflicting transactions (no double-spends)
 *
 * These checks can be performed without chain state access.
 *
 * @param[in]  txns   The package to validate
 * @param[out] state  Validation state with rejection reason if invalid
 * @return true if the package is well-formed
 */
bool IsWellFormedPackage(const Package& txns, PackageValidationState& state);

/**
 * Check that a package is exactly one child and its parents.
 *
 * The "child-with-parents" topology is the primary use case for package
 * relay, enabling CPFP: a child transaction with high fees can pull its
 * low-fee parents into the mempool.
 *
 * Requirements:
 * - Package contains at least 2 transactions
 * - Package is sorted (last transaction is the child)
 * - Every transaction except the last must be a direct parent of the child
 *   (i.e., the child spends an output from each parent)
 *
 * Note: Not all parents need to be present; the package can contain a
 * subset of the child's parents.
 *
 * @param[in] package  The package to check
 * @return true if package is exactly one child with its parents
 */
bool IsChildWithParents(const Package& package);

/**
 * Check that a package is child-with-parents and forms a tree.
 *
 * Extends IsChildWithParents() to also verify that no parent depends on
 * another parent (i.e., the package forms a tree, not a DAG).
 *
 * @param[in] package  The package to check
 * @return true if package is child-with-parents and forms a tree
 */
bool IsChildWithParentsTree(const Package& package);

/**
 * Combined package validation.
 *
 * Performs all context-free validation checks on a package.
 * Equivalent to calling IsWellFormedPackage().
 *
 * @param[in]  package  The package to validate
 * @param[out] state    Validation state with rejection reason if invalid
 * @return true if package passes all validation checks
 */
bool CheckPackage(const Package& package, PackageValidationState& state);

// ============================================================================
// Package Identification
// ============================================================================

/**
 * Compute a unique hash identifying a package.
 *
 * The hash is computed by:
 * 1. Collecting all transaction hashes (txids)
 * 2. Sorting them in ascending numeric order (little-endian comparison)
 * 3. Concatenating the sorted hashes
 * 4. Computing SHA3-256 of the concatenation
 *
 * This provides a canonical identifier regardless of the order transactions
 * appear in the package (as long as they're the same set of transactions).
 *
 * @param[in] transactions  The transactions to hash
 * @return SHA3-256 hash of sorted, concatenated txids
 */
uint256 GetPackageHash(const std::vector<CTransactionRef>& transactions);

// ============================================================================
// Utility Functions
// ============================================================================

/**
 * Get the total weight of a transaction.
 *
 * For INTcoin (no witness discount), weight equals serialized size * 4.
 * This matches the weight-based fee accounting used in block templates.
 *
 * @param[in] tx  The transaction
 * @return Weight in weight units
 */
int64_t GetTransactionWeight(const CTransaction& tx);

} // namespace policy

#endif // INTCOIN_POLICY_PACKAGES_H
