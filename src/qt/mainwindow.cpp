// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/mainwindow.h>
#include <qt/debugwindow.h>
#include <qt/walletwidget.h>
#include <qt/guiconstants.h>
#include <qt/intcoinamount.h>
#include <qt/nodeinterface.h>
#include <qt/localnodeinterface.h>
#include <qt/dialogs/encryptwalletdialog.h>
#include <qt/dialogs/unlockdialog.h>
#include <qt/dialogs/changepassphrasedialog.h>
#include <qt/dialogs/settingsdialog.h>
#include <qt/dialogs/backupwalletdialog.h>
#include <qt/dialogs/exportkeysdialog.h>
#include <qt/dialogs/exporttransactionsdialog.h>
#include <qt/dialogs/signmessagedialog.h>
#include <qt/dialogs/verifymessagedialog.h>
#include <qt/dialogs/debuginfodialog.h>
#include <qt/dialogs/errorreportdialog.h>
#include <qt/notificator.h>
#include <qt/optionsmodel.h>
#include <qt/optionsmodel.h>
#include <qt/widgets/encryptionstatusindicator.h>
#include <qt/widgets/natstatuswidget.h>
#include <qt/pages/sendpage.h>
#include <qt/pages/historypage.h>
#include <qt/pages/addressbookpage.h>
#include <qt/pages/miningpage.h>
#include <qt/pages/lightningpage.h>

#include <node/node.h>
#include <wallet/walletmanager.h>
#include <wallet/wallet.h>
#include <primitives/block.h>
#include <script/script.h>
#include <util/logging.h>

#include <QAction>
#include <QApplication>
#include <QProgressDialog>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QStatusBar>
#include <QSystemTrayIcon>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>

