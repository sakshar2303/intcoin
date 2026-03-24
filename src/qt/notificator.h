// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_NOTIFICATOR_H
#define INTCOIN_QT_NOTIFICATOR_H

#include <QIcon>
#include <QObject>

QT_BEGIN_NAMESPACE
class QSystemTrayIcon;
QT_END_NAMESPACE

/**
 * Cross-platform desktop notification handler.
 *
 * Provides desktop notifications using the best available method:
 * - System tray icon messages (all platforms)
 * - Native notifications via Qt (Qt 5.9+)
 * - D-Bus notifications (Linux/Freedesktop)
 * - macOS Notification Center
 *
 * Usage:
 *   Notificator notificator("INTcoin", trayIcon);
 *   notificator.notify(Notificator::Information, "Title", "Message");
 */
class Notificator : public QObject
{
    Q_OBJECT

public:
    /**
     * Notification classes.
     */
    enum Class {
        Information,  // Informational message
        Warning,      // Warning message
        Critical      // Critical error
    };

    /**
     * Create notificator.
     *
     * @param programName Application name for notifications
     * @param trayIcon System tray icon (optional, used for fallback)
     * @param parent Parent object
     */
    explicit Notificator(const QString& programName,
                        QSystemTrayIcon* trayIcon = nullptr,
                        QObject* parent = nullptr);
    ~Notificator();

    /**
     * Show a notification.
     *
     * @param cls Notification class (info/warning/critical)
     * @param title Notification title
     * @param text Notification body text
     * @param icon Optional icon
     * @param timeout Timeout in milliseconds (0 = system default)
     */
    void notify(Class cls, const QString& title, const QString& text,
               const QIcon& icon = QIcon(), int timeout = 10000);

    /**
     * Check if notifications are supported.
     */
    bool isSystemTrayAvailable() const;

private:
    /**
     * Notification mode (selected at construction).
     */
    enum Mode {
        None,           // No notification support
        QSystemTray,    // Use QSystemTrayIcon
        Freedesktop,    // Use D-Bus (Linux)
        UserNotificationCenter  // Use macOS Notification Center
    };

    QString m_programName;
    Mode m_mode{None};
    QSystemTrayIcon* m_trayIcon{nullptr};

#ifdef Q_OS_LINUX
    void notifyDBus(Class cls, const QString& title, const QString& text,
                   const QIcon& icon, int timeout);
#endif

#ifdef Q_OS_MACOS
    void notifyMacOS(Class cls, const QString& title, const QString& text);
#endif
};

#endif // INTCOIN_QT_NOTIFICATOR_H
