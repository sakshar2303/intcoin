// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_RPCCONSOLE_H
#define INTCOIN_QT_RPCCONSOLE_H

#include <QWidget>
#include <QDialog>
#include <QCompleter>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QStringListModel;
class QTabWidget;
class QTableView;
class QTextEdit;
class QTimer;

class ClientModel;
class PeerTableModel;
class PeerTableSortProxy;

namespace gui {

class TrafficGraphWidget;

/**
 * Debug console and information dialog.
 * Provides RPC command execution, network stats, peer info, and debug log.
 */
class RPCConsole : public QDialog
{
    Q_OBJECT

public:
    explicit RPCConsole(QWidget* parent = nullptr);
    ~RPCConsole() override;

    //! Show the specified tab (0=Info, 1=Console, 2=Network, 3=Peers, 4=Bans, 5=Debug Log)
    void ShowTab(int index);

    //! Set the debug log file path
    void SetDebugLogPath(const QString& path);

    //! Set node info
    void SetNodeInfo(const QString& name, const QString& version, const QString& network);

    //! Set blockchain info
    void SetBlockchainInfo(int headers, int blocks, double verificationProgress);

    //! Set mempool info
    void SetMempoolInfo(size_t txCount, size_t size);

    //! Set network info
    void SetNetworkInfo(int connections, bool networkActive);

    //! Update traffic stats (bytes)
    void UpdateTraffic(quint64 totalBytesIn, quint64 totalBytesOut);

    //! Add peer to list
    void AddPeer(int id, const QString& address, const QString& subver, int ping, int ban_score);

    //! Remove peer from list
    void RemovePeer(int id);

    //! Clear peer list
    void ClearPeers();

    //! Add command to history
    void AddCommandToHistory(const QString& command);

    //! Set the client model (enables PeerTableModel)
    void SetClientModel(ClientModel* clientModel);

Q_SIGNALS:
    //! RPC command execution requested
    void commandRequested(const QString& command);

    //! Disconnect peer requested
    void disconnectPeerRequested(int peerId);

    //! Ban peer requested
    void banPeerRequested(int peerId);

    //! Stop/start network requested
    void setNetworkActiveRequested(bool active);

    //! Request stats update from parent (blockchain, mempool, network info)
    void statsUpdateRequested();

public Q_SLOTS:
    //! Display RPC response
    void ShowResponse(const QString& response, bool isError = false);

    //! Message for status
    void Message(int category, const QString& message);

protected:
    void keyPressEvent(QKeyEvent* event) override;
    bool eventFilter(QObject* obj, QEvent* event) override;

private Q_SLOTS:
    void OnExecuteCommand();
    void OnClearConsole();
    void OnTabChanged(int index);
    void OnPeerContextMenu(const QPoint& point);
    void OnDisconnectPeer();
    void OnBanPeer();
    void OnRefreshDebugLog();
    void OnOpenDebugLogFile();
    void OnClearDebugLog();

private:
    void SetupUI();
    void SetupInfoTab();
    void SetupConsoleTab();
    void SetupNetworkTab();
    void SetupPeersTab();
    void SetupBansTab();
    void SetupDebugLogTab();
    void SetupAutoComplete();
    QString FormatBytes(quint64 bytes) const;
    void LoadDebugLog(int maxLines = 1000);

    // Tab widget
    QTabWidget* m_tabWidget;

    // Info tab
    QWidget* m_infoTab;
    QLabel* m_clientNameLabel;
    QLabel* m_clientVersionLabel;
    QLabel* m_networkLabel;
    QLabel* m_headersLabel;
    QLabel* m_blocksLabel;
    QLabel* m_progressLabel;
    QLabel* m_mempoolTxLabel;
    QLabel* m_mempoolSizeLabel;
    QLabel* m_connectionsLabel;
    QLabel* m_networkActiveLabel;
    QLabel* m_dataDirLabel;
    QLabel* m_startupTimeLabel;

    // Console tab
    QWidget* m_consoleTab;
    QTextEdit* m_consoleOutput;
    QLineEdit* m_commandInput;
    QPushButton* m_executeButton;
    QPushButton* m_clearButton;
    QCompleter* m_autoCompleter;
    QStringListModel* m_autoCompleteModel;

    // Network tab
    QWidget* m_networkTab;
    TrafficGraphWidget* m_trafficGraph;
    QLabel* m_totalRecvLabel;
    QLabel* m_totalSentLabel;
    QComboBox* m_graphRangeCombo;

    // Peers tab
    QWidget* m_peersTab;
    QTableView* m_peersTable;
    QLabel* m_peerCountLabel;
    ClientModel* m_clientModel{nullptr};
    PeerTableModel* m_peerTableModel{nullptr};
    PeerTableSortProxy* m_peerTableSortProxy{nullptr};

    // Bans tab
    QWidget* m_bansTab;
    QTableView* m_bansTable;

    // Debug log tab
    QWidget* m_debugLogTab;
    QTextEdit* m_debugLogOutput;
    QCheckBox* m_autoScrollCheck;
    QSpinBox* m_maxLinesSpinner;
    QString m_debugLogPath;
    QTimer* m_debugLogTimer;
    qint64 m_lastLogPosition;

    // Command history
    QStringList m_commandHistory;
    int m_historyIndex;

    // Traffic totals
    quint64 m_totalBytesIn;
    quint64 m_totalBytesOut;

    // Timer for stats update
    QTimer* m_statsTimer;
};

} // namespace gui

#endif // INTCOIN_QT_RPCCONSOLE_H
