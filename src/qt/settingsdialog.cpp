// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/settingsdialog.h>
#include <qt/guiconstants.h>
#include <qt/platformstyle.h>

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QTabWidget>
#include <QThread>
#include <QVBoxLayout>

namespace gui {

SettingsDialog::SettingsDialog(QWidget* parent)
    : QDialog(parent)
{
    SetupUI();
}

void SettingsDialog::SetupUI()
{
    const PlatformStyle* style = PlatformStyle::Instance();

    setWindowTitle(tr("Settings"));
    setModal(true);
    setMinimumSize(500, 400);

    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(style->Margin(), style->Margin(),
                                   style->Margin(), style->Margin());

    tabWidget_ = new QTabWidget(this);
    tabWidget_->addTab(CreateDisplayPage(), tr("Display"));
    tabWidget_->addTab(CreateNetworkPage(), tr("Network"));
    tabWidget_->addTab(CreateFeePage(), tr("Fees"));
    tabWidget_->addTab(CreateMiningPage(), tr("Mining"));
    tabWidget_->addTab(CreateWalletPage(), tr("Wallet"));
    mainLayout->addWidget(tabWidget_, 1);

    // Buttons
    QHBoxLayout* buttonLayout = new QHBoxLayout();

    QPushButton* resetButton = new QPushButton(tr("Reset to Defaults"), this);
    connect(resetButton, &QPushButton::clicked, this, &SettingsDialog::OnResetClicked);
    buttonLayout->addWidget(resetButton);

    buttonLayout->addStretch();

    QPushButton* applyButton = new QPushButton(tr("Apply"), this);
    connect(applyButton, &QPushButton::clicked, this, &SettingsDialog::OnApplyClicked);
    buttonLayout->addWidget(applyButton);

    QPushButton* cancelButton = new QPushButton(tr("Cancel"), this);
    connect(cancelButton, &QPushButton::clicked, this, &QDialog::reject);
    buttonLayout->addWidget(cancelButton);

    QPushButton* okButton = new QPushButton(tr("OK"), this);
    okButton->setDefault(true);
    connect(okButton, &QPushButton::clicked, this, &SettingsDialog::OnOkClicked);
    buttonLayout->addWidget(okButton);

    mainLayout->addLayout(buttonLayout);

    setLayout(mainLayout);
}

QWidget* SettingsDialog::CreateDisplayPage()
{
    const PlatformStyle* style = PlatformStyle::Instance();

    QWidget* page = new QWidget(this);
    QVBoxLayout* layout = new QVBoxLayout(page);
    layout->setContentsMargins(style->Padding(), style->Padding(),
                               style->Padding(), style->Padding());

    // Unit selection
    QGroupBox* unitGroup = new QGroupBox(tr("Display Unit"), page);
    QFormLayout* unitLayout = new QFormLayout(unitGroup);

    unitComboBox_ = new QComboBox(unitGroup);
    for (int i = 0; i < GetUnitCount(); ++i) {
        UnitDisplayType unit = GetUnitByIndex(i);
        unitComboBox_->addItem(
            QString("%1 (%2)")
                .arg(GetUnitName(unit))
                .arg(GetUnitDescription(unit)),
            i
        );
    }
    unitLayout->addRow(tr("Unit to show amounts in:"), unitComboBox_);

    layout->addWidget(unitGroup);

    // System tray
    QGroupBox* trayGroup = new QGroupBox(tr("System Tray"), page);
    QVBoxLayout* trayLayout = new QVBoxLayout(trayGroup);

    trayIconCheckbox_ = new QCheckBox(tr("Show tray icon"), trayGroup);
    trayLayout->addWidget(trayIconCheckbox_);

    minimizeToTrayCheckbox_ = new QCheckBox(tr("Minimize to tray instead of taskbar"), trayGroup);
    trayLayout->addWidget(minimizeToTrayCheckbox_);

    minimizeOnCloseCheckbox_ = new QCheckBox(tr("Minimize on close"), trayGroup);
    trayLayout->addWidget(minimizeOnCloseCheckbox_);

    layout->addWidget(trayGroup);

    layout->addStretch();
    page->setLayout(layout);
    return page;
}

QWidget* SettingsDialog::CreateNetworkPage()
{
    const PlatformStyle* style = PlatformStyle::Instance();

    QWidget* page = new QWidget(this);
    QVBoxLayout* layout = new QVBoxLayout(page);
    layout->setContentsMargins(style->Padding(), style->Padding(),
                               style->Padding(), style->Padding());

    // Network options
    QGroupBox* networkGroup = new QGroupBox(tr("Network Options"), page);
    QVBoxLayout* networkLayout = new QVBoxLayout(networkGroup);

    upnpCheckbox_ = new QCheckBox(tr("Enable UPnP port mapping"), networkGroup);
    networkLayout->addWidget(upnpCheckbox_);

    layout->addWidget(networkGroup);

    // Proxy settings
    QGroupBox* proxyGroup = new QGroupBox(tr("Proxy"), page);
    QVBoxLayout* proxyLayout = new QVBoxLayout(proxyGroup);

    proxyCheckbox_ = new QCheckBox(tr("Connect through SOCKS5 proxy"), proxyGroup);
    proxyLayout->addWidget(proxyCheckbox_);

    QHBoxLayout* proxyAddressLayout = new QHBoxLayout();
    QLabel* proxyLabel = new QLabel(tr("Proxy IP:"), proxyGroup);
    proxyAddressEdit_ = new QLineEdit(proxyGroup);
    proxyAddressEdit_->setPlaceholderText("127.0.0.1");
    proxyAddressLayout->addWidget(proxyLabel);
    proxyAddressLayout->addWidget(proxyAddressEdit_);

    QLabel* portLabel = new QLabel(tr("Port:"), proxyGroup);
    proxyPortSpinBox_ = new QSpinBox(proxyGroup);
    proxyPortSpinBox_->setRange(1, 65535);
    proxyPortSpinBox_->setValue(9050);
    proxyAddressLayout->addWidget(portLabel);
    proxyAddressLayout->addWidget(proxyPortSpinBox_);

    proxyLayout->addLayout(proxyAddressLayout);
    layout->addWidget(proxyGroup);

    layout->addStretch();
    page->setLayout(layout);
    return page;
}

QWidget* SettingsDialog::CreateFeePage()
{
    const PlatformStyle* style = PlatformStyle::Instance();

    QWidget* page = new QWidget(this);
    QVBoxLayout* layout = new QVBoxLayout(page);
    layout->setContentsMargins(style->Padding(), style->Padding(),
                               style->Padding(), style->Padding());

    // Fee estimation target
    QGroupBox* estimationGroup = new QGroupBox(tr("Fee Estimation"), page);
    QVBoxLayout* estimationLayout = new QVBoxLayout(estimationGroup);

    QLabel* targetLabel = new QLabel(
        tr("Target confirmation time (blocks). Lower values = faster confirmation, higher fees."),
        estimationGroup);
    targetLabel->setWordWrap(true);
    targetLabel->setObjectName("secondaryLabel");
    estimationLayout->addWidget(targetLabel);

    QHBoxLayout* sliderLayout = new QHBoxLayout();
    QLabel* fastLabel = new QLabel(tr("Fast (2)"), estimationGroup);
    fastLabel->setObjectName("secondaryLabel");
    sliderLayout->addWidget(fastLabel);

    feeTargetSlider_ = new QSlider(Qt::Horizontal, estimationGroup);
    feeTargetSlider_->setRange(2, 144);
    feeTargetSlider_->setValue(6);
    feeTargetSlider_->setTickPosition(QSlider::TicksBelow);
    feeTargetSlider_->setTickInterval(20);
    connect(feeTargetSlider_, &QSlider::valueChanged,
            this, &SettingsDialog::OnFeeSliderChanged);
    sliderLayout->addWidget(feeTargetSlider_, 1);

    QLabel* slowLabel = new QLabel(tr("Slow (144)"), estimationGroup);
    slowLabel->setObjectName("secondaryLabel");
    sliderLayout->addWidget(slowLabel);
    estimationLayout->addLayout(sliderLayout);

    feeTargetLabel_ = new QLabel(tr("Target: 6 blocks (~30 minutes)"), estimationGroup);
    estimationLayout->addWidget(feeTargetLabel_);

    layout->addWidget(estimationGroup);

    // Custom fee
    QGroupBox* customGroup = new QGroupBox(tr("Custom Fee"), page);
    QVBoxLayout* customLayout = new QVBoxLayout(customGroup);

    customFeeCheckbox_ = new QCheckBox(tr("Use custom fee rate (override estimation)"), customGroup);
    customFeeCheckbox_->setToolTip(
        tr("When enabled, transactions will use this fee rate instead of automatic estimation."));
    connect(customFeeCheckbox_, &QCheckBox::toggled,
            this, &SettingsDialog::OnCustomFeeToggled);
    customLayout->addWidget(customFeeCheckbox_);

    QHBoxLayout* customFeeLayout = new QHBoxLayout();
    QLabel* customFeeLabel = new QLabel(tr("Fee rate (INT/KB):"), customGroup);
    customFeeLayout->addWidget(customFeeLabel);

    customFeeSpinBox_ = new QDoubleSpinBox(customGroup);
    customFeeSpinBox_->setRange(0.0001, 100.0);
    customFeeSpinBox_->setDecimals(4);
    customFeeSpinBox_->setValue(0.0001);
    customFeeSpinBox_->setSingleStep(0.0001);
    customFeeSpinBox_->setEnabled(false);
    customFeeLayout->addWidget(customFeeSpinBox_);
    customFeeLayout->addStretch();
    customLayout->addLayout(customFeeLayout);

    layout->addWidget(customGroup);

    // Maximum fee
    QGroupBox* maxFeeGroup = new QGroupBox(tr("Fee Limits"), page);
    QFormLayout* maxFeeLayout = new QFormLayout(maxFeeGroup);

    maxFeeSpinBox_ = new QDoubleSpinBox(maxFeeGroup);
    maxFeeSpinBox_->setRange(0.1, 10000.0);
    maxFeeSpinBox_->setDecimals(4);
    maxFeeSpinBox_->setValue(1000.0);  // 1000 INT default
    maxFeeSpinBox_->setSuffix(tr(" INT"));
    maxFeeSpinBox_->setToolTip(
        tr("Transactions with fees higher than this will be rejected as potentially erroneous."));
    maxFeeLayout->addRow(tr("Maximum total fee:"), maxFeeSpinBox_);

    layout->addWidget(maxFeeGroup);

    layout->addStretch();
    page->setLayout(layout);
    return page;
}

void SettingsDialog::OnFeeSliderChanged(int value)
{
    UpdateFeeDisplay();
}

void SettingsDialog::OnCustomFeeToggled(bool checked)
{
    customFeeSpinBox_->setEnabled(checked);
    feeTargetSlider_->setEnabled(!checked);
}

void SettingsDialog::UpdateFeeDisplay()
{
    int target = feeTargetSlider_->value();
    QString timeEstimate;

    // Approximate time estimates based on 5-minute block time
    if (target <= 2) {
        timeEstimate = tr("~10 minutes");
    } else if (target <= 6) {
        timeEstimate = tr("~%1 minutes").arg(target * 5);
    } else if (target <= 12) {
        timeEstimate = tr("~1 hour");
    } else if (target <= 24) {
        timeEstimate = tr("~2 hours");
    } else if (target <= 48) {
        timeEstimate = tr("~4 hours");
    } else if (target <= 144) {
        timeEstimate = tr("~12 hours");
    } else {
        timeEstimate = tr("~24+ hours");
    }

    feeTargetLabel_->setText(tr("Target: %1 blocks (%2)").arg(target).arg(timeEstimate));
}

QWidget* SettingsDialog::CreateMiningPage()
{
    const PlatformStyle* style = PlatformStyle::Instance();

    QWidget* page = new QWidget(this);
    QVBoxLayout* layout = new QVBoxLayout(page);
    layout->setContentsMargins(style->Padding(), style->Padding(),
                               style->Padding(), style->Padding());

    QGroupBox* miningGroup = new QGroupBox(tr("Mining Settings"), page);
    QVBoxLayout* miningLayout = new QVBoxLayout(miningGroup);

    miningCheckbox_ = new QCheckBox(tr("Enable mining"), miningGroup);
    miningLayout->addWidget(miningCheckbox_);

    QHBoxLayout* threadsLayout = new QHBoxLayout();
    QLabel* threadsLabel = new QLabel(tr("Mining threads:"), miningGroup);
    miningThreadsSpinBox_ = new QSpinBox(miningGroup);
    miningThreadsSpinBox_->setRange(1, QThread::idealThreadCount());
    miningThreadsSpinBox_->setValue(1);
    threadsLayout->addWidget(threadsLabel);
    threadsLayout->addWidget(miningThreadsSpinBox_);
    threadsLayout->addStretch();
    miningLayout->addLayout(threadsLayout);

    QLabel* infoLabel = new QLabel(
        tr("Mining uses RandomX algorithm. Each thread requires approximately 2GB RAM."),
        miningGroup);
    infoLabel->setObjectName("secondaryLabel");
    infoLabel->setWordWrap(true);
    miningLayout->addWidget(infoLabel);

    layout->addWidget(miningGroup);

    layout->addStretch();
    page->setLayout(layout);
    return page;
}

QWidget* SettingsDialog::CreateWalletPage()
{
    const PlatformStyle* style = PlatformStyle::Instance();

    QWidget* page = new QWidget(this);
    QVBoxLayout* layout = new QVBoxLayout(page);
    layout->setContentsMargins(style->Padding(), style->Padding(),
                               style->Padding(), style->Padding());

    QGroupBox* walletGroup = new QGroupBox(tr("Wallet Options"), page);
    QVBoxLayout* walletLayout = new QVBoxLayout(walletGroup);

    spendUnconfirmedCheckbox_ = new QCheckBox(
        tr("Spend unconfirmed change (not recommended)"), walletGroup);
    walletLayout->addWidget(spendUnconfirmedCheckbox_);

    coinControlCheckbox_ = new QCheckBox(
        tr("Enable coin control features"), walletGroup);
    walletLayout->addWidget(coinControlCheckbox_);

    layout->addWidget(walletGroup);

    layout->addStretch();
    page->setLayout(layout);
    return page;
}

AppSettings SettingsDialog::GetSettings() const
{
    AppSettings settings;

    // Display
    settings.displayUnit = GetUnitByIndex(unitComboBox_->currentIndex());
    settings.showTrayIcon = trayIconCheckbox_->isChecked();
    settings.minimizeToTray = minimizeToTrayCheckbox_->isChecked();
    settings.minimizeOnClose = minimizeOnCloseCheckbox_->isChecked();

    // Network
    settings.enableUpnp = upnpCheckbox_->isChecked();
    settings.enableProxy = proxyCheckbox_->isChecked();
    settings.proxyAddress = proxyAddressEdit_->text();
    settings.proxyPort = proxyPortSpinBox_->value();

    // Mining
    settings.enableMining = miningCheckbox_->isChecked();
    settings.miningThreads = miningThreadsSpinBox_->value();

    // Wallet
    settings.spendUnconfirmed = spendUnconfirmedCheckbox_->isChecked();
    settings.coinControl = coinControlCheckbox_->isChecked();

    // Fee settings
    settings.confirmTarget = feeTargetSlider_->value();
    // Convert INT to base units (COIN = 10000)
    settings.payTxFee = customFeeCheckbox_->isChecked()
        ? static_cast<int64_t>(customFeeSpinBox_->value() * 10000)
        : 0;
    settings.maxTxFee = static_cast<int64_t>(maxFeeSpinBox_->value() * 10000);

    return settings;
}

void SettingsDialog::SetSettings(const AppSettings& settings)
{
    originalSettings_ = settings;

    // Display
    unitComboBox_->setCurrentIndex(static_cast<int>(settings.displayUnit));
    trayIconCheckbox_->setChecked(settings.showTrayIcon);
    minimizeToTrayCheckbox_->setChecked(settings.minimizeToTray);
    minimizeOnCloseCheckbox_->setChecked(settings.minimizeOnClose);

    // Network
    upnpCheckbox_->setChecked(settings.enableUpnp);
    proxyCheckbox_->setChecked(settings.enableProxy);
    proxyAddressEdit_->setText(settings.proxyAddress);
    proxyPortSpinBox_->setValue(settings.proxyPort);

    // Mining
    miningCheckbox_->setChecked(settings.enableMining);
    miningThreadsSpinBox_->setValue(settings.miningThreads);

    // Wallet
    spendUnconfirmedCheckbox_->setChecked(settings.spendUnconfirmed);
    coinControlCheckbox_->setChecked(settings.coinControl);

    // Fee settings
    feeTargetSlider_->setValue(settings.confirmTarget);
    UpdateFeeDisplay();

    bool hasCustomFee = settings.payTxFee > 0;
    customFeeCheckbox_->setChecked(hasCustomFee);
    customFeeSpinBox_->setEnabled(hasCustomFee);
    feeTargetSlider_->setEnabled(!hasCustomFee);
    // Convert base units to INT (COIN = 10000)
    customFeeSpinBox_->setValue(static_cast<double>(settings.payTxFee) / 10000.0);
    maxFeeSpinBox_->setValue(static_cast<double>(settings.maxTxFee) / 10000.0);
}

void SettingsDialog::OnApplyClicked()
{
    AppSettings settings = GetSettings();
    Q_EMIT settingsChanged(settings);

    if (settings.displayUnit != originalSettings_.displayUnit) {
        Q_EMIT displayUnitChanged(settings.displayUnit);
    }

    originalSettings_ = settings;
}

void SettingsDialog::OnOkClicked()
{
    OnApplyClicked();
    accept();
}

void SettingsDialog::OnResetClicked()
{
    SetSettings(AppSettings{});
}

} // namespace gui
