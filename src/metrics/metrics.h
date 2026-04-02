// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://www.opensource.org/licenses/mit-license.php.

#ifndef INTCOIN_METRICS_H
#define INTCOIN_METRICS_H

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

namespace node { class Node; }

namespace metrics {

struct MetricsConfig {
    bool enabled{false};
    uint16_t port{9090};         // Default Prometheus port
    std::string bind_address{"127.0.0.1"};
};

class MetricsServer {
public:
    MetricsServer() = default;
    ~MetricsServer();

    // Non-copyable
    MetricsServer(const MetricsServer&) = delete;
    MetricsServer& operator=(const MetricsServer&) = delete;

    bool Start(const MetricsConfig& config, node::Node& node);
    void Stop();

    bool IsRunning() const { return m_running.load(); }

private:
    void ServerLoop();
    void HandleConnection(int clientSocket);
    std::string GenerateMetrics();

    MetricsConfig m_config;
    node::Node* m_node{nullptr};
    std::atomic<bool> m_running{false};
    std::thread m_thread;
    int m_listenSocket{-1};
};

} // namespace metrics
#endif // INTCOIN_METRICS_H