namespace gui {

MainWindow::MainWindow(INodeInterface* nodeInterface, QWidget* parent)
    : QMainWindow(parent)
    , m_nodeInterface(nodeInterface)
{
    setWindowTitle("INTcoin Wallet");
    setMinimumSize(800, 600);

    setupUI();
    setupMenus();
    setupStatusBar();
    setupTrayIcon();
    setupNotifications();

    // Update timer for status
    m_updateTimer = new QTimer(this);
    connect(m_updateTimer, &QTimer::timeout, this, &MainWindow::updateStatus);
    m_updateTimer->start(1000);  // Update every second

    // Initial update
    updateStatus();
}

MainWindow::~MainWindow()
{
    if (m_updateTimer) {
        m_updateTimer->stop();
    }
}

void MainWindow::setupUI()
{
    QWidget* central = new QWidget(this);
    QVBoxLayout* layout = new QVBoxLayout(central);
    layout->setContentsMargins(0, 0, 0, 0);

    m_tabs = new QTabWidget(central);

    // Wallet/Overview tab
    m_walletWidget = new WalletWidget(m_nodeInterface, this);
    m_tabs->addTab(m_walletWidget, tr("Overview"));

    // Send tab
    m_sendPage = new SendPage(m_nodeInterface, this);
    connect(m_sendPage, &SendPage::transactionSent, this, [this](const QString& txid) {
        LOG_INFO(logging::Category::WALLET,
            logging::FormatLogMessage("Transaction sent from GUI: %s", txid.toStdString().c_str()));
        // Refresh wallet display
        if (m_walletWidget) {
            m_walletWidget->updateDisplay();
        }
        // Refresh transaction history
        if (m_historyPage) {
            m_historyPage->refresh();
        }
    });
    m_tabs->addTab(m_sendPage, tr("Send"));

    // Transactions tab
    m_historyPage = new HistoryPage(m_nodeInterface, this);
    connect(m_historyPage, &HistoryPage::transactionAbandoned, this, [this](const QString& txid) {
        LOG_INFO(logging::Category::WALLET,
            logging::FormatLogMessage("Transaction abandoned from GUI: %s", txid.toStdString().c_str()));
        // Refresh wallet display
        if (m_walletWidget) {
            m_walletWidget->updateDisplay();
        }
    });
    m_tabs->addTab(m_historyPage, tr("Transactions"));

    // Address Book tab
    m_addressBookPage = new AddressBookPage(m_nodeInterface, this);
    connect(m_addressBookPage, &AddressBookPage::addressSelected, this,
            [this](const QString& address, const QString& label) {
        LOG_DEBUG(logging::Category::WALLET,
            logging::FormatLogMessage("Address selected from book: %s", address.toStdString().c_str()));
        // Switch to send tab and fill address
        if (m_sendPage) {
            m_sendPage->setRecipient(address, label);
            m_tabs->setCurrentWidget(m_sendPage);
        }
    });
    m_tabs->addTab(m_addressBookPage, tr("Address Book"));

    // Mining tab
    m_miningPage = new MiningPage(m_nodeInterface, this);
    m_tabs->addTab(m_miningPage, tr("Mining"));

    // Lightning tab
    m_lightningPage = new LightningPage(m_nodeInterface, this);
    connect(m_lightningPage, &LightningPage::lightningStatusChanged, this,
            [](bool enabled) {
        LOG_INFO(logging::Category::NET,
            logging::FormatLogMessage("Lightning status changed: %s", enabled ? "enabled" : "disabled"));
    });
    m_tabs->addTab(m_lightningPage, tr("Lightning"));

    layout->addWidget(m_tabs);
    setCentralWidget(central);
}

void MainWindow::setupMenus()
{
    // File menu
    QMenu* fileMenu = menuBar()->addMenu(tr("&File"));

    QAction* newAddrAction = fileMenu->addAction(tr("&New Address"));
    newAddrAction->setShortcut(QKeySequence::New);
    connect(newAddrAction, &QAction::triggered, this, &MainWindow::onGenerateAddress);

    QAction* rescanAction = fileMenu->addAction(tr("&Rescan Blockchain"));
    connect(rescanAction, &QAction::triggered, this, &MainWindow::onRescanBlockchain);

    fileMenu->addSeparator();

    QAction* backupAction = fileMenu->addAction(tr("&Backup Wallet..."));
    backupAction->setStatusTip(tr("Backup wallet to another location"));
    connect(backupAction, &QAction::triggered, this, [this]() {
        BackupWalletDialog dialog(m_nodeInterface, this);
        dialog.exec();
    });

    QAction* exportKeysAction = fileMenu->addAction(tr("Export Private &Keys..."));
    exportKeysAction->setStatusTip(tr("Export private keys to a text file"));
    connect(exportKeysAction, &QAction::triggered, this, [this]() {
        ExportKeysDialog dialog(m_nodeInterface, this);
        dialog.exec();
    });

    QAction* exportTxAction = fileMenu->addAction(tr("Export &Transactions..."));
    exportTxAction->setStatusTip(tr("Export transaction history to CSV"));
    connect(exportTxAction, &QAction::triggered, this, [this]() {
        ExportTransactionsDialog dialog(m_nodeInterface, this);
        dialog.exec();
    });

    fileMenu->addSeparator();

    QAction* exitAction = fileMenu->addAction(tr("E&xit"));
    exitAction->setShortcut(QKeySequence::Quit);
    connect(exitAction, &QAction::triggered, this, &QMainWindow::close);

    // Settings menu
    QMenu* settingsMenu = menuBar()->addMenu(tr("&Settings"));

    m_encryptWalletAction = settingsMenu->addAction(tr("&Encrypt Wallet..."));
    m_encryptWalletAction->setStatusTip(tr("Encrypt the wallet with a passphrase"));
    connect(m_encryptWalletAction, &QAction::triggered, this, &MainWindow::onEncryptWallet);

    m_changePassphraseAction = settingsMenu->addAction(tr("&Change Passphrase..."));
    m_changePassphraseAction->setStatusTip(tr("Change the wallet passphrase"));
    connect(m_changePassphraseAction, &QAction::triggered, this, &MainWindow::onChangePassphrase);

    settingsMenu->addSeparator();

    m_lockWalletAction = settingsMenu->addAction(tr("&Lock Wallet"));
    m_lockWalletAction->setStatusTip(tr("Lock the wallet to prevent sending"));
    connect(m_lockWalletAction, &QAction::triggered, this, &MainWindow::onLockWallet);

    m_unlockWalletAction = settingsMenu->addAction(tr("&Unlock Wallet..."));
    m_unlockWalletAction->setStatusTip(tr("Unlock the wallet for sending"));
    connect(m_unlockWalletAction, &QAction::triggered, this, &MainWindow::onUnlockWallet);

    settingsMenu->addSeparator();

    QAction* preferencesAction = settingsMenu->addAction(tr("&Preferences..."));
    preferencesAction->setShortcut(QKeySequence::Preferences);
    preferencesAction->setStatusTip(tr("Open settings and preferences"));
    connect(preferencesAction, &QAction::triggered, this, &MainWindow::onShowSettings);

    // Initial encryption UI state
    updateEncryptionUI();

    // Tools menu
    QMenu* toolsMenu = menuBar()->addMenu(tr("&Tools"));

    QAction* signMessageAction = toolsMenu->addAction(tr("&Sign Message..."));
    signMessageAction->setStatusTip(tr("Sign a message to prove you own an address"));
    connect(signMessageAction, &QAction::triggered, this, [this]() {
        SignMessageDialog dialog(m_nodeInterface, this);
        dialog.exec();
    });

    QAction* verifyMessageAction = toolsMenu->addAction(tr("&Verify Message..."));
    verifyMessageAction->setStatusTip(tr("Verify a signed message"));
    connect(verifyMessageAction, &QAction::triggered, this, [this]() {
        VerifyMessageDialog dialog(m_nodeInterface, this);
        dialog.exec();
    });

    // Debug menu
    QMenu* debugMenu = menuBar()->addMenu(tr("&Debug"));

    QAction* debugWindowAction = debugMenu->addAction(tr("&Debug Window"));
    debugWindowAction->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_D));
    connect(debugWindowAction, &QAction::triggered, this, &MainWindow::onShowDebugWindow);

    // Help menu
    QMenu* helpMenu = menuBar()->addMenu(tr("&Help"));

    QAction* debugInfoAction = helpMenu->addAction(tr("&Debug Information..."));
    debugInfoAction->setStatusTip(tr("Show debug information for bug reports"));
    connect(debugInfoAction, &QAction::triggered, this, [this]() {
        DebugInfoDialog dialog(m_nodeInterface, this);
        dialog.exec();
    });

    QAction* reportIssueAction = helpMenu->addAction(tr("&Report Issue..."));
    reportIssueAction->setStatusTip(tr("Report a bug or issue"));
    connect(reportIssueAction, &QAction::triggered, this, [this]() {
        ErrorReportDialog dialog(m_nodeInterface, this);
        dialog.exec();
    });

    helpMenu->addSeparator();

    QAction* aboutAction = helpMenu->addAction(tr("&About"));
    connect(aboutAction, &QAction::triggered, this, &MainWindow::onShowAbout);
}

