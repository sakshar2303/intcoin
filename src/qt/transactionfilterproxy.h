// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_TRANSACTIONFILTERPROXY_H
#define INTCOIN_QT_TRANSACTIONFILTERPROXY_H

#include <QDateTime>
#include <QSortFilterProxyModel>

namespace gui {

/**
 * Filter proxy model for transaction list.
 * Provides filtering by type, date range, address, and amount.
 */
class TransactionFilterProxy : public QSortFilterProxyModel
{
    Q_OBJECT

public:
    explicit TransactionFilterProxy(QObject* parent = nullptr);
    ~TransactionFilterProxy() override = default;

    //! Transaction types (bitmask)
    enum TypeFilter {
        ALL_TYPES = 0xFFFF,
        COMMON_TYPES = 0x01FF,
        TYPE_RECEIVE = 1 << 0,
        TYPE_SEND = 1 << 1,
        TYPE_GENERATED = 1 << 2,
        TYPE_IMMATURE = 1 << 3,
        TYPE_ORPHAN = 1 << 4,
        TYPE_WATCHONLY_RECEIVE = 1 << 5,
        TYPE_WATCHONLY_SEND = 1 << 6,
        TYPE_SELF = 1 << 7,
        TYPE_OTHER = 1 << 8
    };

    //! Set filter by date range (inclusive)
    void SetDateRange(const QDateTime& from, const QDateTime& to);

    //! Set filter by transaction types (bitmask)
    void SetTypeFilter(quint32 types);

    //! Set filter by address substring
    void SetAddressFilter(const QString& address);

    //! Set filter by minimum amount (in base units)
    void SetMinAmount(qint64 minimum);

    //! Set whether to show watch-only transactions
    void SetShowWatchOnly(bool show);

    //! Set search string (searches address and label)
    void SetSearchString(const QString& search);

    //! Get limit on number of displayed rows
    int GetLimit() const { return m_limit; }

    //! Set limit on number of displayed rows (0 = unlimited)
    void SetLimit(int limit);

    //! Row count respecting limit
    int rowCount(const QModelIndex& parent = QModelIndex()) const override;

protected:
    bool filterAcceptsRow(int sourceRow, const QModelIndex& sourceParent) const override;

private:
    QDateTime m_dateFrom;
    QDateTime m_dateTo;
    quint32 m_typeFilter;
    QString m_addressFilter;
    QString m_searchString;
    qint64 m_minAmount;
    bool m_showWatchOnly;
    int m_limit;
};

} // namespace gui

#endif // INTCOIN_QT_TRANSACTIONFILTERPROXY_H
