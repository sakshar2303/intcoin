// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_MINING_BLOCK_TEMPLATE_H
#define INTCOIN_MINING_BLOCK_TEMPLATE_H

#include <consensus/amount.h>
#include <primitives/block.h>
#include <primitives/transaction.h>
#include <script/script.h>

#include <atomic>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

namespace Consensus {
struct Params;
}

namespace storage {
class ChainStateManager;
class CBlockIndex;
}

namespace mempool {
class Mempool;
}

namespace mining {

// ============================================================================
// Weight Constants (Bitcoin Core compatible)
// ============================================================================

/** Witness scale factor for weight calculation */
static constexpr int64_t WITNESS_SCALE_FACTOR = 4;

/** Default maximum block weight */
static constexpr size_t DEFAULT_BLOCK_MAX_WEIGHT = 4000000;

/** Minimum block reserved weight for header, tx count, and coinbase */
static constexpr size_t MINIMUM_BLOCK_RESERVED_WEIGHT = 2000;

/** Default block reserved weight */
static constexpr size_t DEFAULT_BLOCK_RESERVED_WEIGHT = 4000;

/** Maximum block sigops cost */
static constexpr int64_t MAX_BLOCK_SIGOPS_COST = 80000;

/** Default minimum transaction fee rate (sat/vB) */
static constexpr double DEFAULT_BLOCK_MIN_TX_FEE_RATE = 1.0;

/** Default coinbase output max additional sigops */
static constexpr size_t DEFAULT_COINBASE_OUTPUT_MAX_ADDITIONAL_SIGOPS = 400;

// ============================================================================
// Fee Rate Types (Bitcoin Core compatible)
// ============================================================================

/**
 * Fee per weight unit.
 *
 * Represents a fee rate as fee/weight, used for comparing transaction
 * priorities and chunk ordering. Using int64_t to avoid floating point
 * comparisons.
 */
struct FeePerWeight {
    int64_t fee{0};
    int64_t weight{0};

    FeePerWeight() = default;
    FeePerWeight(int64_t f, int64_t w) : fee(f), weight(w) {}

    /** Compare fee rates: a/b < c/d iff a*d < c*b (avoiding division) */
    bool operator<(const FeePerWeight& other) const {
        // Cross-multiply to compare: fee/weight < other.fee/other.weight
        // iff fee * other.weight < other.fee * weight
        return fee * other.weight < other.fee * weight;
    }

    bool operator>(const FeePerWeight& other) const { return other < *this; }
    bool operator<=(const FeePerWeight& other) const { return !(other < *this); }
    bool operator>=(const FeePerWeight& other) const { return !(*this < other); }
    bool operator==(const FeePerWeight& other) const {
        return fee * other.weight == other.fee * weight;
    }

    /** Shift comparison for min fee rate check */
    bool operator<<(int64_t minFeePerVB) const {
        // fee/weight < minFeePerVB/WITNESS_SCALE_FACTOR
        return fee * WITNESS_SCALE_FACTOR < minFeePerVB * weight;
    }

    /** Convert to fee rate in sat/vB (for display) */
    double ToSatPerVB() const {
        return weight > 0 ? static_cast<double>(fee) / weight * WITNESS_SCALE_FACTOR : 0.0;
    }

    /** Check if this represents a valid (non-zero weight) feerate */
    bool IsValid() const { return weight > 0; }
};

/**
 * Fee per virtual byte (sat/vB).
 *
 * Higher-level representation for user-facing fee rates.
 */
struct FeePerVSize {
    int64_t fee{0};
    int64_t vsize{0};

    FeePerVSize() = default;
    FeePerVSize(int64_t f, int64_t vs) : fee(f), vsize(vs) {}

    /** Create from FeePerWeight */
    explicit FeePerVSize(const FeePerWeight& fpw)
        : fee(fpw.fee), vsize((fpw.weight + WITNESS_SCALE_FACTOR - 1) / WITNESS_SCALE_FACTOR) {}

    double ToSatPerVB() const {
        return vsize > 0 ? static_cast<double>(fee) / vsize : 0.0;
    }

    bool operator<(const FeePerVSize& other) const {
        return fee * other.vsize < other.fee * vsize;
    }

