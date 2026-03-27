// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/dialogs/editaddressdialog.h>
#include <qt/guiutil.h>
#include <qt/guiconstants.h>
#include <qt/nodeinterface.h>

#include <wallet/walletmanager.h>
#include <util/logging.h>
#include <primitives/address.h>

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace gui {

EditAddressDialog::EditAddressDialog(Mode mode, INodeInterface* nodeInterface, QWidget* parent)
    : QDialog(parent)
    , m_mode(mode)
    , m_nodeInterface(nodeInterface)
{
    setupUI();
}

void EditAddressDialog::setupUI()
{
    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setSpacing(15);
    mainLayout->setContentsMargins(20, 20, 20, 20);

    // Title
    m_titleLabel = new QLabel(this);
    QFont titleFont = m_titleLabel->font();
    titleFont.setPointSize(14);
    titleFont.setBold(true);
    m_titleLabel->setFont(titleFont);
    mainLayout->addWidget(m_titleLabel);

    // Address field
    QHBoxLayout* addressLayout = new QHBoxLayout();
    m_addressLabel = new QLabel(tr("Address:"), this);
    m_addressLabel->setMinimumWidth(80);
    addressLayout->addWidget(m_addressLabel);

    m_addressEdit = new QLineEdit(this);
    m_addressEdit->setFont(GetMonospaceFont());
    m_addressEdit->setPlaceholderText(tr("int1..."));
    connect(m_addressEdit, &QLineEdit::textChanged, this, &EditAddressDialog::onAddressChanged);
    addressLayout->addWidget(m_addressEdit);
    mainLayout->addLayout(addressLayout);

    // Label field
    QHBoxLayout* labelLayout = new QHBoxLayout();
    m_labelLabel = new QLabel(tr("Label:"), this);
    m_labelLabel->setMinimumWidth(80);
    labelLayout->addWidget(m_labelLabel);

    m_labelEdit = new QLineEdit(this);
    m_labelEdit->setPlaceholderText(tr("Enter a label for this address"));
    labelLayout->addWidget(m_labelEdit);
    mainLayout->addLayout(labelLayout);

    // Error label
    m_errorLabel = new QLabel(this);
    m_errorLabel->setStyleSheet("color: red;");
    m_errorLabel->hide();
    mainLayout->addWidget(m_errorLabel);

    mainLayout->addStretch();

    // Buttons
    QHBoxLayout* buttonLayout = new QHBoxLayout();
    buttonLayout->addStretch();

    m_cancelButton = new QPushButton(tr("Cancel"), this);
    connect(m_cancelButton, &QPushButton::clicked, this, &QDialog::reject);
    buttonLayout->addWidget(m_cancelButton);

    m_okButton = new QPushButton(this);
    m_okButton->setDefault(true);
    connect(m_okButton, &QPushButton::clicked, this, &EditAddressDialog::accept);
    buttonLayout->addWidget(m_okButton);

    mainLayout->addLayout(buttonLayout);

    // Configure based on mode
    switch (m_mode) {
        case Mode::NewReceiving:
            setWindowTitle(tr("New Receiving Address"));
            m_titleLabel->setText(tr("Generate New Receiving Address"));
            m_addressEdit->setReadOnly(true);
            m_addressEdit->setPlaceholderText(tr("Address will be generated"));
            m_okButton->setText(tr("Generate"));
            break;

        case Mode::NewSending:
            setWindowTitle(tr("New Sending Address"));
            m_titleLabel->setText(tr("Add Contact Address"));
            m_addressEdit->setReadOnly(false);
            m_okButton->setText(tr("Add"));
            break;

        case Mode::Edit:
            setWindowTitle(tr("Edit Address"));
            m_titleLabel->setText(tr("Edit Address Label"));
            m_addressEdit->setReadOnly(true);
            m_okButton->setText(tr("Save"));
            break;
    }

    setMinimumWidth(500);
    setLayout(mainLayout);
}

void EditAddressDialog::setData(const QString& address, const QString& label)
{
    m_addressEdit->setText(address);
    m_labelEdit->setText(label);
}

QString EditAddressDialog::address() const
{
    return m_addressEdit->text().trimmed();
}

QString EditAddressDialog::label() const
{
    return m_labelEdit->text().trimmed();
}

void EditAddressDialog::accept()
{
    m_errorLabel->hide();

    if (m_mode == Mode::NewReceiving) {
        // Generate new address
        if (!m_nodeInterface || !m_nodeInterface->HasWallet()) {
            m_errorLabel->setText(tr("No wallet available."));
            m_errorLabel->show();
            return;
        }

        std::string newAddr = m_nodeInterface->GetNewAddress(label().toStdString());
        if (newAddr.empty()) {
            m_errorLabel->setText(tr("Failed to generate new address."));
            m_errorLabel->show();
            LOG_ERROR(logging::Category::WALLET, "Failed to generate new receiving address");
            return;
        }

        m_addressEdit->setText(QString::fromStdString(newAddr));
        LOG_INFO(logging::Category::WALLET, "Generated new receiving address: " + newAddr);
    }
    else if (m_mode == Mode::NewSending) {
        // Validate address
        QString addr = address();
        if (addr.isEmpty()) {
            m_errorLabel->setText(tr("Please enter an address."));
            m_errorLabel->show();
            return;
        }

        if (!validateAddress(addr)) {
            m_errorLabel->setText(tr("Invalid INTcoin address."));
            m_errorLabel->show();
            return;
        }

        LOG_INFO(logging::Category::WALLET, "Adding sending address: " + addr.toStdString());
    }
    else if (m_mode == Mode::Edit) {
        // Just updating label - no validation needed
        LOG_DEBUG(logging::Category::WALLET, "Updating address label");
    }

    QDialog::accept();
}

void EditAddressDialog::onAddressChanged()
{
    m_errorLabel->hide();

    if (m_mode == Mode::NewSending) {
        QString addr = m_addressEdit->text().trimmed();
        if (!addr.isEmpty() && !validateAddress(addr)) {
            m_errorLabel->setText(tr("Invalid address format."));
            m_errorLabel->show();
        }
    }
}

bool EditAddressDialog::validateAddress(const QString& address)
{
    // Use the address validation from primitives
    std::string addrStr = address.toStdString();

    // Check for bech32 prefix
    if (!address.startsWith("int1", Qt::CaseInsensitive)) {
        return false;
    }

    // Validate address format using WalletManager::ParseAddress
    auto dest = wallet::WalletManager::ParseAddress(addrStr);
    return dest.has_value() && wallet::IsValidDestination(*dest);
}

} // namespace gui
