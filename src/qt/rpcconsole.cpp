// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/rpcconsole.h>
#include <qt/trafficgraphwidget.h>
#include <qt/guiconstants.h>
#include <qt/clientmodel.h>
#include <qt/peertablemodel.h>
#include <qt/peertablesortproxy.h>

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QFile>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QScrollBar>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QStringListModel>
#include <QTabWidget>
#include <QTableView>
#include <QTextEdit>
#include <QTextStream>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

namespace gui {

// Console styling
static const QString CONSOLE_STYLE = R"(
    QTextEdit {
        background-color: #1a1a2e;
        color: #e0e0e0;
        font-family: 'Consolas', 'Monaco', 'Courier New', monospace;
        font-size: 11pt;
        padding: 8px;
        border: 1px solid #333;
        border-radius: 4px;
    }
)";

// Known RPC commands for auto-complete
static const QStringList RPC_COMMANDS = {
    // Blockchain
    "getblockchaininfo", "getbestblockhash", "getblockcount", "getblockhash",
    "getblock", "getblockheader", "getchaintips", "getdifficulty",
    "gettxout", "gettxoutsetinfo", "getchaintxstats", "getblockstats",
    "waitfornewblock", "waitforblock", "waitforblockheight",
    // Mempool
    "getmempoolinfo", "getrawmempool", "getmempoolentry",
    "getmempoolancestors", "getmempooldescendants", "estimatesmartfee",
    "getmempoolcluster", "gettxspendingprevout",
    // Network
    "getnetworkinfo", "getpeerinfo", "getconnectioncount",
    "addnode", "ping", "setban", "listbanned", "clearbanned",
    "getaddrmaninfo", "addpeeraddress", "getnodeaddresses",
    // Wallet
    "getnewaddress", "getaddressinfo", "listaddresses", "getbalance",
    "getunconfirmedbalance", "listunspent", "sendtoaddress", "sendmany",
    "gettransaction", "listtransactions", "signmessage", "verifymessage",
    "dumpprivkey", "getwalletinfo", "abandontransaction",
    // Raw transactions
    "getrawtransaction", "decoderawtransaction", "decodescript",
    "createrawtransaction", "signrawtransactionwithkey",
    "sendrawtransaction", "testmempoolaccept",
    // PST (Partially Signed Transactions)
    "createpst", "decodepst", "analyzepst", "combinepst",
    "finalizepst", "utxoupdatepst", "joinpsts", "converttopst",
    "walletcreatefundedpst", "walletprocesspst", "signpst", "sendpst",
    // Mining
    "getmininginfo", "getnetworkhashps", "getblocktemplate",
    "submitblock", "submitheader", "generatetoaddress", "prioritisetransaction",
    // Control
    "help", "stop", "uptime", "getmemoryinfo", "logging",
    "getrpcinfo", "getindexinfo",
    // BSMS multisig
    "bsmscoordinatorinit", "bsmscoordinatoraddkey", "bsmscoordinatorfinalize",
    "bsmssignerinit", "bsmssignerprocess",
    // Descriptor
    "deriveaddresses", "getdescriptorinfo"
};

RPCConsole::RPCConsole(QWidget* parent)
    : QDialog(parent)
    , m_lastLogPosition(0)
    , m_historyIndex(-1)
    , m_totalBytesIn(0)
    , m_totalBytesOut(0)
{
    SetupUI();
    SetupAutoComplete();

    // Stats update timer - request periodic updates from parent
    m_statsTimer = new QTimer(this);
    connect(m_statsTimer, &QTimer::timeout, this, &RPCConsole::statsUpdateRequested);
    m_statsTimer->start(1000);
}

RPCConsole::~RPCConsole() = default;

void RPCConsole::SetupUI()
{
    setWindowTitle(tr("Debug Console"));
    setMinimumSize(800, 600);

    QVBoxLayout* mainLayout = new QVBoxLayout(this);

    m_tabWidget = new QTabWidget(this);
    connect(m_tabWidget, &QTabWidget::currentChanged, this, &RPCConsole::OnTabChanged);

    SetupInfoTab();
    SetupConsoleTab();
    SetupNetworkTab();
    SetupPeersTab();
    SetupBansTab();

    mainLayout->addWidget(m_tabWidget);

    // Close button
    QHBoxLayout* buttonLayout = new QHBoxLayout();
    buttonLayout->addStretch();
    QPushButton* closeBtn = new QPushButton(tr("Close"), this);
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::accept);
    buttonLayout->addWidget(closeBtn);
    mainLayout->addLayout(buttonLayout);
}

