// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_WIDGETS_FEEESTIMATIONWIDGET_H
#define INTCOIN_QT_WIDGETS_FEEESTIMATIONWIDGET_H

#include <consensus/amount.h>

#include <QWidget>

class QLabel;
class QSlider;
class QRadioButton;
class QSpinBox;

namespace gui { class INodeInterface; }

namespace gui {

/**
 * Widget for fee selection with slider and manual input.
 *
 * Provides three modes:
 * - Recommended: Uses fee estimation based on confirmation target
 * - Custom: Manual fee rate input
 */
class FeeEstimationWidget : public QWidget
{
    Q_OBJECT

public:
    explicit FeeEstimationWidget(INodeInterface* nodeInterface, QWidget* parent = nullptr);
    ~FeeEstimationWidget() override = default;

    /** Get the selected fee rate in satoshis per virtual byte */
    int64_t getFeeRate() const;

    /** Get the estimated fee for a given transaction size */
    CAmount getEstimatedFee(size_t txSize) const;

    /** Get the selected confirmation target (blocks) */
    int getConfirmationTarget() const;

    /** Refresh fee estimates from node */
    void refreshEstimates();

    /** Enable/disable the widget */
    void setEnabled(bool enabled);

Q_SIGNALS:
    /** Emitted when the fee rate changes */
    void feeRateChanged(int64_t feeRate);

private Q_SLOTS:
    void onSliderChanged(int value);
    void onCustomFeeChanged();
    void onModeChanged();

private:
    void setupUI();
    void updateDisplay();
    int64_t estimateFeeForTarget(int blocks) const;

    INodeInterface* m_nodeInterface{nullptr};

    // Mode selection
    QRadioButton* m_recommendedRadio{nullptr};
    QRadioButton* m_customRadio{nullptr};

    // Recommended fee controls
    QSlider* m_feeSlider{nullptr};
    QLabel* m_targetLabel{nullptr};
    QLabel* m_feeRateLabel{nullptr};

    // Custom fee controls
    QSpinBox* m_customFeeSpinBox{nullptr};
    QLabel* m_customFeeUnitLabel{nullptr};

    // Current state
    int64_t m_currentFeeRate{1000};  // Default 1 sat/vB * 1000
};

} // namespace gui

#endif // INTCOIN_QT_WIDGETS_FEEESTIMATIONWIDGET_H
