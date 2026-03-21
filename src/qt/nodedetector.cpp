// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <qt/nodedetector.h>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkInterface>
#include <QStandardPaths>
#include <QTcpSocket>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>
#include <QtNetwork/QAuthenticator>

#include <algorithm>

namespace gui {

NodeDetector::NodeDetector(QObject* parent)
    : QObject(parent)
{
}

NodeDetector::~NodeDetector() = default;

void NodeDetector::SetConfig(const DetectionConfig& config)
{
    m_config = config;
}

std::vector<DetectedNode> NodeDetector::DetectNodes()
{
    std::vector<DetectedNode> results;

    QStringList hosts = BuildHostList();
    uint16_t rpcPort = GetDefaultRpcPort(m_config.targetNetwork);

    int total = hosts.size();
    int checked = 0;

    for (const QString& host : hosts) {
        if (m_cancelRequested) break;

        auto node = ProbeHost(host, rpcPort);
        if (node) {
            results.push_back(*node);
        }

        checked++;
        Q_EMIT detectionProgress(checked, total);
    }

    // Sort by response time (fastest first)
    std::sort(results.begin(), results.end(),
              [](const DetectedNode& a, const DetectedNode& b) {
                  return a.responseTimeMs < b.responseTimeMs;
              });

    return results;
}

std::optional<DetectedNode> NodeDetector::CheckHost(const QString& host, uint16_t port)
{
    return ProbeHost(host, port);
}

void NodeDetector::DetectNodesAsync()
{
    if (m_detecting) return;

    m_detecting = true;
    m_cancelRequested = false;

    // Run detection in a separate thread
    QThread* thread = QThread::create([this]() {
        auto results = DetectNodes();
        Q_EMIT nodesDetected(results);
        m_detecting = false;
    });

    connect(thread, &QThread::finished, thread, &QThread::deleteLater);
    thread->start();
}

void NodeDetector::CancelDetection()
{
    m_cancelRequested = true;
}

uint16_t NodeDetector::GetDefaultRpcPort(NetworkType network)
{
    switch (network) {
        case NetworkType::MAINNET: return 2211;
        case NetworkType::TESTNET: return 12211;
        case NetworkType::SIGNET:  return 32211;
        case NetworkType::REGTEST: return 42211;
    }
    return 2211;
}

uint16_t NodeDetector::GetDefaultP2PPort(NetworkType network)
{
    switch (network) {
        case NetworkType::MAINNET: return 2210;
        case NetworkType::TESTNET: return 12210;
        case NetworkType::SIGNET:  return 32210;
        case NetworkType::REGTEST: return 42210;
    }
    return 2210;
}

QString NodeDetector::GetDefaultDataDir(NetworkType network)
{
    QString baseDir;

#ifdef Q_OS_WIN
    baseDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    baseDir = QDir(baseDir).filePath("INTcoin");
#elif defined(Q_OS_MACOS)
    baseDir = QDir::homePath() + "/Library/Application Support/INTcoin";
#else
    baseDir = QDir::homePath() + "/.intcoin";
#endif

    switch (network) {
        case NetworkType::MAINNET:
            return baseDir;
        case NetworkType::TESTNET:
            return QDir(baseDir).filePath("testnet");
        case NetworkType::SIGNET:
            return QDir(baseDir).filePath("signet");
        case NetworkType::REGTEST:
            return QDir(baseDir).filePath("regtest");
    }
    return baseDir;
}

bool NodeDetector::ReadCookie(const QString& dataDir, QString& user, QString& password)
{
    QString cookiePath = QDir(dataDir).filePath(".cookie");
    QFile cookieFile(cookiePath);

    if (!cookieFile.exists()) {
        return false;
    }

    if (!cookieFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return false;
    }

    QString content = QString::fromUtf8(cookieFile.readAll()).trimmed();
    cookieFile.close();

    // Cookie format: __cookie__:password
    int colonPos = content.indexOf(':');
    if (colonPos <= 0) {
        return false;
    }

    user = content.left(colonPos);
    password = content.mid(colonPos + 1);

    return !user.isEmpty() && !password.isEmpty();
}

QList<QHostAddress> NodeDetector::GetLocalNetworkAddresses()
{
    QList<QHostAddress> result;

    for (const QNetworkInterface& iface : QNetworkInterface::allInterfaces()) {
        // Skip loopback and non-running interfaces
        if (iface.flags().testFlag(QNetworkInterface::IsLoopBack)) continue;
        if (!iface.flags().testFlag(QNetworkInterface::IsRunning)) continue;
        if (!iface.flags().testFlag(QNetworkInterface::IsUp)) continue;

        for (const QNetworkAddressEntry& entry : iface.addressEntries()) {
            QHostAddress addr = entry.ip();

            // Only include IPv4 for now
            if (addr.protocol() != QAbstractSocket::IPv4Protocol) continue;

            // Skip loopback
            if (addr.isLoopback()) continue;

            // Get the network range
            QHostAddress netmask = entry.netmask();
            if (netmask.isNull()) continue;

            quint32 network = addr.toIPv4Address() & netmask.toIPv4Address();
            quint32 hostBits = ~netmask.toIPv4Address();

            // Scan hosts in this network (limit to /24 or smaller)
            if (hostBits > 255) continue;

            for (quint32 i = 1; i <= hostBits && i < 255; ++i) {
                QHostAddress scanAddr(network | i);
                if (scanAddr != addr) {  // Skip ourselves
                    result.append(scanAddr);
                }
            }
        }
    }

    return result;
}

QStringList NodeDetector::BuildHostList() const
{
    QStringList hosts;

    // Always check localhost first
    hosts << "127.0.0.1" << "localhost" << "::1";

    // Check public seed nodes (official INTcoin infrastructure)
    hosts << "51.155.97.192"   // UK server
           << "74.208.112.43"   // US server
           << "87.106.23.239";  // EU server

    // Add any custom hosts
    hosts << m_config.additionalHosts;

    // Optionally scan local network
    if (m_config.scanLocalNetwork) {
        for (const QHostAddress& addr : GetLocalNetworkAddresses()) {
            hosts << addr.toString();
        }
    }

    // Remove duplicates while preserving order
    QStringList unique;
    for (const QString& host : hosts) {
        if (!unique.contains(host, Qt::CaseInsensitive)) {
            unique << host;
        }
    }

    return unique;
}

std::optional<DetectedNode> NodeDetector::ProbeHost(const QString& host, uint16_t port)
{
    // First, try a quick TCP connect to see if port is open
    QTcpSocket socket;
    socket.connectToHost(host, port);

    int timeoutMs = static_cast<int>(m_config.timeout.count());
    if (!socket.waitForConnected(timeoutMs)) {
        return std::nullopt;
    }
    socket.disconnectFromHost();

    // Port is open, try RPC call
    DetectedNode node;
    node.host = host;
    node.rpcPort = port;
    node.p2pPort = GetDefaultP2PPort(m_config.targetNetwork);

    // Try cookie auth first
    QString dataDir = m_config.dataDir.isEmpty()
                          ? GetDefaultDataDir(m_config.targetNetwork)
                          : m_config.dataDir;

    QString cookieUser, cookiePass;
    if (ReadCookie(dataDir, cookieUser, cookiePass)) {
        node.cookiePath = QDir(dataDir).filePath(".cookie");
        if (TryRpcCall(host, port, cookieUser, cookiePass, node)) {
            node.rpcUser = cookieUser;
            node.rpcPassword = cookiePass;
            return node;
        }
    }

    // Try without auth (in case node allows it)
    if (TryRpcCall(host, port, "", "", node)) {
        node.requiresAuth = false;
        return node;
    }

    // Port is open but we can't authenticate
    // Still report it as found so user can enter credentials
    node.requiresAuth = true;
    node.network = m_config.targetNetwork;
    return node;
}

bool NodeDetector::TryRpcCall(const QString& host, uint16_t port,
                               const QString& user, const QString& password,
                               DetectedNode& outNode)
{
    // Build JSON-RPC request for getblockchaininfo
    QJsonObject request;
    request["jsonrpc"] = "1.0";
    request["id"] = "nodedetector";
    request["method"] = "getblockchaininfo";
    request["params"] = QJsonArray();

    QByteArray requestData = QJsonDocument(request).toJson(QJsonDocument::Compact);

    // Create network request
    QUrl url(QString("http://%1:%2/").arg(host).arg(port));
    QNetworkRequest netRequest(url);
    netRequest.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");

    // Add basic auth if provided
    if (!user.isEmpty()) {
        QByteArray authData = QString("%1:%2").arg(user, password).toUtf8().toBase64();
        netRequest.setRawHeader("Authorization", "Basic " + authData);
    }

    // Use synchronous request with event loop
    QNetworkAccessManager manager;
    QEventLoop loop;

    auto startTime = std::chrono::steady_clock::now();

    QNetworkReply* reply = manager.post(netRequest, requestData);

    // Timeout
    QTimer timer;
    timer.setSingleShot(true);
    connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
    connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);

