// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/peertablesortproxy.h>

#include <qt/peertablemodel.h>

#include <QModelIndex>
#include <QString>
#include <QVariant>

PeerTableSortProxy::PeerTableSortProxy(QObject* parent)
    : QSortFilterProxyModel(parent)
{
}

bool PeerTableSortProxy::lessThan(const QModelIndex& left_index, const QModelIndex& right_index) const
{
    // Get raw data from the source model using UserRole for numeric comparison
    QVariant left_data = sourceModel()->data(left_index, Qt::UserRole);
    QVariant right_data = sourceModel()->data(right_index, Qt::UserRole);

    // If UserRole data is not available, fall back to display role
    if (!left_data.isValid()) {
        left_data = sourceModel()->data(left_index, Qt::DisplayRole);
    }
    if (!right_data.isValid()) {
        right_data = sourceModel()->data(right_index, Qt::DisplayRole);
    }

    switch (static_cast<PeerTableModel::ColumnIndex>(left_index.column())) {
    case PeerTableModel::NodeId:
        // Node ID: numeric comparison
        return left_data.toLongLong() < right_data.toLongLong();

    case PeerTableModel::Ping:
        // Ping time: numeric comparison (double)
        return left_data.toDouble() < right_data.toDouble();

    case PeerTableModel::Sent:
    case PeerTableModel::Received:
        // Bytes sent/received: numeric comparison
        return left_data.toLongLong() < right_data.toLongLong();

    case PeerTableModel::Address:
    case PeerTableModel::Network:
    case PeerTableModel::SubVersion:
        // String columns: lexicographic comparison
        return left_data.toString().compare(right_data.toString(), Qt::CaseInsensitive) < 0;

    default:
        // Fallback to string comparison
        return left_data.toString().compare(right_data.toString(), Qt::CaseInsensitive) < 0;
    }
}
