// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_SPLASHSCREEN_H
#define INTCOIN_QT_SPLASHSCREEN_H

#include <QWidget>

#include <functional>
#include <memory>

class QCloseEvent;

namespace gui {

class NetworkStyle;

/**
 * Splash screen shown during application initialization.
 * Displays progress messages and copyright information.
 */
class SplashScreen : public QWidget
{
    Q_OBJECT

public:
    explicit SplashScreen(const NetworkStyle* networkStyle = nullptr);
    ~SplashScreen() override;

    //! Show a status message
    void ShowMessage(const QString& message, int alignment = Qt::AlignLeft,
                     const QColor& color = Qt::black);

    //! Show initialization progress (0-100)
    void ShowProgress(const QString& title, int progress, bool resumePossible);

    //! Check if the user requested shutdown
    bool IsShutdownRequested() const { return m_shutdownRequested; }

public Q_SLOTS:
    //! Hide the splash screen and delete it
    void Finish();

    //! Slot for init message signal
    void OnInitMessage(const QString& message);

    //! Slot for progress signal
    void OnShowProgress(const QString& title, int progress, bool resumePossible);

Q_SIGNALS:
    //! Signal emitted when user closes splash during startup
    void shutdownRequested();

protected:
    void paintEvent(QPaintEvent* event) override;
    void closeEvent(QCloseEvent* event) override;

private:
    void DrawLogo(QPainter& painter);
    void DrawText(QPainter& painter);

    QString m_currentMessage;
    QColor m_messageColor;
    int m_messageAlignment;
    QString m_versionText;
    QString m_copyrightText;
    QString m_networkText;
    bool m_isTestNet;
    bool m_shutdownRequested;

    QPixmap m_logoPixmap;
    qreal m_devicePixelRatio;
};

} // namespace gui

#endif // INTCOIN_QT_SPLASHSCREEN_H
