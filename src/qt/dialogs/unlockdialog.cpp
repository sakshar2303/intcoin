// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/dialogs/unlockdialog.h>
#include <qt/guiconstants.h>
#include <qt/guiutil.h>
#include <qt/nodeinterface.h>

#include <wallet/walletmanager.h>
#include <util/logging.h>

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

namespace gui {

UnlockDialog::UnlockDialog(INodeInterface* nodeInterface, bool forSendingOnly, QWidget* parent)
    : QDialog(parent)
    , m_nodeInterface(nodeInterface)
    , m_forSendingOnly(forSendingOnly)
{
    setWindowTitle(tr("Unlock Wallet"));
    setMinimumWidth(400);
    setModal(true);

    setupUI();

    LOG_DEBUG(logging::Category::WALLET,
        logging::FormatLogMessage("UnlockDialog opened (forSendingOnly=%s)",
            forSendingOnly ? "true" : "false"));
}

void UnlockDialog::setupUI()
{
    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setSpacing(16);
    mainLayout->setContentsMargins(24, 24, 24, 24);

    // Message
    m_messageLabel = new QLabel(this);
    if (m_forSendingOnly) {
        m_messageLabel->setText(
            tr("Enter your passphrase to unlock the wallet for this transaction."));
    } else {
        m_messageLabel->setText(
            tr("Enter your passphrase to unlock the wallet."));
    }
    m_messageLabel->setWordWrap(true);
    mainLayout->addWidget(m_messageLabel);

    // Passphrase entry
    QGridLayout* formLayout = new QGridLayout();
    formLayout->setSpacing(12);
    formLayout->setColumnStretch(1, 1);

    QLabel* passLabel = new QLabel(tr("Passphrase:"), this);
    formLayout->addWidget(passLabel, 0, 0);

    m_passphraseEdit = new QLineEdit(this);
    m_passphraseEdit->setEchoMode(QLineEdit::Password);
    m_passphraseEdit->setPlaceholderText(tr("Enter wallet passphrase"));
    m_passphraseEdit->setMinimumHeight(36);
    connect(m_passphraseEdit, &QLineEdit::textChanged, this, &UnlockDialog::onPassphraseChanged);
    connect(m_passphraseEdit, &QLineEdit::returnPressed, this, &UnlockDialog::onUnlockClicked);
    formLayout->addWidget(m_passphraseEdit, 0, 1);

    if (!m_forSendingOnly) {
        // Timeout option (only for general unlock)
        QLabel* timeoutLabel = new QLabel(tr("Unlock for (seconds):"), this);
        formLayout->addWidget(timeoutLabel, 1, 0);

        m_timeoutSpinBox = new QSpinBox(this);
        m_timeoutSpinBox->setRange(0, 999999);
        m_timeoutSpinBox->setValue(0);
        m_timeoutSpinBox->setSpecialValueText(tr("Unlimited"));
        m_timeoutSpinBox->setToolTip(tr("0 = stay unlocked until manually locked or wallet closes"));
        formLayout->addWidget(m_timeoutSpinBox, 1, 1);
    }

    mainLayout->addLayout(formLayout);

    // Show passphrase checkbox
    m_showPassphraseCheck = new QCheckBox(tr("Show passphrase"), this);
    connect(m_showPassphraseCheck, &QCheckBox::toggled, this, &UnlockDialog::onToggleShowPassphrase);
    mainLayout->addWidget(m_showPassphraseCheck);

    mainLayout->addStretch();

    // Buttons
    QDialogButtonBox* buttonBox = new QDialogButtonBox(this);

    m_cancelButton = buttonBox->addButton(QDialogButtonBox::Cancel);
    connect(m_cancelButton, &QPushButton::clicked, this, &QDialog::reject);

    m_unlockButton = buttonBox->addButton(tr("Unlock"), QDialogButtonBox::AcceptRole);
    m_unlockButton->setEnabled(false);
    m_unlockButton->setStyleSheet(
        QString("QPushButton { background-color: %1; color: white; padding: 8px 16px; border-radius: 4px; }"
                "QPushButton:disabled { background-color: #9ca3af; }"
                "QPushButton:hover:!disabled { background-color: %2; }")
        .arg(colors::PURPLE)
        .arg(colors::PURPLE_DARK));
    connect(m_unlockButton, &QPushButton::clicked, this, &UnlockDialog::onUnlockClicked);

    mainLayout->addWidget(buttonBox);

    // Focus on passphrase field
    m_passphraseEdit->setFocus();
}

void UnlockDialog::onPassphraseChanged()
{
    m_unlockButton->setEnabled(!m_passphraseEdit->text().isEmpty());
}

void UnlockDialog::onUnlockClicked()
{
    QString passphrase = m_passphraseEdit->text();

    if (passphrase.isEmpty()) {
        return;
    }

    LOG_DEBUG(logging::Category::WALLET, "Attempting wallet unlock");

    if (!m_nodeInterface || !m_nodeInterface->HasWallet()) {
        LOG_ERROR(logging::Category::WALLET, "Unlock failed: No wallet available");
        QMessageBox::critical(this, tr("Error"), tr("No wallet is available."));
        return;
    }

    auto* walletMgr = m_nodeInterface->GetWalletManager();
    if (!walletMgr) {
        LOG_ERROR(logging::Category::WALLET, "Unlock failed: WalletManager unavailable");
        QMessageBox::critical(this, tr("Error"), tr("Wallet manager is not available."));
        return;
    }

    wallet::WalletError error = walletMgr->Unlock(passphrase.toStdString());

    if (error == wallet::WalletError::OK) {
        LOG_INFO(logging::Category::WALLET, "Wallet unlocked successfully");
        m_success = true;
        accept();
    } else {
        QString errorMsg;
        switch (error) {
            case wallet::WalletError::INVALID_KEY:
                errorMsg = tr("Incorrect passphrase. Please try again.");
                LOG_WARNING(logging::Category::WALLET, "Wallet unlock failed: incorrect passphrase");
                break;
            case wallet::WalletError::ENCRYPTION_ERROR:
                errorMsg = tr("Encryption error during unlock.");
                LOG_WARNING(logging::Category::WALLET, "Wallet unlock failed: encryption error");
                break;
            case wallet::WalletError::DATABASE_ERROR:
                errorMsg = tr("Database error. Wallet may not be open.");
                LOG_WARNING(logging::Category::WALLET, "Wallet unlock failed: database error");
                break;
            default:
                errorMsg = tr("An unexpected error occurred.");
                LOG_ERROR(logging::Category::WALLET, "Wallet unlock failed: unexpected error");
                break;
        }

        QMessageBox::warning(this, tr("Unlock Failed"), errorMsg);

        // Clear passphrase and refocus
        m_passphraseEdit->clear();
        m_passphraseEdit->setFocus();
    }
}

void UnlockDialog::onToggleShowPassphrase(bool show)
{
    m_passphraseEdit->setEchoMode(show ? QLineEdit::Normal : QLineEdit::Password);
}

} // namespace gui
