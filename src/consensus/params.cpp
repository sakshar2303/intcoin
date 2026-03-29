// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <consensus/params.h>

#include <primitives/block.h>
#include <primitives/transaction.h>
#include <script/interpreter.h>
#include <script/script.h>
#include <util/strencodings.h>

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
 * INTcoin Mainnet Genesis Block (RandomX v2 PoW):
 * - Timestamp: March 9, 2026 00:00:00 UTC (1773014400)
 * - Message: "BCC 09/Mar/2026 Global turmoil to hit growth and push up inflation"
 * - Initial reward: 105,113,636 INT (provably unspendable via OP_RETURN)
 * - nBits: 0x1f040000
 * - nNonce: 10656
 *
 * Block Hash (SHA3): 5e8cfa9b98c62972385b80de968cc6872f0d14a77b9c4fa067e32e13e56d0ef5
 * Merkle Root: e29823550de87f1b1ebf0f4a4042e4136b4db872d9d1e3bf5b5ae41cbf36b228
 */
static CBlock CreateMainnetGenesisBlock()
{
    return CreateGenesisBlockWithMessage(
        "BCC 09/Mar/2026 Global turmoil to hit growth and push up inflation",
        1773014400, 10656, 0x1f040000, 1, 105113636LL * COIN);
}

/**
 * Build the genesis block for INTcoin Testnet.
 *
 * Different message prevents cross-chain mining with mainnet (RandomX v2 PoW).
 * - Timestamp: March 15, 2026 (1773572906)
 * - Message: "testnet:0001c971e15558a084d0cd7e1b6c1f63331e45c5b0d2ccb1ae341d797ac5ce88"
 * - nBits: 0x1f040000
 * - nNonce: 2369
 *
 * Block Hash (SHA3): 86b8c9cd7cdd05874c0a0f36a022c15d265d0b3c985881c64d044cc6d4bb6a73
 * Merkle Root: 9d612edf4c8adc674621222e0a8423dc4a9e7d2b6ff765fd97a3bff9911e52e1
 */
static CBlock CreateTestnetGenesisBlock()
{
    return CreateGenesisBlockWithMessage(
        "testnet:0001c971e15558a084d0cd7e1b6c1f63331e45c5b0d2ccb1ae341d797ac5ce88",
        1773572906, 2369, 0x1f040000, 1, 105113636LL * COIN);
}

/**
 * Build the genesis block for INTcoin Signet.
 *
 * Different message prevents cross-chain mining with mainnet/testnet (RandomX v2 PoW).
 * - Timestamp: March 15, 2026 (1773572906)
 * - Message: "signet:0001c971e15558a084d0cd7e1b6c1f63331e45c5b0d2ccb1ae341d797ac5ce88"
 * - nBits: 0x1f040000
 * - nNonce: 2196
 *
 * Block Hash (SHA3): 98eb54cc6117a041c8256b0ade50730c25bb47ce46b7e191fe627fd695fbe360
 * Merkle Root: 811dab8c62f826d3e0482a80a03593344ef948cbda891f5aa9e8d616f29f7cc8
 */
static CBlock CreateSignetGenesisBlock()
{
    return CreateGenesisBlockWithMessage(
        "signet:0001c971e15558a084d0cd7e1b6c1f63331e45c5b0d2ccb1ae341d797ac5ce88",
        1773572906, 2196, 0x1f040000, 1, 105113636LL * COIN);
}

/**
 * Build the genesis block for INTcoin Regtest.
 *
 * Uses mainnet message but with easier difficulty for instant mining (RandomX PoW).
 * - nBits: 0x207fffff (very easy)
 * - nNonce: 0
 *
 * Block Hash (SHA3): 3540f21aaceab2e42e7696978d709d87c59b2c491a30ca2bbb75a7b51c29d0b0
 * Merkle Root: e29823550de87f1b1ebf0f4a4042e4136b4db872d9d1e3bf5b5ae41cbf36b228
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
    //
    // DEPLOYMENT_TESTDUMMY: Test deployment for version bits mechanism
    // On mainnet, this is configured with past dates so it always reports FAILED.
    // This allows testing version bits code without affecting consensus.
    {
        auto& d = params.deployments[static_cast<int>(DeploymentPos::DEPLOYMENT_TESTDUMMY)];
        d.bit = 0;
        d.name = "testdummy";
        d.nStartTime = 1199145601;     // January 1, 2008 (well in the past)
        d.nTimeout = 1230767999;        // December 31, 2008 (also in the past)
        d.min_activation_height = 0;
        d.use_height_based_activation = false;
        d.threshold = 1815;  // 90%
        d.period = 2016;
    }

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
    //
    // DEPLOYMENT_TESTDUMMY: On testnet, can be activated for testing
    {
        auto& d = params.deployments[static_cast<int>(DeploymentPos::DEPLOYMENT_TESTDUMMY)];
        d.bit = 0;
        d.name = "testdummy";
        d.nStartTime = 1773572906;     // Testnet genesis time - can be activated
        d.nTimeout = BIP9::NO_TIMEOUT;  // No timeout for testing
        d.min_activation_height = 0;
        d.use_height_based_activation = false;
        d.threshold = 1512;  // 75%
        d.period = 2016;
    }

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
    //
    // DEPLOYMENT_TESTDUMMY: Always active on regtest for version bits testing
    {
        auto& d = params.deployments[static_cast<int>(DeploymentPos::DEPLOYMENT_TESTDUMMY)];
        d.bit = 0;
        d.name = "testdummy";
        d.nStartTime = BIP9::ALWAYS_ACTIVE;  // Always active for testing
        d.nTimeout = BIP9::NO_TIMEOUT;
        d.min_activation_height = 0;
        d.use_height_based_activation = false;
        d.threshold = 108;
        d.period = 144;
    }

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

    // Enable signet block signing validation (BIP 325)
    params.signet_blocks = true;

    // Default signet challenge script: <authority_pubkey> OP_CHECKSIG_DILITHIUM
    //
    // The authority pubkey is a Dilithium5 key (2592 bytes) derived from
    // SHA3-256("INTcoin Signet Authority 2026") via deterministic keygen.
    //
    // Generate with: contrib/signet/gen_challenge
    // Can be overridden via -signetchallenge=<hex> for custom signets.
    //
    // TODO: Hardcode challenge bytes after first key generation on authority server.
    // Until then, signet operates in permissive mode (any miner can produce blocks).
    params.signet_challenge = ParseHex("");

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
    //
    // DEPLOYMENT_TESTDUMMY: On signet, can be activated like testnet
    {
        auto& d = params.deployments[static_cast<int>(DeploymentPos::DEPLOYMENT_TESTDUMMY)];
        d.bit = 0;
        d.name = "testdummy";
        d.nStartTime = 1773572906;     // Signet genesis time
        d.nTimeout = BIP9::NO_TIMEOUT;  // No timeout
        d.min_activation_height = 0;
        d.use_height_based_activation = false;
        d.threshold = 1815;  // 90%
        d.period = 2016;
    }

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
