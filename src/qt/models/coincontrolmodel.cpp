// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/models/coincontrolmodel.h>
#include <qt/intcoinamount.h>

#include <qt/nodeinterface.h>
#include <wallet/walletmanager.h>
#include <util/logging.h>

#include <QDateTime>
#include <QFont>

namespace gui {

CoinControlModel::CoinControlModel(INodeInterface* nodeInterface, QObject* parent)
    : QAbstractItemModel(parent)
    , m_nodeInterface(nodeInterface)
{
    loadUTXOs();
}

QModelIndex CoinControlModel::index(int row, int column, const QModelIndex& parent) const
{
    if (!hasIndex(row, column, parent)) {
        return QModelIndex();
    }

    if (m_treeMode) {
        if (!parent.isValid()) {
            // Top-level: address groups
            if (row < m_groups.size()) {
                return createIndex(row, column, quintptr(-1));  // -1 indicates group
            }
        } else {
            // Child: UTXOs within group
            int groupIdx = parent.row();
            if (groupIdx < m_groups.size() && row < m_groups[groupIdx].utxoIndices.size()) {
                return createIndex(row, column, quintptr(groupIdx));
            }
        }
    } else {
        // Flat mode
        if (row < m_entries.size()) {
            return createIndex(row, column, quintptr(-2));  // -2 indicates flat entry
        }
    }

    return QModelIndex();
}

QModelIndex CoinControlModel::parent(const QModelIndex& index) const
{
    if (!index.isValid()) {
        return QModelIndex();
    }

    quintptr id = index.internalId();

    if (m_treeMode && id != quintptr(-1) && id != quintptr(-2)) {
        // This is a child, parent is the group
        return createIndex(static_cast<int>(id), 0, quintptr(-1));
    }

    return QModelIndex();
}

int CoinControlModel::rowCount(const QModelIndex& parent) const
{
    if (m_treeMode) {
        if (!parent.isValid()) {
            return m_groups.size();
        }
        if (parent.internalId() == quintptr(-1)) {
            int groupIdx = parent.row();
            if (groupIdx < m_groups.size()) {
                return m_groups[groupIdx].utxoIndices.size();
            }
        }
        return 0;
    } else {
        if (!parent.isValid()) {
            return m_entries.size();
        }
        return 0;
    }
}

int CoinControlModel::columnCount(const QModelIndex& parent) const
{
    Q_UNUSED(parent);
    return 7;
}

QVariant CoinControlModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid()) {
        return QVariant();
    }

    bool isGroup = m_treeMode && index.internalId() == quintptr(-1);
    bool isChild = m_treeMode && index.internalId() != quintptr(-1) && index.internalId() != quintptr(-2);

    if (isGroup) {
        // Address group row
        int groupIdx = index.row();
        if (groupIdx >= m_groups.size()) return QVariant();
        const AddressGroup& group = m_groups[groupIdx];

        if (role == Qt::DisplayRole) {
            switch (index.column()) {
                case Amount:
                    return INTcoinAmount::Format(group.totalAmount);
                case Label:
                    return group.label;
                case Address:
                    return group.address;
                case Confirmations:
                    return QString("(%1)").arg(group.utxoIndices.size());
                default:
                    return QVariant();
            }
        }
        if (role == Qt::CheckStateRole && index.column() == Checkbox) {
            return group.allSelected ? Qt::Checked : Qt::Unchecked;
        }
        if (role == Qt::FontRole) {
            QFont font;
            font.setBold(true);
            return font;
        }
        return QVariant();
    }

    // Get the entry
    const CoinControlEntry* entry = nullptr;
    if (isChild) {
        int groupIdx = static_cast<int>(index.internalId());
        int childIdx = index.row();
        if (groupIdx < m_groups.size() && childIdx < m_groups[groupIdx].utxoIndices.size()) {
            int entryIdx = m_groups[groupIdx].utxoIndices[childIdx];
            if (entryIdx < m_entries.size()) {
                entry = &m_entries[entryIdx];
            }
        }
    } else {
        // Flat mode
        if (index.row() < m_entries.size()) {
            entry = &m_entries[index.row()];
        }
    }

    if (!entry) return QVariant();

    if (role == Qt::DisplayRole) {
        switch (index.column()) {
            case Amount:
                return INTcoinAmount::Format(entry->amount);
            case Label:
                return entry->label;
            case Address:
                return entry->address;
            case Date:
                return QDateTime::fromSecsSinceEpoch(entry->timestamp).toString("yyyy-MM-dd hh:mm");
            case Confirmations:
                return entry->confirmations;
            case Locked:
                return entry->locked ? tr("Locked") : QString();
            default:
                return QVariant();
        }
    }

    if (role == Qt::CheckStateRole && index.column() == Checkbox) {
        return entry->selected ? Qt::Checked : Qt::Unchecked;
    }

    if (role == Qt::ToolTipRole) {
        return QString("%1:%2\n%3 INT")
            .arg(entry->txid)
            .arg(entry->vout)
            .arg(INTcoinAmount::Format(entry->amount));
    }

    if (role == OutpointRole) {
        return QVariant::fromValue(QString("%1:%2").arg(entry->txid).arg(entry->vout));
    }

    if (role == AmountRole) {
        return QVariant::fromValue(entry->amount);
    }

    if (role == AddressRole) {
        return entry->address;
    }

    return QVariant();
}

