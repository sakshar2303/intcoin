// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_PEERTABLEMODEL_H
#define INTCOIN_QT_PEERTABLEMODEL_H

#include <QAbstractTableModel>
#include <QStringList>
#include <QTimer>

#include <memory>
#include <vector>

namespace gui {
class INodeInterface;
}

class ClientModel;

/**
 * Peer information cache entry.
 */
struct CachedPeerInfo
{
    int64_t nodeId{0};
    QString address;
    QString subVersion;
    int64_t connTime{0};          // Connection time (seconds)
    int64_t lastSend{0};          // Last message sent (seconds)
    int64_t lastRecv{0};          // Last message received (seconds)
    int64_t bytesSent{0};
    int64_t bytesRecv{0};
    int startingHeight{0};
    int currentHeight{0};
    double pingTime{0.0};         // Ping time in ms
    double pingWait{0.0};         // Ping wait time in ms
    bool isInbound{false};
    QString network;              // IPv4, IPv6, Onion, I2P, CJDNS
    QString permissions;
};

/**
 * Qt model for connected peers.
 *
 * Provides a table model interface to the list of connected peers
 * for use in QTableView widgets.
 */
class PeerTableModel : public QAbstractTableModel
{
    Q_OBJECT

public:
    /**
     * Column indices.
     */
    enum ColumnIndex {
        NodeId = 0,
        Address,
        Network,
        Ping,
        Sent,
        Received,
        SubVersion,
        ColumnCount
    };

    explicit PeerTableModel(ClientModel* clientModel, QObject* parent = nullptr);
    ~PeerTableModel();

    // QAbstractTableModel interface
    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    int columnCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;
    Qt::ItemFlags flags(const QModelIndex& index) const override;
    QModelIndex index(int row, int column, const QModelIndex& parent = QModelIndex()) const override;

    /**
     * Get peer info for a specific row.
     */
    const CachedPeerInfo* getPeerInfo(int row) const;

    /**
     * Get peer info by node ID.
     */
    const CachedPeerInfo* getPeerInfoById(int64_t nodeId) const;

public Q_SLOTS:
    /**
     * Refresh peer list from node.
     */
    void refresh();

private:
    ClientModel* m_clientModel{nullptr};
    QTimer* m_refreshTimer{nullptr};

    std::vector<CachedPeerInfo> m_cachedPeers;
    QStringList m_columns;

    void startAutoRefresh();
};

#endif // INTCOIN_QT_PEERTABLEMODEL_H