void RPCConsole::SetupInfoTab()
{
    m_infoTab = new QWidget(this);
    QVBoxLayout* layout = new QVBoxLayout(m_infoTab);

    // Client info group
    QGroupBox* clientGroup = new QGroupBox(tr("Client"), m_infoTab);
    QGridLayout* clientLayout = new QGridLayout(clientGroup);

    clientLayout->addWidget(new QLabel(tr("Name:")), 0, 0);
    m_clientNameLabel = new QLabel("INTcoin Core", clientGroup);
    clientLayout->addWidget(m_clientNameLabel, 0, 1);

    clientLayout->addWidget(new QLabel(tr("Version:")), 1, 0);
    m_clientVersionLabel = new QLabel("-", clientGroup);
    clientLayout->addWidget(m_clientVersionLabel, 1, 1);

    clientLayout->addWidget(new QLabel(tr("Network:")), 2, 0);
    m_networkLabel = new QLabel("-", clientGroup);
    clientLayout->addWidget(m_networkLabel, 2, 1);

    clientLayout->addWidget(new QLabel(tr("Data directory:")), 3, 0);
    m_dataDirLabel = new QLabel("-", clientGroup);
    m_dataDirLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    clientLayout->addWidget(m_dataDirLabel, 3, 1);

    clientLayout->addWidget(new QLabel(tr("Startup time:")), 4, 0);
    m_startupTimeLabel = new QLabel(QDateTime::currentDateTime().toString(), clientGroup);
    clientLayout->addWidget(m_startupTimeLabel, 4, 1);

    clientLayout->setColumnStretch(1, 1);
    layout->addWidget(clientGroup);

    // Blockchain info group
    QGroupBox* chainGroup = new QGroupBox(tr("Blockchain"), m_infoTab);
    QGridLayout* chainLayout = new QGridLayout(chainGroup);

    chainLayout->addWidget(new QLabel(tr("Headers:")), 0, 0);
    m_headersLabel = new QLabel("0", chainGroup);
    chainLayout->addWidget(m_headersLabel, 0, 1);

    chainLayout->addWidget(new QLabel(tr("Blocks:")), 1, 0);
    m_blocksLabel = new QLabel("0", chainGroup);
    chainLayout->addWidget(m_blocksLabel, 1, 1);

    chainLayout->addWidget(new QLabel(tr("Verification progress:")), 2, 0);
    m_progressLabel = new QLabel("0%", chainGroup);
    chainLayout->addWidget(m_progressLabel, 2, 1);

    chainLayout->setColumnStretch(1, 1);
    layout->addWidget(chainGroup);

    // Mempool info group
    QGroupBox* mempoolGroup = new QGroupBox(tr("Mempool"), m_infoTab);
    QGridLayout* mempoolLayout = new QGridLayout(mempoolGroup);

    mempoolLayout->addWidget(new QLabel(tr("Transactions:")), 0, 0);
    m_mempoolTxLabel = new QLabel("0", mempoolGroup);
    mempoolLayout->addWidget(m_mempoolTxLabel, 0, 1);

    mempoolLayout->addWidget(new QLabel(tr("Memory usage:")), 1, 0);
    m_mempoolSizeLabel = new QLabel("0 bytes", mempoolGroup);
    mempoolLayout->addWidget(m_mempoolSizeLabel, 1, 1);

    mempoolLayout->setColumnStretch(1, 1);
    layout->addWidget(mempoolGroup);

    // Network info group
    QGroupBox* netGroup = new QGroupBox(tr("Network"), m_infoTab);
    QGridLayout* netLayout = new QGridLayout(netGroup);

    netLayout->addWidget(new QLabel(tr("Connections:")), 0, 0);
    m_connectionsLabel = new QLabel("0", netGroup);
    netLayout->addWidget(m_connectionsLabel, 0, 1);

    netLayout->addWidget(new QLabel(tr("Network active:")), 1, 0);
    m_networkActiveLabel = new QLabel(tr("Yes"), netGroup);
    netLayout->addWidget(m_networkActiveLabel, 1, 1);

    netLayout->setColumnStretch(1, 1);
    layout->addWidget(netGroup);

    layout->addStretch();

    m_tabWidget->addTab(m_infoTab, tr("Information"));
}

