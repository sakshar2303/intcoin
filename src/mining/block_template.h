// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_MINING_BLOCK_TEMPLATE_H
#define INTCOIN_MINING_BLOCK_TEMPLATE_H

#include <consensus/amount.h>
#include <primitives/block.h>
#include <primitives/transaction.h>
#include <script/script.h>

#include <memory>
#include <vector>

namespace Consensus {
struct Params;
}

namespace storage {
class ChainStateManager;
class CBlockIndex;
}

namespace mining {

/**
 * Transaction entry for block template.
 */
struct TxEntry {
    CTransactionRef tx;         // Transaction
    CAmount nFee{0};            // Fee in base units
    int64_t nSigOps{0};         // Signature operations
    size_t nSize{0};            // Serialized size

    TxEntry() = default;
    TxEntry(CTransactionRef tx_, CAmount fee, int64_t sigOps, size_t size)
        : tx(std::move(tx_)), nFee(fee), nSigOps(sigOps), nSize(size) {}

    double FeeRate() const {
        return nSize > 0 ? static_cast<double>(nFee) / nSize : 0;
    }
};

/**
 * Block template for mining.
 *
 * Contains all data needed to construct and mine a new block.
 */
class BlockTemplate {
public:
    BlockTemplate() = default;

    // Block data
    CBlock block;                   // The block being built
    std::vector<TxEntry> vTxEntries; // Transaction entries (including coinbase)

    // Metrics
    CAmount nTotalFees{0};          // Total fees from transactions
    int64_t nTotalSigOps{0};        // Total signature operations
    size_t nTotalSize{0};           // Total block size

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
};

/**
 * Block template options.
 */
struct BlockTemplateOptions {
    CScript coinbaseOutputScript;   // Output script for coinbase
    std::string coinbaseMessage;    // Optional coinbase message
    size_t nMaxBlockSize{4000000};  // Maximum block size
    int64_t nMaxBlockSigOps{80000}; // Maximum signature operations
    bool fIncludeWitness{true};     // Include witness data
};

/**
 * Block template generator.
 *
 * Creates block templates from the current chain state and mempool.
 */
class BlockTemplateGenerator {
public:
    /**
     * Create a block template generator.
     *
     * @param chainman Chain state manager
     * @param params Consensus parameters
     */
    BlockTemplateGenerator(storage::ChainStateManager& chainman,
                          const Consensus::Params& params);

    /**
     * Create a new block template.
     *
     * @param options Template options
     * @return Block template, or nullptr on error
     */
    std::unique_ptr<BlockTemplate> CreateNewBlockTemplate(
        const BlockTemplateOptions& options);

    /**
     * Create a simple block template for testing/solo mining.
     *
     * @param coinbaseScript Output script for coinbase
     * @return Block template
     */
    std::unique_ptr<BlockTemplate> CreateSimpleTemplate(
        const CScript& coinbaseScript);

    /**
     * Add transactions to a block template.
     *
     * @param tmpl Block template to modify
     * @param transactions Transactions to consider
     */
    void AddTransactions(BlockTemplate& tmpl,
                        const std::vector<TxEntry>& transactions);

private:
    storage::ChainStateManager& m_chainman;
    const Consensus::Params& m_params;

    void InitializeHeader(BlockTemplate& tmpl, const storage::CBlockIndex* pindexPrev);
    void CreateCoinbase(BlockTemplate& tmpl, const BlockTemplateOptions& options);
    void SortByFeeRate(std::vector<TxEntry>& entries);
};

} // namespace mining

#endif // INTCOIN_MINING_BLOCK_TEMPLATE_H
