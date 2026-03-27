// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/models/transactiontablemodel.h>
#include <qt/guiconstants.h>
#include <qt/intcoinamount.h>

#include <qt/nodeinterface.h>
#include <wallet/walletmanager.h>
#include <util/logging.h>

#include <QBrush>
#include <QColor>
#include <QIcon>

namespace gui {

QString TransactionRecord::getStatusIcon() const
{
    if (abandoned) {
        return ":/icons/tx_abandoned";
    }
    if (confirmations < 0) {
        return ":/icons/tx_conflicted";
    }
    if (confirmations == 0) {
        return ":/icons/tx_pending";
    }
    if (confirmations < 6) {
        return ":/icons/tx_confirming";
    }
    return ":/icons/tx_confirmed";
}

QString TransactionRecord::getFormattedAmount() const
{
    QString prefix = (amount >= 0) ? "+" : "";
    return prefix + INTcoinAmount::FormatWithUnit(amount);
}

QString TransactionRecord::getAmountColor() const
{
    if (abandoned || confirmations < 0) {
        return colors::TX_CONFLICTED;
    }
    if (amount >= 0) {
        return colors::SUCCESS;
    }
    return colors::COLOR_ERROR;
}

TransactionTableModel::TransactionTableModel(INodeInterface* nodeInterface, QObject* parent)
    : QAbstractTableModel(parent)
    , m_nodeInterface(nodeInterface)
{
    LOG_DEBUG(logging::Category::WALLET, "TransactionTableModel initialized");
    loadTransactions();
}

int TransactionTableModel::rowCount(const QModelIndex& parent) const
{
    if (parent.isValid()) {
        return 0;
    }
    return static_cast<int>(m_filteredRecords.size());
}

int TransactionTableModel::columnCount(const QModelIndex& parent) const
{
    if (parent.isValid()) {
        return 0;
    }
    return static_cast<int>(TransactionColumn::COUNT);
}

QVariant TransactionTableModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.row() < 0 ||
        index.row() >= static_cast<int>(m_filteredRecords.size())) {
        return QVariant();
    }

    const TransactionRecord* rec = m_filteredRecords[index.row()];
    if (!rec) {
        return QVariant();
    }

    auto column = static_cast<TransactionColumn>(index.column());

    switch (role) {
        case Qt::DisplayRole:
            switch (column) {
                case TransactionColumn::Status:
                    if (rec->abandoned) {
                        return tr("Abandoned");
                    }
                    if (rec->confirmations < 0) {
                        return tr("Conflicted");
                    }
                    if (rec->confirmations == 0) {
                        return tr("Pending");
                    }
                    return QString::number(rec->confirmations);

                case TransactionColumn::Date:
                    return rec->dateTime.toString("yyyy-MM-dd hh:mm");

                case TransactionColumn::Type:
                    if (rec->type == "send") return tr("Sent");
                    if (rec->type == "receive") return tr("Received");
                    if (rec->type == "generate") return tr("Mined");
                    if (rec->type == "immature") return tr("Immature");
                    return rec->type;

                case TransactionColumn::Address:
                    if (!rec->label.isEmpty()) {
                        return rec->label;
                    }
                    return rec->address;

                case TransactionColumn::Amount:
                    return rec->getFormattedAmount();

                default:
                    return QVariant();
            }

        case Qt::ForegroundRole:
            if (column == TransactionColumn::Amount) {
                return QBrush(QColor(rec->getAmountColor()));
            }
            if (rec->abandoned || rec->confirmations < 0) {
                return QBrush(QColor(colors::TX_CONFLICTED));
            }
            if (rec->confirmations == 0) {
                return QBrush(QColor(colors::TX_PENDING));
            }
            return QVariant();

        case Qt::ToolTipRole:
            switch (column) {
                case TransactionColumn::Status:
                    if (rec->abandoned) {
                        return tr("Transaction has been abandoned");
                    }
                    if (rec->confirmations < 0) {
                        return tr("Transaction conflicts with another transaction");
                    }
                    if (rec->confirmations == 0) {
                        return tr("Transaction is pending confirmation");
                    }
                    return tr("%1 confirmations").arg(rec->confirmations);

                case TransactionColumn::Address:
                    if (!rec->label.isEmpty()) {
                        return QString("%1\n%2").arg(rec->label).arg(rec->address);
                    }
                    return rec->address;

                case TransactionColumn::Amount:
                    if (rec->fee > 0) {
                        return tr("Amount: %1\nFee: %2")
                            .arg(INTcoinAmount::FormatWithUnit(rec->amount))
                            .arg(INTcoinAmount::FormatWithUnit(rec->fee));
                    }
                    return INTcoinAmount::FormatWithUnit(rec->amount);

                default:
                    return QVariant();
            }

        case Qt::TextAlignmentRole:
            if (column == TransactionColumn::Amount) {
                return static_cast<int>(Qt::AlignRight | Qt::AlignVCenter);
            }
            return QVariant();

        case Qt::UserRole:  // Raw txid for double-click handling
            return QString::fromStdString(rec->txid.ToString());

        default:
            return QVariant();
    }
}