void RPCConsole::SetupConsoleTab()
{
    m_consoleTab = new QWidget(this);
    QVBoxLayout* layout = new QVBoxLayout(m_consoleTab);

    // Console output
    m_consoleOutput = new QTextEdit(m_consoleTab);
    m_consoleOutput->setReadOnly(true);
    m_consoleOutput->setStyleSheet(CONSOLE_STYLE);
    m_consoleOutput->setAcceptRichText(true);

    // Welcome message
    m_consoleOutput->append(QString(
        "<span style='color: %1;'>Welcome to the INTcoin RPC console.</span><br>"
        "<span style='color: #888;'>Type 'help' for a list of commands.</span><br>"
        "<span style='color: #888;'>Use up/down arrows to navigate command history.</span><br>"
    ).arg(colors::CYAN));

    layout->addWidget(m_consoleOutput);

    // Command input area
    QHBoxLayout* inputLayout = new QHBoxLayout();

    QLabel* promptLabel = new QLabel("&gt;", m_consoleTab);
    promptLabel->setStyleSheet(QString("color: %1; font-weight: bold; font-size: 14pt;").arg(colors::CYAN));
    inputLayout->addWidget(promptLabel);

    m_commandInput = new QLineEdit(m_consoleTab);
    m_commandInput->setStyleSheet(
        "QLineEdit { background: #1a1a2e; color: white; border: 1px solid #333; "
        "border-radius: 4px; padding: 8px; font-family: monospace; font-size: 11pt; }");
    m_commandInput->setPlaceholderText(tr("Enter RPC command..."));
    m_commandInput->installEventFilter(this);
    connect(m_commandInput, &QLineEdit::returnPressed, this, &RPCConsole::OnExecuteCommand);
    inputLayout->addWidget(m_commandInput);

    m_executeButton = new QPushButton(tr("Execute"), m_consoleTab);
    m_executeButton->setStyleSheet(QString(
        "QPushButton { background: %1; color: white; border: none; border-radius: 4px; padding: 8px 16px; }"
        "QPushButton:hover { background: %2; }"
    ).arg(colors::PURPLE, colors::CYAN));
    connect(m_executeButton, &QPushButton::clicked, this, &RPCConsole::OnExecuteCommand);
    inputLayout->addWidget(m_executeButton);

    m_clearButton = new QPushButton(tr("Clear"), m_consoleTab);
    connect(m_clearButton, &QPushButton::clicked, this, &RPCConsole::OnClearConsole);
    inputLayout->addWidget(m_clearButton);

    layout->addLayout(inputLayout);

    m_tabWidget->addTab(m_consoleTab, tr("Console"));
}

void RPCConsole::SetupNetworkTab()
{
    m_networkTab = new QWidget(this);
    QVBoxLayout* layout = new QVBoxLayout(m_networkTab);

    // Traffic stats
    QHBoxLayout* statsLayout = new QHBoxLayout();

    statsLayout->addWidget(new QLabel(tr("Received:")));
    m_totalRecvLabel = new QLabel("0 bytes", m_networkTab);
    m_totalRecvLabel->setStyleSheet(QString("color: %1;").arg(colors::CYAN));
    statsLayout->addWidget(m_totalRecvLabel);

    statsLayout->addSpacing(20);

    statsLayout->addWidget(new QLabel(tr("Sent:")));
    m_totalSentLabel = new QLabel("0 bytes", m_networkTab);
    m_totalSentLabel->setStyleSheet(QString("color: %1;").arg(colors::PURPLE));
    statsLayout->addWidget(m_totalSentLabel);

    statsLayout->addStretch();

    // Graph range selector
    statsLayout->addWidget(new QLabel(tr("Range:")));
    m_graphRangeCombo = new QComboBox(m_networkTab);
    m_graphRangeCombo->addItem(tr("5 min"), 5);
    m_graphRangeCombo->addItem(tr("10 min"), 10);
    m_graphRangeCombo->addItem(tr("30 min"), 30);
    m_graphRangeCombo->addItem(tr("1 hour"), 60);
    m_graphRangeCombo->addItem(tr("2 hours"), 120);
    m_graphRangeCombo->addItem(tr("6 hours"), 360);
    m_graphRangeCombo->setCurrentIndex(1); // 10 min default
    statsLayout->addWidget(m_graphRangeCombo);

    layout->addLayout(statsLayout);

    // Traffic graph
    m_trafficGraph = new TrafficGraphWidget(m_networkTab);
    m_trafficGraph->SetGraphRangeMins(10);

    connect(m_graphRangeCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, [this](int index) {
        int mins = m_graphRangeCombo->itemData(index).toInt();
        m_trafficGraph->SetGraphRangeMins(mins);
    });

    layout->addWidget(m_trafficGraph);

    m_tabWidget->addTab(m_networkTab, tr("Network Traffic"));
}

