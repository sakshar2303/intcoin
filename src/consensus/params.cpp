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
 * Build genesis block with custom message.
 */
static CBlock CreateGenesisBlockWithMessage(const char* pszTimestamp, uint32_t nTime,
                                             uint32_t nNonce, uint32_t nBits,
                                             int32_t nVersion, const CAmount& genesisReward)
{
    const CScript genesisOutputScript = CScript() << OP_RETURN;
    return CreateGenesisBlock(pszTimestamp, genesisOutputScript, nTime, nNonce, nBits, nVersion, genesisReward);
}

/**
 * Build the genesis block for INTcoin Mainnet.
 *
 * INTcoin Mainnet Genesis Block:
 * - Timestamp: March 9, 2026 00:00:00 UTC (1773014400)
 * - Message: "BCC 09/Mar/2026 Global turmoil to hit growth and push up inflation"
 * - Initial reward: 105,113,636 INT (provably unspendable via OP_RETURN)
 * - nBits: 0x1f007fff
 * - nNonce: 48090
 *
 * Block Hash: 00001931f73bf17aeb4ec53d35a10b3473f21d955eb8d8b01a14d5f665a2891b
 * Merkle Root: e29823550de87f1b1ebf0f4a4042e4136b4db872d9d1e3bf5b5ae41cbf36b228
 */
static CBlock CreateMainnetGenesisBlock()
{
    return CreateGenesisBlockWithMessage(
        "BCC 09/Mar/2026 Global turmoil to hit growth and push up inflation",
        1773014400, 48090, 0x1f007fff, 1, 105113636LL * COIN);
}

/**
 * Build the genesis block for INTcoin Testnet.
 *
 * Different message prevents cross-chain mining with mainnet.
 * - Timestamp: March 15, 2026 (1773572906)
 * - Message: "testnet:00001931f73bf17aeb4ec53d35a10b3473f21d955eb8d8b01a14d5f665a2891b"
 * - nBits: 0x1f007fff
 * - nNonce: 169452
 *
 * Block Hash: 000035e0a7891537d9a0ebcc67459b3264b118f7fd90aac0aac7962d25a43f1b
 * Merkle Root: ab07b31d3bee0e8ba0472ed7a6eed592637b2cc8e9ae8edd13e10f230ad903f0
 */
static CBlock CreateTestnetGenesisBlock()
{
    return CreateGenesisBlockWithMessage(
        "testnet:00001931f73bf17aeb4ec53d35a10b3473f21d955eb8d8b01a14d5f665a2891b",
        1773572906, 169452, 0x1f007fff, 1, 105113636LL * COIN);
}

/**
 * Build the genesis block for INTcoin Signet.
 *
 * Different message prevents cross-chain mining with mainnet/testnet.
 * - Timestamp: March 15, 2026 (1773572906)
 * - Message: "signet:00001931f73bf17aeb4ec53d35a10b3473f21d955eb8d8b01a14d5f665a2891b"
 * - nBits: 0x1f007fff
 * - nNonce: 140075
 *
 * Block Hash: 00002d1e0948ad0556351432f650d9ae6d4faae7ed257f4ee48c09e788670101
 * Merkle Root: 5eaab9695364977af3f3b4d0e448a41c01fa14e87b2095f131980a585a64ff7b
 */
static CBlock CreateSignetGenesisBlock()
{
    return CreateGenesisBlockWithMessage(
        "signet:00001931f73bf17aeb4ec53d35a10b3473f21d955eb8d8b01a14d5f665a2891b",
        1773572906, 140075, 0x1f007fff, 1, 105113636LL * COIN);
}

/**
 * Build the genesis block for INTcoin Regtest.
 *
 * Uses mainnet message but with easier difficulty for instant mining.
 * - nBits: 0x207fffff (very easy)
 * - nNonce: 0
 */
static CBlock CreateRegtestGenesisBlock()
{
    return CreateGenesisBlockWithMessage(
        "BCC 09/Mar/2026 Global turmoil to hit growth and push up inflation",
        1773014400, 0, 0x207fffff, 1, 105113636LL * COIN);
}

Params MainnetParams() {
    Params params;

    // Genesis block
    params.genesisBlock = CreateMainnetGenesisBlock();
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

    // Configure deployments
    // DEPLOYMENT_EXTENDED_OPRETURN (IIP-47): Extended OP_RETURN for payment codes
    // Allows OP_RETURN outputs up to 4KB for post-quantum notification transactions
    {
        auto& d = params.deployments[static_cast<int>(DeploymentPos::DEPLOYMENT_EXTENDED_OPRETURN)];
        d.bit = 4;
        d.name = "extended_opreturn";
        d.nStartTime = 1773014400;  // March 9, 2026 (genesis time) - immediately available
        d.nTimeout = BIP9::NO_TIMEOUT;  // No timeout
        d.min_activation_height = 1000;  // Minimum 1000 blocks before activation
        d.use_height_based_activation = false;
        d.threshold = 1815;  // 90%
        d.period = 2016;
    }

    return params;
}

Params TestnetParams() {
    Params params;

    // Testnet uses unique genesis (different message prevents cross-chain mining)
    params.genesisBlock = CreateTestnetGenesisBlock();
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

    // Configure deployments - same as mainnet but lower threshold
    {
        auto& d = params.deployments[static_cast<int>(DeploymentPos::DEPLOYMENT_EXTENDED_OPRETURN)];
        d.bit = 4;
        d.name = "extended_opreturn";
        d.nStartTime = 1773572906;  // Testnet genesis time
        d.nTimeout = BIP9::NO_TIMEOUT;
        d.min_activation_height = 100;  // Lower for testnet
        d.use_height_based_activation = false;
        d.threshold = 1512;  // 75%
        d.period = 2016;
    }

    return params;
}

Params RegtestParams() {
    Params params;

    // Regtest uses minimal difficulty genesis (nNonce=0, nBits=0x207fffff)
    params.genesisBlock = CreateRegtestGenesisBlock();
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

    // Configure deployments - always active on regtest for testing
    {
        auto& d = params.deployments[static_cast<int>(DeploymentPos::DEPLOYMENT_EXTENDED_OPRETURN)];
        d.bit = 4;
        d.name = "extended_opreturn";
        d.nStartTime = BIP9::ALWAYS_ACTIVE;  // Always active on regtest
        d.nTimeout = BIP9::NO_TIMEOUT;
        d.min_activation_height = 0;
        d.use_height_based_activation = false;
        d.threshold = 108;
        d.period = 144;
    }

    return params;
}

Params SignetParams() {
    Params params;

    // Signet uses unique genesis (different message prevents cross-chain mining)
    params.genesisBlock = CreateSignetGenesisBlock();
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

    // Configure deployments - same as mainnet
    {
        auto& d = params.deployments[static_cast<int>(DeploymentPos::DEPLOYMENT_EXTENDED_OPRETURN)];
        d.bit = 4;
        d.name = "extended_opreturn";
        d.nStartTime = 1773572906;  // Signet genesis time
        d.nTimeout = BIP9::NO_TIMEOUT;
        d.min_activation_height = 1000;
        d.use_height_based_activation = false;
        d.threshold = 1815;  // 90%
        d.period = 2016;
    }

    return params;
}

} // namespace Consensus
