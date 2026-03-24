// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_TRANSACTIONVIEW_H
#define INTCOIN_QT_TRANSACTIONVIEW_H

#include <QModelIndex>
#include <QWidget>

class QComboBox;
class QDateTimeEdit;
class QFrame;
class QLabel;
class QLineEdit;
class QMenu;
class QModelIndex;
class QTableView;
class WalletModel;

namespace gui {

class TransactionFilterProxy;
class TransactionTableModel;

/**
 * Transaction history view widget.
 * Displays transaction list with filtering, search, and context menu.
 */
class TransactionView : public QWidget
{
    Q_OBJECT

public:
    explicit TransactionView(QWidget* parent = nullptr);
    ~TransactionView() override;

    //! Set the transaction model
    void SetModel(TransactionTableModel* model);

    //! Set the wallet model (for transaction operations like abandon)
    void SetWalletModel(WalletModel* walletModel);

    //! Transaction type filter options
    enum DateRange {
        All,
        Today,
        ThisWeek,
        ThisMonth,
        LastMonth,
        ThisYear,
        DateRange_Custom
    };

    enum ColumnWidth {
        STATUS_COLUMN_WIDTH = 23,
        WATCHONLY_COLUMN_WIDTH = 23,
        DATE_COLUMN_WIDTH = 120,
        TYPE_COLUMN_WIDTH = 120,
        AMOUNT_COLUMN_WIDTH = 130,
        MINIMUM_COLUMN_WIDTH = 23
    };

Q_SIGNALS:
    //! Send coins to this address
    void sendCoinsRequested(const QString& address);

    //! Show transaction details
    void showDetailsRequested(const QString& txid);

    //! Message signal for status bar
    void messageRequested(const QString& title, const QString& message, unsigned int style);

private Q_SLOTS:
    void OnContextMenu(const QPoint& point);
    void OnCopyAddress();
    void OnCopyLabel();
    void OnCopyAmount();
    void OnCopyTxID();
    void OnCopyTxHex();
    void OnShowDetails();
    void OnAbandonTx();
    void OnBumpFee();
    void OnEditLabel();

    void OnTypeChanged(int index);
    void OnDateRangeChanged(int index);
    void OnSearchChanged(const QString& text);
    void OnAmountChanged(const QString& text);
    void OnDateFromChanged(const QDateTime& date);
    void OnDateToChanged(const QDateTime& date);

    void OnExportClicked();
    void OnDoubleClicked(const QModelIndex& index);

    void UpdateWatchOnlyColumn(bool enabled);

private:
    void SetupUI();
    void SetupContextMenu();
    QWidget* CreateDateRangeWidget();
    QModelIndexList GetSelectedRows() const;

    // UI elements
    QTableView* m_transactionView;
    QComboBox* m_typeCombo;
    QComboBox* m_dateRangeCombo;
    QLineEdit* m_searchEdit;
    QLineEdit* m_amountEdit;
    QFrame* m_dateRangeWidget;
    QDateTimeEdit* m_dateFrom;
    QDateTimeEdit* m_dateTo;
    QLabel* m_watchOnlyLabel;

    // Context menu
    QMenu* m_contextMenu;
    QAction* m_copyAddressAction;
    QAction* m_copyLabelAction;
    QAction* m_copyAmountAction;
    QAction* m_copyTxIDAction;
    QAction* m_copyTxHexAction;
    QAction* m_showDetailsAction;
    QAction* m_abandonAction;
    QAction* m_bumpFeeAction;
    QAction* m_editLabelAction;

    // Models
    TransactionTableModel* m_model;
    TransactionFilterProxy* m_filterProxy;
    WalletModel* m_walletModel{nullptr};
};

} // namespace gui

#endif // INTCOIN_QT_TRANSACTIONVIEW_H
