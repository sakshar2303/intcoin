// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/walletcontroller.h>
#include <qt/askpassphrasedialog.h>
#include <qt/createwalletdialog.h>
#include <qt/guiutil.h>
#include <qt/nodeinterface.h>
#include <qt/walletmodel.h>

#include <QMessageBox>
#include <QMutexLocker>
#include <QTimer>

#include <algorithm>

WalletController::WalletController(gui::INodeInterface* node,
                                   OptionsModel* optionsModel,
                                   QObject* parent)
    : QObject(parent)
    , m_node(node)
    , m_optionsModel(optionsModel)
{
    m_activityThread = new QThread(this);
    m_activityThread->setObjectName("WalletActivity");
    m_activityThread->start();
}

WalletController::~WalletController()
{
    m_activityThread->quit();
    m_activityThread->wait();

    // Clean up wallet models
    QMutexLocker locker(&m_mutex);
    for (WalletModel* wallet : m_wallets) {
        delete wallet;
    }
    m_wallets.clear();
}

std::vector<WalletModel*> WalletController::getOpenWallets() const
{
    QMutexLocker locker(&m_mutex);
    return m_wallets;
}

WalletModel* WalletController::getOrCreateWallet(const QString& name)
{
    {
        QMutexLocker locker(&m_mutex);

        // Check if already open
        for (WalletModel* wallet : m_wallets) {
            if (wallet->getWalletName() == name) {
                return wallet;
            }
        }
    }

    // Try to load the wallet via node interface
    if (!m_node) {
        return nullptr;
    }

    std::string walletName = name.toStdString();
    std::string error;

    if (!m_node->loadWallet(walletName, error)) {
        // Wallet couldn't be loaded - may not exist or other error
        return nullptr;
    }

    // Create wallet model for the loaded wallet
    WalletModel* walletModel = new WalletModel(m_node, m_optionsModel);
    addWallet(walletModel);

    return walletModel;
}

std::vector<QString> WalletController::listWalletDir() const
{
    std::vector<QString> result;

    if (m_node) {
        std::vector<std::string> walletNames = m_node->listWallets();
        for (const auto& name : walletNames) {
            result.push_back(QString::fromStdString(name));
        }
    }

    return result;
}

void WalletController::closeWallet(WalletModel* wallet, QWidget* parent)
{
    if (!wallet) return;

    // Confirm close
    QMessageBox::StandardButton response = QMessageBox::question(
        parent,
        tr("Close Wallet"),
        tr("Are you sure you want to close the wallet \"%1\"?")
            .arg(wallet->getDisplayName()),
        QMessageBox::Yes | QMessageBox::No,
        QMessageBox::No);

    if (response != QMessageBox::Yes) {
        return;
    }

    // Remove from our list
    removeWallet(wallet);
}

void WalletController::closeAllWallets(QWidget* parent)
{
    QMutexLocker locker(&m_mutex);

    while (!m_wallets.empty()) {
        WalletModel* wallet = m_wallets.back();
        locker.unlock();

        Q_EMIT walletRemoved(wallet);
        delete wallet;

        locker.relock();
        m_wallets.pop_back();
    }
}

void WalletController::addWallet(WalletModel* walletModel)
{
    if (!walletModel) return;

    {
        QMutexLocker locker(&m_mutex);

        // Check if already added (by pointer or by name)
        for (WalletModel* existing : m_wallets) {
            if (existing == walletModel) {
                return;  // Same pointer
            }
            if (existing->getWalletName() == walletModel->getWalletName()) {
                return;  // Same wallet name - don't add duplicate
            }
        }

        m_wallets.push_back(walletModel);
    }

    Q_EMIT walletAdded(walletModel);
}

void WalletController::removeWallet(WalletModel* walletModel)
{
    if (!walletModel) return;

    {
        QMutexLocker locker(&m_mutex);

        auto it = std::find(m_wallets.begin(), m_wallets.end(), walletModel);
        if (it == m_wallets.end()) {
            return;
        }

        m_wallets.erase(it);
    }

    Q_EMIT walletRemoved(walletModel);
    walletModel->deleteLater();
}

// ============================================================================
// CreateWalletActivity
// ============================================================================

CreateWalletActivity::CreateWalletActivity(WalletController* controller, QWidget* parentWidget)
    : QObject(controller)
    , m_controller(controller)
    , m_parentWidget(parentWidget)
{
}

