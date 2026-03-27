// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/models/peertablemodel.h>
#include <qt/guiconstants.h>

#include <qt/nodeinterface.h>
#include <util/logging.h>

#include <QBrush>
#include <QColor>
#include <QDateTime>
#include <QIcon>

#include <chrono>

namespace gui {

PeerTableModel::PeerTableModel(INodeInterface* nodeInterface, QObject* parent)
    : QAbstractTableModel(parent)
    , m_nodeInterface(nodeInterface)
{
    // Auto-refresh every 3 seconds
    m_refreshTimer = new QTimer(this);
    connect(m_refreshTimer, &QTimer::timeout, this, &PeerTableModel::refresh);
    m_refreshTimer->start(3000);

    // Initial load
    refresh();
}

PeerTableModel::~PeerTableModel()
{
    if (m_refreshTimer) {
        m_refreshTimer->stop();
    }
}

int PeerTableModel::rowCount(const QModelIndex& parent) const
{
    if (parent.isValid()) return 0;
    return static_cast<int>(m_peers.size());
}

int PeerTableModel::columnCount(const QModelIndex& parent) const
{
    if (parent.isValid()) return 0;
    return ColCount;
}

QVariant PeerTableModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_peers.size()) {
        return QVariant();
    }

    const PeerTableEntry& peer = m_peers.at(index.row());

    if (role == Qt::DisplayRole) {
        switch (index.column()) {
        case ColId:
            return QString::number(peer.id);
        case ColAddress:
            return peer.address;
        case ColDirection:
            return peer.inbound ? tr("In") : tr("Out");
        case ColNetwork:
            return peer.network.toUpper();
        case ColVersion:
            return peer.subversion.isEmpty() ? peer.version : peer.subversion;
        case ColHeight:
            return peer.syncedBlocks >= 0 ? QString::number(peer.syncedBlocks) : "-";
        case ColPing:
            return formatPing(peer.pingTime);
        case ColData: {
            return QString("%1 / %2")
                .arg(formatBytes(peer.bytesSent))
                .arg(formatBytes(peer.bytesRecv));
        }
        case ColTime:
            return formatDuration(QDateTime::currentSecsSinceEpoch() - peer.connTime);
        }
    } else if (role == Qt::TextAlignmentRole) {
        switch (index.column()) {
        case ColId:
        case ColHeight:
        case ColPing:
            return int(Qt::AlignRight | Qt::AlignVCenter);
        case ColDirection:
        case ColNetwork:
            return int(Qt::AlignCenter | Qt::AlignVCenter);
        default:
            return int(Qt::AlignLeft | Qt::AlignVCenter);
        }
    } else if (role == Qt::ForegroundRole) {
        // Color inbound/outbound differently
        if (index.column() == ColDirection) {
            return QBrush(peer.inbound ? QColor(colors::SUCCESS_TEXT) : QColor(colors::PURPLE));
        }
        // Highlight high ping
        if (index.column() == ColPing && peer.pingTime > 1000) {
            return QBrush(QColor(colors::WARNING_TEXT));
        }
    } else if (role == Qt::ToolTipRole) {
        QString tip;
        tip += tr("Node ID: %1\n").arg(peer.id);
        tip += tr("Address: %1\n").arg(peer.address);
        if (!peer.addrLocal.isEmpty()) {
            tip += tr("Local Address: %1\n").arg(peer.addrLocal);
        }
        tip += tr("Direction: %1\n").arg(peer.inbound ? tr("Inbound") : tr("Outbound"));
        tip += tr("Network: %1\n").arg(peer.network);
        tip += tr("User Agent: %1\n").arg(peer.subversion);
        tip += tr("Starting Height: %1\n").arg(peer.startingHeight);
        tip += tr("Synced Headers: %1\n").arg(peer.syncedHeaders);
        tip += tr("Synced Blocks: %1\n").arg(peer.syncedBlocks);
        tip += tr("Ping: %1 ms\n").arg(peer.pingTime, 0, 'f', 1);
        tip += tr("Bytes Sent: %1\n").arg(formatBytes(peer.bytesSent));
        tip += tr("Bytes Received: %1\n").arg(formatBytes(peer.bytesRecv));
        tip += tr("Connection Time: %1\n").arg(QDateTime::fromSecsSinceEpoch(peer.connTime).toString(Qt::ISODate));
        if (peer.whitelisted) {
            tip += tr("Whitelisted: Yes\n");
        }
        if (!peer.permissions.isEmpty()) {
            tip += tr("Permissions: %1\n").arg(peer.permissions);
        }
        return tip;
    } else if (role == Qt::UserRole) {
        // Return peer ID for selection
        return QVariant::fromValue(peer.id);
    }

    return QVariant();
}

QVariant PeerTableModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
        return QVariant();
    }

    switch (section) {
    case ColId:        return tr("ID");
    case ColAddress:   return tr("Address");
    case ColDirection: return tr("Dir");
    case ColNetwork:   return tr("Net");
    case ColVersion:   return tr("Version");
    case ColHeight:    return tr("Height");
    case ColPing:      return tr("Ping");
    case ColData:      return tr("Sent/Recv");
    case ColTime:      return tr("Time");
    default:           return QVariant();
    }
}

