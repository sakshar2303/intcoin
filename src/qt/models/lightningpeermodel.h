// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_MODELS_LIGHTNINGPEERMODEL_H
#define INTCOIN_QT_MODELS_LIGHTNINGPEERMODEL_H

#include <qt/nodeinterface.h>

#include <QAbstractTableModel>
#include <QTimer>

#include <vector>

namespace gui {

/**
 * Column indices for Lightning peer table.
 */
enum class PeerColumn {
    Status = 0,
    NodeId,
    Alias,
    Address,
    Channels,
    BytesSent,
    BytesRecv,
    COUNT
};

/**
 * Table model for Lightning Network peers.
 *
 * Displays connected peers with connection and channel information.
 * Auto-refreshes periodically to reflect peer state changes.
 */
class LightningPeerModel : public QAbstractTableModel
{
    Q_OBJECT

public:
    explicit LightningPeerModel(INodeInterface* nodeInterface, QWidget* parent = nullptr);
    ~LightningPeerModel() override;

    // QAbstractTableModel interface
    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    int columnCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;

    /** Refresh peer data from node */
    void refresh();

    /** Get peer at row */
    const LightningPeer* getPeerAtRow(int row) const;

    /** Get peer by node ID */
    const LightningPeer* getPeerByNodeId(const std::string& nodeId) const;

    /** Set auto-refresh interval in milliseconds (0 to disable) */
    void setAutoRefreshInterval(int msec);

Q_SIGNALS:
    /** Emitted when peer data changes */
    void peersUpdated();

private Q_SLOTS:
    void onAutoRefresh();

private:
    QString formatBytes(int64_t bytes) const;

    INodeInterface* m_nodeInterface{nullptr};
    std::vector<LightningPeer> m_peers;
    QTimer* m_refreshTimer{nullptr};
};

} // namespace gui

#endif // INTCOIN_QT_MODELS_LIGHTNINGPEERMODEL_H
