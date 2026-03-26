// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/intcoingui.h>
#include <qt/aboutdialog.h>
#include <qt/addresstablemodel.h>
#include <qt/createwalletdialog.h>
#include <qt/seedphrasedialog.h>
#include <qt/guiconstants.h>
#include <qt/guiutil.h>
#include <qt/intcoinamount.h>
#include <qt/miningpage.h>
#include <qt/nodeinterface.h>
#include <qt/openuridialog.h>
#include <qt/overviewpage.h>
#include <qt/paymentcodedialog.h>
#include <qt/platformstyle.h>
#include <qt/receivepage.h>
#include <qt/rpcconsole.h>
#include <qt/sendcoinspage.h>
#include <qt/settingsdialog.h>
#include <qt/signverifymessagedialog.h>
#include <qt/transactiontablemodel.h>
#include <qt/walletcontroller.h>
#include <qt/walletframe.h>
#include <qt/walletmodel.h>
#include <qt/walletview.h>

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCloseEvent>
#include <QComboBox>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QProgressBar>
#include <QSettings>
#include <QStackedWidget>
#include <QStatusBar>
#include <QSystemTrayIcon>
#include <QTableView>
#include <QToolBar>
#include <QVBoxLayout>

namespace gui {

INTcoinGUI::INTcoinGUI(QWidget* parent)
    : QMainWindow(parent)
{
    SetupUI();
    RestoreWindowGeometry();
}

INTcoinGUI::~INTcoinGUI()
{
    // Disconnect from node interface to prevent callbacks during destruction
    for (const auto& conn : nodeConnections_) {
        QObject::disconnect(conn);
    }
    nodeConnections_.clear();

    SaveWindowGeometry();
}

void INTcoinGUI::SetupUI()
{
    const PlatformStyle* style = PlatformStyle::Instance();

    // Window properties
    setWindowTitle(QString("%1").arg(APP_NAME));
    setWindowIcon(QIcon(":/icons/icons/intcoin.png"));
    setMinimumSize(MIN_WINDOW_WIDTH, MIN_WINDOW_HEIGHT);
    resize(DEFAULT_WINDOW_WIDTH, DEFAULT_WINDOW_HEIGHT);

    // Apply stylesheet
    setStyleSheet(style->GenerateStylesheet());

    // Central stack widget
    centralStack_ = new QStackedWidget(this);
    setCentralWidget(centralStack_);

    // Create UI components
    CreatePages();
    CreateMenuBar();
    CreateToolBar();
    CreateStatusBar();
    CreateTrayIcon();

    // Start on overview page
    GotoOverviewPage();
}

void INTcoinGUI::CreatePages()
{
    // Overview page
    overviewPage_ = new OverviewPage(this);
    connect(overviewPage_, &OverviewPage::sendCoinsClicked, this, &INTcoinGUI::GotoSendCoinsPage);
    connect(overviewPage_, &OverviewPage::receiveCoinsClicked, this, &INTcoinGUI::GotoReceivePage);
    centralStack_->addWidget(overviewPage_);

    // Send page
    sendPage_ = new SendCoinsPage(this);
    connect(sendPage_, &SendCoinsPage::cancelled, this, &INTcoinGUI::GotoOverviewPage);
    centralStack_->addWidget(sendPage_);

    // Receive page
    receivePage_ = new ReceivePage(this);
    centralStack_->addWidget(receivePage_);

    // Mining page
    miningPage_ = new MiningPage(this);
    connect(miningPage_, &MiningPage::miningRequested,
            this, &INTcoinGUI::miningRequested);
    centralStack_->addWidget(miningPage_);

    // Transactions page (simple table view for now)
    transactionsPage_ = new QWidget(this);
    QVBoxLayout* txLayout = new QVBoxLayout(transactionsPage_);
    QLabel* txTitle = new QLabel(tr("Transaction History"), transactionsPage_);
    txTitle->setObjectName("titleLabel");
    QFont titleFont = txTitle->font();
    titleFont.setPointSize(fonts::SIZE_TITLE);
    titleFont.setBold(true);
    txTitle->setFont(titleFont);
    txLayout->addWidget(txTitle);

    QTableView* txTable = new QTableView(transactionsPage_);
    SetupTableView(txTable);
    txLayout->addWidget(txTable);
    transactionsPage_->setProperty("txTable", QVariant::fromValue(static_cast<void*>(txTable)));

    centralStack_->addWidget(transactionsPage_);
}

void INTcoinGUI::CreateMenuBar()
{
    // File menu
    QMenu* fileMenu = menuBar()->addMenu(tr("&File"));

    createWalletAction_ = fileMenu->addAction(tr("&Create Wallet..."));
    connect(createWalletAction_, &QAction::triggered, this, &INTcoinGUI::ShowCreateWalletDialog);

    openURIAction_ = fileMenu->addAction(tr("&Open URI..."));
    openURIAction_->setShortcut(QKeySequence::Open);
    connect(openURIAction_, &QAction::triggered, this, &INTcoinGUI::ShowOpenURIDialog);

    fileMenu->addSeparator();

    backupWalletAction_ = fileMenu->addAction(tr("&Backup Wallet..."));
    connect(backupWalletAction_, &QAction::triggered, this, &INTcoinGUI::backupWallet);

    fileMenu->addSeparator();

    quitAction_ = fileMenu->addAction(tr("E&xit"));
    quitAction_->setShortcut(QKeySequence::Quit);
    connect(quitAction_, &QAction::triggered, qApp, &QApplication::quit);

    // Settings menu
    QMenu* settingsMenu = menuBar()->addMenu(tr("&Settings"));

    encryptWalletAction_ = settingsMenu->addAction(tr("&Encrypt Wallet..."));
    connect(encryptWalletAction_, &QAction::triggered, this, &INTcoinGUI::encryptWallet);

    changePassphraseAction_ = settingsMenu->addAction(tr("&Change Passphrase..."));
    changePassphraseAction_->setEnabled(false); // Enable when wallet is encrypted
    connect(changePassphraseAction_, &QAction::triggered, this, [this]() {
        if (walletFrame_) {
            walletFrame_->changePassphrase();
        }
    });

    settingsMenu->addSeparator();

    usedSendingAddressesAction_ = settingsMenu->addAction(tr("&Sending Addresses..."));
    connect(usedSendingAddressesAction_, &QAction::triggered, this, [this]() {
        if (walletFrame_) {
            walletFrame_->usedSendingAddresses();
        }
    });

    usedReceivingAddressesAction_ = settingsMenu->addAction(tr("&Receiving Addresses..."));
    connect(usedReceivingAddressesAction_, &QAction::triggered, this, [this]() {
        if (walletFrame_) {
            walletFrame_->usedReceivingAddresses();
        }
    });

    settingsMenu->addSeparator();

    signMessageAction_ = settingsMenu->addAction(tr("Sign &Message..."));
    connect(signMessageAction_, &QAction::triggered, this, &INTcoinGUI::ShowSignMessageDialog);

    verifyMessageAction_ = settingsMenu->addAction(tr("&Verify Message..."));
    connect(verifyMessageAction_, &QAction::triggered, this, &INTcoinGUI::ShowVerifyMessageDialog);

    settingsMenu->addSeparator();

    paymentCodeAction_ = settingsMenu->addAction(tr("&Payment Codes (IIP-47)..."));
    connect(paymentCodeAction_, &QAction::triggered, this, &INTcoinGUI::ShowPaymentCodeDialog);

    settingsMenu->addSeparator();

    // Privacy mode toggle
    privacyModeAction_ = settingsMenu->addAction(tr("&Mask Values"));
    privacyModeAction_->setCheckable(true);
    privacyModeAction_->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_M));
    privacyModeAction_->setToolTip(tr("Hide sensitive information like balances"));
    connect(privacyModeAction_, &QAction::toggled, this, &INTcoinGUI::OnPrivacyModeToggled);

    settingsMenu->addSeparator();

    settingsAction_ = settingsMenu->addAction(tr("&Options..."));
    settingsAction_->setShortcut(QKeySequence::Preferences);
    connect(settingsAction_, &QAction::triggered, this, &INTcoinGUI::ShowSettingsDialog);

    // Mining menu
    QMenu* miningMenu = menuBar()->addMenu(tr("&Mining"));

    miningAction_ = miningMenu->addAction(tr("&Start Mining"));
    miningAction_->setCheckable(true);
    connect(miningAction_, &QAction::triggered, this, &INTcoinGUI::ToggleMining);

    // Window menu
    QMenu* windowMenu = menuBar()->addMenu(tr("&Window"));

    debugWindowAction_ = windowMenu->addAction(tr("&Debug Window"));
    connect(debugWindowAction_, &QAction::triggered, this, &INTcoinGUI::ShowDebugWindow);

    // Help menu
    QMenu* helpMenu = menuBar()->addMenu(tr("&Help"));

    aboutAction_ = helpMenu->addAction(tr("&About INTcoin Core"));
    connect(aboutAction_, &QAction::triggered, this, &INTcoinGUI::ShowAboutDialog);

    helpMenu->addAction(tr("About &Qt"), qApp, &QApplication::aboutQt);
}

