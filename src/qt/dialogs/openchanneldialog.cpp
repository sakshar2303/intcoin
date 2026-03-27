// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/dialogs/openchanneldialog.h>
#include <qt/nodeinterface.h>
#include <qt/intcoinamount.h>
#include <qt/guiconstants.h>

#include <util/logging.h>

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>

namespace gui {

OpenChannelDialog::OpenChannelDialog(INodeInterface* nodeInterface, QWidget* parent)
    : QDialog(parent)
    , m_nodeInterface(nodeInterface)
{
    setWindowTitle(tr("Open Lightning Channel"));
    setMinimumWidth(500);
    setupUI();
    loadConnectedPeers();
    updateOpenButtonState();

    LOG_DEBUG(logging::Category::NET, "OpenChannelDialog created");
}

void OpenChannelDialog::setupUI()
{
    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setSpacing(16);

    // Peer selection group
    QGroupBox* peerGroup = new QGroupBox(tr("Peer Selection"), this);
    QVBoxLayout* peerLayout = new QVBoxLayout(peerGroup);

    // Connected peers dropdown
    QHBoxLayout* comboLayout = new QHBoxLayout();
    comboLayout->addWidget(new QLabel(tr("Connected Peer:"), this));
    m_peerCombo = new QComboBox(this);
    m_peerCombo->addItem(tr("-- Select a peer or enter manually --"));
    comboLayout->addWidget(m_peerCombo, 1);
    peerLayout->addLayout(comboLayout);

    connect(m_peerCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &OpenChannelDialog::onPeerSelected);

    // Manual node ID entry
    QFormLayout* nodeIdLayout = new QFormLayout();
    m_nodeIdEdit = new QLineEdit(this);
    m_nodeIdEdit->setPlaceholderText(tr("Enter peer node ID (Dilithium5 pubkey hex)"));
    nodeIdLayout->addRow(tr("Node ID:"), m_nodeIdEdit);
    peerLayout->addLayout(nodeIdLayout);

    connect(m_nodeIdEdit, &QLineEdit::textChanged,
            this, &OpenChannelDialog::updateOpenButtonState);

    mainLayout->addWidget(peerGroup);

    // Channel parameters group
    QGroupBox* paramsGroup = new QGroupBox(tr("Channel Parameters"), this);
    QFormLayout* paramsLayout = new QFormLayout(paramsGroup);

    // Wallet balance info
    m_balanceLabel = new QLabel(this);
    if (m_nodeInterface) {
        auto balance = m_nodeInterface->GetWalletBalance();
        m_balanceLabel->setText(tr("Available: %1").arg(INTcoinAmount::Format(balance.confirmed)));
    }
    paramsLayout->addRow(m_balanceLabel);

    // Funding amount
    m_amountSpin = new QDoubleSpinBox(this);
    m_amountSpin->setDecimals(4);
    m_amountSpin->setMinimum(0.0001);
    m_amountSpin->setMaximum(1000000.0);
    m_amountSpin->setValue(0.01);
    m_amountSpin->setSuffix(" INT");
    paramsLayout->addRow(tr("Channel Amount:"), m_amountSpin);

    connect(m_amountSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
            this, &OpenChannelDialog::updateOpenButtonState);

    // Push amount
    m_pushAmountSpin = new QDoubleSpinBox(this);
    m_pushAmountSpin->setDecimals(4);
    m_pushAmountSpin->setMinimum(0.0);
    m_pushAmountSpin->setMaximum(1000000.0);
    m_pushAmountSpin->setValue(0.0);
    m_pushAmountSpin->setSuffix(" INT");
    m_pushAmountSpin->setToolTip(tr("Amount to push to peer (gift)"));
    paramsLayout->addRow(tr("Push Amount:"), m_pushAmountSpin);

    // Private channel option
    m_privateCheck = new QCheckBox(tr("Private channel (not announced)"), this);
    m_privateCheck->setToolTip(tr("Private channels are not announced to the network. "
                                   "Only you and your peer will know about this channel."));
    paramsLayout->addRow(m_privateCheck);

    mainLayout->addWidget(paramsGroup);

    // Error label
    m_errorLabel = new QLabel(this);
    m_errorLabel->setStyleSheet("QLabel { color: red; }");
    m_errorLabel->hide();
    mainLayout->addWidget(m_errorLabel);

    // Buttons
    QHBoxLayout* buttonLayout = new QHBoxLayout();
    buttonLayout->addStretch();

    m_cancelBtn = new QPushButton(tr("Cancel"), this);
    connect(m_cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    buttonLayout->addWidget(m_cancelBtn);

    m_openBtn = new QPushButton(tr("Open Channel"), this);
    m_openBtn->setDefault(true);
    connect(m_openBtn, &QPushButton::clicked, this, &OpenChannelDialog::onOpenChannel);
    buttonLayout->addWidget(m_openBtn);

    mainLayout->addLayout(buttonLayout);
}

void OpenChannelDialog::loadConnectedPeers()
{
    if (!m_nodeInterface || !m_nodeInterface->IsLightningEnabled()) {
        return;
    }

    try {
        auto peers = m_nodeInterface->GetLightningPeers();
        for (const auto& peer : peers) {
            if (peer.connected) {
                QString displayName = peer.alias.empty()
                    ? QString::fromStdString(peer.nodeId.substr(0, 16) + "...")
                    : QString::fromStdString(peer.alias);
                m_peerCombo->addItem(displayName, QString::fromStdString(peer.nodeId));
            }
        }

        LOG_DEBUG(logging::Category::NET,
            logging::FormatLogMessage("Loaded %zu connected peers", peers.size()));
    } catch (const std::exception& e) {
        LOG_ERROR(logging::Category::NET,
            logging::FormatLogMessage("Failed to load peers: %s", e.what()));
    }
}

void OpenChannelDialog::setNodeId(const QString& nodeId)
{
    m_nodeIdEdit->setText(nodeId);

    // Try to find in combo and select it
    for (int i = 1; i < m_peerCombo->count(); ++i) {
        if (m_peerCombo->itemData(i).toString() == nodeId) {
            m_peerCombo->setCurrentIndex(i);
            break;
        }
    }
}

void OpenChannelDialog::onPeerSelected(int index)
{
    if (index > 0) {
        QString nodeId = m_peerCombo->itemData(index).toString();
        m_nodeIdEdit->setText(nodeId);
    }
}

void OpenChannelDialog::updateOpenButtonState()
{
    QString nodeId = m_nodeIdEdit->text().trimmed();
    double amount = m_amountSpin->value();

    // Basic validation
    bool valid = !nodeId.isEmpty() && amount > 0;
    m_openBtn->setEnabled(valid);
}

void OpenChannelDialog::onOpenChannel()
{
    m_errorLabel->hide();

    QString nodeId = m_nodeIdEdit->text().trimmed();
    double amountINT = m_amountSpin->value();
    double pushAmountINT = m_pushAmountSpin->value();
    bool isPrivate = m_privateCheck->isChecked();

    if (nodeId.isEmpty()) {
        m_errorLabel->setText(tr("Please enter a node ID"));
        m_errorLabel->show();
        return;
    }

    // Convert to mINT (base units)
    int64_t amount = static_cast<int64_t>(amountINT * COIN);
    int64_t pushAmount = static_cast<int64_t>(pushAmountINT * COIN);

    // Validate push amount
    if (pushAmount >= amount) {
        m_errorLabel->setText(tr("Push amount must be less than channel amount"));
        m_errorLabel->show();
        return;
    }

    LOG_INFO(logging::Category::NET,
        logging::FormatLogMessage("Opening channel to %s: amount=%ld, push=%ld, private=%d",
            nodeId.toStdString().c_str(), amount, pushAmount, isPrivate));

    m_openBtn->setEnabled(false);
    m_openBtn->setText(tr("Opening..."));

    try {
        std::string channelId = m_nodeInterface->OpenLightningChannel(
            nodeId.toStdString(), amount, pushAmount, isPrivate);

        if (channelId.empty()) {
            throw std::runtime_error("Channel open failed - no channel ID returned");
        }

        LOG_INFO(logging::Category::NET,
            logging::FormatLogMessage("Channel opened: %s", channelId.c_str()));

        Q_EMIT channelOpened(QString::fromStdString(channelId));

        QMessageBox::information(this, tr("Channel Opened"),
            tr("Channel opening initiated.\n\nChannel ID: %1\n\n"
               "The channel will be usable after funding transaction confirms.")
            .arg(QString::fromStdString(channelId)));

        accept();
    } catch (const std::exception& e) {
        LOG_ERROR(logging::Category::NET,
            logging::FormatLogMessage("Failed to open channel: %s", e.what()));

        m_errorLabel->setText(tr("Failed to open channel: %1").arg(e.what()));
        m_errorLabel->show();

        m_openBtn->setEnabled(true);
        m_openBtn->setText(tr("Open Channel"));
    }
}

} // namespace gui
