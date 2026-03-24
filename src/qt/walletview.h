// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_WALLETVIEW_H
#define INTCOIN_QT_WALLETVIEW_H

#include <qt/sendcoinsentry.h>

#include <QObject>
#include <QStackedWidget>

class ClientModel;
class OptionsModel;
class WalletModel;

namespace gui {
class AddressBookPage;
class MiningPage;
class OverviewPage;
class ReceivePage;
class SendCoinsPage;
class TransactionView;
}

/**
 * View for a single wallet.
 *
 * Contains the wallet's pages (overview, send, receive, transactions, mining)
 * and manages navigation between them.
 */
class WalletView : public QStackedWidget
{
    Q_OBJECT

public:
    explicit WalletView(QWidget* parent = nullptr);
    ~WalletView() override;

    /**
     * Set the client model (blockchain state).
     */
    void setClientModel(ClientModel* clientModel);

    /**
     * Set the wallet model.
     */
    void setWalletModel(WalletModel* walletModel);

    /**
     * Get the wallet model.
     */
    WalletModel* getWalletModel() const { return m_walletModel; }

    /**
     * Process a payment request URI.
     */
    bool handlePaymentRequest(const gui::SendCoinsRecipient& recipient);

    /**
     * Show the outgoing transaction prompt.
     */
    void showOutOfSyncWarning(bool show);

public Q_SLOTS:
    /**
     * Switch to overview page.
     */
    void gotoOverviewPage();

    /**
     * Switch to send coins page.
     */
    void gotoSendCoinsPage(const QString& address = QString());

    /**
     * Switch to receive coins page.
     */
    void gotoReceiveCoinsPage();

    /**
     * Switch to transactions page.
     */
    void gotoHistoryPage();

    /**
     * Switch to mining page.
     */
    void gotoMiningPage();

    /**
     * Encrypt the wallet.
     */
    void encryptWallet();

    /**
     * Backup the wallet.
     */
    void backupWallet();

    /**
     * Change the passphrase.
     */
    void changePassphrase();

    /**
     * Unlock wallet for staking or mining.
     */
    void unlockWallet();

    /**
     * Used when wallet is unlocked.
     */
    void usedSendingAddresses();

    /**
     * Used when wallet is unlocked.
     */
    void usedReceivingAddresses();

    /**
     * Update display unit from options model.
     */
    void updateDisplayUnit();

Q_SIGNALS:
    /**
     * Emitted when a message should be displayed.
     */
    void message(const QString& title, const QString& message, unsigned int style);

    /**
     * Emitted when encryption status changes.
     */
    void encryptionStatusChanged();

    /**
     * Emitted when transaction history requires attention.
     */
    void incomingTransaction(const QString& date, int unit, int64_t amount,
                             const QString& type, const QString& address,
                             const QString& label, const QString& walletName);

    /**
     * Emitted when current wallet requires unlock.
     */
    void requireUnlock();

    /**
     * Emitted for coin sending.
     */
    void coinsSent();

    /**
     * Emitted when outgoing tx is signaled.
     */
    void outOfSyncWarningClicked();

private:
    ClientModel* m_clientModel{nullptr};
    WalletModel* m_walletModel{nullptr};

    // Pages
    gui::OverviewPage* m_overviewPage{nullptr};
    gui::SendCoinsPage* m_sendCoinsPage{nullptr};
    gui::ReceivePage* m_receivePage{nullptr};
    gui::TransactionView* m_transactionView{nullptr};
    gui::MiningPage* m_miningPage{nullptr};
    gui::AddressBookPage* m_usedSendingAddresses{nullptr};
    gui::AddressBookPage* m_usedReceivingAddresses{nullptr};

    // Out-of-sync warning overlay
    class QLabel* m_syncWarningLabel{nullptr};
    bool m_showingSyncWarning{false};

    void setupUI();
    void createSyncWarningLabel();
};

#endif // INTCOIN_QT_WALLETVIEW_H
