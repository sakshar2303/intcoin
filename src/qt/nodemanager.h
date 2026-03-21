// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_NODEMANAGER_H
#define INTCOIN_QT_NODEMANAGER_H

#include <qt/embeddednode.h>
#include <qt/nodedetector.h>
#include <qt/nodeinterface.h>
#include <qt/rpcclient.h>

#include <QObject>

#include <memory>

namespace gui {

/**
 * Node startup mode.
 */
enum class StartupMode {
    AUTO_DETECT,     // Detect running node, fallback to embedded
    RPC_ONLY,        // Only use RPC (fail if no node found)
    EMBEDDED_ONLY,   // Only run embedded node
    USER_CHOICE      // Show dialog and let user choose
};

/**
 * Node manager - coordinates node detection and connection.
 *
 * Handles the startup logic:
 * 1. Detect running nodes on localhost/network
 * 2. If found, offer to connect via RPC
 * 3. If not found (or user prefers), start embedded node
 * 4. Provides unified interface regardless of mode
 *
 * Usage:
 *   NodeManager manager;
 *   manager.SetStartupMode(StartupMode::AUTO_DETECT);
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
     * Set the startup mode.
     */
    void SetStartupMode(StartupMode mode) { m_startupMode = mode; }
    StartupMode GetStartupMode() const { return m_startupMode; }

    /**
     * Set the target network.
     */
    void SetNetwork(NetworkType network) { m_network = network; }
    NetworkType GetNetwork() const { return m_network; }

    /**
     * Set data directory (for embedded mode).
     */
    void SetDataDir(const QString& dir) { m_dataDir = dir; }
    QString GetDataDir() const { return m_dataDir; }

    /**
     * Set RPC credentials for connecting to external nodes.
     */
    void SetRpcCredentials(const QString& user, const QString& password);

    /**
     * Enable/disable local network scanning.
     */
    void SetScanLocalNetwork(bool scan) { m_scanLocalNetwork = scan; }

    // =========================================================================
    // Initialization
    // =========================================================================

    /**
     * Initialize the node manager.
     *
     * This is an async operation. The manager will:
     * 1. Detect running nodes (if AUTO_DETECT or USER_CHOICE)
     * 2. Connect to RPC or start embedded node based on mode
     * 3. Emit initialized() when ready, or initFailed() on error
     */
    void Initialize();

    /**
     * Connect to a specific detected node via RPC.
     *
     * Use this after receiving detectedNodes() signal and user selection.
     */
    bool ConnectToNode(const DetectedNode& node);

    /**
     * Start embedded node.
     *
     * Use this after user chooses embedded mode.
     */
    bool StartEmbeddedNode();

    /**
     * Shutdown the current node connection.
     */
    void Shutdown();

    // =========================================================================
    // State
    // =========================================================================

    /**
     * Check if initialized.
     */
    bool IsInitialized() const { return m_node != nullptr && m_node->IsConnected(); }

    /**
     * Get the current node mode.
     */
    NodeMode GetCurrentMode() const {
        return m_node ? m_node->GetMode() : NodeMode::DISCONNECTED;
    }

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
     * Emitted when nodes are detected (for USER_CHOICE mode).
     *
     * UI should present options to user.
     */
    void detectedNodes(const std::vector<DetectedNode>& nodes);

    /**
     * Emitted when no running nodes are found.
     *
     * For AUTO_DETECT mode, embedded node will start automatically.
     * For USER_CHOICE mode, UI should confirm starting embedded.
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
    void walletCreated(const QString& mnemonic);

private Q_SLOTS:
    void OnNodesDetected(const std::vector<DetectedNode>& nodes);
    void OnDetectionError(const QString& error);

private:
    void ConnectNodeSignals();

    StartupMode m_startupMode{StartupMode::AUTO_DETECT};
    NetworkType m_network{NetworkType::MAINNET};
    QString m_dataDir;
    QString m_rpcUser;
    QString m_rpcPassword;
    bool m_scanLocalNetwork{false};

    std::unique_ptr<NodeDetector> m_detector;
    std::unique_ptr<INodeInterface> m_node;
    std::vector<DetectedNode> m_detectedNodes;
};

} // namespace gui

#endif // INTCOIN_QT_NODEMANAGER_H
