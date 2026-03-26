// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_WALLETCONTROLLER_H
#define INTCOIN_QT_WALLETCONTROLLER_H

#include <QMutex>
#include <QObject>
#include <QString>
#include <QThread>

#include <map>
#include <memory>
#include <string>
#include <vector>

class OptionsModel;
class WalletModel;

namespace gui {
class INodeInterface;
}

/**
 * Controller for managing multiple wallets.
 *
 * Handles:
 * - Loading and unloading wallets
 * - Creating new wallets
 * - Tracking active wallet
 * - Wallet model lifecycle
 */
class WalletController : public QObject
{
    Q_OBJECT

public:
    explicit WalletController(gui::INodeInterface* node,
                              OptionsModel* optionsModel,
                              QObject* parent = nullptr);
    ~WalletController();

    /**
     * Get node interface.
     */
    gui::INodeInterface* node() const { return m_node; }

    /**
     * Get options model.
     */
    OptionsModel* getOptionsModel() const { return m_optionsModel; }

    /**
     * Get list of wallet models.
     */
    std::vector<WalletModel*> getOpenWallets() const;

    /**
     * Get wallet model by name.
     */
    WalletModel* getOrCreateWallet(const QString& name);

    /**
     * Get list of available wallet names (on disk).
     */
    std::vector<QString> listWalletDir() const;

    /**
     * Close a wallet.
     */
    void closeWallet(WalletModel* wallet, QWidget* parent = nullptr);

    /**
     * Close all wallets.
     */
    void closeAllWallets(QWidget* parent = nullptr);

public Q_SLOTS:
    /**
     * Add a new wallet model (called when wallet loaded).
     */
    void addWallet(WalletModel* walletModel);

    /**
     * Remove a wallet model (called when wallet unloaded).
     */
    void removeWallet(WalletModel* walletModel);

Q_SIGNALS:
    /**
     * Emitted when a wallet is added.
     */
    void walletAdded(WalletModel* walletModel);

    /**
     * Emitted when a wallet is about to be removed.
     */
    void walletRemoved(WalletModel* walletModel);

    /**
     * Emitted when coin/network style changes.
     */
    void coinsSent();

private:
    gui::INodeInterface* m_node;
    OptionsModel* m_optionsModel;

    QThread* m_activityThread{nullptr};
    QObject* m_activityWorker{nullptr};

    mutable QMutex m_mutex;
    std::vector<WalletModel*> m_wallets;
};

/**
 * Worker class for async wallet operations.
 */
class CreateWalletActivity : public QObject
{
    Q_OBJECT

public:
    CreateWalletActivity(WalletController* controller, QWidget* parentWidget);
    virtual ~CreateWalletActivity() = default;

    /**
     * Create a new wallet asynchronously.
     */
    void create(const QString& name, bool encrypt, bool disablePrivateKeys,
                bool makeBlank, const QString& passphrase);

Q_SIGNALS:
    /**
     * Emitted when wallet is created successfully.
     * @param walletModel The new wallet model
     * @param mnemonic The 24-word recovery phrase (only provided at creation)
     */
    void created(WalletModel* walletModel, const QString& mnemonic);
    void failed(const QString& error);

private Q_SLOTS:
    void finish();

private:
    WalletController* m_controller;
    QWidget* m_parentWidget;
    QString m_name;
    QString m_passphrase;
    bool m_encrypt{false};
    bool m_disablePrivateKeys{false};
    bool m_makeBlank{false};
    WalletModel* m_walletModel{nullptr};
    QString m_mnemonic;
    QString m_error;
};

/**
 * Worker class for async wallet open operations.
 */
class OpenWalletActivity : public QObject
{
    Q_OBJECT

public:
    OpenWalletActivity(WalletController* controller, QWidget* parentWidget);
    virtual ~OpenWalletActivity() = default;

    /**
     * Open a wallet asynchronously.
     */
    void open(const QString& name);

Q_SIGNALS:
    void opened(WalletModel* walletModel);
    void failed(const QString& error);

private Q_SLOTS:
    void finish();

private:
    WalletController* m_controller;
    QWidget* m_parentWidget;
    QString m_name;
    WalletModel* m_walletModel{nullptr};
    QString m_error;
};

/**
 * Worker class for async wallet close operations.
 */
class CloseWalletActivity : public QObject
{
    Q_OBJECT

public:
    CloseWalletActivity(WalletController* controller, QWidget* parentWidget);
    virtual ~CloseWalletActivity() = default;

    /**
     * Close a wallet asynchronously.
     */
    void close(WalletModel* wallet);

Q_SIGNALS:
    void closed();
    void failed(const QString& error);

private Q_SLOTS:
    void finish();

private:
    WalletController* m_controller;
    QWidget* m_parentWidget;
    WalletModel* m_wallet{nullptr};
    QString m_error;
};

#endif // INTCOIN_QT_WALLETCONTROLLER_H
