// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_NODEMANAGER_H
#define INTCOIN_QT_NODEMANAGER_H

#include <qt/nodedetector.h>
#include <qt/nodeinterface.h>
#include <qt/rpcclient.h>

#include <QObject>

#include <memory>

namespace gui {

/**
 * Node manager - coordinates RPC connection to intcoind.
 *
 * The Qt wallet connects to a running intcoind via RPC.
 * This manager handles detection and connection.
 *
 * Usage:
 *   NodeManager manager;
 *   manager.SetNetwork(NetworkType::MAINNET);
 *   manager.Initialize();  // Async - emits initialized() when ready
 */
class NodeManager : public QObject {
    Q_OBJECT

public:
    explicit NodeManager(QObject* parent = nullptr);
    ~NodeManager() override;

    // =========================================================================
    // Configuration
    // =========================================================================

    /**
     * Set the target network.
     */
    void SetNetwork(NetworkType network) { m_network = network; }
    NetworkType GetNetwork() const { return m_network; }

    /**
     * Set RPC credentials for connecting to intcoind.
     */
    void SetRpcCredentials(const QString& user, const QString& password);

    /**
     * Set RPC host and port.
     */
    void SetRpcHost(const QString& host, uint16_t port);

    // =========================================================================
    // Initialization
    // =========================================================================

    /**
     * Initialize the node manager.
     *
     * This is an async operation. The manager will:
     * 1. Detect running intcoind on localhost
     * 2. Connect via RPC
     * 3. Emit initialized() when ready, or initFailed() on error
     */
    void Initialize();

    /**
     * Connect to a specific node via RPC.
     */
    bool ConnectToNode(const DetectedNode& node);

    /**
     * Connect to RPC with current settings.
     */
    bool Connect();

    /**
     * Shutdown the current connection.
     */
    void Shutdown();

    // =========================================================================
    // State
    // =========================================================================

    /**
     * Check if connected.
     */
    bool IsInitialized() const { return m_node != nullptr && m_node->IsConnected(); }

    /**
     * Get the current node interface.
     */
    INodeInterface* GetNode() { return m_node.get(); }
    const INodeInterface* GetNode() const { return m_node.get(); }

    /**
     * Get detected nodes from last detection.
     */
    const std::vector<DetectedNode>& GetDetectedNodes() const { return m_detectedNodes; }

Q_SIGNALS:
    /**
     * Emitted when initialization completes successfully.
     */
    void initialized();

    /**
     * Emitted when initialization fails.
     */
    void initFailed(const QString& error);

    /**
     * Emitted when nodes are detected.
     */
    void detectedNodes(const std::vector<DetectedNode>& nodes);

    /**
     * Emitted when no running intcoind is found.
     */
    void noNodesFound();

    /**
     * Emitted during detection/initialization progress.
     */
    void progress(double percent, const QString& message);

    /**
     * Emitted when connection state changes.
     */
    void connectionStateChanged(bool connected);

    // Forward signals from the node interface
    void blockConnected(int height, const QString& hash);
    void syncProgressChanged(double progress, int currentHeight, int totalHeight);
    void balanceChanged(const WalletBalance& balance);
    void peersChanged(int count);
    void miningStatusChanged(bool mining, double hashRate, int blocksFound);

private Q_SLOTS:
    void OnNodesDetected(const std::vector<DetectedNode>& nodes);
    void OnDetectionError(const QString& error);

private:
    void ConnectNodeSignals();

    NetworkType m_network{NetworkType::MAINNET};
    QString m_rpcHost{"127.0.0.1"};
    uint16_t m_rpcPort{2211};
    QString m_rpcUser;
    QString m_rpcPassword;

    std::unique_ptr<NodeDetector> m_detector;
    std::unique_ptr<INodeInterface> m_node;
    std::vector<DetectedNode> m_detectedNodes;
};

} // namespace gui

#endif // INTCOIN_QT_NODEMANAGER_H