void MainWindow::setupStatusBar()
{
    m_syncLabel = new QLabel(tr("Syncing..."));
    m_peersLabel = new QLabel(tr("0 peers"));
    m_heightLabel = new QLabel(tr("Height: 0"));

    // Encryption status indicator
    m_encryptionStatus = new EncryptionStatusIndicator(this);
    connect(m_encryptionStatus, &EncryptionStatusIndicator::clicked,
            this, &MainWindow::onEncryptionStatusClicked);

    // NAT status indicator
    m_natStatus = new NATStatusWidget(this);
    connect(m_natStatus, &NATStatusWidget::clicked, this, &MainWindow::onNATStatusClicked);

    statusBar()->addWidget(m_syncLabel);
    statusBar()->addPermanentWidget(m_natStatus);
    statusBar()->addPermanentWidget(m_encryptionStatus);
    statusBar()->addPermanentWidget(m_heightLabel);
    statusBar()->addPermanentWidget(m_peersLabel);

    LOG_DEBUG(logging::Category::WALLET, "Status bar initialized with encryption and NAT indicators");
}

void MainWindow::updateStatus()
{
    if (!m_nodeInterface) return;

    // Get blockchain and network info
    auto blockchainInfo = m_nodeInterface->GetBlockchainInfo();
    auto networkInfo = m_nodeInterface->GetNetworkInfo();

    // Update sync status
    int percent = static_cast<int>(blockchainInfo.verificationProgress * 100);
    if (percent >= 99 || !blockchainInfo.initialBlockDownload) {
        m_syncLabel->setText(tr("Synchronized"));
    } else {
        m_syncLabel->setText(tr("Syncing: %1%").arg(percent));
    }

    // Update height and peers
    m_heightLabel->setText(tr("Height: %1").arg(blockchainInfo.blocks));
    m_peersLabel->setText(tr("%1 peers").arg(networkInfo.connections));

    // Update wallet widget
    if (m_walletWidget) {
        m_walletWidget->updateDisplay();
    }

    // Update send page balance
    if (m_sendPage && m_nodeInterface->HasWallet()) {
        auto balance = m_nodeInterface->GetWalletBalance();
        m_sendPage->setBalance(balance.confirmed, balance.unconfirmed, balance.immature);
    }

    // Update encryption status
    if (m_encryptionStatus) {
        m_encryptionStatus->updateFromInterface(m_nodeInterface);
    }
    updateEncryptionUI();

    // Update NAT status
    if (m_natStatus) {
        m_natStatus->updateFromInterface(m_nodeInterface);
    }
}

