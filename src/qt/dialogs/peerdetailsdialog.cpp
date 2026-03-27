// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/dialogs/peerdetailsdialog.h>
#include <qt/guiconstants.h>
#include <qt/models/peertablemodel.h>
#include <qt/nodeinterface.h>

#include <util/logging.h>

#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

namespace gui {

PeerDetailsDialog::PeerDetailsDialog(INodeInterface* nodeInterface, int64_t peerId, QWidget* parent)
    : QDialog(parent)
    , m_nodeInterface(nodeInterface)
    , m_peerId(peerId)
{
    setWindowTitle(tr("Peer Details"));
    setMinimumWidth(450);
    setupUI();

    // Update timer
    m_updateTimer = new QTimer(this);
    connect(m_updateTimer, &QTimer::timeout, this, &PeerDetailsDialog::updateDetails);
    m_updateTimer->start(2000);

    updateDetails();
}

PeerDetailsDialog::~PeerDetailsDialog()
{
    if (m_updateTimer) {
        m_updateTimer->stop();
    }
}

void PeerDetailsDialog::setupUI()
{
    QVBoxLayout* mainLayout = new QVBoxLayout(this);

    // Connection info group
    QGroupBox* connGroup = new QGroupBox(tr("Connection"), this);
    QFormLayout* connLayout = new QFormLayout(connGroup);

    m_idLabel = new QLabel("-", this);
    connLayout->addRow(tr("Node ID:"), m_idLabel);

    m_addressLabel = new QLabel("-", this);
    m_addressLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    connLayout->addRow(tr("Address:"), m_addressLabel);

    m_localAddressLabel = new QLabel("-", this);
    connLayout->addRow(tr("Local Address:"), m_localAddressLabel);

    m_directionLabel = new QLabel("-", this);
    connLayout->addRow(tr("Direction:"), m_directionLabel);

    m_networkLabel = new QLabel("-", this);
    connLayout->addRow(tr("Network:"), m_networkLabel);

    m_connTimeLabel = new QLabel("-", this);
    connLayout->addRow(tr("Connected:"), m_connTimeLabel);

    mainLayout->addWidget(connGroup);

    // Version info group
    QGroupBox* versionGroup = new QGroupBox(tr("Version"), this);
    QFormLayout* versionLayout = new QFormLayout(versionGroup);

    m_versionLabel = new QLabel("-", this);
    versionLayout->addRow(tr("Protocol:"), m_versionLabel);

    m_userAgentLabel = new QLabel("-", this);
    m_userAgentLabel->setWordWrap(true);
    versionLayout->addRow(tr("User Agent:"), m_userAgentLabel);

    m_servicesLabel = new QLabel("-", this);
    m_servicesLabel->setWordWrap(true);
    versionLayout->addRow(tr("Services:"), m_servicesLabel);

    mainLayout->addWidget(versionGroup);

    // Sync info group
    QGroupBox* syncGroup = new QGroupBox(tr("Sync Status"), this);
    QFormLayout* syncLayout = new QFormLayout(syncGroup);

    m_startingHeightLabel = new QLabel("-", this);
    syncLayout->addRow(tr("Starting Height:"), m_startingHeightLabel);

    m_syncedHeadersLabel = new QLabel("-", this);
    syncLayout->addRow(tr("Synced Headers:"), m_syncedHeadersLabel);

    m_syncedBlocksLabel = new QLabel("-", this);
    syncLayout->addRow(tr("Synced Blocks:"), m_syncedBlocksLabel);

    mainLayout->addWidget(syncGroup);

    // Network stats group
    QGroupBox* statsGroup = new QGroupBox(tr("Network Statistics"), this);
    QFormLayout* statsLayout = new QFormLayout(statsGroup);

    m_pingLabel = new QLabel("-", this);
    statsLayout->addRow(tr("Ping:"), m_pingLabel);

    m_pingWaitLabel = new QLabel("-", this);
    statsLayout->addRow(tr("Ping Wait:"), m_pingWaitLabel);

    m_bytesSentLabel = new QLabel("-", this);
    statsLayout->addRow(tr("Bytes Sent:"), m_bytesSentLabel);

    m_bytesRecvLabel = new QLabel("-", this);
    statsLayout->addRow(tr("Bytes Received:"), m_bytesRecvLabel);

    m_lastSendLabel = new QLabel("-", this);
    statsLayout->addRow(tr("Last Send:"), m_lastSendLabel);

    m_lastRecvLabel = new QLabel("-", this);
    statsLayout->addRow(tr("Last Receive:"), m_lastRecvLabel);

    mainLayout->addWidget(statsGroup);

    // Security group
    QGroupBox* secGroup = new QGroupBox(tr("Security"), this);
    QFormLayout* secLayout = new QFormLayout(secGroup);

    m_banScoreLabel = new QLabel("-", this);
    secLayout->addRow(tr("Ban Score:"), m_banScoreLabel);

    m_permissionsLabel = new QLabel("-", this);
    m_permissionsLabel->setWordWrap(true);
    secLayout->addRow(tr("Permissions:"), m_permissionsLabel);

    mainLayout->addWidget(secGroup);

    // Buttons
    QHBoxLayout* buttonLayout = new QHBoxLayout();

    QPushButton* copyBtn = new QPushButton(tr("Copy Address"), this);
    connect(copyBtn, &QPushButton::clicked, this, &PeerDetailsDialog::onCopyAddress);
    buttonLayout->addWidget(copyBtn);

    QPushButton* disconnectBtn = new QPushButton(tr("Disconnect"), this);
    disconnectBtn->setStyleSheet(
        QString("QPushButton { background-color: %1; color: white; }").arg(colors::WARNING_BG));
    connect(disconnectBtn, &QPushButton::clicked, this, &PeerDetailsDialog::onDisconnect);
    buttonLayout->addWidget(disconnectBtn);

    QPushButton* banBtn = new QPushButton(tr("Ban"), this);
    banBtn->setStyleSheet(
        QString("QPushButton { background-color: %1; color: white; }").arg(colors::ERROR_BG));
    connect(banBtn, &QPushButton::clicked, this, &PeerDetailsDialog::onBan);
    buttonLayout->addWidget(banBtn);

    buttonLayout->addStretch();

    QPushButton* closeBtn = new QPushButton(tr("Close"), this);
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::accept);
    buttonLayout->addWidget(closeBtn);

