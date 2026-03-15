// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_MINING_MINER_H
#define INTCOIN_MINING_MINER_H

#include <mining/block_template.h>
#include <primitives/block.h>
#include <script/script.h>

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace Consensus {
struct Params;
}

namespace storage {
class ChainStateManager;
}

namespace mining {

class IProofOfWork;

/**
 * Mining statistics (thread-safe).
 *
 * SECURITY: All counters are atomic to prevent data races when accessed
 * from multiple mining threads. Hash rate uses atomic<double> with relaxed
 * ordering since exact precision is not critical for display purposes.
 */
struct MiningStats {
    std::atomic<uint64_t> nHashesComputed{0};    // Total hashes computed
    std::atomic<uint64_t> nBlocksFound{0};       // Blocks found
    std::atomic<uint64_t> nBlocksSubmitted{0};   // Blocks submitted
    std::atomic<uint64_t> nBlocksAccepted{0};    // Blocks accepted
    std::atomic<int64_t> nStartTime{0};          // Mining start time (unix timestamp)
    std::atomic<double> dHashRate{0.0};          // Current hash rate (H/s)

    void Reset() {
        nHashesComputed.store(0, std::memory_order_relaxed);
        nBlocksFound.store(0, std::memory_order_relaxed);
        nBlocksSubmitted.store(0, std::memory_order_relaxed);
        nBlocksAccepted.store(0, std::memory_order_relaxed);
        nStartTime.store(0, std::memory_order_relaxed);
        dHashRate.store(0.0, std::memory_order_relaxed);
    }

    // Copy constructor for GetStats() - copies atomic values
    MiningStats() = default;
    MiningStats(const MiningStats& other) {
        nHashesComputed.store(other.nHashesComputed.load(std::memory_order_relaxed), std::memory_order_relaxed);
        nBlocksFound.store(other.nBlocksFound.load(std::memory_order_relaxed), std::memory_order_relaxed);
        nBlocksSubmitted.store(other.nBlocksSubmitted.load(std::memory_order_relaxed), std::memory_order_relaxed);
        nBlocksAccepted.store(other.nBlocksAccepted.load(std::memory_order_relaxed), std::memory_order_relaxed);
        nStartTime.store(other.nStartTime.load(std::memory_order_relaxed), std::memory_order_relaxed);
        dHashRate.store(other.dHashRate.load(std::memory_order_relaxed), std::memory_order_relaxed);
    }
    MiningStats& operator=(const MiningStats& other) {
        if (this != &other) {
            nHashesComputed.store(other.nHashesComputed.load(std::memory_order_relaxed), std::memory_order_relaxed);
            nBlocksFound.store(other.nBlocksFound.load(std::memory_order_relaxed), std::memory_order_relaxed);
            nBlocksSubmitted.store(other.nBlocksSubmitted.load(std::memory_order_relaxed), std::memory_order_relaxed);
            nBlocksAccepted.store(other.nBlocksAccepted.load(std::memory_order_relaxed), std::memory_order_relaxed);
            nStartTime.store(other.nStartTime.load(std::memory_order_relaxed), std::memory_order_relaxed);
            dHashRate.store(other.dHashRate.load(std::memory_order_relaxed), std::memory_order_relaxed);
        }
        return *this;
    }
};

/**
 * Mining result.
 */
struct MiningResult {
    bool fSuccess{false};           // True if block found
    CBlock block;                   // The mined block
    uint64_t nHashesComputed{0};    // Hashes computed this attempt
    int64_t nElapsedMs{0};          // Time elapsed in milliseconds
    std::string strError;           // Error message if failed

    bool IsSuccess() const { return fSuccess; }
    double GetHashRate() const {
        return nElapsedMs > 0 ? (nHashesComputed * 1000.0 / nElapsedMs) : 0;
    }
};

/**
 * Mining configuration.
 */
struct MinerConfig {
    CScript coinbaseScript;         // Output script for mining rewards
    std::string coinbaseMessage;    // Optional coinbase message
    int nThreads{1};                // Number of mining threads
    bool fMineOnStart{false};       // Start mining immediately
    uint32_t nNonceRange{0x10000};  // Nonces per iteration before template refresh
};

/**
 * Callback for new blocks found.
 */
using BlockFoundCallback = std::function<void(const CBlock& block)>;

/**
 * Mining manager.
 *
 * Coordinates block template creation, mining threads, and block submission.
 */
class Miner {
public:
    /**
     * Create a miner.
     *
     * @param chainman Chain state manager
     * @param params Consensus parameters
     * @param pow Proof-of-work implementation
     * @param config Miner configuration
     */
    Miner(storage::ChainStateManager& chainman,
          const Consensus::Params& params,
          IProofOfWork& pow,
          const MinerConfig& config = {});

    ~Miner();

    // Non-copyable
    Miner(const Miner&) = delete;
    Miner& operator=(const Miner&) = delete;

    /**
     * Start mining.
     */
    bool Start();

    /**
     * Stop mining.
     */
    void Stop();

    /**
     * Check if mining is active.
     */
    bool IsMining() const { return m_mining; }

    /**
     * Mine a single block (blocking).
     *
     * @param maxAttempts Maximum nonce attempts (0 = unlimited)
     * @return Mining result
     */
    MiningResult MineBlock(uint64_t maxAttempts = 0);

    /**
     * Generate blocks (regtest mining).
     *
     * @param nBlocks Number of blocks to generate
     * @return Vector of block hashes
     */
    std::vector<uint256> GenerateBlocks(int nBlocks);

    /**
     * Get current mining statistics.
     */
    MiningStats GetStats() const;

    /**
     * Reset mining statistics.
     */
    void ResetStats();

    /**
     * Set callback for new blocks found.
     */
    void SetBlockFoundCallback(BlockFoundCallback callback);

    /**
     * Get the current block template.
     */
    std::shared_ptr<BlockTemplate> GetCurrentTemplate() const;

    /**
     * Force template refresh.
     */
    void RefreshTemplate();

    /**
     * Update miner configuration.
     */
    void SetConfig(const MinerConfig& config);
    const MinerConfig& GetConfig() const { return m_config; }

    /**
     * Set the number of mining threads.
     */
    void SetThreadCount(int nThreads);
    int GetThreadCount() const { return m_config.nThreads; }

private:
    storage::ChainStateManager& m_chainman;
    const Consensus::Params& m_params;
    IProofOfWork& m_pow;
    MinerConfig m_config;

    std::atomic<bool> m_mining{false};
    std::atomic<bool> m_shutdown{false};
    mutable std::mutex m_mutex;

    std::vector<std::thread> m_threads;
    std::shared_ptr<BlockTemplate> m_currentTemplate;
    MiningStats m_stats;
    BlockFoundCallback m_onBlockFound;

    // SECURITY: Hash rate tracking state - instance members instead of statics
    // to avoid data races between multiple Miner instances or threads
    std::chrono::steady_clock::time_point m_lastHashRateUpdate;
    std::atomic<uint64_t> m_lastHashCount{0};
    std::mutex m_hashRateMutex;

    void MiningThread(int threadId);
    void UpdateTemplate();
    bool SubmitBlock(const CBlock& block);
    void UpdateHashRate();
};

/**
 * Create a miner for standalone operation.
 *
 * @param chainman Chain state manager
 * @param params Consensus parameters
 * @param coinbaseScript Output script for rewards
 * @return Miner instance
 */
std::unique_ptr<Miner> CreateMiner(
    storage::ChainStateManager& chainman,
    const Consensus::Params& params,
    const CScript& coinbaseScript);

} // namespace mining

#endif // INTCOIN_MINING_MINER_H