    timer.start(static_cast<int>(m_config.timeout.count()));
    loop.exec();

    auto endTime = std::chrono::steady_clock::now();
    outNode.responseTimeMs = static_cast<int>(
        std::chrono::duration_cast<std::chrono::milliseconds>(endTime - startTime).count());

    if (!reply->isFinished()) {
        reply->abort();
        reply->deleteLater();
        return false;
    }

    if (reply->error() != QNetworkReply::NoError) {
        // Check for auth required (401)
        int statusCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        reply->deleteLater();

        if (statusCode == 401) {
            outNode.requiresAuth = true;
        }
        return false;
    }

    // Parse response
    QByteArray responseData = reply->readAll();
    reply->deleteLater();

    QJsonParseError parseError;
    QJsonDocument doc = QJsonDocument::fromJson(responseData, &parseError);

    if (parseError.error != QJsonParseError::NoError) {
        return false;
    }

    QJsonObject response = doc.object();

    // Check for error
    if (response.contains("error") && !response["error"].isNull()) {
        return false;
    }

    // Extract result
    QJsonObject result = response["result"].toObject();

    outNode.network = ParseNetworkType(result["chain"].toString());
    outNode.blockHeight = result["blocks"].toInt();
    outNode.version = result["version"].toString();

    return true;
}

NetworkType NodeDetector::ParseNetworkType(const QString& chain)
{
    if (chain == "main") return NetworkType::MAINNET;
    if (chain == "test") return NetworkType::TESTNET;
    if (chain == "signet") return NetworkType::SIGNET;
    if (chain == "regtest") return NetworkType::REGTEST;
    return NetworkType::MAINNET;
}

} // namespace gui
