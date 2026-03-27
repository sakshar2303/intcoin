// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_DEBUGWINDOW_H
#define INTCOIN_QT_DEBUGWINDOW_H

#include <QDialog>
#include <QMutex>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QTabWidget;
class QTableView;
class QTableWidget;
class QTimer;

namespace gui {

class INodeInterface;
class PeerTableModel;
class RPCConsole;

/**
 * Debug window showing node information, network peers, and log output.
 */
class DebugWindow : public QDialog {
    Q_OBJECT

public:
    explicit DebugWindow(INodeInterface* nodeInterface, QWidget* parent = nullptr);
    ~DebugWindow() override;

    // Add log message (thread-safe)
    void appendLog(const QString& message);

    // Static instance for global log access
    static DebugWindow* instance() { return s_instance; }

private Q_SLOTS:
    void updateInfo();
    void clearLog();
    void onPeerDoubleClicked(const QModelIndex& index);
    void onPeerContextMenu(const QPoint& pos);
    void onShowPeerDetails();
    void onDisconnectPeer();
    void onBanPeer();
    void onShowBanList();
    void onPeerCountChanged(int inbound, int outbound);

    // Log enhancement slots
    void onLogFilterChanged(int index);
    void onLogSearchChanged(const QString& text);
    void onLogExport();
    void updateLogDisplay();

private:
    void setupInfoTab();
    void setupNetworkTab();
    void setupPeersTab();
    void setupLogTab();
    void setupConsoleTab();
    void banSelectedPeer(int banTimeSeconds);

    INodeInterface* m_nodeInterface{nullptr};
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
    QTableView* m_peersTableView{nullptr};
    PeerTableModel* m_peerModel{nullptr};
    QLabel* m_peerCountLabel{nullptr};
    QPushButton* m_banListBtn{nullptr};

    // Log tab
    QPlainTextEdit* m_logOutput{nullptr};
    QComboBox* m_logFilterCombo{nullptr};
    QLineEdit* m_logSearchEdit{nullptr};
    QCheckBox* m_autoScrollCheck{nullptr};
    QLabel* m_logCountLabel{nullptr};
    QStringList m_logBuffer;  // Full log buffer for filtering
    QMutex m_logMutex;

    // Console tab
    RPCConsole* m_rpcConsole{nullptr};

    static DebugWindow* s_instance;
};

} // namespace gui

#endif // INTCOIN_QT_DEBUGWINDOW_H
