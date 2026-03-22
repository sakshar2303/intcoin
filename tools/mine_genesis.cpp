// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

// Genesis block miner utility
// Usage: ./mine_genesis [mainnet|testnet|signet]

#include <consensus/params.h>
#include <primitives/block.h>

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <iostream>
#include <thread>
#include <vector>

std::atomic<bool> g_found{false};
std::atomic<uint32_t> g_nonce{0};
std::atomic<uint64_t> g_hashCount{0};

// Get target from nBits
uint256 GetTargetFromBits(uint32_t nBits) {
    int nSize = nBits >> 24;
    uint32_t nWord = nBits & 0x007fffff;

    uint256 target;
    if (nSize <= 3) {
        nWord >>= 8 * (3 - nSize);
        std::memset(target.begin(), 0, 32);
        target.begin()[0] = nWord & 0xff;
        target.begin()[1] = (nWord >> 8) & 0xff;
        target.begin()[2] = (nWord >> 16) & 0xff;
    } else {
        std::memset(target.begin(), 0, 32);
        int offset = nSize - 3;
        target.begin()[offset] = nWord & 0xff;
        target.begin()[offset + 1] = (nWord >> 8) & 0xff;
        target.begin()[offset + 2] = (nWord >> 16) & 0xff;
    }
    return target;
}

bool CheckProofOfWork(const uint256& hash, uint32_t nBits) {
    uint256 target = GetTargetFromBits(nBits);
    return hash < target || hash == target;
}

void MineThread(CBlockHeader header, uint32_t startNonce, uint32_t step) {
    uint32_t nonce = startNonce;
    uint64_t localCount = 0;

    while (!g_found.load()) {
        header.nNonce = nonce;
        uint256 hash = header.GetHash();
        localCount++;

        if (CheckProofOfWork(hash, header.nBits)) {
            g_found.store(true);
            g_nonce.store(nonce);
            g_hashCount.fetch_add(localCount);

            std::cout << "\n\n=== GENESIS BLOCK FOUND ===\n";
            std::cout << "nNonce: " << nonce << "\n";
            std::cout << "Block Hash: " << hash.ToString() << "\n";
            std::cout << "Merkle Root: " << header.hashMerkleRoot.ToString() << "\n";
            std::cout << "nBits: 0x" << std::hex << header.nBits << std::dec << "\n";
            std::cout << "nTime: " << header.nTime << "\n";
            return;
        }

        nonce += step;

        // Update global counter periodically
        if (localCount % 10000 == 0) {
            g_hashCount.fetch_add(10000);
            localCount -= 10000;
        }
    }
    g_hashCount.fetch_add(localCount);
}

void SignalHandler(int) {
    g_found.store(true);
    std::cout << "\nInterrupted.\n";
}

int main(int argc, char* argv[]) {
    std::string network = "mainnet";
    int numThreads = std::thread::hardware_concurrency();

    if (argc > 1) {
        network = argv[1];
    }
    if (argc > 2) {
        numThreads = std::atoi(argv[2]);
    }

    std::signal(SIGINT, SignalHandler);

    // Get genesis block based on network
    Consensus::Params params;
    if (network == "mainnet") {
        params = Consensus::MainnetParams();
    } else if (network == "testnet") {
        params = Consensus::TestnetParams();
    } else if (network == "signet") {
        params = Consensus::SignetParams();
    } else if (network == "regtest") {
        params = Consensus::RegtestParams();
    } else {
        std::cerr << "Unknown network: " << network << "\n";
        std::cerr << "Usage: " << argv[0] << " [mainnet|testnet|signet|regtest] [threads]\n";
        return 1;
    }

    CBlock genesis = params.genesisBlock;
    CBlockHeader header = genesis.GetBlockHeader();

    std::cout << "Mining " << network << " genesis block...\n";
    std::cout << "nBits: 0x" << std::hex << header.nBits << std::dec << "\n";
    std::cout << "Target: " << GetTargetFromBits(header.nBits).ToString() << "\n";
    std::cout << "Merkle Root: " << header.hashMerkleRoot.ToString() << "\n";
    std::cout << "Timestamp: " << header.nTime << "\n";
    std::cout << "Threads: " << numThreads << "\n";
    std::cout << "\nSearching for valid nonce...\n\n";

    auto startTime = std::chrono::steady_clock::now();

    // Start mining threads
    std::vector<std::thread> threads;
    for (int i = 0; i < numThreads; i++) {
        threads.emplace_back(MineThread, header, i, numThreads);
    }

    // Progress reporting
    while (!g_found.load()) {
        std::this_thread::sleep_for(std::chrono::seconds(5));
        auto now = std::chrono::steady_clock::now();
        auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(now - startTime).count();
        uint64_t hashes = g_hashCount.load();
        double rate = elapsed > 0 ? static_cast<double>(hashes) / elapsed : 0;
        std::cout << "Elapsed: " << elapsed << "s, Hashes: " << hashes
                  << ", Rate: " << rate << " H/s\r" << std::flush;
    }

    // Wait for threads
    for (auto& t : threads) {
        t.join();
    }

    auto endTime = std::chrono::steady_clock::now();
    auto totalTime = std::chrono::duration_cast<std::chrono::seconds>(endTime - startTime).count();

    std::cout << "\nTotal time: " << totalTime << " seconds\n";
    std::cout << "Total hashes: " << g_hashCount.load() << "\n";

    return g_found.load() ? 0 : 1;
}
