// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/qtloghandler.h>

#include <util/logging.h>

#include <QCoreApplication>
#include <QDateTime>
#include <QString>

#include <atomic>

namespace gui {

namespace {

// Flag to track if handler is installed
std::atomic<bool> g_handlerInstalled{false};

// Previous handler to restore on uninstall
QtMessageHandler g_previousHandler{nullptr};

/**
 * Qt message handler that integrates with INTcoin logging.
 */
void QtMessageHandler(QtMsgType type, const QMessageLogContext& context, const QString& msg)
{
    // Determine log level based on Qt message type
    std::string levelStr;
    switch (type) {
    case QtDebugMsg:
        levelStr = "DEBUG";
        break;
    case QtInfoMsg:
        levelStr = "INFO";
        break;
    case QtWarningMsg:
        levelStr = "WARNING";
        break;
    case QtCriticalMsg:
        levelStr = "ERROR";
        break;
    case QtFatalMsg:
        levelStr = "FATAL";
        break;
    }

    // Build source location string
    std::string source;
    if (context.file && context.line > 0) {
        source = logging::FormatLogMessage("%s:%d", context.file, context.line);
    } else if (context.category) {
        source = context.category;
    } else {
        source = "Qt";
    }

    // Format the message with Qt source info
    std::string formattedMsg = logging::FormatLogMessage("[Qt:%s] %s",
        levelStr.c_str(), msg.toStdString().c_str());

    // Route through INTcoin logging system
    // Using WALLET category since there's no dedicated QT category
    switch (type) {
    case QtDebugMsg:
        LOG_DEBUG(logging::Category::WALLET, formattedMsg);
        break;
    case QtInfoMsg:
        LOG_INFO(logging::Category::WALLET, formattedMsg);
        break;
    case QtWarningMsg:
        LOG_WARNING(logging::Category::WALLET, formattedMsg);
        break;
    case QtCriticalMsg:
    case QtFatalMsg:
        LOG_ERROR(logging::Category::WALLET, formattedMsg);
        break;
    }

    // For fatal messages, we should also call the previous handler
    // to ensure proper Qt behavior (abort, etc.)
    if (type == QtFatalMsg && g_previousHandler) {
        g_previousHandler(type, context, msg);
    }
}

} // anonymous namespace

void InstallQtLogHandler()
{
    if (g_handlerInstalled.exchange(true)) {
        // Already installed
        return;
    }

    // Save previous handler and install ours
    g_previousHandler = qInstallMessageHandler(QtMessageHandler);

    LOG_DEBUG(logging::Category::WALLET, "Qt message handler installed");
}

void UninstallQtLogHandler()
{
    if (!g_handlerInstalled.exchange(false)) {
        // Not installed
        return;
    }

    // Restore previous handler
    qInstallMessageHandler(g_previousHandler);
    g_previousHandler = nullptr;

    LOG_DEBUG(logging::Category::WALLET, "Qt message handler uninstalled");
}

bool IsQtLogHandlerInstalled()
{
    return g_handlerInstalled.load();
}

} // namespace gui
