// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/rpcconsole.h>
#include <qt/guiconstants.h>
#include <qt/guiutil.h>
#include <qt/nodeinterface.h>

#include <rpc/server.h>
#include <util/logging.h>

#include <QApplication>
#include <QClipboard>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollBar>
#include <QTextEdit>
#include <QVBoxLayout>

namespace gui {

RPCConsole::RPCConsole(INodeInterface* nodeInterface, QWidget* parent)
    : QWidget(parent)
    , m_nodeInterface(nodeInterface)
{
    setupUI();
    appendOutput(tr("Welcome to the INTcoin RPC Console.\n"
                    "Type 'help' for a list of commands.\n"
                    "Use up/down arrows to navigate command history.\n"));
    appendPrompt();
}

void RPCConsole::setupUI()
{
    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setSpacing(8);
    mainLayout->setContentsMargins(8, 8, 8, 8);

    // Output area
    m_output = new QTextEdit(this);
    m_output->setReadOnly(true);
    m_output->setFont(GetMonospaceFont());
    m_output->setStyleSheet(
        QString("QTextEdit { background-color: %1; color: %2; border: 1px solid %3; "
                "border-radius: 4px; padding: 8px; }")
        .arg(colors::BG_DARK)
        .arg(colors::TEXT_LIGHT)
        .arg(colors::BORDER_LIGHT));
    mainLayout->addWidget(m_output, 1);

    // Input row
    QHBoxLayout* inputLayout = new QHBoxLayout();

    QLabel* promptLabel = new QLabel(">", this);
    promptLabel->setFont(GetMonospaceFont());
    promptLabel->setStyleSheet(QString("color: %1; font-weight: bold;").arg(colors::PURPLE));
    inputLayout->addWidget(promptLabel);

    m_input = new QLineEdit(this);
    m_input->setFont(GetMonospaceFont());
    m_input->setPlaceholderText(tr("Enter RPC command..."));
    m_input->installEventFilter(this);
    connect(m_input, &QLineEdit::returnPressed, this, &RPCConsole::onExecuteCommand);
    inputLayout->addWidget(m_input, 1);

    mainLayout->addLayout(inputLayout);

    // Button row
    QHBoxLayout* buttonLayout = new QHBoxLayout();
    buttonLayout->addStretch();

    m_clearBtn = new QPushButton(tr("Clear"), this);
    connect(m_clearBtn, &QPushButton::clicked, this, &RPCConsole::onClearOutput);
    buttonLayout->addWidget(m_clearBtn);

    m_copyBtn = new QPushButton(tr("Copy Output"), this);
    connect(m_copyBtn, &QPushButton::clicked, this, &RPCConsole::onCopyOutput);
    buttonLayout->addWidget(m_copyBtn);

    mainLayout->addLayout(buttonLayout);

    setLayout(mainLayout);
}

void RPCConsole::executeCommand(const QString& command)
{
    m_input->setText(command);
    onExecuteCommand();
}

bool RPCConsole::eventFilter(QObject* obj, QEvent* event)
{
    if (obj == m_input && event->type() == QEvent::KeyPress) {
        QKeyEvent* keyEvent = static_cast<QKeyEvent*>(event);

        if (keyEvent->key() == Qt::Key_Up) {
            // Navigate history backwards
            if (!m_history.isEmpty() && m_historyIndex < m_history.size() - 1) {
                m_historyIndex++;
                m_input->setText(m_history[m_history.size() - 1 - m_historyIndex]);
            }
            return true;
        }
        else if (keyEvent->key() == Qt::Key_Down) {
            // Navigate history forwards
            if (m_historyIndex > 0) {
                m_historyIndex--;
                m_input->setText(m_history[m_history.size() - 1 - m_historyIndex]);
            } else if (m_historyIndex == 0) {
                m_historyIndex = -1;
                m_input->clear();
            }
            return true;
        }
    }

    return QWidget::eventFilter(obj, event);
}

void RPCConsole::onExecuteCommand()
{
    QString command = m_input->text().trimmed();
    if (command.isEmpty()) {
        return;
    }

    // Add to history
    m_history.append(command);
    if (m_history.size() > MAX_HISTORY) {
        m_history.removeFirst();
    }
    m_historyIndex = -1;

    // Show command in output
    appendOutput(QString("> %1\n").arg(command));

    LOG_DEBUG(logging::Category::RPC, "Console command: " + command.toStdString());

    // Execute command
    QString result = executeRPCCommand(command);

    // Show result
    if (!result.isEmpty()) {
        appendOutput(result + "\n");
    }

    appendPrompt();

    // Clear input
    m_input->clear();

    // Scroll to bottom
    QScrollBar* scrollBar = m_output->verticalScrollBar();
    scrollBar->setValue(scrollBar->maximum());
}

void RPCConsole::onClearOutput()
{
    m_output->clear();
    appendOutput(tr("Console cleared.\n"));
    appendPrompt();
}

void RPCConsole::onCopyOutput()
{
    QApplication::clipboard()->setText(m_output->toPlainText());
}

QString RPCConsole::executeRPCCommand(const QString& command)
{
    if (!m_nodeInterface) {
        return tr("Error: Node not available");
    }

    // Parse command and arguments
    QStringList parts = command.split(QRegularExpression("\\s+"), Qt::SkipEmptyParts);
    if (parts.isEmpty()) {
        return QString();
    }

    QString method = parts.takeFirst();

    // Handle built-in help
    if (method == "help" && parts.isEmpty()) {
        return tr("Available commands:\n"
                  "  getblockchaininfo    - Get blockchain state\n"
                  "  getblockcount        - Get current block height\n"
                  "  getbestblockhash     - Get best block hash\n"
                  "  getpeerinfo          - Get connected peers\n"
                  "  getmempoolinfo       - Get mempool statistics\n"
                  "  getwalletinfo        - Get wallet information\n"
                  "  getnewaddress [label] - Generate new address\n"
                  "  getbalance           - Get wallet balance\n"
                  "  listunspent          - List unspent outputs\n"
                  "  help [command]       - Get help for a command\n"
                  "\nUse 'help <command>' for details on specific commands.");
    }

    // Build JSON-RPC request
    try {
        // Create a simple RPC request and execute via node
        std::string methodStr = method.toStdString();
        std::vector<std::string> argsStr;
        for (const QString& arg : parts) {
            argsStr.push_back(arg.toStdString());
        }

        // Execute via node interface's RPC method
        std::string result = m_nodeInterface->ExecuteRpc(methodStr, argsStr);

        // Format JSON output
        QString output = QString::fromStdString(result);
        return formatJSON(output);

    } catch (const std::exception& e) {
        LOG_ERROR(logging::Category::RPC, "RPC error: " + std::string(e.what()));
        return QString("<span style='color: %1;'>Error: %2</span>")
            .arg(colors::ERROR_TEXT)
            .arg(QString::fromStdString(e.what()));
    }
}

void RPCConsole::appendOutput(const QString& text, bool isError)
{
    if (isError) {
        m_output->append(QString("<span style='color: %1;'>%2</span>")
            .arg(colors::ERROR_TEXT)
            .arg(text.toHtmlEscaped()));
    } else {
        // Check if it's JSON
        if (text.trimmed().startsWith("{") || text.trimmed().startsWith("[")) {
            m_output->append(formatJSON(text));
        } else {
            m_output->append(text.toHtmlEscaped());
        }
    }
}

void RPCConsole::appendPrompt()
{
    // Don't add a prompt in the output - we have a separate input field
}

QString RPCConsole::formatJSON(const QString& json)
{
    // Simple JSON syntax highlighting
    QString formatted = json;

    // Escape HTML first
    formatted = formatted.toHtmlEscaped();

    // Highlight strings (after escaping)
    formatted.replace(QRegularExpression("&quot;([^&]*)&quot;"),
        QString("<span style='color: %1;'>\"\\1\"</span>").arg(colors::SUCCESS_TEXT));

    // Highlight numbers
    formatted.replace(QRegularExpression(":\\s*(\\d+\\.?\\d*)"),
        QString(": <span style='color: %1;'>\\1</span>").arg(colors::WARNING_TEXT));

    // Highlight booleans and null
    formatted.replace(QRegularExpression(":\\s*(true|false|null)"),
        QString(": <span style='color: %1;'>\\1</span>").arg(colors::INFO_TEXT));

    // Highlight keys
    formatted.replace(QRegularExpression("&quot;(\\w+)&quot;:"),
        QString("<span style='color: %1;'>\"\\1\"</span>:").arg(colors::PURPLE));

    return QString("<pre style='margin: 0;'>%1</pre>").arg(formatted);
}

} // namespace gui
