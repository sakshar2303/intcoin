// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/pages/lightningpage.h>
#include <qt/nodeinterface.h>
#include <qt/intcoinamount.h>
#include <qt/models/lightningchannelmodel.h>
#include <qt/models/lightningpaymentmodel.h>
#include <qt/models/lightningpeermodel.h>
#include <qt/dialogs/openchanneldialog.h>
#include <qt/dialogs/closechanneldialog.h>
#include <qt/dialogs/createinvoicedialog.h>
#include <qt/dialogs/payinvoicedialog.h>

#include <util/logging.h>

#include <QApplication>
#include <QClipboard>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QStackedWidget>
#include <QTableView>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>

namespace gui {

LightningPage::LightningPage(INodeInterface* nodeInterface, QWidget* parent)
    : QWidget(parent)
    , m_nodeInterface(nodeInterface)
{
    setupUI();

    // Check initial Lightning state
    bool enabled = m_nodeInterface && m_nodeInterface->IsLightningEnabled();
    onLightningStateChanged(enabled);

    LOG_DEBUG(logging::Category::NET, "LightningPage initialized");
}

LightningPage::~LightningPage()
{
    if (m_channelModel) {
        m_channelModel->setAutoRefreshInterval(0);
    }
    if (m_paymentModel) {
        m_paymentModel->setAutoRefreshInterval(0);
    }
    if (m_peerModel) {
        m_peerModel->setAutoRefreshInterval(0);
    }
}

void LightningPage::setupUI()
{
    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(0, 0, 0, 0);

    m_stack = new QStackedWidget(this);

    // Disabled page (shown when Lightning is not enabled)
    m_disabledPage = new QWidget(m_stack);
    QVBoxLayout* disabledLayout = new QVBoxLayout(m_disabledPage);
    disabledLayout->addStretch();

    QLabel* disabledLabel = new QLabel(
        tr("<h2>Lightning Network Not Available</h2>"
           "<p>Lightning Network functionality is not enabled on this node.</p>"
           "<p>To enable Lightning, start intcoind with the <code>-lightning</code> option.</p>"),
        m_disabledPage);
    disabledLabel->setAlignment(Qt::AlignCenter);
    disabledLabel->setWordWrap(true);
    disabledLayout->addWidget(disabledLabel);

    disabledLayout->addStretch();
    m_stack->addWidget(m_disabledPage);

    // Main page (shown when Lightning is enabled)
    m_mainPage = new QWidget(m_stack);
    QVBoxLayout* enabledLayout = new QVBoxLayout(m_mainPage);
    enabledLayout->setContentsMargins(16, 16, 16, 16);

    m_tabs = new QTabWidget(m_mainPage);

    // Create tabs
    QWidget* overviewTab = new QWidget(m_tabs);
    setupOverviewTab(overviewTab);
    m_tabs->addTab(overviewTab, tr("Overview"));

    QWidget* channelsTab = new QWidget(m_tabs);
    setupChannelsTab(channelsTab);
    m_tabs->addTab(channelsTab, tr("Channels"));

    QWidget* paymentsTab = new QWidget(m_tabs);
    setupPaymentsTab(paymentsTab);
    m_tabs->addTab(paymentsTab, tr("Payments"));

    QWidget* peersTab = new QWidget(m_tabs);
    setupPeersTab(peersTab);
    m_tabs->addTab(peersTab, tr("Peers"));

    enabledLayout->addWidget(m_tabs);
    m_stack->addWidget(m_mainPage);

    mainLayout->addWidget(m_stack);
}

void LightningPage::setupOverviewTab(QWidget* tab)
{
    QVBoxLayout* layout = new QVBoxLayout(tab);
    layout->setSpacing(16);

    // Node info group
    QGroupBox* nodeGroup = new QGroupBox(tr("Node Information"), tab);
    QFormLayout* nodeLayout = new QFormLayout(nodeGroup);

    m_nodeIdLabel = new QLabel(nodeGroup);
    m_nodeIdLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    nodeLayout->addRow(tr("Node ID:"), m_nodeIdLabel);

    m_aliasLabel = new QLabel(nodeGroup);
    nodeLayout->addRow(tr("Alias:"), m_aliasLabel);

    m_syncedLabel = new QLabel(nodeGroup);
    nodeLayout->addRow(tr("Status:"), m_syncedLabel);

    layout->addWidget(nodeGroup);

    // Channel summary group
    QGroupBox* summaryGroup = new QGroupBox(tr("Channel Summary"), tab);
    QFormLayout* summaryLayout = new QFormLayout(summaryGroup);

    m_channelsLabel = new QLabel(summaryGroup);
    summaryLayout->addRow(tr("Channels:"), m_channelsLabel);

    m_localBalanceLabel = new QLabel(summaryGroup);
    summaryLayout->addRow(tr("Local Balance:"), m_localBalanceLabel);

    m_remoteBalanceLabel = new QLabel(summaryGroup);
    summaryLayout->addRow(tr("Remote Balance:"), m_remoteBalanceLabel);

    m_capacityLabel = new QLabel(summaryGroup);
    summaryLayout->addRow(tr("Total Capacity:"), m_capacityLabel);

    layout->addWidget(summaryGroup);

    // Quick actions
    QGroupBox* actionsGroup = new QGroupBox(tr("Quick Actions"), tab);
    QHBoxLayout* actionsLayout = new QHBoxLayout(actionsGroup);

    QPushButton* openBtn = new QPushButton(tr("Open Channel"), actionsGroup);
    connect(openBtn, &QPushButton::clicked, this, &LightningPage::onOpenChannel);
    actionsLayout->addWidget(openBtn);

    QPushButton* invoiceBtn = new QPushButton(tr("Create Invoice"), actionsGroup);
    connect(invoiceBtn, &QPushButton::clicked, this, &LightningPage::onCreateInvoice);
    actionsLayout->addWidget(invoiceBtn);

    QPushButton* payBtn = new QPushButton(tr("Pay Invoice"), actionsGroup);
    connect(payBtn, &QPushButton::clicked, this, &LightningPage::onPayInvoice);
    actionsLayout->addWidget(payBtn);

    actionsLayout->addStretch();

    layout->addWidget(actionsGroup);
    layout->addStretch();
}

void LightningPage::setupChannelsTab(QWidget* tab)
{
    QVBoxLayout* layout = new QVBoxLayout(tab);

    // Channel table
    m_channelModel = new LightningChannelModel(m_nodeInterface, this);
    connect(m_channelModel, &LightningChannelModel::lightningStateChanged,
            this, &LightningPage::onLightningStateChanged);

    m_channelTable = new QTableView(tab);
    m_channelTable->setModel(m_channelModel);
    m_channelTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_channelTable->setSelectionMode(QAbstractItemView::SingleSelection);
    m_channelTable->setAlternatingRowColors(true);
    m_channelTable->setSortingEnabled(true);
    m_channelTable->setContextMenuPolicy(Qt::CustomContextMenu);
    m_channelTable->verticalHeader()->hide();
    m_channelTable->horizontalHeader()->setStretchLastSection(true);

    // Column widths
    m_channelTable->setColumnWidth(static_cast<int>(ChannelColumn::Status), 100);
    m_channelTable->setColumnWidth(static_cast<int>(ChannelColumn::Peer), 150);
    m_channelTable->setColumnWidth(static_cast<int>(ChannelColumn::Capacity), 120);
    m_channelTable->setColumnWidth(static_cast<int>(ChannelColumn::LocalBalance), 120);
    m_channelTable->setColumnWidth(static_cast<int>(ChannelColumn::RemoteBalance), 120);

    connect(m_channelTable, &QTableView::customContextMenuRequested,
            this, &LightningPage::onChannelContextMenu);
    connect(m_channelTable, &QTableView::doubleClicked,
            this, &LightningPage::onChannelDoubleClicked);

    layout->addWidget(m_channelTable, 1);

    // Button bar
    QHBoxLayout* buttonLayout = new QHBoxLayout();

    m_openChannelBtn = new QPushButton(tr("Open Channel"), tab);
    connect(m_openChannelBtn, &QPushButton::clicked, this, &LightningPage::onOpenChannel);
    buttonLayout->addWidget(m_openChannelBtn);

    m_closeChannelBtn = new QPushButton(tr("Close Channel"), tab);
    connect(m_closeChannelBtn, &QPushButton::clicked, this, &LightningPage::onCloseChannel);
    buttonLayout->addWidget(m_closeChannelBtn);

    buttonLayout->addStretch();

    QPushButton* refreshBtn = new QPushButton(tr("Refresh"), tab);
    connect(refreshBtn, &QPushButton::clicked, this, [this]() {
        m_channelModel->refresh();
    });
    buttonLayout->addWidget(refreshBtn);

    layout->addLayout(buttonLayout);

    // Auto-refresh
    m_channelModel->setAutoRefreshInterval(10000);  // 10 seconds
}

void LightningPage::setupPaymentsTab(QWidget* tab)
{
    QVBoxLayout* layout = new QVBoxLayout(tab);

    // Payment table
    m_paymentModel = new LightningPaymentModel(m_nodeInterface, this);

    m_paymentTable = new QTableView(tab);
    m_paymentTable->setModel(m_paymentModel);
    m_paymentTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_paymentTable->setSelectionMode(QAbstractItemView::SingleSelection);
    m_paymentTable->setAlternatingRowColors(true);
    m_paymentTable->setSortingEnabled(true);
    m_paymentTable->setContextMenuPolicy(Qt::CustomContextMenu);
    m_paymentTable->verticalHeader()->hide();
    m_paymentTable->horizontalHeader()->setStretchLastSection(true);

    // Column widths
    m_paymentTable->setColumnWidth(static_cast<int>(PaymentColumn::Direction), 80);
    m_paymentTable->setColumnWidth(static_cast<int>(PaymentColumn::Status), 80);
    m_paymentTable->setColumnWidth(static_cast<int>(PaymentColumn::Amount), 120);
    m_paymentTable->setColumnWidth(static_cast<int>(PaymentColumn::Fee), 80);
    m_paymentTable->setColumnWidth(static_cast<int>(PaymentColumn::Date), 140);

    connect(m_paymentTable, &QTableView::customContextMenuRequested,
            this, &LightningPage::onPaymentContextMenu);

    layout->addWidget(m_paymentTable, 1);

    // Button bar
    QHBoxLayout* buttonLayout = new QHBoxLayout();

    m_createInvoiceBtn = new QPushButton(tr("Create Invoice"), tab);
    connect(m_createInvoiceBtn, &QPushButton::clicked, this, &LightningPage::onCreateInvoice);
    buttonLayout->addWidget(m_createInvoiceBtn);

    m_payInvoiceBtn = new QPushButton(tr("Pay Invoice"), tab);
    connect(m_payInvoiceBtn, &QPushButton::clicked, this, &LightningPage::onPayInvoice);
    buttonLayout->addWidget(m_payInvoiceBtn);

    buttonLayout->addStretch();

    QPushButton* refreshBtn = new QPushButton(tr("Refresh"), tab);
    connect(refreshBtn, &QPushButton::clicked, this, [this]() {
        m_paymentModel->refresh();
    });
    buttonLayout->addWidget(refreshBtn);

    layout->addLayout(buttonLayout);

    // Auto-refresh
    m_paymentModel->setAutoRefreshInterval(15000);  // 15 seconds
}

void LightningPage::setupPeersTab(QWidget* tab)
{
    QVBoxLayout* layout = new QVBoxLayout(tab);

    // Peer table with model
    m_peerModel = new LightningPeerModel(m_nodeInterface, this);

    m_peerTable = new QTableView(tab);
    m_peerTable->setModel(m_peerModel);
    m_peerTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_peerTable->setSelectionMode(QAbstractItemView::SingleSelection);
    m_peerTable->setAlternatingRowColors(true);
    m_peerTable->setSortingEnabled(true);
    m_peerTable->setContextMenuPolicy(Qt::CustomContextMenu);
    m_peerTable->verticalHeader()->hide();
    m_peerTable->horizontalHeader()->setStretchLastSection(true);

    // Column widths
    m_peerTable->setColumnWidth(static_cast<int>(PeerColumn::Status), 100);
    m_peerTable->setColumnWidth(static_cast<int>(PeerColumn::NodeId), 150);
    m_peerTable->setColumnWidth(static_cast<int>(PeerColumn::Alias), 150);
    m_peerTable->setColumnWidth(static_cast<int>(PeerColumn::Address), 200);
    m_peerTable->setColumnWidth(static_cast<int>(PeerColumn::Channels), 80);
    m_peerTable->setColumnWidth(static_cast<int>(PeerColumn::BytesSent), 100);

    // Context menu for peer actions
    connect(m_peerTable, &QTableView::customContextMenuRequested,
            this, [this](const QPoint& pos) {
        QModelIndex index = m_peerTable->indexAt(pos);
        if (!index.isValid()) return;

        const auto* peer = m_peerModel->getPeerAtRow(index.row());
        if (!peer) return;

        QMenu menu(this);
        QString nodeId = QString::fromStdString(peer->nodeId);

        QAction* copyAction = menu.addAction(tr("Copy Node ID"));
        connect(copyAction, &QAction::triggered, this, [nodeId]() {
            QApplication::clipboard()->setText(nodeId);
        });

        if (peer->connected) {
            menu.addSeparator();
            QAction* disconnectAction = menu.addAction(tr("Disconnect"));
            connect(disconnectAction, &QAction::triggered, this, [this, nodeId]() {
                if (m_nodeInterface->DisconnectLightningPeer(nodeId.toStdString())) {
                    m_peerModel->refresh();
                }
            });
        }

        menu.exec(m_peerTable->viewport()->mapToGlobal(pos));
    });

    layout->addWidget(m_peerTable, 1);

    // Button bar
    QHBoxLayout* buttonLayout = new QHBoxLayout();

    m_connectPeerBtn = new QPushButton(tr("Connect Peer"), tab);
    connect(m_connectPeerBtn, &QPushButton::clicked, this, &LightningPage::onConnectPeer);
    buttonLayout->addWidget(m_connectPeerBtn);

    m_disconnectPeerBtn = new QPushButton(tr("Disconnect Peer"), tab);
    connect(m_disconnectPeerBtn, &QPushButton::clicked, this, &LightningPage::onDisconnectPeer);
    buttonLayout->addWidget(m_disconnectPeerBtn);

    buttonLayout->addStretch();

    QPushButton* refreshBtn = new QPushButton(tr("Refresh"), tab);
    connect(refreshBtn, &QPushButton::clicked, this, &LightningPage::updatePeerList);
    buttonLayout->addWidget(refreshBtn);

    layout->addLayout(buttonLayout);
}

void LightningPage::refresh()
{
    if (!m_nodeInterface || !m_nodeInterface->IsLightningEnabled()) {
        return;
    }

    updateOverview();
    m_channelModel->refresh();
    m_paymentModel->refresh();
    updatePeerList();
}

void LightningPage::updateOverview()
{
    if (!m_nodeInterface) return;

    try {
        LightningInfo info = m_nodeInterface->GetLightningInfo();

        // Node ID (truncated for display)
        QString nodeIdDisplay = QString::fromStdString(
            info.nodeId.substr(0, 32) + "..." + info.nodeId.substr(info.nodeId.length() - 8));
        m_nodeIdLabel->setText(nodeIdDisplay);
        m_nodeIdLabel->setToolTip(QString::fromStdString(info.nodeId));

        m_aliasLabel->setText(QString::fromStdString(info.alias));
        m_syncedLabel->setText(info.synced ? tr("Synced") : tr("Syncing..."));

        // Channel summary
        m_channelsLabel->setText(tr("%1 active, %2 pending")
            .arg(info.numActiveChannels)
            .arg(info.numPendingChannels));

        m_localBalanceLabel->setText(INTcoinAmount::Format(info.localBalance));
        m_remoteBalanceLabel->setText(INTcoinAmount::Format(info.remoteBalance));
        m_capacityLabel->setText(INTcoinAmount::Format(info.totalCapacity));

    } catch (const std::exception& e) {
        LOG_ERROR(logging::Category::NET,
            logging::FormatLogMessage("Failed to update overview: %s", e.what()));
    }
}

void LightningPage::updatePeerList()
{
    if (m_peerModel) {
        m_peerModel->refresh();
    }
}

void LightningPage::onLightningStateChanged(bool enabled)
{
    m_stack->setCurrentWidget(enabled ? m_mainPage : m_disabledPage);

    if (enabled) {
        refresh();
    }

    Q_EMIT lightningStatusChanged(enabled);
}

void LightningPage::onOpenChannel()
{
    OpenChannelDialog dialog(m_nodeInterface, this);
    connect(&dialog, &OpenChannelDialog::channelOpened, this, [this](const QString& channelId) {
        LOG_INFO(logging::Category::NET,
            logging::FormatLogMessage("Channel opened via UI: %s", channelId.toStdString().c_str()));
        m_channelModel->refresh();
        updateOverview();
    });
    dialog.exec();
}

void LightningPage::onCloseChannel()
{
    QModelIndex index = m_channelTable->currentIndex();
    if (!index.isValid()) {
        QMessageBox::information(this, tr("No Channel Selected"),
            tr("Please select a channel to close."));
        return;
    }

    const LightningChannel* channel = m_channelModel->getChannelAtRow(index.row());
    if (!channel) return;

    CloseChannelDialog dialog(m_nodeInterface, *channel, this);
    connect(&dialog, &CloseChannelDialog::channelClosed,
            this, [this](const QString& channelId, const QString& txId) {
        LOG_INFO(logging::Category::NET,
            logging::FormatLogMessage("Channel closed via UI: %s, tx=%s",
                channelId.toStdString().c_str(), txId.toStdString().c_str()));
        m_channelModel->refresh();
        updateOverview();
    });
    dialog.exec();
}

void LightningPage::onChannelContextMenu(const QPoint& pos)
{
    QModelIndex index = m_channelTable->indexAt(pos);
    if (!index.isValid()) return;

    const LightningChannel* channel = m_channelModel->getChannelAtRow(index.row());
    if (!channel) return;

    QMenu menu(this);

    QAction* copyIdAction = menu.addAction(tr("Copy Channel ID"));
    connect(copyIdAction, &QAction::triggered, this, [channel]() {
        QApplication::clipboard()->setText(QString::fromStdString(channel->channelId));
    });

    QAction* copyPeerAction = menu.addAction(tr("Copy Peer ID"));
    connect(copyPeerAction, &QAction::triggered, this, [channel]() {
        QApplication::clipboard()->setText(QString::fromStdString(channel->remotePubKey));
    });

    menu.addSeparator();

    if (channel->state == ChannelState::OPEN) {
        QAction* closeAction = menu.addAction(tr("Close Channel..."));
        connect(closeAction, &QAction::triggered, this, &LightningPage::onCloseChannel);
    }

    menu.exec(m_channelTable->viewport()->mapToGlobal(pos));
}

void LightningPage::onChannelDoubleClicked(const QModelIndex& index)
{
    const LightningChannel* channel = m_channelModel->getChannelAtRow(index.row());
    if (!channel) return;

    // Show channel details
    QString details = tr(
        "Channel ID: %1\n"
        "Short Channel ID: %2\n"
        "Peer: %3 (%4)\n\n"
        "Capacity: %5\n"
        "Local Balance: %6\n"
        "Remote Balance: %7\n\n"
        "State: %8\n"
        "Active: %9\n"
        "Public: %10\n"
        "Confirmations: %11")
        .arg(QString::fromStdString(channel->channelId))
        .arg(QString::fromStdString(channel->shortChannelId.empty() ? "N/A" : channel->shortChannelId))
        .arg(QString::fromStdString(channel->remoteAlias.empty() ? "Unknown" : channel->remoteAlias))
        .arg(QString::fromStdString(channel->remotePubKey.substr(0, 24) + "..."))
        .arg(INTcoinAmount::Format(channel->capacity))
        .arg(INTcoinAmount::Format(channel->localBalance))
        .arg(INTcoinAmount::Format(channel->remoteBalance))
        .arg(m_channelModel->data(m_channelModel->index(index.row(), 0), Qt::DisplayRole).toString())
        .arg(channel->isActive ? tr("Yes") : tr("No"))
        .arg(channel->isPublic ? tr("Yes") : tr("No"))
        .arg(channel->confirmations);

    QMessageBox::information(this, tr("Channel Details"), details);
}

void LightningPage::onCreateInvoice()
{
    CreateInvoiceDialog dialog(m_nodeInterface, this);
    connect(&dialog, &CreateInvoiceDialog::invoiceCreated, this, [this](const QString& invoice) {
        LOG_INFO(logging::Category::NET, "Invoice created via UI");
        m_paymentModel->refresh();
    });
    dialog.exec();
}

void LightningPage::onPayInvoice()
{
    PayInvoiceDialog dialog(m_nodeInterface, this);
    connect(&dialog, &PayInvoiceDialog::paymentSent,
            this, [this](const QString& hash, int64_t amount, int64_t fee) {
        LOG_INFO(logging::Category::NET,
            logging::FormatLogMessage("Payment sent via UI: %s, amount=%ld, fee=%ld",
                hash.toStdString().c_str(), amount, fee));
        m_paymentModel->refresh();
        updateOverview();
    });
    dialog.exec();
}

void LightningPage::onPaymentContextMenu(const QPoint& pos)
{
    QModelIndex index = m_paymentTable->indexAt(pos);
    if (!index.isValid()) return;

    const PaymentRecord* record = m_paymentModel->getRecordAtRow(index.row());
    if (!record) return;

    QMenu menu(this);

    QAction* copyHashAction = menu.addAction(tr("Copy Payment Hash"));
    connect(copyHashAction, &QAction::triggered, this, [record]() {
        QApplication::clipboard()->setText(QString::fromStdString(record->paymentHash));
    });

    if (!record->preimage.empty()) {
        QAction* copyPreimageAction = menu.addAction(tr("Copy Preimage"));
        connect(copyPreimageAction, &QAction::triggered, this, [record]() {
            QApplication::clipboard()->setText(QString::fromStdString(record->preimage));
        });
    }

    if (!record->paymentRequest.empty()) {
        QAction* copyInvoiceAction = menu.addAction(tr("Copy Invoice"));
        connect(copyInvoiceAction, &QAction::triggered, this, [record]() {
            QApplication::clipboard()->setText(QString::fromStdString(record->paymentRequest));
        });
    }

    menu.exec(m_paymentTable->viewport()->mapToGlobal(pos));
}

void LightningPage::onConnectPeer()
{
    QString input = QInputDialog::getText(this, tr("Connect Peer"),
        tr("Enter peer address (pubkey@host:port):"));

    if (input.isEmpty()) return;

    // Parse pubkey@host:port
    int atPos = input.indexOf('@');
    if (atPos <= 0) {
        QMessageBox::warning(this, tr("Invalid Format"),
            tr("Please enter address in format: pubkey@host:port"));
        return;
    }

    QString nodeId = input.left(atPos);
    QString address = input.mid(atPos + 1);

    try {
        bool success = m_nodeInterface->ConnectLightningPeer(
            nodeId.toStdString(), address.toStdString());

        if (success) {
            QMessageBox::information(this, tr("Peer Connected"),
                tr("Successfully connected to peer."));
            updatePeerList();
        } else {
            QMessageBox::warning(this, tr("Connection Failed"),
                tr("Failed to connect to peer."));
        }
    } catch (const std::exception& e) {
        QMessageBox::critical(this, tr("Error"),
            tr("Failed to connect: %1").arg(e.what()));
    }
}

void LightningPage::onDisconnectPeer()
{
    QString nodeId = QInputDialog::getText(this, tr("Disconnect Peer"),
        tr("Enter peer node ID to disconnect:"));

    if (nodeId.isEmpty()) return;

    try {
        bool success = m_nodeInterface->DisconnectLightningPeer(nodeId.toStdString());

        if (success) {
            QMessageBox::information(this, tr("Peer Disconnected"),
                tr("Successfully disconnected from peer."));
            updatePeerList();
        } else {
            QMessageBox::warning(this, tr("Disconnect Failed"),
                tr("Failed to disconnect from peer."));
        }
    } catch (const std::exception& e) {
        QMessageBox::critical(this, tr("Error"),
            tr("Failed to disconnect: %1").arg(e.what()));
    }
}

} // namespace gui