void INTcoinGUI::CreateToolBar()
{
    QToolBar* toolbar = addToolBar(tr("Main"));
    toolbar->setMovable(false);
    toolbar->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
    toolbar->setIconSize(QSize(icons::SIZE_TOOLBAR, icons::SIZE_TOOLBAR));

    // Navigation action group
    QActionGroup* navGroup = new QActionGroup(this);

    overviewAction_ = toolbar->addAction(QIcon(":/icons/icons/sidebar/overview.svg"), tr("Overview"));
    overviewAction_->setCheckable(true);
    overviewAction_->setActionGroup(navGroup);
    connect(overviewAction_, &QAction::triggered, this, &INTcoinGUI::GotoOverviewPage);

    sendAction_ = toolbar->addAction(QIcon(":/icons/icons/sidebar/send.svg"), tr("Send"));
    sendAction_->setCheckable(true);
    sendAction_->setActionGroup(navGroup);
    connect(sendAction_, &QAction::triggered, this, &INTcoinGUI::GotoSendCoinsPage);

    receiveAction_ = toolbar->addAction(QIcon(":/icons/icons/sidebar/receive.svg"), tr("Receive"));
    receiveAction_->setCheckable(true);
    receiveAction_->setActionGroup(navGroup);
    connect(receiveAction_, &QAction::triggered, this, &INTcoinGUI::GotoReceivePage);

    miningPageAction_ = toolbar->addAction(QIcon(":/icons/icons/mining/start.svg"), tr("Mining"));
    miningPageAction_->setCheckable(true);
    miningPageAction_->setActionGroup(navGroup);
    connect(miningPageAction_, &QAction::triggered, this, &INTcoinGUI::GotoMiningPage);

    transactionsAction_ = toolbar->addAction(QIcon(":/icons/icons/sidebar/transactions.svg"), tr("Transactions"));
    transactionsAction_->setCheckable(true);
    transactionsAction_->setActionGroup(navGroup);
    connect(transactionsAction_, &QAction::triggered, this, &INTcoinGUI::GotoTransactionsPage);

    overviewAction_->setChecked(true);

    // Spacer to push wallet selector to the right
    QWidget* spacer = new QWidget(this);
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    toolbar->addWidget(spacer);

    // Wallet selector (for multi-wallet support)
    walletSelector_ = new QComboBox(this);
    walletSelector_->setMinimumWidth(150);
    walletSelector_->setToolTip(tr("Select active wallet"));
    walletSelector_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    connect(walletSelector_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &INTcoinGUI::OnWalletSelectorChanged);
    toolbar->addWidget(walletSelector_);

    // Initially hide if only one or no wallets
    walletSelector_->setVisible(false);
}