QVariant CoinControlModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
        return QVariant();
    }

    switch (section) {
        case Checkbox: return QString();
        case Amount: return tr("Amount");
        case Label: return tr("Label");
        case Address: return tr("Address");
        case Date: return tr("Date");
        case Confirmations: return tr("Confirmations");
        case Locked: return tr("Locked");
    }
    return QVariant();
}

Qt::ItemFlags CoinControlModel::flags(const QModelIndex& index) const
{
    if (!index.isValid()) {
        return Qt::NoItemFlags;
    }

    Qt::ItemFlags flags = Qt::ItemIsEnabled | Qt::ItemIsSelectable;

    if (index.column() == Checkbox) {
        flags |= Qt::ItemIsUserCheckable;
    }

    return flags;
}

bool CoinControlModel::setData(const QModelIndex& index, const QVariant& value, int role)
{
    if (!index.isValid() || role != Qt::CheckStateRole || index.column() != Checkbox) {
        return false;
    }

    bool checked = (value.toInt() == Qt::Checked);
    bool isGroup = m_treeMode && index.internalId() == quintptr(-1);

    if (isGroup) {
        int groupIdx = index.row();
        if (groupIdx >= m_groups.size()) return false;

        // Toggle all entries in group
        for (int entryIdx : m_groups[groupIdx].utxoIndices) {
            if (entryIdx < m_entries.size() && !m_entries[entryIdx].locked) {
                m_entries[entryIdx].selected = checked;
            }
        }
        m_groups[groupIdx].allSelected = checked;

        Q_EMIT dataChanged(index, index, {Qt::CheckStateRole});
        Q_EMIT selectionChanged();
        return true;
    }

    // Single entry
    int entryIdx = -1;
    if (m_treeMode) {
        int groupIdx = static_cast<int>(index.internalId());
        int childIdx = index.row();
        if (groupIdx < m_groups.size() && childIdx < m_groups[groupIdx].utxoIndices.size()) {
            entryIdx = m_groups[groupIdx].utxoIndices[childIdx];
        }
    } else {
        entryIdx = index.row();
    }

    if (entryIdx < 0 || entryIdx >= m_entries.size()) return false;
    if (m_entries[entryIdx].locked) return false;  // Can't select locked

    m_entries[entryIdx].selected = checked;

    // Update group state
    if (m_treeMode) {
        int groupIdx = static_cast<int>(index.internalId());
        updateGroupSelection(groupIdx);
    }

    Q_EMIT dataChanged(index, index, {Qt::CheckStateRole});
    Q_EMIT selectionChanged();
    return true;
}

void CoinControlModel::refresh()
{
    beginResetModel();
    loadUTXOs();
    endResetModel();
}

