// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_QTLOGHANDLER_H
#define INTCOIN_QT_QTLOGHANDLER_H

#include <QString>

namespace gui {

/**
 * Install Qt message handler that redirects Qt logging to INTcoin logging framework.
 *
 * Call this early in application startup (before creating QApplication).
 * Qt debug/info/warning/critical/fatal messages will be logged to the
 * WALLET category (since there's no dedicated QT category).
 */
void InstallQtLogHandler();

/**
 * Restore the default Qt message handler.
 *
 * Call this during application shutdown.
 */
void UninstallQtLogHandler();

/**
 * Check if Qt log handler is installed.
 */
bool IsQtLogHandlerInstalled();

} // namespace gui

#endif // INTCOIN_QT_QTLOGHANDLER_H
