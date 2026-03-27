// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/models/addresstablemodel.h>
#include <qt/nodeinterface.h>
#include <wallet/walletmanager.h>
#include <util/logging.h>

namespace gui {

AddressTableModel::AddressTableModel(INodeInterface* nodeInterface, QObject* parent)
    : QAbstractTableModel(parent)
    , m_nodeInterface(nodeInterface)
{
    loadAddresses();
}

int AddressTableModel::rowCount(const QModelIndex& parent) const
{
    if (parent.isValid()) return 0;
    return static_cast<int>(m_filteredEntries.size());
}

int AddressTableModel::columnCount(const QModelIndex& parent) const
{
    if (parent.isValid()) return 0;
    return 3; // Label, Address, Type
}

QVariant AddressTableModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.row() >= m_filteredEntries.size()) {
        return QVariant();
    }

    const AddressEntry& entry = m_filteredEntries.at(index.row());

    if (role == Qt::DisplayRole || role == Qt::EditRole) {
        switch (index.column()) {
            case Label:
                return entry.label;
            case Address:
                return entry.address;
            case Type:
                return entry.type == AddressEntry::Type::Receiving ? tr("Receiving") : tr("Sending");
        }
    }

    if (role == Qt::ToolTipRole) {
        return entry.address;
    }

    return QVariant();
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

    Qt::ItemFlags flags = Qt::ItemIsEnabled | Qt::ItemIsSelectable;

    // Only label column is editable
    if (index.column() == Label) {
        flags |= Qt::ItemIsEditable;
    }

    return flags;
}

bool AddressTableModel::setData(const QModelIndex& index, const QVariant& value, int role)
{
    if (!index.isValid() || role != Qt::EditRole || index.column() != Label) {
        return false;
    }

    const QString& address = m_filteredEntries.at(index.row()).address;
    const QString newLabel = value.toString().trimmed();

    if (updateLabel(address, newLabel)) {
        Q_EMIT dataChanged(index, index, {Qt::DisplayRole, Qt::EditRole});
        return true;
    }

    return false;
}

bool AddressTableModel::addAddress(const QString& address, const QString& label, AddressEntry::Type type)
{
    if (!m_nodeInterface || !m_nodeInterface->HasWallet()) return false;

    // Check if address already exists
    for (const auto& entry : m_allEntries) {
        if (entry.address == address) {
            LOG_DEBUG(logging::Category::WALLET, "Address already exists in book: " + address.toStdString());
            return false;
        }
    }

    auto* walletMgr = m_nodeInterface->GetWalletManager();
    if (!walletMgr) return false;

    // Set label in wallet
    if (walletMgr->SetAddressLabel(address.toStdString(), label.toStdString()) != wallet::WalletError::OK) {
        LOG_ERROR(logging::Category::WALLET, "Failed to set address label: " + address.toStdString());
        return false;
    }

    LOG_INFO(logging::Category::WALLET, "Address added to book: " + address.toStdString() + " label='" + label.toStdString() + "'");

    // Add to internal list
    beginResetModel();
    m_allEntries.append({address, label, type});
    applyFilters();
    endResetModel();

    Q_EMIT addressAdded(address);
    return true;
}

bool AddressTableModel::removeAddress(const QString& address)
{
    if (!m_nodeInterface || !m_nodeInterface->HasWallet()) return false;

    int index = -1;
    for (int i = 0; i < m_allEntries.size(); ++i) {
        if (m_allEntries.at(i).address == address) {
            index = i;
            break;
        }
    }

    if (index < 0) return false;

    // Only allow removing sending addresses (not own wallet addresses)
    if (m_allEntries.at(index).type == AddressEntry::Type::Receiving) {
        LOG_DEBUG(logging::Category::WALLET, "Cannot remove receiving address: " + address.toStdString());
        return false;
    }

    auto* walletMgr = m_nodeInterface->GetWalletManager();
    if (walletMgr) {
        walletMgr->SetAddressLabel(address.toStdString(), "");
    }

    LOG_INFO(logging::Category::WALLET, "Address removed from book: " + address.toStdString());

    beginResetModel();
    m_allEntries.removeAt(index);
    applyFilters();
    endResetModel();

    Q_EMIT addressRemoved(address);
    return true;
}

