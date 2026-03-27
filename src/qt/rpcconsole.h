// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_RPCCONSOLE_H
#define INTCOIN_QT_RPCCONSOLE_H

#include <QWidget>
#include <QStringList>

class QLineEdit;
class QPushButton;
class QTextEdit;

namespace gui {

class INodeInterface;

/**
 * RPC console widget for executing commands interactively.
 *
 * Features:
 * - Command input with history (up/down arrows)
 * - JSON syntax highlighting in output
 * - Clear and copy buttons
 * - Help command support
 */
class RPCConsole : public QWidget {
    Q_OBJECT

public:
    explicit RPCConsole(INodeInterface* nodeInterface, QWidget* parent = nullptr);
    ~RPCConsole() override = default;

    // Execute a command programmatically
    void executeCommand(const QString& command);

protected:
    bool eventFilter(QObject* obj, QEvent* event) override;

private Q_SLOTS:
    void onExecuteCommand();
    void onClearOutput();
    void onCopyOutput();

private:
    void setupUI();
    QString executeRPCCommand(const QString& command);
    void appendOutput(const QString& text, bool isError = false);
    void appendPrompt();
    QString formatJSON(const QString& json);

    INodeInterface* m_nodeInterface{nullptr};

    // UI elements
    QTextEdit* m_output{nullptr};
    QLineEdit* m_input{nullptr};
    QPushButton* m_clearBtn{nullptr};
    QPushButton* m_copyBtn{nullptr};

    // Command history
    QStringList m_history;
    int m_historyIndex{-1};
    static const int MAX_HISTORY = 100;
};

} // namespace gui

#endif // INTCOIN_QT_RPCCONSOLE_H
