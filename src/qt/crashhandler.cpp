// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/crashhandler.h>
#include <qt/guiconstants.h>

#include <node/node.h>
#include <util/logging.h>
#include <version.h>

#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QMessageBox>
#include <QPushButton>
#include <QStandardPaths>
#include <QSysInfo>
#include <QTextStream>

#include <atomic>
#include <csignal>
#include <cstdlib>
#include <exception>
#include <fstream>

#ifdef Q_OS_UNIX
#include <execinfo.h>
#include <unistd.h>
#endif

namespace gui {

namespace {

// Global state
std::atomic<bool> g_installed{false};
std::atomic<bool> g_handling{false};
node::Node* g_node{nullptr};
CrashHandler::CrashCallback g_callback;

// Previous signal handlers
#ifdef Q_OS_UNIX
struct sigaction g_prevSigsegv;
struct sigaction g_prevSigabrt;
struct sigaction g_prevSigfpe;
struct sigaction g_prevSigill;
struct sigaction g_prevSigbus;
#endif

std::terminate_handler g_prevTerminate{nullptr};

/**
 * Get a backtrace as a string (Unix only).
 */
std::string GetBacktrace()
{
#ifdef Q_OS_UNIX
    void* buffer[64];
    int nptrs = backtrace(buffer, 64);
    char** strings = backtrace_symbols(buffer, nptrs);

    std::string result;
    if (strings) {
        for (int i = 0; i < nptrs; ++i) {
            result += strings[i];
            result += "\n";
        }
        free(strings);
    }
    return result;
#else
    return "[Backtrace not available on this platform]";
#endif
}

/**
 * Signal name to string.
 */
const char* SignalName(int sig)
{
    switch (sig) {
        case SIGSEGV: return "SIGSEGV (Segmentation Fault)";
        case SIGABRT: return "SIGABRT (Abort)";
        case SIGFPE: return "SIGFPE (Floating Point Exception)";
        case SIGILL: return "SIGILL (Illegal Instruction)";
#ifdef SIGBUS
        case SIGBUS: return "SIGBUS (Bus Error)";
#endif
        default: return "Unknown Signal";
    }
}

/**
 * Signal handler.
 */
void SignalHandler(int sig)
{
    // Prevent recursive handling
    if (g_handling.exchange(true)) {
        _exit(128 + sig);
    }

    std::string type = SignalName(sig);
    std::string details = "Signal received: " + std::string(SignalName(sig)) + "\n\n";
    details += "Backtrace:\n" + GetBacktrace();

    CrashHandler::HandleCrash(type, details);

    // Restore default handler and re-raise
    signal(sig, SIG_DFL);
    raise(sig);
}

/**
 * Terminate handler for uncaught exceptions.
 */
void TerminateHandler()
{
    // Prevent recursive handling
    if (g_handling.exchange(true)) {
        std::abort();
    }

    std::string type = "Uncaught Exception";
    std::string details;

    // Try to get exception info
    std::exception_ptr eptr = std::current_exception();
    if (eptr) {
        try {
            std::rethrow_exception(eptr);
        } catch (const std::exception& e) {
            details = "Exception: " + std::string(e.what()) + "\n\n";
        } catch (...) {
            details = "Unknown exception type\n\n";
        }
    } else {
        details = "std::terminate called without active exception\n\n";
    }

    details += "Backtrace:\n" + GetBacktrace();

    CrashHandler::HandleCrash(type, details);

    // Call previous terminate handler or abort
    if (g_prevTerminate) {
        g_prevTerminate();
    } else {
        std::abort();
    }
}

} // anonymous namespace

void CrashHandler::Install(node::Node* node)
{
    if (g_installed.exchange(true)) {
        return;  // Already installed
    }

    g_node = node;

    InstallSignalHandlers();
    InstallExceptionHandler();

    LOG_DEBUG(logging::Category::WALLET, "Crash handler installed");
}

void CrashHandler::Uninstall()
{
    if (!g_installed.exchange(false)) {
        return;  // Not installed
    }

    // Restore signal handlers
#ifdef Q_OS_UNIX
    sigaction(SIGSEGV, &g_prevSigsegv, nullptr);
    sigaction(SIGABRT, &g_prevSigabrt, nullptr);
    sigaction(SIGFPE, &g_prevSigfpe, nullptr);
    sigaction(SIGILL, &g_prevSigill, nullptr);
    sigaction(SIGBUS, &g_prevSigbus, nullptr);
#endif

    // Restore terminate handler
    std::set_terminate(g_prevTerminate);
    g_prevTerminate = nullptr;

    g_node = nullptr;
    g_callback = nullptr;

    LOG_DEBUG(logging::Category::WALLET, "Crash handler uninstalled");
}

bool CrashHandler::IsInstalled()
{
    return g_installed.load();
}

void CrashHandler::SetCrashCallback(CrashCallback callback)
{
    g_callback = std::move(callback);
}

std::string CrashHandler::GetCrashReportPath()
{
    QString dataPath = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir dir(dataPath);
    if (!dir.exists("crash_reports")) {
        dir.mkpath("crash_reports");
    }
    return (dataPath + "/crash_reports").toStdString();
}

void CrashHandler::HandleCrash(const std::string& type, const std::string& details)
{
    LOG_ERROR(logging::Category::WALLET,
        logging::FormatLogMessage("CRASH: %s - %s", type.c_str(), details.substr(0, 200).c_str()));

    // Save crash report to disk
    SaveCrashReport(type, details);

    // Call user callback if set
    if (g_callback) {
        g_callback(type, details);
    }

    // Show dialog if we have a QApplication
    if (QApplication::instance()) {
        ShowCrashDialog(type, details, false);
    }
}

bool CrashHandler::ShowCrashDialog(const std::string& type, const std::string& details,
                                    bool allowContinue)
{
    QMessageBox msgBox;
    msgBox.setIcon(QMessageBox::Critical);
    msgBox.setWindowTitle(QObject::tr("INTcoin - Unexpected Error"));
    msgBox.setText(QObject::tr("An unexpected error has occurred: %1")
        .arg(QString::fromStdString(type)));

    QString informativeText = QObject::tr(
        "The application encountered a problem and needs to close.\n\n"
        "A crash report has been saved to:\n%1\n\n"
        "Please consider reporting this issue at:\n"
        "https://github.com/INT-devs/intcoin/issues")
        .arg(QString::fromStdString(GetCrashReportPath()));
    msgBox.setInformativeText(informativeText);

    msgBox.setDetailedText(QString::fromStdString(details));

    if (allowContinue) {
        msgBox.addButton(QObject::tr("Try to Continue"), QMessageBox::AcceptRole);
        QPushButton* exitBtn = msgBox.addButton(QObject::tr("Exit"), QMessageBox::RejectRole);
        msgBox.setDefaultButton(exitBtn);
    } else {
        msgBox.addButton(QObject::tr("Exit"), QMessageBox::AcceptRole);
    }

    int result = msgBox.exec();
    return allowContinue && (result == QMessageBox::AcceptRole);
}

void CrashHandler::InstallSignalHandlers()
{
#ifdef Q_OS_UNIX
    struct sigaction sa;
    sa.sa_handler = SignalHandler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESETHAND;  // Reset to default after first signal

    sigaction(SIGSEGV, &sa, &g_prevSigsegv);
    sigaction(SIGABRT, &sa, &g_prevSigabrt);
    sigaction(SIGFPE, &sa, &g_prevSigfpe);
    sigaction(SIGILL, &sa, &g_prevSigill);
    sigaction(SIGBUS, &sa, &g_prevSigbus);
#else
    // Windows: Use SetUnhandledExceptionFilter
    // For simplicity, we only handle std::terminate here
#endif
}

void CrashHandler::InstallExceptionHandler()
{
    g_prevTerminate = std::set_terminate(TerminateHandler);
}

void CrashHandler::SaveCrashReport(const std::string& type, const std::string& details)
{
    try {
        QString report = QString::fromStdString(GenerateCrashReport(type, details));

        QString timestamp = QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss");
        QString filename = QString("crash-%1.txt").arg(timestamp);
        QString path = QString::fromStdString(GetCrashReportPath()) + "/" + filename;

        QFile file(path);
        if (file.open(QIODevice::WriteOnly | QIODevice::Text)) {
            QTextStream out(&file);
            out << report;
            file.close();
        }
    } catch (...) {
        // Ignore errors during crash report saving
    }
}

std::string CrashHandler::GenerateCrashReport(const std::string& type, const std::string& details)
{
    QString report;
    QString timestamp = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);

