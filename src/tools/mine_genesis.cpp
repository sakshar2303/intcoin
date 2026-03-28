// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

/**
 * Genesis block miner for INTcoin.
 *
 * Mines genesis blocks using RandomX proof-of-work.
 *
 * Usage: mine_genesis [network]
 *   network: mainnet, testnet, signet, regtest (default: mainnet)
 */

#include <crypto/crypto.h>
#include <pow/pow.h>
#include <pow/difficulty.h>
#include <primitives/block.h>
#include <primitives/uint256.h>
#include <script/script.h>
#include <util/serialize.h>

#include <chrono>
#include <cstdint>
#include <iostream>
#include <string>
#include <thread>
#include <atomic>
#include <vector>

using mining::GetTargetFromBits;

// Copied from script/interpreter.h to avoid deep dependencies
class CScriptNum {
public:
    explicit CScriptNum(int64_t n) : m_value(n) {}
    std::vector<uint8_t> getvch() const {
        if (m_value == 0) return {};
        std::vector<uint8_t> result;
        const bool neg = m_value < 0;
        uint64_t absvalue = neg ? ~static_cast<uint64_t>(m_value) + 1 : static_cast<uint64_t>(m_value);
        while (absvalue) {
            result.push_back(absvalue & 0xff);
            absvalue >>= 8;
        }
        if (result.back() & 0x80) {
            result.push_back(neg ? 0x80 : 0);
        } else if (neg) {
            result.back() |= 0x80;
        }
        return result;
    }
private:
    int64_t m_value;
};

static std::atomic<bool> g_found{false};
static std::atomic<uint32_t> g_winning_nonce{0};

void MineThread(CBlockHeader header, uint32_t startNonce, uint32_t endNonce, int threadId) {
    auto& pow = mining::GetPoW();
    uint256 target = GetTargetFromBits(header.nBits);

    for (uint32_t nonce = startNonce; nonce < endNonce && !g_found; ++nonce) {
        header.nNonce = nonce;
        uint256 hash = pow.Hash(header);

        if (hash <= target) {
            g_found = true;
            g_winning_nonce = nonce;

            std::cout << "\n=== FOUND VALID NONCE ===" << std::endl;
            std::cout << "Thread: " << threadId << std::endl;
            std::cout << "nNonce: " << nonce << std::endl;
            std::cout << "PoW Hash: " << hash.ToString() << std::endl;
            return;
        }

        if (nonce % 10000 == 0 && threadId == 0) {
            std::cout << "\rProgress: nonce=" << nonce << " ..." << std::flush;
        }
    }
}

CBlock CreateGenesisBlock(const std::string& message, uint32_t nTime, uint32_t nBits,
                          int32_t nVersion, CAmount reward) {
    CMutableTransaction txNew;
    txNew.nVersion = 1;
    txNew.vin.resize(1);
    txNew.vout.resize(1);
    txNew.vin[0].scriptSig = CScript() << 486604799 << CScriptNum(4).getvch()
        << std::vector<uint8_t>(message.begin(), message.end());
    txNew.vout[0].nValue = reward;
    txNew.vout[0].scriptPubKey = CScript() << OP_RETURN;

    CBlock genesis;
    genesis.nTime = nTime;
    genesis.nBits = nBits;
    genesis.nNonce = 0;
    genesis.nVersion = nVersion;
    genesis.vtx.push_back(MakeTransactionRef(std::move(txNew)));
    genesis.hashPrevBlock.SetNull();
    genesis.hashMerkleRoot = BlockMerkleRoot(genesis);
    return genesis;
}

int main(int argc, char* argv[]) {
    std::string network = "mainnet";
    if (argc > 1) {
        network = argv[1];
    }

    std::cout << "INTcoin Genesis Block Miner (RandomX)" << std::endl;
    std::cout << "======================================" << std::endl;
    std::cout << "Network: " << network << std::endl;

    // Initialize crypto and PoW
    crypto::Initialize();
    std::string epochKey = "INTcoin-RandomX-Epoch-0";
    std::cout << "Initializing RandomX with epoch key: " << epochKey << std::endl;

    if (!mining::InitializePoW(epochKey)) {
        std::cerr << "Failed to initialize RandomX!" << std::endl;
        return 1;
    }
    std::cout << "RandomX initialized (this may take a moment for dataset generation)" << std::endl;

    // Genesis parameters
    std::string message;
    uint32_t nTime;
    uint32_t nBits;
    CAmount reward = 105113636LL * COIN;

    if (network == "mainnet") {
        message = "BCC 09/Mar/2026 Global turmoil to hit growth and push up inflation";
        nTime = 1773014400;
        nBits = 0x1f040000;
    } else if (network == "testnet") {
        message = "testnet:0001c971e15558a084d0cd7e1b6c1f63331e45c5b0d2ccb1ae341d797ac5ce88";
        nTime = 1773572906;
        nBits = 0x1f040000;
    } else if (network == "signet") {
        message = "signet:0001c971e15558a084d0cd7e1b6c1f63331e45c5b0d2ccb1ae341d797ac5ce88";
        nTime = 1773572906;
        nBits = 0x1f040000;
    } else if (network == "regtest") {
        message = "BCC 09/Mar/2026 Global turmoil to hit growth and push up inflation";
        nTime = 1773014400;
        nBits = 0x207fffff;  // Easy difficulty
    } else {
        std::cerr << "Unknown network: " << network << std::endl;
        return 1;
    }

    // Create genesis block
    CBlock genesis = CreateGenesisBlock(message, nTime, nBits, 1, reward);

    std::cout << "\nGenesis block parameters:" << std::endl;
    std::cout << "  Message: " << message << std::endl;
    std::cout << "  nTime: " << nTime << std::endl;
    std::cout << "  nBits: 0x" << std::hex << nBits << std::dec << std::endl;
    std::cout << "  Merkle Root: " << genesis.hashMerkleRoot.ToString() << std::endl;
    std::cout << "  Block Hash (SHA3): " << genesis.GetHash().ToString() << std::endl;

    // Mining (single-threaded - RandomX VMs aren't safely shared between threads)
    std::cout << "\nStarting mining (single-threaded)..." << std::endl;
    auto start = std::chrono::steady_clock::now();

    MineThread(genesis, 0, 0xFFFFFFFF, 0);

    auto end_time = std::chrono::steady_clock::now();
    auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(end_time - start).count();

    if (g_found) {
        genesis.nNonce = g_winning_nonce;

        std::cout << "\n=== GENESIS BLOCK MINED ===" << std::endl;
        std::cout << "Network: " << network << std::endl;
        std::cout << "Time: " << elapsed << " seconds" << std::endl;
        std::cout << std::endl;
        std::cout << "// Copy this to consensus/params.cpp:" << std::endl;
        std::cout << "/**" << std::endl;
        std::cout << " * " << network << " Genesis Block (RandomX PoW)" << std::endl;
        std::cout << " * - nTime: " << genesis.nTime << std::endl;
        std::cout << " * - nNonce: " << genesis.nNonce << std::endl;
        std::cout << " * - nBits: 0x" << std::hex << genesis.nBits << std::dec << std::endl;
        std::cout << " * - Block Hash (SHA3): " << genesis.GetHash().ToString() << std::endl;
        std::cout << " * - Merkle Root: " << genesis.hashMerkleRoot.ToString() << std::endl;
        std::cout << " */" << std::endl;
    } else {
        std::cout << "\nFailed to find valid nonce!" << std::endl;
    }

    mining::ShutdownPoW();
    crypto::Shutdown();
    return g_found ? 0 : 1;
}
