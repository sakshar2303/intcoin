// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/nodemanager.h>

#include <util/logging.h>

#include <QStandardPaths>
#include <QTcpSocket>

namespace {

// Check if Tor SOCKS5 proxy is available
bool IsTorAvailable(uint16_t port = 9050)
{
    QTcpSocket socket;
    socket.connectToHost("127.0.0.1", port);
    bool connected = socket.waitForConnected(1000);  // 1 second timeout
    if (connected) {
        socket.disconnectFromHost();
    }
    return connected;
}

} // anonymous namespace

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

void NodeManager::Initialize()
{
    // Initialize logging with file output
    QString dataPath = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    std::string logPath = (dataPath + "/debug.log").toStdString();
    auto& logger = logging::Logger::Instance();
    logger.Initialize(logging::Level::DBG, logging::Category::ALL);
    logger.AddSink(std::make_shared<logging::FileSink>(logPath));
    logger.AddSink(std::make_shared<logging::ConsoleSink>());
    logger.Info(logging::Category::NET, "NodeManager", "Logging initialized to " + logPath);

    Q_EMIT progress(0, tr("Starting initialization..."));

    switch (m_startupMode) {
        case StartupMode::AUTO_DETECT:
        case StartupMode::USER_CHOICE:
            // Detect running nodes first
            Q_EMIT progress(5, tr("Detecting running nodes..."));
            {
                DetectionConfig config;
                config.targetNetwork = m_network;
                config.scanLocalNetwork = m_scanLocalNetwork;
                config.dataDir = m_dataDir;
                m_detector->SetConfig(config);
                m_detector->DetectNodesAsync();
            }
            break;

        case StartupMode::RPC_ONLY:
            // Try localhost only
            {
                Q_EMIT progress(10, tr("Connecting to local node..."));
                DetectedNode localNode;
                localNode.host = "127.0.0.1";
                localNode.rpcPort = NodeDetector::GetDefaultRpcPort(m_network);
                localNode.network = m_network;
                localNode.rpcUser = m_rpcUser;
                localNode.rpcPassword = m_rpcPassword;

                // Try to read cookie if no credentials provided
                if (localNode.rpcUser.isEmpty()) {
                    QString cookieUser, cookiePass;
                    QString dataDir = m_dataDir.isEmpty()
                        ? NodeDetector::GetDefaultDataDir(m_network)
                        : m_dataDir;
                    if (NodeDetector::ReadCookie(dataDir, cookieUser, cookiePass)) {
                        localNode.rpcUser = cookieUser;
                        localNode.rpcPassword = cookiePass;
                    }
                }

                if (!ConnectToNode(localNode)) {
                    Q_EMIT initFailed(tr("No running node found on localhost"));
                }
            }
            break;

        case StartupMode::EMBEDDED_ONLY:
            // Start embedded node directly
            Q_EMIT progress(10, tr("Starting embedded node..."));
            StartEmbeddedNode();
            break;
    }
}

bool NodeManager::ConnectToNode(const DetectedNode& node)
{
    Q_EMIT progress(50, tr("Connecting to %1:%2...").arg(node.host).arg(node.rpcPort));

    auto rpcClient = std::make_unique<RpcClient>(this);

    if (!rpcClient->Connect(node)) {
        Q_EMIT initFailed(tr("Failed to connect to %1:%2").arg(node.host).arg(node.rpcPort));
        return false;
    }

    m_node = std::move(rpcClient);
    ConnectNodeSignals();

    Q_EMIT progress(100, tr("Connected to external node"));
    Q_EMIT connectionStateChanged(true);
    Q_EMIT initialized();

    return true;
}

bool NodeManager::StartEmbeddedNode()
{
    Q_EMIT progress(10, tr("Starting embedded full node..."));

    auto embeddedNode = std::make_unique<EmbeddedNode>(this);

    // Connect progress signals
    connect(embeddedNode.get(), &EmbeddedNode::initProgress,
            this, [this](double progress, const QString& message) {
                // Scale 10-100
                Q_EMIT this->progress(10 + progress * 90, message);
            });

    connect(embeddedNode.get(), &EmbeddedNode::initFailed,
            this, [this](const QString& error) {
                Q_EMIT initFailed(error);
            });

    // Connect walletCreated BEFORE Start() since it's emitted during initialization
    connect(embeddedNode.get(), &EmbeddedNode::walletCreated,
            this, &NodeManager::walletCreated);

    EmbeddedNodeConfig config;
    config.network = m_network;
    config.dataDir = m_dataDir;
    config.port = NodeDetector::GetDefaultP2PPort(m_network);
    config.rpcPort = NodeDetector::GetDefaultRpcPort(m_network);

    // Auto-detect Tor and use it if available
    // This provides privacy and bypasses IP-based connection limits
    if (IsTorAvailable()) {
        config.proxy = "127.0.0.1:9050";
        config.useTor = true;
        config.randomizeCredentials = true;  // Stream isolation
        Q_EMIT progress(12, tr("Tor detected - using SOCKS5 proxy for connections..."));
    }

    if (!embeddedNode->Start(config)) {
        Q_EMIT initFailed(tr("Failed to start embedded node"));
        return false;
    }

    m_node = std::move(embeddedNode);
    ConnectNodeSignals();

    // Note: initialized() will be emitted when node finishes starting
    // (via connectionStateChanged signal from EmbeddedNode)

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

        if (m_startupMode == StartupMode::AUTO_DETECT) {
            // Auto-start embedded node
            Q_EMIT progress(20, tr("No running nodes found, starting embedded node..."));
            StartEmbeddedNode();
        } else if (m_startupMode == StartupMode::USER_CHOICE) {
            // Let UI handle it
            Q_EMIT detectedNodes(nodes);
        }
    } else {
        if (m_startupMode == StartupMode::AUTO_DETECT) {
            // Auto-connect to first (best) node
            Q_EMIT progress(30, tr("Found running node, connecting..."));
            ConnectToNode(nodes[0]);
        } else if (m_startupMode == StartupMode::USER_CHOICE) {
            // Let UI present options
            Q_EMIT detectedNodes(nodes);
        }
    }
}

void NodeManager::OnDetectionError(const QString& error)
{
    if (m_startupMode == StartupMode::AUTO_DETECT) {
        // Fall back to embedded node
        Q_EMIT progress(20, tr("Detection failed, starting embedded node..."));
        StartEmbeddedNode();
    } else {
        Q_EMIT initFailed(tr("Node detection failed: %1").arg(error));
    }
}

void NodeManager::ConnectNodeSignals()
{
    if (!m_node) return;

    connect(m_node.get(), &INodeInterface::connectionStateChanged,
            this, [this](bool connected) {
                Q_EMIT connectionStateChanged(connected);
                if (connected && GetCurrentMode() == NodeMode::EMBEDDED) {
                    // Embedded node finished initializing
                    Q_EMIT progress(100, tr("Embedded node ready"));
                    Q_EMIT initialized();
                }
            });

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

    // Note: walletCreated is connected in StartEmbeddedNode() before Start()
    // to ensure we catch the signal during wallet initialization
}

} // namespace gui
