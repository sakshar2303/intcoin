// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <node/node.h>
#include <util/logging.h>

#include <csignal>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <string>

namespace {

// SECURITY: Global state for signal handling.
// g_shutdown_requested is atomic for safe signal handler access.
// g_node uses atomic pointer to prevent data races when accessed from signal handler.
// Note: std::cout in signal handlers is technically unsafe per POSIX but widely works.
std::atomic<bool> g_shutdown_requested{false};
std::atomic<node::Node*> g_node{nullptr};

void SignalHandler(int signum) {
    if (signum == SIGINT || signum == SIGTERM) {
        // Set flag first (always safe with atomic)
        g_shutdown_requested.store(true, std::memory_order_release);

        // Load node pointer atomically and stop if valid
        node::Node* nodePtr = g_node.load(std::memory_order_acquire);
        if (nodePtr) {
            nodePtr->Stop();
        }

        // Note: std::cout is not strictly signal-safe but works in practice.
        // A truly safe implementation would use write() directly.
        std::cout << "\nShutdown requested, please wait..." << std::endl;
    }
}

void PrintUsage(const char* progname) {
    std::cout << "INTcoin Core Daemon version 1.0.0\n\n";
    std::cout << "Usage: " << progname << " [options]\n\n";
    std::cout << "Options:\n";
    std::cout << "  -datadir=<dir>      Specify data directory\n";
    std::cout << "  -testnet            Use the test network\n";
    std::cout << "  -regtest            Use the regression test network\n";
    std::cout << "  -signet             Use the signet network\n";
    std::cout << "  -port=<port>        Listen for connections on <port> (default: 2210)\n";
    std::cout << "  -rpcport=<port>     Listen for RPC connections on <port> (default: 2211)\n";
    std::cout << "  -rpcuser=<user>     RPC username\n";
    std::cout << "  -rpcpassword=<pass> RPC password\n";
    std::cout << "  -maxconnections=<n> Maximum total connections (default: 125)\n";
    std::cout << "  -externalip=<ip>    Specify external IP for NAT (can be used multiple times)\n";
    std::cout << "  -debug              Enable debug output\n";
    std::cout << "  -help               Print this help message and exit\n";
    std::cout << "  -version            Print version and exit\n";
}

void PrintVersion() {
    std::cout << "INTcoin Core Daemon version 1.0.0\n";
    std::cout << "Copyright (c) 2024-2026 The INTcoin Core developers\n";
}

bool ParseArg(const std::string& arg, const std::string& prefix, std::string& value) {
    if (arg.find(prefix + "=") == 0) {
        value = arg.substr(prefix.length() + 1);
        return true;
    }
    return false;
}

} // namespace

int main(int argc, char* argv[]) {
    node::NodeConfig config;
    std::string value;

    // Parse command line arguments
    for (int i = 1; i < argc; i++) {
        std::string arg = argv[i];

        if (arg == "-help" || arg == "--help" || arg == "-h") {
            PrintUsage(argv[0]);
            return EXIT_SUCCESS;
        }

        if (arg == "-version" || arg == "--version" || arg == "-v") {
            PrintVersion();
            return EXIT_SUCCESS;
        }

        if (arg == "-testnet") {
            config.network = net::ChainType::TESTNET;
            continue;
        }

        if (arg == "-regtest") {
            config.network = net::ChainType::REGTEST;
            continue;
        }

        if (arg == "-signet") {
            config.network = net::ChainType::SIGNET;
            continue;
        }

        if (arg == "-debug") {
            config.debug = true;
            continue;
        }

        if (ParseArg(arg, "-datadir", value)) {
            config.datadir = value;
            continue;
        }

        if (ParseArg(arg, "-port", value)) {
            config.port = static_cast<uint16_t>(std::stoi(value));
            continue;
        }

        if (ParseArg(arg, "-rpcport", value)) {
            config.rpcPort = static_cast<uint16_t>(std::stoi(value));
            continue;
        }

        if (ParseArg(arg, "-rpcuser", value)) {
            config.rpcUser = value;
            continue;
        }

        if (ParseArg(arg, "-rpcpassword", value)) {
            config.rpcPassword = value;
            continue;
        }

        if (ParseArg(arg, "-maxconnections", value)) {
            config.maxConnections = std::stoi(value);
            continue;
        }

        if (ParseArg(arg, "-externalip", value)) {
            config.externalIP.push_back(value);
            continue;
        }

        std::cerr << "Unknown option: " << arg << std::endl;
        PrintUsage(argv[0]);
        return EXIT_FAILURE;
    }

    // Set default data directory if not specified
    if (config.datadir.empty()) {
        config.datadir = node::GetDefaultDataDir(config.network);
    }

    // Set default ports based on network
    const auto& netParams = node::GetNetworkParams(config.network);
    if (config.port == 2210 && config.network != net::ChainType::MAINNET) {
        config.port = netParams.nDefaultPort;
    }

    // Set up signal handlers
    std::signal(SIGINT, SignalHandler);
    std::signal(SIGTERM, SignalHandler);
#ifndef _WIN32
    std::signal(SIGHUP, SIG_IGN);
    std::signal(SIGPIPE, SIG_IGN);
#endif

    // Initialize logging
    if (config.debug) {
        logging::GetLogger().Initialize(logging::Level::DEBUG, logging::Category::ALL);
        logging::GetLogger().AddSink(std::make_shared<logging::ConsoleSink>());
        std::cout << "Debug logging enabled" << std::endl;
    } else {
        logging::GetLogger().Initialize(logging::Level::WARNING, logging::Category::ALL);
    }

    // Print startup message
    std::cout << "INTcoin Core Daemon version 1.0.0" << std::endl;
    std::cout << "Network: " << netParams.networkName << std::endl;
    std::cout << "Data directory: " << config.datadir.string() << std::endl;
    std::cout << "Listening on port " << config.port << std::endl;

    // Create and initialize node
    node::Node node;
    g_node.store(&node, std::memory_order_release);

    std::cout << "Initializing node..." << std::endl;

    if (!node.Initialize(config)) {
        std::cerr << "Failed to initialize node" << std::endl;
        return EXIT_FAILURE;
    }

    std::cout << "Starting node..." << std::endl;

    if (!node.Start()) {
        std::cerr << "Failed to start node" << std::endl;
        return EXIT_FAILURE;
    }

    std::cout << "Node started successfully. Press Ctrl+C to stop." << std::endl;

    // Main loop - just wait for shutdown
    while (!g_shutdown_requested.load(std::memory_order_acquire)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));

        // Print periodic status (every 30 seconds)
        static auto lastStatus = std::chrono::steady_clock::now();
        auto now = std::chrono::steady_clock::now();
        if (now - lastStatus > std::chrono::seconds(30)) {
            auto stats = node.GetStats();
            std::cout << "Height: " << stats.chainHeight
                      << " | Connections: " << stats.connectionCount
                      << " | Mempool: " << stats.mempoolSize << " txs"
                      << std::endl;
            lastStatus = now;
        }
    }

    std::cout << "Shutting down..." << std::endl;
    node.Shutdown();
    std::cout << "Shutdown complete." << std::endl;

    g_node.store(nullptr, std::memory_order_release);
    return EXIT_SUCCESS;
}
