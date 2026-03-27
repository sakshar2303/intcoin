// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_MODELS_ADDRESSTABLEMODEL_H
#define INTCOIN_QT_MODELS_ADDRESSTABLEMODEL_H

#include <QAbstractTableModel>
#include <QString>
#include <QList>

namespace gui {
class INodeInterface;
}

namespace gui {

/**
 * Address entry for the address book.
 */
struct AddressEntry {
    QString address;
    QString label;
    enum class Type { Receiving, Sending } type;
};

/**
 * Qt table model for address book management.
 *
 * Supports both receiving addresses (own wallet addresses) and
 * sending addresses (contact addresses for quick send).
 */
class AddressTableModel : public QAbstractTableModel {
    Q_OBJECT

public:
    enum Column {
        Label = 0,
        Address = 1,
        Type = 2
    };

    enum class AddressType {
        All,
        Receiving,
        Sending
    };

    explicit AddressTableModel(INodeInterface* nodeInterface, QObject* parent = nullptr);
    ~AddressTableModel() override = default;

    // QAbstractTableModel interface
    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    int columnCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;
    Qt::ItemFlags flags(const QModelIndex& index) const override;
    bool setData(const QModelIndex& index, const QVariant& value, int role = Qt::EditRole) override;

    // Address management
    bool addAddress(const QString& address, const QString& label, AddressEntry::Type type);
    bool removeAddress(const QString& address);
    bool updateLabel(const QString& address, const QString& newLabel);
    QString getLabel(const QString& address) const;

    // Filter by type
    void setTypeFilter(AddressType type);
    AddressType typeFilter() const { return m_typeFilter; }

    // Search filter
    void setSearchFilter(const QString& search);

    // Refresh from wallet
    void refresh();

    // Get address at index (for selection)
    QString addressAt(int row) const;
    AddressEntry::Type typeAt(int row) const;

Q_SIGNALS:
    void addressAdded(const QString& address);
    void addressRemoved(const QString& address);
    void labelUpdated(const QString& address, const QString& newLabel);

private:
    void loadAddresses();
    void applyFilters();

    INodeInterface* m_nodeInterface{nullptr};

    QList<AddressEntry> m_allEntries;
    QList<AddressEntry> m_filteredEntries;

    AddressType m_typeFilter{AddressType::All};
    QString m_searchFilter;
};

} // namespace gui

#endif // INTCOIN_QT_MODELS_ADDRESSTABLEMODEL_H
