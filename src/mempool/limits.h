// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_MEMPOOL_LIMITS_H
#define INTCOIN_MEMPOOL_LIMITS_H

#include <cstdint>
#include <limits>

namespace mempool {

/**
 * Default limits for mempool ancestor/descendant chains.
 */
static constexpr int64_t DEFAULT_ANCESTOR_LIMIT = 25;
static constexpr int64_t DEFAULT_DESCENDANT_LIMIT = 25;
static constexpr int64_t DEFAULT_ANCESTOR_SIZE_LIMIT_KVB = 101;
static constexpr int64_t DEFAULT_DESCENDANT_SIZE_LIMIT_KVB = 101;

/**
 * Default limits for cluster mempool.
 */
static constexpr unsigned DEFAULT_CLUSTER_LIMIT = 64;
static constexpr int64_t DEFAULT_CLUSTER_SIZE_LIMIT_KVB = 101;

/**
 * Options struct containing limit options for mempool.
 *
 * Controls the maximum size of transaction chains (ancestors/descendants)
 * and clusters (connected components) in the mempool.
 *
 * These limits serve several purposes:
 * 1. Prevent DoS attacks via long transaction chains
 * 2. Bound computational complexity of fee calculations
 * 3. Ensure timely block template generation
 * 4. Limit memory usage from tracking relationships
 */
struct MemPoolLimits {
    //! The maximum allowed number of transactions in a package including the entry and its ancestors.
    int64_t ancestor_count{DEFAULT_ANCESTOR_LIMIT};

    //! The maximum allowed size in virtual bytes of all transactions in a package including
    //! the entry and its ancestors.
    int64_t ancestor_size_vbytes{DEFAULT_ANCESTOR_SIZE_LIMIT_KVB * 1'000};

    //! The maximum allowed number of transactions in a package including the entry and its descendants.
    int64_t descendant_count{DEFAULT_DESCENDANT_LIMIT};

    //! The maximum allowed size in virtual bytes of all transactions in a package including
    //! the entry and its descendants.
    int64_t descendant_size_vbytes{DEFAULT_DESCENDANT_SIZE_LIMIT_KVB * 1'000};

    //! The maximum number of transactions in a cluster (connected component).
    //! A cluster is the transitive closure of all ancestor and descendant relationships.
    unsigned cluster_count{DEFAULT_CLUSTER_LIMIT};

    //! The maximum allowed size in virtual bytes of a cluster.
    int64_t cluster_size_vbytes{DEFAULT_CLUSTER_SIZE_LIMIT_KVB * 1'000};

    /**
     * @return MemPoolLimits with all limits set to the maximum (effectively no limits).
     *         Useful for testing or regtest environments.
     */
    static constexpr MemPoolLimits NoLimits()
    {
        int64_t no_limit{std::numeric_limits<int64_t>::max()};
        return {
            no_limit,                                    // ancestor_count
            no_limit,                                    // ancestor_size_vbytes
            no_limit,                                    // descendant_count
            no_limit,                                    // descendant_size_vbytes
            std::numeric_limits<unsigned>::max(),        // cluster_count
            no_limit                                     // cluster_size_vbytes
        };
    }

    /**
     * Check if any limit would be exceeded by the given values.
     *
     * @param ancestor_count Number of ancestors including self
     * @param ancestor_size Total size of ancestors including self
     * @param descendant_count Number of descendants including self
     * @param descendant_size Total size of descendants including self
     * @return true if any limit would be exceeded
     */
    bool ExceedsLimits(int64_t anc_count, int64_t anc_size,
                       int64_t desc_count, int64_t desc_size) const
    {
        return anc_count > ancestor_count ||
               anc_size > ancestor_size_vbytes ||
               desc_count > descendant_count ||
               desc_size > descendant_size_vbytes;
    }

    /**
     * Check if cluster limits would be exceeded.
     *
     * @param count Number of transactions in cluster
     * @param size Total virtual size of cluster
     * @return true if cluster limits would be exceeded
     */
    bool ExceedsClusterLimits(unsigned count, int64_t size) const
    {
        return count > cluster_count || size > cluster_size_vbytes;
    }
};

} // namespace mempool

#endif // INTCOIN_MEMPOOL_LIMITS_H
