// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_NOTIFICATOR_H
#define INTCOIN_QT_NOTIFICATOR_H

#include <QObject>
#include <QIcon>

class QSystemTrayIcon;

namespace gui {

/**
 * Cross-platform desktop notification system.
 *
 * Uses platform-native notifications where available:
 * - macOS: NSUserNotificationCenter (via Qt)
 * - Windows: System tray balloon notifications
 * - Linux: libnotify or Qt system tray fallback
 */
class Notificator : public QObject {
    Q_OBJECT

public:
    enum class NotificationType {
        Information,
        Warning,
        Critical
    };

    /**
     * Create a notificator instance.
     * @param programName Name shown in notifications
     * @param trayIcon Optional system tray icon for fallback notifications
     * @param parent Parent object
     */
    explicit Notificator(const QString& programName,
                         QSystemTrayIcon* trayIcon = nullptr,
                         QObject* parent = nullptr);
    ~Notificator() override;

    /**
     * Show a notification.
     * @param title Notification title
     * @param text Notification message
     * @param type Type (information, warning, critical)
     * @param millisTimeout Timeout in milliseconds (0 = use default)
     */
    void notify(const QString& title,
                const QString& text,
                NotificationType type = NotificationType::Information,
                int millisTimeout = 0);

    /**
     * Check if notifications are supported on this platform.
     */
    bool isEnabled() const { return m_enabled; }

    /**
     * Enable or disable notifications.
     */
    void setEnabled(bool enabled) { m_enabled = enabled; }

Q_SIGNALS:
    /**
     * Emitted when a notification is clicked.
     */
    void notificationClicked();

private:
    void notifySystemTray(const QString& title,
                          const QString& text,
                          NotificationType type,
                          int millisTimeout);

#ifdef Q_OS_MAC
    void notifyMacOS(const QString& title,
                     const QString& text,
                     NotificationType type);
#endif

    QString m_programName;
    QSystemTrayIcon* m_trayIcon{nullptr};
    bool m_enabled{true};

    enum class Mode {
        None,
        SystemTray,
#ifdef Q_OS_MAC
        UserNotificationCenter,
#endif
    };
    Mode m_mode{Mode::None};
};

} // namespace gui

#endif // INTCOIN_QT_NOTIFICATOR_H
