// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_PAGES_HISTORYPAGE_H
#define INTCOIN_QT_PAGES_HISTORYPAGE_H

#include <QWidget>

class QLabel;
class QPushButton;
class QTableView;

namespace gui {

class INodeInterface;
class TransactionFilterWidget;
class TransactionTableModel;

/**
 * Transaction history page.
 *
 * Displays a filterable table of wallet transactions with
 * export capability and transaction details on double-click.
 */
class HistoryPage : public QWidget
{
    Q_OBJECT

public:
    explicit HistoryPage(INodeInterface* nodeInterface, QWidget* parent = nullptr);
    ~HistoryPage() override = default;

    /** Refresh transaction list */
    void refresh();

Q_SIGNALS:
    /** Emitted when a transaction is abandoned */
    void transactionAbandoned(const QString& txid);

    /** Emitted when a transaction fee is bumped */
    void transactionFeeBumped(const QString& originalTxid, const QString& newTxid);

private Q_SLOTS:
    void onFiltersChanged();
    void onTransactionDoubleClicked(const QModelIndex& index);
    void onContextMenu(const QPoint& pos);
    void onExportClicked();

private:
    void setupUI();
    void updateCountLabel();
    void showTransactionDetails(int row);
    void copyTxid(int row);
    void abandonTransaction(int row);
    void bumpTransactionFee(int row);

    INodeInterface* m_nodeInterface{nullptr};

    // UI elements
    TransactionFilterWidget* m_filterWidget{nullptr};
    QTableView* m_tableView{nullptr};
    TransactionTableModel* m_model{nullptr};
    QLabel* m_countLabel{nullptr};
    QPushButton* m_exportBtn{nullptr};
    QPushButton* m_refreshBtn{nullptr};
};

} // namespace gui

#endif // INTCOIN_QT_PAGES_HISTORYPAGE_H
