// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <node/node.h>
#include <util/config.h>
#include <util/logging.h>

#include <csignal>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <string>

#ifndef _WIN32
#include <unistd.h>
#include <sys/stat.h>
#include <fcntl.h>
#endif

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
    std::cout << "  -signetchallenge=<hex> Custom signet challenge script (hex)\n";
    std::cout << "  -port=<port>        Listen for connections on <port> (default: 2210)\n";
    std::cout << "  -rpcport=<port>     Listen for RPC connections on <port> (default: 2211)\n";
    std::cout << "  -rpcbind=<addr>     Bind RPC to <addr> (default: 127.0.0.1)\n";
    std::cout << "  -rpcuser=<user>     RPC username\n";
    std::cout << "  -rpcpassword=<pass> RPC password\n";
    std::cout << "  -maxconnections=<n> Maximum total connections (default: 125)\n";
    std::cout << "  -externalip=<ip>    Specify external IP for NAT (can be used multiple times)\n";
    std::cout << "  -debug              Enable debug output\n";
#ifndef _WIN32
    std::cout << "  -daemon             Run in the background as a daemon\n";
#endif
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
    util::InitConfig(argc, argv, node::GetDefaultDataDir(net::ChainType::MAINNET), configErrors);

    util::Config& cfg = util::GetConfig();

    // Build NodeConfig from util::Config
    node::NodeConfig config;

    // Network selection
    if (cfg.GetBool("testnet")) {
        config.network = net::ChainType::TESTNET;
    } else if (cfg.GetBool("regtest")) {
        config.network = net::ChainType::REGTEST;
    } else if (cfg.GetBool("signet")) {
        config.network = net::ChainType::SIGNET;
        config.signetChallenge = cfg.GetOr("signetchallenge", "");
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
    config.rpcBindAddress = cfg.GetOr("rpcbind", "127.0.0.1");
    config.maxConnections = static_cast<int>(cfg.GetInt("maxconnections", 125));

    // RPC authentication - read from config file
    config.rpcUser = cfg.GetOr("rpcuser", "");
    config.rpcPassword = cfg.GetOr("rpcpassword", "");

    // Block explorer settings
    config.enableExplorer = cfg.GetBool("explorer", false);
    config.explorerPort = static_cast<uint16_t>(cfg.GetInt("explorerport", netParams.nDefaultPort + 70));  // 2280 for mainnet
    config.explorerBindAddress = cfg.GetOr("explorerbind", "127.0.0.1");

    // Prometheus metrics settings
    config.enableMetrics = cfg.GetBool("metrics", false);
    config.metricsPort = static_cast<uint16_t>(cfg.GetInt("metricsport", 9090));
    config.metricsBindAddress = cfg.GetOr("metricsbind", "127.0.0.1");

    // External IPs
    auto externalIPs = cfg.GetMulti("externalip");
    for (const auto& ip : externalIPs) {
        config.externalIP.push_back(ip);
    }

    // Debug mode
    config.debug = cfg.GetBool("debug");

#ifndef _WIN32
    // Daemonize if requested (before logging setup)
    if (cfg.GetBool("daemon")) {
        // Fork to background
        pid_t pid = fork();
        if (pid < 0) {
            std::cerr << "Error: Failed to fork daemon process" << std::endl;
            return EXIT_FAILURE;
        }
        if (pid > 0) {
            // Parent process - exit successfully
            std::cout << "INTcoin Core daemon started with PID " << pid << std::endl;
            return EXIT_SUCCESS;
        }

        // Child process - continue as daemon
        // Create new session and process group
        if (setsid() < 0) {
            std::cerr << "Error: Failed to create new session" << std::endl;
            return EXIT_FAILURE;
        }

        // Change to root directory to avoid holding directory locks
        if (chdir("/") < 0) {
            // Non-fatal, just log
            std::cerr << "Warning: Failed to change to root directory" << std::endl;
        }

        // Set file mode mask
        umask(0077);

        // Close standard file descriptors (daemon should not use console)
        close(STDIN_FILENO);
        close(STDOUT_FILENO);
        close(STDERR_FILENO);

        // Redirect to /dev/null
        int devNull = open("/dev/null", O_RDWR);
        if (devNull >= 0) {
            dup2(devNull, STDIN_FILENO);
            dup2(devNull, STDOUT_FILENO);
            dup2(devNull, STDERR_FILENO);
            if (devNull > STDERR_FILENO) {
                close(devNull);
            }
        }
    }
#endif

    // Set up signal handlers
    std::signal(SIGINT, SignalHandler);
    std::signal(SIGTERM, SignalHandler);
#ifndef _WIN32
    std::signal(SIGHUP, SIG_IGN);
    std::signal(SIGPIPE, SIG_IGN);
#endif

    // Initialize logging (Initialize adds default ConsoleSink automatically)
    // INFO level is always enabled for operational messages
    // DEBUG level requires -debug flag for verbose output
    if (config.debug) {
        logging::GetLogger().Initialize(logging::Level::DBG, logging::Category::ALL);
    } else {
        logging::GetLogger().Initialize(logging::Level::INFO, logging::Category::ALL);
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
