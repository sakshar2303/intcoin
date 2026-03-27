// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/dialogs/closechanneldialog.h>
#include <qt/nodeinterface.h>
#include <qt/intcoinamount.h>

#include <util/logging.h>

#include <QButtonGroup>
#include <QCheckBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QVBoxLayout>

namespace gui {

CloseChannelDialog::CloseChannelDialog(INodeInterface* nodeInterface,
                                         const LightningChannel& channel,
                                         QWidget* parent)
    : QDialog(parent)
    , m_nodeInterface(nodeInterface)
    , m_channel(channel)
{
    setWindowTitle(tr("Close Lightning Channel"));
    setMinimumWidth(450);
    setupUI();
    updateWarnings();

    LOG_DEBUG(logging::Category::NET,
        logging::FormatLogMessage("CloseChannelDialog created for channel: %s",
            channel.channelId.c_str()));
}

void CloseChannelDialog::setupUI()
{
    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setSpacing(16);

    // Channel info
    QGroupBox* infoGroup = new QGroupBox(tr("Channel Information"), this);
    QFormLayout* infoLayout = new QFormLayout(infoGroup);

    QString peerDisplay = m_channel.remoteAlias.empty()
        ? QString::fromStdString(m_channel.remotePubKey.substr(0, 24) + "...")
        : QString::fromStdString(m_channel.remoteAlias);

    infoLayout->addRow(tr("Peer:"), new QLabel(peerDisplay, this));
    infoLayout->addRow(tr("Channel ID:"),
        new QLabel(QString::fromStdString(
            m_channel.shortChannelId.empty()
                ? m_channel.channelId.substr(0, 24) + "..."
                : m_channel.shortChannelId), this));

    // Balance summary
    m_balanceLabel = new QLabel(this);
    m_balanceLabel->setText(tr("Capacity: %1\nYour Balance: %2\nPeer Balance: %3")
        .arg(INTcoinAmount::Format(m_channel.capacity))
        .arg(INTcoinAmount::Format(m_channel.localBalance))
        .arg(INTcoinAmount::Format(m_channel.remoteBalance)));
    infoLayout->addRow(m_balanceLabel);

    mainLayout->addWidget(infoGroup);

    // Close type selection
    QGroupBox* typeGroup = new QGroupBox(tr("Close Type"), this);
    QVBoxLayout* typeLayout = new QVBoxLayout(typeGroup);

    m_cooperativeRadio = new QRadioButton(tr("Cooperative Close (recommended)"), this);
    m_cooperativeRadio->setChecked(true);
    m_cooperativeRadio->setToolTip(tr(
        "Both parties agree to close the channel. Funds are available immediately.\n"
        "This is the fastest and cheapest way to close a channel."));
    typeLayout->addWidget(m_cooperativeRadio);

    m_forceRadio = new QRadioButton(tr("Force Close"), this);
    m_forceRadio->setToolTip(tr(
        "Unilaterally close the channel without peer cooperation.\n"
        "Your funds will be locked for %1 blocks (~%2 hours).\n"
        "Only use if peer is unresponsive or misbehaving.")
        .arg(m_channel.localCsvDelay)
        .arg(m_channel.localCsvDelay * 10 / 60));
    typeLayout->addWidget(m_forceRadio);

    QButtonGroup* typeButtons = new QButtonGroup(this);
    typeButtons->addButton(m_cooperativeRadio);
    typeButtons->addButton(m_forceRadio);

    connect(m_cooperativeRadio, &QRadioButton::toggled,
            this, &CloseChannelDialog::updateWarnings);
    connect(m_forceRadio, &QRadioButton::toggled,
            this, &CloseChannelDialog::updateWarnings);

    mainLayout->addWidget(typeGroup);

    // Warning label
    m_warningLabel = new QLabel(this);
    m_warningLabel->setWordWrap(true);
    m_warningLabel->setStyleSheet("QLabel { color: #b8860b; padding: 8px; "
                                   "background-color: #fff8dc; border: 1px solid #deb887; }");
    mainLayout->addWidget(m_warningLabel);

    // Buttons
    QHBoxLayout* buttonLayout = new QHBoxLayout();
    buttonLayout->addStretch();

    m_cancelBtn = new QPushButton(tr("Cancel"), this);
    connect(m_cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    buttonLayout->addWidget(m_cancelBtn);

    m_closeBtn = new QPushButton(tr("Close Channel"), this);
    m_closeBtn->setDefault(true);
    connect(m_closeBtn, &QPushButton::clicked, this, &CloseChannelDialog::onCloseChannel);
    buttonLayout->addWidget(m_closeBtn);

    mainLayout->addLayout(buttonLayout);
}

void CloseChannelDialog::updateWarnings()
{
    if (m_forceRadio->isChecked()) {
        m_warningLabel->setText(tr(
            "<b>Warning:</b> Force closing will broadcast the latest commitment transaction. "
            "Your funds will be locked for %1 blocks (~%2 hours) due to the timelock. "
            "The peer's funds will be spendable immediately. "
            "You will also pay higher on-chain fees.")
            .arg(m_channel.localCsvDelay)
            .arg(m_channel.localCsvDelay * 10 / 60));
        m_warningLabel->show();
        m_closeBtn->setStyleSheet("QPushButton { background-color: #dc3545; color: white; }");
    } else {
        m_warningLabel->setText(tr(
            "Cooperative close requires peer to be online and responsive. "
            "If the close fails, you may need to use force close."));
        m_warningLabel->show();
        m_closeBtn->setStyleSheet("");
    }
}

void CloseChannelDialog::onCloseChannel()
{
    bool forceClose = m_forceRadio->isChecked();

    // Confirm force close
    if (forceClose) {
        QMessageBox::StandardButton reply = QMessageBox::warning(this,
            tr("Confirm Force Close"),
            tr("Are you sure you want to force close this channel?\n\n"
               "Your funds will be locked for %1 blocks (~%2 hours).\n\n"
               "This action cannot be undone.")
               .arg(m_channel.localCsvDelay)
               .arg(m_channel.localCsvDelay * 10 / 60),
            QMessageBox::Yes | QMessageBox::No,
            QMessageBox::No);

        if (reply != QMessageBox::Yes) {
            return;
        }
    }

    LOG_INFO(logging::Category::NET,
        logging::FormatLogMessage("Closing channel %s (force=%d)",
            m_channel.channelId.c_str(), forceClose));

    m_closeBtn->setEnabled(false);
    m_closeBtn->setText(tr("Closing..."));

    try {
        std::string closingTxId = m_nodeInterface->CloseLightningChannel(
            m_channel.channelId, forceClose);

        LOG_INFO(logging::Category::NET,
            logging::FormatLogMessage("Channel close initiated: tx=%s",
                closingTxId.c_str()));

        Q_EMIT channelClosed(QString::fromStdString(m_channel.channelId),
                              QString::fromStdString(closingTxId));

        QString message = forceClose
            ? tr("Force close initiated.\n\nClosing transaction: %1\n\n"
                 "Your funds will be available after %2 blocks.")
                 .arg(QString::fromStdString(closingTxId))
                 .arg(m_channel.localCsvDelay)
            : tr("Cooperative close initiated.\n\nClosing transaction: %1\n\n"
                 "Funds will be available once the transaction confirms.")
                 .arg(QString::fromStdString(closingTxId));

        QMessageBox::information(this, tr("Channel Closing"), message);

        accept();
    } catch (const std::exception& e) {
        LOG_ERROR(logging::Category::NET,
            logging::FormatLogMessage("Failed to close channel: %s", e.what()));

        QMessageBox::critical(this, tr("Error"),
            tr("Failed to close channel:\n\n%1").arg(e.what()));

        m_closeBtn->setEnabled(true);
        m_closeBtn->setText(tr("Close Channel"));
    }
}

} // namespace gui