void INTcoinGUI::CreateStatusBar()
{
    QStatusBar* status = statusBar();
    status->setSizeGripEnabled(false);

    // Connection count
    connectionCountLabel_ = new QLabel(tr("0 connections"), this);
    connectionCountLabel_->setToolTip(tr("Number of network connections"));
    status->addWidget(connectionCountLabel_);

    // Sync progress
    syncProgressBar_ = new QProgressBar(this);
    syncProgressBar_->setMaximumWidth(150);
    syncProgressBar_->setMaximumHeight(18);
    syncProgressBar_->setTextVisible(true);
    syncProgressBar_->setValue(0);
    status->addWidget(syncProgressBar_);

    // Block count
    blocksLabel_ = new QLabel(tr("Synchronizing..."), this);
    status->addWidget(blocksLabel_);

    // Mining status (right side)
    miningLabel_ = new QLabel(this);
    miningLabel_->setVisible(false);
    status->addPermanentWidget(miningLabel_);
}

void INTcoinGUI::CreateTrayIcon()
{
    if (!QSystemTrayIcon::isSystemTrayAvailable()) {
        return;
    }

    trayIcon_ = new QSystemTrayIcon(this);
    trayIcon_->setIcon(QIcon(":/icons/icons/intcoin.png"));
    trayIcon_->setToolTip(APP_NAME);

    // Create tray menu
    trayMenu_ = new QMenu(this);

    QAction* showAction = trayMenu_->addAction(tr("Show/Hide"));
    connect(showAction, &QAction::triggered, this, &INTcoinGUI::ToggleHideWindow);

    trayMenu_->addSeparator();
    trayMenu_->addAction(sendAction_);
    trayMenu_->addAction(receiveAction_);
    trayMenu_->addSeparator();
    trayMenu_->addAction(settingsAction_);
    trayMenu_->addSeparator();
    trayMenu_->addAction(quitAction_);

    trayIcon_->setContextMenu(trayMenu_);

    connect(trayIcon_, &QSystemTrayIcon::activated,
            this, &INTcoinGUI::OnTrayIconActivated);

    if (settings_.showTrayIcon) {
        trayIcon_->show();
    }
}

