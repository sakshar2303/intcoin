// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/dialogs/exporttransactionsdialog.h>
#include <qt/intcoinamount.h>
#include <qt/nodeinterface.h>

#include <wallet/walletmanager.h>
#include <util/logging.h>

#include <QCheckBox>
#include <QComboBox>
#include <QDateEdit>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QStandardPaths>
#include <QTextStream>
#include <QVBoxLayout>

namespace gui {

ExportTransactionsDialog::ExportTransactionsDialog(INodeInterface* nodeInterface, QWidget* parent)
    : QDialog(parent)
    , m_nodeInterface(nodeInterface)
{
    setWindowTitle(tr("Export Transactions"));
    setMinimumWidth(450);
    setupUI();
}

void ExportTransactionsDialog::setupUI()
{
    QVBoxLayout* mainLayout = new QVBoxLayout(this);

    // Description
    QLabel* descLabel = new QLabel(
        tr("Export transaction history to a CSV file for record-keeping or tax purposes."), this);
    descLabel->setWordWrap(true);
    mainLayout->addWidget(descLabel);

    mainLayout->addSpacing(12);

    // Options group
    QGroupBox* optionsGroup = new QGroupBox(tr("Options"), this);
    QVBoxLayout* optionsLayout = new QVBoxLayout(optionsGroup);

    // Type filter
    QHBoxLayout* typeLayout = new QHBoxLayout();
    typeLayout->addWidget(new QLabel(tr("Transaction Type:"), this));
    m_typeFilter = new QComboBox(this);
    m_typeFilter->addItem(tr("All Transactions"), "all");
    m_typeFilter->addItem(tr("Sent Only"), "sent");
    m_typeFilter->addItem(tr("Received Only"), "received");
    m_typeFilter->addItem(tr("Mined Only"), "mined");
    typeLayout->addWidget(m_typeFilter);
    typeLayout->addStretch();
    optionsLayout->addLayout(typeLayout);

    // Date range
    m_useDateRange = new QCheckBox(tr("Filter by date range"), this);
    connect(m_useDateRange, &QCheckBox::toggled, this, &ExportTransactionsDialog::onDateRangeToggled);
    optionsLayout->addWidget(m_useDateRange);

    QHBoxLayout* dateLayout = new QHBoxLayout();
    dateLayout->addWidget(new QLabel(tr("From:"), this));
    m_startDate = new QDateEdit(this);
    m_startDate->setCalendarPopup(true);
    m_startDate->setDate(QDate::currentDate().addMonths(-1));
    m_startDate->setEnabled(false);
    dateLayout->addWidget(m_startDate);

    dateLayout->addWidget(new QLabel(tr("To:"), this));
    m_endDate = new QDateEdit(this);
    m_endDate->setCalendarPopup(true);
    m_endDate->setDate(QDate::currentDate());
    m_endDate->setEnabled(false);
    dateLayout->addWidget(m_endDate);
    dateLayout->addStretch();
    optionsLayout->addLayout(dateLayout);

    mainLayout->addWidget(optionsGroup);

    mainLayout->addSpacing(12);

    // Path selection
    QLabel* pathLabel = new QLabel(tr("Export to:"), this);
    mainLayout->addWidget(pathLabel);

    QHBoxLayout* pathLayout = new QHBoxLayout();
    m_pathEdit = new QLineEdit(this);
    m_pathEdit->setPlaceholderText(tr("Select export location..."));

    // Default to documents folder
    QString defaultPath = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    QString timestamp = QDateTime::currentDateTime().toString("yyyyMMdd");
    m_pathEdit->setText(QString("%1/intcoin-transactions-%2.csv").arg(defaultPath, timestamp));

    pathLayout->addWidget(m_pathEdit);

    QPushButton* browseBtn = new QPushButton(tr("Browse..."), this);
    connect(browseBtn, &QPushButton::clicked, this, &ExportTransactionsDialog::onBrowse);
    pathLayout->addWidget(browseBtn);

    mainLayout->addLayout(pathLayout);

    mainLayout->addStretch();

    // Buttons
    QDialogButtonBox* buttonBox = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttonBox->button(QDialogButtonBox::Ok)->setText(tr("Export"));
    connect(buttonBox, &QDialogButtonBox::accepted, this, &ExportTransactionsDialog::onExport);
    connect(buttonBox, &QDialogButtonBox::rejected, this, &QDialog::reject);
    mainLayout->addWidget(buttonBox);
}

void ExportTransactionsDialog::onDateRangeToggled(bool checked)
{
    m_startDate->setEnabled(checked);
    m_endDate->setEnabled(checked);
}

void ExportTransactionsDialog::onBrowse()
{
    QString path = QFileDialog::getSaveFileName(this,
        tr("Export Transactions"),
        m_pathEdit->text(),
        tr("CSV Files (*.csv);;All Files (*)"));

    if (!path.isEmpty()) {
        m_pathEdit->setText(path);
    }
}

void ExportTransactionsDialog::onExport()
{
    QString destPath = m_pathEdit->text().trimmed();
    if (destPath.isEmpty()) {
        QMessageBox::warning(this, tr("Error"),
            tr("Please select an export location."));
        return;
    }

    if (!m_nodeInterface || !m_nodeInterface->HasWallet()) {
        QMessageBox::critical(this, tr("Error"),
            tr("No wallet is loaded."));
        return;
    }

    auto* walletMgr = m_nodeInterface->GetWalletManager();
    if (!walletMgr) {
        QMessageBox::critical(this, tr("Error"),
            tr("Wallet manager not available."));
        return;
    }

    try {
        QFile file(destPath);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
            QMessageBox::critical(this, tr("Error"),
                tr("Could not open file for writing."));
            return;
        }

        QTextStream out(&file);

        // CSV header
        out << "Date,Type,Label,Address,Amount (INT),Fee (INT),Confirmations,TxID\n";

        // Get transactions
        auto transactions = walletMgr->ListTransactions(0, 10000);  // Get up to 10000

        QString typeFilter = m_typeFilter->currentData().toString();
        int64_t startTime = 0, endTime = INT64_MAX;
        if (m_useDateRange->isChecked()) {
            startTime = m_startDate->dateTime().toSecsSinceEpoch();
            endTime = m_endDate->dateTime().addDays(1).toSecsSinceEpoch() - 1;
        }

        int exportedCount = 0;

        for (const auto& tx : transactions) {
            // Date filter
            if (tx.time < startTime || tx.time > endTime) {
                continue;
            }

            // Type filter
            QString typeStr;
            switch (tx.type) {
                case wallet::TransactionInfo::Type::Send:
                    if (typeFilter != "all" && typeFilter != "sent") continue;
                    typeStr = "Sent";
                    break;
                case wallet::TransactionInfo::Type::Receive:
                    if (typeFilter != "all" && typeFilter != "received") continue;
                    typeStr = "Received";
                    break;
                case wallet::TransactionInfo::Type::Mined:
                    if (typeFilter != "all" && typeFilter != "mined") continue;
                    typeStr = "Mined";
                    break;
                default:
                    typeStr = "Other";
                    break;
            }

            // Format date
            QString dateStr = QDateTime::fromSecsSinceEpoch(tx.time).toString(Qt::ISODate);

            // Escape label for CSV (handle commas and quotes)
            QString label = QString::fromStdString(tx.label);
            if (label.contains(',') || label.contains('"')) {
                label = '"' + label.replace('"', "\"\"") + '"';
            }

            // Format amounts
            QString amount = INTcoinAmount::format(tx.amount);
            QString fee = tx.fee > 0 ? INTcoinAmount::format(tx.fee) : "";

            // Write row
            out << dateStr << ","
                << typeStr << ","
                << label << ","
                << QString::fromStdString(tx.address) << ","
                << amount << ","
                << fee << ","
                << tx.confirmations << ","
                << QString::fromStdString(tx.txid.ToString()) << "\n";

            exportedCount++;
        }

        file.close();

        LOG_INFO(logging::Category::WALLET,
            logging::FormatLogMessage("Exported %d transactions to CSV: %s",
                exportedCount, destPath.toStdString().c_str()));

        QMessageBox::information(this, tr("Export Complete"),
            tr("Exported %1 transaction(s) to:\n%2").arg(exportedCount).arg(destPath));

        accept();

    } catch (const std::exception& e) {
        LOG_ERROR(logging::Category::WALLET,
            logging::FormatLogMessage("Transaction export failed: %s", e.what()));
        QMessageBox::critical(this, tr("Export Failed"),
            tr("Could not export transactions:\n%1").arg(QString::fromStdString(e.what())));
    }
}

} // namespace gui
