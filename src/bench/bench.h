// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://www.opensource.org/licenses/mit-license.php.

#ifndef INTCOIN_BENCH_BENCH_H
#define INTCOIN_BENCH_BENCH_H

#include <bench/nanobench.h>

#include <chrono>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <vector>

/*
 * Usage:

static void NameOfYourBenchmarkFunction(benchmark::Bench& bench)
{
    ...do any setup needed...

    bench.run([&] {
         ...do stuff you want to time; refer to src/bench/nanobench.h
            for more information and the options that can be passed here...
    });

    ...do any cleanup needed...
}

BENCHMARK(NameOfYourBenchmarkFunction);

 */

// Utility macros for token pasting
#define PASTE2_IMPL(x, y) x##y
#define PASTE2(x, y) PASTE2_IMPL(x, y)
#define STRINGIZE_IMPL(x) #x
#define STRINGIZE(x) STRINGIZE_IMPL(x)

namespace benchmark {

using ankerl::nanobench::Bench;

using BenchFunction = std::function<void(Bench&)>;

struct Args {
    bool is_list_only{false};
    bool sanity_check{false};
    std::chrono::milliseconds min_time{10};
    std::vector<double> asymptote;
    std::filesystem::path output_csv;
    std::filesystem::path output_json;
    std::string regex_filter{".*"};
    std::vector<std::string> setup_args;
};

class BenchRunner
{
    // maps from "name" -> function
    using BenchmarkMap = std::map<std::string, BenchFunction>;
    static BenchmarkMap& benchmarks();

public:
    BenchRunner(std::string name, BenchFunction func);

    static void RunAll(const Args& args);
};
} // namespace benchmark

// Macro expansion documentation (not commented-out code):
// BENCHMARK(foo) expands to:  benchmark::BenchRunner bench_runner_foo{"foo", foo}
#define BENCHMARK(n) \
    benchmark::BenchRunner PASTE2(bench_runner_, n) { STRINGIZE(n), n }

#endif // INTCOIN_BENCH_BENCH_H
