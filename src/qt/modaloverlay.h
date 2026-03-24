// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_MODALOVERLAY_H
#define INTCOIN_QT_MODALOVERLAY_H

#include <QDateTime>
#include <QPropertyAnimation>
#include <QWidget>

class QLabel;
class QProgressBar;
class QPushButton;

namespace gui {

/**
 * Modal overlay for Initial Block Download progress.
 * Shows sync status when the node is catching up with the network.
 */
class ModalOverlay : public QWidget
{
    Q_OBJECT
    Q_PROPERTY(QPoint overlayPosition READ GetOverlayPosition WRITE SetOverlayPosition)

public:
    explicit ModalOverlay(bool enableWallet, QWidget* parent = nullptr);
    ~ModalOverlay() override;

    //! Set the header sync progress (0-100)
    void SetHeaderSyncProgress(double progress);

    //! Set known best header info
    void SetKnownBestHeader(int height, int64_t timestamp, bool presync);

    //! Update tip info for calculating sync progress
    void TipUpdate(int newHeight, const QDateTime& blockTime, double verificationProgress);

    //! Toggle extended stats visibility
    void ToggleVisibility();

    //! Show the overlay with animation
    void ShowOverlay();

    //! Hide the overlay with animation
    void HideOverlay();

    //! Check if overlay is visible
    bool IsLayerVisible() const { return m_layerVisible; }

    //! Get whether user closed overlay (don't auto-show again)
    bool WasUserClosed() const { return m_userClosed; }

protected:
    void resizeEvent(QResizeEvent* event) override;
    bool eventFilter(QObject* obj, QEvent* event) override;

Q_SIGNALS:
    void showHideClicked();

private Q_SLOTS:
    void OnCloseClicked();

private:
    void SetupUI();
    void UpdateProgress();
    void UpdateSyncEstimate();
    QString FormatDuration(int64_t seconds) const;
    QString FormatNiceTimeOffset(int64_t timestamp) const;

    QPoint GetOverlayPosition() const { return pos(); }
    void SetOverlayPosition(const QPoint& p) { move(p); }

    // UI elements
    QLabel* m_titleLabel;
    QLabel* m_statusLabel;
    QLabel* m_headerProgressLabel;
    QLabel* m_tipInfoLabel;
    QLabel* m_estimateLabel;
    QLabel* m_recentBlocksLabel;
    QProgressBar* m_progressBar;
    QPushButton* m_closeButton;
    QWidget* m_contentWidget;

    // Animation
    QPropertyAnimation* m_animation;

    // State
    bool m_layerVisible;
    bool m_userClosed;
    bool m_enableWallet;
    bool m_presync;

    // Sync tracking
    int m_bestHeaderHeight;
    int64_t m_bestHeaderTimestamp;
    int m_tipHeight;
    QDateTime m_tipBlockTime;
    double m_verificationProgress;

    // Rate estimation
    QVector<QPair<int64_t, int>> m_blockSpeedSamples;
    static constexpr int MAX_SAMPLES = 5000;
    static constexpr int SAMPLE_INTERVAL_MS = 250;
};

} // namespace gui

#endif // INTCOIN_QT_MODALOVERLAY_H
