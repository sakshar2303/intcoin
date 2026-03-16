// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_OPTIONSMODEL_H
#define INTCOIN_QT_OPTIONSMODEL_H

#include <qt/unitdisplaytype.h>

using gui::UnitDisplayType;

#include <QAbstractListModel>
#include <QSettings>
#include <QString>

#include <cstdint>

/**
 * Options model for application settings.
 *
 * Provides persistent storage and Qt model interface for user preferences.
 * Settings are stored using QSettings (platform-appropriate location).
 */
class OptionsModel : public QAbstractListModel
{
    Q_OBJECT

public:
    explicit OptionsModel(QObject* parent = nullptr);
    ~OptionsModel();

    /**
     * Option identifiers for the model.
     */
    enum OptionID {
        StartAtStartup,         // Start application at system startup
        HideTrayIcon,           // Hide system tray icon
        MinimizeToTray,         // Minimize to tray instead of taskbar
        MinimizeOnClose,        // Minimize on close instead of exit
        ProxyUse,               // Use SOCKS5 proxy
        ProxyIP,                // Proxy IP address
        ProxyPort,              // Proxy port
        ProxyUseTor,            // Use Tor proxy for .onion addresses
        DisplayUnit,            // Display unit (INT, mINT, uINT)
        ThirdPartyTxUrls,       // Third-party transaction URLs
        Language,               // Interface language
        FontForMoney,           // Font for displaying monetary values
        CoinControlFeatures,    // Enable coin control features
        SubFeeFromAmount,       // Subtract fee from amount by default
        ThreadsScriptVerif,     // Number of script verification threads
        SpendZeroConfChange,    // Spend unconfirmed change
        ExternalSignerPath,     // Path to external signer
        EnablePSBTControls,     // Enable PSBT controls
        MaskValues,             // Mask sensitive values in UI
        OptionIDRowCount
    };

    // QAbstractListModel interface
    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    bool setData(const QModelIndex& index, const QVariant& value, int role = Qt::EditRole) override;
    Qt::ItemFlags flags(const QModelIndex& index) const override;

    // =========================================================================
    // Option Accessors
    // =========================================================================

    /**
     * Get display unit.
     */
    UnitDisplayType getDisplayUnit() const { return m_displayUnit; }

    /**
     * Set display unit.
     */
    void setDisplayUnit(UnitDisplayType unit);

    /**
     * Check if minimize to tray is enabled.
     */
    bool getMinimizeToTray() const { return m_minimizeToTray; }

    /**
     * Check if minimize on close is enabled.
     */
    bool getMinimizeOnClose() const { return m_minimizeOnClose; }

    /**
     * Check if coin control is enabled.
     */
    bool getCoinControlFeatures() const { return m_coinControlFeatures; }

    /**
     * Check if tray icon is hidden.
     */
    bool getHideTrayIcon() const { return m_hideTrayIcon; }

    /**
     * Get proxy settings.
     */
    bool getProxySettings(QString& proxyIP, quint16& proxyPort) const;

    /**
     * Check if proxy is enabled.
     */
    bool isProxyEnabled() const { return m_proxyUse; }

    /**
     * Get interface language.
     */
    QString getLanguage() const { return m_language; }

    /**
     * Get third-party transaction URLs.
     */
    QString getThirdPartyTxUrls() const { return m_thirdPartyTxUrls; }

    /**
     * Check if values should be masked.
     */
    bool getMaskValues() const { return m_maskValues; }

    /**
     * Get number of script verification threads.
     */
    int getThreadsScriptVerif() const { return m_threadsScriptVerif; }

    /**
     * Check if spending unconfirmed change is allowed.
     */
    bool getSpendZeroConfChange() const { return m_spendZeroConfChange; }

    /**
     * Initialize settings from stored values.
     */
    void Init();

    /**
     * Reset all settings to defaults.
     */
    void Reset();

Q_SIGNALS:
    /**
     * Emitted when display unit changes.
     */
    void displayUnitChanged(UnitDisplayType unit);

    /**
     * Emitted when coin control features setting changes.
     */
    void coinControlFeaturesChanged(bool enabled);

    /**
     * Emitted when hide tray icon setting changes.
     */
    void hideTrayIconChanged(bool hidden);

    /**
     * Emitted when mask values setting changes.
     */
    void maskValuesChanged(bool mask);

    /**
     * Emitted when any setting changes.
     */
    void settingsChanged();

private:
    // Settings storage
    QSettings m_settings;

    // Cached values
    bool m_startAtStartup{false};
    bool m_hideTrayIcon{false};
    bool m_minimizeToTray{false};
    bool m_minimizeOnClose{false};
    bool m_proxyUse{false};
    QString m_proxyIP{"127.0.0.1"};
    quint16 m_proxyPort{9050};
    bool m_proxyUseTor{false};
    UnitDisplayType m_displayUnit{UnitDisplayType::INT};
    QString m_thirdPartyTxUrls;
    QString m_language;
    bool m_coinControlFeatures{false};
    bool m_subFeeFromAmount{false};
    int m_threadsScriptVerif{0};
    bool m_spendZeroConfChange{true};
    QString m_externalSignerPath;
    bool m_enablePSBTControls{false};
    bool m_maskValues{false};

    void addOverriddenOption(const QString& option);
    QString getOverriddenByCommandLine() const;
};

#endif // INTCOIN_QT_OPTIONSMODEL_H