bool AddressTableModel::updateLabel(const QString& address, const QString& newLabel)
{
    if (!m_nodeInterface || !m_nodeInterface->HasWallet()) return false;

    auto* walletMgr = m_nodeInterface->GetWalletManager();
    if (!walletMgr) return false;

    if (walletMgr->SetAddressLabel(address.toStdString(), newLabel.toStdString()) != wallet::WalletError::OK) {
        return false;
    }

    LOG_INFO(logging::Category::WALLET, "Address label updated: " + address.toStdString() + " -> '" + newLabel.toStdString() + "'");

    // Update internal list
    for (auto& entry : m_allEntries) {
        if (entry.address == address) {
            entry.label = newLabel;
            break;
        }
    }

    applyFilters();
    Q_EMIT labelUpdated(address, newLabel);
    return true;
}

QString AddressTableModel::getLabel(const QString& address) const
{
    for (const auto& entry : m_allEntries) {
        if (entry.address == address) {
            return entry.label;
        }
    }
    return QString();
}

void AddressTableModel::setTypeFilter(AddressType type)
{
    if (m_typeFilter == type) return;

    beginResetModel();
    m_typeFilter = type;
    applyFilters();
    endResetModel();
}

void AddressTableModel::setSearchFilter(const QString& search)
{
    if (m_searchFilter == search) return;

    beginResetModel();
    m_searchFilter = search;
    applyFilters();
    endResetModel();
}

void AddressTableModel::refresh()
{
    beginResetModel();
    loadAddresses();
    endResetModel();
}

QString AddressTableModel::addressAt(int row) const
{
    if (row < 0 || row >= m_filteredEntries.size()) {
        return QString();
    }
    return m_filteredEntries.at(row).address;
}

AddressEntry::Type AddressTableModel::typeAt(int row) const
{
    if (row < 0 || row >= m_filteredEntries.size()) {
        return AddressEntry::Type::Receiving;
    }
    return m_filteredEntries.at(row).type;
}

void AddressTableModel::loadAddresses()
{
    m_allEntries.clear();

    if (!m_nodeInterface || !m_nodeInterface->HasWallet()) {
        applyFilters();
        return;
    }

    auto* walletMgr = m_nodeInterface->GetWalletManager();
    if (!walletMgr) {
        applyFilters();
        return;
    }

    // Load receiving addresses (own wallet addresses)
    auto ownAddresses = walletMgr->ListAddresses("");
    for (const auto& addrInfo : ownAddresses) {
        m_allEntries.append({
            QString::fromStdString(addrInfo.address),
            QString::fromStdString(addrInfo.label),
            AddressEntry::Type::Receiving
        });
    }

    // Load sending addresses (contacts) - these are stored with a special prefix
    auto sendingAddresses = walletMgr->ListAddresses("send:");
    for (const auto& addrInfo : sendingAddresses) {
        // Strip the "send:" prefix from the label if present
        QString label = QString::fromStdString(addrInfo.label);
        if (label.startsWith("send:")) {
            label = label.mid(5);
        }
        m_allEntries.append({
            QString::fromStdString(addrInfo.address),
            label,
            AddressEntry::Type::Sending
        });
    }

    LOG_DEBUG(logging::Category::WALLET, "Loaded " + std::to_string(m_allEntries.size()) + " addresses from wallet");
    applyFilters();
}

void AddressTableModel::applyFilters()
{
    m_filteredEntries.clear();

    for (const auto& entry : m_allEntries) {
        // Type filter
        if (m_typeFilter == AddressType::Receiving && entry.type != AddressEntry::Type::Receiving) {
            continue;
        }
        if (m_typeFilter == AddressType::Sending && entry.type != AddressEntry::Type::Sending) {
            continue;
        }

        // Search filter
        if (!m_searchFilter.isEmpty()) {
            bool matches = entry.address.contains(m_searchFilter, Qt::CaseInsensitive) ||
                           entry.label.contains(m_searchFilter, Qt::CaseInsensitive);
            if (!matches) continue;
        }

        m_filteredEntries.append(entry);
    }
}

} // namespace gui