QVariant TransactionTableModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
        return QVariant();
    }

    auto column = static_cast<TransactionColumn>(section);
    switch (column) {
        case TransactionColumn::Status:
            return tr("Status");
        case TransactionColumn::Date:
            return tr("Date");
        case TransactionColumn::Type:
            return tr("Type");
        case TransactionColumn::Address:
            return tr("Address");
        case TransactionColumn::Amount:
            return tr("Amount");
        default:
            return QVariant();
    }
}

Qt::ItemFlags TransactionTableModel::flags(const QModelIndex& index) const
{
    if (!index.isValid()) {
        return Qt::NoItemFlags;
    }
    return Qt::ItemIsEnabled | Qt::ItemIsSelectable;
}

void TransactionTableModel::refresh()
{
    LOG_DEBUG(logging::Category::WALLET, "Refreshing transaction table");
    loadTransactions();
}

uint256 TransactionTableModel::getTxidAtRow(int row) const
{
    if (row < 0 || row >= static_cast<int>(m_filteredRecords.size())) {
        return uint256();
    }
    return m_filteredRecords[row]->txid;
}

const TransactionRecord* TransactionTableModel::getRecordAtRow(int row) const
{
    if (row < 0 || row >= static_cast<int>(m_filteredRecords.size())) {
        return nullptr;
    }
    return m_filteredRecords[row];
}

bool TransactionTableModel::abandonTransaction(int row)
{
    if (!m_nodeInterface || !m_nodeInterface->HasWallet()) {
        return false;
    }

    const TransactionRecord* rec = getRecordAtRow(row);
    if (!rec || rec->confirmations > 0) {
        return false;  // Cannot abandon confirmed transaction
    }

    auto* walletMgr = m_nodeInterface->GetWalletManager();
    if (!walletMgr) {
        return false;
    }

    LOG_INFO(logging::Category::WALLET,
        logging::FormatLogMessage("Abandoning transaction: %s", rec->txid.ToString().c_str()));

    if (walletMgr->AbandonTransaction(rec->txid)) {
        refresh();
        return true;
    }
    return false;
}

void TransactionTableModel::setDateFilter(const QDateTime& from, const QDateTime& to)
{
    if (m_filterDateFrom != from || m_filterDateTo != to) {
        m_filterDateFrom = from;
        m_filterDateTo = to;
        beginResetModel();
        applyFilters();
        endResetModel();
    }
}

void TransactionTableModel::setTypeFilter(const QStringList& types)
{
    if (m_filterTypes != types) {
        m_filterTypes = types;
        beginResetModel();
        applyFilters();
        endResetModel();
    }
}

void TransactionTableModel::setMinAmount(CAmount amount)
{
    if (m_filterMinAmount != amount) {
        m_filterMinAmount = amount;
        beginResetModel();
        applyFilters();
        endResetModel();
    }
}

void TransactionTableModel::setSearchFilter(const QString& text)
{
    QString trimmed = text.trimmed();
    if (m_filterSearch != trimmed) {
        m_filterSearch = trimmed;
        beginResetModel();
        applyFilters();
        endResetModel();
    }
}

