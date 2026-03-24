// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/modaloverlay.h>
#include <qt/guiconstants.h>

#include <QDateTime>
#include <QEasingCurve>
#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QResizeEvent>
#include <QVBoxLayout>

namespace gui {

// Progress threshold - hide overlay when within this many blocks of tip
static constexpr int BLOCKS_BEHIND_THRESHOLD = 24;

ModalOverlay::ModalOverlay(bool enableWallet, QWidget* parent)
    : QWidget(parent)
    , m_animation(nullptr)
    , m_layerVisible(false)
    , m_userClosed(false)
    , m_enableWallet(enableWallet)
    , m_presync(false)
    , m_bestHeaderHeight(0)
    , m_bestHeaderTimestamp(0)
    , m_tipHeight(0)
    , m_verificationProgress(0.0)
{
    SetupUI();

    // Install event filter on parent for resize handling
    if (parent) {
        parent->installEventFilter(this);
        resize(parent->size());
    }

    // Start hidden
    setVisible(false);
}

ModalOverlay::~ModalOverlay() = default;

void ModalOverlay::SetupUI()
{
    // Semi-transparent dark background
    setStyleSheet(QString("ModalOverlay { background: rgba(0, 0, 0, 180); }"));

    // Main layout
    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setAlignment(Qt::AlignCenter);

    // Content widget with card style
    m_contentWidget = new QWidget(this);
    m_contentWidget->setFixedSize(450, 300);
    m_contentWidget->setStyleSheet(QString(
        "QWidget { background-color: %1; border-radius: 16px; }"
    ).arg(colors::BG_CARD_DARK));

    QVBoxLayout* contentLayout = new QVBoxLayout(m_contentWidget);
    contentLayout->setContentsMargins(30, 25, 30, 25);
    contentLayout->setSpacing(15);

    // Title
    m_titleLabel = new QLabel(tr("Synchronizing with network..."), m_contentWidget);
    m_titleLabel->setStyleSheet(QString(
        "font-size: 18pt; font-weight: bold; color: %1;"
    ).arg(colors::CYAN));
    m_titleLabel->setAlignment(Qt::AlignCenter);
    contentLayout->addWidget(m_titleLabel);

    // Status
    m_statusLabel = new QLabel(m_contentWidget);
    m_statusLabel->setStyleSheet("font-size: 11pt; color: white;");
    m_statusLabel->setAlignment(Qt::AlignCenter);
    m_statusLabel->setWordWrap(true);
    contentLayout->addWidget(m_statusLabel);

    // Progress bar
    m_progressBar = new QProgressBar(m_contentWidget);
    m_progressBar->setRange(0, 100);
    m_progressBar->setValue(0);
    m_progressBar->setTextVisible(true);
    m_progressBar->setStyleSheet(QString(
        "QProgressBar { background-color: %1; border-radius: 8px; height: 20px; text-align: center; }"
        "QProgressBar::chunk { background: qlineargradient(x1:0, y1:0, x2:1, y2:0, "
        "stop:0 %2, stop:1 %3); border-radius: 8px; }"
    ).arg(colors::BG_DARK, colors::CYAN, colors::PURPLE));
    contentLayout->addWidget(m_progressBar);

    // Header progress
    m_headerProgressLabel = new QLabel(m_contentWidget);
    m_headerProgressLabel->setStyleSheet("font-size: 10pt; color: #a0a0a0;");
    m_headerProgressLabel->setAlignment(Qt::AlignCenter);
    contentLayout->addWidget(m_headerProgressLabel);

    // Tip info
    m_tipInfoLabel = new QLabel(m_contentWidget);
    m_tipInfoLabel->setStyleSheet("font-size: 10pt; color: #a0a0a0;");
    m_tipInfoLabel->setAlignment(Qt::AlignCenter);
    contentLayout->addWidget(m_tipInfoLabel);

    // Recent blocks rate
    m_recentBlocksLabel = new QLabel(m_contentWidget);
    m_recentBlocksLabel->setStyleSheet("font-size: 10pt; color: #a0a0a0;");
    m_recentBlocksLabel->setAlignment(Qt::AlignCenter);
    contentLayout->addWidget(m_recentBlocksLabel);

    // Estimate
    m_estimateLabel = new QLabel(m_contentWidget);
    m_estimateLabel->setStyleSheet(QString("font-size: 11pt; color: %1;").arg(colors::SUCCESS));
    m_estimateLabel->setAlignment(Qt::AlignCenter);
    contentLayout->addWidget(m_estimateLabel);

    contentLayout->addStretch();

    // Close button
    m_closeButton = new QPushButton(tr("Hide"), m_contentWidget);
    m_closeButton->setStyleSheet(QString(
        "QPushButton { background: %1; color: white; border: none; border-radius: 8px; padding: 10px 30px; font-size: 11pt; }"
        "QPushButton:hover { background: %2; }"
    ).arg(colors::PURPLE, colors::CYAN));
    connect(m_closeButton, &QPushButton::clicked, this, &ModalOverlay::OnCloseClicked);
    contentLayout->addWidget(m_closeButton, 0, Qt::AlignCenter);

    mainLayout->addWidget(m_contentWidget);

    // Setup animation
    m_animation = new QPropertyAnimation(m_contentWidget, "pos", this);
    m_animation->setDuration(300);
    m_animation->setEasingCurve(QEasingCurve::OutCubic);

    // Initial text
    m_statusLabel->setText(tr("The INTcoin blockchain is downloading and verifying.\n"
                              "This may take several hours."));
    m_headerProgressLabel->setText(tr("Downloading headers..."));
    m_tipInfoLabel->setText("");
    m_estimateLabel->setText("");
    m_recentBlocksLabel->setText("");
}

void ModalOverlay::SetHeaderSyncProgress(double progress)
{
    if (progress >= 0 && progress <= 1) {
        m_headerProgressLabel->setText(tr("Header sync: %1%").arg(progress * 100, 0, 'f', 1));
    }
}

void ModalOverlay::SetKnownBestHeader(int height, int64_t timestamp, bool presync)
{
    m_bestHeaderHeight = height;
    m_bestHeaderTimestamp = timestamp;
    m_presync = presync;
    UpdateProgress();
}

void ModalOverlay::TipUpdate(int newHeight, const QDateTime& blockTime, double verificationProgress)
{
    // Track samples for rate estimation
    int64_t now = QDateTime::currentMSecsSinceEpoch();
    m_blockSpeedSamples.append(qMakePair(now, newHeight));

    // Keep only recent samples
    while (m_blockSpeedSamples.size() > MAX_SAMPLES) {
        m_blockSpeedSamples.removeFirst();
    }

    // Remove old samples (older than SAMPLE_INTERVAL_MS * MAX_SAMPLES)
    int64_t cutoff = now - (SAMPLE_INTERVAL_MS * MAX_SAMPLES);
    while (!m_blockSpeedSamples.isEmpty() && m_blockSpeedSamples.first().first < cutoff) {
        m_blockSpeedSamples.removeFirst();
    }

    m_tipHeight = newHeight;
    m_tipBlockTime = blockTime;
    m_verificationProgress = verificationProgress;

    UpdateProgress();
    UpdateSyncEstimate();
}

void ModalOverlay::UpdateProgress()
{
    if (m_bestHeaderHeight <= 0) {
        m_progressBar->setValue(0);
        return;
    }

    // Calculate progress
    int progress = 0;
    if (m_tipHeight > 0 && m_bestHeaderHeight > 0) {
        progress = (m_tipHeight * 100) / m_bestHeaderHeight;
        progress = qBound(0, progress, 100);
    }

    m_progressBar->setValue(progress);

    // Update labels
    int blocksRemaining = m_bestHeaderHeight - m_tipHeight;
    if (blocksRemaining < 0) blocksRemaining = 0;

    QString tipInfo;
    if (m_presync) {
        tipInfo = tr("Validating headers (presync)...");
    } else if (m_tipHeight > 0) {
        tipInfo = tr("Block %1 of %2 (%3 remaining)")
            .arg(m_tipHeight)
            .arg(m_bestHeaderHeight)
            .arg(blocksRemaining);
    }
    m_tipInfoLabel->setText(tipInfo);

    // Update title based on state
    if (m_presync) {
        m_titleLabel->setText(tr("Validating headers..."));
    } else if (blocksRemaining <= BLOCKS_BEHIND_THRESHOLD) {
        m_titleLabel->setText(tr("Almost synchronized!"));
    } else {
        m_titleLabel->setText(tr("Synchronizing with network..."));
    }
}

void ModalOverlay::UpdateSyncEstimate()
{
    if (m_blockSpeedSamples.size() < 2) {
        m_estimateLabel->setText("");
        m_recentBlocksLabel->setText("");
        return;
    }

    // Calculate blocks per minute
    int64_t timeDiff = m_blockSpeedSamples.last().first - m_blockSpeedSamples.first().first;
    int blockDiff = m_blockSpeedSamples.last().second - m_blockSpeedSamples.first().second;

    if (timeDiff <= 0 || blockDiff <= 0) {
        m_estimateLabel->setText("");
        return;
    }

    double blocksPerMinute = (blockDiff * 60000.0) / timeDiff;
    m_recentBlocksLabel->setText(tr("Processing %1 blocks/min").arg(blocksPerMinute, 0, 'f', 1));

    // Estimate time remaining
    int blocksRemaining = m_bestHeaderHeight - m_tipHeight;
    if (blocksRemaining > 0 && blocksPerMinute > 0) {
        int64_t secondsRemaining = static_cast<int64_t>((blocksRemaining / blocksPerMinute) * 60);
        m_estimateLabel->setText(tr("Estimated time: %1").arg(FormatDuration(secondsRemaining)));
    } else {
        m_estimateLabel->setText("");
    }
}

QString ModalOverlay::FormatDuration(int64_t seconds) const
{
    if (seconds < 60) {
        return tr("< 1 minute");
    } else if (seconds < 3600) {
        int minutes = seconds / 60;
        return tr("%1 minute(s)").arg(minutes);
    } else if (seconds < 86400) {
        int hours = seconds / 3600;
        int minutes = (seconds % 3600) / 60;
        return tr("%1 hour(s) %2 min").arg(hours).arg(minutes);
    } else {
        int days = seconds / 86400;
        int hours = (seconds % 86400) / 3600;
        return tr("%1 day(s) %2 hour(s)").arg(days).arg(hours);
    }
}

QString ModalOverlay::FormatNiceTimeOffset(int64_t timestamp) const
{
    int64_t now = QDateTime::currentSecsSinceEpoch();
    int64_t diff = now - timestamp;

    if (diff < 60) {
        return tr("just now");
    } else if (diff < 3600) {
        return tr("%1 minutes ago").arg(diff / 60);
    } else if (diff < 86400) {
        return tr("%1 hours ago").arg(diff / 3600);
    } else {
        return tr("%1 days ago").arg(diff / 86400);
    }
}

void ModalOverlay::ToggleVisibility()
{
    if (m_layerVisible) {
        HideOverlay();
    } else {
        ShowOverlay();
    }
}

void ModalOverlay::ShowOverlay()
{
    if (m_userClosed) {
        return; // User closed it, don't auto-show
    }

    m_layerVisible = true;
    setVisible(true);
    raise();

    // Animate from bottom
    int startY = height();
    int endY = (height() - m_contentWidget->height()) / 2;
    int centerX = (width() - m_contentWidget->width()) / 2;

    m_contentWidget->move(centerX, startY);
    m_animation->setStartValue(QPoint(centerX, startY));
    m_animation->setEndValue(QPoint(centerX, endY));
    m_animation->start();
}

void ModalOverlay::HideOverlay()
{
    m_layerVisible = false;

    // Animate to bottom
    int startY = (height() - m_contentWidget->height()) / 2;
    int endY = height();
    int centerX = (width() - m_contentWidget->width()) / 2;

    m_animation->setStartValue(QPoint(centerX, startY));
    m_animation->setEndValue(QPoint(centerX, endY));

    connect(m_animation, &QPropertyAnimation::finished, this, [this]() {
        if (!m_layerVisible) {
            setVisible(false);
        }
    }, Qt::SingleShotConnection);

    m_animation->start();
}

void ModalOverlay::OnCloseClicked()
{
    m_userClosed = true;
    HideOverlay();
    Q_EMIT showHideClicked();
}

void ModalOverlay::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);

    // Recenter content widget
    if (m_contentWidget) {
        int x = (width() - m_contentWidget->width()) / 2;
        int y = m_layerVisible ? (height() - m_contentWidget->height()) / 2 : height();
        m_contentWidget->move(x, y);
    }
}

bool ModalOverlay::eventFilter(QObject* obj, QEvent* event)
{
    if (obj == parent() && event->type() == QEvent::Resize) {
        QResizeEvent* resizeEvent = static_cast<QResizeEvent*>(event);
        resize(resizeEvent->size());
    }
    return QWidget::eventFilter(obj, event);
}

} // namespace gui
