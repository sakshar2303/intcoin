// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_MODELS_PEERTABLEMODEL_H
#define INTCOIN_QT_MODELS_PEERTABLEMODEL_H

#include <QAbstractTableModel>
#include <QList>
#include <QTimer>

#include <cstdint>

namespace gui {
class INodeInterface;
}

namespace gui {

/**
 * Peer table entry with Qt types for display in PeerTableModel.
 * This is separate from gui::PeerInfo in nodeinterface.h which uses std::string.
 */
struct PeerTableEntry {
    int64_t id{0};
    QString address;
    QString addrLocal;
    bool inbound{false};
    QString version;
    QString subversion;
    int64_t startingHeight{0};
    int64_t syncedHeaders{-1};
    int64_t syncedBlocks{-1};
    double pingTime{0.0};         // milliseconds
    double pingWait{0.0};         // milliseconds
    int64_t bytesSent{0};
    int64_t bytesRecv{0};
    int64_t connTime{0};          // connection time (unix timestamp)
    int64_t lastSend{0};
    int64_t lastRecv{0};
    bool whitelisted{false};
    QString network;              // ipv4, ipv6, onion, i2p, cjdns
    QString permissions;
    int banScore{0};
};

/**
 * Qt table model for displaying connected peers.
 *
 * Columns: ID, Address, Direction, Version, Height, Ping, Data, Time
 */
class PeerTableModel : public QAbstractTableModel {
    Q_OBJECT

public:
    enum Column {
        ColId = 0,
        ColAddress,
        ColDirection,
        ColNetwork,
        ColVersion,
        ColHeight,
        ColPing,
        ColData,
        ColTime,
        ColCount
    };

    explicit PeerTableModel(INodeInterface* nodeInterface, QObject* parent = nullptr);
    ~PeerTableModel() override;

    // QAbstractTableModel interface
    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    int columnCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;
    Qt::ItemFlags flags(const QModelIndex& index) const override;

    // Get peer info at row
    const PeerTableEntry* getPeerInfo(int row) const;
    const PeerTableEntry* getPeerById(int64_t id) const;

    // Actions
    bool disconnectPeer(int64_t peerId);
    bool banPeer(const QString& address, int banTimeSeconds);

public Q_SLOTS:
    void refresh();

Q_SIGNALS:
    void peerCountChanged(int inbound, int outbound);

private:
    QString formatBytes(int64_t bytes) const;
    QString formatDuration(int64_t seconds) const;
    QString formatPing(double ms) const;

    INodeInterface* m_nodeInterface{nullptr};
    QList<PeerTableEntry> m_peers;
    QTimer* m_refreshTimer{nullptr};
};

} // namespace gui

#endif // INTCOIN_QT_MODELS_PEERTABLEMODEL_H