void CoinControlModel::selectAll()
{
    for (auto& entry : m_entries) {
        if (!entry.locked) {
            entry.selected = true;
        }
    }
    for (auto& group : m_groups) {
        group.allSelected = true;
    }
    Q_EMIT dataChanged(index(0, 0), index(rowCount() - 1, columnCount() - 1));
    Q_EMIT selectionChanged();
}

void CoinControlModel::selectNone()
{
    for (auto& entry : m_entries) {
        entry.selected = false;
    }
    for (auto& group : m_groups) {
        group.allSelected = false;
    }
    Q_EMIT dataChanged(index(0, 0), index(rowCount() - 1, columnCount() - 1));
    Q_EMIT selectionChanged();
}

void CoinControlModel::toggleLock(const QModelIndex& index)
{
    if (!index.isValid()) return;

    int entryIdx = -1;
    if (m_treeMode && index.internalId() != quintptr(-1)) {
        int groupIdx = static_cast<int>(index.internalId());
        int childIdx = index.row();
        if (groupIdx < m_groups.size() && childIdx < m_groups[groupIdx].utxoIndices.size()) {
            entryIdx = m_groups[groupIdx].utxoIndices[childIdx];
        }
    } else if (!m_treeMode) {
        entryIdx = index.row();
    }

    if (entryIdx < 0 || entryIdx >= m_entries.size()) return;

    CoinControlEntry& entry = m_entries[entryIdx];

    // Parse txid to create COutPoint
    uint256 txid;
    txid.SetHex(entry.txid.toStdString());
    COutPoint outpoint(txid, entry.vout);

    // Toggle lock state via WalletManager
    auto* walletMgr = m_nodeInterface ? m_nodeInterface->GetWalletManager() : nullptr;
    if (walletMgr) {
        if (entry.locked) {
            walletMgr->UnlockCoin(outpoint);
            entry.locked = false;
            LOG_INFO(logging::Category::WALLET, "UTXO unlocked: " + entry.txid.toStdString() + ":" + std::to_string(entry.vout));
        } else {
            walletMgr->LockCoin(outpoint);
            entry.locked = true;
            LOG_INFO(logging::Category::WALLET, "UTXO locked: " + entry.txid.toStdString() + ":" + std::to_string(entry.vout));
        }
    } else {
        // Fallback to session-only locking
        entry.locked = !entry.locked;
        LOG_INFO(logging::Category::WALLET, "UTXO lock toggled (session only): " + entry.txid.toStdString() + ":" + std::to_string(entry.vout));
    }

    Q_EMIT dataChanged(index, index);
}

void CoinControlModel::lockSelected()
{
    auto* walletMgr = m_nodeInterface ? m_nodeInterface->GetWalletManager() : nullptr;

    for (auto& entry : m_entries) {
        if (entry.selected && !entry.locked) {
            // Parse txid to create COutPoint
            uint256 txid;
            txid.SetHex(entry.txid.toStdString());
            COutPoint outpoint(txid, entry.vout);

            if (walletMgr) {
                walletMgr->LockCoin(outpoint);
            }
            entry.locked = true;
            entry.selected = false;
        }
    }
    buildTree();
    Q_EMIT dataChanged(index(0, 0), index(rowCount() - 1, columnCount() - 1));
    Q_EMIT selectionChanged();
}

void CoinControlModel::unlockSelected()
{
    auto* walletMgr = m_nodeInterface ? m_nodeInterface->GetWalletManager() : nullptr;

    for (auto& entry : m_entries) {
        if (entry.locked) {
            // Parse txid to create COutPoint
            uint256 txid;
            txid.SetHex(entry.txid.toStdString());
            COutPoint outpoint(txid, entry.vout);

            if (walletMgr) {
                walletMgr->UnlockCoin(outpoint);
            }
            entry.locked = false;
        }
    }
    buildTree();
    Q_EMIT dataChanged(index(0, 0), index(rowCount() - 1, columnCount() - 1));
}

QSet<COutPoint> CoinControlModel::selectedCoins() const
{
    QSet<COutPoint> result;
    for (const auto& entry : m_entries) {
        if (entry.selected) {
            result.insert(entry.outpoint());
        }
    }
    return result;
}

