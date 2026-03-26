// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_MAINWINDOW_H
#define INTCOIN_QT_MAINWINDOW_H

#include <QMainWindow>

class QLabel;
class QTabWidget;
class QTimer;

namespace node {
class Node;
}

namespace gui {

class DebugWindow;
class WalletWidget;

/**
 * Main application window.
 */
class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(node::Node* node, QWidget* parent = nullptr);
    ~MainWindow() override;

private Q_SLOTS:
    void updateStatus();
    void onGenerateAddress();
    void onRescanBlockchain();
    void onShowDebugWindow();
    void onShowAbout();

private:
    void setupUI();
    void setupMenus();
    void setupStatusBar();

    node::Node* m_node{nullptr};
    QTimer* m_updateTimer{nullptr};

    // UI elements
    QTabWidget* m_tabs{nullptr};
    WalletWidget* m_walletWidget{nullptr};
    DebugWindow* m_debugWindow{nullptr};

    // Status bar
    QLabel* m_syncLabel{nullptr};
    QLabel* m_peersLabel{nullptr};
    QLabel* m_heightLabel{nullptr};
};

} // namespace gui

#endif // INTCOIN_QT_MAINWINDOW_H
