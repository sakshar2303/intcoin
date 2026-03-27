// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/debugwindow.h>
#include <qt/dialogs/banlistdialog.h>
#include <qt/dialogs/peerdetailsdialog.h>
#include <qt/guiconstants.h>
#include <qt/guiutil.h>
#include <qt/models/peertablemodel.h>
#include <qt/nodeinterface.h>
#include <qt/rpcconsole.h>

#include <sync/syncman.h>
#include <util/logging.h>
#include <version.h>
#include <wallet/walletmanager.h>

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDateTime>
#include <QFileDialog>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QTabWidget>
#include <QTableView>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

namespace gui {

DebugWindow* DebugWindow::s_instance = nullptr;

DebugWindow::DebugWindow(INodeInterface* nodeInterface, QWidget* parent)
    : QDialog(parent)
    , m_nodeInterface(nodeInterface)
{
    s_instance = this;

    setWindowTitle(tr("Debug Window"));
    setMinimumSize(700, 500);

    m_tabs = new QTabWidget(this);

    setupInfoTab();
    setupNetworkTab();
    setupPeersTab();
    setupConsoleTab();
    setupLogTab();

    QVBoxLayout* layout = new QVBoxLayout(this);
    layout->addWidget(m_tabs);
    setLayout(layout);

    // Update timer
    m_updateTimer = new QTimer(this);
    connect(m_updateTimer, &QTimer::timeout, this, &DebugWindow::updateInfo);
    m_updateTimer->start(2000);  // Update every 2 seconds

    // Initial update
    updateInfo();

    // Log startup info
    if (m_nodeInterface) {
        auto blockchainInfo = m_nodeInterface->GetBlockchainInfo();
        auto networkInfo = m_nodeInterface->GetNetworkInfo();
        auto syncProgress = m_nodeInterface->GetSyncProgress();

        appendLog(tr("Debug window opened"));
        appendLog(tr("Network: %1").arg(QString::fromStdString(blockchainInfo.chain)));
        appendLog(tr("Mode: %1").arg(m_nodeInterface->IsLocal() ? "Embedded" : "Remote"));
        appendLog(tr("Chain height: %1").arg(blockchainInfo.blocks));
        appendLog(tr("Connections: %1 (in: %2, out: %3)").arg(networkInfo.connections)
                   .arg(networkInfo.connectionsIn).arg(networkInfo.connectionsOut));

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
        if (m_nodeInterface->HasWallet()) {
            auto addresses = m_nodeInterface->ListAddresses();
            appendLog(tr("Wallet loaded: yes"));
            appendLog(tr("Wallet addresses: %1").arg(addresses.size()));
            for (const auto& addr : addresses) {
                appendLog(tr("  - %1").arg(QString::fromStdString(addr.address)));
            }
        } else {
            appendLog(tr("Wallet loaded: no"));
        }
    } else {
        appendLog(tr("ERROR: Node interface is null!"));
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

    // Peer count header
    QHBoxLayout* headerLayout = new QHBoxLayout();
    m_peerCountLabel = new QLabel(tr("Connected Peers: 0 (In: 0, Out: 0)"), this);
    m_peerCountLabel->setStyleSheet("font-weight: bold;");
    headerLayout->addWidget(m_peerCountLabel);
    headerLayout->addStretch();

    m_banListBtn = new QPushButton(tr("View Ban List..."), this);
    connect(m_banListBtn, &QPushButton::clicked, this, &DebugWindow::onShowBanList);
    headerLayout->addWidget(m_banListBtn);
    layout->addLayout(headerLayout);

    // Peer table with model
    m_peerModel = new PeerTableModel(m_nodeInterface, this);
    connect(m_peerModel, &PeerTableModel::peerCountChanged, this, &DebugWindow::onPeerCountChanged);

    m_peersTableView = new QTableView(this);
    m_peersTableView->setModel(m_peerModel);
    m_peersTableView->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_peersTableView->setSelectionMode(QAbstractItemView::SingleSelection);
    m_peersTableView->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_peersTableView->verticalHeader()->hide();
    m_peersTableView->setAlternatingRowColors(true);
    m_peersTableView->setSortingEnabled(true);
    m_peersTableView->setContextMenuPolicy(Qt::CustomContextMenu);

    // Column sizing
    m_peersTableView->horizontalHeader()->setSectionResizeMode(PeerTableModel::ColAddress, QHeaderView::Stretch);
    m_peersTableView->horizontalHeader()->setSectionResizeMode(PeerTableModel::ColVersion, QHeaderView::Stretch);
    m_peersTableView->horizontalHeader()->resizeSection(PeerTableModel::ColId, 50);
    m_peersTableView->horizontalHeader()->resizeSection(PeerTableModel::ColDirection, 40);
    m_peersTableView->horizontalHeader()->resizeSection(PeerTableModel::ColNetwork, 60);
    m_peersTableView->horizontalHeader()->resizeSection(PeerTableModel::ColHeight, 70);
    m_peersTableView->horizontalHeader()->resizeSection(PeerTableModel::ColPing, 60);
    m_peersTableView->horizontalHeader()->resizeSection(PeerTableModel::ColData, 120);
    m_peersTableView->horizontalHeader()->resizeSection(PeerTableModel::ColTime, 80);

    // Connections
    connect(m_peersTableView, &QTableView::doubleClicked, this, &DebugWindow::onPeerDoubleClicked);
    connect(m_peersTableView, &QTableView::customContextMenuRequested, this, &DebugWindow::onPeerContextMenu);

    layout->addWidget(m_peersTableView);
    m_tabs->addTab(tab, tr("Peers"));
}

void DebugWindow::setupLogTab()
{
    QWidget* tab = new QWidget();
    QVBoxLayout* layout = new QVBoxLayout(tab);

    // Filter and search bar
    QHBoxLayout* filterLayout = new QHBoxLayout();

    // Log level filter
    QLabel* filterLabel = new QLabel(tr("Filter:"), tab);
    filterLayout->addWidget(filterLabel);

    m_logFilterCombo = new QComboBox(tab);
    m_logFilterCombo->addItem(tr("All Messages"), "");
    m_logFilterCombo->addItem(tr("Debug"), "DEBUG");
    m_logFilterCombo->addItem(tr("Info"), "INFO");
    m_logFilterCombo->addItem(tr("Warning"), "WARNING");
    m_logFilterCombo->addItem(tr("Error"), "ERROR");
    m_logFilterCombo->setToolTip(tr("Filter log messages by level"));
    connect(m_logFilterCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &DebugWindow::onLogFilterChanged);
    filterLayout->addWidget(m_logFilterCombo);

    filterLayout->addSpacing(20);

    // Search box
    QLabel* searchLabel = new QLabel(tr("Search:"), tab);
    filterLayout->addWidget(searchLabel);

    m_logSearchEdit = new QLineEdit(tab);
    m_logSearchEdit->setPlaceholderText(tr("Type to search..."));
    m_logSearchEdit->setClearButtonEnabled(true);
    m_logSearchEdit->setToolTip(tr("Search log messages (case-insensitive)"));
    connect(m_logSearchEdit, &QLineEdit::textChanged,
            this, &DebugWindow::onLogSearchChanged);
    filterLayout->addWidget(m_logSearchEdit, 1);

    filterLayout->addSpacing(20);

    // Auto-scroll checkbox
    m_autoScrollCheck = new QCheckBox(tr("Auto-scroll"), tab);
    m_autoScrollCheck->setChecked(true);
    m_autoScrollCheck->setToolTip(tr("Automatically scroll to latest log entries"));
    filterLayout->addWidget(m_autoScrollCheck);

    layout->addLayout(filterLayout);

    // Log output
    m_logOutput = new QPlainTextEdit();
    m_logOutput->setReadOnly(true);
    m_logOutput->setFont(GetMonospaceFont());
    m_logOutput->setLineWrapMode(QPlainTextEdit::NoWrap);
    layout->addWidget(m_logOutput);

    // Status and button bar
    QHBoxLayout* btnLayout = new QHBoxLayout();

    m_logCountLabel = new QLabel(tr("0 messages"), tab);
    m_logCountLabel->setStyleSheet("color: gray;");
    btnLayout->addWidget(m_logCountLabel);

    btnLayout->addStretch();

    QPushButton* copyBtn = new QPushButton(tr("Copy All"), tab);
    copyBtn->setToolTip(tr("Copy all visible log messages to clipboard"));
    connect(copyBtn, &QPushButton::clicked, this, [this]() {
        QApplication::clipboard()->setText(m_logOutput->toPlainText());
        LOG_DEBUG(logging::Category::WALLET, "Log copied to clipboard");
    });
    btnLayout->addWidget(copyBtn);

    QPushButton* exportBtn = new QPushButton(tr("Export..."), tab);
    exportBtn->setToolTip(tr("Export log messages to a file"));
    connect(exportBtn, &QPushButton::clicked, this, &DebugWindow::onLogExport);
    btnLayout->addWidget(exportBtn);

    QPushButton* clearBtn = new QPushButton(tr("Clear"), tab);
    clearBtn->setToolTip(tr("Clear all log messages"));
    connect(clearBtn, &QPushButton::clicked, this, &DebugWindow::clearLog);
    btnLayout->addWidget(clearBtn);

    layout->addLayout(btnLayout);
    m_tabs->addTab(tab, tr("Debug Log"));
}

void DebugWindow::setupConsoleTab()
{
    m_rpcConsole = new RPCConsole(m_nodeInterface, this);
    m_tabs->addTab(m_rpcConsole, tr("Console"));
}

void DebugWindow::updateInfo()
{
    if (!m_nodeInterface) return;

    auto blockchainInfo = m_nodeInterface->GetBlockchainInfo();
    auto networkInfo = m_nodeInterface->GetNetworkInfo();
    auto mempoolInfo = m_nodeInterface->GetMempoolInfo();
    auto syncProgress = m_nodeInterface->GetSyncProgress();

    // Update network
    m_networkLabel->setText(QString::fromStdString(blockchainInfo.chain));
    m_dataDirLabel->setText(m_nodeInterface->IsLocal() ? tr("(local node)") : tr("(remote RPC)"));

    // Update chain info
    m_heightLabel->setText(QString::number(blockchainInfo.blocks));
    m_bestBlockLabel->setText(QString::fromStdString(blockchainInfo.bestBlockHash.ToString()));

    if (blockchainInfo.bestBlockTime > 0) {
        QDateTime blockTime = QDateTime::fromSecsSinceEpoch(blockchainInfo.bestBlockTime);
        m_bestBlockTimeLabel->setText(blockTime.toString(Qt::ISODate));
    }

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
    m_mempoolSizeLabel->setText(QString::number(mempoolInfo.size));
    m_mempoolBytesLabel->setText(FormatBytes(mempoolInfo.bytes));

    // Update network
    m_connectionsLabel->setText(QString::number(networkInfo.connections));
    m_inboundLabel->setText(QString::number(networkInfo.connectionsIn));
    m_outboundLabel->setText(QString::number(networkInfo.connectionsOut));
}

void DebugWindow::onPeerCountChanged(int inbound, int outbound)
{
    int total = inbound + outbound;
    m_peerCountLabel->setText(tr("Connected Peers: %1 (In: %2, Out: %3)")
        .arg(total).arg(inbound).arg(outbound));
}

void DebugWindow::onPeerDoubleClicked(const QModelIndex& index)
{
    if (!index.isValid()) return;

    const gui::PeerTableEntry* peer = m_peerModel->getPeerInfo(index.row());
    if (peer) {
        PeerDetailsDialog dialog(m_nodeInterface, peer->id, this);
        dialog.exec();
    }
}

void DebugWindow::onPeerContextMenu(const QPoint& pos)
{
    QModelIndex index = m_peersTableView->indexAt(pos);
    if (!index.isValid()) return;

    const gui::PeerTableEntry* peer = m_peerModel->getPeerInfo(index.row());
    if (!peer) return;

    QMenu menu(this);

    QAction* detailsAction = menu.addAction(tr("View Details..."));
    connect(detailsAction, &QAction::triggered, this, &DebugWindow::onShowPeerDetails);

    QAction* copyAction = menu.addAction(tr("Copy Address"));
    connect(copyAction, &QAction::triggered, this, [peer]() {
        QApplication::clipboard()->setText(peer->address);
    });

    menu.addSeparator();

    QAction* disconnectAction = menu.addAction(tr("Disconnect"));
    connect(disconnectAction, &QAction::triggered, this, &DebugWindow::onDisconnectPeer);

    QMenu* banMenu = menu.addMenu(tr("Ban"));
    QAction* ban1h = banMenu->addAction(tr("For 1 hour"));
    QAction* ban24h = banMenu->addAction(tr("For 24 hours"));
    QAction* ban1w = banMenu->addAction(tr("For 1 week"));
    QAction* banPerm = banMenu->addAction(tr("Permanently"));

    connect(ban1h, &QAction::triggered, this, [this]() {
        banSelectedPeer(3600);
    });
    connect(ban24h, &QAction::triggered, this, [this]() {
        banSelectedPeer(86400);
    });
    connect(ban1w, &QAction::triggered, this, [this]() {
        banSelectedPeer(604800);
    });
    connect(banPerm, &QAction::triggered, this, [this]() {
        banSelectedPeer(0);
    });

    menu.exec(m_peersTableView->viewport()->mapToGlobal(pos));
}

void DebugWindow::onShowPeerDetails()
{
    QModelIndex index = m_peersTableView->currentIndex();
    if (!index.isValid()) return;

    const gui::PeerTableEntry* peer = m_peerModel->getPeerInfo(index.row());
    if (peer) {
        PeerDetailsDialog dialog(m_nodeInterface, peer->id, this);
        dialog.exec();
    }
}

void DebugWindow::onDisconnectPeer()
{
    QModelIndex index = m_peersTableView->currentIndex();
    if (!index.isValid()) return;

    const gui::PeerTableEntry* peer = m_peerModel->getPeerInfo(index.row());
    if (!peer) return;

    QMessageBox::StandardButton reply = QMessageBox::question(this,
        tr("Disconnect Peer"),
        tr("Are you sure you want to disconnect peer %1?").arg(peer->address),
        QMessageBox::Yes | QMessageBox::No);

    if (reply == QMessageBox::Yes) {
        if (m_peerModel->disconnectPeer(peer->id)) {
            appendLog(tr("Disconnected peer: %1").arg(peer->address));
        }
    }
}

void DebugWindow::onBanPeer()
{
    banSelectedPeer(86400);  // Default 24 hours
}

void DebugWindow::onShowBanList()
{
    BanListDialog dialog(m_nodeInterface, this);
    dialog.exec();
}

void DebugWindow::banSelectedPeer(int banTimeSeconds)
{
    QModelIndex index = m_peersTableView->currentIndex();
    if (!index.isValid()) return;

    const gui::PeerTableEntry* peer = m_peerModel->getPeerInfo(index.row());
    if (!peer) return;

    QString durationStr;
    if (banTimeSeconds == 0) durationStr = tr("permanently");
    else if (banTimeSeconds == 3600) durationStr = tr("for 1 hour");
    else if (banTimeSeconds == 86400) durationStr = tr("for 24 hours");
    else if (banTimeSeconds == 604800) durationStr = tr("for 1 week");
    else durationStr = tr("for %1 seconds").arg(banTimeSeconds);

    QMessageBox::StandardButton reply = QMessageBox::question(this,
        tr("Ban Peer"),
        tr("Are you sure you want to ban peer %1 %2?").arg(peer->address).arg(durationStr),
        QMessageBox::Yes | QMessageBox::No);

    if (reply == QMessageBox::Yes) {
        if (m_peerModel->banPeer(peer->address, banTimeSeconds)) {
            appendLog(tr("Banned peer %1 %2").arg(peer->address).arg(durationStr));
        }
    }
}

void DebugWindow::appendLog(const QString& message)
{
    QMutexLocker locker(&m_logMutex);

    QString timestamp = QDateTime::currentDateTime().toString("hh:mm:ss");
    QString fullMessage = QString("[%1] %2").arg(timestamp, message);

    // Add to buffer (limit to 5000 entries)
    m_logBuffer.append(fullMessage);
    if (m_logBuffer.size() > 5000) {
        m_logBuffer.removeFirst();
    }

    // Check if message passes current filter
    QString filter = m_logFilterCombo ? m_logFilterCombo->currentData().toString() : QString();
    QString search = m_logSearchEdit ? m_logSearchEdit->text() : QString();

    bool passesFilter = filter.isEmpty() || fullMessage.contains(filter, Qt::CaseInsensitive);
    bool passesSearch = search.isEmpty() || fullMessage.contains(search, Qt::CaseInsensitive);

    if (passesFilter && passesSearch && m_logOutput) {
        m_logOutput->appendPlainText(fullMessage);

        // Auto-scroll if enabled
        if (m_autoScrollCheck && m_autoScrollCheck->isChecked()) {
            m_logOutput->verticalScrollBar()->setValue(
                m_logOutput->verticalScrollBar()->maximum());
        }
    }

    // Update count
    if (m_logCountLabel) {
        int visibleCount = m_logOutput ? m_logOutput->document()->blockCount() - 1 : 0;
        int totalCount = m_logBuffer.size();
        if (visibleCount < totalCount) {
            m_logCountLabel->setText(tr("%1 of %2 messages").arg(visibleCount).arg(totalCount));
        } else {
            m_logCountLabel->setText(tr("%1 messages").arg(totalCount));
        }
    }
}

void DebugWindow::clearLog()
{
    QMutexLocker locker(&m_logMutex);
    m_logBuffer.clear();
    if (m_logOutput) {
        m_logOutput->clear();
    }
    if (m_logCountLabel) {
        m_logCountLabel->setText(tr("0 messages"));
    }
}

void DebugWindow::onLogFilterChanged(int /*index*/)
{
    updateLogDisplay();
}

void DebugWindow::onLogSearchChanged(const QString& /*text*/)
{
    updateLogDisplay();
}

void DebugWindow::updateLogDisplay()
{
    QMutexLocker locker(&m_logMutex);

    if (!m_logOutput) return;

    QString filter = m_logFilterCombo ? m_logFilterCombo->currentData().toString() : QString();
    QString search = m_logSearchEdit ? m_logSearchEdit->text() : QString();

    m_logOutput->clear();

    int visibleCount = 0;
    for (const QString& line : m_logBuffer) {
        bool passesFilter = filter.isEmpty() || line.contains(filter, Qt::CaseInsensitive);
        bool passesSearch = search.isEmpty() || line.contains(search, Qt::CaseInsensitive);

        if (passesFilter && passesSearch) {
            m_logOutput->appendPlainText(line);
            visibleCount++;
        }
    }

    // Update count
    if (m_logCountLabel) {
        int totalCount = m_logBuffer.size();
        if (visibleCount < totalCount) {
            m_logCountLabel->setText(tr("%1 of %2 messages").arg(visibleCount).arg(totalCount));
        } else {
            m_logCountLabel->setText(tr("%1 messages").arg(totalCount));
        }
    }

    // Scroll to bottom if auto-scroll enabled
    if (m_autoScrollCheck && m_autoScrollCheck->isChecked()) {
        m_logOutput->verticalScrollBar()->setValue(
            m_logOutput->verticalScrollBar()->maximum());
    }
}

void DebugWindow::onLogExport()
{
    QString timestamp = QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss");
    QString defaultName = QString("intcoin-log-%1.txt").arg(timestamp);

    QString path = QFileDialog::getSaveFileName(this,
        tr("Export Log"),
        defaultName,
        tr("Text Files (*.txt);;All Files (*)"));

    if (path.isEmpty()) return;

    QFile file(path);
    if (file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QTextStream out(&file);

        // Write header
        out << "=== INTcoin Debug Log Export ===\n";
        out << "Exported: " << QDateTime::currentDateTimeUtc().toString(Qt::ISODate) << "\n";
        out << "Application: " << gui::APP_NAME << " " << QString::fromStdString(version::GetVersionString()) << "\n";
        out << "\n";

        // Write visible log entries
        out << m_logOutput->toPlainText();

        file.close();

        QMessageBox::information(this, tr("Export Complete"),
            tr("Log exported to:\n%1").arg(path));

        LOG_INFO(logging::Category::WALLET,
            logging::FormatLogMessage("Debug log exported to %s", path.toStdString().c_str()));
    } else {
        QMessageBox::critical(this, tr("Export Failed"),
            tr("Could not write to file:\n%1").arg(path));
    }
}

} // namespace gui
