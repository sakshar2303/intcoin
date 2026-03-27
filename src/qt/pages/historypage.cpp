// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/pages/historypage.h>
#include <qt/models/transactiontablemodel.h>
#include <qt/widgets/transactionfilterwidget.h>
#include <qt/dialogs/transactiondetailsdialog.h>
#include <qt/dialogs/bumpfeedialog.h>
#include <qt/guiconstants.h>
#include <qt/intcoinamount.h>

#include <qt/nodeinterface.h>
#include <util/logging.h>

#include <QApplication>
#include <QClipboard>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QTableView>
#include <QTextStream>
#include <QVBoxLayout>

namespace gui {

HistoryPage::HistoryPage(INodeInterface* nodeInterface, QWidget* parent)
    : QWidget(parent)
    , m_nodeInterface(nodeInterface)
{
    setupUI();
    LOG_DEBUG(logging::Category::WALLET, "HistoryPage initialized");
}

void HistoryPage::setupUI()
{
    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setSpacing(8);
    mainLayout->setContentsMargins(16, 16, 16, 16);

    // Title
    QLabel* titleLabel = new QLabel(tr("<h2>Transaction History</h2>"), this);
    mainLayout->addWidget(titleLabel);

    // Filter widget
    m_filterWidget = new TransactionFilterWidget(this);
    connect(m_filterWidget, &TransactionFilterWidget::filtersChanged,
            this, &HistoryPage::onFiltersChanged);
    mainLayout->addWidget(m_filterWidget);

    // Transaction table
    m_model = new TransactionTableModel(m_nodeInterface, this);
    connect(m_model, &TransactionTableModel::transactionsUpdated, this, [this]() {
        updateCountLabel();
    });

    m_tableView = new QTableView(this);
    m_tableView->setModel(m_model);
    m_tableView->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_tableView->setSelectionMode(QAbstractItemView::SingleSelection);
    m_tableView->setAlternatingRowColors(true);
    m_tableView->setSortingEnabled(true);
    m_tableView->setContextMenuPolicy(Qt::CustomContextMenu);
    m_tableView->verticalHeader()->hide();
    m_tableView->horizontalHeader()->setStretchLastSection(true);

    // Column widths
    m_tableView->setColumnWidth(static_cast<int>(TransactionColumn::Status), 80);
    m_tableView->setColumnWidth(static_cast<int>(TransactionColumn::Date), 140);
    m_tableView->setColumnWidth(static_cast<int>(TransactionColumn::Type), 80);
    m_tableView->setColumnWidth(static_cast<int>(TransactionColumn::Address), 200);

    connect(m_tableView, &QTableView::doubleClicked,
            this, &HistoryPage::onTransactionDoubleClicked);
    connect(m_tableView, &QTableView::customContextMenuRequested,
            this, &HistoryPage::onContextMenu);

    mainLayout->addWidget(m_tableView, 1);

    // Bottom bar
    QHBoxLayout* bottomLayout = new QHBoxLayout();
    bottomLayout->setSpacing(12);

    m_countLabel = new QLabel(this);
    bottomLayout->addWidget(m_countLabel);

    bottomLayout->addStretch();

    m_refreshBtn = new QPushButton(tr("Refresh"), this);
    connect(m_refreshBtn, &QPushButton::clicked, this, &HistoryPage::refresh);
    bottomLayout->addWidget(m_refreshBtn);

    m_exportBtn = new QPushButton(tr("Export..."), this);
    connect(m_exportBtn, &QPushButton::clicked, this, &HistoryPage::onExportClicked);
    bottomLayout->addWidget(m_exportBtn);

    mainLayout->addLayout(bottomLayout);

    // Initial count
    updateCountLabel();
}

void HistoryPage::refresh()
{
    LOG_DEBUG(logging::Category::WALLET, "Refreshing transaction history");
    m_model->refresh();
    onFiltersChanged();  // Reapply filters
}

void HistoryPage::onFiltersChanged()
{
    // Apply all filters at once for efficiency
    m_model->applyAllFilters(
        m_filterWidget->dateFrom(),
        m_filterWidget->dateTo(),
        m_filterWidget->typeFilter(),
        m_filterWidget->minAmount(),
        m_filterWidget->searchText()
    );

    updateCountLabel();
}

void HistoryPage::updateCountLabel()
{
    int count = m_model->rowCount();
    m_countLabel->setText(tr("%1 transactions").arg(count));
}

void HistoryPage::onTransactionDoubleClicked(const QModelIndex& index)
{
    if (!index.isValid()) {
        return;
    }
    showTransactionDetails(index.row());
}

void HistoryPage::onContextMenu(const QPoint& pos)
{
    QModelIndex index = m_tableView->indexAt(pos);
    if (!index.isValid()) {
        return;
    }

    int row = index.row();
    const TransactionRecord* rec = m_model->getRecordAtRow(row);
    if (!rec) {
        return;
    }

    QMenu menu(this);

    QAction* detailsAction = menu.addAction(tr("Show Details"));
    connect(detailsAction, &QAction::triggered, this, [this, row]() {
        showTransactionDetails(row);
    });

    QAction* copyTxidAction = menu.addAction(tr("Copy Transaction ID"));
    connect(copyTxidAction, &QAction::triggered, this, [this, row]() {
        copyTxid(row);
    });

    // Options for unconfirmed transactions
    if (rec->confirmations == 0 && !rec->abandoned) {
        menu.addSeparator();

        // Bump fee option for RBF-enabled transactions
        QAction* bumpFeeAction = menu.addAction(tr("Bump Fee (RBF)"));
        bumpFeeAction->setEnabled(rec->bip125_replaceable);
        if (!rec->bip125_replaceable) {
            bumpFeeAction->setToolTip(tr("Transaction does not signal Replace-By-Fee"));
        }
        connect(bumpFeeAction, &QAction::triggered, this, [this, row]() {
            bumpTransactionFee(row);
        });

        QAction* abandonAction = menu.addAction(tr("Abandon Transaction"));
        abandonAction->setIcon(QIcon());  // Could add warning icon
        connect(abandonAction, &QAction::triggered, this, [this, row]() {
            abandonTransaction(row);
        });
    }

    menu.exec(m_tableView->viewport()->mapToGlobal(pos));
}

void HistoryPage::showTransactionDetails(int row)
{
    uint256 txid = m_model->getTxidAtRow(row);
    if (txid.IsNull()) {
        return;
    }

    LOG_DEBUG(logging::Category::WALLET,
        logging::FormatLogMessage("Opening details for transaction: %s", txid.ToString().c_str()));

    TransactionDetailsDialog dialog(m_nodeInterface, txid, this);
    connect(&dialog, &TransactionDetailsDialog::transactionAbandoned, this, [this](const uint256& id) {
        Q_EMIT transactionAbandoned(QString::fromStdString(id.ToString()));
        refresh();
    });
    dialog.exec();
}

void HistoryPage::copyTxid(int row)
{
    uint256 txid = m_model->getTxidAtRow(row);
    if (!txid.IsNull()) {
        QApplication::clipboard()->setText(QString::fromStdString(txid.ToString()));
        LOG_DEBUG(logging::Category::WALLET, "Copied transaction ID to clipboard");
    }
}

void HistoryPage::abandonTransaction(int row)
{
    const TransactionRecord* rec = m_model->getRecordAtRow(row);
    if (!rec || rec->confirmations > 0 || rec->abandoned) {
        return;
    }

    QMessageBox::StandardButton reply = QMessageBox::question(this,
        tr("Abandon Transaction"),
        tr("Are you sure you want to abandon this transaction?\n\n"
           "Transaction ID: %1\n\n"
           "This will allow you to respend the inputs.")
            .arg(QString::fromStdString(rec->txid.ToString())),
        QMessageBox::Yes | QMessageBox::No);

    if (reply != QMessageBox::Yes) {
        return;
    }

    if (m_model->abandonTransaction(row)) {
        LOG_INFO(logging::Category::WALLET,
            logging::FormatLogMessage("Transaction abandoned: %s", rec->txid.ToString().c_str()));
        Q_EMIT transactionAbandoned(QString::fromStdString(rec->txid.ToString()));
    } else {
        QMessageBox::warning(this, tr("Error"),
            tr("Failed to abandon the transaction."));
    }
}

void HistoryPage::onExportClicked()
{
    QString filename = QFileDialog::getSaveFileName(this,
        tr("Export Transaction History"),
        "transactions.csv",
        tr("CSV Files (*.csv);;All Files (*)"));

    if (filename.isEmpty()) {
        return;
    }

    QFile file(filename);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QMessageBox::warning(this, tr("Export Error"),
            tr("Could not open file for writing:\n%1").arg(filename));
        return;
    }