void RPCConsole::SetupPeersTab()
{
    m_peersTab = new QWidget(this);
    QVBoxLayout* layout = new QVBoxLayout(m_peersTab);

    // Peer count
    QHBoxLayout* countLayout = new QHBoxLayout();
    countLayout->addWidget(new QLabel(tr("Connected peers:")));
    m_peerCountLabel = new QLabel("0", m_peersTab);
    m_peerCountLabel->setStyleSheet(QString("color: %1; font-weight: bold;").arg(colors::CYAN));
    countLayout->addWidget(m_peerCountLabel);
    countLayout->addStretch();
    layout->addLayout(countLayout);

    // Peers table
    m_peersTable = new QTableView(m_peersTab);
    m_peersTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_peersTable->setSelectionMode(QAbstractItemView::SingleSelection);
    m_peersTable->setSortingEnabled(true);
    m_peersTable->setShowGrid(false);
    m_peersTable->setAlternatingRowColors(true);
    m_peersTable->verticalHeader()->setVisible(false);
    m_peersTable->horizontalHeader()->setStretchLastSection(true);
    m_peersTable->setContextMenuPolicy(Qt::CustomContextMenu);

    // Note: PeerTableModel will be created in SetClientModel() when client model is available.
    // Until then, the table will be empty.

    connect(m_peersTable, &QTableView::customContextMenuRequested,
            this, &RPCConsole::OnPeerContextMenu);

    layout->addWidget(m_peersTable);

    m_tabWidget->addTab(m_peersTab, tr("Peers"));
}

void RPCConsole::SetupBansTab()
{
    m_bansTab = new QWidget(this);
    QVBoxLayout* layout = new QVBoxLayout(m_bansTab);

    // Bans table
    m_bansTable = new QTableView(m_bansTab);
    m_bansTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_bansTable->setSortingEnabled(true);
    m_bansTable->setShowGrid(false);
    m_bansTable->setAlternatingRowColors(true);
    m_bansTable->verticalHeader()->setVisible(false);
    m_bansTable->horizontalHeader()->setStretchLastSection(true);

    // Create model
    QStandardItemModel* model = new QStandardItemModel(0, 3, m_bansTable);
    model->setHorizontalHeaderLabels({tr("Address/Subnet"), tr("Banned Until"), tr("Reason")});
    m_bansTable->setModel(model);

    layout->addWidget(m_bansTable);

    // Buttons
    QHBoxLayout* buttonLayout = new QHBoxLayout();
    buttonLayout->addStretch();

    QPushButton* clearBansBtn = new QPushButton(tr("Clear All Bans"), m_bansTab);
    connect(clearBansBtn, &QPushButton::clicked, this, [this]() {
        Q_EMIT commandRequested("clearbanned");
    });
    buttonLayout->addWidget(clearBansBtn);

    layout->addLayout(buttonLayout);

    m_tabWidget->addTab(m_bansTab, tr("Banned Peers"));
}

void RPCConsole::SetupAutoComplete()
{
    m_autoCompleteModel = new QStringListModel(RPC_COMMANDS, this);
    m_autoCompleter = new QCompleter(m_autoCompleteModel, this);
    m_autoCompleter->setCaseSensitivity(Qt::CaseInsensitive);
    m_autoCompleter->setCompletionMode(QCompleter::PopupCompletion);
    m_commandInput->setCompleter(m_autoCompleter);
}

void RPCConsole::ShowTab(int index)
{
    m_tabWidget->setCurrentIndex(index);
    show();
    raise();
    activateWindow();
}

