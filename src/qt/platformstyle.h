// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_PLATFORMSTYLE_H
#define INTCOIN_QT_PLATFORMSTYLE_H

#include <QIcon>
#include <QPixmap>
#include <QString>
#include <QColor>

#include <memory>

namespace gui {

/**
 * Platform-specific UI styling.
 *
 * Handles platform differences and provides consistent
 * styling across Windows, macOS, and Linux.
 */
class PlatformStyle {
public:
    /**
     * Get the singleton platform style instance.
     */
    static const PlatformStyle* Instance();

    /**
     * Platform type enumeration.
     */
    enum class Platform {
        Windows,
        macOS,
        Linux,
        Other
    };

    /**
     * Theme type.
     */
    enum class Theme {
        Light,
        Dark,
        System
    };

    /**
     * Get the current platform.
     */
    Platform GetPlatform() const { return platform_; }

    /**
     * Get the current theme.
     */
    Theme GetTheme() const { return theme_; }

    /**
     * Check if using dark theme.
     */
    bool IsDarkTheme() const { return theme_ == Theme::Dark; }

    /**
     * Get platform name.
     */
    QString GetPlatformName() const;

    /**
     * Get the application icon.
     */
    QIcon ApplicationIcon() const;

    /**
     * Get a single-color icon with platform-appropriate coloring.
     *
     * @param filename Base icon filename (without path)
     * @return Styled icon
     */
    QIcon SingleColorIcon(const QString& filename) const;

    /**
     * Get a single-color icon with custom color.
     *
     * @param icon Source icon
     * @param color Target color
     * @return Recolored icon
     */
    QIcon SingleColorIcon(const QIcon& icon, const QColor& color) const;

    /**
     * Get a text color appropriate for the current theme.
     */
    QColor TextColor() const;

    /**
     * Get a secondary text color (for hints, labels).
     */
    QColor SecondaryTextColor() const;

    /**
     * Get the accent color.
     */
    QColor AccentColor() const;

    /**
     * Get the success color (green).
     */
    QColor SuccessColor() const;

    /**
     * Get the warning color (yellow/orange).
     */
    QColor WarningColor() const;

    /**
     * Get the error color (red).
     */
    QColor ErrorColor() const;

    /**
     * Get the background color.
     */
    QColor BackgroundColor() const;

    /**
     * Get the card/panel background color.
     */
    QColor CardBackgroundColor() const;

    /**
     * Get the border color.
     */
    QColor BorderColor() const;

    /**
     * Check if icons should use single-color style.
     */
    bool UseSingleColorIcons() const { return useSingleColorIcons_; }

    /**
     * Check if we should use system tray.
     */
    bool UseSystemTray() const;

    /**
     * Get standard margin size.
     */
    int Margin() const;

    /**
     * Get standard padding size.
     */
    int Padding() const;

    /**
     * Get standard spacing size.
     */
    int Spacing() const;

    /**
     * Get button height.
     */
    int ButtonHeight() const;

    /**
     * Get input field height.
     */
    int InputHeight() const;

    /**
     * Get toolbar height.
     */
    int ToolbarHeight() const;

    /**
     * Get status bar height.
     */
    int StatusBarHeight() const;

    /**
     * Generate a stylesheet for the application.
     */
    QString GenerateStylesheet() const;

    /**
     * Set the theme.
     */
    void SetTheme(Theme theme);

private:
    PlatformStyle();
    ~PlatformStyle() = default;

    void DetectPlatform();
    void DetectSystemTheme();
    QPixmap ColorizePixmap(const QPixmap& pixmap, const QColor& color) const;

    Platform platform_{Platform::Other};
    Theme theme_{Theme::System};
    bool useSingleColorIcons_{true};

    // Cached colors
    mutable QColor accentColor_;
};

} // namespace gui

#endif // INTCOIN_QT_PLATFORMSTYLE_H
