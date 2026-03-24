// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <qt/transactionview.h>
#include <qt/transactionfilterproxy.h>
#include <qt/transactiontablemodel.h>
#include <qt/transactionrecord.h>
#include <qt/guiconstants.h>
#include <qt/guiutil.h>
#include <qt/walletmodel.h>

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDateTimeEdit>
#include <QFileDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QTableView>
#include <QTextStream>
#include <QVBoxLayout>

namespace gui {

TransactionView::TransactionView(QWidget* parent)
    : QWidget(parent)
    , m_model(nullptr)
    , m_filterProxy(nullptr)
{
    SetupUI();
    SetupContextMenu();
}

TransactionView::~TransactionView() = default;

void TransactionView::SetupUI()
{
    QVBoxLayout* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(10);

    // Filter controls
    QHBoxLayout* filterLayout = new QHBoxLayout();
    filterLayout->setSpacing(10);

    // Type filter
    m_typeCombo = new QComboBox(this);
    m_typeCombo->addItem(tr("All"), TransactionFilterProxy::ALL_TYPES);
    m_typeCombo->addItem(tr("Received"), TransactionFilterProxy::TYPE_RECEIVE);
    m_typeCombo->addItem(tr("Sent"), TransactionFilterProxy::TYPE_SEND);
    m_typeCombo->addItem(tr("To self"), TransactionFilterProxy::TYPE_SELF);
    m_typeCombo->addItem(tr("Mined"), TransactionFilterProxy::TYPE_GENERATED);
    m_typeCombo->addItem(tr("Other"), TransactionFilterProxy::TYPE_OTHER);
    connect(m_typeCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &TransactionView::OnTypeChanged);
    filterLayout->addWidget(m_typeCombo);

    // Date range filter
    m_dateRangeCombo = new QComboBox(this);
    m_dateRangeCombo->addItem(tr("All"), All);
    m_dateRangeCombo->addItem(tr("Today"), Today);
    m_dateRangeCombo->addItem(tr("This week"), ThisWeek);
    m_dateRangeCombo->addItem(tr("This month"), ThisMonth);
    m_dateRangeCombo->addItem(tr("Last month"), LastMonth);
    m_dateRangeCombo->addItem(tr("This year"), ThisYear);
    m_dateRangeCombo->addItem(tr("Range..."), DateRange_Custom);
    connect(m_dateRangeCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &TransactionView::OnDateRangeChanged);
    filterLayout->addWidget(m_dateRangeCombo);

    // Custom date range widget
    m_dateRangeWidget = qobject_cast<QFrame*>(CreateDateRangeWidget());
    m_dateRangeWidget->setVisible(false);
    filterLayout->addWidget(m_dateRangeWidget);

    filterLayout->addStretch();

    // Search
    QLabel* searchLabel = new QLabel(tr("Search:"), this);
    filterLayout->addWidget(searchLabel);

    m_searchEdit = new QLineEdit(this);
    m_searchEdit->setPlaceholderText(tr("Enter address or label"));
    m_searchEdit->setMaximumWidth(200);
    connect(m_searchEdit, &QLineEdit::textChanged, this, &TransactionView::OnSearchChanged);
    filterLayout->addWidget(m_searchEdit);

    // Minimum amount
    QLabel* amountLabel = new QLabel(tr("Min amount:"), this);
    filterLayout->addWidget(amountLabel);

    m_amountEdit = new QLineEdit(this);
    m_amountEdit->setPlaceholderText("0.00");
    m_amountEdit->setMaximumWidth(100);
    connect(m_amountEdit, &QLineEdit::textChanged, this, &TransactionView::OnAmountChanged);
    filterLayout->addWidget(m_amountEdit);

    // Export button
    QPushButton* exportBtn = new QPushButton(tr("Export"), this);
    connect(exportBtn, &QPushButton::clicked, this, &TransactionView::OnExportClicked);
    filterLayout->addWidget(exportBtn);

    layout->addLayout(filterLayout);

    // Watch-only warning label
    m_watchOnlyLabel = new QLabel(tr("Watch-only:"), this);
    m_watchOnlyLabel->setStyleSheet(QString("color: %1;").arg(colors::WARNING));
    m_watchOnlyLabel->setVisible(false);
    layout->addWidget(m_watchOnlyLabel);

    // Transaction table
    m_transactionView = new QTableView(this);
    m_transactionView->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_transactionView->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_transactionView->setSortingEnabled(true);
    m_transactionView->setShowGrid(false);
    m_transactionView->setAlternatingRowColors(true);
    m_transactionView->verticalHeader()->setVisible(false);
    m_transactionView->horizontalHeader()->setStretchLastSection(true);
    m_transactionView->setContextMenuPolicy(Qt::CustomContextMenu);

    connect(m_transactionView, &QTableView::customContextMenuRequested,
            this, &TransactionView::OnContextMenu);
    connect(m_transactionView, &QTableView::doubleClicked,
            this, &TransactionView::OnDoubleClicked);

    layout->addWidget(m_transactionView);
}

QWidget* TransactionView::CreateDateRangeWidget()
{
    QFrame* frame = new QFrame(this);
    frame->setFrameStyle(QFrame::Panel | QFrame::Raised);

    QHBoxLayout* layout = new QHBoxLayout(frame);
    layout->setContentsMargins(5, 0, 5, 0);
    layout->setSpacing(5);

    layout->addWidget(new QLabel(tr("From:")));
    m_dateFrom = new QDateTimeEdit(this);
    m_dateFrom->setDisplayFormat("yyyy-MM-dd");
    m_dateFrom->setCalendarPopup(true);
    m_dateFrom->setDate(QDate::currentDate().addMonths(-1));
    connect(m_dateFrom, &QDateTimeEdit::dateTimeChanged,
            this, &TransactionView::OnDateFromChanged);
    layout->addWidget(m_dateFrom);

    layout->addWidget(new QLabel(tr("To:")));
    m_dateTo = new QDateTimeEdit(this);
    m_dateTo->setDisplayFormat("yyyy-MM-dd");
    m_dateTo->setCalendarPopup(true);
    m_dateTo->setDate(QDate::currentDate());
    connect(m_dateTo, &QDateTimeEdit::dateTimeChanged,
            this, &TransactionView::OnDateToChanged);
    layout->addWidget(m_dateTo);

    return frame;
}

void TransactionView::SetupContextMenu()
{
    m_contextMenu = new QMenu(this);

    m_copyAddressAction = m_contextMenu->addAction(tr("Copy address"));
    connect(m_copyAddressAction, &QAction::triggered, this, &TransactionView::OnCopyAddress);

    m_copyLabelAction = m_contextMenu->addAction(tr("Copy label"));
    connect(m_copyLabelAction, &QAction::triggered, this, &TransactionView::OnCopyLabel);

    m_copyAmountAction = m_contextMenu->addAction(tr("Copy amount"));
    connect(m_copyAmountAction, &QAction::triggered, this, &TransactionView::OnCopyAmount);

    m_copyTxIDAction = m_contextMenu->addAction(tr("Copy transaction ID"));
    connect(m_copyTxIDAction, &QAction::triggered, this, &TransactionView::OnCopyTxID);

    m_copyTxHexAction = m_contextMenu->addAction(tr("Copy raw transaction"));
    connect(m_copyTxHexAction, &QAction::triggered, this, &TransactionView::OnCopyTxHex);

    m_contextMenu->addSeparator();

    m_showDetailsAction = m_contextMenu->addAction(tr("Show transaction details"));
    connect(m_showDetailsAction, &QAction::triggered, this, &TransactionView::OnShowDetails);

    m_editLabelAction = m_contextMenu->addAction(tr("Edit address label"));
    connect(m_editLabelAction, &QAction::triggered, this, &TransactionView::OnEditLabel);

    m_contextMenu->addSeparator();

    m_abandonAction = m_contextMenu->addAction(tr("Abandon transaction"));
    connect(m_abandonAction, &QAction::triggered, this, &TransactionView::OnAbandonTx);

    m_bumpFeeAction = m_contextMenu->addAction(tr("Increase transaction fee"));
    connect(m_bumpFeeAction, &QAction::triggered, this, &TransactionView::OnBumpFee);
}

void TransactionView::SetModel(TransactionTableModel* model)
{
    m_model = model;

    if (!model) {
        m_transactionView->setModel(nullptr);
        return;
    }

    // Create filter proxy
    m_filterProxy = new TransactionFilterProxy(this);
    m_filterProxy->setSourceModel(model);
    m_filterProxy->setDynamicSortFilter(true);
    m_filterProxy->setSortRole(Qt::EditRole);

    m_transactionView->setModel(m_filterProxy);
    m_transactionView->sortByColumn(TransactionTableModel::Date, Qt::DescendingOrder);

    // Set column widths
    m_transactionView->setColumnWidth(TransactionTableModel::Status, STATUS_COLUMN_WIDTH);
    m_transactionView->setColumnWidth(TransactionTableModel::Watchonly, WATCHONLY_COLUMN_WIDTH);
    m_transactionView->setColumnWidth(TransactionTableModel::Date, DATE_COLUMN_WIDTH);
    m_transactionView->setColumnWidth(TransactionTableModel::Type, TYPE_COLUMN_WIDTH);
    m_transactionView->setColumnWidth(TransactionTableModel::Amount, AMOUNT_COLUMN_WIDTH);

    // Connect model signals
    connect(model, &TransactionTableModel::rowsInserted, this, [this]() {
        m_transactionView->scrollToTop();
    });
}

void TransactionView::SetWalletModel(WalletModel* walletModel)
{
    m_walletModel = walletModel;
}

void TransactionView::OnContextMenu(const QPoint& point)
{
    if (!m_filterProxy) return;

    QModelIndex index = m_transactionView->indexAt(point);
    if (!index.isValid()) {
        return;
    }

    // Get transaction info
    QModelIndex proxyIndex = m_filterProxy->mapToSource(index);
    int type = proxyIndex.data(TransactionTableModel::TypeRole).toInt();
    int confirmations = proxyIndex.data(TransactionTableModel::ConfirmationsRole).toInt();

    // Enable/disable actions based on context
    TransactionRecord::Type txType = static_cast<TransactionRecord::Type>(type);
    bool isSent = (txType == TransactionRecord::Type::SendToAddress ||
                   txType == TransactionRecord::Type::SendToOther);
    m_abandonAction->setEnabled(confirmations == 0 && isSent);

    // Use WalletModel's canBumpFee for accurate fee bump eligibility
    QString txid = index.data(TransactionTableModel::TxHashRole).toString();
    bool canBump = m_walletModel && m_walletModel->canBumpFee(txid);
    m_bumpFeeAction->setEnabled(canBump);

    m_contextMenu->exec(m_transactionView->viewport()->mapToGlobal(point));
}

void TransactionView::OnCopyAddress()
{
    QModelIndexList selection = m_transactionView->selectionModel()->selectedRows();
    if (selection.isEmpty()) return;

    QString address = selection.first().data(TransactionTableModel::AddressRole).toString();
    QApplication::clipboard()->setText(address);
}

void TransactionView::OnCopyLabel()
{
    QModelIndexList selection = m_transactionView->selectionModel()->selectedRows();
    if (selection.isEmpty()) return;

    QString label = selection.first().data(TransactionTableModel::LabelRole).toString();
    QApplication::clipboard()->setText(label);
}

void TransactionView::OnCopyAmount()
{
    QModelIndexList selection = m_transactionView->selectionModel()->selectedRows();
    if (selection.isEmpty()) return;

    QModelIndex idx = selection.first();
    QString amount = idx.sibling(idx.row(), TransactionTableModel::Amount)
                        .data(Qt::DisplayRole).toString();
    QApplication::clipboard()->setText(amount);
}

void TransactionView::OnCopyTxID()
{
    QModelIndexList selection = m_transactionView->selectionModel()->selectedRows();
    if (selection.isEmpty()) return;

    QString txid = selection.first().data(TransactionTableModel::TxHashRole).toString();
    QApplication::clipboard()->setText(txid);
}

void TransactionView::OnCopyTxHex()
{
    QModelIndexList selection = m_transactionView->selectionModel()->selectedRows();
    if (selection.isEmpty()) return;

    QString txid = selection.first().data(TransactionTableModel::TxHashRole).toString();

    if (!m_walletModel || !m_walletModel->node()) {
        Q_EMIT messageRequested(tr("Error"),
            tr("Node not available."), 0);
        return;
    }

    // Get raw transaction from node
    auto result = m_walletModel->node()->GetRawTransaction(txid, false);
    if (!result) {
        Q_EMIT messageRequested(tr("Error"),
            tr("Failed to get raw transaction."), 0);
        return;
    }

    // Get the hex from the response
    QString hex = result->value("hex").toString();
    if (hex.isEmpty()) {
        Q_EMIT messageRequested(tr("Error"),
            tr("Raw transaction data not available."), 0);
        return;
    }

    QApplication::clipboard()->setText(hex);
}

void TransactionView::OnShowDetails()
{
    QModelIndexList selection = m_transactionView->selectionModel()->selectedRows();
    if (selection.isEmpty()) return;

    QString txid = selection.first().data(TransactionTableModel::TxHashRole).toString();
    Q_EMIT showDetailsRequested(txid);
}

void TransactionView::OnAbandonTx()
{
    QModelIndexList selection = m_transactionView->selectionModel()->selectedRows();
    if (selection.isEmpty()) return;

    QString txid = selection.at(0).data(TransactionTableModel::TxHashRole).toString();

    // Confirm with user
    if (QMessageBox::question(this, tr("Abandon Transaction"),
            tr("Are you sure you want to mark this transaction as abandoned?\n\n"
               "This will allow you to reuse the inputs."),
            QMessageBox::Yes | QMessageBox::No) != QMessageBox::Yes) {
        return;
    }

    // Call wallet to abandon transaction
    if (!m_walletModel) {
        Q_EMIT messageRequested(tr("Error"),
            tr("Wallet not available."), 0);
        return;
    }

    QString error;
    WalletModelStatus status = m_walletModel->abandonTransaction(txid, error);

    switch (status) {
    case WalletModelStatus::OK:
        Q_EMIT messageRequested(tr("Transaction Abandoned"),
            tr("Transaction %1 has been marked as abandoned.").arg(txid.left(16) + "..."), 0);
        break;
    case WalletModelStatus::TransactionNotFound:
        Q_EMIT messageRequested(tr("Error"),
            tr("Transaction not found in wallet."), 0);
        break;
    case WalletModelStatus::TransactionConfirmed:
        Q_EMIT messageRequested(tr("Error"),
            tr("Cannot abandon a confirmed transaction."), 0);
        break;
    case WalletModelStatus::TransactionAlreadyAbandoned:
        Q_EMIT messageRequested(tr("Already Abandoned"),
            tr("Transaction was already marked as abandoned."), 0);
        break;
    case WalletModelStatus::TransactionInMempool:
        Q_EMIT messageRequested(tr("Error"),
            tr("Cannot abandon transaction while it is in the mempool. Wait for it to be dropped or confirmed."), 0);
        break;
    default:
        Q_EMIT messageRequested(tr("Error"),
            tr("Failed to abandon transaction: %1").arg(error), 0);
        break;
    }
}

void TransactionView::OnBumpFee()
{
    QModelIndexList selection = m_transactionView->selectionModel()->selectedRows();
    if (selection.isEmpty()) return;

    if (!m_walletModel) {
        Q_EMIT messageRequested(tr("Error"), tr("Wallet not available."), 0);
        return;
    }

    QString txid = selection.at(0).data(TransactionTableModel::TxHashRole).toString();

    // Check if transaction can be bumped using WalletModel
    if (!m_walletModel->canBumpFee(txid)) {
        Q_EMIT messageRequested(tr("Bump Fee"),
            tr("Cannot bump fee of this transaction.\n\n"
               "The transaction must be:\n"
               "- Unconfirmed\n"
               "- A sent transaction (not received)\n"
               "- Wallet must be unlocked"), 0);
        return;
    }

    // Ask for new fee rate
    bool ok;
    double newFeeRate = QInputDialog::getDouble(this, tr("Bump Fee"),
        tr("Enter new fee rate (sat/vB):\n\n"
           "A higher fee rate will make the transaction confirm faster.\n"
           "The default minimum fee rate is 1.0 sat/vB.\n"
           "Enter 0 to use automatic fee estimation."),
        2.0,  // default
        0.0,  // minimum (0 = auto)
        1000.0,  // maximum
        1,  // decimals
        &ok);

    if (!ok) {
        return;  // User cancelled
    }

    // Use WalletModel's bumpFee method
    auto result = m_walletModel->bumpFee(txid, newFeeRate);

    if (!result.success) {
        Q_EMIT messageRequested(tr("Bump Fee Failed"), result.error, 0);
        return;
    }

    // Format fee amounts (convert from base units to INT)
    double origFeeINT = static_cast<double>(result.originalFee) / 10000.0;
    double newFeeINT = static_cast<double>(result.newFee) / 10000.0;

    Q_EMIT messageRequested(tr("Fee Bumped Successfully"),
        tr("Original fee: %1 INT\n"
           "New fee: %2 INT\n\n"
           "New transaction ID:\n%3")
            .arg(origFeeINT, 0, 'f', 4)
            .arg(newFeeINT, 0, 'f', 4)
            .arg(result.newTxid), 0);
}

void TransactionView::OnEditLabel()
{
    QModelIndexList selection = m_transactionView->selectionModel()->selectedRows();
    if (selection.isEmpty()) return;

    QModelIndex index = selection.at(0);
    QString currentLabel = index.data(TransactionTableModel::LabelRole).toString();
    QString address = index.data(TransactionTableModel::AddressRole).toString();

    bool ok;
    QString newLabel = QInputDialog::getText(this, tr("Edit Label"),
        tr("Label for address %1:").arg(address),
        QLineEdit::Normal, currentLabel, &ok);

    if (ok && newLabel != currentLabel) {
        // Persist the label to wallet
        if (m_walletModel && !address.isEmpty()) {
            if (m_walletModel->setAddressLabel(address, newLabel)) {
                // Refresh the transaction list to show updated label
                if (m_model) {
                    m_model->Refresh();
                }
            }
        }
    }
}

void TransactionView::OnTypeChanged(int index)
{
    if (!m_filterProxy) return;

    quint32 type = m_typeCombo->itemData(index).toUInt();
    m_filterProxy->SetTypeFilter(type);
}

void TransactionView::OnDateRangeChanged(int index)
{
    if (!m_filterProxy) return;

    int range = m_dateRangeCombo->itemData(index).toInt();
    QDateTime from, to;
    QDate today = QDate::currentDate();

    switch (range) {
    case All:
        // Clear date filter
        break;
    case Today:
        from = QDateTime(today, QTime(0, 0, 0));
        to = QDateTime(today, QTime(23, 59, 59));
        break;
    case ThisWeek:
        from = QDateTime(today.addDays(-(today.dayOfWeek() - 1)), QTime(0, 0, 0));
        to = QDateTime(today, QTime(23, 59, 59));
        break;
    case ThisMonth:
        from = QDateTime(QDate(today.year(), today.month(), 1), QTime(0, 0, 0));
        to = QDateTime(today, QTime(23, 59, 59));
        break;
    case LastMonth:
        from = QDateTime(QDate(today.year(), today.month(), 1).addMonths(-1), QTime(0, 0, 0));
        to = QDateTime(QDate(today.year(), today.month(), 1).addDays(-1), QTime(23, 59, 59));
        break;
    case ThisYear:
        from = QDateTime(QDate(today.year(), 1, 1), QTime(0, 0, 0));
        to = QDateTime(today, QTime(23, 59, 59));
        break;
    case DateRange_Custom:
        m_dateRangeWidget->setVisible(true);
        from = m_dateFrom->dateTime();
        to = m_dateTo->dateTime();
        break;
    }

    if (range != DateRange_Custom) {
        m_dateRangeWidget->setVisible(false);
    }

    m_filterProxy->SetDateRange(from, to);
}

void TransactionView::OnSearchChanged(const QString& text)
{
    if (m_filterProxy) {
        m_filterProxy->SetSearchString(text);
    }
}

void TransactionView::OnAmountChanged(const QString& text)
{
    if (!m_filterProxy) return;

    bool ok;
    double amount = text.toDouble(&ok);
    if (ok) {
        // Convert to base units (assuming 4 decimal places)
        m_filterProxy->SetMinAmount(static_cast<qint64>(amount * 10000));
    } else {
        m_filterProxy->SetMinAmount(0);
    }
}

void TransactionView::OnDateFromChanged(const QDateTime& date)
{
    if (m_filterProxy) {
        m_filterProxy->SetDateRange(date, m_dateTo->dateTime());
    }
}

void TransactionView::OnDateToChanged(const QDateTime& date)
{
    if (m_filterProxy) {
        m_filterProxy->SetDateRange(m_dateFrom->dateTime(), date);
    }
}

void TransactionView::OnExportClicked()
{
    if (!m_model) return;

    QString filename = QFileDialog::getSaveFileName(this,
        tr("Export Transaction History"),
        QString(),
        tr("CSV (*.csv);;All Files (*)"));

    if (filename.isEmpty()) return;

    // Add .csv if not present
    if (!filename.endsWith(".csv", Qt::CaseInsensitive)) {
        filename += ".csv";
    }

    QFile file(filename);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        Q_EMIT messageRequested(tr("Export Error"),
            tr("Could not open file for writing."), 0);
        return;
    }

