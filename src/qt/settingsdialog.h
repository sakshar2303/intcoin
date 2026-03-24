// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_SETTINGSDIALOG_H
#define INTCOIN_QT_SETTINGSDIALOG_H

#include <qt/unitdisplaytype.h>

#include <QDialog>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QSlider;
class QSpinBox;
class QTabWidget;

namespace gui {

/**
 * Application settings.
 */
struct AppSettings {
    // Display
    UnitDisplayType displayUnit{UnitDisplayType::INT};
    bool showTrayIcon{true};
    bool minimizeToTray{false};
    bool minimizeOnClose{false};

    // Network
    bool enableUpnp{true};
    bool enableProxy{false};
    QString proxyAddress;
    int proxyPort{9050};

    // Mining
    bool enableMining{false};
    int miningThreads{1};

    // Wallet
    bool spendUnconfirmed{false};
    bool coinControl{false};

    // Fee settings
    int confirmTarget{6};           // Target blocks for fee estimation (2-144)
    int64_t payTxFee{0};            // Custom fee rate (0 = automatic)
    int64_t maxTxFee{10000000};     // Maximum total fee (1000 INT default)
};

/**
 * Settings dialog.
 */
class SettingsDialog : public QDialog {
    Q_OBJECT

public:
    explicit SettingsDialog(QWidget* parent = nullptr);
    ~SettingsDialog() override = default;

    /**
     * Get the current settings.
     */
    AppSettings GetSettings() const;

    /**
     * Set the settings to display.
     */
    void SetSettings(const AppSettings& settings);

Q_SIGNALS:
    /**
     * Emitted when settings are applied.
     */
    void settingsChanged(const AppSettings& settings);

    /**
     * Emitted when display unit changes.
     */
    void displayUnitChanged(UnitDisplayType unit);

private Q_SLOTS:
    void OnApplyClicked();
    void OnOkClicked();
    void OnResetClicked();

private Q_SLOTS:
    void OnFeeSliderChanged(int value);
    void OnCustomFeeToggled(bool checked);

private:
    void SetupUI();
    QWidget* CreateDisplayPage();
    QWidget* CreateNetworkPage();
    QWidget* CreateMiningPage();
    QWidget* CreateWalletPage();
    QWidget* CreateFeePage();
    void UpdateFeeDisplay();

    QTabWidget* tabWidget_{nullptr};

    // Display settings
    QComboBox* unitComboBox_{nullptr};
    QCheckBox* trayIconCheckbox_{nullptr};
    QCheckBox* minimizeToTrayCheckbox_{nullptr};
    QCheckBox* minimizeOnCloseCheckbox_{nullptr};

    // Network settings
    QCheckBox* upnpCheckbox_{nullptr};
    QCheckBox* proxyCheckbox_{nullptr};
    QLineEdit* proxyAddressEdit_{nullptr};
    QSpinBox* proxyPortSpinBox_{nullptr};

    // Mining settings
    QCheckBox* miningCheckbox_{nullptr};
    QSpinBox* miningThreadsSpinBox_{nullptr};

    // Wallet settings
    QCheckBox* spendUnconfirmedCheckbox_{nullptr};
    QCheckBox* coinControlCheckbox_{nullptr};

    // Fee settings
    QSlider* feeTargetSlider_{nullptr};
    QLabel* feeTargetLabel_{nullptr};
    QCheckBox* customFeeCheckbox_{nullptr};
    QDoubleSpinBox* customFeeSpinBox_{nullptr};
    QDoubleSpinBox* maxFeeSpinBox_{nullptr};

    AppSettings originalSettings_;
};

} // namespace gui

#endif // INTCOIN_QT_SETTINGSDIALOG_H
