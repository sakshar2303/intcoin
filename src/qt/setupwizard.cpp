// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/setupwizard.h>
#include <qt/guiconstants.h>
#include <qt/platformstyle.h>

#include <wallet/walletmanager.h>
#include <wallet/bip39.h>

#include <QDir>
#include <QFont>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QStackedWidget>
#include <QTextEdit>
#include <QVBoxLayout>

namespace gui {

SetupWizard::SetupWizard(QWidget* parent)
    : QDialog(parent)
{
    setWindowTitle(tr("INTcoin Wallet Setup"));
    setMinimumSize(500, 400);
    setModal(true);

    m_stack = new QStackedWidget(this);

    setupWelcomePage();
    setupCreatePage();
    setupRestorePage();

    QVBoxLayout* layout = new QVBoxLayout(this);
    layout->addWidget(m_stack);
    setLayout(layout);
}

void SetupWizard::setupWelcomePage()
{
    QWidget* page = new QWidget();
    QVBoxLayout* layout = new QVBoxLayout(page);
    layout->setSpacing(20);

    // Title
    QLabel* title = new QLabel(tr("Welcome to INTcoin"));
    QFont titleFont = title->font();
    titleFont.setPointSize(24);
    titleFont.setBold(true);
    title->setFont(titleFont);
    title->setAlignment(Qt::AlignCenter);
    layout->addWidget(title);

    // Subtitle
    QLabel* subtitle = new QLabel(tr("Post-Quantum Cryptocurrency Wallet"));
    subtitle->setAlignment(Qt::AlignCenter);
    layout->addWidget(subtitle);

    layout->addStretch();

    // Description
    QLabel* desc = new QLabel(tr(
        "Choose how to set up your wallet:\n\n"
        "Create New Wallet - Generate a new wallet with a 24-word recovery phrase\n\n"
        "Restore Wallet - Recover an existing wallet using your recovery phrase"
    ));
    desc->setWordWrap(true);
    layout->addWidget(desc);

    layout->addStretch();

    // Buttons
    QHBoxLayout* btnLayout = new QHBoxLayout();

    m_createBtn = new QPushButton(tr("Create New Wallet"));
    m_createBtn->setMinimumHeight(40);
    connect(m_createBtn, &QPushButton::clicked, this, &SetupWizard::onCreateWallet);
    btnLayout->addWidget(m_createBtn);

    m_restoreBtn = new QPushButton(tr("Restore Wallet"));
    m_restoreBtn->setMinimumHeight(40);
    connect(m_restoreBtn, &QPushButton::clicked, this, &SetupWizard::onRestoreWallet);
    btnLayout->addWidget(m_restoreBtn);

    layout->addLayout(btnLayout);

    m_stack->addWidget(page);
}

void SetupWizard::setupCreatePage()
{
    QWidget* page = new QWidget();
    QVBoxLayout* layout = new QVBoxLayout(page);
    layout->setSpacing(15);

    // Title
    QLabel* title = new QLabel(tr("Your Recovery Phrase"));
    QFont titleFont = title->font();
    titleFont.setPointSize(18);
    titleFont.setBold(true);
    title->setFont(titleFont);
    layout->addWidget(title);

    // Warning
    QLabel* warning = new QLabel(tr(
        "IMPORTANT: Write down these 24 words in order and store them safely.\n"
        "This is the ONLY way to recover your wallet. Never share these words."
    ));
    warning->setWordWrap(true);
    warning->setStyleSheet("color: #ff6b6b; font-weight: bold;");
    layout->addWidget(warning);

    // Mnemonic display
    m_mnemonicDisplay = new QTextEdit();
    m_mnemonicDisplay->setReadOnly(true);
    m_mnemonicDisplay->setMinimumHeight(120);
    QFont monoFont("Courier");
    monoFont.setPointSize(14);
    m_mnemonicDisplay->setFont(monoFont);
    layout->addWidget(m_mnemonicDisplay);

    layout->addStretch();

    // Buttons
    QHBoxLayout* btnLayout = new QHBoxLayout();

    QPushButton* backBtn = new QPushButton(tr("Back"));
    connect(backBtn, &QPushButton::clicked, this, &SetupWizard::onBack);
    btnLayout->addWidget(backBtn);

    btnLayout->addStretch();

    m_confirmBtn = new QPushButton(tr("I Have Written It Down"));
    m_confirmBtn->setMinimumHeight(40);
    connect(m_confirmBtn, &QPushButton::clicked, this, &SetupWizard::onMnemonicConfirmed);
    btnLayout->addWidget(m_confirmBtn);

    layout->addLayout(btnLayout);

    m_stack->addWidget(page);
}

void SetupWizard::setupRestorePage()
{
    QWidget* page = new QWidget();
    QVBoxLayout* layout = new QVBoxLayout(page);
    layout->setSpacing(15);

    // Title
    QLabel* title = new QLabel(tr("Restore From Recovery Phrase"));
    QFont titleFont = title->font();
    titleFont.setPointSize(18);
    titleFont.setBold(true);
    title->setFont(titleFont);
    layout->addWidget(title);

    // Instructions
    QLabel* instructions = new QLabel(tr(
        "Enter your 24-word recovery phrase below.\n"
        "Separate each word with a space."
    ));
    instructions->setWordWrap(true);
    layout->addWidget(instructions);

    // Mnemonic input
    m_mnemonicInput = new QTextEdit();
    m_mnemonicInput->setMinimumHeight(120);
    m_mnemonicInput->setPlaceholderText(tr("Enter your 24 words here..."));
    QFont monoFont("Courier");
    monoFont.setPointSize(14);
    m_mnemonicInput->setFont(monoFont);
    layout->addWidget(m_mnemonicInput);

    layout->addStretch();

    // Buttons
    QHBoxLayout* btnLayout = new QHBoxLayout();

    QPushButton* backBtn = new QPushButton(tr("Back"));
    connect(backBtn, &QPushButton::clicked, this, &SetupWizard::onBack);
    btnLayout->addWidget(backBtn);

    btnLayout->addStretch();

    m_restoreConfirmBtn = new QPushButton(tr("Restore Wallet"));
    m_restoreConfirmBtn->setMinimumHeight(40);
    connect(m_restoreConfirmBtn, &QPushButton::clicked, this, &SetupWizard::onRestoreConfirmed);
    btnLayout->addWidget(m_restoreConfirmBtn);

    layout->addLayout(btnLayout);

    m_stack->addWidget(page);
}

void SetupWizard::onCreateWallet()
{
    QString mnemonic;
    if (!createWallet(mnemonic)) {
        QMessageBox::critical(this, tr("Error"),
            tr("Failed to create wallet. Please try again."));
        return;
    }

    m_mnemonic = mnemonic;
    m_mnemonicDisplay->setText(mnemonic);
    m_stack->setCurrentIndex(1);  // Show create page
}

void SetupWizard::onRestoreWallet()
{
    m_mnemonicInput->clear();
    m_stack->setCurrentIndex(2);  // Show restore page
}

void SetupWizard::onMnemonicConfirmed()
{
    QMessageBox::StandardButton reply = QMessageBox::question(this,
        tr("Confirm"),
        tr("Have you written down your recovery phrase and stored it safely?\n\n"
           "You will NOT be able to see these words again."),
        QMessageBox::Yes | QMessageBox::No);

    if (reply == QMessageBox::Yes) {
        accept();  // Close dialog with success
    }
}

void SetupWizard::onRestoreConfirmed()
{
    QString mnemonic = m_mnemonicInput->toPlainText().simplified();

    // Validate word count
    QStringList words = mnemonic.split(' ', Qt::SkipEmptyParts);
    if (words.size() != 24) {
        QMessageBox::warning(this, tr("Invalid Phrase"),
            tr("Please enter exactly 24 words."));
        return;
    }

    if (!restoreWallet(mnemonic)) {
        QMessageBox::critical(this, tr("Error"),
            tr("Failed to restore wallet. Please check your recovery phrase."));
        return;
    }

    m_mnemonic = mnemonic;
    QMessageBox::information(this, tr("Success"),
        tr("Wallet restored successfully!"));
    accept();
}

void SetupWizard::onBack()
{
    m_stack->setCurrentIndex(0);  // Back to welcome
}

bool SetupWizard::createWallet(QString& mnemonic)
{
    // Create wallet directory
    QDir walletDir(m_dataDir + "/wallets/default");
    if (!walletDir.mkpath(".")) {
        return false;
    }

    // Generate entropy and mnemonic
    auto entropy = wallet::bip39::GenerateEntropy(32);  // 256 bits for 24 words
    std::string mnemonicStr = wallet::bip39::EntropyToMnemonic(entropy);
    if (mnemonicStr.empty()) {
        return false;
    }

    // Create wallet from mnemonic
    wallet::WalletManager manager;
    wallet::WalletError err = manager.CreateFromMnemonic(
        walletDir.absolutePath().toStdString(),
        mnemonicStr,
        ""  // No passphrase
    );

    if (err != wallet::WalletError::OK) {
        return false;
    }

    mnemonic = QString::fromStdString(mnemonicStr);
    return true;
}

bool SetupWizard::restoreWallet(const QString& mnemonic)
{
    // Validate mnemonic
    if (!wallet::bip39::ValidateMnemonic(mnemonic.toStdString())) {
        return false;
    }

    // Create wallet directory
    QDir walletDir(m_dataDir + "/wallets/default");
    if (!walletDir.mkpath(".")) {
        return false;
    }

    // Create wallet from mnemonic
    wallet::WalletManager manager;
    wallet::WalletError err = manager.CreateFromMnemonic(
        walletDir.absolutePath().toStdString(),
        mnemonic.toStdString(),
        ""  // No passphrase
    );

    return err == wallet::WalletError::OK;
}

} // namespace gui
