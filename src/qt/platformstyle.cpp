// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/platformstyle.h>
#include <qt/guiconstants.h>

#include <QApplication>
#include <QGuiApplication>
#include <QPainter>
#include <QPalette>
#include <QStyle>
#include <QStyleHints>
#include <QSysInfo>
#include <QSystemTrayIcon>

namespace gui {

const PlatformStyle* PlatformStyle::Instance()
{
    static PlatformStyle instance;
    return &instance;
}

PlatformStyle::PlatformStyle()
{
    DetectPlatform();
    DetectSystemTheme();

    // Default accent color (INTcoin cyan)
    accentColor_ = QColor(colors::CYAN);
}

void PlatformStyle::DetectPlatform()
{
#ifdef Q_OS_WIN
    platform_ = Platform::Windows;
#elif defined(Q_OS_MACOS)
    platform_ = Platform::macOS;
#elif defined(Q_OS_LINUX)
    platform_ = Platform::Linux;
#else
    platform_ = Platform::Other;
#endif
}

void PlatformStyle::DetectSystemTheme()
{
    // Try to detect system dark mode
    // Check if QGuiApplication is available (not just QCoreApplication)
    if (!qApp || !qobject_cast<QGuiApplication*>(qApp)) {
        theme_ = Theme::Light;  // Default to light theme
        return;
    }

    const QPalette& palette = QApplication::palette();
    QColor bgColor = palette.color(QPalette::Window);

    // If background is dark, assume dark theme
    if (bgColor.lightness() < 128) {
        theme_ = Theme::Dark;
    } else {
        theme_ = Theme::Light;
    }
}

QString PlatformStyle::GetPlatformName() const
{
    switch (platform_) {
        case Platform::Windows: return "Windows";
        case Platform::macOS: return "macOS";
        case Platform::Linux: return "Linux";
        default: return "Unknown";
    }
}

QIcon PlatformStyle::ApplicationIcon() const
{
    // Return default application icon
    return QIcon(":/icons/intcoin");
}

QIcon PlatformStyle::SingleColorIcon(const QString& filename) const
{
    QIcon icon(filename);
    if (useSingleColorIcons_) {
        return SingleColorIcon(icon, TextColor());
    }
    return icon;
}

QIcon PlatformStyle::SingleColorIcon(const QIcon& icon, const QColor& color) const
{
    QIcon result;

    // Get available sizes
    QList<QSize> sizes = icon.availableSizes();
    if (sizes.isEmpty()) {
        sizes << QSize(16, 16) << QSize(24, 24) << QSize(32, 32);
    }

    for (const QSize& size : sizes) {
        QPixmap pixmap = icon.pixmap(size);
        result.addPixmap(ColorizePixmap(pixmap, color));
    }

    return result;
}

QPixmap PlatformStyle::ColorizePixmap(const QPixmap& pixmap, const QColor& color) const
{
    if (pixmap.isNull()) {
        return pixmap;
    }

    QPixmap result = pixmap;
    QPainter painter(&result);
    painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
    painter.fillRect(result.rect(), color);
    painter.end();

    return result;
}

QColor PlatformStyle::TextColor() const
{
    if (IsDarkTheme()) {
        return QColor("#e2e8f0");  // Light gray for dark theme
    }
    return QColor("#1e293b");  // Dark gray for light theme
}

QColor PlatformStyle::SecondaryTextColor() const
{
    if (IsDarkTheme()) {
        return QColor("#94a3b8");  // Muted gray for dark theme
    }
    return QColor("#64748b");  // Muted gray for light theme
}

QColor PlatformStyle::AccentColor() const
{
    return accentColor_;
}

QColor PlatformStyle::SuccessColor() const
{
    return QColor(colors::SUCCESS);
}

QColor PlatformStyle::WarningColor() const
{
    return QColor(colors::WARNING);
}

QColor PlatformStyle::ErrorColor() const
{
    return QColor(colors::COLOR_ERROR);
}

QColor PlatformStyle::BackgroundColor() const
{
    if (IsDarkTheme()) {
        return QColor(colors::BG_DARK);
    }
    return QColor(colors::BG_LIGHT);
}

QColor PlatformStyle::CardBackgroundColor() const
{
    if (IsDarkTheme()) {
        return QColor(colors::BG_CARD_DARK);
    }
    return QColor(colors::BG_CARD_LIGHT);
}

QColor PlatformStyle::BorderColor() const
{
    if (IsDarkTheme()) {
        return QColor("#374151");
    }
    return QColor("#e2e8f0");
}

bool PlatformStyle::UseSystemTray() const
{
    return QSystemTrayIcon::isSystemTrayAvailable();
}

int PlatformStyle::Margin() const
{
    switch (platform_) {
        case Platform::macOS: return 20;
        case Platform::Windows: return 16;
        default: return 12;
    }
}

int PlatformStyle::Padding() const
{
    switch (platform_) {
        case Platform::macOS: return 12;
        case Platform::Windows: return 10;
        default: return 8;
    }
}

int PlatformStyle::Spacing() const
{
    switch (platform_) {
        case Platform::macOS: return 8;
        case Platform::Windows: return 6;
        default: return 6;
    }
}

int PlatformStyle::ButtonHeight() const
{
    switch (platform_) {
        case Platform::macOS: return 32;
        case Platform::Windows: return 30;
        default: return 28;
    }
}

int PlatformStyle::InputHeight() const
{
    switch (platform_) {
        case Platform::macOS: return 28;
        case Platform::Windows: return 26;
        default: return 26;
    }
}

int PlatformStyle::ToolbarHeight() const
{
    switch (platform_) {
        case Platform::macOS: return 52;
        case Platform::Windows: return 48;
        default: return 44;
    }
}

int PlatformStyle::StatusBarHeight() const
{
    return 24;
}

QString PlatformStyle::GenerateStylesheet() const
{
    QString bg = BackgroundColor().name();
    QString cardBg = CardBackgroundColor().name();
    QString text = TextColor().name();
    QString textSecondary = SecondaryTextColor().name();
    QString accent = AccentColor().name();
    QString border = BorderColor().name();
    QString success = SuccessColor().name();
    QString warning = WarningColor().name();
    QString error = ErrorColor().name();

    // Used for sizing
    (void)warning;  // Reserved for future use
    (void)error;    // Reserved for future use
    int btnHeight = ButtonHeight();
    int inputHeight = InputHeight();

    QString style = QString(R"(
        QMainWindow, QDialog {
            background-color: %1;
            color: %2;
        }

        QWidget {
            color: %2;
        }

        QPushButton {
            background-color: %3;
            color: %2;
            border: 1px solid %4;
            border-radius: 4px;
            padding: 6px 16px;
            min-height: %5px;
        }

        QPushButton:hover {
            background-color: %3;
            border-color: %6;
        }

        QPushButton:pressed {
            background-color: %4;
        }

        QPushButton:disabled {
            color: %7;
            background-color: %4;
        }

        QPushButton#primaryButton {
            background-color: %6;
            color: white;
            border: none;
        }

        QPushButton#primaryButton:hover {
            background-color: %6;
            opacity: 0.9;
        }

