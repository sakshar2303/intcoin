// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_DEBUGWINDOW_H
#define INTCOIN_QT_DEBUGWINDOW_H

#include <QDialog>
#include <QMutex>

class QLabel;
class QPlainTextEdit;
class QTabWidget;
class QTableWidget;
class QTimer;

namespace node {
class Node;
}

namespace gui {

/**
 * Debug window showing node information, network peers, and log output.
 */
class DebugWindow : public QDialog {
    Q_OBJECT

public:
    explicit DebugWindow(node::Node* node, QWidget* parent = nullptr);
    ~DebugWindow() override;

    // Add log message (thread-safe)
    void appendLog(const QString& message);

    // Static instance for global log access
    static DebugWindow* instance() { return s_instance; }

private Q_SLOTS:
    void updateInfo();
    void updatePeers();
    void clearLog();

private:
    void setupInfoTab();
    void setupNetworkTab();
    void setupPeersTab();
    void setupLogTab();

    node::Node* m_node{nullptr};
    QTimer* m_updateTimer{nullptr};
    QTabWidget* m_tabs{nullptr};

    // Info tab
    QLabel* m_versionLabel{nullptr};
    QLabel* m_networkLabel{nullptr};
    QLabel* m_dataDirLabel{nullptr};
    QLabel* m_heightLabel{nullptr};
    QLabel* m_bestBlockLabel{nullptr};
    QLabel* m_bestBlockTimeLabel{nullptr};
    QLabel* m_syncStateLabel{nullptr};
    QLabel* m_syncProgressLabel{nullptr};
    QLabel* m_headerHeightLabel{nullptr};
    QLabel* m_targetHeightLabel{nullptr};
    QLabel* m_mempoolSizeLabel{nullptr};
    QLabel* m_mempoolBytesLabel{nullptr};

    // Network tab
    QLabel* m_connectionsLabel{nullptr};
    QLabel* m_inboundLabel{nullptr};
    QLabel* m_outboundLabel{nullptr};

    // Peers tab
    QTableWidget* m_peersTable{nullptr};

    // Log tab
    QPlainTextEdit* m_logOutput{nullptr};
    QMutex m_logMutex;

    static DebugWindow* s_instance;
};

} // namespace gui

#endif // INTCOIN_QT_DEBUGWINDOW_H
