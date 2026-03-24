// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://www.opensource.org/licenses/mit-license.php.

#include <bench/bench.h>
#include <crypto/crypto.h>

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

static const char* DEFAULT_BENCH_FILTER = ".*";
static constexpr int64_t DEFAULT_MIN_TIME_MS{10};

static void PrintUsage(const char* progname)
{
    std::cout << "Usage: " << progname << " [options]\n"
              << "\n"
              << "Options:\n"
              << "  -help                 Show this help message\n"
              << "  -asymptote=<n1,n2,..> Test asymptotic growth of the runtime\n"
              << "  -filter=<regex>       Regular expression filter to select benchmarks\n"
              << "                        (default: " << DEFAULT_BENCH_FILTER << ")\n"
              << "  -list                 List benchmarks without executing them\n"
              << "  -min-time=<ms>        Minimum runtime per benchmark in milliseconds\n"
              << "                        (default: " << DEFAULT_MIN_TIME_MS << ")\n"
              << "  -output-csv=<file>    Generate CSV file with benchmark results\n"
              << "  -output-json=<file>   Generate JSON file with benchmark results\n"
              << "  -sanity-check         Run benchmarks for one iteration (testing mode)\n"
              << "\n"
              << "Description:\n"
              << "\n"
              << "  bench_intcoin executes microbenchmarks. The quality of the benchmark results\n"
              << "  highly depend on the stability of the machine. Tips for stable results:\n"
              << "\n"
              << "  * Use pyperf [1] to disable frequency scaling, turbo boost etc. For best\n"
              << "    results, use CPU pinning and CPU isolation (see [2]).\n"
              << "\n"
              << "  * Each call of run() should do exactly the same work. E.g. inserting into\n"
              << "    a std::vector doesn't do that as it will reallocate on certain calls.\n"
              << "\n"
              << "  * If results are still not reliable, increase runtime with e.g.\n"
              << "    -min-time=5000 to let a benchmark run for at least 5 seconds.\n"
              << "\n"
              << "  * bench_intcoin uses nanobench [3] for which there is extensive\n"
              << "    documentation available online.\n"
              << "\n"
              << "Environment Variables:\n"
              << "\n"
              << "  To attach a profiler you can run a benchmark in endless mode:\n"
              << "\n"
              << "    NANOBENCH_ENDLESS=Dilithium5_Verify ./bench_intcoin -filter=Dilithium5_Verify\n"
              << "\n"
              << "  To suppress stability warnings:\n"
              << "\n"
              << "    NANOBENCH_SUPPRESS_WARNINGS=1 ./bench_intcoin\n"
              << "\n"
              << "Notes:\n"
              << "\n"
              << "  1. pyperf\n"
              << "     https://github.com/psf/pyperf\n"
              << "\n"
              << "  2. CPU pinning & isolation\n"
              << "     https://pyperf.readthedocs.io/en/latest/system.html\n"
              << "\n"
              << "  3. nanobench\n"
              << "     https://github.com/martinus/nanobench\n"
              << "\n";
}

// parses a comma separated list like "10,20,30,50"
static std::vector<double> parseAsymptote(const std::string& str)
{
    std::stringstream ss(str);
    std::vector<double> numbers;
    double d;
    char c;
    while (ss >> d) {
        numbers.push_back(d);
        ss >> c;
    }
    return numbers;
}

static std::string getArgValue(const std::string& arg, const std::string& prefix)
{
    if (arg.size() > prefix.size() && arg.substr(0, prefix.size()) == prefix) {
        return arg.substr(prefix.size());
    }
    return "";
}

int main(int argc, char** argv)
{
    benchmark::Args args;
    args.regex_filter = DEFAULT_BENCH_FILTER;
    args.min_time = std::chrono::milliseconds(DEFAULT_MIN_TIME_MS);

    // Parse command line arguments
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];

        if (arg == "-help" || arg == "--help" || arg == "-h") {
            PrintUsage(argv[0]);
            return EXIT_SUCCESS;
        } else if (arg == "-list" || arg == "--list") {
            args.is_list_only = true;
        } else if (arg == "-sanity-check" || arg == "--sanity-check") {
            args.sanity_check = true;
        } else {
            std::string value;

            value = getArgValue(arg, "-asymptote=");
            if (value.empty()) value = getArgValue(arg, "--asymptote=");
            if (!value.empty()) {
                args.asymptote = parseAsymptote(value);
                continue;
            }

            value = getArgValue(arg, "-filter=");
            if (value.empty()) value = getArgValue(arg, "--filter=");
            if (!value.empty()) {
                args.regex_filter = value;
                continue;
            }

            value = getArgValue(arg, "-min-time=");
            if (value.empty()) value = getArgValue(arg, "--min-time=");
            if (!value.empty()) {
                try {
                    args.min_time = std::chrono::milliseconds(std::stoll(value));
                } catch (...) {
                    std::cerr << "Error: Invalid value for -min-time: " << value << std::endl;
                    return EXIT_FAILURE;
                }
                continue;
            }

            value = getArgValue(arg, "-output-csv=");
            if (value.empty()) value = getArgValue(arg, "--output-csv=");
            if (!value.empty()) {
                args.output_csv = value;
                continue;
            }

            value = getArgValue(arg, "-output-json=");
            if (value.empty()) value = getArgValue(arg, "--output-json=");
            if (!value.empty()) {
                args.output_json = value;
                continue;
            }

            std::cerr << "Error: Unknown argument: " << arg << std::endl;
            PrintUsage(argv[0]);
            return EXIT_FAILURE;
        }
    }

    try {
        // Initialize crypto subsystem
        if (crypto::Initialize() != crypto::CryptoError::OK) {
            std::cerr << "Error: Failed to initialize crypto subsystem" << std::endl;
            return EXIT_FAILURE;
        }

        benchmark::BenchRunner::RunAll(args);

        crypto::Shutdown();

        return EXIT_SUCCESS;
    } catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << std::endl;
        crypto::Shutdown();
        return EXIT_FAILURE;
    }
}
