// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_INTCOINGUI_H
#define INTCOIN_QT_INTCOINGUI_H

#include <qt/settingsdialog.h>
#include <qt/unitdisplaytype.h>
#include <qt/walletmodel.h>

#include <consensus/amount.h>
#include <primitives/uint256.h>

#include <QMainWindow>
#include <QSystemTrayIcon>

class QAction;
class QComboBox;
class QLabel;
class QMenu;
class QProgressBar;
class QStackedWidget;
class QTimer;
class WalletController;
class WalletFrame;
class WalletModel;
class WalletView;

namespace gui {

struct SendCoinsRecipient;

class AddressTableModel;
class INodeInterface;
class MiningPage;
class OverviewPage;
class ReceivePage;
class RPCConsole;
class SendCoinsPage;
class TransactionTableModel;

} // namespace gui

namespace gui {

/**
 * Main application window.
 */
class INTcoinGUI : public QMainWindow {
    Q_OBJECT

public:
    explicit INTcoinGUI(QWidget* parent = nullptr);
    ~INTcoinGUI() override;

    /**
     * Set the models for data display.
     */
    void SetModels(AddressTableModel* addressModel, TransactionTableModel* txModel);

    /**
     * Set the wallet model.
     */
    void SetWalletModel(WalletModel* model);

    /**
     * Set the node interface for communication with the node.
     */
    void SetNodeInterface(INodeInterface* node);

    /**
     * Get the node interface.
     */
    INodeInterface* GetNodeInterface() const { return nodeInterface_; }

    /**
     * Set the display unit.
     */
    void SetDisplayUnit(UnitDisplayType unit);

    /**
     * Refresh the mining page address list.
     */
    void RefreshMiningAddresses();

    /**
     * Show send page with a pre-filled recipient.
     * Used for intcoin: URI handling.
     *
     * @param recipient Recipient from PaymentServer (uses global SendCoinsRecipient)
     */
    void ShowSendPage(const ::SendCoinsRecipient& recipient);

    /**
     * Set the wallet controller for multi-wallet support.
     */
    void setWalletController(WalletController* controller);

    /**
     * Check if privacy mode is enabled.
     */
    bool isPrivacyModeActivated() const { return privacyMode_; }

    /**
     * Set privacy mode (mask sensitive values).
     */
    void setPrivacyMode(bool enabled);

    /**
     * Get the wallet controller.
     */
    WalletController* getWalletController() const { return walletController_; }

    /**
     * Add a wallet to the GUI.
     */
    void addWallet(WalletModel* walletModel);

    /**
     * Remove a wallet from the GUI.
     */
    void removeWallet(WalletModel* walletModel);

    /**
     * Update the wallet status indicators (encryption, etc).
     */
    void updateWalletStatus();

public Q_SLOTS:
    /**
     * Update wallet balance.
     */
    void UpdateBalance(CAmount balance, CAmount unconfirmed, CAmount immature);

    /**
     * Update sync progress.
     */
    void UpdateSyncProgress(int progress, int blocksRemaining);

    /**
     * Update network info.
     */
    void UpdateNetworkInfo(int connections, int inbound, int outbound);

    /**
     * Update mining status.
     */
    void UpdateMiningStatus(bool mining, double hashRate, int blocksFound);

    /**
     * Update network hashrate for mining page.
     */
    void UpdateNetworkHashRate(double networkHashRate);

    /**
     * Update chain tip (for mining page tip change detection).
     */
    void UpdateChainTip(int height, const uint256& hash, int64_t time);

    /**
     * Show a notification message.
     */
    void ShowNotification(const QString& title, const QString& message);

    /**
     * Handle incoming transaction.
     */
    void IncomingTransaction(const QString& txid, CAmount amount);

Q_SIGNALS:
    /**
     * Emitted when user requests wallet encryption.
     */
    void encryptWallet();

    /**
     * Emitted when user requests wallet backup.
     */
    void backupWallet();

    /**
     * Emitted when settings change.
     */
    void settingsChanged(const AppSettings& settings);

    /**
     * Emitted when mining status should change.
     */
    void miningToggled(bool enable);

