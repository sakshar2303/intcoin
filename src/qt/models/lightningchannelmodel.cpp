// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/models/lightningchannelmodel.h>
#include <qt/intcoinamount.h>

#include <util/logging.h>

#include <QBrush>
#include <QColor>
#include <QIcon>
#include <QWidget>

namespace gui {

LightningChannelModel::LightningChannelModel(INodeInterface* nodeInterface, QWidget* parent)
    : QAbstractTableModel(parent)
    , m_nodeInterface(nodeInterface)
    , m_refreshTimer(new QTimer(this))
{
    connect(m_refreshTimer, &QTimer::timeout, this, &LightningChannelModel::onAutoRefresh);

    // Check if Lightning is enabled
    if (m_nodeInterface) {
        m_lightningEnabled = m_nodeInterface->IsLightningEnabled();
    }

    LOG_DEBUG(logging::Category::NET, "LightningChannelModel initialized");
}

LightningChannelModel::~LightningChannelModel()
{
    if (m_refreshTimer->isActive()) {
        m_refreshTimer->stop();
    }
}

int LightningChannelModel::rowCount(const QModelIndex& parent) const
{
    if (parent.isValid()) {
        return 0;
    }
    return static_cast<int>(m_channels.size());
}

int LightningChannelModel::columnCount(const QModelIndex& parent) const
{
    if (parent.isValid()) {
        return 0;
    }
    return static_cast<int>(ChannelColumn::COUNT);
}

QVariant LightningChannelModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.row() >= static_cast<int>(m_channels.size())) {
        return QVariant();
    }

    const LightningChannel& channel = m_channels[index.row()];
    ChannelColumn col = static_cast<ChannelColumn>(index.column());

    if (role == Qt::DisplayRole) {
        switch (col) {
        case ChannelColumn::Status:
            return formatState(channel.state);
        case ChannelColumn::Peer:
            return channel.remoteAlias.empty()
                ? QString::fromStdString(channel.remotePubKey.substr(0, 16) + "...")
                : QString::fromStdString(channel.remoteAlias);
        case ChannelColumn::Capacity:
            return formatAmount(channel.capacity);
        case ChannelColumn::LocalBalance:
            return formatAmount(channel.localBalance);
        case ChannelColumn::RemoteBalance:
            return formatAmount(channel.remoteBalance);
        case ChannelColumn::ChannelId:
            return QString::fromStdString(channel.shortChannelId.empty()
                ? channel.channelId.substr(0, 16) + "..."
                : channel.shortChannelId);
        default:
            break;
        }
    } else if (role == Qt::ToolTipRole) {
        switch (col) {
        case ChannelColumn::Status:
            return formatState(channel.state) +
                (channel.isActive ? tr(" (Active)") : tr(" (Inactive)"));
        case ChannelColumn::Peer:
            return QString::fromStdString(channel.remotePubKey);
        case ChannelColumn::ChannelId:
            return QString::fromStdString(channel.channelId);
        default:
            break;
        }
    } else if (role == Qt::ForegroundRole) {
        if (col == ChannelColumn::Status) {
            switch (channel.state) {
            case ChannelState::OPEN:
                return channel.isActive ? QBrush(QColor(0, 180, 0)) : QBrush(QColor(180, 180, 0));
            case ChannelState::PENDING_OPEN:
                return QBrush(QColor(0, 120, 200));
            case ChannelState::PENDING_CLOSE:
            case ChannelState::FORCE_CLOSING:
                return QBrush(QColor(200, 120, 0));
            case ChannelState::CLOSED:
                return QBrush(QColor(128, 128, 128));
            default:
                break;
            }
        }
    } else if (role == Qt::TextAlignmentRole) {
        if (col == ChannelColumn::Capacity ||
            col == ChannelColumn::LocalBalance ||
            col == ChannelColumn::RemoteBalance) {
            return static_cast<int>(Qt::AlignRight | Qt::AlignVCenter);
        }
    }

    return QVariant();
}

QVariant LightningChannelModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
        return QVariant();
    }

    switch (static_cast<ChannelColumn>(section)) {
    case ChannelColumn::Status:
        return tr("Status");
    case ChannelColumn::Peer:
        return tr("Peer");
    case ChannelColumn::Capacity:
        return tr("Capacity");
    case ChannelColumn::LocalBalance:
        return tr("Local");
    case ChannelColumn::RemoteBalance:
        return tr("Remote");
    case ChannelColumn::ChannelId:
        return tr("Channel ID");
    default:
        return QVariant();
    }
}

void LightningChannelModel::refresh()
{
    if (!m_nodeInterface) {
        return;
    }

    bool wasEnabled = m_lightningEnabled;
    m_lightningEnabled = m_nodeInterface->IsLightningEnabled();

    if (wasEnabled != m_lightningEnabled) {
        Q_EMIT lightningStateChanged(m_lightningEnabled);
    }

    if (!m_lightningEnabled) {
        if (!m_channels.empty()) {
            beginResetModel();
            m_channels.clear();
            endResetModel();
            Q_EMIT channelsUpdated();
        }
        return;
    }

    std::vector<LightningChannel> newChannels;

    try {
        // Get active channels
        auto activeChannels = m_nodeInterface->GetLightningChannels();
        newChannels.insert(newChannels.end(), activeChannels.begin(), activeChannels.end());

        // Get pending channels
        auto pendingChannels = m_nodeInterface->GetPendingLightningChannels();
        newChannels.insert(newChannels.end(), pendingChannels.begin(), pendingChannels.end());

        LOG_DEBUG(logging::Category::NET,
            logging::FormatLogMessage("Refreshed channels: %zu active, %zu pending",
                activeChannels.size(), pendingChannels.size()));
    } catch (const std::exception& e) {
        LOG_ERROR(logging::Category::NET,
            logging::FormatLogMessage("Failed to refresh channels: %s", e.what()));
        return;
    }

    beginResetModel();
    m_channels = std::move(newChannels);
    endResetModel();

    Q_EMIT channelsUpdated();
}

const LightningChannel* LightningChannelModel::getChannelAtRow(int row) const
{
    if (row < 0 || row >= static_cast<int>(m_channels.size())) {
        return nullptr;
    }
    return &m_channels[row];
}

const LightningChannel* LightningChannelModel::getChannelById(const std::string& channelId) const
{
    for (const auto& channel : m_channels) {
        if (channel.channelId == channelId) {
            return &channel;
        }
    }
    return nullptr;
}

void LightningChannelModel::setAutoRefreshInterval(int msec)
{
    if (msec <= 0) {
        m_refreshTimer->stop();
    } else {
        m_refreshTimer->start(msec);
    }
}

bool LightningChannelModel::isLightningEnabled() const
{
    return m_lightningEnabled;
}

void LightningChannelModel::onAutoRefresh()
{
    refresh();
}

QString LightningChannelModel::formatState(ChannelState state) const
{
    switch (state) {
    case ChannelState::PENDING_OPEN:
        return tr("Pending Open");
    case ChannelState::OPEN:
        return tr("Open");
    case ChannelState::PENDING_CLOSE:
        return tr("Pending Close");
    case ChannelState::FORCE_CLOSING:
        return tr("Force Closing");
    case ChannelState::CLOSED:
        return tr("Closed");
    case ChannelState::WAITING_CLOSE:
        return tr("Waiting Close");
    default:
        return tr("Unknown");
    }
}

QString LightningChannelModel::formatAmount(int64_t amount) const
{
    return INTcoinAmount::Format(amount);
}

} // namespace gui
