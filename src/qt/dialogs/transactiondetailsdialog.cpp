// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/dialogs/transactiondetailsdialog.h>
#include <qt/dialogs/bumpfeedialog.h>
#include <qt/guiconstants.h>
#include <qt/intcoinamount.h>
#include <qt/nodeinterface.h>

#include <wallet/walletmanager.h>
#include <primitives/transaction.h>
#include <util/logging.h>

#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace gui {

TransactionDetailsDialog::TransactionDetailsDialog(INodeInterface* nodeInterface,
                                                   const uint256& txid,
                                                   QWidget* parent)
    : QDialog(parent)
    , m_nodeInterface(nodeInterface)
    , m_txid(txid)
{
    setWindowTitle(tr("Transaction Details"));
    setMinimumSize(600, 500);
    setModal(true);

    setupUI();
    loadTransaction();

    LOG_DEBUG(logging::Category::WALLET,
        logging::FormatLogMessage("Opened transaction details: %s", txid.ToString().c_str()));
}

void TransactionDetailsDialog::setupUI()
{
    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setSpacing(16);

    // Transaction ID section
    QGroupBox* idGroup = new QGroupBox(tr("Transaction ID"), this);
    QHBoxLayout* idLayout = new QHBoxLayout(idGroup);

    m_txidLabel = new QLabel(this);
    m_txidLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_txidLabel->setWordWrap(true);
    m_txidLabel->setStyleSheet("font-family: monospace;");
    idLayout->addWidget(m_txidLabel, 1);

    m_copyTxidBtn = new QPushButton(tr("Copy"), this);
    m_copyTxidBtn->setFixedWidth(80);
    connect(m_copyTxidBtn, &QPushButton::clicked, this, &TransactionDetailsDialog::onCopyTxid);
    idLayout->addWidget(m_copyTxidBtn);

    mainLayout->addWidget(idGroup);

    // Details section
    QGroupBox* detailsGroup = new QGroupBox(tr("Details"), this);
    QGridLayout* detailsLayout = new QGridLayout(detailsGroup);
    detailsLayout->setSpacing(8);

    int row = 0;

    detailsLayout->addWidget(new QLabel(tr("Status:"), this), row, 0);
    m_statusLabel = new QLabel(this);
    m_statusLabel->setStyleSheet("font-weight: bold;");
    detailsLayout->addWidget(m_statusLabel, row, 1);
    row++;

    detailsLayout->addWidget(new QLabel(tr("Date:"), this), row, 0);
    m_dateLabel = new QLabel(this);
    detailsLayout->addWidget(m_dateLabel, row, 1);
    row++;

    detailsLayout->addWidget(new QLabel(tr("Type:"), this), row, 0);
    m_typeLabel = new QLabel(this);
    detailsLayout->addWidget(m_typeLabel, row, 1);
    row++;

    detailsLayout->addWidget(new QLabel(tr("Address:"), this), row, 0);
    m_addressLabel = new QLabel(this);
    m_addressLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_addressLabel->setStyleSheet("font-family: monospace;");
    detailsLayout->addWidget(m_addressLabel, row, 1);
    row++;

    detailsLayout->addWidget(new QLabel(tr("Amount:"), this), row, 0);
    m_amountLabel = new QLabel(this);
    m_amountLabel->setStyleSheet("font-weight: bold;");
    detailsLayout->addWidget(m_amountLabel, row, 1);
    row++;

    detailsLayout->addWidget(new QLabel(tr("Fee:"), this), row, 0);
    m_feeLabel = new QLabel(this);
    detailsLayout->addWidget(m_feeLabel, row, 1);
    row++;

    detailsLayout->addWidget(new QLabel(tr("Confirmations:"), this), row, 0);
    m_confirmationsLabel = new QLabel(this);
    detailsLayout->addWidget(m_confirmationsLabel, row, 1);

    mainLayout->addWidget(detailsGroup);

    // Raw transaction section
    QGroupBox* rawGroup = new QGroupBox(tr("Raw Transaction"), this);
    QVBoxLayout* rawLayout = new QVBoxLayout(rawGroup);

    m_rawTxEdit = new QPlainTextEdit(this);
    m_rawTxEdit->setReadOnly(true);
    m_rawTxEdit->setMaximumHeight(100);
    m_rawTxEdit->setStyleSheet("font-family: monospace; font-size: 10pt;");
    rawLayout->addWidget(m_rawTxEdit);

    m_copyRawBtn = new QPushButton(tr("Copy Raw Transaction"), this);
    connect(m_copyRawBtn, &QPushButton::clicked, this, &TransactionDetailsDialog::onCopyRawTx);
    rawLayout->addWidget(m_copyRawBtn);

    mainLayout->addWidget(rawGroup);

    // Action buttons
    QHBoxLayout* buttonLayout = new QHBoxLayout();
    buttonLayout->setSpacing(12);

    m_abandonBtn = new QPushButton(tr("Abandon Transaction"), this);
    m_abandonBtn->setStyleSheet(
        QString("QPushButton { color: %1; }").arg(colors::COLOR_ERROR));
    connect(m_abandonBtn, &QPushButton::clicked, this, &TransactionDetailsDialog::onAbandon);
    buttonLayout->addWidget(m_abandonBtn);

    m_bumpFeeBtn = new QPushButton(tr("Bump Fee (RBF)"), this);
    m_bumpFeeBtn->setToolTip(tr("Increase the transaction fee to speed up confirmation"));
    m_bumpFeeBtn->setStyleSheet(
        QString("QPushButton { color: %1; }").arg(colors::TX_PENDING));
    connect(m_bumpFeeBtn, &QPushButton::clicked, this, &TransactionDetailsDialog::onBumpFee);
    buttonLayout->addWidget(m_bumpFeeBtn);

    buttonLayout->addStretch();

    m_closeBtn = new QPushButton(tr("Close"), this);
    m_closeBtn->setDefault(true);
    connect(m_closeBtn, &QPushButton::clicked, this, &QDialog::accept);
    buttonLayout->addWidget(m_closeBtn);

    mainLayout->addLayout(buttonLayout);
}

