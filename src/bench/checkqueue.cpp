// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://www.opensource.org/licenses/mit-license.php.

#include <bench/bench.h>
#include <crypto/crypto.h>
#include <util/checkqueue.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <string>
#include <thread>
#include <utility>
#include <vector>

static const size_t BATCHES = 101;
static const size_t BATCH_SIZE = 30;

// This benchmark tests the CCheckQueue with a simple job that always succeeds.
// Measures the overhead of the queue coordination.
static void CCheckQueueSpeedSimpleJob(benchmark::Bench& bench)
{
    // We need at least 2 cores for meaningful results
    if (std::thread::hardware_concurrency() <= 1) return;

    struct SimpleJob {
        std::optional<std::string> operator()() {
            return std::nullopt;  // Always succeeds
        }
    };

    int worker_threads = static_cast<int>(std::thread::hardware_concurrency()) - 1;
    util::CCheckQueue<SimpleJob> queue(static_cast<size_t>(worker_threads));
    queue.StartWorkers();

    // Create batches
    std::vector<std::vector<SimpleJob>> vBatches(BATCHES);
    for (auto& vChecks : vBatches) {
        vChecks.resize(BATCH_SIZE);
    }

    bench.minEpochIterations(10).batch(BATCH_SIZE * BATCHES).unit("job").run([&] {
        util::CCheckQueueControl<SimpleJob> control(&queue);
        for (auto vChecks : vBatches) {
            control.Add(std::move(vChecks));
        }
        // control waits for completion by RAII, but call explicitly for clarity
        (void)control.Complete();
    });

    queue.StopWorkers();
}

// Benchmark with actual cryptographic work (Dilithium5 verification)
static void CCheckQueueSpeedDilithiumVerify(benchmark::Bench& bench)
{
    // We need at least 2 cores for meaningful results
    if (std::thread::hardware_concurrency() <= 1) return;

    crypto::Initialize();
    auto& scheme = crypto::GetSignatureScheme();

    // Pre-generate keys and signatures
    struct VerifyJob {
        crypto::PublicKeyBytes pk;
        std::vector<uint8_t> message;
        crypto::SignatureBytes sig;

        std::optional<std::string> operator()() {
            if (crypto::GetSignatureScheme().Verify(pk, message, sig) != crypto::CryptoError::OK) {
                return "Verification failed";
            }
            return std::nullopt;
        }
    };

    // Generate test data
    std::vector<VerifyJob> jobs;
    jobs.reserve(BATCH_SIZE);
    for (size_t i = 0; i < BATCH_SIZE; ++i) {
        crypto::SecretKeyBytes sk;
        crypto::PublicKeyBytes pk;
        scheme.GenerateKeyPair(sk, pk);

        std::vector<uint8_t> message(32);
        for (size_t j = 0; j < 32; ++j) {
            message[j] = static_cast<uint8_t>((i * 32 + j) & 0xFF);
        }

        crypto::SignatureBytes sig;
        scheme.Sign(sk, message, sig);

        jobs.push_back({std::move(pk), std::move(message), std::move(sig)});
    }

    int worker_threads = static_cast<int>(std::thread::hardware_concurrency()) - 1;
    util::CCheckQueue<VerifyJob> queue(static_cast<size_t>(worker_threads));
    queue.StartWorkers();

    // Use fewer batches for this heavier benchmark
    constexpr size_t NUM_BATCHES = 10;

    bench.minEpochIterations(1).batch(BATCH_SIZE * NUM_BATCHES).unit("verify").run([&] {
        util::CCheckQueueControl<VerifyJob> control(&queue);
        for (size_t b = 0; b < NUM_BATCHES; ++b) {
            std::vector<VerifyJob> batch;
            batch.reserve(BATCH_SIZE);
            for (const auto& job : jobs) {
                batch.push_back(job);  // Copy job data
            }
            control.Add(std::move(batch));
        }
        (void)control.Complete();
    });

    queue.StopWorkers();
}

// Benchmark with variable-sized work items (simulates script validation)
static void CCheckQueueSpeedVariableWork(benchmark::Bench& bench)
{
    // We need at least 2 cores for meaningful results
    if (std::thread::hardware_concurrency() <= 1) return;

    struct VariableWorkJob {
        size_t work_amount;

        std::optional<std::string> operator()() {
            // Simulate variable work with a simple hash operation
            volatile size_t result = 0;
            for (size_t i = 0; i < work_amount; ++i) {
                result += i;
            }
            ankerl::nanobench::doNotOptimizeAway(result);
            return std::nullopt;
        }
    };

    std::mt19937 rng(42);  // Fixed seed for reproducibility
    std::uniform_int_distribution<size_t> dist(100, 10000);

    // Create batches with varying work amounts
    std::vector<std::vector<VariableWorkJob>> vBatches(BATCHES);
    for (auto& vChecks : vBatches) {
        vChecks.reserve(BATCH_SIZE);
        for (size_t x = 0; x < BATCH_SIZE; ++x) {
            vChecks.push_back({dist(rng)});
        }
    }

    int worker_threads = static_cast<int>(std::thread::hardware_concurrency()) - 1;
    util::CCheckQueue<VariableWorkJob> queue(static_cast<size_t>(worker_threads));
    queue.StartWorkers();

    bench.minEpochIterations(10).batch(BATCH_SIZE * BATCHES).unit("job").run([&] {
        util::CCheckQueueControl<VariableWorkJob> control(&queue);
        for (auto vChecks : vBatches) {
            control.Add(std::move(vChecks));
        }
        (void)control.Complete();
    });

    queue.StopWorkers();
}

BENCHMARK(CCheckQueueSpeedSimpleJob);
BENCHMARK(CCheckQueueSpeedDilithiumVerify);
BENCHMARK(CCheckQueueSpeedVariableWork);
