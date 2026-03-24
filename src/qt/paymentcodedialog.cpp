// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/paymentcodedialog.h>
#include <qt/walletmodel.h>
#include <qt/qrcodedialog.h>
#include <qt/guiutil.h>

#include <QApplication>
#include <QClipboard>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QTableWidget>
#include <QTabWidget>
#include <QTextEdit>
#include <QVBoxLayout>

PaymentCodeDialog::PaymentCodeDialog(QWidget* parent)
    : QDialog(parent)
{
    setWindowTitle(tr("Payment Codes (IIP-47)"));
    setMinimumSize(600, 500);
    createUI();
}

PaymentCodeDialog::~PaymentCodeDialog() = default;

void PaymentCodeDialog::createUI()
{
    auto* mainLayout = new QVBoxLayout(this);

    // Description
    auto* descLabel = new QLabel(tr(
        "Payment codes allow you to receive unlimited payments without address reuse. "
        "Share your payment code publicly - senders will derive unique addresses for each payment."));
    descLabel->setWordWrap(true);
    mainLayout->addWidget(descLabel);

    // Tab widget
    m_tabs = new QTabWidget(this);
    mainLayout->addWidget(m_tabs);

    // Create tabs
    auto* myCodeTab = new QWidget();
    auto* notificationsTab = new QWidget();
    auto* addContactTab = new QWidget();

    setupMyCodeTab(myCodeTab);
    setupNotificationsTab(notificationsTab);
    setupAddContactTab(addContactTab);

    m_tabs->addTab(myCodeTab, tr("My Payment Code"));
    m_tabs->addTab(notificationsTab, tr("Received Channels"));
    m_tabs->addTab(addContactTab, tr("Add Contact"));

    // Close button
    auto* buttonLayout = new QHBoxLayout();
    buttonLayout->addStretch();
    auto* closeButton = new QPushButton(tr("Close"));
    connect(closeButton, &QPushButton::clicked, this, &QDialog::accept);
    buttonLayout->addWidget(closeButton);
    mainLayout->addLayout(buttonLayout);
}

void PaymentCodeDialog::setupMyCodeTab(QWidget* tab)
{
    auto* layout = new QVBoxLayout(tab);

    // Status
    m_statusLabel = new QLabel();
    layout->addWidget(m_statusLabel);

    // Payment code display
    auto* codeGroup = new QGroupBox(tr("Your Payment Code"));
    auto* codeLayout = new QVBoxLayout(codeGroup);

    m_paymentCodeDisplay = new QTextEdit();
    m_paymentCodeDisplay->setReadOnly(true);
    m_paymentCodeDisplay->setMaximumHeight(100);
    m_paymentCodeDisplay->setPlaceholderText(tr("No payment code generated yet"));
    m_paymentCodeDisplay->setFont(QFont("monospace", 9));
    codeLayout->addWidget(m_paymentCodeDisplay);

    // Notification address
    auto* notifLayout = new QHBoxLayout();
    m_notificationAddressLabel = new QLabel(tr("Notification Address:"));
    m_notificationAddress = new QLineEdit();
    m_notificationAddress->setReadOnly(true);
    m_notificationAddress->setPlaceholderText(tr("Generated from payment code"));
    notifLayout->addWidget(m_notificationAddressLabel);
    notifLayout->addWidget(m_notificationAddress);
    codeLayout->addLayout(notifLayout);

    layout->addWidget(codeGroup);

    // Buttons
    auto* buttonLayout = new QHBoxLayout();

    m_createButton = new QPushButton(tr("Generate Payment Code"));
    connect(m_createButton, &QPushButton::clicked, this, &PaymentCodeDialog::onCreatePaymentCode);
    buttonLayout->addWidget(m_createButton);

    m_copyButton = new QPushButton(tr("Copy"));
    m_copyButton->setEnabled(false);
    connect(m_copyButton, &QPushButton::clicked, this, &PaymentCodeDialog::onCopyPaymentCode);
    buttonLayout->addWidget(m_copyButton);

    m_qrButton = new QPushButton(tr("Show QR"));
    m_qrButton->setEnabled(false);
    connect(m_qrButton, &QPushButton::clicked, this, &PaymentCodeDialog::onShowQR);
    buttonLayout->addWidget(m_qrButton);

    buttonLayout->addStretch();
    layout->addLayout(buttonLayout);

    // Info text
    auto* infoLabel = new QLabel(tr(
        "<b>How it works:</b><br>"
        "1. Share your payment code with anyone who wants to pay you<br>"
        "2. They send a one-time notification transaction to establish a channel<br>"
        "3. All subsequent payments use unique derived addresses<br>"
        "4. Your privacy is protected - addresses cannot be linked"));
    infoLabel->setWordWrap(true);
    infoLabel->setTextFormat(Qt::RichText);
    layout->addWidget(infoLabel);

    layout->addStretch();
}