void TransactionTableModel::applyAllFilters(const QDateTime& dateFrom, const QDateTime& dateTo,
                                             const QStringList& types, CAmount minAmount,
                                             const QString& search)
{
    QString trimmedSearch = search.trimmed();

    // Check if any filter actually changed
    bool changed = (m_filterDateFrom != dateFrom) ||
                   (m_filterDateTo != dateTo) ||
                   (m_filterTypes != types) ||
                   (m_filterMinAmount != minAmount) ||
                   (m_filterSearch != trimmedSearch);

    if (!changed) {
        return;
    }

    m_filterDateFrom = dateFrom;
    m_filterDateTo = dateTo;
    m_filterTypes = types;
    m_filterMinAmount = minAmount;
    m_filterSearch = trimmedSearch;

    beginResetModel();
    applyFilters();
    endResetModel();
}

void TransactionTableModel::clearFilters()
{
    if (m_filterDateFrom.isNull() && m_filterDateTo.isNull() &&
        m_filterTypes.isEmpty() && m_filterMinAmount == 0 && m_filterSearch.isEmpty()) {
        return;  // Already cleared
    }

    m_filterDateFrom = QDateTime();
    m_filterDateTo = QDateTime();
    m_filterTypes.clear();
    m_filterMinAmount = 0;
    m_filterSearch.clear();

    beginResetModel();
    applyFilters();
    endResetModel();
}

void TransactionTableModel::loadTransactions()
{
    if (!m_nodeInterface || !m_nodeInterface->HasWallet()) {
        beginResetModel();
        m_allRecords.clear();
        m_filteredRecords.clear();
        endResetModel();
        return;
    }

    auto* walletMgr = m_nodeInterface->GetWalletManager();
    if (!walletMgr) {
        return;
    }

    LOG_DEBUG(logging::Category::WALLET, "Loading transactions from wallet");

    beginResetModel();

    // Get transactions from wallet (up to 10000)
    auto txInfos = walletMgr->ListTransactions(10000, 0);

    m_allRecords.clear();
    m_allRecords.reserve(txInfos.size());

    for (const auto& info : txInfos) {
        TransactionRecord rec;
        rec.txid = info.txid;
        rec.dateTime = QDateTime::fromSecsSinceEpoch(info.time);
        rec.type = QString::fromStdString(info.category);
        rec.address = QString::fromStdString(info.address);
        rec.label = QString::fromStdString(info.label);
        rec.amount = info.amount;
        rec.fee = info.fee;
        rec.confirmations = info.confirmations;
        rec.abandoned = info.abandoned;
        rec.bip125_replaceable = info.bip125_replaceable;
        m_allRecords.push_back(rec);
    }

    LOG_DEBUG(logging::Category::WALLET,
        logging::FormatLogMessage("Loaded %zu transactions", m_allRecords.size()));

    // Apply current filters
    applyFilters();

    endResetModel();
    Q_EMIT transactionsUpdated();
}

void TransactionTableModel::applyFilters()
{
    m_filteredRecords.clear();
    m_filteredRecords.reserve(m_allRecords.size());

    for (const auto& rec : m_allRecords) {
        if (matchesFilters(rec)) {
            m_filteredRecords.push_back(&rec);
        }
    }

    LOG_DEBUG(logging::Category::WALLET,
        logging::FormatLogMessage("Filtered to %zu transactions", m_filteredRecords.size()));
}

bool TransactionTableModel::matchesFilters(const TransactionRecord& record) const
{
    // Date filter
    if (m_filterDateFrom.isValid() && record.dateTime < m_filterDateFrom) {
        return false;
    }
    if (m_filterDateTo.isValid() && record.dateTime > m_filterDateTo) {
        return false;
    }

    // Type filter
    if (!m_filterTypes.isEmpty() && !m_filterTypes.contains(record.type)) {
        return false;
    }

    // Minimum amount filter (absolute value)
    if (m_filterMinAmount > 0) {
        CAmount absAmount = (record.amount >= 0) ? record.amount : -record.amount;
        if (absAmount < m_filterMinAmount) {
            return false;
        }
    }

    // Search filter (address or label)
    if (!m_filterSearch.isEmpty()) {
        bool found = record.address.contains(m_filterSearch, Qt::CaseInsensitive) ||
                     record.label.contains(m_filterSearch, Qt::CaseInsensitive) ||
                     QString::fromStdString(record.txid.ToString()).contains(m_filterSearch, Qt::CaseInsensitive);
        if (!found) {
            return false;
        }
    }

    return true;
}

} // namespace gui
