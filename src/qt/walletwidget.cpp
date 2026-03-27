// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/walletwidget.h>
#include <qt/guiconstants.h>
#include <qt/intcoinamount.h>
#include <qt/guiutil.h>
#include <qt/qrcodedialog.h>

#include <qt/nodeinterface.h>
#include <wallet/walletmanager.h>

#include <QApplication>
#include <QClipboard>
#include <QFont>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>

namespace gui {

WalletWidget::WalletWidget(INodeInterface* nodeInterface, QWidget* parent)
    : QWidget(parent)
    , m_nodeInterface(nodeInterface)
{
    setupUI();
    loadAddresses();
    updateDisplay();
}

void WalletWidget::setupUI()
{
    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setSpacing(20);
    mainLayout->setContentsMargins(20, 20, 20, 20);

    // Balance section
    QGroupBox* balanceGroup = new QGroupBox(tr("Balance"), this);
    QVBoxLayout* balanceLayout = new QVBoxLayout(balanceGroup);

    // Main balance
    m_balanceLabel = new QLabel("0.0000 INT", balanceGroup);
    QFont balanceFont = m_balanceLabel->font();
    balanceFont.setPointSize(32);
    balanceFont.setBold(true);
    m_balanceLabel->setFont(balanceFont);
    balanceLayout->addWidget(m_balanceLabel);

    // Sub-balances
    QHBoxLayout* subBalanceLayout = new QHBoxLayout();

    m_pendingLabel = new QLabel(tr("Pending: 0.0000 INT"), balanceGroup);
    subBalanceLayout->addWidget(m_pendingLabel);

    m_immatureLabel = new QLabel(tr("Immature: 0.0000 INT"), balanceGroup);
    subBalanceLayout->addWidget(m_immatureLabel);

    subBalanceLayout->addStretch();

    m_totalLabel = new QLabel(tr("Total: 0.0000 INT"), balanceGroup);
    QFont totalFont = m_totalLabel->font();
    totalFont.setBold(true);
    m_totalLabel->setFont(totalFont);
    subBalanceLayout->addWidget(m_totalLabel);

    balanceLayout->addLayout(subBalanceLayout);
    mainLayout->addWidget(balanceGroup);

    // Receive section
    QGroupBox* receiveGroup = new QGroupBox(tr("Receive Address"), this);
    QVBoxLayout* receiveLayout = new QVBoxLayout(receiveGroup);

    QLabel* receiveDesc = new QLabel(
        tr("Share this address to receive payments:"), receiveGroup);
    receiveLayout->addWidget(receiveDesc);

    QHBoxLayout* addrLayout = new QHBoxLayout();

    m_currentAddress = new QLineEdit(receiveGroup);
    m_currentAddress->setReadOnly(true);
    m_currentAddress->setFont(GetMonospaceFont());
    m_currentAddress->setPlaceholderText(tr("No address generated"));
    addrLayout->addWidget(m_currentAddress, 1);

    m_copyBtn = new QPushButton(tr("Copy"), receiveGroup);
    connect(m_copyBtn, &QPushButton::clicked, this, &WalletWidget::onCopyAddress);
    addrLayout->addWidget(m_copyBtn);

    m_qrBtn = new QPushButton(tr("QR Code"), receiveGroup);
    connect(m_qrBtn, &QPushButton::clicked, this, &WalletWidget::onShowQRCode);
    addrLayout->addWidget(m_qrBtn);

    m_newAddrBtn = new QPushButton(tr("New Address"), receiveGroup);
    connect(m_newAddrBtn, &QPushButton::clicked, this, &WalletWidget::generateNewAddress);
    addrLayout->addWidget(m_newAddrBtn);

    receiveLayout->addLayout(addrLayout);
    mainLayout->addWidget(receiveGroup);

    // Address list
    QGroupBox* listGroup = new QGroupBox(tr("Your Addresses"), this);
    QVBoxLayout* listLayout = new QVBoxLayout(listGroup);

    m_addressList = new QListWidget(listGroup);
    m_addressList->setFont(GetMonospaceFont());
    connect(m_addressList, &QListWidget::itemClicked,
            this, &WalletWidget::onAddressSelected);
    listLayout->addWidget(m_addressList);

    mainLayout->addWidget(listGroup, 1);

    setLayout(mainLayout);
}

void WalletWidget::updateDisplay()
{
    if (!m_nodeInterface || !m_nodeInterface->HasWallet()) return;

    // Get balance from the node interface
    WalletBalance balance = m_nodeInterface->GetWalletBalance();

    QString confirmed = INTcoinAmount::Format(balance.confirmed, UnitDisplayType::INT, true);
    QString pending = INTcoinAmount::Format(balance.unconfirmed, UnitDisplayType::INT, true);
    QString immature = INTcoinAmount::Format(balance.immature, UnitDisplayType::INT, true);
    QString totalStr = INTcoinAmount::Format(balance.total, UnitDisplayType::INT, true);

    m_balanceLabel->setText(confirmed + " INT");
    m_pendingLabel->setText(tr("Pending: %1 INT").arg(pending));
    m_immatureLabel->setText(tr("Immature: %1 INT").arg(immature));
    m_totalLabel->setText(tr("Total: %1 INT").arg(totalStr));

    m_lastBalance = balance.confirmed;
}

void WalletWidget::generateNewAddress()
{
    if (!m_nodeInterface || !m_nodeInterface->HasWallet()) {
        QMessageBox::warning(this, tr("No Wallet"),
            tr("No wallet available."));
        return;
    }

    std::string address = m_nodeInterface->GetNewAddress("");

    if (address.empty()) {
        QMessageBox::warning(this, tr("Error"),
            tr("Failed to generate new address."));
        return;
    }

    m_currentAddress->setText(QString::fromStdString(address));
    m_addressList->insertItem(0, QString::fromStdString(address));
}

void WalletWidget::loadAddresses()
{
    if (!m_nodeInterface || !m_nodeInterface->HasWallet()) return;

    auto addresses = m_nodeInterface->ListAddresses();
    m_addressList->clear();

    for (const auto& addr : addresses) {
        m_addressList->addItem(QString::fromStdString(addr.address));
    }

    // Set first address as current if available
    if (!addresses.empty()) {
        m_currentAddress->setText(QString::fromStdString(addresses.front().address));
    }

    // If no addresses, generate one
    if (m_addressList->count() == 0) {
        generateNewAddress();
    }
}

void WalletWidget::onCopyAddress()
{
    QString address = m_currentAddress->text();
    if (!address.isEmpty()) {
        QApplication::clipboard()->setText(address);
        QMessageBox::information(this, tr("Copied"),
            tr("Address copied to clipboard."));
    }
}

void WalletWidget::onShowQRCode()
{
    QString address = m_currentAddress->text();
    if (address.isEmpty()) {
        QMessageBox::warning(this, tr("No Address"),
            tr("No address to display."));
        return;
    }

    QRCodeDialog dialog(this);
    dialog.setInfo(address);
    dialog.exec();
}

void WalletWidget::onAddressSelected()
{
    QListWidgetItem* item = m_addressList->currentItem();
    if (item) {
        m_currentAddress->setText(item->text());
    }
}

} // namespace gui