void RPCConsole::SetNodeInfo(const QString& name, const QString& version, const QString& network)
{
    m_clientNameLabel->setText(name);
    m_clientVersionLabel->setText(version);
    m_networkLabel->setText(network);
}

void RPCConsole::SetBlockchainInfo(int headers, int blocks, double verificationProgress)
{
    m_headersLabel->setText(QString::number(headers));
    m_blocksLabel->setText(QString::number(blocks));
    m_progressLabel->setText(QString("%1%").arg(verificationProgress * 100, 0, 'f', 2));
}

void RPCConsole::SetMempoolInfo(size_t txCount, size_t size)
{
    m_mempoolTxLabel->setText(QString::number(txCount));
    m_mempoolSizeLabel->setText(FormatBytes(size));
}

void RPCConsole::SetNetworkInfo(int connections, bool networkActive)
{
    m_connectionsLabel->setText(QString::number(connections));
    m_networkActiveLabel->setText(networkActive ? tr("Yes") : tr("No"));
    m_networkActiveLabel->setStyleSheet(QString("color: %1;")
        .arg(networkActive ? colors::SUCCESS : colors::COLOR_ERROR));
}

void RPCConsole::UpdateTraffic(quint64 totalBytesIn, quint64 totalBytesOut)
{
    m_totalBytesIn = totalBytesIn;
    m_totalBytesOut = totalBytesOut;

    m_totalRecvLabel->setText(FormatBytes(totalBytesIn));
    m_totalSentLabel->setText(FormatBytes(totalBytesOut));

    m_trafficGraph->UpdateRates(totalBytesIn, totalBytesOut);
}

void RPCConsole::SetClientModel(ClientModel* clientModel)
{
    m_clientModel = clientModel;

    if (m_clientModel) {
        // Create the peer table model
        m_peerTableModel = new PeerTableModel(m_clientModel, this);

        // Create and configure the sort proxy
        m_peerTableSortProxy = new PeerTableSortProxy(this);
        m_peerTableSortProxy->setSourceModel(m_peerTableModel);
        m_peerTableSortProxy->setDynamicSortFilter(true);
        m_peerTableSortProxy->setSortCaseSensitivity(Qt::CaseInsensitive);

        // Set the proxy model on the table view
        m_peersTable->setModel(m_peerTableSortProxy);

        // Configure column widths
        m_peersTable->setColumnWidth(PeerTableModel::NodeId, 60);
        m_peersTable->setColumnWidth(PeerTableModel::Address, 200);
        m_peersTable->setColumnWidth(PeerTableModel::Network, 70);
        m_peersTable->setColumnWidth(PeerTableModel::Ping, 80);
        m_peersTable->setColumnWidth(PeerTableModel::Sent, 90);
        m_peersTable->setColumnWidth(PeerTableModel::Received, 90);

        // Sort by Node ID by default
        m_peersTable->sortByColumn(PeerTableModel::NodeId, Qt::AscendingOrder);

        // Update peer count when model changes
        connect(m_peerTableModel, &QAbstractItemModel::modelReset, this, [this]() {
            if (m_peerTableModel) {
                m_peerCountLabel->setText(QString::number(m_peerTableModel->rowCount()));
            }
        });

        // Initial peer count update
        m_peerCountLabel->setText(QString::number(m_peerTableModel->rowCount()));
    }
}

void RPCConsole::AddPeer(int id, const QString& address, const QString& subver, int ping, int ban_score)
{
    // Legacy method - no longer used when PeerTableModel is active
    // PeerTableModel auto-refreshes from the node interface
    Q_UNUSED(id);
    Q_UNUSED(address);
    Q_UNUSED(subver);
    Q_UNUSED(ping);
    Q_UNUSED(ban_score);
}

void RPCConsole::RemovePeer(int id)
{
    // Legacy method - no longer used when PeerTableModel is active
    // PeerTableModel auto-refreshes from the node interface
    Q_UNUSED(id);
}

void RPCConsole::ClearPeers()
{
    // Legacy method - no longer used when PeerTableModel is active
    // PeerTableModel auto-refreshes from the node interface
}

void RPCConsole::AddCommandToHistory(const QString& command)
{
    // Don't add empty or duplicate consecutive commands
    if (command.isEmpty()) return;
    if (!m_commandHistory.isEmpty() && m_commandHistory.last() == command) return;

    m_commandHistory.append(command);

    // Limit history size
    while (m_commandHistory.size() > 100) {
        m_commandHistory.removeFirst();
    }

    m_historyIndex = m_commandHistory.size();
}

