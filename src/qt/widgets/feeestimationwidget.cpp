// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/widgets/feeestimationwidget.h>
#include <qt/guiconstants.h>
#include <qt/intcoinamount.h>

#include <qt/nodeinterface.h>
#include <util/logging.h>

#include <QGridLayout>
#include <QLabel>
#include <QRadioButton>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>

namespace gui {

// Confirmation targets: 2, 4, 6, 12, 25, 50, 100 blocks
static const int FEE_TARGETS[] = {2, 4, 6, 12, 25, 50, 100};
static const int NUM_FEE_TARGETS = sizeof(FEE_TARGETS) / sizeof(FEE_TARGETS[0]);

FeeEstimationWidget::FeeEstimationWidget(INodeInterface* nodeInterface, QWidget* parent)
    : QWidget(parent)
    , m_nodeInterface(nodeInterface)
{
    setupUI();
    refreshEstimates();
    LOG_DEBUG(logging::Category::WALLET, "FeeEstimationWidget initialized");
}

void FeeEstimationWidget::setupUI()
{
    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(0, 0, 0, 0);
    mainLayout->setSpacing(12);

    // Mode selection
    m_recommendedRadio = new QRadioButton(tr("Recommended fee"), this);
    m_recommendedRadio->setChecked(true);
    connect(m_recommendedRadio, &QRadioButton::toggled, this, &FeeEstimationWidget::onModeChanged);
    mainLayout->addWidget(m_recommendedRadio);

    // Recommended fee controls
    QWidget* recommendedWidget = new QWidget(this);
    QGridLayout* recLayout = new QGridLayout(recommendedWidget);
    recLayout->setContentsMargins(24, 0, 0, 0);
    recLayout->setSpacing(8);

    // Slider
    m_feeSlider = new QSlider(Qt::Horizontal, this);
    m_feeSlider->setRange(0, NUM_FEE_TARGETS - 1);
    m_feeSlider->setValue(2);  // Default to 6 blocks
    m_feeSlider->setTickPosition(QSlider::TicksBelow);
    m_feeSlider->setTickInterval(1);
    connect(m_feeSlider, &QSlider::valueChanged, this, &FeeEstimationWidget::onSliderChanged);
    recLayout->addWidget(m_feeSlider, 0, 0, 1, 2);

    // Target label
    QLabel* targetTitle = new QLabel(tr("Confirmation target:"), this);
    recLayout->addWidget(targetTitle, 1, 0);

    m_targetLabel = new QLabel(this);
    m_targetLabel->setStyleSheet(QString("font-weight: bold;"));
    recLayout->addWidget(m_targetLabel, 1, 1);

    // Fee rate label
    QLabel* feeTitle = new QLabel(tr("Estimated fee rate:"), this);
    recLayout->addWidget(feeTitle, 2, 0);

    m_feeRateLabel = new QLabel(this);
    m_feeRateLabel->setStyleSheet(QString("font-weight: bold; color: %1;").arg(colors::PURPLE));
    recLayout->addWidget(m_feeRateLabel, 2, 1);

    mainLayout->addWidget(recommendedWidget);

    // Custom fee
    m_customRadio = new QRadioButton(tr("Custom fee"), this);
    connect(m_customRadio, &QRadioButton::toggled, this, &FeeEstimationWidget::onModeChanged);
    mainLayout->addWidget(m_customRadio);

    QWidget* customWidget = new QWidget(this);
    QHBoxLayout* customLayout = new QHBoxLayout(customWidget);
    customLayout->setContentsMargins(24, 0, 0, 0);

    m_customFeeSpinBox = new QSpinBox(this);
    m_customFeeSpinBox->setRange(1, 10000);  // 1-10000 sat/vB
    m_customFeeSpinBox->setValue(10);
    m_customFeeSpinBox->setEnabled(false);
    connect(m_customFeeSpinBox, QOverload<int>::of(&QSpinBox::valueChanged),
            this, &FeeEstimationWidget::onCustomFeeChanged);
    customLayout->addWidget(m_customFeeSpinBox);

    m_customFeeUnitLabel = new QLabel(tr("sat/vB"), this);
    customLayout->addWidget(m_customFeeUnitLabel);
    customLayout->addStretch();

    mainLayout->addWidget(customWidget);

    updateDisplay();
}

void FeeEstimationWidget::onSliderChanged(int value)
{
    updateDisplay();
    Q_EMIT feeRateChanged(getFeeRate());
}

void FeeEstimationWidget::onCustomFeeChanged()
{
    if (m_customRadio->isChecked()) {
        m_currentFeeRate = m_customFeeSpinBox->value() * 1000;  // Convert to msat/vB
        Q_EMIT feeRateChanged(getFeeRate());
    }
}

void FeeEstimationWidget::onModeChanged()
{
    bool isRecommended = m_recommendedRadio->isChecked();

    m_feeSlider->setEnabled(isRecommended);
    m_customFeeSpinBox->setEnabled(!isRecommended);

    if (isRecommended) {
        updateDisplay();
    } else {
        m_currentFeeRate = m_customFeeSpinBox->value() * 1000;
    }

    Q_EMIT feeRateChanged(getFeeRate());
}

int64_t FeeEstimationWidget::getFeeRate() const
{
    if (m_customRadio->isChecked()) {
        return m_customFeeSpinBox->value();  // sat/vB
    }

    // Return fee rate in sat/vB
    return m_currentFeeRate / 1000;
}

CAmount FeeEstimationWidget::getEstimatedFee(size_t txSize) const
{
    // Fee = feeRate (sat/vB) * size (vB)
    return getFeeRate() * static_cast<int64_t>(txSize);
}

int FeeEstimationWidget::getConfirmationTarget() const
{
    if (m_customRadio->isChecked()) {
        return 6;  // Default target for custom fees
    }
    int idx = m_feeSlider->value();
    if (idx >= 0 && idx < NUM_FEE_TARGETS) {
        return FEE_TARGETS[idx];
    }
    return 6;
}

void FeeEstimationWidget::refreshEstimates()
{
    LOG_DEBUG(logging::Category::WALLET, "Refreshing fee estimates");
    updateDisplay();
}

int64_t FeeEstimationWidget::estimateFeeForTarget(int blocks) const
{
    // Get fee estimate from mempool/node if available
    if (m_nodeInterface) {
        auto mempoolInfo = m_nodeInterface->GetMempoolInfo();
        // Use mempoolMinFee as baseline
        double nextBlockRate = mempoolInfo.mempoolMinFee;
        if (nextBlockRate > 0) {
            // Scale based on confirmation target
            // Next block (2 blocks) = full rate
            // 6 blocks = 80% of rate
            // 12 blocks = 60%
            // 25 blocks = 40%
            // 50+ blocks = 20%
            double scale = 1.0;
            if (blocks <= 2) scale = 1.0;
            else if (blocks <= 6) scale = 0.8;
            else if (blocks <= 12) scale = 0.6;
            else if (blocks <= 25) scale = 0.4;
            else scale = 0.2;

            int64_t rate = static_cast<int64_t>(nextBlockRate * scale);
            // Ensure minimum 1 sat/vB
            return std::max(rate, static_cast<int64_t>(1));
        }
    }

    // Fallback: use simple estimate based on target
    // Faster = higher fee
    if (blocks <= 2) return 50;
    if (blocks <= 6) return 20;
    if (blocks <= 12) return 10;
    if (blocks <= 25) return 5;
    return 1;
}

void FeeEstimationWidget::updateDisplay()
{
    int idx = m_feeSlider->value();
    int target = FEE_TARGETS[idx];

    // Update target label
    if (target == 2) {
        m_targetLabel->setText(tr("~1 hour (2 blocks)"));
    } else if (target <= 6) {
        m_targetLabel->setText(tr("~%1 hours (%2 blocks)").arg(target / 2).arg(target));
    } else {
        m_targetLabel->setText(tr("~%1 hours (%2 blocks)").arg(target / 2).arg(target));
    }

    // Get estimated fee rate
    int64_t feeRate = estimateFeeForTarget(target);
    m_currentFeeRate = feeRate * 1000;  // Store as msat/vB for precision

    // Update fee rate label
    m_feeRateLabel->setText(tr("%1 sat/vB").arg(feeRate));

    LOG_DEBUG(logging::Category::WALLET,
        logging::FormatLogMessage("Fee estimate: target=%d blocks, rate=%ld sat/vB", target, feeRate));
}

void FeeEstimationWidget::setEnabled(bool enabled)
{
    QWidget::setEnabled(enabled);
    m_recommendedRadio->setEnabled(enabled);
    m_customRadio->setEnabled(enabled);
    m_feeSlider->setEnabled(enabled && m_recommendedRadio->isChecked());
    m_customFeeSpinBox->setEnabled(enabled && m_customRadio->isChecked());
}

} // namespace gui