void CreateWalletActivity::create(const QString& name, bool encrypt,
                                   bool disablePrivateKeys, bool makeBlank,
                                   const QString& passphrase)
{
    m_name = name;
    m_encrypt = encrypt;
    m_disablePrivateKeys = disablePrivateKeys;
    m_makeBlank = makeBlank;
    m_passphrase = passphrase;

    // Run wallet creation in background
    QTimer::singleShot(0, this, [this]() {
        gui::INodeInterface* node = m_controller->node();

        if (!node) {
            m_error = tr("Node interface not available");
            QTimer::singleShot(0, this, &CreateWalletActivity::finish);
            return;
        }

        // Create wallet via node interface
        std::string walletName = m_name.toStdString();
        std::string passphrase = m_passphrase.toStdString();

        gui::CreateWalletOptions options;
        options.encrypt = m_encrypt;
        options.disablePrivateKeys = m_disablePrivateKeys;
        options.makeBlank = m_makeBlank;

        std::string mnemonic;
        std::string error;
        bool success = node->createWallet(walletName, passphrase, options, mnemonic, error);

        if (!success) {
            m_error = QString::fromStdString(error);
        } else {
            m_mnemonic = QString::fromStdString(mnemonic);
            // Create wallet model
            m_walletModel = new WalletModel(node, m_controller->getOptionsModel());
        }

        QTimer::singleShot(0, this, &CreateWalletActivity::finish);
    });
}

void CreateWalletActivity::finish()
{
    if (m_error.isEmpty() && m_walletModel) {
        m_controller->addWallet(m_walletModel);
        Q_EMIT created(m_walletModel, m_mnemonic);
    } else {
        Q_EMIT failed(m_error);
    }

    deleteLater();
}

// ============================================================================
// OpenWalletActivity
// ============================================================================

OpenWalletActivity::OpenWalletActivity(WalletController* controller, QWidget* parentWidget)
    : QObject(controller)
    , m_controller(controller)
    , m_parentWidget(parentWidget)
{
}

void OpenWalletActivity::open(const QString& name)
{
    m_name = name;

    QTimer::singleShot(0, this, [this]() {
        gui::INodeInterface* node = m_controller->node();

        if (!node) {
            m_error = tr("Node interface not available");
            QTimer::singleShot(0, this, &OpenWalletActivity::finish);
            return;
        }

        std::string walletName = m_name.toStdString();
        std::string error;

        bool success = node->loadWallet(walletName, error);

        if (!success) {
            m_error = QString::fromStdString(error);
        } else {
            m_walletModel = new WalletModel(node, m_controller->getOptionsModel());
        }

        QTimer::singleShot(0, this, &OpenWalletActivity::finish);
    });
}

void OpenWalletActivity::finish()
{
    if (m_error.isEmpty() && m_walletModel) {
        m_controller->addWallet(m_walletModel);
        Q_EMIT opened(m_walletModel);
    } else {
        Q_EMIT failed(m_error);
    }

    deleteLater();
}

// ============================================================================
// CloseWalletActivity
// ============================================================================

CloseWalletActivity::CloseWalletActivity(WalletController* controller, QWidget* parentWidget)
    : QObject(controller)
    , m_controller(controller)
    , m_parentWidget(parentWidget)
{
}

void CloseWalletActivity::close(WalletModel* wallet)
{
    m_wallet = wallet;

    QTimer::singleShot(0, this, [this]() {
        if (!m_wallet) {
            m_error = tr("Invalid wallet");
            QTimer::singleShot(0, this, &CloseWalletActivity::finish);
            return;
        }

        gui::INodeInterface* node = m_controller->node();

        if (!node) {
            m_error = tr("Node interface not available");
            QTimer::singleShot(0, this, &CloseWalletActivity::finish);
            return;
        }

        std::string walletName = m_wallet->getWalletName().toStdString();
        std::string error;

        bool success = node->unloadWallet(walletName, error);

        if (!success) {
            m_error = QString::fromStdString(error);
        }

        QTimer::singleShot(0, this, &CloseWalletActivity::finish);
    });
}

void CloseWalletActivity::finish()
{
    if (m_error.isEmpty()) {
        m_controller->removeWallet(m_wallet);
        Q_EMIT closed();
    } else {
        Q_EMIT failed(m_error);
    }

    deleteLater();
}
