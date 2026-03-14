// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <consensus/params.h>

#include <primitives/block.h>
#include <primitives/transaction.h>
#include <script/interpreter.h>
#include <script/script.h>

#include <cstring>

namespace Consensus {

/**
 * Create genesis block coinbase transaction.
 */
static CBlock CreateGenesisBlock(const char* pszTimestamp, const CScript& genesisOutputScript,
                                  uint32_t nTime, uint32_t nNonce, uint32_t nBits,
                                  int32_t nVersion, const CAmount& genesisReward)
{
    CMutableTransaction txNew;
    txNew.nVersion = 1;
    txNew.vin.resize(1);
    txNew.vout.resize(1);
    txNew.vin[0].scriptSig = CScript() << 486604799 << CScriptNum(4).getvch()
        << std::vector<uint8_t>((const uint8_t*)pszTimestamp,
                                (const uint8_t*)pszTimestamp + strlen(pszTimestamp));
    txNew.vout[0].nValue = genesisReward;
    txNew.vout[0].scriptPubKey = genesisOutputScript;

    CBlock genesis;
    genesis.nTime = nTime;
    genesis.nBits = nBits;
    genesis.nNonce = nNonce;
    genesis.nVersion = nVersion;
    genesis.vtx.push_back(MakeTransactionRef(std::move(txNew)));
    genesis.hashPrevBlock.SetNull();
    genesis.hashMerkleRoot = BlockMerkleRoot(genesis);
    return genesis;
}

/**
 * Build the genesis block for INTcoin.
 *
 * INTcoin Genesis Block:
 * - Timestamp: January 25, 2026 00:00:00 UTC (1769299200)
 * - Message: "The Times 25/Jan/2026 UK jobless rate to hit 11-year high"
 * - Initial reward: 105,113,636 INT (provably unspendable via OP_RETURN)
 * - nBits: 0x1f007fff
 * - nNonce: 122280
 *
 * Block Hash: d47c30248e91c62c06eec2a698c1a2da0929d473189a88a5fea95cf5f7c60d58
 * Merkle Root: 19277e91cd237dd15285d3c7eaaf546a178b7c5cb6698334454d9662748529a4
 */
static CBlock CreateGenesisBlock(uint32_t nTime, uint32_t nNonce, uint32_t nBits,
                                  int32_t nVersion, const CAmount& genesisReward)
{
    const char* pszTimestamp = "The Times 25/Jan/2026 UK jobless rate to hit 11-year high";
    // Genesis coinbase is provably unspendable (OP_RETURN)
    const CScript genesisOutputScript = CScript() << OP_RETURN;
    return CreateGenesisBlock(pszTimestamp, genesisOutputScript, nTime, nNonce, nBits, nVersion, genesisReward);
}

Params MainnetParams() {
    Params params;

    // Genesis block
    params.genesisBlock = CreateGenesisBlock(1769299200, 122280, 0x1f007fff, 1, 105113636LL * COIN);
    params.hashGenesisBlock = params.genesisBlock.GetHash();

    // Proof of Work - RandomX with Digishield
    // powLimit: 00ffffffffffffff... (difficulty 1)
    params.powLimit = uint256("00ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff");
    params.nPowTargetSpacing = 120;  // 2 minutes

    // Digishield parameters
    params.nDigishieldAveragingWindow = 17;  // Average over 17 blocks
    params.nDigishieldMaxAdjustDown = 32;    // Max 32% down per adjustment
    params.nDigishieldMaxAdjustUp = 16;      // Max 16% up per adjustment

    params.fPowAllowMinDifficultyBlocks = false;
    params.fPowNoRetargeting = false;

    // Block rewards
    params.nInitialSubsidy = 105113636LL * COIN;  // 105,113,636 INT per block
    params.nSubsidyHalvingInterval = 1051200;  // ~4 years at 2 min blocks

    // Block size limits
    params.nMaxBlockSize = 4000000;  // 4 MB (larger for PQ signatures)
    params.nMaxBlockWeight = 16000000;  // 16 MB weight
    params.nMaxBlockSigOps = 80000;
    params.nMaxBlockTransactions = 10000;  // Limit transaction count for DoS protection

    // Activation heights
    params.nPostQuantumMandatoryHeight = 0;  // PQ from genesis

    // Coinbase maturity
    params.nCoinbaseMaturity = 100;

    // Version bits (soft fork activation)
    params.nVersionBitsPeriod = 2016;        // ~2.8 days at 2-minute blocks
    params.nVersionBitsThreshold = 1815;     // 90% of period

    return params;
}

Params TestnetParams() {
    Params params;

    // Testnet uses same genesis as mainnet
    params.genesisBlock = CreateGenesisBlock(1769299200, 122280, 0x1f007fff, 1, 105113636LL * COIN);
    params.hashGenesisBlock = params.genesisBlock.GetHash();

    // Easier PoW for testnet
    params.powLimit = uint256("7fffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff");
    params.nPowTargetSpacing = 120;

    params.nDigishieldAveragingWindow = 17;
    params.nDigishieldMaxAdjustDown = 32;
    params.nDigishieldMaxAdjustUp = 16;

    params.fPowAllowMinDifficultyBlocks = true;  // Allow min difficulty
    params.fPowNoRetargeting = false;

    params.nInitialSubsidy = 105113636LL * COIN;  // Same as mainnet
    params.nSubsidyHalvingInterval = 1051200;

    params.nMaxBlockSize = 4000000;
    params.nMaxBlockWeight = 16000000;
    params.nMaxBlockSigOps = 80000;
    params.nMaxBlockTransactions = 10000;

    params.nPostQuantumMandatoryHeight = 0;
    params.nCoinbaseMaturity = 100;

    // Version bits (soft fork activation)
    params.nVersionBitsPeriod = 2016;
    params.nVersionBitsThreshold = 1512;     // 75% for testnet (faster activation)

    return params;
}

Params RegtestParams() {
    Params params;

    // Regtest uses minimal difficulty genesis (nNonce=0, nBits=0x207fffff)
    params.genesisBlock = CreateGenesisBlock(1769299200, 0, 0x207fffff, 1, 105113636LL * COIN);
    params.hashGenesisBlock = params.genesisBlock.GetHash();

    // Very easy for regtest
    params.powLimit = uint256("7fffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff");
    params.nPowTargetSpacing = 1;  // 1 second for fast testing

    params.nDigishieldAveragingWindow = 17;
    params.nDigishieldMaxAdjustDown = 0;  // No adjustment
    params.nDigishieldMaxAdjustUp = 0;

    params.fPowAllowMinDifficultyBlocks = true;
    params.fPowNoRetargeting = true;  // No retargeting for regtest

    params.nInitialSubsidy = 105113636LL * COIN;  // Same as mainnet
    params.nSubsidyHalvingInterval = 150;  // Fast halving for testing

    params.nMaxBlockSize = 4000000;
    params.nMaxBlockWeight = 16000000;
    params.nMaxBlockSigOps = 80000;
    params.nMaxBlockTransactions = 10000;

    params.nPostQuantumMandatoryHeight = 0;
    params.nCoinbaseMaturity = 100;

    // Version bits (soft fork activation) - regtest uses small values for fast testing
    params.nVersionBitsPeriod = 144;         // Very short period for testing
    params.nVersionBitsThreshold = 108;      // 75%

    return params;
}

Params SignetParams() {
    Params params;

    // Signet uses same genesis as mainnet
    params.genesisBlock = CreateGenesisBlock(1769299200, 122280, 0x1f007fff, 1, 105113636LL * COIN);
    params.hashGenesisBlock = params.genesisBlock.GetHash();

    // Same as testnet difficulty
    params.powLimit = uint256("00000377ae000000000000000000000000000000000000000000000000000000");
    params.nPowTargetSpacing = 120;

    params.nDigishieldAveragingWindow = 17;
    params.nDigishieldMaxAdjustDown = 32;
    params.nDigishieldMaxAdjustUp = 16;

    params.fPowAllowMinDifficultyBlocks = false;
    params.fPowNoRetargeting = false;

    params.nInitialSubsidy = 105113636LL * COIN;  // Same as mainnet
    params.nSubsidyHalvingInterval = 1051200;

    params.nMaxBlockSize = 4000000;
    params.nMaxBlockWeight = 16000000;
    params.nMaxBlockSigOps = 80000;
    params.nMaxBlockTransactions = 10000;

    params.nPostQuantumMandatoryHeight = 0;
    params.nCoinbaseMaturity = 100;

    // Version bits (soft fork activation)
    params.nVersionBitsPeriod = 2016;
    params.nVersionBitsThreshold = 1815;     // 90%

    return params;
}

} // namespace Consensus