void MainWindow::onGenerateAddress()
{
    if (m_walletWidget) {
        m_walletWidget->generateNewAddress();
    }
}

void MainWindow::onRescanBlockchain()
{
    if (!m_nodeInterface || !m_nodeInterface->HasWallet()) {
        QMessageBox::warning(this, tr("Rescan Error"),
            tr("No wallet is loaded."));
        return;
    }

    // Rescan requires local node access
    if (!m_nodeInterface->IsLocal()) {
        QMessageBox::warning(this, tr("Rescan Error"),
            tr("Rescan is not available in RPC mode. Please use intcoin-cli rescanblockchain."));
        return;
    }

    auto blockchainInfo = m_nodeInterface->GetBlockchainInfo();
    if (blockchainInfo.initialBlockDownload && blockchainInfo.verificationProgress < 0.99) {
        QMessageBox::StandardButton reply = QMessageBox::question(this,
            tr("Rescan Blockchain"),
            tr("The blockchain is still syncing (%1%).\n\n"
               "Rescanning now will only find transactions in blocks already downloaded. "
               "Are you sure you want to rescan now?").arg(static_cast<int>(blockchainInfo.verificationProgress * 100)),
            QMessageBox::Yes | QMessageBox::No);
        if (reply != QMessageBox::Yes) {
            return;
        }
    }

    // Show progress dialog
    QProgressDialog progress(tr("Rescanning blockchain..."), tr("Cancel"), 0, blockchainInfo.blocks, this);
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(0);
    progress.setValue(0);

    auto* walletMgr = m_nodeInterface->GetWalletManager();

    // Get underlying node for block access (local mode only)
    auto* localInterface = dynamic_cast<LocalNodeInterface*>(m_nodeInterface);
    node::Node* node = localInterface ? localInterface->GetNode() : nullptr;
    if (!node) {
        QMessageBox::critical(this, tr("Error"), tr("Failed to access node for rescan."));
        return;
    }

    // Create callback that also updates progress
    int lastProgress = 0;
    auto getBlockFn = [node, &progress, &lastProgress](int height, CBlock& block) -> bool {
        if (progress.wasCanceled()) {
            return false;
        }
        if (height > lastProgress + 100) {
            progress.setValue(height);
            lastProgress = height;
            QApplication::processEvents();
        }
        return node->GetBlockByHeight(height, block);
    };

    // First, check what addresses are in the coinbase outputs
    QString debugInfo;
    for (int h = 1; h <= std::min(5, blockchainInfo.blocks); ++h) {
        CBlock block;
        if (node->GetBlockByHeight(h, block) && !block.vtx.empty()) {
            const auto& coinbase = block.vtx[0];
            debugInfo += QString("Block %1 coinbase outputs:\n").arg(h);
            for (size_t i = 0; i < coinbase->vout.size(); ++i) {
                const auto& out = coinbase->vout[i];
                CScript script(out.scriptPubKey.begin(), out.scriptPubKey.end());
                wallet::CTxDestination dest;
                if (wallet::ExtractDestination(script, dest)) {
                    std::string addr = wallet::WalletManager::EncodeAddress(dest);
                    debugInfo += QString("  Output %1: %2 INT to %3\n")
                        .arg(i)
                        .arg(out.nValue / 10000.0, 0, 'f', 4)
                        .arg(QString::fromStdString(addr));
                } else {
                    debugInfo += QString("  Output %1: %2 INT (non-standard script)\n")
                        .arg(i)
                        .arg(out.nValue / 10000.0, 0, 'f', 4);
                }
            }
        }
    }

    size_t found = walletMgr->RescanBlockchain(getBlockFn, 0, -1);
    progress.setValue(blockchainInfo.blocks);

    QMessageBox::information(this, tr("Rescan Complete"),
        tr("Rescan finished. Found %1 transactions.\n\n%2").arg(found).arg(debugInfo));

    // Update display
    if (m_walletWidget) {
        m_walletWidget->updateDisplay();
    }
}

