// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/dialogs/confirmsendcoinsdialog.h>
#include <qt/guiconstants.h>
#include <qt/guiutil.h>
#include <qt/intcoinamount.h>

#include <util/logging.h>

#include <QDialogButtonBox>
#include <QFrame>
#include <QGridLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

namespace gui {

ConfirmSendCoinsDialog::ConfirmSendCoinsDialog(
    const std::vector<SendCoinsRecipient>& recipients,
    CAmount totalAmount,
    CAmount fee,
    int feeRate,
    QWidget* parent)
    : QDialog(parent)
    , m_recipients(recipients)
    , m_totalAmount(totalAmount)
    , m_fee(fee)
    , m_feeRate(feeRate)
{
    setWindowTitle(tr("Confirm Transaction"));
    setMinimumWidth(600);
    setModal(true);

    setupUI();

    LOG_DEBUG(logging::Category::WALLET,
        logging::FormatLogMessage("ConfirmSendCoinsDialog opened: %zu recipients, total=%s, fee=%s",
            recipients.size(),
            INTcoinAmount::FormatWithUnit(totalAmount).toStdString().c_str(),
            INTcoinAmount::FormatWithUnit(fee).toStdString().c_str()));
}

void ConfirmSendCoinsDialog::setupUI()
{
    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setSpacing(16);
    mainLayout->setContentsMargins(24, 24, 24, 24);

    // Warning header
    QLabel* warningLabel = new QLabel(
        tr("<b>Please review your transaction carefully.</b><br>"
           "Once confirmed, this transaction cannot be reversed."), this);
    warningLabel->setWordWrap(true);
    warningLabel->setStyleSheet(
        QString("QLabel { background-color: %1; color: %2; padding: 12px; border-radius: 6px; }")
        .arg(colors::WARNING_BG)
        .arg("#92400e"));
    mainLayout->addWidget(warningLabel);

    // Recipients table
    QLabel* recipientsLabel = new QLabel(tr("<b>Recipients:</b>"), this);
    mainLayout->addWidget(recipientsLabel);

    m_recipientTable = new QTableWidget(this);
    m_recipientTable->setColumnCount(3);
    m_recipientTable->setHorizontalHeaderLabels({tr("Address"), tr("Label"), tr("Amount")});
    m_recipientTable->horizontalHeader()->setStretchLastSection(false);
    m_recipientTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_recipientTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_recipientTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_recipientTable->verticalHeader()->setVisible(false);
    m_recipientTable->setSelectionMode(QAbstractItemView::NoSelection);
    m_recipientTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_recipientTable->setRowCount(static_cast<int>(m_recipients.size()));

    for (size_t i = 0; i < m_recipients.size(); ++i) {
        const auto& recipient = m_recipients[i];

        // Address (truncated for display)
        QTableWidgetItem* addrItem = new QTableWidgetItem(
            FormatAddressDisplay(recipient.address, 16, 12));
        addrItem->setToolTip(recipient.address);
        addrItem->setFont(GetMonospaceFont());
        m_recipientTable->setItem(static_cast<int>(i), 0, addrItem);

        // Label
        QTableWidgetItem* labelItem = new QTableWidgetItem(recipient.label);
        m_recipientTable->setItem(static_cast<int>(i), 1, labelItem);

        // Amount
        QString amountStr = INTcoinAmount::FormatWithUnit(recipient.amount);
        if (recipient.fSubtractFeeFromAmount) {
            amountStr += tr(" (fee subtracted)");
        }
        QTableWidgetItem* amountItem = new QTableWidgetItem(amountStr);
        amountItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        m_recipientTable->setItem(static_cast<int>(i), 2, amountItem);
    }

    m_recipientTable->setMinimumHeight(std::min(static_cast<int>(m_recipients.size()) * 30 + 30, 200));
    mainLayout->addWidget(m_recipientTable);

    // Summary
    QFrame* summaryFrame = new QFrame(this);
    summaryFrame->setStyleSheet(
        QString("QFrame { background-color: %1; border-radius: 6px; padding: 8px; }")
        .arg(colors::BG_CARD_LIGHT));

    QGridLayout* summaryLayout = new QGridLayout(summaryFrame);
    summaryLayout->setSpacing(8);

    // Amount
    QLabel* amountTitle = new QLabel(tr("Amount:"), this);
    summaryLayout->addWidget(amountTitle, 0, 0);

    m_totalLabel = new QLabel(INTcoinAmount::FormatWithUnit(m_totalAmount), this);
    m_totalLabel->setAlignment(Qt::AlignRight);
    summaryLayout->addWidget(m_totalLabel, 0, 1);

    // Fee
    QLabel* feeTitle = new QLabel(tr("Transaction fee:"), this);
    summaryLayout->addWidget(feeTitle, 1, 0);

    m_feeLabel = new QLabel(
        tr("%1 (%2 sat/vB)")
            .arg(INTcoinAmount::FormatWithUnit(m_fee))
            .arg(m_feeRate), this);
    m_feeLabel->setAlignment(Qt::AlignRight);
    summaryLayout->addWidget(m_feeLabel, 1, 1);

    // Separator
    QFrame* separator = new QFrame(this);
    separator->setFrameShape(QFrame::HLine);
    separator->setStyleSheet("background-color: #d1d5db;");
    summaryLayout->addWidget(separator, 2, 0, 1, 2);

    // Total
    QLabel* totalTitle = new QLabel(tr("<b>Total:</b>"), this);
    summaryLayout->addWidget(totalTitle, 3, 0);

    CAmount grandTotal = m_totalAmount + m_fee;
    m_grandTotalLabel = new QLabel(this);
    m_grandTotalLabel->setText(QString("<b>%1</b>").arg(INTcoinAmount::FormatWithUnit(grandTotal)));
    m_grandTotalLabel->setAlignment(Qt::AlignRight);
    m_grandTotalLabel->setStyleSheet(QString("color: %1;").arg(colors::PURPLE));
    summaryLayout->addWidget(m_grandTotalLabel, 3, 1);

    mainLayout->addWidget(summaryFrame);

    mainLayout->addStretch();

    // Buttons
    QDialogButtonBox* buttonBox = new QDialogButtonBox(this);

    m_cancelBtn = buttonBox->addButton(QDialogButtonBox::Cancel);
    connect(m_cancelBtn, &QPushButton::clicked, this, &ConfirmSendCoinsDialog::onCancelClicked);

    m_confirmBtn = buttonBox->addButton(tr("Confirm Send"), QDialogButtonBox::AcceptRole);
    m_confirmBtn->setStyleSheet(
        QString("QPushButton { background-color: %1; color: white; padding: 8px 24px; border-radius: 4px; }"
                "QPushButton:hover { background-color: %2; }")
        .arg(colors::PURPLE)
        .arg(colors::PURPLE_DARK));
    connect(m_confirmBtn, &QPushButton::clicked, this, &ConfirmSendCoinsDialog::onConfirmClicked);

    mainLayout->addWidget(buttonBox);
}

void ConfirmSendCoinsDialog::onConfirmClicked()
{
    LOG_INFO(logging::Category::WALLET, "User confirmed transaction send");
    m_confirmed = true;
    accept();
}

void ConfirmSendCoinsDialog::onCancelClicked()
{
    LOG_DEBUG(logging::Category::WALLET, "User cancelled transaction confirmation");
    m_confirmed = false;
    reject();
}

} // namespace gui