void RPCConsole::ShowResponse(const QString& response, bool isError)
{
    QString color = isError ? colors::COLOR_ERROR : "#e0e0e0";
    m_consoleOutput->append(QString("<span style='color: %1;'>%2</span>")
        .arg(color, response.toHtmlEscaped().replace("\n", "<br>")));

    // Scroll to bottom
    QScrollBar* scrollBar = m_consoleOutput->verticalScrollBar();
    scrollBar->setValue(scrollBar->maximum());
}

void RPCConsole::Message(int category, const QString& message)
{
    Q_UNUSED(category);
    m_consoleOutput->append(QString("<span style='color: #888;'>[%1] %2</span>")
        .arg(QDateTime::currentDateTime().toString("hh:mm:ss"),
             message.toHtmlEscaped()));
}

void RPCConsole::OnExecuteCommand()
{
    QString command = m_commandInput->text().trimmed();
    if (command.isEmpty()) return;

    // Add to history
    AddCommandToHistory(command);

    // Display command
    m_consoleOutput->append(QString("<span style='color: %1;'>&gt; %2</span>")
        .arg(colors::CYAN, command.toHtmlEscaped()));

    // Clear input
    m_commandInput->clear();

    // Emit for execution
    Q_EMIT commandRequested(command);
}

void RPCConsole::OnClearConsole()
{
    m_consoleOutput->clear();
    m_consoleOutput->append(QString("<span style='color: %1;'>Console cleared.</span>").arg(colors::INFO));
}

void RPCConsole::OnTabChanged(int index)
{
    // Focus command input when switching to console tab
    if (index == 1 && m_commandInput) {
        m_commandInput->setFocus();
    }

    // Start/stop debug log timer based on tab visibility
    // Tab 5 is the Debug Log tab
    // Note: Timer may be null during initial setup
    if (m_debugLogTimer) {
        if (index == 5) {
            OnRefreshDebugLog();  // Initial refresh
            m_debugLogTimer->start(2000);  // Update every 2 seconds
        } else {
            m_debugLogTimer->stop();
        }
    }
}

void RPCConsole::OnPeerContextMenu(const QPoint& point)
{
    QModelIndex index = m_peersTable->indexAt(point);
    if (!index.isValid()) return;

    QMenu menu;
    QAction* disconnectAction = menu.addAction(tr("Disconnect"));
    QAction* banAction = menu.addAction(tr("Ban for 24 hours"));
    menu.addSeparator();
    QAction* copyAddressAction = menu.addAction(tr("Copy address"));

    QAction* selected = menu.exec(m_peersTable->viewport()->mapToGlobal(point));

    if (selected == disconnectAction) {
        OnDisconnectPeer();
    } else if (selected == banAction) {
        OnBanPeer();
    } else if (selected == copyAddressAction) {
        QModelIndex addrIndex = index.sibling(index.row(), PeerTableModel::Address);
        QApplication::clipboard()->setText(addrIndex.data().toString());
    }
}

void RPCConsole::OnDisconnectPeer()
{
    QModelIndex index = m_peersTable->currentIndex();
    if (!index.isValid()) return;

    // Get the node ID from the model (column 0 = NodeId)
    QModelIndex nodeIdIndex = index.sibling(index.row(), PeerTableModel::NodeId);
    int peerId = nodeIdIndex.data().toInt();
    Q_EMIT disconnectPeerRequested(peerId);
}

void RPCConsole::OnBanPeer()
{
    QModelIndex index = m_peersTable->currentIndex();
    if (!index.isValid()) return;

    // Get the node ID from the model (column 0 = NodeId)
    QModelIndex nodeIdIndex = index.sibling(index.row(), PeerTableModel::NodeId);
    int peerId = nodeIdIndex.data().toInt();
    Q_EMIT banPeerRequested(peerId);
}

void RPCConsole::keyPressEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Escape) {
        accept();
    }
    QDialog::keyPressEvent(event);
}

