// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_WALLET_MINI_MINER_H
#define INTCOIN_WALLET_MINI_MINER_H

#include <consensus/amount.h>
#include <primitives/transaction.h>
#include <primitives/uint256.h>

#include <map>
#include <optional>
#include <set>
#include <vector>

// Forward declaration
namespace mempool {
class Mempool;
} // namespace mempool

namespace wallet {

/**
 * A lightweight transaction cluster linearizer for bump fee calculation.
 *
 * MiniMiner builds a local dependency graph from the mempool for a set of
 * outpoints and linearizes transactions by ancestor fee rate. This allows
 * accurate calculation of the fee bump needed for a transaction (or set of
 * transactions) to be included in the next block.
 *
 * Used by the bumpfee RPC to provide more accurate fee estimates that account
 * for ancestor/descendant relationships in the mempool.
 */
class MiniMiner {
public:
    /**
     * Initialize with the mempool's view of a transaction's cluster.
     *
     * Extracts the relevant cluster of transactions from the mempool
     * for the given outpoints and builds a dependency graph.
     *
     * @param mempool The transaction memory pool
     * @param outpoints The outpoints to calculate bump fees for
     */
    MiniMiner(const mempool::Mempool& mempool, const std::vector<COutPoint>& outpoints);

    /**
     * Calculate the fee needed to bump a single transaction into the next block.
     *
     * Linearizes the cluster by ancestor fee rate and determines where the
     * "block boundary" falls. Returns the additional fee needed to move
     * the transaction above this boundary.
     *
     * @param target_blocks Number of blocks to target (default: 1 = next block)
     * @return The additional fee needed (in base units), or 0 if already above boundary
     */
    CAmount CalculateBumpFee(int target_blocks = 1);

    /**
     * Calculate bump fees for a set of outpoints considering their
     * ancestor/descendant relationships.
     *
     * For each outpoint, calculates the fee bump needed such that the
     * transaction creating that outpoint would be included in the next block.
     * This accounts for shared ancestors to avoid double-counting.
     *
     * @param target_blocks Number of blocks to target (default: 1 = next block)
     * @return Map from outpoint to required bump fee (0 if already above boundary)
     */
    std::map<COutPoint, CAmount> CalculateBumpFees(int target_blocks = 1);

    /**
     * Get the fee rate at the "block boundary".
     *
     * The block boundary fee rate is the minimum ancestor fee rate that
     * would make a transaction into the next block, given the current
     * mempool state and the maximum block weight.
     *
     * @return Fee rate in base units per virtual byte
     */
    double GetBlockBoundaryFeeRate() const;

    /**
     * Check if the MiniMiner was successfully initialized.
     *
     * Returns false if the outpoints don't correspond to any mempool
     * transactions or if the dependency graph could not be built.
     */
    bool IsReadyToCalculate() const { return m_ready; }

private:
    /**
     * Internal representation of a mempool transaction for linearization.
     */
    struct MiniMinerEntry {
        uint256 txid;
        CAmount fee;
        int64_t vsize;
        double feeRate;
        std::set<uint256> ancestors;   // Includes self
        std::set<uint256> descendants; // Includes self

        /** Ancestor fee rate = sum(ancestor fees) / sum(ancestor vsizes) */
        double GetAncestorFeeRate() const;
    };

    /**
     * Build the dependency graph from mempool for the given outpoints.
     *
     * Walks the parent/child links in the mempool to find all ancestors
     * and descendants of the transactions that created the outpoints.
     */
    void BuildDependencyGraph(const mempool::Mempool& mempool,
                              const std::vector<COutPoint>& outpoints);

    /**
     * Linearize the cluster by ancestor fee rate.
     *
     * Performs a topological sort where transactions with the highest
     * ancestor-set fee rate are placed first. After selecting a transaction,
     * its contribution is removed from remaining transactions' ancestor sets.
     *
     * @return Linearized ordering of transaction IDs
     */
    std::vector<uint256> Linearize();

    /**
     * Calculate the ancestor fee rate for a transaction in a given entry map.
     */
    static double CalcAncestorFeeRate(const uint256& txid,
                                      const std::map<uint256, MiniMinerEntry>& entries);

    /** Map of txid to entry in the dependency graph */
    std::map<uint256, MiniMinerEntry> m_entries;

    /** Map of outpoint to the txid that created it */
    std::map<COutPoint, uint256> m_outpoint_to_tx;

    /** Whether the dependency graph was successfully built */
    bool m_ready{false};

    /** Cached block boundary fee rate */
    mutable std::optional<double> m_cached_boundary_feerate;
};

} // namespace wallet

#endif // INTCOIN_WALLET_MINI_MINER_H
