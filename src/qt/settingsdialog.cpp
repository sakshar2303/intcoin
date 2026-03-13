// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <qt/settingsdialog.h>
#include <qt/guiconstants.h>
#include <qt/platformstyle.h>

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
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
