// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/signverifymessagedialog.h>
#include <qt/addressbookpage.h>
#include <qt/addresstablemodel.h>
#include <qt/guiconstants.h>
#include <qt/guiutil.h>
#include <qt/platformstyle.h>
#include <qt/walletmodel.h>

#include <QApplication>
#include <QClipboard>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTabWidget>
#include <QTextEdit>
#include <QVBoxLayout>

namespace gui {

SignVerifyMessageDialog::SignVerifyMessageDialog(QWidget* parent)
    : QDialog(parent)
    , m_addressModel(nullptr)
{
    SetupUI();
}

SignVerifyMessageDialog::~SignVerifyMessageDialog() = default;

void SignVerifyMessageDialog::SetupUI()
{
    setWindowTitle(tr("Sign/Verify Message"));
    setMinimumSize(600, 500);

    QVBoxLayout* mainLayout = new QVBoxLayout(this);

    m_tabWidget = new QTabWidget(this);
    mainLayout->addWidget(m_tabWidget);

    SetupSignTab();
    SetupVerifyTab();

    // Close button
    QHBoxLayout* buttonLayout = new QHBoxLayout();
    buttonLayout->addStretch();
    QPushButton* closeButton = new QPushButton(tr("Close"), this);
    connect(closeButton, &QPushButton::clicked, this, &QDialog::accept);
    buttonLayout->addWidget(closeButton);
    mainLayout->addLayout(buttonLayout);
}

void SignVerifyMessageDialog::SetupSignTab()
{
    m_signTab = new QWidget(this);
    QVBoxLayout* layout = new QVBoxLayout(m_signTab);
    layout->setSpacing(12);

    // Description
    QLabel* description = new QLabel(tr(
        "Sign a message with your INTcoin address to prove ownership. "
        "Note: INTcoin uses ML-DSA-87 (Dilithium5) signatures which are larger than traditional signatures."
    ), m_signTab);
    description->setWordWrap(true);
    description->setStyleSheet("color: #a0a0a0;");
    layout->addWidget(description);

    // Address
    QHBoxLayout* addressLayout = new QHBoxLayout();
    QLabel* addressLabel = new QLabel(tr("Address:"), m_signTab);
    addressLabel->setFixedWidth(80);
    addressLayout->addWidget(addressLabel);

    m_signAddressEdit = new QLineEdit(m_signTab);
    m_signAddressEdit->setPlaceholderText(tr("Enter an INTcoin address (e.g., int1q...)"));
    connect(m_signAddressEdit, &QLineEdit::textChanged, this, &SignVerifyMessageDialog::UpdateSignUI);
    addressLayout->addWidget(m_signAddressEdit);

    m_addressBookSignButton = new QPushButton(tr("..."), m_signTab);
    m_addressBookSignButton->setFixedWidth(30);
    m_addressBookSignButton->setToolTip(tr("Choose from address book"));
    connect(m_addressBookSignButton, &QPushButton::clicked, this, &SignVerifyMessageDialog::OnAddressBookSignClicked);
    addressLayout->addWidget(m_addressBookSignButton);

    layout->addLayout(addressLayout);

    // Message
    QLabel* messageLabel = new QLabel(tr("Message:"), m_signTab);
    layout->addWidget(messageLabel);

    m_signMessageEdit = new QTextEdit(m_signTab);
    m_signMessageEdit->setPlaceholderText(tr("Enter the message you want to sign"));
    m_signMessageEdit->setMaximumHeight(100);
    connect(m_signMessageEdit, &QTextEdit::textChanged, this, &SignVerifyMessageDialog::UpdateSignUI);
    layout->addWidget(m_signMessageEdit);

    // Signature output
    QLabel* signatureLabel = new QLabel(tr("Signature:"), m_signTab);
    layout->addWidget(signatureLabel);

    m_signatureEdit = new QTextEdit(m_signTab);
    m_signatureEdit->setReadOnly(true);
    m_signatureEdit->setPlaceholderText(tr("Signature will appear here after signing"));
    m_signatureEdit->setStyleSheet("font-family: monospace; font-size: 10pt;");
    layout->addWidget(m_signatureEdit);

    // Status
    m_signStatusLabel = new QLabel(m_signTab);
    m_signStatusLabel->setWordWrap(true);
    layout->addWidget(m_signStatusLabel);

    // Buttons
    QHBoxLayout* buttonLayout = new QHBoxLayout();

    m_signButton = new QPushButton(tr("Sign Message"), m_signTab);
    m_signButton->setStyleSheet(QString(
        "QPushButton { background: %1; color: white; border: none; border-radius: 6px; padding: 10px 20px; }"
        "QPushButton:hover { background: %2; }"
        "QPushButton:disabled { background: #555; }"
    ).arg(colors::PURPLE, colors::CYAN));
    connect(m_signButton, &QPushButton::clicked, this, &SignVerifyMessageDialog::OnSignButtonClicked);
    buttonLayout->addWidget(m_signButton);

    m_copySignatureButton = new QPushButton(tr("Copy Signature"), m_signTab);
    m_copySignatureButton->setEnabled(false);
    connect(m_copySignatureButton, &QPushButton::clicked, this, &SignVerifyMessageDialog::OnCopySignatureClicked);
    buttonLayout->addWidget(m_copySignatureButton);

    buttonLayout->addStretch();

    m_clearSignButton = new QPushButton(tr("Clear"), m_signTab);
    connect(m_clearSignButton, &QPushButton::clicked, this, &SignVerifyMessageDialog::OnClearSignClicked);
    buttonLayout->addWidget(m_clearSignButton);

    layout->addLayout(buttonLayout);

    m_tabWidget->addTab(m_signTab, tr("Sign Message"));
    UpdateSignUI();
}

void SignVerifyMessageDialog::SetupVerifyTab()
{
    m_verifyTab = new QWidget(this);
    QVBoxLayout* layout = new QVBoxLayout(m_verifyTab);
    layout->setSpacing(12);

    // Description
    QLabel* description = new QLabel(tr(
        "Verify a signed message to confirm it was created by the owner of an INTcoin address."
    ), m_verifyTab);
    description->setWordWrap(true);
    description->setStyleSheet("color: #a0a0a0;");
    layout->addWidget(description);

    // Address
    QHBoxLayout* addressLayout = new QHBoxLayout();
    QLabel* addressLabel = new QLabel(tr("Address:"), m_verifyTab);
    addressLabel->setFixedWidth(80);
    addressLayout->addWidget(addressLabel);

    m_verifyAddressEdit = new QLineEdit(m_verifyTab);
    m_verifyAddressEdit->setPlaceholderText(tr("Enter the signer's INTcoin address"));
    connect(m_verifyAddressEdit, &QLineEdit::textChanged, this, &SignVerifyMessageDialog::UpdateVerifyUI);
    addressLayout->addWidget(m_verifyAddressEdit);

    m_addressBookVerifyButton = new QPushButton(tr("..."), m_verifyTab);
    m_addressBookVerifyButton->setFixedWidth(30);
    m_addressBookVerifyButton->setToolTip(tr("Choose from address book"));
    connect(m_addressBookVerifyButton, &QPushButton::clicked, this, &SignVerifyMessageDialog::OnAddressBookVerifyClicked);
    addressLayout->addWidget(m_addressBookVerifyButton);

    layout->addLayout(addressLayout);

    // Message
    QLabel* messageLabel = new QLabel(tr("Message:"), m_verifyTab);
    layout->addWidget(messageLabel);

    m_verifyMessageEdit = new QTextEdit(m_verifyTab);
    m_verifyMessageEdit->setPlaceholderText(tr("Enter the signed message"));
    m_verifyMessageEdit->setMaximumHeight(100);
    connect(m_verifyMessageEdit, &QTextEdit::textChanged, this, &SignVerifyMessageDialog::UpdateVerifyUI);
    layout->addWidget(m_verifyMessageEdit);

    // Signature input
    QLabel* signatureLabel = new QLabel(tr("Signature:"), m_verifyTab);
    layout->addWidget(signatureLabel);

    m_verifySignatureEdit = new QTextEdit(m_verifyTab);
    m_verifySignatureEdit->setPlaceholderText(tr("Enter the signature to verify"));
    m_verifySignatureEdit->setStyleSheet("font-family: monospace; font-size: 10pt;");
    connect(m_verifySignatureEdit, &QTextEdit::textChanged, this, &SignVerifyMessageDialog::UpdateVerifyUI);
    layout->addWidget(m_verifySignatureEdit);

    // Status
    m_verifyStatusLabel = new QLabel(m_verifyTab);
    m_verifyStatusLabel->setWordWrap(true);
    layout->addWidget(m_verifyStatusLabel);

    // Buttons
    QHBoxLayout* buttonLayout = new QHBoxLayout();

    m_verifyButton = new QPushButton(tr("Verify Message"), m_verifyTab);
    m_verifyButton->setStyleSheet(QString(
        "QPushButton { background: %1; color: white; border: none; border-radius: 6px; padding: 10px 20px; }"
        "QPushButton:hover { background: %2; }"
        "QPushButton:disabled { background: #555; }"
    ).arg(colors::PURPLE, colors::CYAN));
    connect(m_verifyButton, &QPushButton::clicked, this, &SignVerifyMessageDialog::OnVerifyButtonClicked);
    buttonLayout->addWidget(m_verifyButton);

    buttonLayout->addStretch();

    m_clearVerifyButton = new QPushButton(tr("Clear"), m_verifyTab);
    connect(m_clearVerifyButton, &QPushButton::clicked, this, &SignVerifyMessageDialog::OnClearVerifyClicked);
    buttonLayout->addWidget(m_clearVerifyButton);

    layout->addLayout(buttonLayout);

    m_tabWidget->addTab(m_verifyTab, tr("Verify Message"));
    UpdateVerifyUI();
}

void SignVerifyMessageDialog::SetAddressTableModel(AddressTableModel* model)
{
    m_addressModel = model;
}

void SignVerifyMessageDialog::SetWalletModel(WalletModel* model)
{
    m_walletModel = model;
}

void SignVerifyMessageDialog::SetSignAddress(const QString& address)
{
    m_signAddressEdit->setText(address);
    ShowSignTab();
}

void SignVerifyMessageDialog::SetVerifyAddress(const QString& address)
{
    m_verifyAddressEdit->setText(address);
    ShowVerifyTab();
}

void SignVerifyMessageDialog::ShowSignTab()
{
    m_tabWidget->setCurrentWidget(m_signTab);
}

void SignVerifyMessageDialog::ShowVerifyTab()
{
    m_tabWidget->setCurrentWidget(m_verifyTab);
}

void SignVerifyMessageDialog::UpdateSignUI()
{
    bool canSign = !m_signAddressEdit->text().isEmpty() &&
                   !m_signMessageEdit->toPlainText().isEmpty();
    m_signButton->setEnabled(canSign);
}

void SignVerifyMessageDialog::UpdateVerifyUI()
{
    bool canVerify = !m_verifyAddressEdit->text().isEmpty() &&
                     !m_verifyMessageEdit->toPlainText().isEmpty() &&
                     !m_verifySignatureEdit->toPlainText().isEmpty();
    m_verifyButton->setEnabled(canVerify);
}

void SignVerifyMessageDialog::OnSignButtonClicked()
{
    QString address = m_signAddressEdit->text().trimmed();
    QString message = m_signMessageEdit->toPlainText();

    m_signStatusLabel->setText(tr("Signing message..."));
    m_signStatusLabel->setStyleSheet(QString("color: %1;").arg(colors::INFO));

    Q_EMIT signMessageRequested(address, message);
}

void SignVerifyMessageDialog::OnVerifyButtonClicked()
{
    QString address = m_verifyAddressEdit->text().trimmed();
    QString message = m_verifyMessageEdit->toPlainText();
    QString signature = m_verifySignatureEdit->toPlainText().trimmed();

    m_verifyStatusLabel->setText(tr("Verifying signature..."));
    m_verifyStatusLabel->setStyleSheet(QString("color: %1;").arg(colors::INFO));

    Q_EMIT verifyMessageRequested(address, message, signature);
}

void SignVerifyMessageDialog::SetSignatureResult(const QString& signature, bool success, const QString& error)
{
    if (success) {
        m_signatureEdit->setPlainText(signature);
        m_copySignatureButton->setEnabled(true);
        m_signStatusLabel->setText(tr("Message signed successfully."));
        m_signStatusLabel->setStyleSheet(QString("color: %1;").arg(colors::SUCCESS));
    } else {
        m_signatureEdit->clear();
        m_copySignatureButton->setEnabled(false);
        m_signStatusLabel->setText(tr("Signing failed: %1").arg(error));
        m_signStatusLabel->setStyleSheet(QString("color: %1;").arg(colors::COLOR_ERROR));
    }
}

void SignVerifyMessageDialog::SetVerificationResult(bool valid, const QString& error)
{
    if (valid) {
        m_verifyStatusLabel->setText(tr("Signature verified! The message was signed by this address."));
        m_verifyStatusLabel->setStyleSheet(QString("color: %1; font-weight: bold;").arg(colors::SUCCESS));
    } else if (!error.isEmpty()) {
        m_verifyStatusLabel->setText(tr("Verification failed: %1").arg(error));
        m_verifyStatusLabel->setStyleSheet(QString("color: %1;").arg(colors::COLOR_ERROR));
    } else {
        m_verifyStatusLabel->setText(tr("Signature is invalid. The message was NOT signed by this address."));
        m_verifyStatusLabel->setStyleSheet(QString("color: %1; font-weight: bold;").arg(colors::COLOR_ERROR));
    }
}

void SignVerifyMessageDialog::OnClearSignClicked()
{
    m_signAddressEdit->clear();
    m_signMessageEdit->clear();
    m_signatureEdit->clear();
    m_signStatusLabel->clear();
    m_copySignatureButton->setEnabled(false);
    m_signAddressEdit->setFocus();
}

void SignVerifyMessageDialog::OnClearVerifyClicked()
{
    m_verifyAddressEdit->clear();
    m_verifyMessageEdit->clear();
    m_verifySignatureEdit->clear();
    m_verifyStatusLabel->clear();
    m_verifyAddressEdit->setFocus();
}

void SignVerifyMessageDialog::OnCopySignatureClicked()
{
    QApplication::clipboard()->setText(m_signatureEdit->toPlainText());
}

void SignVerifyMessageDialog::OnAddressBookSignClicked()
{
    if (!m_walletModel) {
        return;
    }

    // Open address book in selection mode for receiving addresses (we own them)
    AddressBookPage dlg(gui::PlatformStyle::Instance(),
                        AddressBookPage::ForSelection,
                        AddressBookPage::ReceivingTab,
                        this);
    dlg.setModel(m_walletModel);

    if (dlg.exec() == QDialog::Accepted) {
        m_signAddressEdit->setText(dlg.getReturnValue());
    }
}

void SignVerifyMessageDialog::OnAddressBookVerifyClicked()
{
    if (!m_walletModel) {
        return;
    }

    // Open address book in selection mode for sending addresses (contacts)
    // We verify signatures from other people's addresses
    AddressBookPage dlg(gui::PlatformStyle::Instance(),
                        AddressBookPage::ForSelection,
                        AddressBookPage::SendingTab,
                        this);
    dlg.setModel(m_walletModel);

    if (dlg.exec() == QDialog::Accepted) {
        m_verifyAddressEdit->setText(dlg.getReturnValue());
    }
}

} // namespace gui
