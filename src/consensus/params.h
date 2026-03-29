// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_CONSENSUS_PARAMS_H
#define INTCOIN_CONSENSUS_PARAMS_H

#include <consensus/amount.h>
#include <consensus/deployment.h>
#include <primitives/block.h>
#include <primitives/uint256.h>

#include <array>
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
    // Signet
    // =========================================================================

    /** Whether this network uses signet block signing (BIP 325) */
    bool signet_blocks{false};

    /**
     * Signet challenge script (block signing authority).
     *
     * Only used when signet_blocks is true. Blocks must include a valid
     * signature against this script in the coinbase commitment. This
     * ensures only the signet authority can produce blocks.
     *
     * Stored as raw script bytes. Format: <pubkey> OP_CHECKSIG_DILITHIUM
     * Can be overridden via -signetchallenge CLI option for custom signets.
     */
    std::vector<uint8_t> signet_challenge;

    // =========================================================================
    // Version Bits Deployments (BIP 9 / BIP 8)
    // =========================================================================

    /**
     * Softfork deployment parameters.
     *
     * Each deployment tracks a potential consensus change that miners can
     * signal support for. When threshold is reached, the new rules activate.
     *
     * See deployment.h for DeploymentPos enum defining available deployments.
     */
    std::array<DeploymentParams, NumDeployments()> deployments;

    /**
     * Period for version bits state transitions (blocks).
     * Typically 2016 blocks (~2.8 days at 2-minute blocks).
     */
    int nVersionBitsPeriod;

    /**
     * Threshold for version bits activation (blocks signaling per period).
     * Typically 90% of period (1815 out of 2016).
     */
    int nVersionBitsThreshold;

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

    // =========================================================================
    // Chain Transaction Statistics
    // =========================================================================

    /**
     * Data used to estimate the verification progress during initial sync.
     *
     * Contains a snapshot of chain transaction count at a known time, plus
     * an estimated transaction rate, allowing the node to extrapolate total
     * expected transactions and report a meaningful sync progress percentage.
     */
    struct ChainTxData {
        int64_t nTime;      //!< UNIX timestamp of last known block
        int64_t nTxCount;   //!< Total number of transactions at that time
        double dTxRate;     //!< Estimated transactions per second after that timestamp
    };
    ChainTxData chainTxData;

    // =========================================================================
    // Assumed Chain Size
    // =========================================================================

    /** Estimated blockchain size in GB (for disk space warnings) */
    uint64_t m_assumed_blockchain_size{0};

    /** Estimated chain state (UTXO set) size in GB */
    uint64_t m_assumed_chain_state_size{0};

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

    /**
     * Validate consensus parameters.
     *
     * Checks that all parameters are within safe ranges to prevent:
     * - Division by zero in difficulty calculations
     * - Integer overflow in arithmetic operations
     * - Invalid configuration that could break consensus
     *
     * @param error Optional pointer to receive error description
     * @return true if parameters are valid
     */
    bool Validate(std::string* error = nullptr) const {
        auto setError = [&error](const std::string& msg) {
            if (error) *error = msg;
            return false;
        };

        // Block time must be positive
        if (nPowTargetSpacing <= 0) {
            return setError("nPowTargetSpacing must be positive");
        }

        // Digishield window must be positive
        if (nDigishieldAveragingWindow <= 0) {
            return setError("nDigishieldAveragingWindow must be positive");
        }

        // Adjustment limits must be reasonable (0-100%)
        if (nDigishieldMaxAdjustDown < 0 || nDigishieldMaxAdjustDown > 100) {
            return setError("nDigishieldMaxAdjustDown must be 0-100");
        }
        if (nDigishieldMaxAdjustUp < 0 || nDigishieldMaxAdjustUp > 100) {
            return setError("nDigishieldMaxAdjustUp must be 0-100");
        }

        // Halving interval must be positive
        if (nSubsidyHalvingInterval <= 0) {
            return setError("nSubsidyHalvingInterval must be positive");
        }

        // Initial subsidy must be in MoneyRange
        if (nInitialSubsidy < 0 || nInitialSubsidy > MAX_MONEY) {
            return setError("nInitialSubsidy out of range");
        }

        // Block size limits must be positive
        if (nMaxBlockSize == 0) {
            return setError("nMaxBlockSize must be positive");
        }
        if (nMaxBlockWeight == 0) {
            return setError("nMaxBlockWeight must be positive");
        }

        // Coinbase maturity must be reasonable
        if (nCoinbaseMaturity < 0 || nCoinbaseMaturity > 10000) {
            return setError("nCoinbaseMaturity out of range (0-10000)");
        }

        // Version bits period must be positive
        if (nVersionBitsPeriod <= 0) {
            return setError("nVersionBitsPeriod must be positive");
        }

        // Version bits threshold must be positive and <= period
        if (nVersionBitsThreshold <= 0 || nVersionBitsThreshold > nVersionBitsPeriod) {
            return setError("nVersionBitsThreshold must be positive and <= period");
        }

        // Prevent overflow in timespan calculations
        // TargetTimespan = nDigishieldAveragingWindow * nPowTargetSpacing
        if (nDigishieldAveragingWindow > INT64_MAX / nPowTargetSpacing) {
            return setError("nDigishieldAveragingWindow * nPowTargetSpacing would overflow");
        }

        return true;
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
