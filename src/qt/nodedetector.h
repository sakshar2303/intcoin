// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_NODEDETECTOR_H
#define INTCOIN_QT_NODEDETECTOR_H

#include <qt/nodeinterface.h>

#include <QObject>
#include <QString>
#include <QHostAddress>
#include <QList>

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace gui {

/**
 * Information about a detected node.
 */
struct DetectedNode {
    QString host;
    uint16_t rpcPort{0};
    uint16_t p2pPort{0};
    NetworkType network{NetworkType::MAINNET};
    QString version;
    int blockHeight{0};
    bool requiresAuth{true};
    int responseTimeMs{0};

    // Connection credentials (if available from config)
    QString rpcUser;
    QString rpcPassword;
    QString cookiePath;

    /**
     * Display string for UI.
     */
    QString DisplayString() const {
        QString netStr;
        switch (network) {
            case NetworkType::MAINNET: netStr = "mainnet"; break;
            case NetworkType::TESTNET: netStr = "testnet"; break;
            case NetworkType::SIGNET: netStr = "signet"; break;
            case NetworkType::REGTEST: netStr = "regtest"; break;
        }
        return QString("%1:%2 (%3, height %4)")
            .arg(host)
            .arg(rpcPort)
            .arg(netStr)
            .arg(blockHeight);
    }
};

/**
 * Node detection configuration.
 */
struct DetectionConfig {
    // Network to search for
    NetworkType targetNetwork{NetworkType::MAINNET};

    // Timeout for connection attempts
    std::chrono::milliseconds timeout{2000};

    // Whether to scan local network beyond localhost
    bool scanLocalNetwork{false};

    // Custom hosts to check (in addition to defaults)
    QStringList additionalHosts;

    // Data directory to check for cookie auth
    QString dataDir;
};

/**
 * Callback for async node detection.
 */
using DetectionCallback = std::function<void(const std::vector<DetectedNode>&)>;

/**
 * Detects running INTcoin nodes on localhost and local network.
 *
 * The detector checks:
 * 1. Localhost on standard ports (2211/12211 for mainnet/testnet)
 * 2. Cookie authentication in default data directory
 * 3. Optionally scans local network for nodes
 */
class NodeDetector : public QObject {
    Q_OBJECT

public:
    explicit NodeDetector(QObject* parent = nullptr);
    ~NodeDetector() override;

    // =========================================================================
    // Configuration
    // =========================================================================

    /**
     * Set detection configuration.
     */
    void SetConfig(const DetectionConfig& config);

    /**
     * Get current configuration.
     */
    const DetectionConfig& GetConfig() const { return m_config; }

    // =========================================================================
    // Synchronous Detection
    // =========================================================================

    /**
     * Detect nodes synchronously.
     *
     * This blocks until detection completes (up to timeout per host).
     *
     * @return List of detected nodes, sorted by response time
     */
    std::vector<DetectedNode> DetectNodes();

    /**
     * Check if a specific host has a running node.
     *
     * @param host  Hostname or IP
     * @param port  RPC port
     * @return Node info if detected, nullopt otherwise
     */
    std::optional<DetectedNode> CheckHost(const QString& host, uint16_t port);

    // =========================================================================
    // Asynchronous Detection
    // =========================================================================

    /**
     * Start async detection.
     *
     * Results are delivered via the nodesDetected signal.
     */
    void DetectNodesAsync();

    /**
     * Cancel ongoing async detection.
     */
    void CancelDetection();

    /**
     * Check if detection is in progress.
     */
    bool IsDetecting() const { return m_detecting; }

    // =========================================================================
    // Utility
    // =========================================================================

    /**
     * Get default RPC port for a network.
     */
    static uint16_t GetDefaultRpcPort(NetworkType network);

    /**
     * Get default P2P port for a network.
     */
    static uint16_t GetDefaultP2PPort(NetworkType network);

    /**
     * Get default data directory path.
     */
    static QString GetDefaultDataDir(NetworkType network);

    /**
     * Try to read cookie authentication from data directory.
     *
     * @param dataDir  Data directory path
     * @param user     Output: RPC username (always "__cookie__")
     * @param password Output: Cookie password
     * @return true if cookie was read successfully
     */
    static bool ReadCookie(const QString& dataDir, QString& user, QString& password);

    /**
     * Get list of local network addresses to scan.
     */
    static QList<QHostAddress> GetLocalNetworkAddresses();

Q_SIGNALS:
    /**
     * Emitted when async detection completes.
     */
    void nodesDetected(const std::vector<DetectedNode>& nodes);

    /**
     * Emitted for each node found during async detection.
     */
    void nodeFound(const DetectedNode& node);

    /**
     * Emitted when detection progress updates.
     */
    void detectionProgress(int checked, int total);

    /**
     * Emitted on detection error.
     */
    void detectionError(const QString& error);

private:
    /**
     * Build list of hosts to check.
     */
    QStringList BuildHostList() const;

    /**
     * Probe a single host:port for running node.
     */
    std::optional<DetectedNode> ProbeHost(const QString& host, uint16_t port);

    /**
     * Try RPC call to get node info.
     */
    bool TryRpcCall(const QString& host, uint16_t port,
                    const QString& user, const QString& password,
                    DetectedNode& outNode);

    /**
     * Parse network type from chain name.
     */
    static NetworkType ParseNetworkType(const QString& chain);

    DetectionConfig m_config;
    std::atomic<bool> m_detecting{false};
    std::atomic<bool> m_cancelRequested{false};
};

} // namespace gui

#endif // INTCOIN_QT_NODEDETECTOR_H
