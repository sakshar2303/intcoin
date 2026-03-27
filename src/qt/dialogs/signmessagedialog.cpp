// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/dialogs/signmessagedialog.h>
#include <qt/guiconstants.h>
#include <qt/guiutil.h>
#include <qt/nodeinterface.h>

#include <wallet/walletmanager.h>
#include <util/logging.h>

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace gui {

SignMessageDialog::SignMessageDialog(INodeInterface* nodeInterface, QWidget* parent)
    : QDialog(parent)
    , m_nodeInterface(nodeInterface)
{
    setWindowTitle(tr("Sign Message"));
    setMinimumSize(500, 400);
    setupUI();
    refreshAddresses();
}

void SignMessageDialog::setupUI()
{
    QVBoxLayout* mainLayout = new QVBoxLayout(this);

    // Description
    QLabel* descLabel = new QLabel(
        tr("Sign a message to prove you own an INTcoin address. "
           "The signature can be verified by anyone."), this);
    descLabel->setWordWrap(true);
    mainLayout->addWidget(descLabel);

    mainLayout->addSpacing(12);

    // Sign group
    QGroupBox* signGroup = new QGroupBox(tr("Sign Message"), this);
    QFormLayout* signLayout = new QFormLayout(signGroup);

    m_addressCombo = new QComboBox(this);
    m_addressCombo->setEditable(false);
    m_addressCombo->setMinimumWidth(350);
    signLayout->addRow(tr("Address:"), m_addressCombo);

    m_messageEdit = new QPlainTextEdit(this);
    m_messageEdit->setPlaceholderText(tr("Enter the message you want to sign..."));
    m_messageEdit->setMinimumHeight(100);
    signLayout->addRow(tr("Message:"), m_messageEdit);

    mainLayout->addWidget(signGroup);

    // Sign button
    QHBoxLayout* signBtnLayout = new QHBoxLayout();
    signBtnLayout->addStretch();
    QPushButton* signBtn = new QPushButton(tr("Sign Message"), this);
    signBtn->setStyleSheet(
        QString("QPushButton { background-color: %1; color: white; padding: 8px 24px; "
                "font-weight: bold; border-radius: 4px; }").arg(colors::PURPLE));
    connect(signBtn, &QPushButton::clicked, this, &SignMessageDialog::onSign);
    signBtnLayout->addWidget(signBtn);
    signBtnLayout->addStretch();
    mainLayout->addLayout(signBtnLayout);

    mainLayout->addSpacing(12);

    // Signature output
    QGroupBox* outputGroup = new QGroupBox(tr("Signature"), this);
    QVBoxLayout* outputLayout = new QVBoxLayout(outputGroup);

    m_signatureEdit = new QLineEdit(this);
    m_signatureEdit->setReadOnly(true);
    m_signatureEdit->setFont(GetMonospaceFont());
    m_signatureEdit->setPlaceholderText(tr("Signature will appear here..."));
    outputLayout->addWidget(m_signatureEdit);

    QHBoxLayout* copyLayout = new QHBoxLayout();
    QPushButton* copyBtn = new QPushButton(tr("Copy Signature"), this);
    connect(copyBtn, &QPushButton::clicked, this, &SignMessageDialog::onCopySignature);
    copyLayout->addWidget(copyBtn);
    copyLayout->addStretch();
    outputLayout->addLayout(copyLayout);

    mainLayout->addWidget(outputGroup);

    mainLayout->addStretch();

    // Buttons
    QHBoxLayout* buttonLayout = new QHBoxLayout();
    QPushButton* clearBtn = new QPushButton(tr("Clear"), this);
    connect(clearBtn, &QPushButton::clicked, this, &SignMessageDialog::onClear);
    buttonLayout->addWidget(clearBtn);
    buttonLayout->addStretch();
    QPushButton* closeBtn = new QPushButton(tr("Close"), this);
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::accept);
    buttonLayout->addWidget(closeBtn);
    mainLayout->addLayout(buttonLayout);
}

void SignMessageDialog::refreshAddresses()
{
    m_addressCombo->clear();

    if (!m_nodeInterface || !m_nodeInterface->HasWallet()) return;

    auto addresses = m_nodeInterface->ListAddresses();
    for (const auto& addr : addresses) {
        QString display = QString::fromStdString(addr.address);
        if (!addr.label.empty()) {
            display = QString("%1 (%2)").arg(display).arg(QString::fromStdString(addr.label));
        }
        m_addressCombo->addItem(display, QString::fromStdString(addr.address));
    }
}

void SignMessageDialog::setAddress(const QString& address)
{
    int idx = m_addressCombo->findData(address);
    if (idx >= 0) {
        m_addressCombo->setCurrentIndex(idx);
    }
}

void SignMessageDialog::onSign()
{
    QString address = m_addressCombo->currentData().toString();
    QString message = m_messageEdit->toPlainText();

    if (address.isEmpty()) {
        QMessageBox::warning(this, tr("Error"),
            tr("Please select an address."));
        return;
    }

    if (message.isEmpty()) {
        QMessageBox::warning(this, tr("Error"),
            tr("Please enter a message to sign."));
        return;
    }

    if (!m_nodeInterface || !m_nodeInterface->HasWallet()) {
        QMessageBox::critical(this, tr("Error"),
            tr("No wallet is loaded."));
        return;
    }

    // Check if wallet is locked
    if (m_nodeInterface->GetWalletState() == wallet::WalletState::LOCKED) {
        QMessageBox::warning(this, tr("Wallet Locked"),
            tr("Please unlock your wallet to sign messages."));
        return;
    }

    try {
        std::string signature = m_nodeInterface->SignMessage(
            address.toStdString(),
            message.toStdString());

        if (signature.empty()) {
            QMessageBox::critical(this, tr("Error"),
                tr("Failed to sign message. The address may not be in your wallet."));
            return;
        }

        m_signatureEdit->setText(QString::fromStdString(signature));

        LOG_DEBUG(logging::Category::WALLET,
            logging::FormatLogMessage("Message signed with address: %s",
                address.toStdString().c_str()));

    } catch (const std::exception& e) {
        LOG_ERROR(logging::Category::WALLET,
            logging::FormatLogMessage("Message signing failed: %s", e.what()));
        QMessageBox::critical(this, tr("Error"),
            tr("Failed to sign message:\n%1").arg(QString::fromStdString(e.what())));
    }
}

void SignMessageDialog::onCopySignature()
{
    QString signature = m_signatureEdit->text();
    if (!signature.isEmpty()) {
        QApplication::clipboard()->setText(signature);
    }
}

void SignMessageDialog::onClear()
{
    m_messageEdit->clear();
    m_signatureEdit->clear();
}

} // namespace gui
