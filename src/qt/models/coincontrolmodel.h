// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_MODELS_COINCONTROLMODEL_H
#define INTCOIN_QT_MODELS_COINCONTROLMODEL_H

#include <consensus/amount.h>
#include <primitives/transaction.h>

#include <QAbstractItemModel>
#include <QList>
#include <QSet>
#include <QString>

// Hash function for using COutPoint with QSet/QHash
inline size_t qHash(const COutPoint& outpoint, size_t seed = 0) {
    return qHash(QString::fromStdString(outpoint.hash.ToString()), seed) ^ outpoint.n;
}

namespace gui {
class INodeInterface;
}

namespace gui {

/**
 * UTXO entry for coin control.
 */
struct CoinControlEntry {
    QString txid;
    uint32_t vout{0};
    QString address;
    QString label;
    CAmount amount{0};
    int confirmations{0};
    int64_t timestamp{0};
    bool locked{false};
    bool selected{false};

    COutPoint outpoint() const {
        uint256 hash;
        hash.SetHex(txid.toStdString());
        return COutPoint(hash, vout);
    }
};

/**
 * Tree model for coin control showing UTXOs grouped by address.
 *
 * Structure:
 * - Address (parent nodes)
 *   - UTXO 1
 *   - UTXO 2
 *   - ...
 */
class CoinControlModel : public QAbstractItemModel {
    Q_OBJECT

public:
    enum Column {
        Checkbox = 0,
        Amount = 1,
        Label = 2,
        Address = 3,
        Date = 4,
        Confirmations = 5,
        Locked = 6
    };

    enum Role {
        OutpointRole = Qt::UserRole,
        AmountRole = Qt::UserRole + 1,
        AddressRole = Qt::UserRole + 2
    };

    explicit CoinControlModel(INodeInterface* nodeInterface, QObject* parent = nullptr);
    ~CoinControlModel() override = default;

    // QAbstractItemModel interface
    QModelIndex index(int row, int column, const QModelIndex& parent = QModelIndex()) const override;
    QModelIndex parent(const QModelIndex& index) const override;
    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    int columnCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;
    Qt::ItemFlags flags(const QModelIndex& index) const override;
    bool setData(const QModelIndex& index, const QVariant& value, int role = Qt::EditRole) override;

    // Coin control operations
    void refresh();
    void selectAll();
    void selectNone();
    void toggleLock(const QModelIndex& index);
    void lockSelected();
    void unlockSelected();

    // Selection
    QSet<COutPoint> selectedCoins() const;
    CAmount selectedAmount() const;
    int selectedCount() const;

    // Tree mode
    void setTreeMode(bool tree);
    bool isTreeMode() const { return m_treeMode; }

    // Filtering
    void setMinAmount(CAmount minAmount);
    void setMinConfirmations(int minConf);
    void setShowLocked(bool show);

Q_SIGNALS:
    void selectionChanged();

private:
    struct AddressGroup {
        QString address;
        QString label;
        CAmount totalAmount{0};
        bool allSelected{false};
        bool allLocked{false};
        QList<int> utxoIndices;  // Indices into m_entries
    };

    void loadUTXOs();
    void buildTree();
    void applyFilters();
    void updateGroupSelection(int groupIdx);

    INodeInterface* m_nodeInterface{nullptr};

    // All UTXOs
    QList<CoinControlEntry> m_allEntries;

    // Filtered UTXOs
    QList<CoinControlEntry> m_entries;

    // Address groups for tree mode
    QList<AddressGroup> m_groups;

    // Mode and filters
    bool m_treeMode{true};
    CAmount m_minAmount{0};
    int m_minConfirmations{0};
    bool m_showLocked{true};
};

} // namespace gui

#endif // INTCOIN_QT_MODELS_COINCONTROLMODEL_H
