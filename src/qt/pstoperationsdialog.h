// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_PSTOPERATIONSDIALOG_H
#define INTCOIN_QT_PSTOPERATIONSDIALOG_H

#include <QDialog>

class WalletModel;

QT_BEGIN_NAMESPACE
class QComboBox;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QTabWidget;
class QTextEdit;
QT_END_NAMESPACE

namespace gui {

class INodeInterface;

/**
 * Dialog for PST (Partially Signed Transaction) operations.
 *
 * Provides UI for:
 * - Loading/creating PSTs
 * - Viewing PST details
 * - Signing PSTs
 * - Combining PSTs
 * - Finalizing and broadcasting
 */
class PSTOperationsDialog : public QDialog
{
    Q_OBJECT

public:
    explicit PSTOperationsDialog(QWidget* parent = nullptr);
    ~PSTOperationsDialog();

    /**
     * Set the wallet model for signing operations.
     */
    void setWalletModel(WalletModel* model);

    /**
     * Set the node interface for PST operations.
     */
    void setNodeInterface(INodeInterface* node);

    /**
     * Load a PST from base64 string.
     */
    void loadPST(const QString& pstBase64);

public Q_SLOTS:
    void loadFromClipboard();
    void loadFromFile();
    void signPST();
    void combinePST();
    void finalizePST();
    void extractAndBroadcast();
    void copyToClipboard();
    void saveToFile();
    void clearPST();

Q_SIGNALS:
    /**
     * Emitted when a transaction is successfully broadcast.
     */
    void transactionBroadcast(const QString& txid);

    /**
     * Emitted for status/error messages.
     */
    void message(const QString& title, const QString& message, unsigned int style);

private:
    void createUI();
    void updateDisplay();
    void updateButtons();
    void showError(const QString& message);
    void showSuccess(const QString& message);

    // Current PST state
    QString m_currentPST;
    bool m_isComplete{false};
    bool m_hasWallet{false};

    // UI components
    QTabWidget* m_tabWidget{nullptr};

    // Input tab
    QPlainTextEdit* m_inputEdit{nullptr};
    QPushButton* m_loadClipboardButton{nullptr};
    QPushButton* m_loadFileButton{nullptr};

    // Analysis tab
    QLabel* m_txidLabel{nullptr};
    QLabel* m_statusLabel{nullptr};
    QLabel* m_inputCountLabel{nullptr};
    QLabel* m_outputCountLabel{nullptr};
    QLabel* m_feeLabel{nullptr};
    QLabel* m_signedLabel{nullptr};
    QTextEdit* m_detailsEdit{nullptr};

    // Operations tab
    QPushButton* m_signButton{nullptr};
    QPushButton* m_combineButton{nullptr};
    QPushButton* m_finalizeButton{nullptr};
    QPushButton* m_broadcastButton{nullptr};

    // Output tab
    QPlainTextEdit* m_outputEdit{nullptr};
    QPushButton* m_copyButton{nullptr};
    QPushButton* m_saveButton{nullptr};

    // Models
    WalletModel* m_walletModel{nullptr};
    INodeInterface* m_node{nullptr};
};

} // namespace gui

#endif // INTCOIN_QT_PSTOPERATIONSDIALOG_H
