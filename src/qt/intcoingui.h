// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_INTCOINGUI_H
#define INTCOIN_QT_INTCOINGUI_H

#include <qt/settingsdialog.h>
#include <qt/unitdisplaytype.h>

#include <consensus/amount.h>
#include <primitives/uint256.h>

#include <QMainWindow>
#include <QSystemTrayIcon>

class QAction;
class QLabel;
class QMenu;
class QProgressBar;
class QStackedWidget;
class QTimer;

namespace gui {

class AddressTableModel;
class INodeInterface;
class MiningPage;
class OverviewPage;
class ReceivePage;
class RPCConsole;
class SendCoinsPage;
class TransactionTableModel;

} // namespace gui

class WalletModel;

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

    void OnTrayIconActivated(QSystemTrayIcon::ActivationReason reason);
    void OnSettingsChanged(const AppSettings& settings);
    void OnDisplayUnitChanged(UnitDisplayType unit);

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
    QAction* debugWindowAction_{nullptr};
    QAction* miningAction_{nullptr};
    QAction* signMessageAction_{nullptr};
    QAction* verifyMessageAction_{nullptr};
    QAction* paymentCodeAction_{nullptr};

    // Status bar elements
    QLabel* connectionCountLabel_{nullptr};
    QLabel* blocksLabel_{nullptr};
    QProgressBar* syncProgressBar_{nullptr};
    QLabel* miningLabel_{nullptr};

    // System tray
    QSystemTrayIcon* trayIcon_{nullptr};
    QMenu* trayMenu_{nullptr};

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
};

} // namespace gui

#endif // INTCOIN_QT_INTCOINGUI_H