    /** Get fee per vB as int64 (for min fee rate comparison) */
    int64_t GetFeePerVSize() const {
        return vsize > 0 ? fee / vsize : 0;
    }
};

/** Convert FeePerWeight to FeePerVSize */
inline FeePerVSize ToFeePerVSize(const FeePerWeight& fpw) {
    return FeePerVSize(fpw);
}

// ============================================================================
// Transaction Entry
// ============================================================================

/**
 * Transaction entry for block template.
 *
 * Includes both size and weight for proper SegWit-style accounting.
 */
struct TxEntry {
    CTransactionRef tx;         // Transaction
    CAmount nFee{0};            // Fee in base units
    int64_t nSigOpsCost{0};     // Signature operations cost (weight-based)
    size_t nSize{0};            // Serialized size in bytes
    size_t nWeight{0};          // Weight units (size * 4 for non-witness)

    // Ancestor tracking for CPFP
    size_t nAncestorCount{1};   // Number of ancestors (including self)
    size_t nAncestorWeight{0};  // Total ancestor weight
    CAmount nAncestorFee{0};    // Total ancestor fees

    TxEntry() = default;
    TxEntry(CTransactionRef tx_, CAmount fee, int64_t sigOpsCost, size_t size)
        : tx(std::move(tx_)), nFee(fee), nSigOpsCost(sigOpsCost), nSize(size),
          nWeight(size * WITNESS_SCALE_FACTOR), nAncestorWeight(size * WITNESS_SCALE_FACTOR),
          nAncestorFee(fee) {}

    /** Individual transaction fee rate */
    double FeeRate() const {
        return nSize > 0 ? static_cast<double>(nFee) / nSize : 0;
    }

    /** Fee rate in weight units */
    FeePerWeight GetFeePerWeight() const {
        return FeePerWeight(nFee, nWeight);
    }

    /** Ancestor fee rate (for mining selection) */
    FeePerWeight GetAncestorFeePerWeight() const {
        return FeePerWeight(nAncestorFee, nAncestorWeight);
    }

    /** Virtual size (weight / 4, rounded up) */
    size_t GetVirtualSize() const {
        return (nWeight + WITNESS_SCALE_FACTOR - 1) / WITNESS_SCALE_FACTOR;
    }

    /** Get transaction weight */
    size_t GetTxWeight() const { return nWeight; }

    /** Get sigop cost */
    int64_t GetSigOpCost() const { return nSigOpsCost; }

    /** Get modified fee (for priority) */
    CAmount GetModifiedFee() const { return nFee; }

    /** Get the shared transaction pointer */
    const CTransactionRef& GetSharedTx() const { return tx; }

    /** Get the transaction */
    const CTransaction& GetTx() const { return *tx; }
};

// ============================================================================
// Block Template
// ============================================================================

/**
 * Block template for mining.
 *
 * Contains all data needed to construct and mine a new block.
 * Enhanced with weight-based accounting and package feerate tracking.
 */
class BlockTemplate {
public:
    BlockTemplate() = default;

    // Block data
    CBlock block;                   // The block being built
    std::vector<TxEntry> vTxEntries; // Transaction entries (including coinbase)

    // Fees per transaction (excludes coinbase, matches block.vtx indices - 1)
    std::vector<CAmount> vTxFees;

    // Sigops cost per transaction (excludes coinbase)
    std::vector<int64_t> vTxSigOpsCost;

    // Package fee rates in selection order (for GBT)
    std::vector<FeePerVSize> m_package_feerates;

    // Metrics
    CAmount nTotalFees{0};          // Total fees from transactions
    int64_t nTotalSigOpsCost{0};    // Total signature operations cost
    size_t nTotalSize{0};           // Total block size in bytes
    size_t nTotalWeight{0};         // Total block weight

    // Mining parameters
    uint256 hashPrevBlock;          // Previous block hash
    int32_t nHeight{0};             // Block height
    int64_t nMedianTimePast{0};     // Median time of previous blocks
    uint32_t nBits{0};              // Difficulty target

    /**
     * Get block subsidy at this height.
     */
    CAmount GetSubsidy(const Consensus::Params& params) const;

    /**
     * Get total block reward (subsidy + fees).
     */
    CAmount GetBlockReward(const Consensus::Params& params) const;

    /**
     * Update the coinbase transaction with new parameters.
     *
     * @param outputScript Script for reward output
     * @param extraNonce Extra nonce bytes
     * @return true if updated successfully
     */
    bool UpdateCoinbase(const CScript& outputScript,
                        const std::vector<uint8_t>& extraNonce = {});

    /**
     * Recalculate the merkle root.
     */
    void UpdateMerkleRoot();

    /**
     * Update block time to current time (if later than median).
     */
    void UpdateTime(int64_t currentTime);

