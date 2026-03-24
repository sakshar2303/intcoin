// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/splashscreen.h>
#include <qt/guiconstants.h>
#include <qt/networkstyle.h>

#include <QApplication>
#include <QCloseEvent>
#include <QPainter>
#include <QRadialGradient>
#include <QScreen>

namespace gui {

SplashScreen::SplashScreen(const NetworkStyle* networkStyle)
    : QWidget(nullptr, Qt::SplashScreen | Qt::FramelessWindowHint)
    , m_messageColor(Qt::white)
    , m_messageAlignment(Qt::AlignBottom | Qt::AlignHCenter)
    , m_isTestNet(false)
    , m_shutdownRequested(false)
{
    // Get device pixel ratio for high-DPI support
    m_devicePixelRatio = 1.0;
    if (QScreen* screen = QApplication::primaryScreen()) {
        m_devicePixelRatio = screen->devicePixelRatio();
    }

    // Set up version and copyright text
    m_versionText = QString("Version %1").arg(APP_VERSION());
    m_copyrightText = QString("Copyright (c) 2024-2026 The INTcoin Core developers");

    // Apply network style
    if (networkStyle) {
        m_isTestNet = networkStyle->IsTestNet();
        m_networkText = networkStyle->GetTitleSuffix();

        // Use network-specific icon
        QIcon appIcon = networkStyle->GetAppIcon();
        if (!appIcon.isNull()) {
            m_logoPixmap = appIcon.pixmap(128, 128);
        }
    }

    // Load default logo if not set by network style
    if (m_logoPixmap.isNull()) {
        m_logoPixmap = QPixmap(":/icons/icons/intcoin.png");
        if (!m_logoPixmap.isNull()) {
            m_logoPixmap = m_logoPixmap.scaled(128, 128, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        }
    }

    // Set fixed size
    setFixedSize(480, 320);

    // Center on screen
    if (QScreen* screen = QApplication::primaryScreen()) {
        QRect screenGeometry = screen->availableGeometry();
        move((screenGeometry.width() - width()) / 2,
             (screenGeometry.height() - height()) / 2);
    }

    // Set window properties
    setWindowTitle(QString(APP_NAME) + m_networkText);
    setAttribute(Qt::WA_TranslucentBackground);
}

SplashScreen::~SplashScreen() = default;

void SplashScreen::ShowMessage(const QString& message, int alignment, const QColor& color)
{
    m_currentMessage = message;
    m_messageAlignment = alignment;
    m_messageColor = color;
    update();
}

void SplashScreen::ShowProgress(const QString& title, int progress, bool /*resumePossible*/)
{
    QString message;
    if (progress >= 0 && progress <= 100) {
        message = QString("%1... %2%").arg(title).arg(progress);
    } else {
        message = title + "...";
    }
    ShowMessage(message, Qt::AlignBottom | Qt::AlignHCenter, Qt::white);
}

void SplashScreen::OnInitMessage(const QString& message)
{
    ShowMessage(message, Qt::AlignBottom | Qt::AlignHCenter, Qt::white);
}

void SplashScreen::OnShowProgress(const QString& title, int progress, bool resumePossible)
{
    ShowProgress(title, progress, resumePossible);
}

void SplashScreen::Finish()
{
    hide();
    deleteLater();
}

void SplashScreen::paintEvent(QPaintEvent* /*event*/)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);

    // Draw background with gradient
    QRadialGradient gradient(width() / 2, height() / 2, width() / 1.5);

    if (m_isTestNet) {
        // Testnet: greenish gradient
        gradient.setColorAt(0, QColor(0x1a, 0x2e, 0x1a));
        gradient.setColorAt(1, QColor(0x0f, 0x23, 0x0f));
    } else {
        // Mainnet: INTcoin purple/blue gradient
        gradient.setColorAt(0, QColor(colors::BG_CARD_DARK));
        gradient.setColorAt(1, QColor(colors::BG_DARK));
    }

    // Draw rounded rectangle background
    painter.setBrush(gradient);
    painter.setPen(QPen(QColor(colors::PURPLE), 2));
    painter.drawRoundedRect(rect().adjusted(1, 1, -1, -1), 16, 16);

    // Draw logo
    DrawLogo(painter);

    // Draw text
    DrawText(painter);
}

void SplashScreen::DrawLogo(QPainter& painter)
{
    if (m_logoPixmap.isNull()) {
        // Draw fallback logo (gradient circle with INT text)
        QRect logoRect(width() / 2 - 64, 40, 128, 128);

        QLinearGradient logoGradient(logoRect.topLeft(), logoRect.bottomRight());
        logoGradient.setColorAt(0, QColor(colors::CYAN));
        logoGradient.setColorAt(1, QColor(colors::PURPLE));

        painter.setBrush(logoGradient);
        painter.setPen(Qt::NoPen);
        painter.drawEllipse(logoRect);

        // Draw "INT" text
        painter.setPen(Qt::white);
        QFont font = painter.font();
        font.setPixelSize(48);
        font.setBold(true);
        painter.setFont(font);
        painter.drawText(logoRect, Qt::AlignCenter, "INT");
    } else {
        // Draw loaded logo
        int logoX = (width() - m_logoPixmap.width()) / 2;
        int logoY = 40;
        painter.drawPixmap(logoX, logoY, m_logoPixmap);
    }
}

void SplashScreen::DrawText(QPainter& painter)
{
    QFont font = painter.font();

    // Draw title
    font.setPixelSize(28);
    font.setBold(true);
    painter.setFont(font);
    painter.setPen(Qt::white);

    QString title = QString(APP_NAME) + m_networkText;
    QRect titleRect(0, 175, width(), 40);
    painter.drawText(titleRect, Qt::AlignCenter, title);

    // Draw tagline
    font.setPixelSize(14);
    font.setBold(false);
    painter.setFont(font);
    painter.setPen(QColor(colors::CYAN));

    QRect taglineRect(0, 210, width(), 25);
    painter.drawText(taglineRect, Qt::AlignCenter, "Post-Quantum Cryptocurrency");

    // Draw version
    font.setPixelSize(12);
    painter.setFont(font);
    painter.setPen(QColor(0xa0, 0xa0, 0xa0));

    QRect versionRect(0, 235, width(), 20);
    painter.drawText(versionRect, Qt::AlignCenter, m_versionText);

    // Draw copyright
    font.setPixelSize(10);
    painter.setFont(font);
    painter.setPen(QColor(0x80, 0x80, 0x80));

    QRect copyrightRect(0, 250, width(), 20);
    painter.drawText(copyrightRect, Qt::AlignCenter, m_copyrightText);

    // Draw current message
    if (!m_currentMessage.isEmpty()) {
        font.setPixelSize(11);
        painter.setFont(font);
        painter.setPen(m_messageColor);

        QRect messageRect(20, height() - 35, width() - 40, 25);
        painter.drawText(messageRect, m_messageAlignment, m_currentMessage);
    }

    // Draw testnet warning
    if (m_isTestNet) {
        font.setPixelSize(12);
        font.setBold(true);
        painter.setFont(font);
        painter.setPen(QColor(colors::WARNING));

        QRect warningRect(0, 5, width(), 20);
        painter.drawText(warningRect, Qt::AlignCenter, "TEST NETWORK - NOT FOR REAL TRANSACTIONS");
    }
}

void SplashScreen::closeEvent(QCloseEvent* event)
{
    m_shutdownRequested = true;
    Q_EMIT shutdownRequested();
    event->accept();
}

} // namespace gui
