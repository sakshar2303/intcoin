// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/transactiontablemodel.h>
#include <qt/guiconstants.h>
#include <qt/guiutil.h>
#include <qt/intcoinamount.h>

#include <QBrush>
#include <QColor>
#include <QDateTime>
#include <QFont>
#include <QIcon>

#include <algorithm>

namespace gui {

TransactionTableModel::TransactionTableModel(QObject* parent)
    : QAbstractTableModel(parent)
{
}

int TransactionTableModel::rowCount(const QModelIndex& parent) const
{
    if (parent.isValid()) {
        return 0;
    }
    return static_cast<int>(records_.size());
}

int TransactionTableModel::columnCount(const QModelIndex& parent) const
{
    if (parent.isValid()) {
        return 0;
    }
    return ColumnCount;
}

QVariant TransactionTableModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.row() >= records_.size()) {
        return QVariant();
    }

    const TransactionRecord& record = records_.at(index.row());

    switch (role) {
    case Qt::DisplayRole:
        switch (index.column()) {
        case Status:
            return FormatTxStatus(record);
        case Watchonly:
            return record.isWatchOnly ? QString::fromUtf8("\xf0\x9f\x91\x81") : QString();  // Eye emoji
        case Date:
            return FormatTxDate(record);
        case Type:
            return FormatTxType(record);
        case ToAddress:
            return FormatTxAddress(record);
        case Amount:
            return FormatTxAmount(record);
        }
        break;

    case Qt::TextAlignmentRole:
        if (index.column() == Amount) {
            return static_cast<int>(Qt::AlignRight | Qt::AlignVCenter);
        }
        return static_cast<int>(Qt::AlignLeft | Qt::AlignVCenter);

    case Qt::ForegroundRole:
        if (index.column() == Amount) {
            return QBrush(GetAmountColor(record));
        }
        if (index.column() == Status) {
            return QBrush(GetStatusColor(record));
        }
        break;

    case Qt::FontRole:
        if (index.column() == Amount) {
            QFont font;
            font.setFamily("monospace");
            return font;
        }
        break;

    case Qt::ToolTipRole:
        return QString(
            tr("Transaction ID: %1\n"
               "Date: %2\n"
               "Type: %3\n"
               "Address: %4\n"
               "Amount: %5\n"
               "Status: %6"))
            .arg(record.txid)
            .arg(FormatTxDate(record))
            .arg(record.GetTypeString())
            .arg(record.address)
            .arg(FormatTxAmount(record))
            .arg(record.status.GetStatusString());

    case TxIdRole:
    case TxHashRole:
        return record.txid;

    case DateRole:
        return QDateTime::fromSecsSinceEpoch(record.time);

    case TypeRole:
        return static_cast<int>(record.type);

    case AddressRole:
        return record.address;

    case LabelRole:
        return record.label;

    case AmountRole:
    case RawAmountRole:
        return QVariant::fromValue(record.amount);

    case ConfirmationsRole:
        return record.status.depth;

    case StatusRole:
        return static_cast<int>(record.status.status);

    case FormattedAmountRole:
        return INTcoinAmount::FormatWithUnit(record.amount, displayUnit_);

    case WatchOnlyRole:
        return record.isWatchOnly;
    }

    return QVariant();
}

QVariant TransactionTableModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
        return QVariant();
    }

    switch (section) {
    case Status:
        return tr("");
    case Watchonly:
        return tr("");  // Icon column, no header text
    case Date:
        return tr("Date");
    case Type:
        return tr("Type");
    case ToAddress:
        return tr("Address");
    case Amount:
        return tr("Amount");
    }

    return QVariant();
}

Qt::ItemFlags TransactionTableModel::flags(const QModelIndex& index) const
{
    if (!index.isValid()) {
        return Qt::NoItemFlags;
    }
    return Qt::ItemIsSelectable | Qt::ItemIsEnabled;
}

void TransactionTableModel::SetDisplayUnit(UnitDisplayType unit)
{
    if (displayUnit_ != unit) {
        displayUnit_ = unit;
        Q_EMIT dataChanged(
            index(0, Amount),
            index(rowCount() - 1, Amount)
        );
    }
}

void TransactionTableModel::AddTransaction(const TransactionRecord& record)
{
    // Insert sorted by time (most recent first)
    int insertPos = 0;
    for (int i = 0; i < records_.size(); ++i) {
        if (record.time >= records_[i].time) {
            break;
        }
        ++insertPos;
    }

    beginInsertRows(QModelIndex(), insertPos, insertPos);
    records_.insert(insertPos, record);
    endInsertRows();

    Q_EMIT transactionAdded(record.txid);
}

void TransactionTableModel::UpdateTransaction(const QString& txid, int confirmations, bool inMainChain)
{
    int row = FindTransaction(txid);
    if (row < 0) {
        return;
    }

    records_[row].UpdateStatus(confirmations, inMainChain);

    QModelIndex startIdx = index(row, 0);
    QModelIndex endIdx = index(row, ColumnCount - 1);
    Q_EMIT dataChanged(startIdx, endIdx);
    Q_EMIT transactionUpdated(txid);
}

