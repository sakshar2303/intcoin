// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <mining/block_template.h>
#include <mining/coinbase.h>

#include <consensus/params.h>
#include <crypto/interface/hash.h>
#include <pow/difficulty.h>
#include <storage/chainstate.h>
#include <util/serialize.h>

#include <algorithm>
#include <chrono>
#include <functional>
#include <limits>

namespace mining {

// ============================================================================
// BlockTemplate
// ============================================================================

CAmount BlockTemplate::GetSubsidy(const Consensus::Params& params) const
{
    return params.GetBlockSubsidy(nHeight);
}

CAmount BlockTemplate::GetBlockReward(const Consensus::Params& params) const
{
    return GetSubsidy(params) + nTotalFees;
}

bool BlockTemplate::UpdateCoinbase(const CScript& outputScript,
                                   const std::vector<uint8_t>& extraNonce)
{
    if (block.vtx.empty()) {
        return false;
    }

    // Get the current coinbase transaction
    CMutableTransaction coinbase(*block.vtx[0]);

    // Update the output script
    if (!coinbase.vout.empty()) {
        coinbase.vout[0].scriptPubKey = outputScript;
    }

    // Update extra nonce in scriptSig if provided
    if (!extraNonce.empty() && !coinbase.vin.empty()) {
        // Rebuild scriptSig with new extra nonce
        CScript newScript;
        newScript = HeightScript(nHeight);
        newScript << extraNonce;
        coinbase.vin[0].scriptSig = newScript;
    }

    // Replace coinbase transaction
    block.vtx[0] = MakeTransactionRef(coinbase);

    // Update merkle root
    UpdateMerkleRoot();

    return true;
}

void BlockTemplate::UpdateMerkleRoot()
{
    block.hashMerkleRoot = ::BlockMerkleRoot(block);
}

void BlockTemplate::UpdateTime(int64_t currentTime)
{
    // Block time must be greater than median time past
    int64_t minTime = nMedianTimePast + 1;
    int64_t selectedTime = std::max(currentTime, minTime);

    // SECURITY: Validate bounds before casting to uint32_t
    // Prevent underflow (negative time) and overflow (> UINT32_MAX)
    if (selectedTime < 0) {
        selectedTime = 0;
    }
    if (selectedTime > static_cast<int64_t>(std::numeric_limits<uint32_t>::max())) {
        selectedTime = std::numeric_limits<uint32_t>::max();
    }

    block.nTime = static_cast<uint32_t>(selectedTime);
}

bool BlockTemplate::IsValid() const
{
    // Basic validity checks
    if (block.vtx.empty()) {
        return false;
    }

    if (!block.vtx[0]->IsCoinBase()) {
        return false;
    }

    if (block.hashPrevBlock.IsNull() && nHeight > 0) {
        return false;
    }

    return true;
}

// ============================================================================
// BlockTemplateGenerator
// ============================================================================

BlockTemplateGenerator::BlockTemplateGenerator(
    storage::ChainStateManager& chainman,
    const Consensus::Params& params)
    : m_chainman{chainman}
    , m_params{params}
{
}

void BlockTemplateGenerator::InitializeHeader(
    BlockTemplate& tmpl,
    const storage::CBlockIndex* pindexPrev)
{
    tmpl.block.nVersion = 1;  // Block version 1

    if (pindexPrev) {
        tmpl.hashPrevBlock = pindexPrev->GetBlockHash();
        tmpl.nHeight = pindexPrev->nHeight + 1;
        tmpl.nMedianTimePast = pindexPrev->GetMedianTimePast();
        tmpl.block.hashPrevBlock = tmpl.hashPrevBlock;

        // Calculate nBits from difficulty adjustment using Digishield V5
        // V5 features: weighted averaging, asymmetric limits, median timestamps
        auto getBlockHeader = [this](int height) -> CBlockHeader {
            // Walk back from the tip to find the block at the given height
            const storage::CBlockIndex* pindex = m_chainman.ActiveTip();
            while (pindex && pindex->nHeight > height) {
                pindex = pindex->pprev;
            }
            if (pindex && pindex->nHeight == height) {
                return pindex->GetBlockHeader();
            }
            // Fallback: return empty header (shouldn't happen with valid chain)
            return CBlockHeader{};
        };

        CBlockHeader lastHeader = pindexPrev->GetBlockHeader();
        tmpl.nBits = GetNextWorkRequiredV5(&lastHeader, tmpl.nHeight, m_params, getBlockHeader);
        tmpl.block.nBits = tmpl.nBits;
    } else {
        // Genesis block
        tmpl.hashPrevBlock.SetNull();
        tmpl.nHeight = 0;
        tmpl.nMedianTimePast = 0;
        tmpl.block.hashPrevBlock.SetNull();
        tmpl.nBits = m_params.powLimit.IsNull() ? 0x1f00ffff : 0x1f00ffff;
        tmpl.block.nBits = tmpl.nBits;
    }

    // Set block time
    auto now = std::chrono::system_clock::now();
    auto timestamp = std::chrono::duration_cast<std::chrono::seconds>(
        now.time_since_epoch()).count();
    tmpl.UpdateTime(timestamp);
}

void BlockTemplateGenerator::CreateCoinbase(
    BlockTemplate& tmpl,
    const BlockTemplateOptions& options)
{
    CAmount subsidy = m_params.GetBlockSubsidy(tmpl.nHeight);

    CoinbaseBuilder builder;
    builder.SetHeight(tmpl.nHeight)
           .SetSubsidy(subsidy)
           .SetFees(tmpl.nTotalFees)
           .SetOutputScript(options.coinbaseOutputScript);

    if (!options.coinbaseMessage.empty()) {
        builder.SetMessage(options.coinbaseMessage);
    }

    auto coinbaseTx = builder.Build();

    // Insert coinbase at the beginning
    tmpl.block.vtx.insert(tmpl.block.vtx.begin(), coinbaseTx);

    // Add coinbase entry
    TxEntry coinbaseEntry;
    coinbaseEntry.tx = coinbaseTx;
    coinbaseEntry.nFee = 0;  // Coinbase has no fee
    coinbaseEntry.nSigOps = 0;
    coinbaseEntry.nSize = GetSerializeSize(*coinbaseTx);
    tmpl.vTxEntries.insert(tmpl.vTxEntries.begin(), coinbaseEntry);
}

void BlockTemplateGenerator::SortByFeeRate(std::vector<TxEntry>& entries)
{
    std::sort(entries.begin(), entries.end(),
        [](const TxEntry& a, const TxEntry& b) {
            return a.FeeRate() > b.FeeRate();
        });
}

std::unique_ptr<BlockTemplate> BlockTemplateGenerator::CreateNewBlockTemplate(
    const BlockTemplateOptions& options)
{
    auto tmpl = std::make_unique<BlockTemplate>();

    // Get current tip
    const auto* pindexPrev = m_chainman.ActiveTip();

    // Initialize header
    InitializeHeader(*tmpl, pindexPrev);

    // Create coinbase
    CreateCoinbase(*tmpl, options);

    // Update merkle root
    tmpl->UpdateMerkleRoot();

    return tmpl;
}

std::unique_ptr<BlockTemplate> BlockTemplateGenerator::CreateSimpleTemplate(
    const CScript& coinbaseScript)
{
    BlockTemplateOptions options;
    options.coinbaseOutputScript = coinbaseScript;
    return CreateNewBlockTemplate(options);
}

void BlockTemplateGenerator::AddTransactions(
    BlockTemplate& tmpl,
    const std::vector<TxEntry>& transactions)
{
    // Sort by fee rate
    std::vector<TxEntry> sorted = transactions;
    SortByFeeRate(sorted);

    for (const auto& entry : sorted) {
        // SECURITY: Check transaction count limit to prevent DoS
        // The +1 accounts for the coinbase transaction already in the block
        if (tmpl.block.vtx.size() >= m_params.nMaxBlockTransactions) {
            break;  // Block is full by transaction count
        }

        // SECURITY: Validate fee is non-negative before accumulation
        if (entry.nFee < 0) {
            continue;  // Skip transactions with invalid negative fees
        }

        // Check size limits
        size_t newSize = tmpl.nTotalSize + entry.nSize;
        if (newSize > 4000000) {  // Max block size
            continue;
        }

        // Check sigops limits
        int64_t newSigOps = tmpl.nTotalSigOps + entry.nSigOps;
        if (newSigOps > 80000) {  // Max sigops
            continue;
        }

        // SECURITY: Check fee accumulation for overflow before adding
        // MoneyRange ensures the value is within [0, MAX_MONEY]
        if (!MoneyRange(tmpl.nTotalFees) || !MoneyRange(entry.nFee)) {
            continue;  // Skip if either value is out of range
        }
        CAmount newTotalFees = tmpl.nTotalFees + entry.nFee;
        if (!MoneyRange(newTotalFees)) {
            continue;  // Skip if adding this fee would cause overflow
        }

        // Add transaction
        tmpl.block.vtx.push_back(entry.tx);
        tmpl.vTxEntries.push_back(entry);
        tmpl.nTotalFees = newTotalFees;
        tmpl.nTotalSize += entry.nSize;
        tmpl.nTotalSigOps += entry.nSigOps;
    }

    // Update merkle root after adding transactions
    tmpl.UpdateMerkleRoot();
}

} // namespace mining
