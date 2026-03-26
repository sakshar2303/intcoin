// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_PEERTABLESORTPROXY_H
#define INTCOIN_QT_PEERTABLESORTPROXY_H

#include <QSortFilterProxyModel>

QT_BEGIN_NAMESPACE
class QModelIndex;
QT_END_NAMESPACE

/**
 * Sort proxy model for the peer table.
 *
 * Provides custom sorting for peer data columns, ensuring that
 * numeric values (node ID, ping time, bytes sent/received) are
 * sorted numerically rather than lexicographically.
 */
class PeerTableSortProxy : public QSortFilterProxyModel
{
    Q_OBJECT

public:
    explicit PeerTableSortProxy(QObject* parent = nullptr);

protected:
    /**
     * Custom comparison for sorting.
     *
     * Uses Qt::UserRole data from the source model for numeric columns,
     * which provides the raw numeric values rather than formatted strings.
     */
    bool lessThan(const QModelIndex& left_index, const QModelIndex& right_index) const override;
};

#endif // INTCOIN_QT_PEERTABLESORTPROXY_H