bool RPCConsole::eventFilter(QObject* obj, QEvent* event)
{
    if (obj == m_commandInput && event->type() == QEvent::KeyPress) {
        QKeyEvent* keyEvent = static_cast<QKeyEvent*>(event);

        // Command history navigation
        if (keyEvent->key() == Qt::Key_Up) {
            if (m_historyIndex > 0) {
                m_historyIndex--;
                m_commandInput->setText(m_commandHistory.at(m_historyIndex));
            }
            return true;
        } else if (keyEvent->key() == Qt::Key_Down) {
            if (m_historyIndex < m_commandHistory.size() - 1) {
                m_historyIndex++;
                m_commandInput->setText(m_commandHistory.at(m_historyIndex));
            } else {
                m_historyIndex = m_commandHistory.size();
                m_commandInput->clear();
            }
            return true;
        }
    }

    return QDialog::eventFilter(obj, event);
}

void RPCConsole::SetupDebugLogTab()
{
    m_debugLogTab = new QWidget(this);
    QVBoxLayout* layout = new QVBoxLayout(m_debugLogTab);

    // Controls layout
    QHBoxLayout* controlsLayout = new QHBoxLayout();

    QPushButton* refreshBtn = new QPushButton(tr("Refresh"), m_debugLogTab);
    connect(refreshBtn, &QPushButton::clicked, this, &RPCConsole::OnRefreshDebugLog);
    controlsLayout->addWidget(refreshBtn);

    QPushButton* openBtn = new QPushButton(tr("Open File"), m_debugLogTab);
    connect(openBtn, &QPushButton::clicked, this, &RPCConsole::OnOpenDebugLogFile);
    controlsLayout->addWidget(openBtn);

    QPushButton* clearBtn = new QPushButton(tr("Clear Display"), m_debugLogTab);
    connect(clearBtn, &QPushButton::clicked, this, &RPCConsole::OnClearDebugLog);
    controlsLayout->addWidget(clearBtn);

    controlsLayout->addStretch();

    controlsLayout->addWidget(new QLabel(tr("Max lines:")));
    m_maxLinesSpinner = new QSpinBox(m_debugLogTab);
    m_maxLinesSpinner->setRange(100, 10000);
    m_maxLinesSpinner->setValue(1000);
    m_maxLinesSpinner->setSingleStep(100);
    controlsLayout->addWidget(m_maxLinesSpinner);

    m_autoScrollCheck = new QCheckBox(tr("Auto-scroll"), m_debugLogTab);
    m_autoScrollCheck->setChecked(true);
    controlsLayout->addWidget(m_autoScrollCheck);

    layout->addLayout(controlsLayout);

    // Debug log output
    m_debugLogOutput = new QTextEdit(m_debugLogTab);
    m_debugLogOutput->setReadOnly(true);
    m_debugLogOutput->setStyleSheet(CONSOLE_STYLE);
    m_debugLogOutput->setLineWrapMode(QTextEdit::NoWrap);
    m_debugLogOutput->setPlaceholderText(tr("Debug log will appear here.\nSet the log file path to view logs."));

    layout->addWidget(m_debugLogOutput);

    m_tabWidget->addTab(m_debugLogTab, tr("Debug Log"));
}

void RPCConsole::SetDebugLogPath(const QString& path)
{
    m_debugLogPath = path;
    m_lastLogPosition = 0;
    LoadDebugLog(m_maxLinesSpinner ? m_maxLinesSpinner->value() : 1000);
}

void RPCConsole::LoadDebugLog(int maxLines)
{
    if (m_debugLogPath.isEmpty()) {
        return;
    }

    QFile file(m_debugLogPath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        m_debugLogOutput->setPlainText(tr("Cannot open debug log file: %1").arg(m_debugLogPath));
        return;
    }

    // Read the last N lines
    QStringList lines;
    QTextStream in(&file);
    in.setEncoding(QStringConverter::Utf8);

    while (!in.atEnd()) {
        lines.append(in.readLine());
        if (lines.size() > maxLines) {
            lines.removeFirst();
        }
    }

    m_lastLogPosition = file.pos();
    file.close();

    // Format output with colors
    QString html;
    for (const QString& line : lines) {
        QString color = "#e0e0e0";  // Default gray

        // Color code based on log level
        if (line.contains("[ERROR]") || line.contains("error:", Qt::CaseInsensitive)) {
            color = colors::COLOR_ERROR;
        } else if (line.contains("[WARN]") || line.contains("warning:", Qt::CaseInsensitive)) {
            color = "#ffaa00";  // Orange
        } else if (line.contains("[INFO]")) {
            color = colors::INFO;
        } else if (line.contains("[DEBUG]")) {
            color = "#888888";  // Dim gray
        } else if (line.contains("net:") || line.contains("peer")) {
            color = colors::CYAN;
        } else if (line.contains("block") || line.contains("chain")) {
            color = colors::PURPLE;
        }

        html += QString("<span style='color: %1;'>%2</span><br>")
            .arg(color, line.toHtmlEscaped());
    }

    m_debugLogOutput->setHtml(html);

    // Auto-scroll to bottom
    if (m_autoScrollCheck && m_autoScrollCheck->isChecked()) {
        QScrollBar* scrollBar = m_debugLogOutput->verticalScrollBar();
        scrollBar->setValue(scrollBar->maximum());
    }
}

