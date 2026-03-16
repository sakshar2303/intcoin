// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <qt/transactionfilterproxy.h>
#include <qt/transactiontablemodel.h>
#include <qt/transactionrecord.h>

// Suppress deprecation warning for invalidateFilter() in Qt 6.10+
// We use invalidateFilter() for Qt 6.8.x compatibility
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#endif

namespace gui {

TransactionFilterProxy::TransactionFilterProxy(QObject* parent)
    : QSortFilterProxyModel(parent)
    , m_typeFilter(ALL_TYPES)
    , m_minAmount(0)
    , m_showWatchOnly(true)
    , m_limit(0)
{
    setDynamicSortFilter(true);
    setFilterCaseSensitivity(Qt::CaseInsensitive);
    setSortCaseSensitivity(Qt::CaseInsensitive);
}

void TransactionFilterProxy::SetDateRange(const QDateTime& from, const QDateTime& to)
{
    m_dateFrom = from;
    m_dateTo = to;
    invalidateFilter();
}

void TransactionFilterProxy::SetTypeFilter(quint32 types)
{
    m_typeFilter = types;
    invalidateFilter();
}

void TransactionFilterProxy::SetAddressFilter(const QString& address)
{
    m_addressFilter = address;
    invalidateFilter();
}

void TransactionFilterProxy::SetMinAmount(qint64 minimum)
{
    m_minAmount = minimum;
    invalidateFilter();
}

void TransactionFilterProxy::SetShowWatchOnly(bool show)
{
    m_showWatchOnly = show;
    invalidateFilter();
}

void TransactionFilterProxy::SetSearchString(const QString& search)
{
    m_searchString = search;
    invalidateFilter();
}

void TransactionFilterProxy::SetLimit(int limit)
{
    m_limit = limit;
}

int TransactionFilterProxy::rowCount(const QModelIndex& parent) const
{
    int count = QSortFilterProxyModel::rowCount(parent);
    if (m_limit > 0 && count > m_limit) {
        return m_limit;
    }
    return count;
}

bool TransactionFilterProxy::filterAcceptsRow(int sourceRow, const QModelIndex& sourceParent) const
{
    QModelIndex index = sourceModel()->index(sourceRow, 0, sourceParent);

    // Type filter
    int typeInt = index.data(TransactionTableModel::TypeRole).toInt();
    TransactionRecord::Type type = static_cast<TransactionRecord::Type>(typeInt);
    bool matchesType = false;

    switch (type) {
    case TransactionRecord::Type::RecvWithAddress:
    case TransactionRecord::Type::RecvFromOther:
        matchesType = (m_typeFilter & TYPE_RECEIVE);
        break;
    case TransactionRecord::Type::SendToAddress:
    case TransactionRecord::Type::SendToOther:
        matchesType = (m_typeFilter & TYPE_SEND);
        break;
    case TransactionRecord::Type::Generated:
        matchesType = (m_typeFilter & TYPE_GENERATED);
        break;
    case TransactionRecord::Type::SendToSelf:
        matchesType = (m_typeFilter & TYPE_SELF);
        break;
    case TransactionRecord::Type::Other:
    default:
        matchesType = (m_typeFilter & TYPE_OTHER);
        break;
    }

    if (!matchesType) {
        return false;
    }

    // Date filter
    if (m_dateFrom.isValid() || m_dateTo.isValid()) {
        QDateTime date = index.data(TransactionTableModel::DateRole).toDateTime();
        if (m_dateFrom.isValid() && date < m_dateFrom) {
            return false;
        }
        if (m_dateTo.isValid() && date > m_dateTo) {
            return false;
        }
    }

    // Address filter
    if (!m_addressFilter.isEmpty()) {
        QString address = index.data(TransactionTableModel::AddressRole).toString();
        if (!address.contains(m_addressFilter, Qt::CaseInsensitive)) {
            return false;
        }
    }

    // Amount filter
    qint64 amount = llabs(index.data(TransactionTableModel::AmountRole).toLongLong());
    if (amount < m_minAmount) {
        return false;
    }

    // Watch-only filter - not currently tracked in this model
    // Will be added when watch-only wallet support is implemented
    Q_UNUSED(m_showWatchOnly);

    // Search string (searches address and label)
    if (!m_searchString.isEmpty()) {
        QString address = index.data(TransactionTableModel::AddressRole).toString();
        QString label = index.data(TransactionTableModel::LabelRole).toString();

        if (!address.contains(m_searchString, Qt::CaseInsensitive) &&
            !label.contains(m_searchString, Qt::CaseInsensitive)) {
            return false;
        }
    }

    return true;
}

} // namespace gui

#if defined(__clang__)
#pragma clang diagnostic pop
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
