// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/dialogs/encryptwalletdialog.h>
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

EncryptWalletDialog::EncryptWalletDialog(INodeInterface* nodeInterface, QWidget* parent)
    : QDialog(parent)
    , m_nodeInterface(nodeInterface)
{
    setWindowTitle(tr("Encrypt Wallet"));
    setMinimumWidth(450);
    setModal(true);

    setupUI();
    updateEncryptButton();

    LOG_DEBUG(logging::Category::WALLET, "EncryptWalletDialog opened");
}

void EncryptWalletDialog::setupUI()
{
    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setSpacing(16);
    mainLayout->setContentsMargins(24, 24, 24, 24);

    // Warning message at top
    m_warningLabel = new QLabel(this);
    m_warningLabel->setText(
        tr("<b>Warning:</b> Encrypting your wallet will protect your funds with a passphrase. "
           "If you forget your passphrase, you will <b>permanently lose access</b> to your coins.<br><br>"
           "Make sure to write down your passphrase and store it in a safe place."));
    m_warningLabel->setWordWrap(true);
    m_warningLabel->setStyleSheet(
        QString("QLabel { background-color: %1; color: %2; padding: 12px; border-radius: 6px; }")
        .arg(colors::WARNING_BG)
        .arg("#92400e"));
    mainLayout->addWidget(m_warningLabel);

    // Passphrase entry
    QGridLayout* formLayout = new QGridLayout();
    formLayout->setSpacing(12);
    formLayout->setColumnStretch(1, 1);

    QLabel* passLabel = new QLabel(tr("New Passphrase:"), this);
    formLayout->addWidget(passLabel, 0, 0);

    m_passphraseEdit = new QLineEdit(this);
    m_passphraseEdit->setEchoMode(QLineEdit::Password);
    m_passphraseEdit->setPlaceholderText(tr("Enter passphrase"));
    m_passphraseEdit->setMinimumHeight(36);
    connect(m_passphraseEdit, &QLineEdit::textChanged, this, &EncryptWalletDialog::onPassphraseChanged);
    formLayout->addWidget(m_passphraseEdit, 0, 1);

    QLabel* confirmLabel = new QLabel(tr("Confirm Passphrase:"), this);
    formLayout->addWidget(confirmLabel, 1, 0);

    m_confirmEdit = new QLineEdit(this);
    m_confirmEdit->setEchoMode(QLineEdit::Password);
    m_confirmEdit->setPlaceholderText(tr("Confirm passphrase"));
    m_confirmEdit->setMinimumHeight(36);
    connect(m_confirmEdit, &QLineEdit::textChanged, this, &EncryptWalletDialog::onPassphraseChanged);
    formLayout->addWidget(m_confirmEdit, 1, 1);

    mainLayout->addLayout(formLayout);

    // Show passphrase checkbox
    m_showPassphraseCheck = new QCheckBox(tr("Show passphrase"), this);
    connect(m_showPassphraseCheck, &QCheckBox::toggled, this, &EncryptWalletDialog::onToggleShowPassphrase);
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

    m_encryptButton = buttonBox->addButton(tr("Encrypt Wallet"), QDialogButtonBox::AcceptRole);
    m_encryptButton->setEnabled(false);
    m_encryptButton->setStyleSheet(
        QString("QPushButton { background-color: %1; color: white; padding: 8px 16px; border-radius: 4px; }"
                "QPushButton:disabled { background-color: #9ca3af; }"
                "QPushButton:hover:!disabled { background-color: %2; }")
        .arg(colors::PURPLE)
        .arg(colors::PURPLE_DARK));
    connect(m_encryptButton, &QPushButton::clicked, this, &EncryptWalletDialog::onEncryptClicked);

    mainLayout->addWidget(buttonBox);
}

void EncryptWalletDialog::onPassphraseChanged()
{
    updateEncryptButton();

    QString pass = m_passphraseEdit->text();
    QString confirm = m_confirmEdit->text();

    // Update strength indicator
    if (pass.isEmpty()) {
        m_strengthLabel->setText("");
    } else if (pass.length() < 8) {
        m_strengthLabel->setText(tr("Passphrase strength: <span style='color:%1'>Weak</span> (minimum 8 characters)")
            .arg(colors::COLOR_ERROR));
    } else if (pass.length() < 12) {
        m_strengthLabel->setText(tr("Passphrase strength: <span style='color:%1'>Fair</span>")
            .arg(colors::WARNING));
    } else {
        m_strengthLabel->setText(tr("Passphrase strength: <span style='color:%1'>Strong</span>")
            .arg(colors::SUCCESS));
    }

    // Update match indicator
    if (confirm.isEmpty()) {
        m_matchLabel->setText("");
    } else if (pass == confirm) {
        m_matchLabel->setText(tr("<span style='color:%1'>Passphrases match</span>")
            .arg(colors::SUCCESS));
    } else {
        m_matchLabel->setText(tr("<span style='color:%1'>Passphrases do not match</span>")
            .arg(colors::COLOR_ERROR));
    }
}