    mainLayout->addLayout(buttonLayout);
}

void PeerDetailsDialog::updateDetails()
{
    if (!m_nodeInterface) return;

    try {
        std::string json = m_nodeInterface->ExecuteRpc("getpeerinfo", {});
        QString qjson = QString::fromStdString(json);

        // Find our peer in the array
        QString searchId = QString("\"id\":%1").arg(m_peerId);
        int peerPos = qjson.indexOf(searchId);
        if (peerPos < 0) {
            // Peer disconnected
            QMessageBox::information(this, tr("Peer Disconnected"),
                tr("The peer has disconnected."));
            accept();
            return;
        }

        // Find object boundaries
        int objStart = qjson.lastIndexOf('{', peerPos);
        int objEnd = qjson.indexOf('}', peerPos);
        if (objStart < 0 || objEnd < 0) return;

        QString obj = qjson.mid(objStart, objEnd - objStart + 1);

        // Helper to extract field
        auto extractField = [&obj](const QString& field) -> QString {
            QString search = "\"" + field + "\":";
            int pos = obj.indexOf(search);
            if (pos < 0) return QString();

            pos += search.length();
            while (pos < obj.length() && obj[pos].isSpace()) pos++;

            if (pos >= obj.length()) return QString();

            if (obj[pos] == '"') {
                int end = obj.indexOf('"', pos + 1);
                if (end > pos) {
                    return obj.mid(pos + 1, end - pos - 1);
                }
            } else {
                int end = pos;
                while (end < obj.length() && !obj[end].isSpace() &&
                       obj[end] != ',' && obj[end] != '}') {
                    end++;
                }
                return obj.mid(pos, end - pos);
            }
            return QString();
        };

        // Update labels
        m_idLabel->setText(QString::number(m_peerId));
        m_addressLabel->setText(extractField("addr"));
        m_localAddressLabel->setText(extractField("addrlocal"));

        bool inbound = extractField("inbound") == "true";
        m_directionLabel->setText(inbound ? tr("Inbound") : tr("Outbound"));
        m_directionLabel->setStyleSheet(
            QString("color: %1; font-weight: bold;")
            .arg(inbound ? colors::SUCCESS_TEXT : colors::PURPLE));

        m_networkLabel->setText(extractField("network").toUpper());
        m_versionLabel->setText(extractField("version"));
        m_userAgentLabel->setText(extractField("subver"));
        m_servicesLabel->setText(extractField("servicesnames"));

        m_startingHeightLabel->setText(extractField("startingheight"));
        m_syncedHeadersLabel->setText(extractField("synced_headers"));
        m_syncedBlocksLabel->setText(extractField("synced_blocks"));

        double ping = extractField("pingtime").toDouble();
        m_pingLabel->setText(ping > 0 ? QString("%1 ms").arg(ping * 1000, 0, 'f', 1) : "-");

        double pingWait = extractField("pingwait").toDouble();
        m_pingWaitLabel->setText(pingWait > 0 ? QString("%1 ms").arg(pingWait * 1000, 0, 'f', 1) : "-");

        m_bytesSentLabel->setText(formatBytes(extractField("bytessent").toLongLong()));
        m_bytesRecvLabel->setText(formatBytes(extractField("bytesrecv").toLongLong()));

        int64_t lastSend = extractField("lastsend").toLongLong();
        m_lastSendLabel->setText(lastSend > 0 ?
            QDateTime::fromSecsSinceEpoch(lastSend).toString(Qt::ISODate) : "-");

        int64_t lastRecv = extractField("lastrecv").toLongLong();
        m_lastRecvLabel->setText(lastRecv > 0 ?
            QDateTime::fromSecsSinceEpoch(lastRecv).toString(Qt::ISODate) : "-");

        int64_t connTime = extractField("conntime").toLongLong();
        m_connTimeLabel->setText(connTime > 0 ?
            QDateTime::fromSecsSinceEpoch(connTime).toString(Qt::ISODate) : "-");

        m_banScoreLabel->setText(extractField("banscore"));
        m_permissionsLabel->setText(extractField("permissions"));

    } catch (const std::exception& e) {
        LOG_ERROR(logging::Category::NET,
            logging::FormatLogMessage("Failed to get peer details: %s", e.what()));
    }
}

