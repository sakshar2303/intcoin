// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://www.opensource.org/licenses/mit-license.php.

#include <bench/bench.h>

#include <chrono>
#include <fstream>
#include <functional>
#include <iostream>
#include <optional>
#include <regex>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace std::chrono_literals;

namespace {

// Security: Validate and sanitize output path to prevent path traversal attacks
std::optional<std::filesystem::path> SanitizeOutputPath(const std::filesystem::path& file) {
    if (file.empty()) {
        return std::nullopt;
    }

    // Reject paths with traversal sequences
    std::string pathStr = file.string();
    if (pathStr.find("..") != std::string::npos) {
        return std::nullopt;
    }

    // Canonicalize the path to resolve symlinks and normalize
    std::error_code ec;
    std::filesystem::path canonical;

    // Get the parent directory and filename separately
    auto parent = file.parent_path();
    auto filename = file.filename();

    if (parent.empty()) {
        // File in current directory - use current working directory
        parent = std::filesystem::current_path(ec);
        if (ec) {
            return std::nullopt;
        }
    }

    // Canonicalize the parent directory (must exist for canonical())
    if (std::filesystem::exists(parent)) {
        canonical = std::filesystem::canonical(parent, ec);
    } else {
        canonical = std::filesystem::weakly_canonical(parent, ec);
    }
    if (ec) {
        return std::nullopt;
    }

    // Combine canonical parent with filename
    canonical /= filename;

    // Final check: ensure no ".." in result (shouldn't happen after canonical, but be safe)
    if (canonical.string().find("..") != std::string::npos) {
        return std::nullopt;
    }

    return canonical;
}

void GenerateTemplateResults(const std::vector<ankerl::nanobench::Result>& benchmarkResults,
                              const std::filesystem::path& file, const char* tpl)
{
    if (benchmarkResults.empty() || file.empty()) {
        // nothing to write, bail out
        return;
    }

    // Security: Validate and sanitize output path before use
    auto sanitizedPath = SanitizeOutputPath(file);
    if (!sanitizedPath) {
        std::cout << "Invalid output path: " << file << std::endl;
        return;
    }

    // codeql[cpp/path-injection] - Path sanitized: canonicalized, no traversal sequences
    std::ofstream fout{*sanitizedPath};
    if (fout.is_open()) {
        ankerl::nanobench::render(tpl, benchmarkResults, fout);
        std::cout << "Created " << *sanitizedPath << std::endl;
    } else {
        std::cout << "Could not write to file " << *sanitizedPath << std::endl;
    }
}

} // namespace

namespace benchmark {

BenchRunner::BenchmarkMap& BenchRunner::benchmarks()
{
    static BenchmarkMap benchmarks_map;
    return benchmarks_map;
}

BenchRunner::BenchRunner(std::string name, BenchFunction func)
{
    auto result = benchmarks().try_emplace(std::move(name), std::move(func));
    if (!result.second) {
        throw std::runtime_error("Duplicate benchmark name: " + result.first->first);
    }
}

void BenchRunner::RunAll(const Args& args)
{
    std::regex reFilter(args.regex_filter);
    std::smatch baseMatch;

    if (args.sanity_check) {
        std::cout << "Running with -sanity-check option, output is being suppressed as benchmark results will be useless." << std::endl;
    }

    std::vector<ankerl::nanobench::Result> benchmarkResults;
    for (const auto& [name, func] : benchmarks()) {

        if (!std::regex_match(name, baseMatch, reFilter)) {
            continue;
        }

        if (args.is_list_only) {
            std::cout << name << std::endl;
            continue;
        }

        Bench bench;
        if (args.sanity_check) {
            bench.epochs(1).epochIterations(1);
            bench.output(nullptr);
        }
        bench.name(name);
        if (args.min_time > 0ms) {
            // convert to nanos before dividing to reduce rounding errors
            std::chrono::nanoseconds min_time_ns = args.min_time;
            bench.minEpochTime(min_time_ns / bench.epochs());
        }

        if (args.asymptote.empty()) {
            func(bench);
        } else {
            for (auto n : args.asymptote) {
                bench.complexityN(n);
                func(bench);
            }
            std::cout << bench.complexityBigO() << std::endl;
        }

        if (!bench.results().empty()) {
            benchmarkResults.push_back(bench.results().back());
        }
    }

    GenerateTemplateResults(benchmarkResults, args.output_csv, "# Benchmark, evals, iterations, total, min, max, median\n"
                                                               "{{#result}}{{name}}, {{epochs}}, {{average(iterations)}}, {{sumProduct(iterations, elapsed)}}, {{minimum(elapsed)}}, {{maximum(elapsed)}}, {{median(elapsed)}}\n"
                                                               "{{/result}}");
    GenerateTemplateResults(benchmarkResults, args.output_json, ankerl::nanobench::templates::json());
}

} // namespace benchmark