    QTextStream out(&file);

    // Check model is available
    if (!m_filterProxy) {
        Q_EMIT messageRequested(tr("Export Error"),
            tr("No transaction data available to export."), 0);
        file.close();
        return;
    }

    // Header
    out << "\"Date\",\"Type\",\"Address\",\"Label\",\"Amount\",\"TxID\"\n";

    // Export filtered rows
    for (int row = 0; row < m_filterProxy->rowCount(); ++row) {
        QModelIndex idx = m_filterProxy->index(row, 0);

        QString date = idx.sibling(row, TransactionTableModel::Date).data(Qt::DisplayRole).toString();
        QString type = idx.sibling(row, TransactionTableModel::Type).data(Qt::DisplayRole).toString();
        QString address = idx.data(TransactionTableModel::AddressRole).toString();
        QString label = idx.data(TransactionTableModel::LabelRole).toString();
        QString amount = idx.sibling(row, TransactionTableModel::Amount).data(Qt::DisplayRole).toString();
        QString txid = idx.data(TransactionTableModel::TxHashRole).toString();

        // Escape quotes in strings
        label.replace("\"", "\"\"");
        address.replace("\"", "\"\"");

        out << "\"" << date << "\","
            << "\"" << type << "\","
            << "\"" << address << "\","
            << "\"" << label << "\","
            << "\"" << amount << "\","
            << "\"" << txid << "\"\n";
    }

    file.close();

    Q_EMIT messageRequested(tr("Export Complete"),
        tr("Transaction history exported to %1").arg(filename), 0);
}

void TransactionView::OnDoubleClicked(const QModelIndex& index)
{
    QString txid = index.data(TransactionTableModel::TxHashRole).toString();
    Q_EMIT showDetailsRequested(txid);
}

void TransactionView::UpdateWatchOnlyColumn(bool enabled)
{
    // Show/hide watch-only column and label
    if (m_transactionView && m_transactionView->model()) {
        m_transactionView->setColumnHidden(TransactionTableModel::Watchonly, !enabled);
    }
    m_watchOnlyLabel->setVisible(enabled);
}

} // namespace gui