void EncryptWalletDialog::updateEncryptButton()
{
    m_encryptButton->setEnabled(validatePassphrase());
}

bool EncryptWalletDialog::validatePassphrase()
{
    QString pass = m_passphraseEdit->text();
    QString confirm = m_confirmEdit->text();

    // Must have at least 8 characters
    if (pass.length() < 8) {
        return false;
    }

    // Must match
    if (pass != confirm) {
        return false;
    }

    return true;
}

void EncryptWalletDialog::onEncryptClicked()
{
    if (!validatePassphrase()) {
        return;
    }

    QString passphrase = m_passphraseEdit->text();

    // Final confirmation
    QMessageBox::StandardButton reply = QMessageBox::warning(
        this,
        tr("Confirm Encryption"),
        tr("Are you sure you want to encrypt your wallet?\n\n"
           "Once encrypted, you will need to enter your passphrase to unlock "
           "the wallet before sending transactions.\n\n"
           "If you forget your passphrase, you will PERMANENTLY LOSE ACCESS to your funds."),
        QMessageBox::Yes | QMessageBox::No,
        QMessageBox::No);

    if (reply != QMessageBox::Yes) {
        return;
    }

    LOG_INFO(logging::Category::WALLET, "User initiated wallet encryption");

    // Attempt encryption
    if (!m_nodeInterface || !m_nodeInterface->HasWallet()) {
        LOG_ERROR(logging::Category::WALLET, "Encryption failed: No wallet available");
        QMessageBox::critical(this, tr("Error"), tr("No wallet is available."));
        return;
    }

    auto* walletMgr = m_nodeInterface->GetWalletManager();
    if (!walletMgr) {
        LOG_ERROR(logging::Category::WALLET, "Encryption failed: WalletManager unavailable");
        QMessageBox::critical(this, tr("Error"), tr("Wallet manager is not available."));
        return;
    }

    wallet::WalletError error = walletMgr->Encrypt(passphrase.toStdString());

    if (error == wallet::WalletError::OK) {
        LOG_INFO(logging::Category::WALLET, "Wallet encryption successful");
        m_success = true;

        QMessageBox::information(
            this,
            tr("Wallet Encrypted"),
            tr("Your wallet has been encrypted successfully.\n\n"
               "Remember to keep your passphrase safe. You will need it to unlock "
               "your wallet for sending transactions."));

        accept();
    } else {
        QString errorMsg;
        switch (error) {
            case wallet::WalletError::ENCRYPTION_ERROR:
                errorMsg = tr("Wallet is already encrypted or encryption failed.");
                break;
            case wallet::WalletError::LOCKED:
                errorMsg = tr("Wallet is locked. Please unlock it first.");
                break;
            case wallet::WalletError::INVALID_KEY:
                errorMsg = tr("Invalid passphrase provided.");
                break;
            case wallet::WalletError::DATABASE_ERROR:
                errorMsg = tr("Database error. Please check disk space and try again.");
                break;
            default:
                errorMsg = tr("An unexpected error occurred during encryption.");
                break;
        }

        LOG_ERROR(logging::Category::WALLET,
            logging::FormatLogMessage("Wallet encryption failed: %s", errorMsg.toStdString().c_str()));

        QMessageBox::critical(this, tr("Encryption Failed"), errorMsg);
    }
}

void EncryptWalletDialog::onToggleShowPassphrase(bool show)
{
    QLineEdit::EchoMode mode = show ? QLineEdit::Normal : QLineEdit::Password;
    m_passphraseEdit->setEchoMode(mode);
    m_confirmEdit->setEchoMode(mode);

    LOG_DEBUG(logging::Category::WALLET,
        logging::FormatLogMessage("Passphrase visibility toggled: %s", show ? "shown" : "hidden"));
}

} // namespace gui
