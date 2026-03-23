// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_WALLETFRAME_H
#define INTCOIN_QT_WALLETFRAME_H

#include <qt/sendcoinsentry.h>

#include <QFrame>
#include <QMap>
#include <QObject>

class ClientModel;
class QStackedWidget;
class WalletController;
class WalletModel;
class WalletView;

namespace gui {
class INTcoinGUI;
}

/**
 * Container for multiple wallet views.
 *
 * Manages switching between different wallets and provides common
 * UI elements like the wallet selector.
 */
class WalletFrame : public QFrame
{
    Q_OBJECT

public:
    explicit WalletFrame(gui::INTcoinGUI* gui);
    ~WalletFrame() override;

    /**
     * Set the client model.
     */
    void setClientModel(ClientModel* clientModel);

    /**
     * Set the wallet controller.
     */
    void setWalletController(WalletController* controller);

    /**
     * Add a wallet view.
     */
    bool addView(WalletView* view);

    /**
     * Remove a wallet view by model.
     */
    void removeWallet(WalletModel* walletModel);

    /**
     * Remove all wallet views.
     */
    void removeAllWallets();

    /**
     * Process a payment request for the current wallet.
     */
    bool handlePaymentRequest(const gui::SendCoinsRecipient& recipient);

    /**
     * Show the out of sync warning.
     */
    void showOutOfSyncWarning(bool show);

    /**
     * Get the current wallet model.
     */
    WalletModel* currentWalletModel() const;

    /**
     * Get the current wallet view.
     */
    WalletView* currentWalletView() const;

Q_SIGNALS:
    /**
     * Emitted when active wallet changes.
     */
    void currentWalletSet();

    /**
     * Emitted when a message should be shown.
     */
    void message(const QString& title, const QString& message, unsigned int style);

    /**
     * Emitted when coins are sent.
     */
    void coinsSent();

public Q_SLOTS:
    /**
     * Switch to the specified wallet.
     */
    void setCurrentWallet(WalletModel* walletModel);

    /**
     * Navigate to overview page for current wallet.
     */
    void gotoOverviewPage();

    /**
     * Navigate to send page for current wallet.
     */
    void gotoSendCoinsPage(const QString& address = QString());

    /**
     * Navigate to receive page for current wallet.
     */
    void gotoReceiveCoinsPage();

    /**
     * Navigate to transactions page for current wallet.
     */
    void gotoHistoryPage();

    /**
     * Navigate to mining page for current wallet.
     */
    void gotoMiningPage();

    /**
     * Encrypt current wallet.
     */
    void encryptWallet();

    /**
     * Backup current wallet.
     */
    void backupWallet();

    /**
     * Change passphrase for current wallet.
     */
    void changePassphrase();

    /**
     * Unlock current wallet.
     */
    void unlockWallet();

    /**
     * Show sending addresses.
     */
    void usedSendingAddresses();

    /**
     * Show receiving addresses.
     */
    void usedReceivingAddresses();

private Q_SLOTS:
    void onEncryptionStatusChanged();
    void onWalletAdded(WalletModel* walletModel);

private:
    gui::INTcoinGUI* m_gui{nullptr};
    ClientModel* m_clientModel{nullptr};
    WalletController* m_walletController{nullptr};

    QStackedWidget* m_walletStack{nullptr};
    QMap<WalletModel*, WalletView*> m_walletViews;

    bool m_outOfSync{false};

    void setupUI();
};

#endif // INTCOIN_QT_WALLETFRAME_H