    report += "=== INTcoin Crash Report ===\n";
    report += QString("Generated: %1\n").arg(timestamp);
    report += "\n";

    // Crash info
    report += "[Crash]\n";
    report += QString("Type: %1\n").arg(QString::fromStdString(type));
    report += "\n";

    // System info
    report += "[System]\n";
    report += QString("OS: %1 %2\n").arg(QSysInfo::productType()).arg(QSysInfo::productVersion());
    report += QString("Kernel: %1\n").arg(QSysInfo::kernelVersion());
    report += QString("Architecture: %1\n").arg(QSysInfo::currentCpuArchitecture());
    report += QString("Qt Version: %1\n").arg(qVersion());
    report += QString("Application: %1 %2\n").arg(gui::APP_NAME).arg(QString::fromStdString(version::GetVersionString()));
    report += "\n";

    // Node info if available
    if (g_node) {
        try {
            auto stats = g_node->GetStats();
            auto config = g_node->GetConfig();

            report += "[Node]\n";

            QString networkStr;
            switch (config.network) {
                case net::ChainType::MAINNET: networkStr = "mainnet"; break;
                case net::ChainType::TESTNET: networkStr = "testnet"; break;
                case net::ChainType::SIGNET: networkStr = "signet"; break;
                case net::ChainType::REGTEST: networkStr = "regtest"; break;
            }
            report += QString("Network: %1\n").arg(networkStr);
            report += QString("Chain Height: %1\n").arg(stats.chainHeight);
            report += QString("Connections: %1\n").arg(stats.connectionCount);
            report += QString("Syncing: %1\n").arg(stats.isSyncing ? "Yes" : "No");
            report += "\n";
        } catch (...) {
            report += "[Node]\nUnable to retrieve node info\n\n";
        }
    }

    // Details
    report += "[Details]\n";
    report += QString::fromStdString(details);
    report += "\n";

    return report.toStdString();
}

} // namespace gui
