// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/models/lightningpeermodel.h>
#include <util/logging.h>

#include <QBrush>
#include <QColor>
#include <QWidget>

namespace gui {

LightningPeerModel::LightningPeerModel(INodeInterface* nodeInterface, QWidget* parent)
    : QAbstractTableModel(static_cast<QObject*>(parent))
    , m_nodeInterface(nodeInterface)
    , m_refreshTimer(new QTimer(this))
{
    connect(m_refreshTimer, &QTimer::timeout, this, &LightningPeerModel::onAutoRefresh);

    // Initial refresh
    refresh();

    // Start auto-refresh (every 15 seconds)
    setAutoRefreshInterval(15000);
}

LightningPeerModel::~LightningPeerModel()
{
    m_refreshTimer->stop();
}

int LightningPeerModel::rowCount(const QModelIndex& parent) const
{
    if (parent.isValid()) return 0;
    return static_cast<int>(m_peers.size());
}

int LightningPeerModel::columnCount(const QModelIndex& parent) const
{
    if (parent.isValid()) return 0;
    return static_cast<int>(PeerColumn::COUNT);
}

QVariant LightningPeerModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.row() >= static_cast<int>(m_peers.size())) {
        return QVariant();
    }

    const auto& peer = m_peers[index.row()];
    auto col = static_cast<PeerColumn>(index.column());

    if (role == Qt::DisplayRole) {
        switch (col) {
        case PeerColumn::Status:
            return peer.connected ? tr("Connected") : tr("Disconnected");
        case PeerColumn::NodeId:
            return QString::fromStdString(peer.nodeId).left(16) + "...";
        case PeerColumn::Alias:
            return QString::fromStdString(peer.alias);
        case PeerColumn::Address:
            return QString::fromStdString(peer.address);
        case PeerColumn::Channels:
            return QString::number(peer.numChannels);
        case PeerColumn::BytesSent:
            return formatBytes(peer.bytesSent);
        case PeerColumn::BytesRecv:
            return formatBytes(peer.bytesRecv);
        default:
            return QVariant();
        }
    }

    if (role == Qt::ForegroundRole) {
        if (col == PeerColumn::Status) {
            return QBrush(peer.connected ? QColor(0, 128, 0) : QColor(128, 128, 128));
        }
    }

    if (role == Qt::ToolTipRole) {
        if (col == PeerColumn::NodeId) {
            return QString::fromStdString(peer.nodeId);
        }
    }

    if (role == Qt::UserRole) {
        // Return full node ID for selection/actions
        return QString::fromStdString(peer.nodeId);
    }

    return QVariant();
}

QVariant LightningPeerModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
        return QVariant();
    }

    switch (static_cast<PeerColumn>(section)) {
    case PeerColumn::Status:
        return tr("Status");
    case PeerColumn::NodeId:
        return tr("Node ID");
    case PeerColumn::Alias:
        return tr("Alias");
    case PeerColumn::Address:
        return tr("Address");
    case PeerColumn::Channels:
        return tr("Channels");
    case PeerColumn::BytesSent:
        return tr("Sent");
    case PeerColumn::BytesRecv:
        return tr("Received");
    default:
        return QVariant();
    }
}

void LightningPeerModel::refresh()
{
    if (!m_nodeInterface || !m_nodeInterface->IsLightningEnabled()) {
        if (!m_peers.empty()) {
            beginResetModel();
            m_peers.clear();
            endResetModel();
            Q_EMIT peersUpdated();
        }
        return;
    }

    try {
        auto peers = m_nodeInterface->GetLightningPeers();

        beginResetModel();
        m_peers = std::move(peers);
        endResetModel();

        Q_EMIT peersUpdated();
    } catch (const std::exception& e) {
        LOG_ERROR(logging::Category::NET, logging::FormatLogMessage(
            "Failed to refresh Lightning peers: %s", e.what()));
    }
}

const LightningPeer* LightningPeerModel::getPeerAtRow(int row) const
{
    if (row < 0 || row >= static_cast<int>(m_peers.size())) {
        return nullptr;
    }
    return &m_peers[row];
}

const LightningPeer* LightningPeerModel::getPeerByNodeId(const std::string& nodeId) const
{
    for (const auto& peer : m_peers) {
        if (peer.nodeId == nodeId) {
            return &peer;
        }
    }
    return nullptr;
}

void LightningPeerModel::setAutoRefreshInterval(int msec)
{
    m_refreshTimer->stop();
    if (msec > 0) {
        m_refreshTimer->start(msec);
    }
}

void LightningPeerModel::onAutoRefresh()
{
    refresh();
}

QString LightningPeerModel::formatBytes(int64_t bytes) const
{
    if (bytes < 1024) {
        return QString::number(bytes) + " B";
    } else if (bytes < 1024 * 1024) {
        return QString::number(bytes / 1024.0, 'f', 1) + " KB";
    } else if (bytes < 1024 * 1024 * 1024) {
        return QString::number(bytes / (1024.0 * 1024.0), 'f', 1) + " MB";
    } else {
        return QString::number(bytes / (1024.0 * 1024.0 * 1024.0), 'f', 2) + " GB";
    }
}

} // namespace gui