void PeerDetailsDialog::onDisconnect()
{
    QMessageBox::StandardButton reply = QMessageBox::question(this,
        tr("Disconnect Peer"),
        tr("Are you sure you want to disconnect this peer?"),
        QMessageBox::Yes | QMessageBox::No);

    if (reply != QMessageBox::Yes) return;

    if (m_nodeInterface) {
        try {
            if (m_nodeInterface->DisconnectPeer(m_peerId)) {
                LOG_INFO(logging::Category::NET,
                    logging::FormatLogMessage("Peer disconnected by user: id=%lld", m_peerId));
                accept();
            } else {
                QMessageBox::critical(this, tr("Error"),
                    tr("Failed to disconnect peer."));
            }
        } catch (const std::exception& e) {
            QMessageBox::critical(this, tr("Error"),
                tr("Failed to disconnect peer: %1").arg(QString::fromStdString(e.what())));
        }
    }
}

void PeerDetailsDialog::onBan()
{
    QString address = m_addressLabel->text();
    if (address.isEmpty() || address == "-") return;

    QMessageBox::StandardButton reply = QMessageBox::question(this,
        tr("Ban Peer"),
        tr("Are you sure you want to ban this peer for 24 hours?\n\nAddress: %1").arg(address),
        QMessageBox::Yes | QMessageBox::No);

    if (reply != QMessageBox::Yes) return;

    // Extract IP from address
    QString ip = address;
    int colonPos = address.lastIndexOf(':');
    if (colonPos > 0 && !address.startsWith('[')) {
        ip = address.left(colonPos);
    } else if (address.startsWith('[')) {
        int bracketEnd = address.indexOf(']');
        if (bracketEnd > 0) {
            ip = address.mid(1, bracketEnd - 1);
        }
    }

    if (m_nodeInterface) {
        try {
            if (m_nodeInterface->BanPeer(ip.toStdString(), 86400)) {  // 24 hours
                LOG_INFO(logging::Category::NET,
                    logging::FormatLogMessage("Peer banned by user: %s", ip.toStdString().c_str()));
                accept();
            } else {
                QMessageBox::critical(this, tr("Error"),
                    tr("Failed to ban peer."));
            }
        } catch (const std::exception& e) {
            QMessageBox::critical(this, tr("Error"),
                tr("Failed to ban peer: %1").arg(QString::fromStdString(e.what())));
        }
    }
}

void PeerDetailsDialog::onCopyAddress()
{
    QString address = m_addressLabel->text();
    if (!address.isEmpty() && address != "-") {
        QApplication::clipboard()->setText(address);
    }
}

QString PeerDetailsDialog::formatBytes(int64_t bytes) const
{
    if (bytes < 1024) {
        return QString("%1 B").arg(bytes);
    } else if (bytes < 1024 * 1024) {
        return QString("%1 KB").arg(bytes / 1024.0, 0, 'f', 1);
    } else if (bytes < 1024 * 1024 * 1024) {
        return QString("%1 MB").arg(bytes / (1024.0 * 1024.0), 0, 'f', 1);
    } else {
        return QString("%1 GB").arg(bytes / (1024.0 * 1024.0 * 1024.0), 0, 'f', 2);
    }
}

} // namespace gui
