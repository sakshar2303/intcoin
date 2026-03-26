// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/addresstablemodel.h>

#include <QFont>
#include <QIcon>

namespace gui {

// Static type string constants
const QString AddressTableModel::Receive = QStringLiteral("R");
const QString AddressTableModel::Send = QStringLiteral("S");

AddressTableModel::AddressTableModel(QObject* parent)
    : QAbstractTableModel(parent)
{
}

int AddressTableModel::rowCount(const QModelIndex& parent) const
{
    if (parent.isValid()) {
        return 0;
    }
    return static_cast<int>(entries_.size());
}

int AddressTableModel::columnCount(const QModelIndex& parent) const
{
    if (parent.isValid()) {
        return 0;
    }
    return ColumnCount;
}

QVariant AddressTableModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.row() >= entries_.size()) {
        return QVariant();
    }

    const AddressEntry& entry = entries_.at(index.row());

    switch (role) {
    case Qt::DisplayRole:
    case Qt::EditRole:
        switch (index.column()) {
        case Label:
            return entry.label;
        case Address:
            return entry.address;
        case Type:
            return entry.isReceiving ? tr("Receiving") : tr("Sending");
        }
        break;

    case Qt::FontRole:
        if (index.column() == Address) {
            QFont font;
            font.setFamily("monospace");
            return font;
        }
        break;

    case Qt::ToolTipRole:
        switch (index.column()) {
        case Label:
            return tr("Label for this address");
        case Address:
            return entry.address;
        case Type:
            return entry.isReceiving
                ? tr("Your address for receiving payments")
                : tr("Address for sending payments");
        }
        break;

    case TypeRole:
        return entry.isReceiving
            ? static_cast<int>(AddressType::Receiving)
            : static_cast<int>(AddressType::Sending);

    case AddressRole:
        return entry.address;

    case LabelRole:
        return entry.label;
    }

    return QVariant();
}

bool AddressTableModel::setData(const QModelIndex& index, const QVariant& value, int role)
{
    if (!index.isValid() || role != Qt::EditRole) {
        return false;
    }

    if (index.column() == Label) {
        QString newLabel = value.toString();
        QString oldLabel = entries_[index.row()].label;

        if (newLabel != oldLabel) {
            entries_[index.row()].label = newLabel;
            Q_EMIT dataChanged(index, index);
            Q_EMIT labelChanged(entries_[index.row()].address, oldLabel, newLabel);
            return true;
        }
    }

    return false;
}

QVariant AddressTableModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
        return QVariant();
    }

    switch (section) {
    case Label:
        return tr("Label");
    case Address:
        return tr("Address");
    case Type:
        return tr("Type");
    }

    return QVariant();
}

Qt::ItemFlags AddressTableModel::flags(const QModelIndex& index) const
{
    if (!index.isValid()) {
        return Qt::NoItemFlags;
    }

    Qt::ItemFlags flags = Qt::ItemIsSelectable | Qt::ItemIsEnabled;

    // Only label is editable
    if (index.column() == Label) {
        flags |= Qt::ItemIsEditable;
    }

    return flags;
}

bool AddressTableModel::AddAddress(const QString& label, const QString& address, AddressType type)
{
    // Check if address already exists
    if (ContainsAddress(address)) {
        return false;
    }

    int row = static_cast<int>(entries_.size());
    beginInsertRows(QModelIndex(), row, row);

    AddressEntry entry;
    entry.label = label;
    entry.address = address;
    entry.isReceiving = (type == AddressType::Receiving);
    entries_.append(entry);

    endInsertRows();

    Q_EMIT addressAdded(address);
    return true;
}

QString AddressTableModel::addRow(const QString& type, const QString& label, const QString& address)
{
    lastEditStatus_ = OK;

    AddressType addrType = (type == Receive) ? AddressType::Receiving : AddressType::Sending;

    // For receiving addresses with empty address, generate new one
    QString newAddress = address;
    if (addrType == AddressType::Receiving && newAddress.isEmpty()) {
        // In a real implementation, this would call wallet to generate new address
        // For now, return empty to indicate key generation would be needed
        lastEditStatus_ = KEY_GENERATION_FAILURE;
        return QString();
    }

    // Validate address (basic check - non-empty)
    if (newAddress.isEmpty()) {
        lastEditStatus_ = INVALID_ADDRESS;
        return QString();
    }

    // Check for duplicate
    if (ContainsAddress(newAddress)) {
        lastEditStatus_ = DUPLICATE_ADDRESS;
        return QString();
    }

    // Add the address
    if (!AddAddress(label, newAddress, addrType)) {
        lastEditStatus_ = DUPLICATE_ADDRESS;
        return QString();
    }

    return newAddress;
}

bool AddressTableModel::RemoveAddress(const QString& address)
{
    int row = FindAddress(address);
    if (row < 0) {
        return false;
    }

    beginRemoveRows(QModelIndex(), row, row);
    entries_.removeAt(row);
    endRemoveRows();

    Q_EMIT addressRemoved(address);
    return true;
}

bool AddressTableModel::EditLabel(const QString& address, const QString& label)
{
    int row = FindAddress(address);
    if (row < 0) {
        return false;
    }

    QString oldLabel = entries_[row].label;
    if (label != oldLabel) {
        entries_[row].label = label;
        QModelIndex idx = index(row, Label);
        Q_EMIT dataChanged(idx, idx);
        Q_EMIT labelChanged(address, oldLabel, label);
    }

    return true;
}

QString AddressTableModel::GetLabel(const QString& address) const
{
    int row = FindAddress(address);
    if (row >= 0) {
        return entries_[row].label;
    }
    return QString();
}

QString AddressTableModel::GetAddress(int row) const
{
    if (row >= 0 && row < entries_.size()) {
        return entries_[row].address;
    }
    return QString();
}

QString AddressTableModel::GetLabel(int row) const
{
    if (row >= 0 && row < entries_.size()) {
        return entries_[row].label;
    }
    return QString();
}

bool AddressTableModel::ContainsAddress(const QString& address) const
{
    return FindAddress(address) >= 0;
}

int AddressTableModel::ReceivingAddressCount() const
{
    int count = 0;
    for (const auto& entry : entries_) {
        if (entry.isReceiving) {
            ++count;
        }
    }
    return count;
}

int AddressTableModel::SendingAddressCount() const
{
    int count = 0;
    for (const auto& entry : entries_) {
        if (!entry.isReceiving) {
            ++count;
        }
    }
    return count;
}

QString AddressTableModel::GetFirstReceivingAddress() const
{
    // Return the first (most recently added) receiving address
    for (const auto& entry : entries_) {
        if (entry.isReceiving) {
            return entry.address;
        }
    }
    return QString();
}

void AddressTableModel::Refresh()
{
    beginResetModel();
    // In a real implementation, this would reload from wallet
    endResetModel();
}

int AddressTableModel::FindAddress(const QString& address) const
{
    QString searchAddr = address.toLower();
    for (int i = 0; i < entries_.size(); ++i) {
        if (entries_[i].address.toLower() == searchAddr) {
            return i;
        }
    }
    return -1;
}

} // namespace gui