Qt::ItemFlags PeerTableModel::flags(const QModelIndex& index) const
{
    if (!index.isValid()) return Qt::NoItemFlags;
    return Qt::ItemIsEnabled | Qt::ItemIsSelectable;
}

const PeerTableEntry* PeerTableModel::getPeerInfo(int row) const
{
    if (row < 0 || row >= m_peers.size()) return nullptr;
    return &m_peers.at(row);
}

const PeerTableEntry* PeerTableModel::getPeerById(int64_t id) const
{
    for (const auto& peer : m_peers) {
        if (peer.id == id) return &peer;
    }
    return nullptr;
}

bool PeerTableModel::disconnectPeer(int64_t peerId)
{
    if (!m_nodeInterface) return false;

    if (m_nodeInterface->DisconnectPeer(peerId)) {
        LOG_INFO(logging::Category::NET,
            logging::FormatLogMessage("Peer disconnected by user: id=%lld", peerId));
        refresh();
        return true;
    }

    LOG_ERROR(logging::Category::NET,
        logging::FormatLogMessage("Failed to disconnect peer %lld", peerId));
    return false;
}

bool PeerTableModel::banPeer(const QString& address, int banTimeSeconds)
{
    if (!m_nodeInterface) return false;

    // Extract IP from address (remove port)
    QString ip = address;
    int colonPos = address.lastIndexOf(':');
    if (colonPos > 0 && !address.startsWith('[')) {
        ip = address.left(colonPos);
    } else if (address.startsWith('[')) {
        // IPv6 with brackets
        int bracketEnd = address.indexOf(']');
        if (bracketEnd > 0) {
            ip = address.mid(1, bracketEnd - 1);
        }
    }

    if (m_nodeInterface->BanPeer(ip.toStdString(), banTimeSeconds)) {
        LOG_INFO(logging::Category::NET,
            logging::FormatLogMessage("Peer banned by user: %s, duration=%ds",
                ip.toStdString().c_str(), banTimeSeconds));
        refresh();
        return true;
    }

    LOG_ERROR(logging::Category::NET,
        logging::FormatLogMessage("Failed to ban peer %s", ip.toStdString().c_str()));
    return false;
}

void PeerTableModel::refresh()
{
    if (!m_nodeInterface) return;

    auto peerInfos = m_nodeInterface->GetPeerInfo();

    QList<PeerTableEntry> newPeers;
    int inbound = 0, outbound = 0;

    for (const auto& info : peerInfos) {
        PeerTableEntry peer;
        peer.id = info.id;
        peer.address = QString::fromStdString(info.addr);
        peer.addrLocal = QString::fromStdString(info.addrLocal);
        peer.inbound = info.inbound;
        peer.version = QString::number(info.version);
        peer.subversion = QString::fromStdString(info.subver);
        peer.startingHeight = info.startingHeight;
        peer.syncedHeaders = info.syncedHeaders;
        peer.syncedBlocks = info.syncedBlocks;
        peer.pingTime = info.pingTime * 1000.0; // Convert to ms
        peer.pingWait = 0.0;
        peer.bytesSent = info.bytesSent;
        peer.bytesRecv = info.bytesRecv;
        peer.connTime = info.connTime;
        peer.lastSend = info.lastSend;
        peer.lastRecv = info.lastRecv;
        peer.whitelisted = false;
        peer.network = QString::fromStdString(info.network);
        peer.permissions = QString();
        peer.banScore = 0;

        newPeers.append(peer);

        if (peer.inbound) inbound++;
        else outbound++;
    }

    // Update model
    beginResetModel();
    m_peers = newPeers;
    endResetModel();

    Q_EMIT peerCountChanged(inbound, outbound);
}

QString PeerTableModel::formatBytes(int64_t bytes) const
{
    if (bytes < 1024) {
        return QString("%1 B").arg(bytes);
    } else if (bytes < 1024 * 1024) {
        return QString("%1 KB").arg(bytes / 1024.0, 0, 'f', 1);
    } else if (bytes < 1024 * 1024 * 1024) {
        return QString("%1 MB").arg(bytes / (1024.0 * 1024.0), 0, 'f', 1);
    } else {
        return QString("%1 GB").arg(bytes / (1024.0 * 1024.0 * 1024.0), 0, 'f', 2);
    }
}

QString PeerTableModel::formatDuration(int64_t seconds) const
{
    if (seconds < 60) {
        return tr("%1s").arg(seconds);
    } else if (seconds < 3600) {
        return tr("%1m").arg(seconds / 60);
    } else if (seconds < 86400) {
        int hours = seconds / 3600;
        int mins = (seconds % 3600) / 60;
        return tr("%1h %2m").arg(hours).arg(mins);
    } else {
        int days = seconds / 86400;
        int hours = (seconds % 86400) / 3600;
        return tr("%1d %2h").arg(days).arg(hours);
    }
}

QString PeerTableModel::formatPing(double ms) const
{
    if (ms <= 0) {
        return "-";
    } else if (ms < 1) {
        return QString("<%1").arg(1);
    } else if (ms < 1000) {
        return QString::number(static_cast<int>(ms));
    } else {
        return QString("%1s").arg(ms / 1000.0, 0, 'f', 1);
    }
}

} // namespace gui
