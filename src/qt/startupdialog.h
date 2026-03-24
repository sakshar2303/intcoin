// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_STARTUPDIALOG_H
#define INTCOIN_QT_STARTUPDIALOG_H

#include <qt/embeddednode.h>
#include <qt/nodedetector.h>
#include <qt/nodeinterface.h>

#include <QDialog>

class QComboBox;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QRadioButton;
class QStackedWidget;

namespace gui {

/**
 * Startup dialog for node selection.
 *
 * Shows during startup to let user:
 * - Connect to a detected running node
 * - Enter custom RPC connection details
 * - Start a new embedded full node
 *
 * Also displays initialization progress.
 */
class StartupDialog : public QDialog {
    Q_OBJECT

public:
    /**
     * Result of the dialog.
     */
    enum class Result {
        CANCELLED,
        CONNECT_RPC,
        START_EMBEDDED
    };

    explicit StartupDialog(QWidget* parent = nullptr);
    ~StartupDialog() override;

    /**
     * Set the detected nodes to display.
     */
    void SetDetectedNodes(const std::vector<DetectedNode>& nodes);

    /**
     * Set the target network.
     */
    void SetNetwork(NetworkType network);

    /**
     * Show progress page with message.
     */
    void ShowProgress(double percent, const QString& message);

    /**
     * Show error message.
     */
    void ShowError(const QString& error);

    /**
     * Get the dialog result.
     */
    Result GetResult() const { return m_result; }

    /**
     * Get selected node (if CONNECT_RPC result).
     */
    DetectedNode GetSelectedNode() const;

    /**
     * Get embedded node config (if START_EMBEDDED result).
     */
    EmbeddedNodeConfig GetEmbeddedConfig() const;

Q_SIGNALS:
    /**
     * User requested to connect to a node.
     */
    void connectRequested(const DetectedNode& node);

    /**
     * User requested to start embedded node.
     */
    void embeddedRequested();

    /**
     * User requested to cancel.
     */
    void cancelRequested();

private Q_SLOTS:
    void OnModeChanged();
    void OnConnectClicked();
    void OnStartClicked();
    void OnDetectedNodeChanged(int index);

private:
    void SetupUI();
    void SetupSelectionPage();
    void SetupProgressPage();
    void UpdateConnectButton();

    // Pages
    QStackedWidget* m_stack{nullptr};
    QWidget* m_selectionPage{nullptr};
    QWidget* m_progressPage{nullptr};

    // Selection page controls
    QRadioButton* m_detectRadio{nullptr};
    QRadioButton* m_customRadio{nullptr};
    QRadioButton* m_embeddedRadio{nullptr};

    QComboBox* m_detectedCombo{nullptr};
    QLabel* m_detectedInfoLabel{nullptr};

    QLineEdit* m_hostEdit{nullptr};
    QLineEdit* m_portEdit{nullptr};
    QLineEdit* m_userEdit{nullptr};
    QLineEdit* m_passwordEdit{nullptr};

    QPushButton* m_connectBtn{nullptr};
    QPushButton* m_startBtn{nullptr};
    QPushButton* m_cancelBtn{nullptr};

    // Progress page controls
    QLabel* m_progressLabel{nullptr};
    QProgressBar* m_progressBar{nullptr};
    QLabel* m_progressMessage{nullptr};
    QPushButton* m_progressCancelBtn{nullptr};

    // State
    Result m_result{Result::CANCELLED};
    NetworkType m_network{NetworkType::MAINNET};
    std::vector<DetectedNode> m_detectedNodes;
};

} // namespace gui

#endif // INTCOIN_QT_STARTUPDIALOG_H