void INTcoinGUI::SetWalletModel(WalletModel* model)
{
    walletModel_ = model;
    receivePage_->SetWalletModel(model);
    sendPage_->SetWalletModel(model);
}

void INTcoinGUI::SetModels(AddressTableModel* addressModel, TransactionTableModel* txModel)
{
    addressModel_ = addressModel;
    txModel_ = txModel;

    overviewPage_->SetTransactionModel(txModel);
    sendPage_->SetAddressTableModel(addressModel);
    receivePage_->SetAddressTableModel(addressModel);
    miningPage_->SetAddressTableModel(addressModel);

    // Set up transaction table
    QTableView* txTable = transactionsPage_->property("txTable").value<QTableView*>();
    if (txTable && txModel) {
        txTable->setModel(txModel);
    }
}

void INTcoinGUI::SetNodeInterface(INodeInterface* node)
{
    // Disconnect previous connections if any
    for (const auto& conn : nodeConnections_) {
        QObject::disconnect(conn);
    }
    nodeConnections_.clear();

    nodeInterface_ = node;

    // Connect mining signals if node supports it
    if (node) {
        nodeConnections_ << connect(this, &INTcoinGUI::miningRequested,
                this, [this, node](bool enable, const QString& address, int threads) {
            if (enable) {
                auto result = node->StartMining(address, threads);
                if (!result) {
                    ShowNotification(tr("Mining Error"),
                                     QString::fromStdString(ErrorString(result)));
                }
            } else {
                node->StopMining();
            }
        });

        // Connect IBD state changes to mining page
        nodeConnections_ << connect(node, &INodeInterface::ibdStateChanged,
                miningPage_, &MiningPage::SetIBDState);

        // Initialize mining page with current IBD state
        miningPage_->SetIBDState(node->IsInIBD());

        // Connect wallet creation signal to show seed phrase dialog
        nodeConnections_ << connect(node, &INodeInterface::walletCreated,
                this, [this](const QString& mnemonic) {
            if (!mnemonic.isEmpty()) {
                SeedPhraseDialog dlg(mnemonic, this);
                dlg.exec();
            }
        });
    }
}

void INTcoinGUI::SetDisplayUnit(UnitDisplayType unit)
{
    displayUnit_ = unit;
    overviewPage_->SetDisplayUnit(unit);
    sendPage_->SetDisplayUnit(unit);
    receivePage_->SetDisplayUnit(unit);
    miningPage_->SetDisplayUnit(unit);

    if (txModel_) {
        txModel_->SetDisplayUnit(unit);
    }

    UpdateWindowTitle();
}

void INTcoinGUI::RefreshMiningAddresses()
{
    if (miningPage_) {
        miningPage_->RefreshAddresses();
    }
}

void INTcoinGUI::ShowSendPage(const ::SendCoinsRecipient& recipient)
{
    // Switch to send page
    GotoSendCoinsPage();

    // Convert from global SendCoinsRecipient to gui::SendCoinsRecipient
    if (sendPage_) {
        gui::SendCoinsRecipient guiRecipient;
        guiRecipient.address = recipient.address;
        guiRecipient.label = recipient.label;
        guiRecipient.amount = recipient.amount;
        guiRecipient.message = recipient.message;
        guiRecipient.subtractFee = recipient.subtractFeeFromAmount;
        sendPage_->SetRecipient(guiRecipient);
    }
}

void INTcoinGUI::UpdateBalance(CAmount balance, CAmount unconfirmed, CAmount immature)
{
    currentBalance_ = balance;
    overviewPage_->SetBalance(balance, unconfirmed, immature);
    sendPage_->SetBalance(balance);
    UpdateWindowTitle();
}

void INTcoinGUI::UpdateSyncProgress(int progress, int blocksRemaining)
{
    syncProgressBar_->setValue(progress);

    if (progress >= 100) {
        syncProgressBar_->setVisible(false);
        blocksLabel_->setText(tr("Up to date"));
    } else {
        syncProgressBar_->setVisible(true);
        blocksLabel_->setText(tr("%1 blocks remaining").arg(blocksRemaining));
    }

    overviewPage_->SetSyncProgress(progress, blocksRemaining);
}

void INTcoinGUI::UpdateNetworkInfo(int connections, int inbound, int outbound)
{
    if (connections == 0) {
        connectionCountLabel_->setText(tr("No connections"));
        connectionCountLabel_->setStyleSheet(QString("color: %1;").arg(colors::WARNING));
    } else {
        connectionCountLabel_->setText(tr("%1 connections").arg(connections));
        connectionCountLabel_->setStyleSheet("");
    }

    overviewPage_->SetNetworkStatus(connections, inbound, outbound);
}

