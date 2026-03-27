// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/pages/sendpage.h>
#include <qt/widgets/sendcoinsentry.h>
#include <qt/widgets/feeestimationwidget.h>
#include <qt/dialogs/confirmsendcoinsdialog.h>
#include <qt/dialogs/unlockdialog.h>
#include <qt/dialogs/coincontroldialog.h>
#include <qt/guiconstants.h>
#include <qt/guiutil.h>
#include <qt/intcoinamount.h>

#include <qt/nodeinterface.h>
#include <qt/localnodeinterface.h>
#include <wallet/walletmanager.h>
#include <util/logging.h>

#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

namespace gui {

SendPage::SendPage(INodeInterface* nodeInterface, QWidget* parent)
    : QWidget(parent)
    , m_nodeInterface(nodeInterface)
{
    setupUI();
    LOG_DEBUG(logging::Category::WALLET, "SendPage initialized");
}

void SendPage::setupUI()
{
    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setSpacing(16);
    mainLayout->setContentsMargins(16, 16, 16, 16);

    // Balance display
    QFrame* balanceFrame = new QFrame(this);
    balanceFrame->setStyleSheet(
        QString("QFrame { background-color: %1; border-radius: 8px; padding: 12px; }")
        .arg(colors::BG_CARD_LIGHT));

    QHBoxLayout* balanceLayout = new QHBoxLayout(balanceFrame);

    QLabel* balanceTitle = new QLabel(tr("Available Balance:"), this);
    balanceLayout->addWidget(balanceTitle);

    m_balanceLabel = new QLabel(INTcoinAmount::FormatWithUnit(0), this);
    m_balanceLabel->setStyleSheet(QString("font-weight: bold; color: %1;").arg(colors::PURPLE));
    balanceLayout->addWidget(m_balanceLabel);

    balanceLayout->addStretch();

    // Coin control button
    m_coinControlBtn = new QPushButton(tr("Select Inputs..."), this);
    m_coinControlBtn->setToolTip(tr("Select specific coins (UTXOs) to spend"));
    connect(m_coinControlBtn, &QPushButton::clicked, this, &SendPage::onCoinControlClicked);
    balanceLayout->addWidget(m_coinControlBtn);

    mainLayout->addWidget(balanceFrame);

    // Coin control status (hidden by default)
    m_coinControlLabel = new QLabel(this);
    m_coinControlLabel->setStyleSheet(QString("color: %1; padding: 4px;").arg(colors::INFO_TEXT));
    m_coinControlLabel->hide();
    mainLayout->addWidget(m_coinControlLabel);

    // Recipients section
    QLabel* recipientsLabel = new QLabel(tr("<b>Recipients</b>"), this);
    mainLayout->addWidget(recipientsLabel);

    // Scrollable area for entries
    m_entriesScroll = new QScrollArea(this);
    m_entriesScroll->setWidgetResizable(true);
    m_entriesScroll->setFrameShape(QFrame::NoFrame);
    m_entriesScroll->setMinimumHeight(200);

    m_entriesWidget = new QWidget();
    m_entriesLayout = new QVBoxLayout(m_entriesWidget);
    m_entriesLayout->setSpacing(16);
    m_entriesLayout->setContentsMargins(0, 0, 0, 0);
    m_entriesLayout->addStretch();

    m_entriesScroll->setWidget(m_entriesWidget);
    mainLayout->addWidget(m_entriesScroll, 1);

    // Add first entry
    addEntry();

    // Add recipient button
    m_addRecipientBtn = new QPushButton(tr("+ Add Recipient"), this);
    m_addRecipientBtn->setStyleSheet(
        QString("QPushButton { color: %1; border: 1px dashed %1; padding: 8px; border-radius: 4px; }"
                "QPushButton:hover { background-color: %2; }")
        .arg(colors::PURPLE)
        .arg(colors::INFO_BG));
    connect(m_addRecipientBtn, &QPushButton::clicked, this, &SendPage::onAddRecipient);
    mainLayout->addWidget(m_addRecipientBtn);

    // Fee section
    QLabel* feeLabel = new QLabel(tr("<b>Transaction Fee</b>"), this);
    mainLayout->addWidget(feeLabel);

    m_feeWidget = new FeeEstimationWidget(m_nodeInterface, this);
    connect(m_feeWidget, &FeeEstimationWidget::feeRateChanged,
            this, &SendPage::onFeeRateChanged);
    mainLayout->addWidget(m_feeWidget);

    // Summary section
    QFrame* summaryFrame = new QFrame(this);
    summaryFrame->setStyleSheet(
        QString("QFrame { background-color: %1; border-radius: 8px; padding: 12px; }")
        .arg(colors::BG_CARD_LIGHT));

    QGridLayout* summaryLayout = new QGridLayout(summaryFrame);
    summaryLayout->setSpacing(8);

    QLabel* totalTitle = new QLabel(tr("Amount:"), this);
    summaryLayout->addWidget(totalTitle, 0, 0);

    m_totalAmountLabel = new QLabel(INTcoinAmount::FormatWithUnit(0), this);
    m_totalAmountLabel->setAlignment(Qt::AlignRight);
    summaryLayout->addWidget(m_totalAmountLabel, 0, 1);

    QLabel* feeTitle = new QLabel(tr("Estimated Fee:"), this);
    summaryLayout->addWidget(feeTitle, 1, 0);

    m_feeEstimateLabel = new QLabel(INTcoinAmount::FormatWithUnit(0), this);
    m_feeEstimateLabel->setAlignment(Qt::AlignRight);
    summaryLayout->addWidget(m_feeEstimateLabel, 1, 1);

    QFrame* sep = new QFrame(this);
    sep->setFrameShape(QFrame::HLine);
    summaryLayout->addWidget(sep, 2, 0, 1, 2);

    QLabel* grandTitle = new QLabel(tr("<b>Total:</b>"), this);
    summaryLayout->addWidget(grandTitle, 3, 0);

    m_grandTotalLabel = new QLabel(this);
    m_grandTotalLabel->setText(QString("<b>%1</b>").arg(INTcoinAmount::FormatWithUnit(0)));
    m_grandTotalLabel->setAlignment(Qt::AlignRight);
    m_grandTotalLabel->setStyleSheet(QString("color: %1;").arg(colors::PURPLE));
    summaryLayout->addWidget(m_grandTotalLabel, 3, 1);

    mainLayout->addWidget(summaryFrame);

    // Action buttons
    QHBoxLayout* buttonLayout = new QHBoxLayout();
    buttonLayout->setSpacing(12);

    m_clearBtn = new QPushButton(tr("Clear All"), this);
    connect(m_clearBtn, &QPushButton::clicked, this, &SendPage::onClearClicked);
    buttonLayout->addWidget(m_clearBtn);

    buttonLayout->addStretch();

    m_sendBtn = new QPushButton(tr("Send"), this);
    m_sendBtn->setMinimumWidth(120);
    m_sendBtn->setStyleSheet(
        QString("QPushButton { background-color: %1; color: white; padding: 12px 32px; "
                "font-weight: bold; border-radius: 6px; }"
                "QPushButton:disabled { background-color: #9ca3af; }"
                "QPushButton:hover:!disabled { background-color: %2; }")
        .arg(colors::PURPLE)
        .arg(colors::PURPLE_DARK));
    connect(m_sendBtn, &QPushButton::clicked, this, &SendPage::onSendClicked);
    buttonLayout->addWidget(m_sendBtn);

    mainLayout->addLayout(buttonLayout);
}

void SendPage::clear()
{
    // Remove all entries except first
    while (m_entries.size() > 1) {
        SendCoinsEntry* entry = m_entries.back();
        m_entries.pop_back();
        m_entriesLayout->removeWidget(entry);
        entry->deleteLater();
    }

    // Clear first entry
    if (!m_entries.empty()) {
        m_entries[0]->clear();
    }

    // Clear coin control selection
    m_selectedCoins.clear();
    m_useCoinControl = false;
    if (m_coinControlLabel) {
        m_coinControlLabel->hide();
    }

    updateRemovability();
    updateTotalDisplay();

    LOG_DEBUG(logging::Category::WALLET, "SendPage cleared");
}

void SendPage::setBalance(CAmount confirmed, CAmount pending, CAmount immature)
{
    m_confirmedBalance = confirmed;
    m_pendingBalance = pending;

    QString balanceText = INTcoinAmount::FormatWithUnit(confirmed);
    if (pending > 0) {
        balanceText += tr(" (%1 pending)").arg(INTcoinAmount::Format(pending));
    }
    m_balanceLabel->setText(balanceText);
}

bool SendPage::handlePaymentRequest(const QString& uri)
{
    SendCoinsRecipient recipient;
    if (!ParseURIToRecipient(uri, recipient)) {
        LOG_WARNING(logging::Category::WALLET,
            logging::FormatLogMessage("Failed to parse payment URI: %s", uri.toStdString().c_str()));
        return false;
    }

    // Use first entry or add new one
    SendCoinsEntry* entry = m_entries.empty() ? addEntry() : m_entries[0];
    entry->setValue(recipient);

    LOG_INFO(logging::Category::WALLET,
        logging::FormatLogMessage("Processed payment request: %s", recipient.address.toStdString().c_str()));
    return true;
}

void SendPage::setRecipient(const QString& address, const QString& label)
{
    // Clear existing entries and set the first one with the provided address/label
    clear();

    if (!m_entries.empty()) {
        SendCoinsRecipient recipient;
        recipient.address = address;
        recipient.label = label;
        m_entries[0]->setValue(recipient);
        m_entries[0]->setFocus();

        LOG_DEBUG(logging::Category::WALLET,
            logging::FormatLogMessage("Set recipient from address book: %s", address.toStdString().c_str()));
    }
}

void SendPage::onCoinControlClicked()
{
    LOG_DEBUG(logging::Category::WALLET, "Opening coin control dialog");

    CoinControlDialog dialog(m_nodeInterface, this);
    dialog.setRequiredAmount(m_currentTotal);

    if (dialog.exec() == QDialog::Accepted) {
        m_selectedCoins = dialog.selectedCoins();
        m_useCoinControl = !m_selectedCoins.isEmpty();

        if (m_useCoinControl) {
            CAmount selectedAmount = dialog.selectedAmount();
            m_coinControlLabel->setText(
                tr("Coin Control: %1 inputs selected, %2 INT")
                    .arg(m_selectedCoins.size())
                    .arg(INTcoinAmount::Format(selectedAmount)));
            m_coinControlLabel->show();

            LOG_INFO(logging::Category::WALLET,
                logging::FormatLogMessage("Coin control: %d inputs selected, total %s INT",
                    m_selectedCoins.size(), INTcoinAmount::Format(selectedAmount).toStdString().c_str()));
        } else {
            m_coinControlLabel->hide();
            LOG_DEBUG(logging::Category::WALLET, "Coin control cleared");
        }

        updateTotalDisplay();
    }
}

void SendPage::onAddRecipient()
{
    addEntry();
    LOG_DEBUG(logging::Category::WALLET, "Added new recipient entry");
}

void SendPage::onRemoveEntry(SendCoinsEntry* entry)
{
    auto it = std::find(m_entries.begin(), m_entries.end(), entry);
    if (it != m_entries.end()) {
        m_entries.erase(it);
        m_entriesLayout->removeWidget(entry);
        entry->deleteLater();
        updateRemovability();
        updateTotalDisplay();
        LOG_DEBUG(logging::Category::WALLET, "Removed recipient entry");
    }
}

void SendPage::onSendClicked()
{
    LOG_INFO(logging::Category::WALLET, "User initiated send transaction");

    // Validate
    if (!validateEntries()) {
        return;
    }

    // Check wallet state
    if (!m_nodeInterface || !m_nodeInterface->HasWallet()) {
        QMessageBox::warning(this, tr("Error"), tr("No wallet is available."));
        return;
    }

    // Check if wallet is locked
    if (m_nodeInterface->GetWalletState() == wallet::WalletState::LOCKED) {
        UnlockDialog unlockDlg(m_nodeInterface, true, this);
        if (unlockDlg.exec() != QDialog::Accepted || !unlockDlg.wasSuccessful()) {
            LOG_DEBUG(logging::Category::WALLET, "Send cancelled - wallet unlock failed");
            return;
        }
    }

    // Collect recipients
    std::vector<SendCoinsRecipient> recipients;
    CAmount total = 0;
    for (auto* entry : m_entries) {
        SendCoinsRecipient recipient = entry->getValue();
        if (recipient.isValid()) {
            recipients.push_back(recipient);
            total += recipient.amount;
        }
    }

    if (recipients.empty()) {
        QMessageBox::warning(this, tr("Error"), tr("No valid recipients."));
        return;
    }

    // Check balance
    if (total + m_estimatedFee > m_confirmedBalance) {
        QMessageBox::warning(this, tr("Insufficient Funds"),
            tr("Insufficient funds. Available: %1, Required: %2 (including fee)")
                .arg(INTcoinAmount::FormatWithUnit(m_confirmedBalance))
                .arg(INTcoinAmount::FormatWithUnit(total + m_estimatedFee)));
        return;
    }

    // Show confirmation dialog
    ConfirmSendCoinsDialog confirmDlg(recipients, total, m_estimatedFee,
        static_cast<int>(m_feeWidget->getFeeRate()), this);

    if (confirmDlg.exec() != QDialog::Accepted || !confirmDlg.wasConfirmed()) {
        LOG_DEBUG(logging::Category::WALLET, "Send cancelled by user");
        return;
    }

    // Create and send transaction
    LOG_INFO(logging::Category::WALLET,
        logging::FormatLogMessage("Creating transaction: %zu recipients, total=%s",
            recipients.size(), INTcoinAmount::FormatWithUnit(total).toStdString().c_str()));

    // Use SendToAddress for each recipient
    // Note: For multi-recipient, this creates separate transactions
    // A more advanced implementation would batch into a single tx
    QStringList txids;

    for (const auto& r : recipients) {
        // Use INodeInterface::SendToAddress which handles transaction creation and relay
        std::string txid = m_nodeInterface->SendToAddress(
            r.address.toStdString(),
            r.amount,
            r.label.toStdString());

        if (txid.empty()) {
            LOG_ERROR(logging::Category::WALLET,
                logging::FormatLogMessage("Transaction failed to %s", r.address.toStdString().c_str()));
            QMessageBox::critical(this, tr("Transaction Failed"),
                tr("Transaction to %1 failed.")
                    .arg(r.address));
            return;
        }

        txids.append(QString::fromStdString(txid));

        LOG_INFO(logging::Category::WALLET,
            logging::FormatLogMessage("Transaction sent: txid=%s", txid.c_str()));
    }

    QString txidDisplay = txids.join("\n");
    QMessageBox::information(this, tr("Transaction Sent"),
        tr("Transaction(s) sent successfully!\n\nTransaction ID(s):\n%1")
            .arg(txidDisplay));

    // Clear form and emit signal
    clear();
    Q_EMIT transactionSent(txids.first());
}

void SendPage::onClearClicked()
{
    clear();
}

void SendPage::onDataChanged()
{
    updateTotalDisplay();
}

void SendPage::onFeeRateChanged(int64_t feeRate)
{
    updateTotalDisplay();
}

void SendPage::updateTotalDisplay()
{
    CAmount total = 0;
    bool allValid = true;

    for (auto* entry : m_entries) {
        SendCoinsRecipient recipient = entry->getValue();
        if (recipient.isValid()) {
            total += recipient.amount;
        } else if (!entry->getValue().address.isEmpty() || recipient.amount != 0) {
            allValid = false;
        }
    }

    m_currentTotal = total;

    // Estimate fee (assume ~250 vB per input + ~34 vB per output)
    size_t estimatedSize = 10 + (m_entries.size() * 34) + 250;  // Simplified
    m_estimatedFee = m_feeWidget->getEstimatedFee(estimatedSize);

    // Update labels
    m_totalAmountLabel->setText(INTcoinAmount::FormatWithUnit(total));
    m_feeEstimateLabel->setText(INTcoinAmount::FormatWithUnit(m_estimatedFee));
    m_grandTotalLabel->setText(
        QString("<b>%1</b>").arg(INTcoinAmount::FormatWithUnit(total + m_estimatedFee)));

    // Enable send button only if all valid and have funds
    bool canSend = allValid && total > 0 && (total + m_estimatedFee <= m_confirmedBalance);
    m_sendBtn->setEnabled(canSend);
}

bool SendPage::validateEntries()
{
    for (auto* entry : m_entries) {
        if (!entry->validate()) {
            QString error = entry->getValidationError();
            if (!error.isEmpty()) {
                QMessageBox::warning(this, tr("Validation Error"), error);
            }
            entry->setFocus();
            return false;
        }
    }
    return true;
}

SendCoinsEntry* SendPage::addEntry()
{
    SendCoinsEntry* entry = new SendCoinsEntry(this);
    connect(entry, &SendCoinsEntry::removeEntry, this, &SendPage::onRemoveEntry);
    connect(entry, &SendCoinsEntry::dataChanged, this, &SendPage::onDataChanged);

    // Insert before the stretch
    int index = m_entriesLayout->count() - 1;  // Before stretch
    m_entriesLayout->insertWidget(index, entry);
    m_entries.push_back(entry);

    updateRemovability();
    entry->setFocus();

    return entry;
}

void SendPage::updateRemovability()
{
    bool removable = m_entries.size() > 1;
    for (auto* entry : m_entries) {
        entry->setRemovable(removable);
    }
}

} // namespace gui
