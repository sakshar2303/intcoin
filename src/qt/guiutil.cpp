// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/guiutil.h>
#include <qt/models/sendcoinsrecipient.h>
#include <qt/intcoinamount.h>

#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFontDatabase>
#include <QHeaderView>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QStandardPaths>
#include <QTableView>
#include <QTimer>
#include <QTimeZone>
#include <QUrl>

#include <memory>

namespace gui {

QString FormatDateTime(const QDateTime& dateTime)
{
    return QLocale::system().toString(dateTime, QLocale::ShortFormat);
}

QString FormatDate(const QDateTime& dateTime)
{
    return dateTime.toString("yyyy-MM-dd");
}

QString FormatTime(const QDateTime& dateTime)
{
    return dateTime.toString("HH:mm:ss");
}

QString FormatDurationStr(int64_t seconds)
{
    if (seconds < 0) {
        return QString("-") + FormatDurationStr(-seconds);
    }

    int64_t days = seconds / 86400;
    seconds %= 86400;
    int64_t hours = seconds / 3600;
    seconds %= 3600;
    int64_t minutes = seconds / 60;
    seconds %= 60;

    QString result;
    if (days > 0) {
        result += QString::number(days) + "d ";
    }
    if (hours > 0 || days > 0) {
        result += QString::number(hours) + "h ";
    }
    if (minutes > 0 || hours > 0 || days > 0) {
        result += QString::number(minutes) + "m ";
    }
    result += QString::number(seconds) + "s";

    return result.trimmed();
}

QString FormatTimeOffset(int64_t offsetSecs)
{
    if (offsetSecs == 0) {
        return QObject::tr("now");
    }

    bool past = offsetSecs < 0;
    int64_t absOffset = past ? -offsetSecs : offsetSecs;

    QString duration = FormatDurationStr(absOffset);
    if (past) {
        return duration + QObject::tr(" ago");
    } else {
        return QObject::tr("in ") + duration;
    }
}

QDateTime UnixTimestampToDateTime(int64_t timestamp)
{
    return QDateTime::fromSecsSinceEpoch(timestamp, QTimeZone::utc());
}

QString FormatBytes(uint64_t bytes)
{
    static const char* units[] = {"B", "KB", "MB", "GB", "TB", "PB"};
    int unitIndex = 0;
    double value = static_cast<double>(bytes);

    while (value >= 1024.0 && unitIndex < 5) {
        value /= 1024.0;
        ++unitIndex;
    }

    if (unitIndex == 0) {
        return QString::number(static_cast<int>(value)) + " " + units[unitIndex];
    }
    return QString::number(value, 'f', 2) + " " + units[unitIndex];
}

QString FormatHashRate(double hashesPerSecond)
{
    static const char* units[] = {"H/s", "KH/s", "MH/s", "GH/s", "TH/s", "PH/s"};
    int unitIndex = 0;

    while (hashesPerSecond >= 1000.0 && unitIndex < 5) {
        hashesPerSecond /= 1000.0;
        ++unitIndex;
    }

    return QString::number(hashesPerSecond, 'f', 2) + " " + units[unitIndex];
}

QString FormatPercentage(double value, int decimals)
{
    return QString::number(value, 'f', decimals) + "%";
}

QString FormatNumber(int64_t value)
{
    return QLocale::system().toString(static_cast<qlonglong>(value));
}

void CopyToClipboard(const QString& text, QWidget* /*parent*/)
{
    QClipboard* clipboard = QApplication::clipboard();
    if (clipboard) {
        clipboard->setText(text, QClipboard::Clipboard);
        // Also set selection on X11
        if (clipboard->supportsSelection()) {
            clipboard->setText(text, QClipboard::Selection);
        }
    }
}

QString GetClipboardText()
{
    QClipboard* clipboard = QApplication::clipboard();
    if (clipboard) {
        return clipboard->text(QClipboard::Clipboard);
    }
    return QString();
}

bool ClipboardHasText()
{
    QClipboard* clipboard = QApplication::clipboard();
    if (clipboard) {
        return !clipboard->text(QClipboard::Clipboard).isEmpty();
    }
    return false;
}

void CopyToClipboardWithAutoClear(const QString& text, int clearAfterMs, QWidget* /*parent*/)
{
    // Copy to clipboard
    CopyToClipboard(text);

    // Schedule clipboard clear if it still contains our text
    // Use shared_ptr to prevent leak if app quits before timer fires
    auto textCopy = std::make_shared<QString>(text);
    QTimer::singleShot(clearAfterMs, [textCopy]() {
        // Check if application is still running before accessing clipboard
        if (QCoreApplication::instance()) {
            ClearClipboardIfMatches(*textCopy);
        }
    });
}

void ClearClipboardIfMatches(const QString& expectedText)
{
    QClipboard* clipboard = QApplication::clipboard();
    if (!clipboard) return;

    // Only clear if clipboard still contains the expected text
    // This prevents accidentally clearing user's other clipboard content
    if (clipboard->text(QClipboard::Clipboard) == expectedText) {
        clipboard->clear(QClipboard::Clipboard);
    }
    if (clipboard->supportsSelection() &&
        clipboard->text(QClipboard::Selection) == expectedText) {
        clipboard->clear(QClipboard::Selection);
    }
}

void SecureClearString(QString& str)
{
    if (str.isEmpty()) return;

    // Overwrite with patterns before clearing
    // Note: Qt's copy-on-write may defeat this for shared strings
    int len = str.length();

    // Overwrite with 0xFF pattern
    str.fill(QChar(0xFFFF), len);

    // Overwrite with 0x00 pattern
    str.fill(QChar(0), len);

    // Clear the string
    str.clear();
    str.squeeze();  // Release extra capacity
}

void SecureClearString(std::string& str)
{
    if (str.empty()) return;

    // Use volatile to prevent compiler optimization
    volatile char* p = const_cast<volatile char*>(str.data());
    size_t len = str.size();

    // Overwrite with patterns
    for (size_t i = 0; i < len; ++i) {
        p[i] = static_cast<char>(0xFF);
    }
    for (size_t i = 0; i < len; ++i) {
        p[i] = static_cast<char>(0x00);
    }

    str.clear();
    str.shrink_to_fit();
}

bool OpenUrl(const QString& url)
{
    return QDesktopServices::openUrl(QUrl(url));
}

bool OpenFileInFileManager(const QString& path)
{
    QFileInfo fileInfo(path);
    if (fileInfo.isDir()) {
        return QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    } else {
        return QDesktopServices::openUrl(QUrl::fromLocalFile(fileInfo.absolutePath()));
    }
}

void SetupTableView(QTableView* view)
{
    if (!view) return;

    view->setAlternatingRowColors(true);
    view->setSelectionBehavior(QAbstractItemView::SelectRows);
    view->setSelectionMode(QAbstractItemView::SingleSelection);
    view->setSortingEnabled(true);
    view->setShowGrid(false);
    view->verticalHeader()->hide();
    view->setWordWrap(false);

    // Set column resize mode
    QHeaderView* header = view->horizontalHeader();
    if (header) {
        header->setStretchLastSection(true);
        header->setSectionResizeMode(QHeaderView::Interactive);
    }
}

void MakeLabelStyle(QLineEdit* lineEdit)
{
    if (!lineEdit) return;

    lineEdit->setReadOnly(true);
    lineEdit->setFrame(false);
    lineEdit->setStyleSheet("QLineEdit { background: transparent; border: none; }");
}

QFont GetMonospaceFont()
{
    QFont font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    font.setPointSize(10);
    return font;
}

QString GetDataDir()
{
    QString dataDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (dataDir.isEmpty()) {
        dataDir = QDir::homePath() + "/.intcoin";
    }
    return dataDir;
}

QString TruncateMiddle(const QString& text, int maxLength)
{
    if (text.length() <= maxLength) {
        return text;
    }

    int halfLen = (maxLength - 3) / 2;
    return text.left(halfLen) + "..." + text.right(halfLen);
}

QString FormatAddressDisplay(const QString& address, int prefixLen, int suffixLen)
{
    if (address.length() <= prefixLen + suffixLen + 3) {
        return address;
    }
    return address.left(prefixLen) + "..." + address.right(suffixLen);
}

bool IsValidAddress(const QString& address)
{
    // Basic validation for INTcoin bech32m addresses
    // Format: int1q... (mainnet) or tint1q... (testnet)
    QString trimmed = address.trimmed().toLower();

    if (trimmed.startsWith("int1q") && trimmed.length() >= 50) {
        return true;
    }
    if (trimmed.startsWith("tint1q") && trimmed.length() >= 51) {
        return true;
    }

    return false;
}

QString ParseAddressInput(const QString& input)
{
    QString result = input.trimmed();

    // Remove common prefixes that users might paste
    if (result.startsWith("intcoin:", Qt::CaseInsensitive)) {
        result = result.mid(8);
    }

    // Remove query parameters (e.g., ?amount=1.0)
    int queryPos = result.indexOf('?');
    if (queryPos != -1) {
        result = result.left(queryPos);
    }

    return result.trimmed();
}

void ShowError(QWidget* parent, const QString& title, const QString& message)
{
    QMessageBox::critical(parent, title, message);
}

void ShowWarning(QWidget* parent, const QString& title, const QString& message)
{
    QMessageBox::warning(parent, title, message);
}

void ShowInfo(QWidget* parent, const QString& title, const QString& message)
{
    QMessageBox::information(parent, title, message);
}

bool AskConfirmation(QWidget* parent, const QString& title, const QString& message)
{
    QMessageBox::StandardButton result = QMessageBox::question(
        parent, title, message,
        QMessageBox::Yes | QMessageBox::No,
        QMessageBox::No
    );
    return result == QMessageBox::Yes;
}

QString PathSeparator()
{
    return QDir::separator();
}

QString CombinePaths(const QString& path1, const QString& path2)
{
    return QDir::cleanPath(path1 + QDir::separator() + path2);
}

} // namespace gui