void PaymentCodeDialog::setupNotificationsTab(QWidget* tab)
{
    auto* layout = new QVBoxLayout(tab);

    m_notificationsCount = new QLabel(tr("No payment channels established yet."));
    layout->addWidget(m_notificationsCount);

    m_notificationsTable = new QTableWidget();
    m_notificationsTable->setColumnCount(4);
    m_notificationsTable->setHorizontalHeaderLabels({
        tr("Sender ID"), tr("Established"), tr("Last Index"), tr("Next Address")
    });
    m_notificationsTable->horizontalHeader()->setStretchLastSection(true);
    m_notificationsTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_notificationsTable->setEditTriggers(QAbstractItemView::NoEditTriggers);

    connect(m_notificationsTable, &QTableWidget::cellClicked,
            this, &PaymentCodeDialog::onNotificationSelected);

    layout->addWidget(m_notificationsTable);

    auto* infoLabel = new QLabel(tr(
        "Each row represents a sender who has established a payment channel with you. "
        "Click a row to copy the next payment address for that sender."));
    infoLabel->setWordWrap(true);
    layout->addWidget(infoLabel);
}

void PaymentCodeDialog::setupAddContactTab(QWidget* tab)
{
    auto* layout = new QVBoxLayout(tab);

    auto* instructionLabel = new QLabel(tr(
        "Enter a contact's payment code to send them payments. "
        "A notification transaction will be sent to establish the payment channel."));
    instructionLabel->setWordWrap(true);
    layout->addWidget(instructionLabel);

    // Contact code input
    auto* codeLabel = new QLabel(tr("Payment Code:"));
    layout->addWidget(codeLabel);

    m_contactCodeInput = new QTextEdit();
    m_contactCodeInput->setMaximumHeight(100);
    m_contactCodeInput->setPlaceholderText(tr("Paste payment code here (pay1... or tpay1...)"));
    m_contactCodeInput->setFont(QFont("monospace", 9));
    layout->addWidget(m_contactCodeInput);

    // Label input
    auto* labelLayout = new QHBoxLayout();
    auto* labelLabel = new QLabel(tr("Label (optional):"));
    m_contactLabel = new QLineEdit();
    m_contactLabel->setPlaceholderText(tr("e.g., Alice, Bob's Shop"));
    labelLayout->addWidget(labelLabel);
    labelLayout->addWidget(m_contactLabel);
    layout->addLayout(labelLayout);

    // Status
    m_contactStatus = new QLabel();
    layout->addWidget(m_contactStatus);

    // Add button
    auto* buttonLayout = new QHBoxLayout();
    m_addContactButton = new QPushButton(tr("Add Contact && Send Notification"));
    connect(m_addContactButton, &QPushButton::clicked, this, &PaymentCodeDialog::onAddContact);
    buttonLayout->addWidget(m_addContactButton);
    buttonLayout->addStretch();
    layout->addLayout(buttonLayout);

    layout->addStretch();
}

void PaymentCodeDialog::setWalletModel(WalletModel* model)
{
    m_walletModel = model;
    refreshPaymentCode();
    refreshNotifications();
}

void PaymentCodeDialog::refreshPaymentCode()
{
    if (!m_walletModel) {
        m_statusLabel->setText(tr("Wallet not loaded"));
        return;
    }

    // Try to get existing payment code via RPC
    QString paymentCode;
    QString notifAddr;
    QString error;

    if (m_walletModel->getPaymentCode(paymentCode, notifAddr, error)) {
        m_hasPaymentCode = true;
        m_paymentCode = paymentCode;
        m_notificationAddr = notifAddr;
        updatePaymentCodeDisplay();
    } else {
        m_hasPaymentCode = false;
        m_statusLabel->setText(tr("No payment code generated. Click 'Generate Payment Code' to create one."));
        m_createButton->setEnabled(true);
        m_copyButton->setEnabled(false);
        m_qrButton->setEnabled(false);
    }
}