    QTextStream out(&file);

    // CSV header
    out << "\"Date\",\"Type\",\"Address\",\"Label\",\"Amount\",\"Fee\",\"TxID\",\"Confirmations\"\n";

    // Export filtered records
    int count = m_model->rowCount();
    for (int row = 0; row < count; ++row) {
        const TransactionRecord* rec = m_model->getRecordAtRow(row);
        if (!rec) continue;

        out << "\"" << rec->dateTime.toString("yyyy-MM-dd hh:mm:ss") << "\",";
        out << "\"" << rec->type << "\",";
        out << "\"" << rec->address << "\",";
        out << "\"" << QString(rec->label).replace("\"", "\"\"") << "\",";
        out << INTcoinAmount::Format(rec->amount) << ",";
        out << INTcoinAmount::Format(rec->fee) << ",";
        out << "\"" << QString::fromStdString(rec->txid.ToString()) << "\",";
        out << rec->confirmations << "\n";
    }

    file.close();

    LOG_INFO(logging::Category::WALLET,
        logging::FormatLogMessage("Exported %d transactions to %s", count, filename.toStdString().c_str()));

    QMessageBox::information(this, tr("Export Complete"),
        tr("Successfully exported %1 transactions to:\n%2").arg(count).arg(filename));
}

void HistoryPage::bumpTransactionFee(int row)
{
    const TransactionRecord* rec = m_model->getRecordAtRow(row);
    if (!rec || rec->confirmations > 0 || rec->abandoned || !rec->bip125_replaceable) {
        return;
    }

    LOG_INFO(logging::Category::WALLET,
        logging::FormatLogMessage("Opening bump fee dialog for: %s", rec->txid.ToString().c_str()));

    BumpFeeDialog* dialog = new BumpFeeDialog(m_nodeInterface, rec->txid, this);

    if (!dialog->canBumpFee()) {
        QMessageBox::warning(this, tr("Cannot Bump Fee"),
            tr("This transaction cannot have its fee bumped:\n\n%1")
            .arg(QString::fromStdString(dialog->getCannotBumpReason())));
        delete dialog;
        return;
    }

    connect(dialog, &BumpFeeDialog::feeBumped,
            this, [this](const uint256& originalTxid, const uint256& newTxid) {
        Q_EMIT transactionFeeBumped(QString::fromStdString(originalTxid.ToString()),
                                     QString::fromStdString(newTxid.ToString()));
        refresh();
    });

    dialog->exec();
    delete dialog;
}

} // namespace gui