bool ParseURIToRecipient(const QString& uri, SendCoinsRecipient& recipient)
{
    recipient.clear();

    QString scheme = "intcoin:";
    QString uriLower = uri.trimmed();

    // Check scheme
    if (!uriLower.startsWith(scheme, Qt::CaseInsensitive)) {
        return false;
    }

    // Remove scheme
    QString remainder = uri.mid(scheme.length());

    // Split address and query
    int queryStart = remainder.indexOf('?');
    if (queryStart == -1) {
        // No query parameters, just address
        recipient.address = remainder.trimmed();
        return gui::IsValidAddress(recipient.address);
    }

    recipient.address = remainder.left(queryStart).trimmed();
    QString query = remainder.mid(queryStart + 1);

    // Parse query parameters
    QStringList params = query.split('&', Qt::SkipEmptyParts);
    for (const QString& param : params) {
        int eqPos = param.indexOf('=');
        if (eqPos == -1) continue;

        QString key = param.left(eqPos).toLower();
        QString value = QUrl::fromPercentEncoding(param.mid(eqPos + 1).toUtf8());

        if (key == "amount") {
            auto amount = gui::INTcoinAmount::Parse(value);
            if (amount.has_value()) {
                recipient.amount = amount.value();
            }
        } else if (key == "label") {
            recipient.label = value;
        } else if (key == "message") {
            recipient.message = value;
        }
    }

    return gui::IsValidAddress(recipient.address);
}
