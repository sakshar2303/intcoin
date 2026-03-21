// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_TRANSACTIONTABLEMODEL_H
#define INTCOIN_QT_TRANSACTIONTABLEMODEL_H

#include <qt/transactionrecord.h>
#include <qt/unitdisplaytype.h>

#include <QAbstractTableModel>
#include <QList>
#include <QDateTime>

namespace gui {

/**
 * Qt model for transaction history.
 *
 * Displays transaction list with filtering and sorting support.
 */
class TransactionTableModel : public QAbstractTableModel {
    Q_OBJECT

public:
    /**
     * Column indices.
     */
    enum Column {
        Status = 0,
        Watchonly = 1,
        Date = 2,
        Type = 3,
        ToAddress = 4,
        Amount = 5,
        ColumnCount
    };

    /**
     * Roles for custom data access.
     */
    enum Roles {
        TxIdRole = Qt::UserRole,
        TxHashRole,
        DateRole,
        TypeRole,
        AddressRole,
        LabelRole,
        AmountRole,
        ConfirmationsRole,
        StatusRole,
        RawAmountRole,
        FormattedAmountRole,
        TxHexRole,  // Raw transaction hex (fetched on demand via node interface)
        WatchOnlyRole  // Whether transaction involves watch-only address
    };

    explicit TransactionTableModel(QObject* parent = nullptr);
    ~TransactionTableModel() override = default;

    // QAbstractTableModel interface
    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    int columnCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;
    Qt::ItemFlags flags(const QModelIndex& index) const override;

    /**
     * Set the display unit for amounts.
     */
    void SetDisplayUnit(UnitDisplayType unit);

    /**
     * Get the current display unit.
     */
    UnitDisplayType GetDisplayUnit() const { return displayUnit_; }

    /**
     * Add a transaction record.
     */
    void AddTransaction(const TransactionRecord& record);

    /**
     * Update a transaction status.
     */
    void UpdateTransaction(const QString& txid, int confirmations, bool inMainChain);

    /**
     * Remove a transaction.
     */
    void RemoveTransaction(const QString& txid);

    /**
     * Get transaction record by row.
     */
    const TransactionRecord* GetRecord(int row) const;

    /**
     * Get transaction record by txid.
     */
    const TransactionRecord* GetRecord(const QString& txid) const;

    /**
     * Get the most recent transactions.
     *
     * @param limit Maximum number to return
     * @return List of recent transaction records
     */
    QList<TransactionRecord> GetRecentTransactions(int limit) const;

    /**
     * Refresh all transaction data.
     */
    void Refresh();

    /**
     * Clear all transactions.
     */
    void Clear();

    /**
     * Get the total received amount.
     */
    CAmount GetTotalReceived() const;

    /**
     * Get the total sent amount.
     */
    CAmount GetTotalSent() const;

    /**
     * Get the total generated (mined) amount.
     */
    CAmount GetTotalGenerated() const;

Q_SIGNALS:
    /**
     * Emitted when a new transaction is added.
     */
    void transactionAdded(const QString& txid);

    /**
     * Emitted when a transaction status changes.
     */
    void transactionUpdated(const QString& txid);

    /**
     * Emitted when transactions are refreshed.
     */
    void transactionsRefreshed();

private:
    QList<TransactionRecord> records_;
    UnitDisplayType displayUnit_{UnitDisplayType::INT};

    QString FormatTxStatus(const TransactionRecord& record) const;
    QString FormatTxDate(const TransactionRecord& record) const;
    QString FormatTxType(const TransactionRecord& record) const;
    QString FormatTxAddress(const TransactionRecord& record) const;
    QString FormatTxAmount(const TransactionRecord& record) const;

    QColor GetStatusColor(const TransactionRecord& record) const;
    QColor GetAmountColor(const TransactionRecord& record) const;

    int FindTransaction(const QString& txid) const;
};

} // namespace gui

#endif // INTCOIN_QT_TRANSACTIONTABLEMODEL_H
