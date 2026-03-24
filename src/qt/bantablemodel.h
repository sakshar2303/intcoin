// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_BANTABLEMODEL_H
#define INTCOIN_QT_BANTABLEMODEL_H

#include <QAbstractTableModel>
#include <QStringList>

#include <memory>
#include <vector>

class ClientModel;

/**
 * Cached ban entry.
 */
struct CachedBanEntry
{
    QString address;
    int64_t banTime{0};      // When ban was created
    int64_t banUntil{0};     // When ban expires
};

/**
 * Qt model for banned peers.
 *
 * Provides a table model interface to the ban list
 * for use in QTableView widgets.
 */
class BanTableModel : public QAbstractTableModel
{
    Q_OBJECT

public:
    /**
     * Column indices.
     */
    enum ColumnIndex {
        Address = 0,
        BanTime,
        BanUntil,
        ColumnCount
    };

    explicit BanTableModel(ClientModel* clientModel, QObject* parent = nullptr);
    ~BanTableModel();

    // QAbstractTableModel interface
    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    int columnCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;
    Qt::ItemFlags flags(const QModelIndex& index) const override;
    QModelIndex index(int row, int column, const QModelIndex& parent = QModelIndex()) const override;

    /**
     * Get ban entry for a specific row.
     */
    const CachedBanEntry* getBanEntry(int row) const;

    /**
     * Check if an address is banned.
     */
    bool isBanned(const QString& address) const;

public Q_SLOTS:
    /**
     * Refresh ban list from node.
     */
    void refresh();

private:
    ClientModel* m_clientModel{nullptr};
    std::vector<CachedBanEntry> m_cachedBans;
    QStringList m_columns;
};

#endif // INTCOIN_QT_BANTABLEMODEL_H