void TransactionTableModel::RemoveTransaction(const QString& txid)
{
    int row = FindTransaction(txid);
    if (row < 0) {
        return;
    }

    beginRemoveRows(QModelIndex(), row, row);
    records_.removeAt(row);
    endRemoveRows();
}

const TransactionRecord* TransactionTableModel::GetRecord(int row) const
{
    if (row >= 0 && row < records_.size()) {
        return &records_.at(row);
    }
    return nullptr;
}

const TransactionRecord* TransactionTableModel::GetRecord(const QString& txid) const
{
    int row = FindTransaction(txid);
    if (row >= 0) {
        return &records_.at(row);
    }
    return nullptr;
}

QList<TransactionRecord> TransactionTableModel::GetRecentTransactions(int limit) const
{
    // Records are already sorted by time (most recent first)
    int count = std::min(limit, static_cast<int>(records_.size()));
    return records_.mid(0, count);
}

void TransactionTableModel::Refresh()
{
    beginResetModel();
    // In a real implementation, this would reload from wallet
    endResetModel();
    Q_EMIT transactionsRefreshed();
}

void TransactionTableModel::Clear()
{
    beginResetModel();
    records_.clear();
    endResetModel();
}

CAmount TransactionTableModel::GetTotalReceived() const
{
    CAmount total = 0;
    for (const auto& record : records_) {
        if (record.IsReceived() && record.status.status != TransactionStatus::NotAccepted) {
            total += record.amount;
        }
    }
    return total;
}

CAmount TransactionTableModel::GetTotalSent() const
{
    CAmount total = 0;
    for (const auto& record : records_) {
        if (record.IsSent() && record.status.status != TransactionStatus::NotAccepted) {
            total += std::abs(record.amount);
        }
    }
    return total;
}

CAmount TransactionTableModel::GetTotalGenerated() const
{
    CAmount total = 0;
    for (const auto& record : records_) {
        if (record.IsGenerated() && record.status.status == TransactionStatus::Confirmed) {
            total += record.amount;
        }
    }
    return total;
}

QString TransactionTableModel::FormatTxStatus(const TransactionRecord& record) const
{
    switch (record.status.status) {
    case TransactionStatus::Confirmed:
        return QString::fromUtf8("\xe2\x9c\x93");  // Checkmark
    case TransactionStatus::Confirming:
        return QString::number(record.status.depth);
    case TransactionStatus::Unconfirmed:
        return QString::fromUtf8("\xe2\x8f\xb3");  // Hourglass
    case TransactionStatus::NotAccepted:
        return QString::fromUtf8("\xe2\x9c\x97");  // X mark
    case TransactionStatus::Abandoned:
        return QString::fromUtf8("\xe2\x9c\x97");  // X mark
    default:
        return "?";
    }
}

QString TransactionTableModel::FormatTxDate(const TransactionRecord& record) const
{
    QDateTime dateTime = QDateTime::fromSecsSinceEpoch(record.time);
    return FormatDateTime(dateTime);
}

QString TransactionTableModel::FormatTxType(const TransactionRecord& record) const
{
    return record.GetTypeString();
}

QString TransactionTableModel::FormatTxAddress(const TransactionRecord& record) const
{
    if (!record.label.isEmpty()) {
        return record.label;
    }
    return FormatAddressDisplay(record.address);
}

QString TransactionTableModel::FormatTxAmount(const TransactionRecord& record) const
{
    QString str = INTcoinAmount::Format(record.amount, displayUnit_);
    if (record.amount > 0) {
        str = "+" + str;
    }
    return str + " " + GetUnitName(displayUnit_);
}

QColor TransactionTableModel::GetStatusColor(const TransactionRecord& record) const
{
    switch (record.status.status) {
    case TransactionStatus::Confirmed:
        return QColor(colors::TX_CONFIRMED);
    case TransactionStatus::Confirming:
    case TransactionStatus::Unconfirmed:
        return QColor(colors::TX_PENDING);
    case TransactionStatus::NotAccepted:
    case TransactionStatus::Abandoned:
        return QColor(colors::TX_CONFLICTED);
    default:
        return QColor(colors::WARNING);
    }
}

QColor TransactionTableModel::GetAmountColor(const TransactionRecord& record) const
{
    if (record.amount > 0) {
        return QColor(colors::SUCCESS);
    } else if (record.amount < 0) {
        return QColor(colors::COLOR_ERROR);
    }
    return QColor();
}

int TransactionTableModel::FindTransaction(const QString& txid) const
{
    for (int i = 0; i < records_.size(); ++i) {
        if (records_[i].txid == txid) {
            return i;
        }
    }
    return -1;
}

} // namespace gui
