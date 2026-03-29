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

    // Chain transaction data for sync progress estimation
    params.chainTxData = Params::ChainTxData{
        1773014400,  // Genesis time (Mar 9, 2026)
        1,           // 1 transaction (coinbase)
        0.0          // No history yet
    };

    // Assumed chain sizes in GB (small since chain is new)
    params.m_assumed_blockchain_size = 1;
    params.m_assumed_chain_state_size = 1;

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

    // Chain transaction data for sync progress estimation
    params.chainTxData = Params::ChainTxData{
        1773572906,  // Genesis time (Mar 15, 2026)
        1,
        0.0
    };

    params.m_assumed_blockchain_size = 1;
    params.m_assumed_chain_state_size = 1;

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

    // Chain transaction data for sync progress estimation
    params.chainTxData = Params::ChainTxData{0, 0, 0.0};

    params.m_assumed_blockchain_size = 0;
    params.m_assumed_chain_state_size = 0;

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
    // Generated with: contrib/signet/gen_challenge
    // Can be overridden via -signetchallenge=<hex> for custom signets.
    params.signet_challenge = ParseHex(
        "4d200a83defb6a06c5282f3db01bf40a4e1d15e7aa241f14ca260f992d389b4e"
        "e1c5bf88cd4bc4177f147e953915c7b28a43e8e7b6fd0a26acceb73b3d49a8ac"
        "79d1b9311ed3f7119b0edfe02f8622c8b12c09cb88ae41ff5405c62a03e640d7"
        "bb77f87b844bd7f31277a6484a604fa7bc49633cc0ea979bc4544070f8ac0c3b"
        "126244a340da612ba0e6e41ed14ac93cab2e15c989dcb4058651e453b7aef8a5"
        "44dea721c43249299c610cb5640648894ea9045c88490a1c98a3e18696cfc48c"
        "f09f4d43c0f06347e2b7f7c9c0fac30a0310df8ff71e7419b146d80c9205bd5c"
        "7c6392bdd804cce3cc90fabe0d624c5834dcd4087758da10daf6b7756d82040a"
        "e3829d50ea09267f6a0c4dbf5c910d45b28dc60f5ddcc695d7f291ee7622cd85"
        "af531f07b335f944b50627b7a50049208aa5f2db4fac9e8c0576ee0fb3487e97"
        "253fe6dc97ecc8f91e286fd4919b5faf8f74fc7d673229197d072eb1f278f392"
        "150440622890f89fb5260335cb93d24c24d2e5ca70dd34e3c407e16c0544a6fb"
        "763713325a9567b3ddada31257a225c4e6a704f440fea7e3e65379373ca9b31d"
        "a75846ca7b3deb1339f8a0bc4a66ef196ff6b8ad11e6687055f4408659dc66e9"
        "16752b3bac8c93cdbd678110fe067d3bdba9699e693f59748046085f6e36f942"
        "66a5c0cd693e3280e90cee44e81b0d8157d6b16d904d8838c0c29047b557d944"
        "3089508bc57e8d28e5036f6f2fc93a3edd08c26e232a28a14d73725f280ffbf6"
        "2ea040b6f7e5bfc0bbd6e3ac13b3f6df192a699fc4b6735fa54144ef8e661a2a"
        "c1b229dde1c137183d1992df1c7de8c866b0f5f337eccc5605d22c6420dfbb63"
        "159d5a87ff0c53b3285477563553bf5aa0d26a69bd5871abd20ef5553860144159"
        "f7c8dc9ea4122f9057c9fa6392098b0f3696569607477d6a0ee8c81a4b64d0d6"
        "3e104cc4f2b5a6b65d3cec81921d00e1d39088365e089832ebcb5aae076a98b0"
        "5f87976fbd8c7e9785aa1bdb170be393e8b7291fb5e11d142d39a7b3bee0c6b1"
        "17b3c63f058e7a0ce1061d70110fcc8f0d9984eab04e0f4e4b4a0a66b69242ce"
        "77e3d4f21325f5936f2117af957040bd70d6b9981b35d76941313ea4b2951abb"
        "f4864410fcae51fc48531b509b3eb7e8e1524e6e4d413448986e2fbe7fad647e"
        "bd467b9148701ad4aaf422ae8df42cac063262dbc1d7c8c9c755c322b94b82cd"
        "1c8a2fbf22e2a9e6c5a59ad58bce47b5ec5d3cbb658097263679ec367c6fe694"
        "d21fe43a2e4a5203c3cc33d81e24ebccab7fc4d873c4076e03287c1a666627be"
        "59f85dc1a5f00ba0a41c5c47a469d4b6b381fcf7248df9f3f7c023a90ac696df"
        "907aaec9094740ea5d2c10cff6e610e80404ebec525c5295b13e5b8c7462a436"
        "d67dd911cdcc26d35bf40b213ad89662ce15b352a617974f1bc9689a91b5daa0"
        "8687a4a7aa8d772895054aeda2c209bc4762a4af7a17fe1652f3fe3460d669ad"
        "d8f55213b0b0cdf939bca4b742853b6e3a66d798f74dfbd167d38bd35b6f87fe"
        "54050dddd3997a3b124f863d3559557d1782bee20c705db29189aefed6fd189b"
        "aaa52967171f07703385e819f5b9dbb1d87795498caa4d7beb6b2df520e36fc0"
        "2e553a6481d643ef1f0b7f4e45603bb610ee6e55805734422f7434c0d6811618"
        "ba00ac7a4f12ee4e0fe12ccb795295022e17cb0094970a99d86617fadbdb145c"
        "754e84635753776929df3b795d4448d3cbd910a387d8814d974a2c1048b4cf33"
        "b07f6d7641e6af25fff3111bf7f1357b8a05aa7836a4ae255bc5ec1e1f6bddbf"
        "207a61cbebe65bed31fa5dbbd1df55d748ac002eccbc20c6e79253d360805574"
        "212be8fcf9e8f8a2b555864e9942cb5c67b1de4d06a543947d4b5f51fe2b409b"
        "fb9f38351fef5f34e262a70a4aeabf058b944022928103e249262d6e1530dc756"
        "644848a44169eddf24abbaea4b2d3e32f9c6eda97272886dc52a6a963dbc4f8d"
        "003fcb025ca7aafc7304f1ea87e8707ee8600fa2acff3c1740c0b5f0f868c804"
        "8280f82cf4b29dc4d2bfc7030ebe7567eedbcdfbe5772ba93a6f99dec94f3117"
        "694755a71d2473b78e5d06a5a6303ba20a642aab9adec68982914a1b5f96cb52"
        "b08dd45d1754ad266e91e8d7673b0e42e27f52fc7c3280b74613445a83ee2aa7"
        "58d2067c8a84e45aa542d9f9ad29f7615ea98f747860db8333672e3d13674ef2"
        "e3386caaa31aa3f3a1ead282d428ecfc332ef99b2d840952da79592d108758700"
        "bd1393222b19e8cf5ef4521623e4faef8797275f9a0924648ae7ac222f824b80"
        "a0804cfb970ddbfad39a69d48909de15f32f60bf0e51e5a1f993f0fdfa6c92f7"
        "1c15d638fa93515a6dba5a7fccec9c4776ed07bc67839742f134b43d30085ed3"
        "af0835d22aeb7a8a6adcd18a9be5b3ce17ab538749e36e377e92e99e5594758944"
        "e1ef9695eeb40646599cad9180926164daf8ae7d4cacb8795abcf837d04391d1"
        "43ed51dd8ff7e4c7f12136b3cfb58c237f21fcc938f61393ea0b5393c198be0d"
        "54ed782db05de6493e3dbd110163af9edb92a29d3c2184b7e34bcde10eeaf727"
        "5d5cc917e7d9ef61f4571cbb6ca114a0aa3a3630edbc9d487eff4d722fc78ddb"
        "d616b8fa7def4bd6daba8a5e37bbc6549e91ee19a2ea74d5b489ad41d91ff7b6"
        "25dd72f870bf9c694ebba8cb19df7bf0d3ff15a01ac74f58025154229293cf4c"
        "2c8948ce520bfc847f9155f8ef9b0601788fd78181b03f6ad941b15a9b3943ec"
        "e957c0019530e335a90f52a26a11cdca3869517355ab3a36e48fb9af8d98bd14"
        "83f6185b9cce0671a0c673535905f9754d5badbe386c2c07dfa2e5b1547aab2a"
        "3ca3175cb7c6847ef8c6e93752ff37088af3cf50fad213ca41a039cd6e5047e3"
        "4c3dc18b7d2ef9b250e10b63014898ee393ab63a4e7adeaec7cd2c200a4308d7"
        "79f95fb8199f51744bdff4cc7707b672438ec84b38ca65316ae0e27562c8af1e"
        "8c21df78413969e50fdb1644dfe09b5ac48898f1a284282969ae9d0c77c8db2d"
        "c043489c14ab9c6928157d77cd51fb9f4bcdd7770239c0eaa63dce209039c214"
        "fc5811c57db42571c6a424394e75f9bc74b262f2a06f779ab86cf5a80ae381a1"
        "20060dd19f4dc09fdc38cdd89b3e6c0d0a5f7bfba919b0ab57330cc517cb0351"
        "4c71e9292783a67bd0affbb8a34e7d06581d43bb7c24d922d467b933060d86cc"
        "cdcc3f7a75de2c74e13915d837ab9760ccbce264040ff4c210fbbad8f50f48e1"
        "dc002ed4b5d2ee09764706d539cf231c1f2ea4ecf685ed2a4df78e4090587df1"
        "e2f72d958ea8970d33422179c01a76634c868f5eb54b20e29485aa5aafa54660"
        "9362af82370cc52db4bf6b5f391f92114e4078a28256bab7e92e54de1c195956"
        "36ba32fbbf86fb7f62bb306f63090d1d206eb75989aa2504773646aeb83b9f43"
        "183218e25629ac5f37526742caa196f45fa2206482d85280522edf0ba8d45f47"
        "31f28c643f13a07ae731ba72b2b5294d64e877bb66f33e0e04ea28b8c5f2d3e0"
        "5e517a934089f40b3e42e5ef37fbdccc953004b8fa44835cd15e1e069e75694e"
        "0c99854ebde52008c27d26c4bcb4ab848cdd9d4153c3b71d29d214d935bbee92"
        "2cce93c90ede9edaeb2fef840a7ab837f5b55a67d3f32c4226b61e9ac8406f5e"
        "c0"
    );

    // Chain transaction data for sync progress estimation
    params.chainTxData = Params::ChainTxData{
        1773572906,
        1,
        0.0
    };

    params.m_assumed_blockchain_size = 1;
    params.m_assumed_chain_state_size = 1;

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
