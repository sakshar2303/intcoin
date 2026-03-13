// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <consensus/params.h>

namespace Consensus {

Params MainnetParams() {
    Params params;

    // Genesis block hash (from genesis block mining)
    params.hashGenesisBlock = uint256("d47c30248e91c62c06eec2a698c1a2da0929d473189a88a5fea95cf5f7c60d58");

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

    // Activation heights
    params.nPostQuantumMandatoryHeight = 0;  // PQ from genesis

    // Coinbase maturity
    params.nCoinbaseMaturity = 100;

    return params;
}

Params TestnetParams() {
    Params params;

    // Testnet genesis (different from mainnet)
    params.hashGenesisBlock = uint256("0000000000000000000000000000000000000000000000000000000000000001");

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

    params.nPostQuantumMandatoryHeight = 0;
    params.nCoinbaseMaturity = 100;

    return params;
}

Params RegtestParams() {
    Params params;

    params.hashGenesisBlock = uint256("0000000000000000000000000000000000000000000000000000000000000002");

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

    params.nPostQuantumMandatoryHeight = 0;
    params.nCoinbaseMaturity = 100;

    return params;
}

Params SignetParams() {
    Params params;

    params.hashGenesisBlock = uint256("0000000000000000000000000000000000000000000000000000000000000003");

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

    params.nPostQuantumMandatoryHeight = 0;
    params.nCoinbaseMaturity = 100;

    return params;
}

} // namespace Consensus
