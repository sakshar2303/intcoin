// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/notificator.h>

#include <QApplication>
#include <QMetaType>
#include <QSystemTrayIcon>
#include <QVariant>

#ifdef Q_OS_LINUX
#include <QDBusInterface>
#include <QDBusMessage>
#include <QDBusReply>
#endif

#ifdef Q_OS_MACOS
#include <QProcess>
#endif

Notificator::Notificator(const QString& programName,
                        QSystemTrayIcon* trayIcon,
                        QObject* parent)
    : QObject(parent)
    , m_programName(programName)
    , m_trayIcon(trayIcon)
{
    // Determine best notification mode
#ifdef Q_OS_LINUX
    // Try D-Bus first on Linux
    QDBusInterface interface("org.freedesktop.Notifications",
                            "/org/freedesktop/Notifications",
                            "org.freedesktop.Notifications");
    if (interface.isValid()) {
        m_mode = Freedesktop;
    } else
#endif

#ifdef Q_OS_MACOS
    // macOS Notification Center
    m_mode = UserNotificationCenter;
#else
    // Fall back to system tray
    if (m_trayIcon && QSystemTrayIcon::supportsMessages()) {
        m_mode = QSystemTray;
    }
#endif
}

Notificator::~Notificator() = default;

bool Notificator::isSystemTrayAvailable() const
{
    return m_mode != None;
}

void Notificator::notify(Class cls, const QString& title, const QString& text,
                        const QIcon& icon, int timeout)
{
    switch (m_mode) {
    case Freedesktop:
#ifdef Q_OS_LINUX
        notifyDBus(cls, title, text, icon, timeout);
#endif
        break;

    case UserNotificationCenter:
#ifdef Q_OS_MACOS
        notifyMacOS(cls, title, text);
#endif
        break;

    case QSystemTray:
        if (m_trayIcon) {
            QSystemTrayIcon::MessageIcon sysIcon;
            switch (cls) {
            case Information:
                sysIcon = QSystemTrayIcon::Information;
                break;
            case Warning:
                sysIcon = QSystemTrayIcon::Warning;
                break;
            case Critical:
                sysIcon = QSystemTrayIcon::Critical;
                break;
            default:
                sysIcon = QSystemTrayIcon::NoIcon;
            }
            m_trayIcon->showMessage(title, text, sysIcon, timeout);
        }
        break;

    case None:
    default:
        // No notification support available
        break;
    }
}

#ifdef Q_OS_LINUX
void Notificator::notifyDBus(Class cls, const QString& title, const QString& text,
                             const QIcon& icon, int timeout)
{
    Q_UNUSED(icon);

    QDBusInterface interface("org.freedesktop.Notifications",
                            "/org/freedesktop/Notifications",
                            "org.freedesktop.Notifications");

    if (!interface.isValid()) {
        return;
    }

    // Urgency level
    QVariantMap hints;
    switch (cls) {
    case Information:
        hints["urgency"] = QVariant(static_cast<unsigned char>(0));  // Low
        break;
    case Warning:
        hints["urgency"] = QVariant(static_cast<unsigned char>(1));  // Normal
        break;
    case Critical:
        hints["urgency"] = QVariant(static_cast<unsigned char>(2));  // Critical
        break;
    }

    // Call Notify method
    // Notify(app_name, replaces_id, app_icon, summary, body, actions, hints, expire_timeout)
    interface.call(QDBus::NoBlock,
                  "Notify",
                  m_programName,                    // app_name
                  static_cast<unsigned int>(0),     // replaces_id (0 = new notification)
                  QString("intcoin"),               // app_icon
                  title,                            // summary
                  text,                             // body
                  QStringList(),                    // actions
                  hints,                            // hints
                  timeout);                         // expire_timeout (-1 = default)
}
#endif

#ifdef Q_OS_MACOS
void Notificator::notifyMacOS(Class cls, const QString& title, const QString& text)
{
    Q_UNUSED(cls);

    // Use osascript to display notification
    QString script = QString(
        "display notification \"%1\" with title \"%2\""
    ).arg(text.toHtmlEscaped(), title.toHtmlEscaped());

    QProcess::execute("osascript", {"-e", script});
}
#endif