void MainWindow::onShowDebugWindow()
{
    if (!m_debugWindow) {
        m_debugWindow = new DebugWindow(m_nodeInterface, this);
    }
    m_debugWindow->show();
    m_debugWindow->raise();
    m_debugWindow->activateWindow();
}

void MainWindow::onShowAbout()
{
    QMessageBox::about(this, tr("About INTcoin"),
        tr("<h3>INTcoin Wallet</h3>"
           "<p>Version 1.0.0</p>"
           "<p>Post-quantum cryptocurrency using ML-DSA-87 signatures.</p>"
           "<p>Copyright 2024-2026 The INTcoin Core developers</p>"));
}

void MainWindow::onEncryptWallet()
{
    LOG_DEBUG(logging::Category::WALLET, "User initiated wallet encryption");

    if (!m_nodeInterface || !m_nodeInterface->HasWallet()) {
        LOG_WARNING(logging::Category::WALLET, "Encrypt wallet failed: no wallet available");
        QMessageBox::warning(this, tr("Error"), tr("No wallet is available."));
        return;
    }

    // Check if already encrypted
    if (m_nodeInterface->GetWalletState() != wallet::WalletState::UNENCRYPTED) {
        LOG_INFO(logging::Category::WALLET, "Wallet already encrypted");
        QMessageBox::information(this, tr("Already Encrypted"),
            tr("This wallet is already encrypted. Use 'Change Passphrase' to update it."));
        return;
    }

    EncryptWalletDialog dialog(m_nodeInterface, this);
    if (dialog.exec() == QDialog::Accepted && dialog.wasSuccessful()) {
        LOG_INFO(logging::Category::WALLET, "Wallet encryption successful");
        updateEncryptionUI();
        if (m_encryptionStatus) {
            m_encryptionStatus->updateFromInterface(m_nodeInterface);
        }
    }
}

void MainWindow::onChangePassphrase()
{
    LOG_DEBUG(logging::Category::WALLET, "User initiated passphrase change");

    if (!m_nodeInterface || !m_nodeInterface->HasWallet()) {
        LOG_WARNING(logging::Category::WALLET, "Change passphrase failed: no wallet available");
        QMessageBox::warning(this, tr("Error"), tr("No wallet is available."));
        return;
    }

    // Check if wallet is encrypted
    if (m_nodeInterface->GetWalletState() == wallet::WalletState::UNENCRYPTED) {
        LOG_INFO(logging::Category::WALLET, "Wallet not encrypted - cannot change passphrase");
        QMessageBox::information(this, tr("Not Encrypted"),
            tr("The wallet is not encrypted. Encrypt the wallet first to set a passphrase."));
        return;
    }

    ChangePassphraseDialog dialog(m_nodeInterface, this);
    if (dialog.exec() == QDialog::Accepted && dialog.wasSuccessful()) {
        LOG_INFO(logging::Category::WALLET, "Passphrase change successful");
    }
}

void MainWindow::onLockWallet()
{
    LOG_DEBUG(logging::Category::WALLET, "User initiated wallet lock");

    if (!m_nodeInterface || !m_nodeInterface->HasWallet()) {
        LOG_WARNING(logging::Category::WALLET, "Lock wallet failed: no wallet available");
        return;
    }

    auto state = m_nodeInterface->GetWalletState();
    if (state == wallet::WalletState::UNENCRYPTED) {
        LOG_INFO(logging::Category::WALLET, "Wallet not encrypted - cannot lock");
        QMessageBox::information(this, tr("Not Encrypted"),
            tr("The wallet is not encrypted. Encrypt the wallet first to enable locking."));
        return;
    }

    if (state == wallet::WalletState::LOCKED) {
        LOG_DEBUG(logging::Category::WALLET, "Wallet already locked");
        return;
    }

    m_nodeInterface->LockWallet();
    LOG_INFO(logging::Category::WALLET, "Wallet locked successfully");
    updateEncryptionUI();
    if (m_encryptionStatus) {
        m_encryptionStatus->updateFromInterface(m_nodeInterface);
    }
}

