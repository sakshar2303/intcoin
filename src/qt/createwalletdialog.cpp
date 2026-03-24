// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/createwalletdialog.h>
#include <qt/guiconstants.h>
#include <qt/guiutil.h>
#include <qt/platformstyle.h>

#include <QCheckBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QTextEdit>
#include <QVBoxLayout>

namespace gui {

CreateWalletDialog::CreateWalletDialog(QWidget* parent)
    : QDialog(parent)
{
    SetupUI();
    CheckInputs();
}

void CreateWalletDialog::SetupUI()
{
    const PlatformStyle* style = PlatformStyle::Instance();

    setWindowTitle(tr("Create Wallet"));
    setMinimumWidth(450);

    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(style->Margin(), style->Margin(),
                                   style->Margin(), style->Margin());
    mainLayout->setSpacing(style->Spacing());

    // Title
    m_titleLabel = new QLabel(tr("Create a New Wallet"), this);
    QFont titleFont = m_titleLabel->font();
    titleFont.setPointSize(fonts::SIZE_TITLE);
    titleFont.setBold(true);
    m_titleLabel->setFont(titleFont);
    mainLayout->addWidget(m_titleLabel);

    // Description
    m_descriptionLabel = new QLabel(
        tr("Configure your new wallet. You can create multiple wallets for "
           "different purposes."), this);
    m_descriptionLabel->setWordWrap(true);
    m_descriptionLabel->setObjectName("secondaryLabel");
    mainLayout->addWidget(m_descriptionLabel);

    mainLayout->addSpacing(style->Spacing());

    // Form layout for inputs
    QFormLayout* formLayout = new QFormLayout();
    formLayout->setSpacing(style->Spacing());

    // Wallet name
    m_nameLabel = new QLabel(tr("Wallet Name:"), this);
    m_nameEdit = new QLineEdit(this);
    m_nameEdit->setPlaceholderText(tr("Enter wallet name"));
    connect(m_nameEdit, &QLineEdit::textChanged, this, &CreateWalletDialog::CheckInputs);
    formLayout->addRow(m_nameLabel, m_nameEdit);

    mainLayout->addLayout(formLayout);
    mainLayout->addSpacing(style->Spacing());

    // Options section
    QLabel* optionsLabel = new QLabel(tr("Options"), this);
    QFont optionsFont = optionsLabel->font();
    optionsFont.setBold(true);
    optionsLabel->setFont(optionsFont);
    mainLayout->addWidget(optionsLabel);

    // Encrypt wallet checkbox
    m_encryptWalletCheck = new QCheckBox(tr("Encrypt wallet"), this);
    m_encryptWalletCheck->setToolTip(
        tr("Encrypts the wallet with a passphrase. You will need to enter "
           "this passphrase to unlock the wallet for sending transactions."));
    connect(m_encryptWalletCheck, &QCheckBox::toggled,
            this, &CreateWalletDialog::OnEncryptWalletToggled);
    mainLayout->addWidget(m_encryptWalletCheck);

    // Passphrase fields (initially hidden)
    QWidget* passphraseWidget = new QWidget(this);
    QFormLayout* passLayout = new QFormLayout(passphraseWidget);
    passLayout->setContentsMargins(style->Margin() * 2, 0, 0, 0);

    m_passphraseLabel = new QLabel(tr("Passphrase:"), passphraseWidget);
    m_passphraseEdit = new QLineEdit(passphraseWidget);
    m_passphraseEdit->setEchoMode(QLineEdit::Password);
    connect(m_passphraseEdit, &QLineEdit::textChanged, this, &CreateWalletDialog::CheckInputs);
    passLayout->addRow(m_passphraseLabel, m_passphraseEdit);

    m_confirmLabel = new QLabel(tr("Confirm:"), passphraseWidget);
    m_confirmEdit = new QLineEdit(passphraseWidget);
    m_confirmEdit->setEchoMode(QLineEdit::Password);
    connect(m_confirmEdit, &QLineEdit::textChanged, this, &CreateWalletDialog::CheckInputs);
    passLayout->addRow(m_confirmLabel, m_confirmEdit);

    passphraseWidget->setVisible(false);
    m_encryptWalletCheck->setProperty("passphraseWidget", QVariant::fromValue(passphraseWidget));
    mainLayout->addWidget(passphraseWidget);

    // Disable private keys (watch-only)
    m_disablePrivateKeysCheck = new QCheckBox(tr("Disable private keys"), this);
    m_disablePrivateKeysCheck->setToolTip(
        tr("Creates a watch-only wallet that can monitor addresses but cannot "
           "spend. Useful for cold storage monitoring."));
    connect(m_disablePrivateKeysCheck, &QCheckBox::toggled,
            this, &CreateWalletDialog::OnDisablePrivateKeysToggled);
    mainLayout->addWidget(m_disablePrivateKeysCheck);

    // Make blank wallet
    m_makeBlankWalletCheck = new QCheckBox(tr("Make blank wallet"), this);
    m_makeBlankWalletCheck->setToolTip(
        tr("Creates a wallet without any keys. You can import keys later or "
           "use this as a watch-only wallet."));
    connect(m_makeBlankWalletCheck, &QCheckBox::toggled,
            this, &CreateWalletDialog::OnMakeBlankWalletToggled);
    mainLayout->addWidget(m_makeBlankWalletCheck);

    // External signer (hardware wallet)
    m_externalSignerCheck = new QCheckBox(tr("Use external signer (hardware wallet)"), this);
    m_externalSignerCheck->setToolTip(
        tr("Uses an external signing device like a hardware wallet. "
           "Requires compatible hardware wallet software."));
    m_externalSignerCheck->setVisible(false);  // Hidden unless signers available
    connect(m_externalSignerCheck, &QCheckBox::toggled,
            this, &CreateWalletDialog::OnExternalSignerToggled);
    mainLayout->addWidget(m_externalSignerCheck);

    mainLayout->addSpacing(style->Spacing());

    // Warning label
    m_warningLabel = new QLabel(this);
    m_warningLabel->setWordWrap(true);
    m_warningLabel->setStyleSheet(QString("color: %1; background-color: %2; padding: 8px; border-radius: 4px;")
        .arg(colors::WARNING).arg(colors::WARNING_BG));
    m_warningLabel->setVisible(false);
    mainLayout->addWidget(m_warningLabel);

    mainLayout->addStretch();

    // Buttons
    QHBoxLayout* buttonLayout = new QHBoxLayout();
    buttonLayout->addStretch();

    m_cancelButton = new QPushButton(tr("Cancel"), this);
    connect(m_cancelButton, &QPushButton::clicked, this, &QDialog::reject);
    buttonLayout->addWidget(m_cancelButton);

    m_createButton = new QPushButton(tr("Create"), this);
    m_createButton->setObjectName("primaryButton");
    m_createButton->setDefault(true);
    connect(m_createButton, &QPushButton::clicked, this, &CreateWalletDialog::accept);
    buttonLayout->addWidget(m_createButton);

    mainLayout->addLayout(buttonLayout);
}

QString CreateWalletDialog::walletName() const
{
    return m_nameEdit->text().trimmed();
}

bool CreateWalletDialog::isEncryptWalletChecked() const
{
    return m_encryptWalletCheck->isChecked();
}

bool CreateWalletDialog::isDisablePrivateKeysChecked() const
{
    return m_disablePrivateKeysCheck->isChecked();
}

bool CreateWalletDialog::isMakeBlankWalletChecked() const
{
    return m_makeBlankWalletCheck->isChecked();
}

QString CreateWalletDialog::getPassphrase() const
{
    return m_passphraseEdit->text();
}

void CreateWalletDialog::setSignersAvailable(bool available)
{
    m_signersAvailable = available;
    m_externalSignerCheck->setVisible(available);
}

bool CreateWalletDialog::isExternalSignerChecked() const
{
    return m_externalSignerCheck->isChecked();
}

void CreateWalletDialog::accept()
{
    if (!ValidateInputs()) {
        return;
    }
    QDialog::accept();
}

void CreateWalletDialog::OnEncryptWalletToggled(bool checked)
{
    QWidget* passphraseWidget = m_encryptWalletCheck->property("passphraseWidget").value<QWidget*>();
    if (passphraseWidget) {
        passphraseWidget->setVisible(checked);
    }

    if (!checked) {
        m_passphraseEdit->clear();
        m_confirmEdit->clear();
    }

    UpdateCheckboxStates();
    CheckInputs();
}

void CreateWalletDialog::OnDisablePrivateKeysToggled(bool checked)
{
    if (checked) {
        m_encryptWalletCheck->setChecked(false);
        m_encryptWalletCheck->setEnabled(false);
    } else {
        m_encryptWalletCheck->setEnabled(true);
    }

    UpdateCheckboxStates();
    CheckInputs();
}

void CreateWalletDialog::OnMakeBlankWalletToggled(bool checked)
{
    UpdateCheckboxStates();
    CheckInputs();
}

void CreateWalletDialog::OnExternalSignerToggled(bool checked)
{
    if (checked) {
        m_disablePrivateKeysCheck->setChecked(true);
        m_disablePrivateKeysCheck->setEnabled(false);
        m_makeBlankWalletCheck->setChecked(false);
        m_makeBlankWalletCheck->setEnabled(false);
    } else {
        m_disablePrivateKeysCheck->setEnabled(true);
        m_makeBlankWalletCheck->setEnabled(true);
    }

    UpdateCheckboxStates();
    CheckInputs();
}

void CreateWalletDialog::UpdateCheckboxStates()
{
    // Update warning messages based on selections
    QString warning;

    if (m_disablePrivateKeysCheck->isChecked()) {
        warning = tr("Warning: This wallet will be watch-only. You will not be "
                    "able to spend coins without importing private keys.");
    }

    if (m_makeBlankWalletCheck->isChecked()) {
        if (!warning.isEmpty()) warning += "\n\n";
        warning += tr("Note: This wallet will start empty. You will need to "
                     "import keys or create new addresses manually.");
    }

    m_warningLabel->setText(warning);
    m_warningLabel->setVisible(!warning.isEmpty());
}

void CreateWalletDialog::CheckInputs()
{
    bool valid = true;

    // Name is required
    if (walletName().isEmpty()) {
        valid = false;
    }

    // If encryption is enabled, passphrase must match
    if (m_encryptWalletCheck->isChecked()) {
        QString pass = m_passphraseEdit->text();
        QString confirm = m_confirmEdit->text();

        if (pass.isEmpty() || pass != confirm) {
            valid = false;
        }

        // Minimum passphrase length
        if (pass.length() < 8) {
            valid = false;
        }
    }

    m_createButton->setEnabled(valid);
}

bool CreateWalletDialog::ValidateInputs()
{
    if (walletName().isEmpty()) {
        QMessageBox::warning(this, tr("Invalid Name"),
            tr("Please enter a wallet name."));
        m_nameEdit->setFocus();
        return false;
    }

    if (m_encryptWalletCheck->isChecked()) {
        QString pass = m_passphraseEdit->text();
        QString confirm = m_confirmEdit->text();

        if (pass.isEmpty()) {
            QMessageBox::warning(this, tr("Passphrase Required"),
                tr("Please enter a passphrase for encryption."));
            m_passphraseEdit->setFocus();
            return false;
        }

        if (pass != confirm) {
            QMessageBox::warning(this, tr("Passphrase Mismatch"),
                tr("The passphrases do not match."));
            m_confirmEdit->setFocus();
            m_confirmEdit->selectAll();
            return false;
        }

        if (pass.length() < 8) {
            QMessageBox::warning(this, tr("Passphrase Too Short"),
                tr("The passphrase must be at least 8 characters."));
            m_passphraseEdit->setFocus();
            return false;
        }
    }

    return true;
}

} // namespace gui