        QLineEdit, QTextEdit, QPlainTextEdit, QSpinBox, QDoubleSpinBox {
            background-color: %3;
            color: %2;
            border: 1px solid %4;
            border-radius: 4px;
            padding: 4px 8px;
            min-height: %8px;
        }

        QLineEdit:focus, QTextEdit:focus, QPlainTextEdit:focus {
            border-color: %6;
        }

        QComboBox {
            background-color: %3;
            color: %2;
            border: 1px solid %4;
            border-radius: 4px;
            padding: 4px 8px;
            min-height: %8px;
        }

        QComboBox::drop-down {
            border: none;
            width: 20px;
        }

        QTableView, QTreeView, QListView {
            background-color: %3;
            color: %2;
            border: 1px solid %4;
            border-radius: 4px;
            alternate-background-color: %1;
        }

        QTableView::item:selected, QTreeView::item:selected, QListView::item:selected {
            background-color: %6;
            color: white;
        }

        QHeaderView::section {
            background-color: %1;
            color: %2;
            border: none;
            border-bottom: 1px solid %4;
            padding: 8px;
        }

        QTabWidget::pane {
            border: 1px solid %4;
            border-radius: 4px;
        }

        QTabBar::tab {
            background-color: %1;
            color: %7;
            border: 1px solid %4;
            border-bottom: none;
            padding: 8px 16px;
            margin-right: 2px;
        }

        QTabBar::tab:selected {
            background-color: %3;
            color: %2;
            border-bottom: 2px solid %6;
        }

        QGroupBox {
            border: 1px solid %4;
            border-radius: 4px;
            margin-top: 12px;
            padding-top: 8px;
        }

        QGroupBox::title {
            subcontrol-origin: margin;
            left: 12px;
            padding: 0 4px;
            color: %2;
        }

        QLabel {
            color: %2;
        }

        QLabel#balanceLabel {
            font-size: 24pt;
            font-weight: bold;
        }

        QLabel#titleLabel {
            font-size: 18pt;
            font-weight: bold;
        }

        QLabel#secondaryLabel {
            color: %7;
        }

        QProgressBar {
            border: 1px solid %4;
            border-radius: 4px;
            text-align: center;
            background-color: %3;
        }

        QProgressBar::chunk {
            background-color: %6;
            border-radius: 3px;
        }

        QScrollBar:vertical {
            background-color: %1;
            width: 12px;
            border: none;
        }

        QScrollBar::handle:vertical {
            background-color: %4;
            border-radius: 4px;
            min-height: 20px;
        }

        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical {
            height: 0px;
        }

        QToolTip {
            background-color: %3;
            color: %2;
            border: 1px solid %4;
            border-radius: 4px;
            padding: 4px 8px;
        }

        QMenuBar {
            background-color: %1;
            color: %2;
        }

        QMenuBar::item:selected {
            background-color: %3;
        }

        QMenu {
            background-color: %3;
            color: %2;
            border: 1px solid %4;
        }

        QMenu::item:selected {
            background-color: %6;
            color: white;
        }

        QStatusBar {
            background-color: %1;
            color: %7;
        }
    )")
    .arg(bg)           // %1 - background
    .arg(text)         // %2 - text
    .arg(cardBg)       // %3 - card background
    .arg(border)       // %4 - border
    .arg(btnHeight)    // %5 - button height
    .arg(accent)       // %6 - accent
    .arg(textSecondary)// %7 - secondary text
    .arg(inputHeight); // %8 - input height

    return style;
}

void PlatformStyle::SetTheme(Theme theme)
{
    theme_ = theme;
    if (theme == Theme::System) {
        DetectSystemTheme();
    }
}

} // namespace gui
