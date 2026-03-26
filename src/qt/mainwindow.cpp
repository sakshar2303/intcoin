// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/mainwindow.h>
#include <qt/debugwindow.h>
#include <qt/walletwidget.h>
#include <qt/guiconstants.h>
#include <qt/intcoinamount.h>

#include <node/node.h>
#include <wallet/walletmanager.h>
#include <wallet/wallet.h>
#include <primitives/block.h>
#include <script/script.h>

#include <QAction>
#include <QApplication>
#include <QProgressDialog>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QStatusBar>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>

namespace gui {

MainWindow::MainWindow(node::Node* node, QWidget* parent)
    : QMainWindow(parent)
    , m_node(node)
{
    setWindowTitle("INTcoin Wallet");
    setMinimumSize(800, 600);

    setupUI();
    setupMenus();
    setupStatusBar();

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

    // Wallet tab
    m_walletWidget = new WalletWidget(m_node, this);
    m_tabs->addTab(m_walletWidget, tr("Wallet"));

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

    QAction* exitAction = fileMenu->addAction(tr("E&xit"));
    exitAction->setShortcut(QKeySequence::Quit);
    connect(exitAction, &QAction::triggered, this, &QMainWindow::close);

    // Debug menu
    QMenu* debugMenu = menuBar()->addMenu(tr("&Debug"));

    QAction* debugWindowAction = debugMenu->addAction(tr("&Debug Window"));
    debugWindowAction->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_D));
    connect(debugWindowAction, &QAction::triggered, this, &MainWindow::onShowDebugWindow);

    // Help menu
    QMenu* helpMenu = menuBar()->addMenu(tr("&Help"));

    QAction* aboutAction = helpMenu->addAction(tr("&About"));
    connect(aboutAction, &QAction::triggered, this, &MainWindow::onShowAbout);
}

void MainWindow::setupStatusBar()
{
    m_syncLabel = new QLabel(tr("Syncing..."));
    m_peersLabel = new QLabel(tr("0 peers"));
    m_heightLabel = new QLabel(tr("Height: 0"));

    statusBar()->addWidget(m_syncLabel);
    statusBar()->addPermanentWidget(m_heightLabel);
    statusBar()->addPermanentWidget(m_peersLabel);
}

void MainWindow::updateStatus()
{
    if (!m_node) return;

    // Get node stats
    auto stats = m_node->GetStats();

    // Update sync status
    int percent = static_cast<int>(stats.syncProgress * 100);
    if (percent >= 99 || !stats.isSyncing) {
        m_syncLabel->setText(tr("Synchronized"));
    } else {
        m_syncLabel->setText(tr("Syncing: %1%").arg(percent));
    }

    // Update height and peers
    m_heightLabel->setText(tr("Height: %1").arg(stats.chainHeight));
    m_peersLabel->setText(tr("%1 peers").arg(stats.connectionCount));

    // Update wallet widget
    if (m_walletWidget) {
        m_walletWidget->updateDisplay();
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
    if (!m_node || !m_node->HasWallet()) {
        QMessageBox::warning(this, tr("Rescan Error"),
            tr("No wallet is loaded."));
        return;
    }

    auto stats = m_node->GetStats();
    if (stats.isSyncing && stats.syncProgress < 0.99) {
        QMessageBox::StandardButton reply = QMessageBox::question(this,
            tr("Rescan Blockchain"),
            tr("The blockchain is still syncing (%1%).\n\n"
               "Rescanning now will only find transactions in blocks already downloaded. "
               "Are you sure you want to rescan now?").arg(static_cast<int>(stats.syncProgress * 100)),
            QMessageBox::Yes | QMessageBox::No);
        if (reply != QMessageBox::Yes) {
            return;
        }
    }

    // Show progress dialog
    QProgressDialog progress(tr("Rescanning blockchain..."), tr("Cancel"), 0, stats.chainHeight, this);
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(0);
    progress.setValue(0);

    auto* walletMgr = m_node->GetWalletManager();
    node::Node* node = m_node;  // Capture for lambda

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
    for (int h = 1; h <= std::min(5, stats.chainHeight); ++h) {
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
    progress.setValue(stats.chainHeight);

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
        m_debugWindow = new DebugWindow(m_node, this);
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

} // namespace gui