    /**
     * Check if the template is valid.
     */
    bool IsValid() const;

    /**
     * Get block weight (including header overhead).
     */
    size_t GetBlockWeight() const;

    /**
     * Get number of transactions (excluding coinbase).
     */
    size_t GetTxCount() const {
        return block.vtx.size() > 1 ? block.vtx.size() - 1 : 0;
    }
};

// ============================================================================
// Block Template Options
// ============================================================================

/**
 * Block template options.
 *
 * Enhanced with weight-based limits, fee rate filtering, and validation options.
 */
struct BlockTemplateOptions {
    /** Output script for coinbase (anyone-can-spend if empty) */
    CScript coinbaseOutputScript;

    /** Optional coinbase message */
    std::string coinbaseMessage;

    /** Maximum block weight (default: 4M weight units) */
    size_t nBlockMaxWeight{DEFAULT_BLOCK_MAX_WEIGHT};

    /** Minimum transaction fee rate in sat/vB */
    double blockMinFeeRate{DEFAULT_BLOCK_MIN_TX_FEE_RATE};

    /** Reserved weight for header, tx count, and coinbase */
    std::optional<size_t> block_reserved_weight;

    /** Maximum additional sigops in coinbase outputs */
    size_t coinbase_output_max_additional_sigops{DEFAULT_COINBASE_OUTPUT_MAX_ADDITIONAL_SIGOPS};

    /** Whether to include mempool transactions */
    bool use_mempool{true};

    /** Whether to call TestBlockValidity() at the end */
    bool test_block_validity{false};

    /** Whether to include witness data */
    bool fIncludeWitness{true};

    /** Include dummy extranonce (for heights <= 16) */
    bool include_dummy_extranonce{false};

    /** Print modified fee during selection (debugging) */
    bool print_modified_fee{false};

    /** Get effective reserved weight */
    size_t GetReservedWeight() const {
        return block_reserved_weight.value_or(DEFAULT_BLOCK_RESERVED_WEIGHT);
    }
};

// ============================================================================
// Block Wait Options (for smart template refresh)
// ============================================================================

/**
 * Options for WaitAndCreateNewBlock.
 */
struct BlockWaitOptions {
    /** Maximum time to wait (milliseconds, 0 = forever) */
    int64_t timeout_ms{0};

    /**
     * Fee threshold for returning new template.
     *
     * Will not return a new template unless fees increased by at least
     * this amount, or the tip changed.
     *
     * Set to MAX_MONEY to only return on tip change (most efficient).
     */
    CAmount fee_threshold{MAX_MONEY};
};

// ============================================================================
// Tip Change Notifier
// ============================================================================

/**
 * Notifies waiting threads when the chain tip changes.
 *
 * Used by WaitAndCreateNewBlock to efficiently wait for new blocks.
 */
class TipChangeNotifier {
public:
    TipChangeNotifier() = default;

    /** Notify all waiters that tip has changed */
    void NotifyTipChanged(const uint256& newTip);

    /** Wait for tip to change from current value */
    bool WaitForTipChange(const uint256& currentTip, int64_t timeout_ms);

    /** Get current tip hash */
    uint256 GetCurrentTip() const;

    /** Interrupt all waiters */
    void Interrupt();

private:
    mutable std::mutex m_mutex;
    std::condition_variable m_cv;
    uint256 m_currentTip;
    std::atomic<bool> m_interrupted{false};
};

// ============================================================================
// Block Assembler
// ============================================================================

/**
 * Block template generator.
 *
 * Creates block templates from the current chain state and mempool.
 * Enhanced with:
 * - Weight-based accounting
 * - Chunk-based transaction selection
 * - Minimum fee rate filtering
 * - Package feerate tracking
 * - Optional block validity testing
 */
class BlockAssembler {
public:
    using Options = BlockTemplateOptions;

    /**
     * Create a block assembler.
     *
     * @param chainman Chain state manager
     * @param params Consensus parameters
     * @param mempool Transaction mempool (can be nullptr)
     * @param options Assembly options
     */
    BlockAssembler(storage::ChainStateManager& chainman,
                   const Consensus::Params& params,
                   mempool::Mempool* mempool = nullptr,
                   const Options& options = {});

    /**
     * Create a new block template.
     *
     * @return Block template, or nullptr on error
     */
    std::unique_ptr<BlockTemplate> CreateNewBlock();

