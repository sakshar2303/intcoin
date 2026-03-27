// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/notificator.h>

#include <util/logging.h>

#include <QApplication>
#include <QSystemTrayIcon>

#ifdef Q_OS_MAC
#include <QProcess>
#endif

namespace gui {

Notificator::Notificator(const QString& programName,
                         QSystemTrayIcon* trayIcon,
                         QObject* parent)
    : QObject(parent)
    , m_programName(programName)
    , m_trayIcon(trayIcon)
{
    // Determine notification mode
#ifdef Q_OS_MAC
    // macOS: Use osascript for native notifications
    m_mode = Mode::UserNotificationCenter;
#else
    // Windows/Linux: Use system tray if available
    if (m_trayIcon && QSystemTrayIcon::supportsMessages()) {
        m_mode = Mode::SystemTray;
    }
#endif

    if (m_trayIcon) {
        connect(m_trayIcon, &QSystemTrayIcon::messageClicked,
                this, &Notificator::notificationClicked);
    }

    LOG_DEBUG(logging::Category::WALLET,
        logging::FormatLogMessage("Notificator initialized: mode=%d", static_cast<int>(m_mode)));
}

Notificator::~Notificator() = default;

void Notificator::notify(const QString& title,
                         const QString& text,
                         NotificationType type,
                         int millisTimeout)
{
    if (!m_enabled) {
        return;
    }

    LOG_DEBUG(logging::Category::WALLET,
        logging::FormatLogMessage("Notification: %s - %s",
            title.toStdString().c_str(), text.toStdString().c_str()));

    switch (m_mode) {
#ifdef Q_OS_MAC
    case Mode::UserNotificationCenter:
        notifyMacOS(title, text, type);
        break;
#endif
    case Mode::SystemTray:
        notifySystemTray(title, text, type, millisTimeout);
        break;
    case Mode::None:
    default:
        // No notification method available
        break;
    }
}

void Notificator::notifySystemTray(const QString& title,
                                   const QString& text,
                                   NotificationType type,
                                   int millisTimeout)
{
    if (!m_trayIcon) {
        return;
    }

    QSystemTrayIcon::MessageIcon icon;
    switch (type) {
    case NotificationType::Information:
        icon = QSystemTrayIcon::Information;
        break;
    case NotificationType::Warning:
        icon = QSystemTrayIcon::Warning;
        break;
    case NotificationType::Critical:
        icon = QSystemTrayIcon::Critical;
        break;
    default:
        icon = QSystemTrayIcon::NoIcon;
        break;
    }

    m_trayIcon->showMessage(title, text, icon, millisTimeout > 0 ? millisTimeout : 10000);
}

#ifdef Q_OS_MAC
void Notificator::notifyMacOS(const QString& title,
                              const QString& text,
                              NotificationType type)
{
    // Use osascript for native macOS notifications
    // This avoids the need for Objective-C++ and provides consistent behavior

    QString soundName;
    switch (type) {
    case NotificationType::Warning:
    case NotificationType::Critical:
        soundName = "Basso";
        break;
    default:
        soundName = "default";
        break;
    }

    // Escape quotes in title and text
    QString escapedTitle = title;
    escapedTitle.replace("\"", "\\\"");
    QString escapedText = text;
    escapedText.replace("\"", "\\\"");

    QString script = QString(
        "display notification \"%1\" with title \"%2\" sound name \"%3\"")
        .arg(escapedText, escapedTitle, soundName);

    QProcess::startDetached("osascript", {"-e", script});
}
#endif

} // namespace gui
