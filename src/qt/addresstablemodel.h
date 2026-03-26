// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_ADDRESSTABLEMODEL_H
#define INTCOIN_QT_ADDRESSTABLEMODEL_H

#include <QAbstractTableModel>
#include <QString>
#include <QList>

#include <memory>

namespace gui {

/**
 * Address entry data.
 */
struct AddressEntry {
    QString label;
    QString address;
    bool isReceiving{true};  // true = receiving, false = sending (contact)
    bool isUsed{false};      // true if address has received transactions
};

/**
 * Qt model for the address book.
 *
 * Displays both receiving addresses (own addresses) and
 * sending addresses (contacts/destinations).
 */
class AddressTableModel : public QAbstractTableModel {
    Q_OBJECT

public:
    /**
     * Column indices.
     */
    enum Column {
        Label = 0,
        Address = 1,
        Type = 2,
        ColumnCount
    };

    /**
     * Roles for custom data access.
     */
    enum Roles {
        TypeRole = Qt::UserRole,
        AddressRole,
        LabelRole
    };

    /**
     * Address types.
     */
    enum class AddressType {
        Receiving,
        Sending
    };

    /**
     * Edit status codes (for addRow/setData error reporting).
     */
    enum EditStatus {
        OK = 0,
        NO_CHANGES,
        INVALID_ADDRESS,
        DUPLICATE_ADDRESS,
        WALLET_UNLOCK_FAILURE,
        KEY_GENERATION_FAILURE
    };

    /**
     * Type strings for filtering.
     */
    static const QString Receive;
    static const QString Send;

    explicit AddressTableModel(QObject* parent = nullptr);
    ~AddressTableModel() override = default;

    // QAbstractTableModel interface
    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    int columnCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    bool setData(const QModelIndex& index, const QVariant& value, int role = Qt::EditRole) override;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;
    Qt::ItemFlags flags(const QModelIndex& index) const override;

    /**
     * Add a new address.
     *
     * @param label Address label
     * @param address Address string
     * @param type Address type
     * @return true on success
     */
    bool AddAddress(const QString& label, const QString& address, AddressType type);

    /**
     * Add a new address (Bitcoin Core compatible API).
     *
     * @param type Type string (Receive or Send)
     * @param label Address label
     * @param address Address string (empty for receiving = generate new)
     * @return New address on success, empty string on failure
     */
    QString addRow(const QString& type, const QString& label, const QString& address);

    /**
     * Get the status of the last edit operation.
     */
    EditStatus getEditStatus() const { return lastEditStatus_; }

    /**
     * Remove an address.
     *
     * @param address Address string
     * @return true on success
     */
    bool RemoveAddress(const QString& address);

    /**
     * Edit an address label.
     *
     * @param address Address string
     * @param label New label
     * @return true on success
     */
    bool EditLabel(const QString& address, const QString& label);

    /**
     * Get label for an address.
     *
     * @param address Address string
     * @return Label or empty string
     */
    QString GetLabel(const QString& address) const;

    /**
     * Look up an address by index.
     */
    QString GetAddress(int row) const;

    /**
     * Look up a label by index.
     */
    QString GetLabel(int row) const;

    /**
     * Check if an address exists in the model.
     */
    bool ContainsAddress(const QString& address) const;

    /**
     * Get number of receiving addresses.
     */
    int ReceivingAddressCount() const;

    /**
     * Get number of sending addresses (contacts).
     */
    int SendingAddressCount() const;

    /**
     * Get the first (most recent) receiving address.
     * Returns empty string if no receiving addresses exist.
     */
    QString GetFirstReceivingAddress() const;

    /**
     * Refresh the model data.
     */
    void Refresh();

Q_SIGNALS:
    /**
     * Emitted when an address is added.
     */
    void addressAdded(const QString& address);

    /**
     * Emitted when an address is removed.
     */
    void addressRemoved(const QString& address);

    /**
     * Emitted when a label is changed.
     */
    void labelChanged(const QString& address, const QString& oldLabel, const QString& newLabel);

private:
    QList<AddressEntry> entries_;
    mutable EditStatus lastEditStatus_{OK};

    int FindAddress(const QString& address) const;
};

} // namespace gui

#endif // INTCOIN_QT_ADDRESSTABLEMODEL_H