void TransactionDetailsDialog::loadTransaction()
{
    if (!m_nodeInterface || !m_nodeInterface->HasWallet()) {
        m_statusLabel->setText(tr("No wallet available"));
        m_abandonBtn->setEnabled(false);
        return;
    }

    auto* walletMgr = m_nodeInterface->GetWalletManager();
    if (!walletMgr) {
        m_statusLabel->setText(tr("Wallet not accessible"));
        m_abandonBtn->setEnabled(false);
        return;
    }

    // Get transaction info
    auto txInfo = walletMgr->GetTransaction(m_txid);
    if (!txInfo.has_value()) {
        m_statusLabel->setText(tr("Transaction not found"));
        m_abandonBtn->setEnabled(false);
        LOG_WARNING(logging::Category::WALLET,
            logging::FormatLogMessage("Transaction not found: %s", m_txid.ToString().c_str()));
        return;
    }

    // Cache values
    m_time = txInfo->time;
    m_confirmations = txInfo->confirmations;
    m_amount = txInfo->amount;
    m_fee = txInfo->fee;
    m_category = txInfo->category;
    m_address = txInfo->address;
    m_label = txInfo->label;
    m_abandoned = txInfo->abandoned;

    // Update UI
    m_txidLabel->setText(QString::fromStdString(m_txid.ToString()));

    // Status
    if (m_abandoned) {
        m_statusLabel->setText(tr("Abandoned"));
        m_statusLabel->setStyleSheet(QString("font-weight: bold; color: %1;").arg(colors::TX_CONFLICTED));
    } else if (m_confirmations < 0) {
        m_statusLabel->setText(tr("Conflicted"));
        m_statusLabel->setStyleSheet(QString("font-weight: bold; color: %1;").arg(colors::TX_CONFLICTED));
    } else if (m_confirmations == 0) {
        m_statusLabel->setText(tr("Pending"));
        m_statusLabel->setStyleSheet(QString("font-weight: bold; color: %1;").arg(colors::TX_PENDING));
    } else {
        m_statusLabel->setText(tr("Confirmed"));
        m_statusLabel->setStyleSheet(QString("font-weight: bold; color: %1;").arg(colors::TX_CONFIRMED));
    }

    // Date
    QDateTime dt = QDateTime::fromSecsSinceEpoch(m_time);
    m_dateLabel->setText(dt.toString("yyyy-MM-dd hh:mm:ss"));

    // Type
    QString typeStr;
    if (m_category == "send") typeStr = tr("Sent");
    else if (m_category == "receive") typeStr = tr("Received");
    else if (m_category == "generate") typeStr = tr("Mined");
    else if (m_category == "immature") typeStr = tr("Immature (Mined)");
    else typeStr = QString::fromStdString(m_category);
    m_typeLabel->setText(typeStr);

    // Address
    QString addrStr = QString::fromStdString(m_address);
    if (!m_label.empty()) {
        addrStr = QString("%1 (%2)").arg(QString::fromStdString(m_label)).arg(addrStr);
    }
    m_addressLabel->setText(addrStr);

    // Amount
    QString amountStr = INTcoinAmount::FormatWithUnit(m_amount);
    if (m_amount >= 0) {
        amountStr = "+" + amountStr;
        m_amountLabel->setStyleSheet(QString("font-weight: bold; color: %1;").arg(colors::SUCCESS));
    } else {
        m_amountLabel->setStyleSheet(QString("font-weight: bold; color: %1;").arg(colors::COLOR_ERROR));
    }
    m_amountLabel->setText(amountStr);

    // Fee
    if (m_fee > 0) {
        m_feeLabel->setText(INTcoinAmount::FormatWithUnit(m_fee));
    } else {
        m_feeLabel->setText(tr("N/A"));
    }

    // Confirmations
    if (m_confirmations < 0) {
        m_confirmationsLabel->setText(tr("N/A (conflicted)"));
    } else {
        m_confirmationsLabel->setText(QString::number(m_confirmations));
    }

    // Raw transaction
    if (m_nodeInterface) {
        std::string rawTx = m_nodeInterface->GetRawTransactionHex(m_txid);
        if (!rawTx.empty()) {
            m_rawTxEdit->setPlainText(QString::fromStdString(rawTx));
        } else {
            m_rawTxEdit->setPlainText(tr("(Unable to retrieve raw transaction)"));
        }
    } else {
        m_rawTxEdit->setPlainText(tr("(Node interface not available)"));
    }

    // Check if transaction signals RBF
    m_signalsRbf = txInfo->bip125_replaceable;

    // Abandon button - only for unconfirmed, non-abandoned transactions
    bool canAbandonTx = !m_abandoned && m_confirmations == 0;
    m_abandonBtn->setEnabled(canAbandonTx);
    m_abandonBtn->setVisible(canAbandonTx);

    // Bump fee button - only for unconfirmed, RBF-enabled transactions
    bool canBumpTx = !m_abandoned && m_confirmations == 0 && m_signalsRbf;
    m_bumpFeeBtn->setEnabled(canBumpTx);
    m_bumpFeeBtn->setVisible(m_confirmations == 0 && !m_abandoned);
    if (!m_signalsRbf && m_confirmations == 0 && !m_abandoned) {
        m_bumpFeeBtn->setToolTip(tr("Transaction does not signal Replace-By-Fee (BIP125)"));
    }

    LOG_DEBUG(logging::Category::WALLET,
        logging::FormatLogMessage("Loaded transaction details: %s, confirmations=%d, amount=%s",
            m_txid.ToString().c_str(), m_confirmations,
            INTcoinAmount::FormatWithUnit(m_amount).toStdString().c_str()));
}