void INTcoinGUI::UpdateMiningStatus(bool mining, double hashRate, int blocksFound)
{
    isMining_ = mining;
    miningAction_->setChecked(mining);

    if (mining) {
        miningAction_->setText(tr("&Stop Mining"));
        miningLabel_->setText(tr("Mining: %1").arg(FormatHashRate(hashRate)));
        miningLabel_->setVisible(true);
    } else {
        miningAction_->setText(tr("&Start Mining"));
        miningLabel_->setVisible(false);
    }

    overviewPage_->SetMiningStatus(mining, hashRate, blocksFound);
    miningPage_->SetMiningStatus(mining, hashRate, blocksFound);
}

void INTcoinGUI::UpdateNetworkHashRate(double networkHashRate)
{
    miningPage_->SetNetworkHashRate(networkHashRate);
}

void INTcoinGUI::UpdateChainTip(int height, const uint256& hash, int64_t time)
{
    miningPage_->SetChainTip(height, hash, time);
}

void INTcoinGUI::ShowNotification(const QString& title, const QString& message)
{
    if (trayIcon_ && trayIcon_->isVisible()) {
        trayIcon_->showMessage(title, message, QSystemTrayIcon::Information);
    }
}

void INTcoinGUI::IncomingTransaction(const QString& txid, CAmount amount)
{
    // Suppress transaction notifications during Initial Block Download
    // Per BIP-130 guidance: during IBD, the node is processing historical
    // transactions which would spam the user with stale notifications.
    // Only show notifications for transactions received after sync completes.
    if (nodeInterface_ && nodeInterface_->IsInIBD()) {
        return;
    }

    Q_UNUSED(txid);
    QString msg = tr("Incoming transaction: %1")
        .arg(INTcoinAmount::FormatWithUnit(amount, displayUnit_));
    ShowNotification(tr("INTcoin"), msg);
}

void INTcoinGUI::closeEvent(QCloseEvent* event)
{
    if (settings_.minimizeOnClose && trayIcon_ && trayIcon_->isVisible()) {
        hide();
        event->ignore();
    } else {
        event->accept();
    }
}

void INTcoinGUI::changeEvent(QEvent* event)
{
    if (event->type() == QEvent::WindowStateChange) {
        if (isMinimized() && settings_.minimizeToTray && trayIcon_ && trayIcon_->isVisible()) {
            hide();
        }
    }
    QMainWindow::changeEvent(event);
}

void INTcoinGUI::GotoOverviewPage()
{
    centralStack_->setCurrentWidget(overviewPage_);
    overviewAction_->setChecked(true);
}

void INTcoinGUI::GotoSendCoinsPage()
{
    centralStack_->setCurrentWidget(sendPage_);
    sendAction_->setChecked(true);
}

void INTcoinGUI::GotoReceivePage()
{
    centralStack_->setCurrentWidget(receivePage_);
    receiveAction_->setChecked(true);
}

void INTcoinGUI::GotoTransactionsPage()
{
    centralStack_->setCurrentWidget(transactionsPage_);
    transactionsAction_->setChecked(true);
}

void INTcoinGUI::GotoMiningPage()
{
    centralStack_->setCurrentWidget(miningPage_);
    miningPageAction_->setChecked(true);
}

void INTcoinGUI::ShowAboutDialog()
{
    AboutDialog dialog(this);
    dialog.exec();
}

void INTcoinGUI::ShowSettingsDialog()
{
    SettingsDialog dialog(this);
    dialog.SetSettings(settings_);

    connect(&dialog, &SettingsDialog::settingsChanged,
            this, &INTcoinGUI::OnSettingsChanged);
    connect(&dialog, &SettingsDialog::displayUnitChanged,
            this, &INTcoinGUI::OnDisplayUnitChanged);

    dialog.exec();
}

