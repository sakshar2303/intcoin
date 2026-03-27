// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_MODELS_LIGHTNINGCHANNELMODEL_H
#define INTCOIN_QT_MODELS_LIGHTNINGCHANNELMODEL_H

#include <qt/nodeinterface.h>

#include <QAbstractTableModel>
#include <QTimer>

#include <vector>

namespace gui {

/**
 * Column indices for Lightning channel table.
 */
enum class ChannelColumn {
    Status = 0,
    Peer,
    Capacity,
    LocalBalance,
    RemoteBalance,
    ChannelId,
    COUNT
};

/**
 * Table model for Lightning Network channels.
 *
 * Displays active and pending channels with balance information.
 * Auto-refreshes periodically to reflect channel state changes.
 */
class LightningChannelModel : public QAbstractTableModel
{
    Q_OBJECT

public:
    explicit LightningChannelModel(INodeInterface* nodeInterface, QWidget* parent = nullptr);
    ~LightningChannelModel() override;

    // QAbstractTableModel interface
    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    int columnCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;

    /** Refresh channel data from node */
    void refresh();

    /** Get channel at row */
    const LightningChannel* getChannelAtRow(int row) const;

    /** Get channel by ID */
    const LightningChannel* getChannelById(const std::string& channelId) const;

    /** Set auto-refresh interval in milliseconds (0 to disable) */
    void setAutoRefreshInterval(int msec);

    /** Check if Lightning is enabled */
    bool isLightningEnabled() const;

Q_SIGNALS:
    /** Emitted when channel data changes */
    void channelsUpdated();

    /** Emitted when Lightning enabled state changes */
    void lightningStateChanged(bool enabled);

private Q_SLOTS:
    void onAutoRefresh();

private:
    QString formatState(ChannelState state) const;
    QString formatAmount(int64_t amount) const;

    INodeInterface* m_nodeInterface{nullptr};
    std::vector<LightningChannel> m_channels;
    QTimer* m_refreshTimer{nullptr};
    bool m_lightningEnabled{false};
};

} // namespace gui

#endif // INTCOIN_QT_MODELS_LIGHTNINGCHANNELMODEL_H
