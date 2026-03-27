// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/settings/walletsettingspage.h>
#include <qt/optionsmodel.h>
#include <qt/guiconstants.h>

#include <util/logging.h>

#include <QCheckBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QSlider>
#include <QVBoxLayout>

namespace gui {

WalletSettingsPage::WalletSettingsPage(OptionsModel* model, QWidget* parent)
    : QWidget(parent)
    , m_model(model)
{
    setupUI();
    loadFromModel();
    LOG_DEBUG(logging::Category::WALLET, "WalletSettingsPage initialized");
}

void WalletSettingsPage::setupUI()
{
    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setSpacing(16);

    // Fee group
    QGroupBox* feeGroup = new QGroupBox(tr("Transaction Fee"), this);
    QVBoxLayout* feeLayout = new QVBoxLayout(feeGroup);

    QLabel* feeDescLabel = new QLabel(
        tr("Set the default fee rate for new transactions. Higher fees result in faster confirmations."),
        this);
    feeDescLabel->setWordWrap(true);
    feeLayout->addWidget(feeDescLabel);

    QHBoxLayout* sliderLayout = new QHBoxLayout();

    QLabel* lowLabel = new QLabel(tr("Low"), this);
    sliderLayout->addWidget(lowLabel);

    m_feeSlider = new QSlider(Qt::Horizontal, this);
    m_feeSlider->setRange(1, 100);  // 1-100 sat/vB
    m_feeSlider->setTickPosition(QSlider::TicksBelow);
    m_feeSlider->setTickInterval(10);
    connect(m_feeSlider, &QSlider::valueChanged, this, &WalletSettingsPage::onFeeSliderChanged);
    sliderLayout->addWidget(m_feeSlider, 1);

    QLabel* highLabel = new QLabel(tr("High"), this);
    sliderLayout->addWidget(highLabel);

    feeLayout->addLayout(sliderLayout);

    m_feeLabel = new QLabel(this);
    m_feeLabel->setAlignment(Qt::AlignCenter);
    m_feeLabel->setStyleSheet(QString("font-weight: bold; color: %1;").arg(colors::PURPLE));
    feeLayout->addWidget(m_feeLabel);

    mainLayout->addWidget(feeGroup);

    // Options group
    QGroupBox* optionsGroup = new QGroupBox(tr("Transaction Options"), this);
    QVBoxLayout* optionsLayout = new QVBoxLayout(optionsGroup);

    m_coinControlCheck = new QCheckBox(tr("Enable coin control features"), this);
    m_coinControlCheck->setToolTip(
        tr("Allows you to manually select which coins (UTXOs) to use when sending transactions.\n"
           "This is useful for privacy and fee optimization."));
    optionsLayout->addWidget(m_coinControlCheck);

    m_spendUnconfirmedCheck = new QCheckBox(tr("Spend unconfirmed change"), this);
    m_spendUnconfirmedCheck->setToolTip(
        tr("Allow spending change from your own transactions before they confirm.\n"
           "This can speed up consecutive transactions but slightly reduces security."));
    optionsLayout->addWidget(m_spendUnconfirmedCheck);

    m_rbfCheck = new QCheckBox(tr("Enable Replace-By-Fee (RBF) by default"), this);
    m_rbfCheck->setToolTip(
        tr("When enabled, new transactions will signal that they can be replaced with higher-fee versions.\n"
           "This allows you to \"bump\" the fee on stuck transactions."));
    optionsLayout->addWidget(m_rbfCheck);

    mainLayout->addWidget(optionsGroup);

    mainLayout->addStretch();
}

void WalletSettingsPage::loadFromModel()
{
    if (!m_model) return;

    m_feeSlider->setValue(m_model->getDefaultFeeRate());
    updateFeeLabel(m_model->getDefaultFeeRate());

    m_coinControlCheck->setChecked(m_model->getCoinControlEnabled());
    m_spendUnconfirmedCheck->setChecked(m_model->getSpendUnconfirmedChange());
    m_rbfCheck->setChecked(m_model->getEnableRBF());
}

void WalletSettingsPage::apply()
{
    if (!m_model) return;

    m_model->setDefaultFeeRate(m_feeSlider->value());
    m_model->setCoinControlEnabled(m_coinControlCheck->isChecked());
    m_model->setSpendUnconfirmedChange(m_spendUnconfirmedCheck->isChecked());
    m_model->setEnableRBF(m_rbfCheck->isChecked());

    LOG_DEBUG(logging::Category::WALLET, "Wallet settings applied");
}

void WalletSettingsPage::reset()
{
    loadFromModel();
}

void WalletSettingsPage::onFeeSliderChanged(int value)
{
    updateFeeLabel(value);
}

void WalletSettingsPage::updateFeeLabel(int feeRate)
{
    QString priority;
    if (feeRate <= 5) {
        priority = tr("Economy");
    } else if (feeRate <= 15) {
        priority = tr("Normal");
    } else if (feeRate <= 30) {
        priority = tr("Fast");
    } else {
        priority = tr("Priority");
    }

    m_feeLabel->setText(tr("%1 sat/vB (%2)").arg(feeRate).arg(priority));
}

} // namespace gui