void INTcoinGUI::ShowDebugWindow()
{
    // Create RPCConsole on first use (lazy initialization)
    if (!rpcConsole_) {
        rpcConsole_ = new RPCConsole(this);

        // Connect command execution to node interface
        connect(rpcConsole_, &RPCConsole::commandRequested,
                this, [this](const QString& command) {
            if (!nodeInterface_) {
                rpcConsole_->ShowResponse(tr("No node connection"), true);
                return;
            }

            // Parse the command (method and params)
            QStringList parts = command.split(' ', Qt::SkipEmptyParts);
            if (parts.isEmpty()) {
                return;
            }

            QString method = parts.takeFirst();
            QJsonArray params;

            // Parse remaining arguments
            for (const QString& arg : parts) {
                // Try to parse as number
                bool ok;
                int intVal = arg.toInt(&ok);
                if (ok) {
                    params.append(intVal);
                    continue;
                }
                double doubleVal = arg.toDouble(&ok);
                if (ok) {
                    params.append(doubleVal);
                    continue;
                }
                // Try to parse as bool
                if (arg.toLower() == "true") {
                    params.append(true);
                    continue;
                }
                if (arg.toLower() == "false") {
                    params.append(false);
                    continue;
                }
                // Otherwise treat as string
                params.append(arg);
            }

            // Execute the RPC command
            auto result = nodeInterface_->ExecuteRpc(method, params);
            if (result) {
                QJsonDocument doc;
                if (result.value().isObject()) {
                    doc = QJsonDocument(result.value().toObject());
                } else if (result.value().isArray()) {
                    doc = QJsonDocument(result.value().toArray());
                } else {
                    // Simple value
                    QString response = result.value().toVariant().toString();
                    rpcConsole_->ShowResponse(response);
                    return;
                }
                QString response = QString::fromUtf8(doc.toJson(QJsonDocument::Indented));
                rpcConsole_->ShowResponse(response);
            } else {
                rpcConsole_->ShowResponse(QString::fromStdString(ErrorString(result)), true);
            }
        });

        // Connect disconnect peer request
        connect(rpcConsole_, &RPCConsole::disconnectPeerRequested,
                this, [this](int peerId) {
            if (!nodeInterface_) return;

            // Get peer address from peer ID, then disconnect
            auto peersResult = nodeInterface_->GetPeerInfo();
            if (peersResult) {
                for (const auto& peer : peersResult.value()) {
                    if (peer.nodeId == peerId) {
                        nodeInterface_->DisconnectNode(QString::fromStdString(peer.address));
                        break;
                    }
                }
            }
        });

        // Connect ban peer request
        connect(rpcConsole_, &RPCConsole::banPeerRequested,
                this, [this](int peerId) {
            if (!nodeInterface_) return;

            // Get peer address from peer ID, then ban
            auto peersResult = nodeInterface_->GetPeerInfo();
            if (peersResult) {
                for (const auto& peer : peersResult.value()) {
                    if (peer.nodeId == peerId) {
                        // Extract IP without port for banning
                        QString addr = QString::fromStdString(peer.address);
                        int colonPos = addr.lastIndexOf(':');
                        if (colonPos > 0) {
                            addr = addr.left(colonPos);
                        }
                        nodeInterface_->SetBan(addr, true, 86400); // Ban for 24 hours
                        break;
                    }
                }
            }
        });

        // Connect network toggle request
        connect(rpcConsole_, &RPCConsole::setNetworkActiveRequested,
                this, [this](bool active) {
            if (!nodeInterface_) return;
            QJsonArray params;
            params.append(active);
            nodeInterface_->ExecuteRpc("setnetworkactive", params);
        });
    }

    // Update current info before showing
    if (nodeInterface_) {
        // Update node info
        auto netInfo = nodeInterface_->GetNetworkInfo();
        if (netInfo) {
            QString network = "mainnet";
            if (nodeInterface_->GetNetwork() == NetworkType::TESTNET) network = "testnet";
            else if (nodeInterface_->GetNetwork() == NetworkType::SIGNET) network = "signet";
            else if (nodeInterface_->GetNetwork() == NetworkType::REGTEST) network = "regtest";

            rpcConsole_->SetNodeInfo(
                tr("INTcoin Core"),
                netInfo->subversion,
                network
            );
            rpcConsole_->SetNetworkInfo(netInfo->connections, netInfo->networkActive);
        }

        // Update blockchain info
        auto chainInfo = nodeInterface_->GetBlockchainInfo();
        if (chainInfo) {
            rpcConsole_->SetBlockchainInfo(
                chainInfo->headers,
                chainInfo->blocks,
                chainInfo->verificationProgress
            );
        }

        // Update mempool info
        auto mempoolInfo = nodeInterface_->GetMempoolInfo();
        if (mempoolInfo) {
            rpcConsole_->SetMempoolInfo(mempoolInfo->size, mempoolInfo->bytes);
        }

        // Update peer list
        rpcConsole_->ClearPeers();
        auto peersResult = nodeInterface_->GetPeerInfo();
        if (peersResult) {
            for (const auto& peer : peersResult.value()) {
                rpcConsole_->AddPeer(
                    static_cast<int>(peer.nodeId),
                    QString::fromStdString(peer.address),
                    QString::fromStdString(peer.subVersion),
                    static_cast<int>(peer.pingTime * 1000), // Convert to ms
                    peer.banScore
                );
            }
        }
    }

    rpcConsole_->show();
    rpcConsole_->raise();
    rpcConsole_->activateWindow();
}