    /**
     * Emitted when user requests mining with specific parameters.
     */
    void miningRequested(bool enable, const QString& address, int threads);

    /**
     * Emitted when privacy mode changes.
     */
    void setPrivacy(bool privacy);

protected:
    void closeEvent(QCloseEvent* event) override;
    void changeEvent(QEvent* event) override;

private Q_SLOTS:
    void GotoOverviewPage();
    void GotoSendCoinsPage();
    void GotoReceivePage();
    void GotoTransactionsPage();
    void GotoMiningPage();

    void ShowAboutDialog();
    void ShowSettingsDialog();
    void ShowDebugWindow();
    void ShowSignMessageDialog();
    void ShowVerifyMessageDialog();
    void ShowPaymentCodeDialog();
    void ShowCreateWalletDialog();
    void ShowOpenURIDialog();

    void OnTrayIconActivated(QSystemTrayIcon::ActivationReason reason);
    void OnSettingsChanged(const AppSettings& settings);
    void OnDisplayUnitChanged(UnitDisplayType unit);
    void OnWalletSelectorChanged(int index);
    void OnPrivacyModeToggled(bool enabled);

    void ToggleMining();
    void ToggleHideWindow();

private:
    void SetupUI();
    void CreateMenuBar();
    void CreateToolBar();
    void CreateStatusBar();
    void CreatePages();
    void CreateTrayIcon();
    void ApplySettings(const AppSettings& settings);
    void UpdateWindowTitle();
    void SaveWindowGeometry();
    void RestoreWindowGeometry();

    // Pages
    QStackedWidget* centralStack_{nullptr};
    OverviewPage* overviewPage_{nullptr};
    SendCoinsPage* sendPage_{nullptr};
    ReceivePage* receivePage_{nullptr};
    MiningPage* miningPage_{nullptr};
    QWidget* transactionsPage_{nullptr};

    // Actions
    QAction* overviewAction_{nullptr};
    QAction* sendAction_{nullptr};
    QAction* receiveAction_{nullptr};
    QAction* miningPageAction_{nullptr};
    QAction* transactionsAction_{nullptr};
    QAction* settingsAction_{nullptr};
    QAction* aboutAction_{nullptr};
    QAction* quitAction_{nullptr};
    QAction* encryptWalletAction_{nullptr};
    QAction* backupWalletAction_{nullptr};
    QAction* changePassphraseAction_{nullptr};
    QAction* debugWindowAction_{nullptr};
    QAction* miningAction_{nullptr};
    QAction* signMessageAction_{nullptr};
    QAction* verifyMessageAction_{nullptr};
    QAction* paymentCodeAction_{nullptr};
    QAction* createWalletAction_{nullptr};
    QAction* openURIAction_{nullptr};
    QAction* usedSendingAddressesAction_{nullptr};
    QAction* usedReceivingAddressesAction_{nullptr};
    QAction* privacyModeAction_{nullptr};

    // Status bar elements
    QLabel* connectionCountLabel_{nullptr};
    QLabel* blocksLabel_{nullptr};
    QProgressBar* syncProgressBar_{nullptr};
    QLabel* miningLabel_{nullptr};

    // System tray
    QSystemTrayIcon* trayIcon_{nullptr};
    QMenu* trayMenu_{nullptr};

    // Multi-wallet support
    WalletController* walletController_{nullptr};
    WalletFrame* walletFrame_{nullptr};
    QComboBox* walletSelector_{nullptr};

    // Models
    AddressTableModel* addressModel_{nullptr};
    TransactionTableModel* txModel_{nullptr};
    WalletModel* walletModel_{nullptr};

    // Node interface
    INodeInterface* nodeInterface_{nullptr};

    // Debug window (lazy created)
    RPCConsole* rpcConsole_{nullptr};

    // State
    AppSettings settings_;
    UnitDisplayType displayUnit_{UnitDisplayType::INT};
    bool isMining_{false};
    CAmount currentBalance_{0};
    bool privacyMode_{false};

    // Signal connections (for cleanup)
    QList<QMetaObject::Connection> nodeConnections_;
};

} // namespace gui

#endif // INTCOIN_QT_INTCOINGUI_H
