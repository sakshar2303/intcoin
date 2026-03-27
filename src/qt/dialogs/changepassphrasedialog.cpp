// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/dialogs/changepassphrasedialog.h>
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
#include <QVBoxLayout>

namespace gui {

ChangePassphraseDialog::ChangePassphraseDialog(INodeInterface* nodeInterface, QWidget* parent)
    : QDialog(parent)
    , m_nodeInterface(nodeInterface)
{
    setWindowTitle(tr("Change Passphrase"));
    setMinimumWidth(450);
    setModal(true);

    setupUI();
    updateChangeButton();

    LOG_DEBUG(logging::Category::WALLET, "ChangePassphraseDialog opened");
}

void ChangePassphraseDialog::setupUI()
{
    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setSpacing(16);
    mainLayout->setContentsMargins(24, 24, 24, 24);

    // Instructions
    QLabel* instructionsLabel = new QLabel(
        tr("Enter your current passphrase and choose a new passphrase to change the wallet encryption."),
        this);
    instructionsLabel->setWordWrap(true);
    mainLayout->addWidget(instructionsLabel);

    // Form layout
    QGridLayout* formLayout = new QGridLayout();
    formLayout->setSpacing(12);
    formLayout->setColumnStretch(1, 1);

    // Current passphrase
    QLabel* currentLabel = new QLabel(tr("Current Passphrase:"), this);
    formLayout->addWidget(currentLabel, 0, 0);

    m_currentPassphraseEdit = new QLineEdit(this);
    m_currentPassphraseEdit->setEchoMode(QLineEdit::Password);
    m_currentPassphraseEdit->setPlaceholderText(tr("Enter current passphrase"));
    m_currentPassphraseEdit->setMinimumHeight(36);
    connect(m_currentPassphraseEdit, &QLineEdit::textChanged, this, &ChangePassphraseDialog::onPassphraseChanged);
    formLayout->addWidget(m_currentPassphraseEdit, 0, 1);

    // New passphrase
    QLabel* newLabel = new QLabel(tr("New Passphrase:"), this);
    formLayout->addWidget(newLabel, 1, 0);

    m_newPassphraseEdit = new QLineEdit(this);
    m_newPassphraseEdit->setEchoMode(QLineEdit::Password);
    m_newPassphraseEdit->setPlaceholderText(tr("Enter new passphrase"));
    m_newPassphraseEdit->setMinimumHeight(36);
    connect(m_newPassphraseEdit, &QLineEdit::textChanged, this, &ChangePassphraseDialog::onPassphraseChanged);
    formLayout->addWidget(m_newPassphraseEdit, 1, 1);

    // Confirm new passphrase
    QLabel* confirmLabel = new QLabel(tr("Confirm New Passphrase:"), this);
    formLayout->addWidget(confirmLabel, 2, 0);

    m_confirmPassphraseEdit = new QLineEdit(this);
    m_confirmPassphraseEdit->setEchoMode(QLineEdit::Password);
    m_confirmPassphraseEdit->setPlaceholderText(tr("Confirm new passphrase"));
    m_confirmPassphraseEdit->setMinimumHeight(36);
    connect(m_confirmPassphraseEdit, &QLineEdit::textChanged, this, &ChangePassphraseDialog::onPassphraseChanged);
    formLayout->addWidget(m_confirmPassphraseEdit, 2, 1);

    mainLayout->addLayout(formLayout);

    // Show passphrase checkbox
    m_showPassphraseCheck = new QCheckBox(tr("Show passphrases"), this);
    connect(m_showPassphraseCheck, &QCheckBox::toggled, this, &ChangePassphraseDialog::onToggleShowPassphrase);
    mainLayout->addWidget(m_showPassphraseCheck);

    // Strength indicator
    m_strengthLabel = new QLabel(this);
    m_strengthLabel->setStyleSheet("QLabel { color: #6b7280; }");
    mainLayout->addWidget(m_strengthLabel);

    // Match indicator
    m_matchLabel = new QLabel(this);
    mainLayout->addWidget(m_matchLabel);

    mainLayout->addStretch();

    // Buttons
    QDialogButtonBox* buttonBox = new QDialogButtonBox(this);

    m_cancelButton = buttonBox->addButton(QDialogButtonBox::Cancel);
    connect(m_cancelButton, &QPushButton::clicked, this, &QDialog::reject);

    m_changeButton = buttonBox->addButton(tr("Change Passphrase"), QDialogButtonBox::AcceptRole);
    m_changeButton->setEnabled(false);
    m_changeButton->setStyleSheet(
        QString("QPushButton { background-color: %1; color: white; padding: 8px 16px; border-radius: 4px; }"
                "QPushButton:disabled { background-color: #9ca3af; }"
                "QPushButton:hover:!disabled { background-color: %2; }")
        .arg(colors::PURPLE)
        .arg(colors::PURPLE_DARK));
    connect(m_changeButton, &QPushButton::clicked, this, &ChangePassphraseDialog::onChangeClicked);

    mainLayout->addWidget(buttonBox);

    // Focus on current passphrase field
    m_currentPassphraseEdit->setFocus();
}

void ChangePassphraseDialog::onPassphraseChanged()
{
    updateChangeButton();

    QString newPass = m_newPassphraseEdit->text();
    QString confirm = m_confirmPassphraseEdit->text();

    // Update strength indicator
    if (newPass.isEmpty()) {
        m_strengthLabel->setText("");
    } else if (newPass.length() < 8) {
        m_strengthLabel->setText(tr("New passphrase strength: <span style='color:%1'>Weak</span> (minimum 8 characters)")
            .arg(colors::COLOR_ERROR));
    } else if (newPass.length() < 12) {
        m_strengthLabel->setText(tr("New passphrase strength: <span style='color:%1'>Fair</span>")
            .arg(colors::WARNING));
    } else {
        m_strengthLabel->setText(tr("New passphrase strength: <span style='color:%1'>Strong</span>")
            .arg(colors::SUCCESS));
    }

    // Update match indicator
    if (confirm.isEmpty()) {
        m_matchLabel->setText("");
    } else if (newPass == confirm) {
        m_matchLabel->setText(tr("<span style='color:%1'>New passphrases match</span>")
            .arg(colors::SUCCESS));
    } else {
        m_matchLabel->setText(tr("<span style='color:%1'>New passphrases do not match</span>")
            .arg(colors::COLOR_ERROR));
    }
}

void ChangePassphraseDialog::updateChangeButton()
{
    m_changeButton->setEnabled(validateInput());
}

bool ChangePassphraseDialog::validateInput()
{
    QString current = m_currentPassphraseEdit->text();
    QString newPass = m_newPassphraseEdit->text();
    QString confirm = m_confirmPassphraseEdit->text();

    // Current passphrase required
    if (current.isEmpty()) {
        return false;
    }

    // New passphrase must have at least 8 characters
    if (newPass.length() < 8) {
        return false;
    }

    // New passphrases must match
    if (newPass != confirm) {
        return false;
    }

    // New passphrase must be different from current
    if (newPass == current) {
        return false;
    }

    return true;
}

void ChangePassphraseDialog::onChangeClicked()
{
    if (!validateInput()) {
        return;
    }

    QString currentPassphrase = m_currentPassphraseEdit->text();
    QString newPassphrase = m_newPassphraseEdit->text();

    LOG_INFO(logging::Category::WALLET, "User initiated passphrase change");

    if (!m_nodeInterface || !m_nodeInterface->HasWallet()) {
        LOG_ERROR(logging::Category::WALLET, "Passphrase change failed: No wallet available");
        QMessageBox::critical(this, tr("Error"), tr("No wallet is available."));
        return;
    }

    auto* walletMgr = m_nodeInterface->GetWalletManager();
    if (!walletMgr) {
        LOG_ERROR(logging::Category::WALLET, "Passphrase change failed: WalletManager unavailable");
        QMessageBox::critical(this, tr("Error"), tr("Wallet manager is not available."));
        return;
    }

    wallet::WalletError error = walletMgr->ChangePassphrase(
        currentPassphrase.toStdString(),
        newPassphrase.toStdString());

    if (error == wallet::WalletError::OK) {
        LOG_INFO(logging::Category::WALLET, "Wallet passphrase changed successfully");
        m_success = true;

        QMessageBox::information(
            this,
            tr("Passphrase Changed"),
            tr("Your wallet passphrase has been changed successfully.\n\n"
               "Remember to update any backup records with the new passphrase."));

        accept();
    } else {
        QString errorMsg;
        switch (error) {
            case wallet::WalletError::INVALID_KEY:
                errorMsg = tr("Current passphrase is incorrect.");
                LOG_WARNING(logging::Category::WALLET, "Passphrase change failed: incorrect current passphrase");
                break;
            case wallet::WalletError::ENCRYPTION_ERROR:
                errorMsg = tr("Wallet is not encrypted or encryption error occurred.");
                LOG_WARNING(logging::Category::WALLET, "Passphrase change failed: encryption error");
                break;
            case wallet::WalletError::DATABASE_ERROR:
                errorMsg = tr("Database error. Wallet may not be open.");
                LOG_WARNING(logging::Category::WALLET, "Passphrase change failed: database error");
                break;
            default:
                errorMsg = tr("An unexpected error occurred.");
                LOG_ERROR(logging::Category::WALLET, "Passphrase change failed: unexpected error");
                break;
        }

        QMessageBox::warning(this, tr("Change Failed"), errorMsg);

        // Clear current passphrase and refocus
        m_currentPassphraseEdit->clear();
        m_currentPassphraseEdit->setFocus();
    }
}

void ChangePassphraseDialog::onToggleShowPassphrase(bool show)
{
    QLineEdit::EchoMode mode = show ? QLineEdit::Normal : QLineEdit::Password;
    m_currentPassphraseEdit->setEchoMode(mode);
    m_newPassphraseEdit->setEchoMode(mode);
    m_confirmPassphraseEdit->setEchoMode(mode);
}

} // namespace gui