void INTcoinGUI::ShowSignMessageDialog()
{
    SignVerifyMessageDialog dlg(this);
    dlg.SetWalletModel(walletModel_);
    if (walletModel_) {
        dlg.SetAddressTableModel(walletModel_->getAddressTableModel());
    }
    dlg.ShowSignTab();

    // Connect signing signal
    connect(&dlg, &SignVerifyMessageDialog::signMessageRequested,
            this, [this, &dlg](const QString& address, const QString& message) {
        if (!walletModel_) {
            dlg.SetSignatureResult(QString(), false, tr("Wallet not available"));
            return;
        }

        QString signature;
        if (walletModel_->signMessage(address, message, signature)) {
            dlg.SetSignatureResult(signature, true, QString());
        } else {
            dlg.SetSignatureResult(QString(), false, tr("Failed to sign message. Is the address in your wallet?"));
        }
    });

    dlg.exec();
}

void INTcoinGUI::ShowVerifyMessageDialog()
{
    SignVerifyMessageDialog dlg(this);
    dlg.SetWalletModel(walletModel_);
    if (walletModel_) {
        dlg.SetAddressTableModel(walletModel_->getAddressTableModel());
    }
    dlg.ShowVerifyTab();

    // Connect verification signal
    connect(&dlg, &SignVerifyMessageDialog::verifyMessageRequested,
            this, [this, &dlg](const QString& address, const QString& message, const QString& signature) {
        if (!walletModel_) {
            dlg.SetVerificationResult(false, tr("Wallet not available"));
            return;
        }

        if (walletModel_->verifyMessage(address, message, signature)) {
            dlg.SetVerificationResult(true, QString());
        } else {
            dlg.SetVerificationResult(false, QString());
        }
    });

    dlg.exec();
}

void INTcoinGUI::ShowPaymentCodeDialog()
{
    PaymentCodeDialog dlg(this);
    dlg.setWalletModel(walletModel_);
    dlg.exec();
}

void INTcoinGUI::OnTrayIconActivated(QSystemTrayIcon::ActivationReason reason)
{
    if (reason == QSystemTrayIcon::DoubleClick ||
        reason == QSystemTrayIcon::Trigger) {
        ToggleHideWindow();
    }
}

void INTcoinGUI::OnSettingsChanged(const AppSettings& settings)
{
    ApplySettings(settings);
    Q_EMIT settingsChanged(settings);
}

void INTcoinGUI::OnDisplayUnitChanged(UnitDisplayType unit)
{
    SetDisplayUnit(unit);
}

void INTcoinGUI::OnPrivacyModeToggled(bool enabled)
{
    setPrivacyMode(enabled);
}

void INTcoinGUI::setPrivacyMode(bool enabled)
{
    if (privacyMode_ != enabled) {
        privacyMode_ = enabled;

        // Update overview page
        if (overviewPage_) {
            overviewPage_->SetPrivacyMode(enabled);
        }

        // Update action state (in case called programmatically)
        if (privacyModeAction_ && privacyModeAction_->isChecked() != enabled) {
            privacyModeAction_->setChecked(enabled);
        }

        // Notify other components that may need to mask values
        Q_EMIT setPrivacy(enabled);
    }
}

void INTcoinGUI::ToggleMining()
{
    Q_EMIT miningToggled(!isMining_);
}

void INTcoinGUI::ToggleHideWindow()
{
    if (isHidden()) {
        show();
        activateWindow();
        raise();
    } else {
        hide();
    }
}

void INTcoinGUI::ApplySettings(const AppSettings& settings)
{
    settings_ = settings;

    // Apply tray icon setting
    if (trayIcon_) {
        trayIcon_->setVisible(settings.showTrayIcon);
    }
}

void INTcoinGUI::UpdateWindowTitle()
{
    QString title = APP_NAME;
    if (currentBalance_ > 0) {
        title += QString(" - %1").arg(
            INTcoinAmount::FormatWithUnit(currentBalance_, displayUnit_));
    }
    setWindowTitle(title);
}

void INTcoinGUI::SaveWindowGeometry()
{
    QSettings settings;
    settings.setValue("MainWindow/geometry", saveGeometry());
    settings.setValue("MainWindow/state", saveState());
}

