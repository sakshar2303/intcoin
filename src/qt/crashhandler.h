// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_CRASHHANDLER_H
#define INTCOIN_QT_CRASHHANDLER_H

#include <functional>
#include <string>

namespace node {
class Node;
}

namespace gui {

/**
 * Cross-platform crash handler for the Qt wallet.
 *
 * Captures unhandled exceptions and signals, displays a crash report
 * dialog to the user with diagnostic information, and optionally
 * saves crash reports to disk.
 */
class CrashHandler {
public:
    using CrashCallback = std::function<void(const std::string& type, const std::string& details)>;

    /**
     * Install the crash handler. Should be called early in main().
     * @param node Optional node pointer for diagnostic info
     */
    static void Install(node::Node* node = nullptr);

    /**
     * Uninstall the crash handler and restore defaults.
     */
    static void Uninstall();

    /**
     * Check if the crash handler is installed.
     */
    static bool IsInstalled();

    /**
     * Set a callback to be called when a crash occurs.
     * The callback receives the crash type and details.
     */
    static void SetCrashCallback(CrashCallback callback);

    /**
     * Get the path where crash reports are saved.
     */
    static std::string GetCrashReportPath();

    /**
     * Manually trigger crash handling (for testing or known fatal errors).
     * @param type Type of error (e.g., "Exception", "Fatal Error")
     * @param details Error details/message
     */
    static void HandleCrash(const std::string& type, const std::string& details);

    /**
     * Show the crash report dialog to the user.
     * @param type Crash type
     * @param details Crash details
     * @param allowContinue If true, user can attempt to continue
     * @return true if user chose to continue, false otherwise
     */
    static bool ShowCrashDialog(const std::string& type, const std::string& details,
                                 bool allowContinue = false);

private:
    CrashHandler() = delete;

    static void InstallSignalHandlers();
    static void InstallExceptionHandler();
    static void SaveCrashReport(const std::string& type, const std::string& details);
    static std::string GenerateCrashReport(const std::string& type, const std::string& details);
};

/**
 * RAII guard for temporary crash handler installation.
 */
class ScopedCrashHandler {
public:
    explicit ScopedCrashHandler(node::Node* node = nullptr) {
        CrashHandler::Install(node);
    }
    ~ScopedCrashHandler() {
        CrashHandler::Uninstall();
    }

    ScopedCrashHandler(const ScopedCrashHandler&) = delete;
    ScopedCrashHandler& operator=(const ScopedCrashHandler&) = delete;
};

} // namespace gui

#endif // INTCOIN_QT_CRASHHANDLER_H