CAmount CoinControlModel::selectedAmount() const
{
    CAmount total = 0;
    for (const auto& entry : m_entries) {
        if (entry.selected) {
            total += entry.amount;
        }
    }
    return total;
}

int CoinControlModel::selectedCount() const
{
    int count = 0;
    for (const auto& entry : m_entries) {
        if (entry.selected) {
            ++count;
        }
    }
    return count;
}

void CoinControlModel::setTreeMode(bool tree)
{
    if (m_treeMode == tree) return;

    beginResetModel();
    m_treeMode = tree;
    if (tree) {
        buildTree();
    }
    endResetModel();
}

void CoinControlModel::setMinAmount(CAmount minAmount)
{
    if (m_minAmount == minAmount) return;

    beginResetModel();
    m_minAmount = minAmount;
    applyFilters();
    endResetModel();
}

void CoinControlModel::setMinConfirmations(int minConf)
{
    if (m_minConfirmations == minConf) return;

    beginResetModel();
    m_minConfirmations = minConf;
    applyFilters();
    endResetModel();
}

void CoinControlModel::setShowLocked(bool show)
{
    if (m_showLocked == show) return;

    beginResetModel();
    m_showLocked = show;
    applyFilters();
    endResetModel();
}

void CoinControlModel::loadUTXOs()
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

    auto blockchainInfo = m_nodeInterface->GetBlockchainInfo();
    auto utxos = walletMgr->ListUnspent(blockchainInfo.blocks);

    for (const auto& utxo : utxos) {
        CoinControlEntry entry;
        entry.txid = QString::fromStdString(utxo.outpoint.hash.ToString());
        entry.vout = utxo.outpoint.n;
        entry.address = QString::fromStdString(utxo.address);
        entry.label = QString::fromStdString(utxo.label);
        entry.amount = utxo.amount;
        entry.confirmations = utxo.confirmations;
        entry.timestamp = 0;  // Not available in UTXOInfo
        entry.locked = utxo.locked;  // From WalletManager locked coins
        entry.selected = false;

        m_allEntries.append(entry);
    }

    LOG_DEBUG(logging::Category::WALLET, "Loaded " + std::to_string(m_allEntries.size()) + " UTXOs for coin control");
    applyFilters();
}

void CoinControlModel::buildTree()
{
    m_groups.clear();

    QMap<QString, int> addressToGroup;

    for (int i = 0; i < m_entries.size(); ++i) {
        const CoinControlEntry& entry = m_entries[i];

        if (!addressToGroup.contains(entry.address)) {
            AddressGroup group;
            group.address = entry.address;
            group.label = entry.label;
            addressToGroup[entry.address] = m_groups.size();
            m_groups.append(group);
        }

        int groupIdx = addressToGroup[entry.address];
        m_groups[groupIdx].utxoIndices.append(i);
        m_groups[groupIdx].totalAmount += entry.amount;
    }

    // Update group selection states
    for (int i = 0; i < m_groups.size(); ++i) {
        updateGroupSelection(i);
    }
}

void CoinControlModel::applyFilters()
{
    m_entries.clear();

    for (const auto& entry : m_allEntries) {
        // Min amount filter
        if (entry.amount < m_minAmount) continue;

        // Min confirmations filter
        if (entry.confirmations < m_minConfirmations) continue;

        // Locked filter
        if (!m_showLocked && entry.locked) continue;

        m_entries.append(entry);
    }

    if (m_treeMode) {
        buildTree();
    }
}

void CoinControlModel::updateGroupSelection(int groupIdx)
{
    if (groupIdx < 0 || groupIdx >= m_groups.size()) return;

    AddressGroup& group = m_groups[groupIdx];
    bool allSelected = true;
    bool allLocked = true;

    for (int entryIdx : group.utxoIndices) {
        if (entryIdx < m_entries.size()) {
            if (!m_entries[entryIdx].selected) {
                allSelected = false;
            }
            if (!m_entries[entryIdx].locked) {
                allLocked = false;
            }
        }
    }

    group.allSelected = allSelected;
    group.allLocked = allLocked;
}

} // namespace gui
