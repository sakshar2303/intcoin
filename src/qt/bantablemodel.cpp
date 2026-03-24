// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/bantablemodel.h>
#include <qt/clientmodel.h>
#include <qt/nodeinterface.h>

#include <QDateTime>
#include <QLocale>

BanTableModel::BanTableModel(ClientModel* clientModel, QObject* parent)
    : QAbstractTableModel(parent)
    , m_clientModel(clientModel)
{
    m_columns << tr("Address/Subnet")
              << tr("Banned Since")
              << tr("Banned Until");

    // Initial refresh
    refresh();
}

BanTableModel::~BanTableModel() = default;

int BanTableModel::rowCount(const QModelIndex& parent) const
{
    Q_UNUSED(parent);
    return static_cast<int>(m_cachedBans.size());
}

int BanTableModel::columnCount(const QModelIndex& parent) const
{
    Q_UNUSED(parent);
    return ColumnCount;
}

QVariant BanTableModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.row() >= static_cast<int>(m_cachedBans.size())) {
        return QVariant();
    }

    const CachedBanEntry& entry = m_cachedBans[index.row()];

    if (role == Qt::DisplayRole) {
        switch (index.column()) {
        case Address:
            return entry.address;
        case BanTime: {
            QDateTime dt = QDateTime::fromSecsSinceEpoch(entry.banTime);
            return QLocale::system().toString(dt, QLocale::ShortFormat);
        }
        case BanUntil: {
            if (entry.banUntil == 0) {
                return tr("Never");
            }
            QDateTime dt = QDateTime::fromSecsSinceEpoch(entry.banUntil);
            return QLocale::system().toString(dt, QLocale::ShortFormat);
        }
        }
    }

    if (role == Qt::TextAlignmentRole) {
        return static_cast<int>(Qt::AlignLeft | Qt::AlignVCenter);
    }

    if (role == Qt::ToolTipRole) {
        QDateTime banSince = QDateTime::fromSecsSinceEpoch(entry.banTime);
        QString tooltip = tr("Banned since: %1").arg(QLocale::system().toString(banSince, QLocale::LongFormat));

        if (entry.banUntil > 0) {
            QDateTime banUntil = QDateTime::fromSecsSinceEpoch(entry.banUntil);
            int64_t remaining = entry.banUntil - QDateTime::currentSecsSinceEpoch();

            tooltip += "\n" + tr("Banned until: %1").arg(QLocale::system().toString(banUntil, QLocale::LongFormat));

            if (remaining > 0) {
                int days = remaining / (24 * 3600);
                int hours = (remaining % (24 * 3600)) / 3600;
                int mins = (remaining % 3600) / 60;

                if (days > 0) {
                    tooltip += "\n" + tr("Remaining: %1 days, %2 hours").arg(days).arg(hours);
                } else if (hours > 0) {
                    tooltip += "\n" + tr("Remaining: %1 hours, %2 minutes").arg(hours).arg(mins);
                } else {
                    tooltip += "\n" + tr("Remaining: %1 minutes").arg(mins);
                }
            }
        } else {
            tooltip += "\n" + tr("Permanent ban");
        }

        return tooltip;
    }

    // Custom roles for sorting
    if (role == Qt::UserRole) {
        switch (index.column()) {
        case BanTime:
            return static_cast<qlonglong>(entry.banTime);
        case BanUntil:
            return static_cast<qlonglong>(entry.banUntil);
        default:
            return data(index, Qt::DisplayRole);
        }
    }

    return QVariant();
}

QVariant BanTableModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation == Qt::Horizontal && role == Qt::DisplayRole) {
        if (section >= 0 && section < m_columns.size()) {
            return m_columns[section];
        }
    }
    return QVariant();
}

Qt::ItemFlags BanTableModel::flags(const QModelIndex& index) const
{
    if (!index.isValid()) return Qt::NoItemFlags;
    return Qt::ItemIsSelectable | Qt::ItemIsEnabled;
}

QModelIndex BanTableModel::index(int row, int column, const QModelIndex& parent) const
{
    Q_UNUSED(parent);
    if (row >= 0 && row < static_cast<int>(m_cachedBans.size()) &&
        column >= 0 && column < ColumnCount) {
        return createIndex(row, column);
    }
    return QModelIndex();
}

const CachedBanEntry* BanTableModel::getBanEntry(int row) const
{
    if (row >= 0 && row < static_cast<int>(m_cachedBans.size())) {
        return &m_cachedBans[row];
    }
    return nullptr;
}

bool BanTableModel::isBanned(const QString& address) const
{
    for (const auto& entry : m_cachedBans) {
        if (entry.address == address) {
            // Check if ban is still active
            if (entry.banUntil == 0) {
                return true;  // Permanent ban
            }
            return entry.banUntil > QDateTime::currentSecsSinceEpoch();
        }
    }
    return false;
}

void BanTableModel::refresh()
{
    if (!m_clientModel || !m_clientModel->node()) {
        return;
    }

    // Get ban list from node
    auto bans = m_clientModel->node()->GetBanList();

    beginResetModel();
    m_cachedBans.clear();

    for (const auto& ban : bans) {
        CachedBanEntry cached;
        cached.address = QString::fromStdString(ban.address);
        cached.banTime = ban.banTime;
        cached.banUntil = ban.banUntil;

        m_cachedBans.push_back(cached);
    }

    endResetModel();
}
