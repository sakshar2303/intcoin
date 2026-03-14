// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_CONSENSUS_PARAMS_H
#define INTCOIN_CONSENSUS_PARAMS_H

#include <consensus/amount.h>
#include <primitives/block.h>
#include <primitives/uint256.h>

#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace Consensus {

// ============================================================================
// Block Height Constants
// ============================================================================

/**
 * Maximum valid block height.
 *
 * Using INT32_MAX - 1 to allow safe arithmetic operations without overflow.
 * At 2-minute block times, this allows ~4,085 years of blocks.
 *
 * This constant should be used to validate all height values to prevent:
 * - Integer overflow in height arithmetic
 * - Negative heights being treated as valid
 * - Height comparisons producing incorrect results
 */
constexpr int32_t MAX_BLOCK_HEIGHT = std::numeric_limits<int32_t>::max() - 1;

/**
 * Check if a block height is valid.
 *
 * @param height  Block height to validate
 * @return true if height is in valid range [0, MAX_BLOCK_HEIGHT]
 */
constexpr bool IsValidBlockHeight(int32_t height) {
    return height >= 0 && height <= MAX_BLOCK_HEIGHT;
}

/**
 * Consensus parameters for a network.
 *
 * These define the fundamental rules that all nodes must follow.
 */
struct Params {
    // =========================================================================
    // Genesis Block
    // =========================================================================

    /** The genesis block */
    CBlock genesisBlock;

    /** Hash of the genesis block */
    uint256 hashGenesisBlock;

    // =========================================================================
    // Proof of Work
    // =========================================================================

    /** Proof-of-work algorithm limit (minimum difficulty) */
    uint256 powLimit;

    /** Target block time in seconds (120 seconds = 2 minutes) */
    int64_t nPowTargetSpacing;

    /** Digishield averaging window (blocks) */
    int64_t nDigishieldAveragingWindow;

    /** Maximum difficulty adjustment factor per block (Digishield) */
    int64_t nDigishieldMaxAdjustDown;
    int64_t nDigishieldMaxAdjustUp;

    /** Whether proof-of-work is required (false for regtest) */
    bool fPowAllowMinDifficultyBlocks;

    /** Whether blocks must build on the previous block (false allows any ancestor) */
    bool fPowNoRetargeting;

    // =========================================================================
    // Block Rewards
    // =========================================================================

    /** Initial block subsidy in base units */
    CAmount nInitialSubsidy;

    /** Number of blocks between subsidy halvings */
    int nSubsidyHalvingInterval;

    // =========================================================================
    // Block Size Limits
    // =========================================================================

    /** Maximum block size in bytes */
    uint32_t nMaxBlockSize;

    /** Maximum block weight (for future SegWit-style accounting) */
    uint32_t nMaxBlockWeight;

    /** Maximum block sigops */
    int64_t nMaxBlockSigOps;

    /**
     * Maximum transactions per block.
     *
     * This limit prevents DoS attacks where an attacker creates a block with
     * millions of tiny transactions, causing memory exhaustion during validation.
     * Even with block size limits, a block of minimum-size transactions could
     * contain ~50,000 transactions, each requiring individual processing.
     *
     * The limit is set conservatively:
     * - 10,000 transactions allows ~600KB of minimal txs in a 1MB block
     * - Provides headroom for normal transaction sizes
     * - Limits validation memory and CPU requirements
     */
    uint32_t nMaxBlockTransactions;

    // =========================================================================
    // Activation Heights
    // =========================================================================

    /** Height at which post-quantum signatures became mandatory */
    int nPostQuantumMandatoryHeight;

    // =========================================================================
    // Coinbase Maturity
    // =========================================================================

    /** Number of blocks before coinbase outputs can be spent */
    int nCoinbaseMaturity;

    // =========================================================================
    // AssumeUTXO
    // =========================================================================

    /**
     * AssumeUTXO parameters for fast initial sync.
     *
     * Each entry specifies a UTXO set snapshot at a specific block height.
     * Nodes can download and verify these snapshots to bootstrap quickly,
     * then validate the full chain in the background.
     */
    struct AssumeUTXOData {
        int32_t height;                 // Block height of snapshot
        uint256 blockhash;              // Block hash at that height
        uint256 utxoSetHash;            // SHA256 hash of serialized UTXO set
        uint64_t nCoins;                // Number of UTXOs in snapshot
        uint64_t nTxs;                  // Cumulative transaction count
    };

    /** Map of block heights to their AssumeUTXO data */
    std::vector<AssumeUTXOData> assumeutxo;

    /**
     * Get AssumeUTXO data for a specific height.
     * @return pointer to data if available, nullptr otherwise
     */
    const AssumeUTXOData* GetAssumeUTXO(int32_t height) const {
        for (const auto& entry : assumeutxo) {
            if (entry.height == height) {
                return &entry;
            }
        }
        return nullptr;
    }

    // =========================================================================
    // Computed Values
    // =========================================================================

    /**
     * Calculate difficulty adjustment timespan.
     *
     * For Digishield: nDigishieldAveragingWindow * nPowTargetSpacing
     */
    int64_t DifficultyAdjustmentInterval() const {
        return nDigishieldAveragingWindow;
    }

    /**
     * Calculate target timespan for averaging window.
     */
    int64_t TargetTimespan() const {
        return nDigishieldAveragingWindow * nPowTargetSpacing;
    }

    /**
     * Calculate minimum timespan (for anti-timewarp).
     */
    int64_t MinActualTimespan() const {
        return TargetTimespan() * (100 - nDigishieldMaxAdjustUp) / 100;
    }

    /**
     * Calculate maximum timespan.
     */
    int64_t MaxActualTimespan() const {
        return TargetTimespan() * (100 + nDigishieldMaxAdjustDown) / 100;
    }

    /**
     * Calculate block subsidy at given height.
     *
     * @param nHeight Block height
     * @return Block subsidy in base units
     */
    CAmount GetBlockSubsidy(int nHeight) const {
        int halvings = nHeight / nSubsidyHalvingInterval;

        // Force subsidy to zero when right shift is undefined
        if (halvings >= 64) {
            return 0;
        }

        CAmount nSubsidy = nInitialSubsidy;
        nSubsidy >>= halvings;
        return nSubsidy;
    }
};

/**
 * Create mainnet consensus parameters.
 */
Params MainnetParams();

/**
 * Create testnet consensus parameters.
 */
Params TestnetParams();

/**
 * Create regtest consensus parameters.
 */
Params RegtestParams();

/**
 * Create signet consensus parameters.
 */
Params SignetParams();

} // namespace Consensus

#endif // INTCOIN_CONSENSUS_PARAMS_H
