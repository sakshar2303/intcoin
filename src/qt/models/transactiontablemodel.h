// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_MODELS_TRANSACTIONTABLEMODEL_H
#define INTCOIN_QT_MODELS_TRANSACTIONTABLEMODEL_H

#include <consensus/amount.h>
#include <primitives/uint256.h>

#include <QAbstractTableModel>
#include <QDateTime>
#include <QString>

#include <vector>

namespace gui { class INodeInterface; }

namespace gui {

/**
 * Transaction record for display in the table.
 */
struct TransactionRecord {
    uint256 txid;
    QDateTime dateTime;
    QString type;           // "send", "receive", "generate", "immature"
    QString address;
    QString label;
    CAmount amount{0};      // Net amount (positive = received)
    CAmount fee{0};
    int confirmations{0};
    bool abandoned{false};
    bool bip125_replaceable{false};  // Signals Replace-By-Fee (BIP125)

    /** Get status icon name based on confirmation/type */
    QString getStatusIcon() const;

    /** Get formatted amount with +/- */
    QString getFormattedAmount() const;

    /** Get amount color based on type */
    QString getAmountColor() const;
};

/**
 * Column indices for the transaction table.
 */
enum class TransactionColumn {
    Status = 0,
    Date,
    Type,
    Address,
    Amount,
    COUNT
};

/**
 * Qt table model for wallet transactions.
 *
 * Provides data for QTableView display with sorting and filtering support.
 */
class TransactionTableModel : public QAbstractTableModel
{
    Q_OBJECT

public:
    explicit TransactionTableModel(INodeInterface* nodeInterface, QObject* parent = nullptr);
    ~TransactionTableModel() override = default;

    // QAbstractTableModel interface
    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    int columnCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation,
                       int role = Qt::DisplayRole) const override;
    Qt::ItemFlags flags(const QModelIndex& index) const override;

    /** Refresh transactions from wallet */
    void refresh();

    /** Get transaction ID at row */
    uint256 getTxidAtRow(int row) const;

    /** Get full transaction record at row */
    const TransactionRecord* getRecordAtRow(int row) const;

    /** Abandon transaction at row (returns false if not allowed) */
    bool abandonTransaction(int row);

    /** Set date range filter (both inclusive, default = no filter) */
    void setDateFilter(const QDateTime& from, const QDateTime& to);

    /** Set transaction type filter (empty = all types) */
    void setTypeFilter(const QStringList& types);

    /** Set minimum amount filter (0 = no filter) */
    void setMinAmount(CAmount amount);

    /** Set address/label search filter (empty = no filter) */
    void setSearchFilter(const QString& text);

    /** Apply all filters at once (more efficient than setting individually) */
    void applyAllFilters(const QDateTime& dateFrom, const QDateTime& dateTo,
                         const QStringList& types, CAmount minAmount,
                         const QString& search);

    /** Clear all filters */
    void clearFilters();

Q_SIGNALS:
    /** Emitted when transaction list changes */
    void transactionsUpdated();

private:
    void loadTransactions();
    void applyFilters();
    bool matchesFilters(const TransactionRecord& record) const;

    INodeInterface* m_nodeInterface{nullptr};

    // All transactions from wallet
    std::vector<TransactionRecord> m_allRecords;

    // Filtered transactions for display
    std::vector<const TransactionRecord*> m_filteredRecords;

    // Filter state
    QDateTime m_filterDateFrom;
    QDateTime m_filterDateTo;
    QStringList m_filterTypes;
    CAmount m_filterMinAmount{0};
    QString m_filterSearch;
};

} // namespace gui

#endif // INTCOIN_QT_MODELS_TRANSACTIONTABLEMODEL_H