void MainWindow::onUnlockWallet()
{
    LOG_DEBUG(logging::Category::WALLET, "User initiated wallet unlock");

    if (!m_nodeInterface || !m_nodeInterface->HasWallet()) {
        LOG_WARNING(logging::Category::WALLET, "Unlock wallet failed: no wallet available");
        QMessageBox::warning(this, tr("Error"), tr("No wallet is available."));
        return;
    }

    auto state = m_nodeInterface->GetWalletState();
    if (state == wallet::WalletState::UNENCRYPTED) {
        LOG_INFO(logging::Category::WALLET, "Wallet not encrypted - no unlock needed");
        QMessageBox::information(this, tr("Not Encrypted"),
            tr("The wallet is not encrypted. No unlock is needed."));
        return;
    }

    if (state == wallet::WalletState::UNLOCKED) {
        LOG_DEBUG(logging::Category::WALLET, "Wallet already unlocked");
        QMessageBox::information(this, tr("Already Unlocked"),
            tr("The wallet is already unlocked."));
        return;
    }

    UnlockDialog dialog(m_nodeInterface, false, this);
    if (dialog.exec() == QDialog::Accepted && dialog.wasSuccessful()) {
        LOG_INFO(logging::Category::WALLET, "Wallet unlocked successfully");
        updateEncryptionUI();
        if (m_encryptionStatus) {
            m_encryptionStatus->updateFromInterface(m_nodeInterface);
        }
    }
}

void MainWindow::onEncryptionStatusClicked()
{
    LOG_DEBUG(logging::Category::WALLET, "User clicked encryption status indicator");

    if (!m_nodeInterface || !m_nodeInterface->HasWallet()) {
        return;
    }

    auto state = m_nodeInterface->GetWalletState();
    switch (state) {
        case wallet::WalletState::UNINITIALIZED:
            // Wallet not ready yet
            break;
        case wallet::WalletState::UNENCRYPTED:
            onEncryptWallet();
            break;
        case wallet::WalletState::LOCKED:
            onUnlockWallet();
            break;
        case wallet::WalletState::UNLOCKED:
            onLockWallet();
            break;
    }
}

void MainWindow::onShowSettings()
{
    LOG_DEBUG(logging::Category::WALLET, "Opening settings dialog");
    SettingsDialog dialog(&GetOptionsModel(), this);
    dialog.exec();
}

void MainWindow::onNATStatusClicked()
{
    LOG_DEBUG(logging::Category::NET, "NAT status clicked - showing details");

    QString title = tr("NAT Traversal Status");
    QString message;

    if (!m_natStatus) {
        message = tr("NAT status information is not available.");
    } else if (!m_natStatus->isEnabled()) {
        message = tr(
            "<b>Status:</b> Disabled<br><br>"
            "NAT traversal (PCP/NAT-PMP) is not enabled.<br><br>"
            "Without NAT traversal, inbound connections from the internet "
            "may not work if you are behind a router or firewall.<br><br>"
            "<b>To enable:</b> Start the node with <code>-natpmp</code> or "
            "<code>-pcp</code> command line option."
        );
    } else if (m_natStatus->isSuccess() && m_natStatus->mappingCount() > 0) {
        QString externalAddr = m_natStatus->externalAddress();
        if (externalAddr.isEmpty()) {
            externalAddr = tr("Unknown");
        }

        message = tr(
            "<b>Status:</b> <span style='color: green;'>Active</span><br><br>"
            "<b>External Address:</b> %1<br>"
            "<b>Active Mappings:</b> %2<br><br>"
            "Your port has been successfully mapped on your router. "
            "Inbound connections from the internet should work correctly.<br><br>"
            "<b>Protocol:</b> PCP (RFC 6887) or NAT-PMP (RFC 6886)"
        ).arg(externalAddr).arg(m_natStatus->mappingCount());
    } else {
        message = tr(
            "<b>Status:</b> <span style='color: orange;'>Pending/Failed</span><br><br>"
            "NAT traversal is enabled but no active port mappings were created.<br><br>"
            "<b>Possible reasons:</b><ul>"
            "<li>Your router doesn't support PCP or NAT-PMP</li>"
            "<li>Port mapping is still in progress</li>"
            "<li>Router firewall is blocking the request</li>"
            "<li>UPnP/NAT-PMP is disabled on your router</li>"
            "</ul><br>"
            "<b>Solutions:</b><ul>"
            "<li>Enable UPnP or NAT-PMP in your router settings</li>"
            "<li>Manually forward port 2210 (mainnet) or 12210 (testnet)</li>"
            "<li>Contact your network administrator</li>"
            "</ul>"
        );
    }

    QMessageBox msgBox(this);
    msgBox.setWindowTitle(title);
    msgBox.setTextFormat(Qt::RichText);
    msgBox.setText(message);
    msgBox.setIcon(QMessageBox::Information);
    msgBox.exec();
}