    /**
     * Create a simple block template for testing/solo mining.
     *
     * @param coinbaseScript Output script for coinbase
     * @return Block template
     */
    std::unique_ptr<BlockTemplate> CreateSimpleTemplate(
        const CScript& coinbaseScript);

    /** Statistics from last block assembly */
    static inline std::optional<int64_t> m_last_block_num_txs;
    static inline std::optional<int64_t> m_last_block_weight;

private:
    storage::ChainStateManager& m_chainman;
    const Consensus::Params& m_params;
    mempool::Mempool* m_mempool;
    Options m_options;

    // Current block state
    std::unique_ptr<BlockTemplate> m_pblocktemplate;
    uint64_t m_nBlockWeight{0};
    uint64_t m_nBlockTx{0};
    uint64_t m_nBlockSigOpsCost{0};
    CAmount m_nFees{0};
    int m_nHeight{0};
    int64_t m_lock_time_cutoff{0};

    void resetBlock();
    void InitializeHeader(BlockTemplate& tmpl, const storage::CBlockIndex* pindexPrev);
    void CreateCoinbase(BlockTemplate& tmpl);
    void AddToBlock(const TxEntry& entry);
    void AddTransactionsFromMempool();

    /** Check if a chunk fits in the block */
    bool TestChunkBlockLimits(const FeePerWeight& chunk_feerate, int64_t chunk_sigops_cost) const;

    /** Test locktime for transactions */
    bool TestChunkTransactions(const std::vector<TxEntry>& txs) const;
};

// ============================================================================
// Backward Compatibility Alias
// ============================================================================

/** Backward compatibility alias */
using BlockTemplateGenerator = BlockAssembler;

// ============================================================================
// Smart Template Refresh
// ============================================================================

/**
 * Wait for tip change or fee increase, then create new block template.
 *
 * This is the efficient way to get updated templates:
 * - Blocks until tip changes OR fees increase above threshold
 * - Returns nullptr on timeout or interrupt
 *
 * @param chainman Chain state manager
 * @param mempool Transaction mempool
 * @param notifier Tip change notifier
 * @param current_template Current template (for fee comparison)
 * @param options Wait options
 * @param assemble_options Block assembly options
 * @return New block template, or nullptr on timeout/interrupt
 */
std::unique_ptr<BlockTemplate> WaitAndCreateNewBlock(
    storage::ChainStateManager& chainman,
    const Consensus::Params& params,
    mempool::Mempool* mempool,
    TipChangeNotifier& notifier,
    const std::unique_ptr<BlockTemplate>& current_template,
    const BlockWaitOptions& options,
    const BlockTemplateOptions& assemble_options);

// ============================================================================
// Version Bits Support
// ============================================================================

/**
 * Compute block version with version bits signaling.
 *
 * Determines which softfork deployments to signal based on current state.
 *
 * @param chainman Chain state manager
 * @param params Consensus parameters
 * @param pindexPrev Previous block index
 * @return Block version with appropriate signaling bits
 */
int32_t ComputeBlockVersion(storage::ChainStateManager& chainman,
                            const Consensus::Params& params,
                            const storage::CBlockIndex* pindexPrev);

// ============================================================================
// Block Validation
// ============================================================================

/**
 * Test block validity without adding to chain.
 *
 * Performs full validation excluding PoW check.
 *
 * @param chainman Chain state manager
 * @param params Consensus parameters
 * @param block Block to validate
 * @param error Output: error message if invalid
 * @return true if block is valid
 */
bool TestBlockValidity(storage::ChainStateManager& chainman,
                       const Consensus::Params& params,
                       const CBlock& block,
                       std::string& error);

// ============================================================================
// Minimum Time Calculation
// ============================================================================

/**
 * Get the minimum time a miner should use in the next block.
 *
 * Accounts for BIP94 timewarp rule on all networks for safety.
 *
 * @param pindexPrev Previous block index
 * @param difficulty_adjustment_interval Blocks between difficulty adjustments
 * @return Minimum allowed timestamp
 */
int64_t GetMinimumTime(const storage::CBlockIndex* pindexPrev,
                       int64_t difficulty_adjustment_interval);

/**
 * Update block time, respecting consensus rules.
 *
 * @param pblock Block header to update
 * @param params Consensus parameters
 * @param pindexPrev Previous block index
 * @return Time delta applied
 */
int64_t UpdateTime(CBlockHeader* pblock,
                   const Consensus::Params& params,
                   const storage::CBlockIndex* pindexPrev);

} // namespace mining

#endif // INTCOIN_MINING_BLOCK_TEMPLATE_H