void PaymentCodeDialog::refreshNotifications()
{
    if (!m_walletModel) return;

    m_notificationsTable->setRowCount(0);

    QList<WalletModel::PaymentCodeNotification> notifications;
    if (!m_walletModel->getPaymentCodeNotifications(notifications)) {
        m_notificationsCount->setText(tr("Failed to load notifications"));
        return;
    }

    if (notifications.isEmpty()) {
        m_notificationsCount->setText(tr("No payment channels established yet."));
        return;
    }

    m_notificationsCount->setText(tr("%1 payment channel(s) established").arg(notifications.size()));

    for (const auto& notif : notifications) {
        int row = m_notificationsTable->rowCount();
        m_notificationsTable->insertRow(row);

        m_notificationsTable->setItem(row, 0, new QTableWidgetItem(notif.identifier));
        m_notificationsTable->setItem(row, 1, new QTableWidgetItem(notif.timestamp.toString()));
        m_notificationsTable->setItem(row, 2, new QTableWidgetItem(QString::number(notif.lastIndex)));
        m_notificationsTable->setItem(row, 3, new QTableWidgetItem(notif.nextAddress));
    }
}

void PaymentCodeDialog::updatePaymentCodeDisplay()
{
    if (m_hasPaymentCode) {
        m_statusLabel->setText(tr("Payment code active"));
        m_statusLabel->setStyleSheet("color: green;");
        m_paymentCodeDisplay->setText(m_paymentCode);
        m_notificationAddress->setText(m_notificationAddr);
        m_createButton->setEnabled(false);
        m_copyButton->setEnabled(true);
        m_qrButton->setEnabled(true);
    }
}

void PaymentCodeDialog::onCreatePaymentCode()
{
    if (!m_walletModel) return;

    QString error;
    if (m_walletModel->createPaymentCode(m_paymentCode, m_notificationAddr, error)) {
        m_hasPaymentCode = true;
        updatePaymentCodeDisplay();
        QMessageBox::information(this, tr("Success"),
            tr("Payment code generated successfully. You can now share it to receive payments."));
    } else {
        QMessageBox::warning(this, tr("Error"),
            tr("Failed to generate payment code: %1").arg(error));
    }
}

void PaymentCodeDialog::onCopyPaymentCode()
{
    if (!m_paymentCode.isEmpty()) {
        gui::CopyToClipboardWithAutoClear(m_paymentCode, 30000, this);
        m_statusLabel->setText(tr("Payment code copied to clipboard (auto-clears in 30s)"));
    }
}

void PaymentCodeDialog::onShowQR()
{
    if (m_paymentCode.isEmpty()) return;

    auto* dialog = new QRCodeDialog(this);
    dialog->setData(m_paymentCode);
    dialog->exec();
    delete dialog;
}

void PaymentCodeDialog::onAddContact()
{
    if (!m_walletModel) return;

    QString code = m_contactCodeInput->toPlainText().trimmed();
    if (code.isEmpty()) {
        m_contactStatus->setText(tr("Please enter a payment code"));
        m_contactStatus->setStyleSheet("color: red;");
        return;
    }

    QString label = m_contactLabel->text().trimmed();
    QString error;

    // Validate the payment code first
    if (!m_walletModel->validatePaymentCode(code, error)) {
        m_contactStatus->setText(tr("Invalid payment code: %1").arg(error));
        m_contactStatus->setStyleSheet("color: red;");
        return;
    }

    // Send notification transaction
    QString txid;
    if (!m_walletModel->sendPaymentCodeNotification(code, label, txid, error)) {
        m_contactStatus->setText(tr("Failed to send notification: %1").arg(error));
        m_contactStatus->setStyleSheet("color: red;");
        return;
    }

    // Success - show the transaction ID
    m_contactStatus->setText(tr("Notification sent! Transaction: %1").arg(txid.left(16) + "..."));
    m_contactStatus->setStyleSheet("color: green;");

    // Clear input fields
    m_contactCodeInput->clear();
    m_contactLabel->clear();

    // Refresh notifications list
    refreshNotifications();
}

void PaymentCodeDialog::onNotificationSelected(int row, int /*column*/)
{
    if (row < 0 || row >= m_notificationsTable->rowCount()) return;

    auto* item = m_notificationsTable->item(row, 3);  // Next Address column
    if (item) {
        QString address = item->text();
        gui::CopyToClipboardWithAutoClear(address, 30000, this);
        m_notificationsCount->setText(tr("Address copied (auto-clears in 30s): %1").arg(address));
    }
}
