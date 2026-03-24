// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/peertablemodel.h>
#include <qt/clientmodel.h>
#include <qt/nodeinterface.h>

#include <QDateTime>

// Forward declaration for helper function
static QString formatBytes(int64_t bytes);

PeerTableModel::PeerTableModel(ClientModel* clientModel, QObject* parent)
    : QAbstractTableModel(parent)
    , m_clientModel(clientModel)
{
    m_columns << tr("Node ID")
              << tr("Address")
              << tr("Network")
              << tr("Ping (ms)")
              << tr("Sent")
              << tr("Received")
              << tr("User Agent");

    startAutoRefresh();
}

PeerTableModel::~PeerTableModel()
{
    // Stop timer to prevent refresh during destruction
    if (m_refreshTimer) {
        m_refreshTimer->stop();
    }
}

void PeerTableModel::startAutoRefresh()
{
    m_refreshTimer = new QTimer(this);
    connect(m_refreshTimer, &QTimer::timeout, this, &PeerTableModel::refresh);
    m_refreshTimer->start(1000); // Refresh every second

    // Initial refresh
    refresh();
}

int PeerTableModel::rowCount(const QModelIndex& parent) const
{
    Q_UNUSED(parent);
    return static_cast<int>(m_cachedPeers.size());
}

int PeerTableModel::columnCount(const QModelIndex& parent) const
{
    Q_UNUSED(parent);
    return ColumnCount;
}

QVariant PeerTableModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.row() >= static_cast<int>(m_cachedPeers.size())) {
        return QVariant();
    }

    const CachedPeerInfo& peer = m_cachedPeers[index.row()];

    if (role == Qt::DisplayRole) {
        switch (index.column()) {
        case NodeId:
            return QString::number(peer.nodeId);
        case Address:
            return peer.address;
        case Network:
            return peer.network;
        case Ping:
            if (peer.pingTime > 0) {
                return QString::number(peer.pingTime, 'f', 2);
            }
            return QString("-");
        case Sent:
            return formatBytes(peer.bytesSent);
        case Received:
            return formatBytes(peer.bytesRecv);
        case SubVersion:
            return peer.subVersion;
        }
    }

    if (role == Qt::TextAlignmentRole) {
        switch (index.column()) {
        case NodeId:
        case Ping:
        case Sent:
        case Received:
            return static_cast<int>(Qt::AlignRight | Qt::AlignVCenter);
        default:
            return static_cast<int>(Qt::AlignLeft | Qt::AlignVCenter);
        }
    }

    if (role == Qt::ToolTipRole) {
        switch (index.column()) {
        case Address:
            return QString(tr("Address: %1\nNetwork: %2\nDirection: %3"))
                .arg(peer.address)
                .arg(peer.network)
                .arg(peer.isInbound ? tr("Inbound") : tr("Outbound"));
        case Ping:
            if (peer.pingWait > 0) {
                return QString(tr("Ping: %1 ms\nWaiting: %2 ms"))
                    .arg(peer.pingTime, 0, 'f', 2)
                    .arg(peer.pingWait, 0, 'f', 2);
            }
            return QString(tr("Ping: %1 ms")).arg(peer.pingTime, 0, 'f', 2);
        }
    }

    // Custom roles for sorting
    if (role == Qt::UserRole) {
        switch (index.column()) {
        case NodeId:
            return static_cast<qlonglong>(peer.nodeId);
        case Ping:
            return peer.pingTime;
        case Sent:
            return static_cast<qlonglong>(peer.bytesSent);
        case Received:
            return static_cast<qlonglong>(peer.bytesRecv);
        default:
            return data(index, Qt::DisplayRole);
        }
    }

    return QVariant();
}

QVariant PeerTableModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation == Qt::Horizontal && role == Qt::DisplayRole) {
        if (section >= 0 && section < m_columns.size()) {
            return m_columns[section];
        }
    }
    return QVariant();
}

Qt::ItemFlags PeerTableModel::flags(const QModelIndex& index) const
{
    if (!index.isValid()) return Qt::NoItemFlags;
    return Qt::ItemIsSelectable | Qt::ItemIsEnabled;
}

QModelIndex PeerTableModel::index(int row, int column, const QModelIndex& parent) const
{
    Q_UNUSED(parent);
    if (row >= 0 && row < static_cast<int>(m_cachedPeers.size()) &&
        column >= 0 && column < ColumnCount) {
        return createIndex(row, column);
    }
    return QModelIndex();
}

const CachedPeerInfo* PeerTableModel::getPeerInfo(int row) const
{
    if (row >= 0 && row < static_cast<int>(m_cachedPeers.size())) {
        return &m_cachedPeers[row];
    }
    return nullptr;
}

const CachedPeerInfo* PeerTableModel::getPeerInfoById(int64_t nodeId) const
{
    for (const auto& peer : m_cachedPeers) {
        if (peer.nodeId == nodeId) {
            return &peer;
        }
    }
    return nullptr;
}

void PeerTableModel::refresh()
{
    if (!m_clientModel || !m_clientModel->node()) {
        return;
    }

    // Get peer info from node
    auto result = m_clientModel->node()->GetPeerInfo();
    if (!result) {
        return;
    }

    beginResetModel();
    m_cachedPeers.clear();

    for (const auto& peer : *result) {
        CachedPeerInfo cached;
        cached.nodeId = peer.nodeId;
        cached.address = QString::fromStdString(peer.address);
        cached.subVersion = QString::fromStdString(peer.subVersion);
        cached.connTime = peer.connTime;
        cached.lastSend = peer.lastSend;
        cached.lastRecv = peer.lastRecv;
        cached.bytesSent = peer.bytesSent;
        cached.bytesRecv = peer.bytesRecv;
        cached.startingHeight = peer.startingHeight;
        cached.currentHeight = peer.currentHeight;
        cached.pingTime = peer.pingTime;
        cached.pingWait = peer.pingWait;
        cached.isInbound = peer.isInbound;
        cached.network = QString::fromStdString(peer.network);

        m_cachedPeers.push_back(cached);
    }

    endResetModel();
}

// Helper function for formatting bytes
static QString formatBytes(int64_t bytes)
{
    const double KB = 1024.0;
    const double MB = KB * 1024.0;
    const double GB = MB * 1024.0;

    if (bytes >= GB) {
        return QString::number(bytes / GB, 'f', 2) + " GB";
    } else if (bytes >= MB) {
        return QString::number(bytes / MB, 'f', 2) + " MB";
    } else if (bytes >= KB) {
        return QString::number(bytes / KB, 'f', 2) + " KB";
    } else {
        return QString::number(bytes) + " B";
    }
}
