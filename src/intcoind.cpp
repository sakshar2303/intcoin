// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <node/node.h>
#include <util/config.h>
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

} // namespace

int main(int argc, char* argv[]) {
    // Check for help/version first (before loading config)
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
    }

    // Initialize configuration from config file and command line
    // This reads intcoin.conf from data directory and merges with command line args
    std::vector<std::string> configErrors;
    std::filesystem::path defaultDataDir = node::GetDefaultDataDir(net::ChainType::MAINNET);
    std::cout << "Config: default datadir=" << defaultDataDir.string() << std::endl;
    util::InitConfig(argc, argv, defaultDataDir, configErrors);

    util::Config& cfg = util::GetConfig();
    std::cout << "Config: loaded from datadir=" << cfg.GetDataDir().string() << std::endl;
    std::cout << "Config: rpcuser value present=" << (cfg.HasKey("rpcuser") ? "yes" : "no") << std::endl;

    // Log any config warnings (non-fatal)
    for (const auto& warning : configErrors) {
        std::cerr << "Config warning: " << warning << std::endl;
    }

    // Build NodeConfig from util::Config
    node::NodeConfig config;

    // Network selection
    if (cfg.GetBool("testnet")) {
        config.network = net::ChainType::TESTNET;
    } else if (cfg.GetBool("regtest")) {
        config.network = net::ChainType::REGTEST;
    } else if (cfg.GetBool("signet")) {
        config.network = net::ChainType::SIGNET;
    }

    // Data directory
    if (auto datadir = cfg.Get("datadir")) {
        config.datadir = *datadir;
    } else {
        config.datadir = node::GetDefaultDataDir(config.network);
    }

    // Network settings
    const auto& netParams = node::GetNetworkParams(config.network);
    config.port = static_cast<uint16_t>(cfg.GetInt("port", netParams.nDefaultPort));
    config.rpcPort = static_cast<uint16_t>(cfg.GetInt("rpcport", netParams.nDefaultPort + 1));
    config.maxConnections = static_cast<int>(cfg.GetInt("maxconnections", 125));

    // RPC authentication - read from config file
    config.rpcUser = cfg.GetOr("rpcuser", "");
    config.rpcPassword = cfg.GetOr("rpcpassword", "");

    // Debug: print config values
    if (!config.rpcUser.empty()) {
        std::cout << "RPC auth: user=" << config.rpcUser << " (password set: "
                  << (!config.rpcPassword.empty() ? "yes" : "no") << ")" << std::endl;
    } else {
        std::cout << "RPC auth: using cookie authentication" << std::endl;
    }

    // External IPs
    auto externalIPs = cfg.GetMulti("externalip");
    for (const auto& ip : externalIPs) {
        config.externalIP.push_back(ip);
    }

    // Debug mode
    config.debug = cfg.GetBool("debug");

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
