// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/nodemanager.h>

#include <QStandardPaths>

namespace gui {

NodeManager::NodeManager(QObject* parent)
    : QObject(parent)
    , m_detector(std::make_unique<NodeDetector>(this))
{
    connect(m_detector.get(), &NodeDetector::nodesDetected,
            this, &NodeManager::OnNodesDetected);
    connect(m_detector.get(), &NodeDetector::detectionError,
            this, &NodeManager::OnDetectionError);
    connect(m_detector.get(), &NodeDetector::detectionProgress,
            this, [this](int checked, int total) {
                Q_EMIT progress(static_cast<double>(checked) / total * 100.0,
                               tr("Scanning for nodes... (%1/%2)").arg(checked).arg(total));
            });
}

NodeManager::~NodeManager()
{
    Shutdown();
}

void NodeManager::SetRpcCredentials(const QString& user, const QString& password)
{
    m_rpcUser = user;
    m_rpcPassword = password;
}

void NodeManager::SetRpcHost(const QString& host, uint16_t port)
{
    m_rpcHost = host;
    m_rpcPort = port;
}

void NodeManager::Initialize()
{
    Q_EMIT progress(0, tr("Starting initialization..."));
    Q_EMIT progress(5, tr("Detecting running intcoind..."));

    // Try localhost first
    DetectionConfig config;
    config.targetNetwork = m_network;
    config.scanLocalNetwork = false;
    m_detector->SetConfig(config);
    m_detector->DetectNodesAsync();
}

bool NodeManager::Connect()
{
    DetectedNode node;
    node.host = m_rpcHost;
    node.rpcPort = m_rpcPort;
    node.network = m_network;
    node.rpcUser = m_rpcUser;
    node.rpcPassword = m_rpcPassword;

    // Try to read cookie if no credentials provided
    if (node.rpcUser.isEmpty()) {
        QString cookieUser, cookiePass;
        QString dataDir = NodeDetector::GetDefaultDataDir(m_network);
        if (NodeDetector::ReadCookie(dataDir, cookieUser, cookiePass)) {
            node.rpcUser = cookieUser;
            node.rpcPassword = cookiePass;
        }
    }

    return ConnectToNode(node);
}

bool NodeManager::ConnectToNode(const DetectedNode& node)
{
    Q_EMIT progress(50, tr("Connecting to %1:%2...").arg(node.host).arg(node.rpcPort));

    auto rpcClient = std::make_unique<RpcClient>(this);

    if (!rpcClient->Connect(node)) {
        Q_EMIT initFailed(tr("Failed to connect to %1:%2\n\nMake sure intcoind is running.").arg(node.host).arg(node.rpcPort));
        return false;
    }

    m_node = std::move(rpcClient);
    ConnectNodeSignals();

    Q_EMIT progress(100, tr("Connected to intcoind"));
    Q_EMIT connectionStateChanged(true);
    Q_EMIT initialized();

    return true;
}

void NodeManager::Shutdown()
{
    if (m_detector && m_detector->IsDetecting()) {
        m_detector->CancelDetection();
    }

    if (m_node) {
        m_node->Shutdown();
        m_node.reset();
    }

    Q_EMIT connectionStateChanged(false);
}

void NodeManager::OnNodesDetected(const std::vector<DetectedNode>& nodes)
{
    m_detectedNodes = nodes;

    if (nodes.empty()) {
        Q_EMIT noNodesFound();
        Q_EMIT initFailed(tr("No running intcoind found.\n\nPlease start intcoind first:\n  ./intcoind -daemon"));
    } else {
        Q_EMIT progress(30, tr("Found running intcoind, connecting..."));
        Q_EMIT detectedNodes(nodes);
        ConnectToNode(nodes[0]);
    }
}

void NodeManager::OnDetectionError(const QString& error)
{
    Q_EMIT initFailed(tr("Failed to detect intcoind: %1\n\nPlease start intcoind first.").arg(error));
}

void NodeManager::ConnectNodeSignals()
{
    if (!m_node) return;

    connect(m_node.get(), &INodeInterface::connectionStateChanged,
            this, &NodeManager::connectionStateChanged);

    connect(m_node.get(), &INodeInterface::blockConnected,
            this, &NodeManager::blockConnected);

    connect(m_node.get(), &INodeInterface::syncProgressChanged,
            this, &NodeManager::syncProgressChanged);

    connect(m_node.get(), &INodeInterface::balanceChanged,
            this, &NodeManager::balanceChanged);

    connect(m_node.get(), &INodeInterface::peersChanged,
            this, &NodeManager::peersChanged);

    connect(m_node.get(), &INodeInterface::miningStatusChanged,
            this, &NodeManager::miningStatusChanged);
}

} // namespace gui
