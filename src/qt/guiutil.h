// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_GUIUTIL_H
#define INTCOIN_QT_GUIUTIL_H

#include <QString>
#include <QWidget>
#include <QDateTime>
#include <QFont>

#include <cstdint>
#include <string>

class QAbstractItemView;
class QClipboard;
class QLineEdit;
class QTableView;

namespace gui {

/**
 * Date/time formatting utilities.
 */
QString FormatDateTime(const QDateTime& dateTime);
QString FormatDate(const QDateTime& dateTime);
QString FormatTime(const QDateTime& dateTime);
QString FormatDurationStr(int64_t seconds);
QString FormatTimeOffset(int64_t offsetSecs);

/**
 * Convert Unix timestamp to QDateTime.
 */
QDateTime UnixTimestampToDateTime(int64_t timestamp);

/**
 * Format a file size for display.
 */
QString FormatBytes(uint64_t bytes);

/**
 * Format a hash rate for display.
 */
QString FormatHashRate(double hashesPerSecond);

/**
 * Format a percentage.
 */
QString FormatPercentage(double value, int decimals = 1);

/**
 * Format a number with thousands separators.
 */
QString FormatNumber(int64_t value);

/**
 * Clipboard utilities.
 */
void CopyToClipboard(const QString& text, QWidget* parent = nullptr);
QString GetClipboardText();
bool ClipboardHasText();

/**
 * Copy sensitive data to clipboard with auto-clear after timeout.
 *
 * @param text Text to copy
 * @param clearAfterMs Milliseconds before auto-clearing (default 30 seconds)
 * @param parent Optional parent widget for notification
 */
void CopyToClipboardWithAutoClear(const QString& text, int clearAfterMs = 30000, QWidget* parent = nullptr);

/**
 * Clear clipboard if it contains specific text.
 * Used internally by auto-clear timer.
 */
void ClearClipboardIfMatches(const QString& expectedText);

/**
 * Securely clear a QString by overwriting its contents.
 * Note: This is best-effort as Qt/std::string may retain copies internally.
 *
 * @param str String to clear (will be modified to empty)
 */
void SecureClearString(QString& str);

/**
 * Securely clear a std::string by overwriting its contents.
 *
 * @param str String to clear (will be modified to empty)
 */
void SecureClearString(std::string& str);

/**
 * Open a URL in the system default browser.
 */
bool OpenUrl(const QString& url);

/**
 * Open a file in the system file manager.
 */
bool OpenFileInFileManager(const QString& path);

/**
 * Set up a table view with standard formatting.
 */
void SetupTableView(QTableView* view);

/**
 * Make a line edit look like a label (read-only, no border).
 */
void MakeLabelStyle(QLineEdit* lineEdit);

/**
 * Get the fixed-width font for the platform.
 */
QFont GetMonospaceFont();

/**
 * Get the application data directory.
 */
QString GetDataDir();

/**
 * Truncate a string in the middle with ellipsis.
 */
QString TruncateMiddle(const QString& text, int maxLength);

/**
 * Format an INTcoin address for display (show prefix and suffix).
 */
QString FormatAddressDisplay(const QString& address, int prefixLen = 12, int suffixLen = 8);

/**
 * Validate an INTcoin address string.
 */
bool IsValidAddress(const QString& address);

/**
 * Parse an INTcoin address from user input.
 */
QString ParseAddressInput(const QString& input);

/**
 * Show an error message dialog.
 */
void ShowError(QWidget* parent, const QString& title, const QString& message);

/**
 * Show a warning message dialog.
 */
void ShowWarning(QWidget* parent, const QString& title, const QString& message);

/**
 * Show an info message dialog.
 */
void ShowInfo(QWidget* parent, const QString& title, const QString& message);

/**
 * Ask for confirmation.
 */
bool AskConfirmation(QWidget* parent, const QString& title, const QString& message);

/**
 * Get platform-specific path separator.
 */
QString PathSeparator();

/**
 * Combine path components.
 */
QString CombinePaths(const QString& path1, const QString& path2);

} // namespace gui

// Forward declaration for SendCoinsRecipient
struct SendCoinsRecipient;

/**
 * Parse an intcoin: URI to a SendCoinsRecipient.
 * @param uri The URI to parse (e.g., "intcoin:int1q...?amount=1.5&label=Test")
 * @param recipient Output: parsed recipient data
 * @return true if parsing succeeded
 */
bool ParseURIToRecipient(const QString& uri, SendCoinsRecipient& recipient);

#endif // INTCOIN_QT_GUIUTIL_H