void INTcoinGUI::RestoreWindowGeometry()
{
    QSettings settings;
    restoreGeometry(settings.value("MainWindow/geometry").toByteArray());
    restoreState(settings.value("MainWindow/state").toByteArray());
}

void INTcoinGUI::setWalletController(WalletController* controller)
{
    walletController_ = controller;

    if (controller) {
        connect(controller, &WalletController::walletAdded, this, &INTcoinGUI::addWallet);
        connect(controller, &WalletController::walletRemoved, this, &INTcoinGUI::removeWallet);
    }
}

void INTcoinGUI::addWallet(WalletModel* walletModel)
{
    if (!walletModel) return;

    // Add to wallet selector
    if (walletSelector_) {
        walletSelector_->addItem(walletModel->getDisplayName(),
                                  QVariant::fromValue(walletModel));

        // Show selector if more than one wallet
        walletSelector_->setVisible(walletSelector_->count() > 1);
    }

    // Add to wallet frame if using multi-wallet UI
    if (walletFrame_) {
        WalletView* view = new WalletView(walletFrame_);
        view->setWalletModel(walletModel);
        walletFrame_->addView(view);
    }

    updateWalletStatus();
}

void INTcoinGUI::removeWallet(WalletModel* walletModel)
{
    if (!walletModel) return;

    // Remove from wallet selector
    if (walletSelector_) {
        for (int i = 0; i < walletSelector_->count(); ++i) {
            if (walletSelector_->itemData(i).value<WalletModel*>() == walletModel) {
                walletSelector_->removeItem(i);
                break;
            }
        }

        // Hide selector if only one wallet
        walletSelector_->setVisible(walletSelector_->count() > 1);
    }

    // Remove from wallet frame
    if (walletFrame_) {
        walletFrame_->removeWallet(walletModel);
    }

    updateWalletStatus();
}

void INTcoinGUI::updateWalletStatus()
{
    // Update encryption status in UI
    WalletModel* currentWallet = walletModel_;
    if (walletFrame_) {
        currentWallet = walletFrame_->currentWalletModel();
    }

    if (currentWallet) {
        WalletModel::EncryptionStatus status = currentWallet->getEncryptionStatus();

        encryptWalletAction_->setEnabled(status == WalletModel::Unencrypted);
        changePassphraseAction_->setEnabled(status != WalletModel::Unencrypted);
    } else {
        encryptWalletAction_->setEnabled(false);
        changePassphraseAction_->setEnabled(false);
    }
}

void INTcoinGUI::ShowCreateWalletDialog()
{
    CreateWalletDialog dlg(this);

    if (dlg.exec() == QDialog::Accepted && walletController_) {
        QString name = dlg.walletName();
        bool encrypt = dlg.isEncryptWalletChecked();
        bool disablePrivate = dlg.isDisablePrivateKeysChecked();
        bool makeBlank = dlg.isMakeBlankWalletChecked();
        QString passphrase = dlg.getPassphrase();

        // Activity is parented to walletController_ and calls deleteLater() in finish()
        CreateWalletActivity* activity = new CreateWalletActivity(walletController_, this);

        connect(activity, &CreateWalletActivity::created, this, [this](WalletModel* model, const QString& mnemonic) {
            // Show seed phrase dialog - this is the ONLY time the seed is displayed
            if (!mnemonic.isEmpty()) {
                SeedPhraseDialog seedDialog(mnemonic, this);
                seedDialog.exec();  // Modal - user must acknowledge before continuing
            }

            ShowNotification(tr("Wallet Created"),
                           tr("Wallet \"%1\" created successfully.").arg(model->getDisplayName()));
        });

        connect(activity, &CreateWalletActivity::failed, this, [this](const QString& error) {
            QMessageBox::critical(this, tr("Wallet Creation Failed"), error);
        });

        activity->create(name, encrypt, disablePrivate, makeBlank, passphrase);
    }
}

void INTcoinGUI::ShowOpenURIDialog()
{
    OpenURIDialog dlg(this);

    if (dlg.exec() == QDialog::Accepted) {
        QString uri = dlg.getURI();

        // Parse the URI and navigate to send page
        ::SendCoinsRecipient recipient;
        if (ParseURIToRecipient(uri, recipient)) {
            ShowSendPage(recipient);
        } else {
            QMessageBox::warning(this, tr("Invalid URI"),
                               tr("The URI could not be parsed."));
        }
    }
}

void INTcoinGUI::OnWalletSelectorChanged(int index)
{
    if (walletSelector_ && index >= 0) {
        WalletModel* wallet = walletSelector_->itemData(index).value<WalletModel*>();
        if (wallet && walletFrame_) {
            walletFrame_->setCurrentWallet(wallet);
        }
    }
}

} // namespace gui