void MainWindow::updateEncryptionUI()
{
    if (!m_nodeInterface || !m_nodeInterface->HasWallet()) {
        // No wallet - disable all encryption actions
        if (m_encryptWalletAction) m_encryptWalletAction->setEnabled(false);
        if (m_changePassphraseAction) m_changePassphraseAction->setEnabled(false);
        if (m_lockWalletAction) m_lockWalletAction->setEnabled(false);
        if (m_unlockWalletAction) m_unlockWalletAction->setEnabled(false);
        return;
    }

    auto state = m_nodeInterface->GetWalletState();

    switch (state) {
        case wallet::WalletState::UNINITIALIZED:
            // Wallet not ready - disable all
            if (m_encryptWalletAction) m_encryptWalletAction->setEnabled(false);
            if (m_changePassphraseAction) m_changePassphraseAction->setEnabled(false);
            if (m_lockWalletAction) m_lockWalletAction->setEnabled(false);
            if (m_unlockWalletAction) m_unlockWalletAction->setEnabled(false);
            break;

        case wallet::WalletState::UNENCRYPTED:
            // Can encrypt, cannot change passphrase/lock/unlock
            if (m_encryptWalletAction) m_encryptWalletAction->setEnabled(true);
            if (m_changePassphraseAction) m_changePassphraseAction->setEnabled(false);
            if (m_lockWalletAction) m_lockWalletAction->setEnabled(false);
            if (m_unlockWalletAction) m_unlockWalletAction->setEnabled(false);
            break;

        case wallet::WalletState::LOCKED:
            // Cannot encrypt (already done), can change passphrase, cannot lock, can unlock
            if (m_encryptWalletAction) m_encryptWalletAction->setEnabled(false);
            if (m_changePassphraseAction) m_changePassphraseAction->setEnabled(true);
            if (m_lockWalletAction) m_lockWalletAction->setEnabled(false);
            if (m_unlockWalletAction) m_unlockWalletAction->setEnabled(true);
            break;

        case wallet::WalletState::UNLOCKED:
            // Cannot encrypt (already done), can change passphrase, can lock, cannot unlock
            if (m_encryptWalletAction) m_encryptWalletAction->setEnabled(false);
            if (m_changePassphraseAction) m_changePassphraseAction->setEnabled(true);
            if (m_lockWalletAction) m_lockWalletAction->setEnabled(true);
            if (m_unlockWalletAction) m_unlockWalletAction->setEnabled(false);
            break;
    }
}

void MainWindow::setupTrayIcon()
{
    // Create system tray icon
    m_trayIcon = new QSystemTrayIcon(this);
    m_trayIcon->setIcon(QIcon(":/icons/intcoin"));
    m_trayIcon->setToolTip(tr("INTcoin Wallet"));

    // Create tray menu
    QMenu* trayMenu = new QMenu(this);

    QAction* showAction = trayMenu->addAction(tr("Show Window"));
    connect(showAction, &QAction::triggered, this, [this]() {
        show();
        raise();
        activateWindow();
    });

    trayMenu->addSeparator();

    QAction* quitAction = trayMenu->addAction(tr("Quit"));
    connect(quitAction, &QAction::triggered, qApp, &QApplication::quit);

    m_trayIcon->setContextMenu(trayMenu);

    // Double-click to show window
    connect(m_trayIcon, &QSystemTrayIcon::activated, this,
            [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::DoubleClick) {
            show();
            raise();
            activateWindow();
        }
    });

    m_trayIcon->show();
}

void MainWindow::setupNotifications()
{
    m_notificator = new Notificator("INTcoin", m_trayIcon, this);

    // Connect to options model for enabled state
    connect(&GetOptionsModel(), &OptionsModel::settingChanged, this,
            [this](const QString& key) {
        if (key == "notifications" && m_notificator) {
            m_notificator->setEnabled(GetOptionsModel().getNotificationsEnabled());
        }
    });

    m_notificator->setEnabled(GetOptionsModel().getNotificationsEnabled());

    // Example: Connect to wallet events for notifications
    // These would be connected to actual wallet signals when available
    LOG_DEBUG(logging::Category::WALLET, "Notification system initialized");
}

} // namespace gui
