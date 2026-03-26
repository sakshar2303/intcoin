// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/debugwindow.h>
#include <qt/guiutil.h>

#include <node/node.h>
#include <sync/syncman.h>
#include <version.h>

#include <QDateTime>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTabWidget>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

namespace gui {

DebugWindow* DebugWindow::s_instance = nullptr;

DebugWindow::DebugWindow(node::Node* node, QWidget* parent)
    : QDialog(parent)
    , m_node(node)
{
    s_instance = this;

    setWindowTitle(tr("Debug Window"));
    setMinimumSize(700, 500);

    m_tabs = new QTabWidget(this);

    setupInfoTab();
    setupNetworkTab();
    setupPeersTab();
    setupLogTab();

    QVBoxLayout* layout = new QVBoxLayout(this);
    layout->addWidget(m_tabs);
    setLayout(layout);

    // Update timer
    m_updateTimer = new QTimer(this);
    connect(m_updateTimer, &QTimer::timeout, this, &DebugWindow::updateInfo);
    connect(m_updateTimer, &QTimer::timeout, this, &DebugWindow::updatePeers);
    m_updateTimer->start(2000);  // Update every 2 seconds

    // Initial update
    updateInfo();
    updatePeers();

    // Log startup info
    if (m_node) {
        auto stats = m_node->GetStats();
        auto config = m_node->GetConfig();
        auto syncProgress = m_node->GetSyncProgress();

        appendLog(tr("Debug window opened"));
        appendLog(tr("Network: %1").arg(config.network == net::ChainType::MAINNET ? "Mainnet" :
                   config.network == net::ChainType::TESTNET ? "Testnet" : "Other"));
        appendLog(tr("Data directory: %1").arg(QString::fromStdString(config.datadir)));
        appendLog(tr("Chain height: %1").arg(stats.chainHeight));
        appendLog(tr("Connections: %1 (in: %2, out: %3)").arg(stats.connectionCount)
                   .arg(stats.inboundCount).arg(stats.outboundCount));

        QString stateStr;
        switch (syncProgress.state) {
            case blocksync::SyncState::IDLE: stateStr = "IDLE"; break;
            case blocksync::SyncState::HEADERS_DOWNLOAD: stateStr = "HEADERS_DOWNLOAD"; break;
            case blocksync::SyncState::BLOCKS_DOWNLOAD: stateStr = "BLOCKS_DOWNLOAD"; break;
            case blocksync::SyncState::COMPLETE: stateStr = "COMPLETE"; break;
        }
        appendLog(tr("Sync state: %1").arg(stateStr));
        appendLog(tr("Header height: %1").arg(syncProgress.headerHeight));
        appendLog(tr("Block height: %1").arg(syncProgress.blockHeight));
        appendLog(tr("Target height: %1").arg(syncProgress.targetHeight));
        appendLog(tr("Sync progress: %1%").arg(static_cast<int>(syncProgress.progress * 100)));

        // Wallet diagnostics
        if (m_node->HasWallet()) {
            auto* wallet = m_node->GetWalletManager();
            if (wallet) {
                auto addresses = wallet->ListAddresses();
                appendLog(tr("Wallet loaded: yes"));
                appendLog(tr("Wallet addresses: %1").arg(addresses.size()));
                for (const auto& addr : addresses) {
                    appendLog(tr("  - %1").arg(QString::fromStdString(addr.address)));
                }
            }
        } else {
            appendLog(tr("Wallet loaded: no"));
        }
    } else {
        appendLog(tr("ERROR: Node pointer is null!"));
    }
}

DebugWindow::~DebugWindow()
{
    if (s_instance == this) {
        s_instance = nullptr;
    }
    if (m_updateTimer) {
        m_updateTimer->stop();
    }
}

void DebugWindow::setupInfoTab()
{
    QWidget* tab = new QWidget();
    QVBoxLayout* layout = new QVBoxLayout(tab);

    // General info group
    QGroupBox* generalGroup = new QGroupBox(tr("General"));
    QGridLayout* generalLayout = new QGridLayout(generalGroup);

    generalLayout->addWidget(new QLabel(tr("Client Version:")), 0, 0);
    m_versionLabel = new QLabel(QString::fromStdString(version::GetVersionString()));
    m_versionLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    generalLayout->addWidget(m_versionLabel, 0, 1);

    generalLayout->addWidget(new QLabel(tr("Network:")), 1, 0);
    m_networkLabel = new QLabel("-");
    m_networkLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    generalLayout->addWidget(m_networkLabel, 1, 1);

    generalLayout->addWidget(new QLabel(tr("Data Directory:")), 2, 0);
    m_dataDirLabel = new QLabel("-");
    m_dataDirLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_dataDirLabel->setWordWrap(true);
    generalLayout->addWidget(m_dataDirLabel, 2, 1);

    generalLayout->setColumnStretch(1, 1);
    layout->addWidget(generalGroup);

    // Blockchain info group
    QGroupBox* chainGroup = new QGroupBox(tr("Blockchain"));
    QGridLayout* chainLayout = new QGridLayout(chainGroup);

    chainLayout->addWidget(new QLabel(tr("Current Block Height:")), 0, 0);
    m_heightLabel = new QLabel("0");
    m_heightLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    chainLayout->addWidget(m_heightLabel, 0, 1);

    chainLayout->addWidget(new QLabel(tr("Best Block Hash:")), 1, 0);
    m_bestBlockLabel = new QLabel("-");
    m_bestBlockLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_bestBlockLabel->setFont(GetMonospaceFont());
    chainLayout->addWidget(m_bestBlockLabel, 1, 1);

    chainLayout->addWidget(new QLabel(tr("Best Block Time:")), 2, 0);
    m_bestBlockTimeLabel = new QLabel("-");
    m_bestBlockTimeLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    chainLayout->addWidget(m_bestBlockTimeLabel, 2, 1);

    chainLayout->addWidget(new QLabel(tr("Sync State:")), 3, 0);
    m_syncStateLabel = new QLabel("-");
    chainLayout->addWidget(m_syncStateLabel, 3, 1);

    chainLayout->addWidget(new QLabel(tr("Sync Progress:")), 4, 0);
    m_syncProgressLabel = new QLabel("0%");
    chainLayout->addWidget(m_syncProgressLabel, 4, 1);

    chainLayout->addWidget(new QLabel(tr("Header Height:")), 5, 0);
    m_headerHeightLabel = new QLabel("0");
    chainLayout->addWidget(m_headerHeightLabel, 5, 1);

    chainLayout->addWidget(new QLabel(tr("Target Height:")), 6, 0);
    m_targetHeightLabel = new QLabel("0");
    chainLayout->addWidget(m_targetHeightLabel, 6, 1);

    chainLayout->setColumnStretch(1, 1);
    layout->addWidget(chainGroup);

    // Mempool info group
    QGroupBox* mempoolGroup = new QGroupBox(tr("Mempool"));
    QGridLayout* mempoolLayout = new QGridLayout(mempoolGroup);

    mempoolLayout->addWidget(new QLabel(tr("Transactions:")), 0, 0);
    m_mempoolSizeLabel = new QLabel("0");
    mempoolLayout->addWidget(m_mempoolSizeLabel, 0, 1);

    mempoolLayout->addWidget(new QLabel(tr("Memory Usage:")), 1, 0);
    m_mempoolBytesLabel = new QLabel("0 B");
    mempoolLayout->addWidget(m_mempoolBytesLabel, 1, 1);

    mempoolLayout->setColumnStretch(1, 1);
    layout->addWidget(mempoolGroup);

    layout->addStretch();
    m_tabs->addTab(tab, tr("Information"));
}

void DebugWindow::setupNetworkTab()
{
    QWidget* tab = new QWidget();
    QVBoxLayout* layout = new QVBoxLayout(tab);

    // Connection info group
    QGroupBox* connGroup = new QGroupBox(tr("Connections"));
    QGridLayout* connLayout = new QGridLayout(connGroup);

    connLayout->addWidget(new QLabel(tr("Total Connections:")), 0, 0);
    m_connectionsLabel = new QLabel("0");
    connLayout->addWidget(m_connectionsLabel, 0, 1);

    connLayout->addWidget(new QLabel(tr("Inbound:")), 1, 0);
    m_inboundLabel = new QLabel("0");
    connLayout->addWidget(m_inboundLabel, 1, 1);

    connLayout->addWidget(new QLabel(tr("Outbound:")), 2, 0);
    m_outboundLabel = new QLabel("0");
    connLayout->addWidget(m_outboundLabel, 2, 1);

    connLayout->setColumnStretch(1, 1);
    layout->addWidget(connGroup);

    layout->addStretch();
    m_tabs->addTab(tab, tr("Network"));
}

void DebugWindow::setupPeersTab()
{
    QWidget* tab = new QWidget();
    QVBoxLayout* layout = new QVBoxLayout(tab);

    m_peersTable = new QTableWidget();
    m_peersTable->setColumnCount(5);
    m_peersTable->setHorizontalHeaderLabels({
        tr("ID"), tr("Address"), tr("Version"), tr("Subversion"), tr("Height")
    });
    m_peersTable->horizontalHeader()->setStretchLastSection(true);
    m_peersTable->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    m_peersTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_peersTable->setSelectionMode(QAbstractItemView::SingleSelection);
    m_peersTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_peersTable->verticalHeader()->hide();
    m_peersTable->setAlternatingRowColors(true);

    layout->addWidget(m_peersTable);
    m_tabs->addTab(tab, tr("Peers"));
}

void DebugWindow::setupLogTab()
{
    QWidget* tab = new QWidget();
    QVBoxLayout* layout = new QVBoxLayout(tab);

    m_logOutput = new QPlainTextEdit();
    m_logOutput->setReadOnly(true);
    m_logOutput->setFont(GetMonospaceFont());
    m_logOutput->setMaximumBlockCount(1000);  // Limit to 1000 lines
    layout->addWidget(m_logOutput);

    // Buttons
    QHBoxLayout* btnLayout = new QHBoxLayout();
    btnLayout->addStretch();

    QPushButton* clearBtn = new QPushButton(tr("Clear"));
    connect(clearBtn, &QPushButton::clicked, this, &DebugWindow::clearLog);
    btnLayout->addWidget(clearBtn);

    layout->addLayout(btnLayout);
    m_tabs->addTab(tab, tr("Debug Log"));
}

void DebugWindow::updateInfo()
{
    if (!m_node) return;

    auto stats = m_node->GetStats();
    auto config = m_node->GetConfig();

    // Update network
    QString network;
    switch (config.network) {
        case net::ChainType::MAINNET: network = "Mainnet"; break;
        case net::ChainType::TESTNET: network = "Testnet"; break;
        case net::ChainType::SIGNET: network = "Signet"; break;
        case net::ChainType::REGTEST: network = "Regtest"; break;
    }
    m_networkLabel->setText(network);
    m_dataDirLabel->setText(QString::fromStdString(config.datadir));

    // Update chain info
    m_heightLabel->setText(QString::number(stats.chainHeight));
    m_bestBlockLabel->setText(QString::fromStdString(stats.bestBlockHash.ToString()));

    if (stats.bestBlockTime > 0) {
        QDateTime blockTime = QDateTime::fromSecsSinceEpoch(stats.bestBlockTime);
        m_bestBlockTimeLabel->setText(blockTime.toString(Qt::ISODate));
    }

    // Get detailed sync progress
    auto syncProgress = m_node->GetSyncProgress();

    // Update sync state
    QString stateStr;
    switch (syncProgress.state) {
        case blocksync::SyncState::IDLE: stateStr = "IDLE"; break;
        case blocksync::SyncState::HEADERS_DOWNLOAD: stateStr = "HEADERS_DOWNLOAD"; break;
        case blocksync::SyncState::BLOCKS_DOWNLOAD: stateStr = "BLOCKS_DOWNLOAD"; break;
        case blocksync::SyncState::COMPLETE: stateStr = "COMPLETE"; break;
    }
    m_syncStateLabel->setText(stateStr);

    int percent = static_cast<int>(syncProgress.progress * 100);
    m_syncProgressLabel->setText(QString("%1%").arg(percent));
    m_headerHeightLabel->setText(QString::number(syncProgress.headerHeight));
    m_targetHeightLabel->setText(QString::number(syncProgress.targetHeight));

    // Update mempool
    m_mempoolSizeLabel->setText(QString::number(stats.mempoolSize));
    m_mempoolBytesLabel->setText(FormatBytes(stats.mempoolBytes));

    // Update network
    m_connectionsLabel->setText(QString::number(stats.connectionCount));
    m_inboundLabel->setText(QString::number(stats.inboundCount));
    m_outboundLabel->setText(QString::number(stats.outboundCount));
}

void DebugWindow::updatePeers()
{
    // For now, just show basic peer count
    // Full peer info would require exposing more from the node
    if (!m_node) return;

    auto stats = m_node->GetStats();

    // Clear and show placeholder if no detailed peer info available
    m_peersTable->setRowCount(0);

    if (stats.connectionCount == 0) {
        return;
    }

    // Add a summary row showing connection counts
    m_peersTable->setRowCount(1);
    m_peersTable->setItem(0, 0, new QTableWidgetItem("-"));
    m_peersTable->setItem(0, 1, new QTableWidgetItem(
        tr("%1 connections (%2 in, %3 out)")
            .arg(stats.connectionCount)
            .arg(stats.inboundCount)
            .arg(stats.outboundCount)));
    m_peersTable->setItem(0, 2, new QTableWidgetItem("-"));
    m_peersTable->setItem(0, 3, new QTableWidgetItem("-"));
    m_peersTable->setItem(0, 4, new QTableWidgetItem("-"));
}

void DebugWindow::appendLog(const QString& message)
{
    QMutexLocker locker(&m_logMutex);
    if (m_logOutput) {
        QString timestamp = QDateTime::currentDateTime().toString("hh:mm:ss");
        m_logOutput->appendPlainText(QString("[%1] %2").arg(timestamp, message));
    }
}

void DebugWindow::clearLog()
{
    QMutexLocker locker(&m_logMutex);
    if (m_logOutput) {
        m_logOutput->clear();
    }
}

} // namespace gui