void RPCConsole::OnRefreshDebugLog()
{
    if (m_debugLogPath.isEmpty()) {
        return;
    }

    QFile file(m_debugLogPath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return;
    }

    // Check if file has grown
    qint64 fileSize = file.size();
    if (fileSize == m_lastLogPosition) {
        file.close();
        return;  // No new content
    }

    // If file was truncated, reload from beginning
    if (fileSize < m_lastLogPosition) {
        m_lastLogPosition = 0;
        file.close();
        LoadDebugLog(m_maxLinesSpinner ? m_maxLinesSpinner->value() : 1000);
        return;
    }

    // Seek to last position and read new content
    file.seek(m_lastLogPosition);
    QTextStream in(&file);
    in.setEncoding(QStringConverter::Utf8);

    QString newContent;
    while (!in.atEnd()) {
        QString line = in.readLine();
        QString color = "#e0e0e0";

        if (line.contains("[ERROR]") || line.contains("error:", Qt::CaseInsensitive)) {
            color = colors::COLOR_ERROR;
        } else if (line.contains("[WARN]") || line.contains("warning:", Qt::CaseInsensitive)) {
            color = "#ffaa00";
        } else if (line.contains("[INFO]")) {
            color = colors::INFO;
        } else if (line.contains("[DEBUG]")) {
            color = "#888888";
        } else if (line.contains("net:") || line.contains("peer")) {
            color = colors::CYAN;
        } else if (line.contains("block") || line.contains("chain")) {
            color = colors::PURPLE;
        }

        newContent += QString("<span style='color: %1;'>%2</span><br>")
            .arg(color, line.toHtmlEscaped());
    }

    m_lastLogPosition = file.pos();
    file.close();

    if (!newContent.isEmpty()) {
        // Append new content
        QTextCursor cursor = m_debugLogOutput->textCursor();
        cursor.movePosition(QTextCursor::End);
        cursor.insertHtml(newContent);

        // Limit total lines
        int maxLines = m_maxLinesSpinner ? m_maxLinesSpinner->value() : 1000;
        QTextDocument* doc = m_debugLogOutput->document();
        while (doc->lineCount() > maxLines) {
            cursor.movePosition(QTextCursor::Start);
            cursor.movePosition(QTextCursor::Down, QTextCursor::KeepAnchor);
            cursor.removeSelectedText();
        }

        // Auto-scroll
        if (m_autoScrollCheck && m_autoScrollCheck->isChecked()) {
            QScrollBar* scrollBar = m_debugLogOutput->verticalScrollBar();
            scrollBar->setValue(scrollBar->maximum());
        }
    }
}

void RPCConsole::OnOpenDebugLogFile()
{
    if (!m_debugLogPath.isEmpty()) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(m_debugLogPath));
    }
}

void RPCConsole::OnClearDebugLog()
{
    m_debugLogOutput->clear();
    m_debugLogOutput->setPlaceholderText(tr("Display cleared. Click Refresh to reload."));
}

QString RPCConsole::FormatBytes(quint64 bytes) const
{
    if (bytes >= 1073741824) {
        return QString("%1 GB").arg(bytes / 1073741824.0, 0, 'f', 2);
    } else if (bytes >= 1048576) {
        return QString("%1 MB").arg(bytes / 1048576.0, 0, 'f', 2);
    } else if (bytes >= 1024) {
        return QString("%1 KB").arg(bytes / 1024.0, 0, 'f', 2);
    } else {
        return QString("%1 bytes").arg(bytes);
    }
}

} // namespace gui