bool TransactionDetailsDialog::canAbandon() const
{
    return !m_abandoned && m_confirmations == 0;
}

bool TransactionDetailsDialog::canBumpFee() const
{
    return !m_abandoned && m_confirmations == 0 && m_signalsRbf;
}

void TransactionDetailsDialog::onCopyTxid()
{
    QApplication::clipboard()->setText(QString::fromStdString(m_txid.ToString()));
    LOG_DEBUG(logging::Category::WALLET, "Copied transaction ID to clipboard");
}

void TransactionDetailsDialog::onCopyRawTx()
{
    QApplication::clipboard()->setText(m_rawTxEdit->toPlainText());
    LOG_DEBUG(logging::Category::WALLET, "Copied raw transaction to clipboard");
}

void TransactionDetailsDialog::onAbandon()
{
    if (!canAbandon()) {
        return;
    }

    QMessageBox::StandardButton reply = QMessageBox::question(this,
        tr("Abandon Transaction"),
        tr("Are you sure you want to abandon this transaction?\n\n"
           "This will mark the transaction as abandoned and allow you to "
           "respend the inputs. The transaction will not be rebroadcast.\n\n"
           "Note: If the transaction is already in the mempool of other nodes, "
           "it may still confirm."),
        QMessageBox::Yes | QMessageBox::No);

    if (reply != QMessageBox::Yes) {
        return;
    }

    if (!m_nodeInterface || !m_nodeInterface->HasWallet()) {
        return;
    }

    auto* walletMgr = m_nodeInterface->GetWalletManager();
    if (!walletMgr) {
        return;
    }

    LOG_INFO(logging::Category::WALLET,
        logging::FormatLogMessage("User abandoning transaction: %s", m_txid.ToString().c_str()));

    if (walletMgr->AbandonTransaction(m_txid)) {
        m_abandoned = true;
        m_abandonBtn->setEnabled(false);
        m_abandonBtn->setVisible(false);

        m_statusLabel->setText(tr("Abandoned"));
        m_statusLabel->setStyleSheet(QString("font-weight: bold; color: %1;").arg(colors::TX_CONFLICTED));

        QMessageBox::information(this, tr("Transaction Abandoned"),
            tr("The transaction has been marked as abandoned."));

        Q_EMIT transactionAbandoned(m_txid);
    } else {
        LOG_ERROR(logging::Category::WALLET,
            logging::FormatLogMessage("Failed to abandon transaction: %s", m_txid.ToString().c_str()));
        QMessageBox::warning(this, tr("Error"),
            tr("Failed to abandon the transaction. It may have already confirmed."));
    }
}

void TransactionDetailsDialog::onBumpFee()
{
    if (!canBumpFee()) {
        return;
    }

    LOG_INFO(logging::Category::WALLET,
        logging::FormatLogMessage("User opening bump fee dialog for: %s", m_txid.ToString().c_str()));

    BumpFeeDialog* dialog = new BumpFeeDialog(m_nodeInterface, m_txid, this);

    if (!dialog->canBumpFee()) {
        QMessageBox::warning(this, tr("Cannot Bump Fee"),
            tr("This transaction cannot have its fee bumped:\n\n%1")
            .arg(QString::fromStdString(dialog->getCannotBumpReason())));
        delete dialog;
        return;
    }

    connect(dialog, &BumpFeeDialog::feeBumped,
            this, [this](const uint256& originalTxid, const uint256& newTxid) {
        Q_EMIT feeBumped(originalTxid, newTxid);
        // Close this dialog since the transaction has been replaced
        accept();
    });

    dialog->exec();
    delete dialog;
}

} // namespace gui
