// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/walletframe.h>
#include <qt/guiutil.h>
#include <qt/intcoingui.h>
#include <qt/walletcontroller.h>
#include <qt/walletmodel.h>
#include <qt/walletview.h>

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QObject>
#include <QStackedWidget>
#include <QVBoxLayout>

WalletFrame::WalletFrame(gui::INTcoinGUI* gui)
    : QFrame(gui)
    , m_gui(gui)
{
    setupUI();
}

WalletFrame::~WalletFrame()
{
}

void WalletFrame::setupUI()
{
    QVBoxLayout* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    m_walletStack = new QStackedWidget(this);
    layout->addWidget(m_walletStack);

    // Add placeholder when no wallets are loaded
    QWidget* noWalletWidget = new QWidget(this);
    QVBoxLayout* noWalletLayout = new QVBoxLayout(noWalletWidget);
    noWalletLayout->setAlignment(Qt::AlignCenter);

    QLabel* noWalletLabel = new QLabel(tr("No wallet loaded.\nCreate or load a wallet to continue."), noWalletWidget);
    noWalletLabel->setAlignment(Qt::AlignCenter);
    noWalletLabel->setStyleSheet("color: gray; font-size: 14pt;");
    noWalletLayout->addWidget(noWalletLabel);

    m_walletStack->addWidget(noWalletWidget);
}

void WalletFrame::setClientModel(ClientModel* clientModel)
{
    m_clientModel = clientModel;

    for (auto it = m_walletViews.begin(); it != m_walletViews.end(); ++it) {
        it.value()->setClientModel(clientModel);
    }
}

void WalletFrame::setWalletController(WalletController* controller)
{
    if (!controller) {
        return;
    }

    m_walletController = controller;

    // Use new-style signal/slot connections for type safety
    connect(controller, &WalletController::walletAdded,
            this, &WalletFrame::onWalletAdded);
    connect(controller, &WalletController::walletRemoved,
            this, &WalletFrame::removeWallet);
}

bool WalletFrame::addView(WalletView* view)
{
    if (!view || !view->getWalletModel()) {
        return false;
    }

    WalletModel* walletModel = view->getWalletModel();

    // Check if already added
    if (m_walletViews.contains(walletModel)) {
        return false;
    }

    m_walletViews[walletModel] = view;
    m_walletStack->addWidget(view);

    // Connect signals (using modern C++11 function pointer syntax)
    connect(view, &WalletView::message, this, &WalletFrame::message);
    connect(view, &WalletView::coinsSent, this, &WalletFrame::coinsSent);
    connect(view, &WalletView::encryptionStatusChanged, this, &WalletFrame::onEncryptionStatusChanged);

    // Set as current if first wallet
    if (m_walletViews.size() == 1) {
        setCurrentWallet(walletModel);
    }

    return true;
}

void WalletFrame::removeWallet(WalletModel* walletModel)
{
    if (!walletModel || !m_walletViews.contains(walletModel)) {
        return;
    }

    WalletView* view = m_walletViews.take(walletModel);
    m_walletStack->removeWidget(view);
    view->deleteLater();

    // Switch to another wallet if available
    if (!m_walletViews.isEmpty()) {
        setCurrentWallet(m_walletViews.begin().key());
    }
}

void WalletFrame::removeAllWallets()
{
    for (auto it = m_walletViews.begin(); it != m_walletViews.end(); ++it) {
        m_walletStack->removeWidget(it.value());
        it.value()->deleteLater();
    }
    m_walletViews.clear();
}

bool WalletFrame::handlePaymentRequest(const gui::SendCoinsRecipient& recipient)
{
    WalletView* view = currentWalletView();
    if (view) {
        return view->handlePaymentRequest(recipient);
    }
    return false;
}

void WalletFrame::showOutOfSyncWarning(bool show)
{
    m_outOfSync = show;
    for (auto it = m_walletViews.begin(); it != m_walletViews.end(); ++it) {
        it.value()->showOutOfSyncWarning(show);
    }
}

WalletModel* WalletFrame::currentWalletModel() const
{
    WalletView* view = currentWalletView();
    return view ? view->getWalletModel() : nullptr;
}

WalletView* WalletFrame::currentWalletView() const
{
    QWidget* current = m_walletStack->currentWidget();
    return qobject_cast<WalletView*>(current);
}

void WalletFrame::setCurrentWallet(WalletModel* walletModel)
{
    if (!walletModel || !m_walletViews.contains(walletModel)) {
        return;
    }

    WalletView* view = m_walletViews[walletModel];
    m_walletStack->setCurrentWidget(view);
    view->showOutOfSyncWarning(m_outOfSync);

    Q_EMIT currentWalletSet();
}

void WalletFrame::gotoOverviewPage()
{
    WalletView* view = currentWalletView();
    if (view) {
        view->gotoOverviewPage();
    }
}

void WalletFrame::gotoSendCoinsPage(const QString& address)
{
    WalletView* view = currentWalletView();
    if (view) {
        view->gotoSendCoinsPage(address);
    }
}

void WalletFrame::gotoReceiveCoinsPage()
{
    WalletView* view = currentWalletView();
    if (view) {
        view->gotoReceiveCoinsPage();
    }
}

void WalletFrame::gotoHistoryPage()
{
    WalletView* view = currentWalletView();
    if (view) {
        view->gotoHistoryPage();
    }
}

void WalletFrame::gotoMiningPage()
{
    WalletView* view = currentWalletView();
    if (view) {
        view->gotoMiningPage();
    }
}

void WalletFrame::encryptWallet()
{
    WalletView* view = currentWalletView();
    if (view) {
        view->encryptWallet();
    }
}

void WalletFrame::backupWallet()
{
    WalletView* view = currentWalletView();
    if (view) {
        view->backupWallet();
    }
}

void WalletFrame::changePassphrase()
{
    WalletView* view = currentWalletView();
    if (view) {
        view->changePassphrase();
    }
}

void WalletFrame::unlockWallet()
{
    WalletView* view = currentWalletView();
    if (view) {
        view->unlockWallet();
    }
}

void WalletFrame::usedSendingAddresses()
{
    WalletView* view = currentWalletView();
    if (view) {
        view->usedSendingAddresses();
    }
}

void WalletFrame::usedReceivingAddresses()
{
    WalletView* view = currentWalletView();
    if (view) {
        view->usedReceivingAddresses();
    }
}

void WalletFrame::onEncryptionStatusChanged()
{
    if (m_gui) {
        m_gui->updateWalletStatus();
    }
}

void WalletFrame::onWalletAdded(WalletModel* walletModel)
{
    WalletView* view = new WalletView(this);
    view->setClientModel(m_clientModel);
    view->setWalletModel(walletModel);
    addView(view);
}
