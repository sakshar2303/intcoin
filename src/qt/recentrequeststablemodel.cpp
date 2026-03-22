// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <qt/recentrequeststablemodel.h>
#include <qt/intcoinamount.h>
#include <qt/walletmodel.h>
#include <qt/unitdisplaytype.h>

#include <QDataStream>
#include <QLocale>
#include <QSettings>

#include <algorithm>

namespace gui {

RecentRequestsTableModel::RecentRequestsTableModel(WalletModel* parent)
    : QAbstractTableModel(parent)
    , m_walletModel(parent)
{
    m_columns << tr("Date")
              << tr("Label")
              << tr("Amount")
              << tr("Message");

    loadFromSettings();
}

RecentRequestsTableModel::~RecentRequestsTableModel()
{
    saveToSettings();
}

int RecentRequestsTableModel::rowCount(const QModelIndex& parent) const
{
    Q_UNUSED(parent);
    return static_cast<int>(m_entries.size());
}

int RecentRequestsTableModel::columnCount(const QModelIndex& parent) const
{
    Q_UNUSED(parent);
    return ColumnCount;
}

QVariant RecentRequestsTableModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.row() >= static_cast<int>(m_entries.size())) {
        return QVariant();
    }

    const RecentRequestEntry& entry = m_entries[index.row()];

    if (role == Qt::DisplayRole || role == Qt::EditRole) {
        switch (index.column()) {
        case Date:
            return QLocale::system().toString(entry.date, QLocale::ShortFormat);
        case Label:
            return entry.label.isEmpty() ? tr("(no label)") : entry.label;
        case Amount:
            if (entry.amount == 0) {
                return tr("(any amount)");
            }
            return gui::INTcoinAmount::FormatWithUnit(entry.amount, gui::UnitDisplayType::INT);
        case Message:
            return entry.message;
        }
    }

    if (role == Qt::TextAlignmentRole) {
        if (index.column() == Amount) {
            return static_cast<int>(Qt::AlignRight | Qt::AlignVCenter);
        }
        return static_cast<int>(Qt::AlignLeft | Qt::AlignVCenter);
    }

    // Custom roles
    switch (role) {
    case IdRole:
        return static_cast<qlonglong>(entry.id);
    case AddressRole:
        return entry.address;
    case LabelRole:
        return entry.label;
    case AmountRole:
        return static_cast<qlonglong>(entry.amount);
    case MessageRole:
        return entry.message;
    case DateRole:
        return entry.date;
    }

    return QVariant();
}

QVariant RecentRequestsTableModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation == Qt::Horizontal && role == Qt::DisplayRole) {
        if (section >= 0 && section < m_columns.size()) {
            return m_columns[section];
        }
    }
    return QVariant();
}

Qt::ItemFlags RecentRequestsTableModel::flags(const QModelIndex& index) const
{
    if (!index.isValid()) return Qt::NoItemFlags;
    return Qt::ItemIsSelectable | Qt::ItemIsEnabled;
}

int RecentRequestsTableModel::addNewRequest(const QString& address, const QString& label,
                                             int64_t amount, const QString& message)
{
    RecentRequestEntry entry;
    entry.id = m_nextId++;
    entry.date = QDateTime::currentDateTime();
    entry.address = address;
    entry.label = label;
    entry.amount = amount;
    entry.message = message;

    int row = static_cast<int>(m_entries.size());
    beginInsertRows(QModelIndex(), row, row);
    m_entries.push_back(entry);
    endInsertRows();

    saveToSettings();

    return row;
}

bool RecentRequestsTableModel::removeRow(int row)
{
    return removeRows(row, 1);
}

bool RecentRequestsTableModel::removeRows(int row, int count, const QModelIndex& parent)
{
    Q_UNUSED(parent);

    if (row < 0 || row + count > static_cast<int>(m_entries.size())) {
        return false;
    }

    beginRemoveRows(QModelIndex(), row, row + count - 1);
    m_entries.erase(m_entries.begin() + row, m_entries.begin() + row + count);
    endRemoveRows();

    saveToSettings();

    return true;
}

const RecentRequestEntry* RecentRequestsTableModel::getEntryAt(int row) const
{
    if (row >= 0 && row < static_cast<int>(m_entries.size())) {
        return &m_entries[row];
    }
    return nullptr;
}

const RecentRequestEntry* RecentRequestsTableModel::getEntryById(int64_t id) const
{
    for (const auto& entry : m_entries) {
        if (entry.id == id) {
            return &entry;
        }
    }
    return nullptr;
}

void RecentRequestsTableModel::clear()
{
    beginResetModel();
    m_entries.clear();
    endResetModel();

    saveToSettings();
}

void RecentRequestsTableModel::sort(int column, Qt::SortOrder order)
{
    beginResetModel();

    auto comparator = [column, order](const RecentRequestEntry& a, const RecentRequestEntry& b) {
        bool less;
        switch (column) {
        case Date:
            less = a.date < b.date;
            break;
        case Label:
            less = a.label.compare(b.label, Qt::CaseInsensitive) < 0;
            break;
        case Amount:
            less = a.amount < b.amount;
            break;
        case Message:
            less = a.message.compare(b.message, Qt::CaseInsensitive) < 0;
            break;
        default:
            less = a.id < b.id;
        }
        return order == Qt::AscendingOrder ? less : !less;
    };

    std::sort(m_entries.begin(), m_entries.end(), comparator);
    endResetModel();
}

void RecentRequestsTableModel::loadFromSettings()
{
    QSettings settings;
    settings.beginGroup("RecentPaymentRequests");

    int count = settings.beginReadArray("requests");
    m_entries.clear();
    m_entries.reserve(count);

    int64_t maxId = 0;
    for (int i = 0; i < count; ++i) {
        settings.setArrayIndex(i);

        RecentRequestEntry entry;
        entry.id = settings.value("id", 0).toLongLong();
        entry.date = settings.value("date").toDateTime();
        entry.address = settings.value("address").toString();
        entry.label = settings.value("label").toString();
        entry.amount = settings.value("amount", 0).toLongLong();
        entry.message = settings.value("message").toString();

        if (entry.id > maxId) {
            maxId = entry.id;
        }

        m_entries.push_back(entry);
    }

    settings.endArray();
    settings.endGroup();

    m_nextId = maxId + 1;
}

void RecentRequestsTableModel::saveToSettings()
{
    QSettings settings;
    settings.beginGroup("RecentPaymentRequests");

    settings.beginWriteArray("requests", static_cast<int>(m_entries.size()));
    for (size_t i = 0; i < m_entries.size(); ++i) {
        settings.setArrayIndex(static_cast<int>(i));
        const RecentRequestEntry& entry = m_entries[i];

        settings.setValue("id", static_cast<qlonglong>(entry.id));
        settings.setValue("date", entry.date);
        settings.setValue("address", entry.address);
        settings.setValue("label", entry.label);
        settings.setValue("amount", static_cast<qlonglong>(entry.amount));
        settings.setValue("message", entry.message);
    }
    settings.endArray();

    settings.endGroup();
}

void RecentRequestsTableModel::updateDisplayUnit()
{
    // Refresh amount column when display unit changes
    Q_EMIT dataChanged(
        index(0, Amount),
        index(rowCount() - 1, Amount),
        {Qt::DisplayRole}
    );
}

} // namespace gui
