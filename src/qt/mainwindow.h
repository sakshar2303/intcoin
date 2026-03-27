// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_MAINWINDOW_H
#define INTCOIN_QT_MAINWINDOW_H

#include <QMainWindow>

class QAction;
class QLabel;
class QSystemTrayIcon;
class QTabWidget;
class QTimer;

namespace gui {

class AddressBookPage;
class DebugWindow;
class INodeInterface;
class LightningPage;
class MiningPage;
class EncryptionStatusIndicator;
class HistoryPage;
class NATStatusWidget;
class Notificator;
class SendPage;
class WalletWidget;

/**
 * Main application window.
 *
 * Supports both embedded node mode (LocalNodeInterface) and
 * RPC mode (RemoteNodeInterface) through the INodeInterface abstraction.
 */
class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(INodeInterface* nodeInterface, QWidget* parent = nullptr);
    ~MainWindow() override;

private Q_SLOTS:
    void updateStatus();
    void onGenerateAddress();
    void onRescanBlockchain();
    void onShowDebugWindow();
    void onShowAbout();

    // Encryption slots
    void onEncryptWallet();
    void onChangePassphrase();
    void onLockWallet();
    void onUnlockWallet();
    void onEncryptionStatusClicked();

    // Settings
    void onShowSettings();

    // NAT
    void onNATStatusClicked();

private:
    void setupUI();
    void setupMenus();
    void setupStatusBar();
    void setupTrayIcon();
    void setupNotifications();
    void updateEncryptionUI();

    INodeInterface* m_nodeInterface{nullptr};
    QTimer* m_updateTimer{nullptr};

    // UI elements
    QTabWidget* m_tabs{nullptr};
    WalletWidget* m_walletWidget{nullptr};
    SendPage* m_sendPage{nullptr};
    HistoryPage* m_historyPage{nullptr};
    AddressBookPage* m_addressBookPage{nullptr};
    MiningPage* m_miningPage{nullptr};
    LightningPage* m_lightningPage{nullptr};
    DebugWindow* m_debugWindow{nullptr};

    // Status bar
    QLabel* m_syncLabel{nullptr};
    QLabel* m_peersLabel{nullptr};
    QLabel* m_heightLabel{nullptr};
    EncryptionStatusIndicator* m_encryptionStatus{nullptr};
    NATStatusWidget* m_natStatus{nullptr};

    // Menu actions (for enable/disable based on state)
    QAction* m_encryptWalletAction{nullptr};
    QAction* m_changePassphraseAction{nullptr};
    QAction* m_lockWalletAction{nullptr};
    QAction* m_unlockWalletAction{nullptr};

    // System tray and notifications
    QSystemTrayIcon* m_trayIcon{nullptr};
    Notificator* m_notificator{nullptr};
};

} // namespace gui

#endif // INTCOIN_QT_MAINWINDOW_H
