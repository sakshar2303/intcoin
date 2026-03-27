// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_OPTIONSMODEL_H
#define INTCOIN_QT_OPTIONSMODEL_H

#include <qt/unitdisplaytype.h>

#include <QObject>
#include <QString>

class QSettings;

namespace gui {

/**
 * Options/settings model.
 *
 * Provides Qt-friendly access to application settings with
 * persistence via QSettings.
 */
class OptionsModel : public QObject
{
    Q_OBJECT

public:
    explicit OptionsModel(QObject* parent = nullptr);
    ~OptionsModel() override;

    // =========================================================================
    // General Settings
    // =========================================================================

    /** Start wallet on system login */
    bool getStartOnLogin() const { return m_startOnLogin; }
    void setStartOnLogin(bool value);

    /** Minimize to system tray instead of closing */
    bool getMinimizeToTray() const { return m_minimizeToTray; }
    void setMinimizeToTray(bool value);

    /** Minimize to tray on close */
    bool getMinimizeOnClose() const { return m_minimizeOnClose; }
    void setMinimizeOnClose(bool value);

    /** Interface language (empty = system default) */
    QString getLanguage() const { return m_language; }
    void setLanguage(const QString& value);

    /** Enable desktop notifications */
    bool getNotificationsEnabled() const { return m_notificationsEnabled; }
    void setNotificationsEnabled(bool value);

    // =========================================================================
    // Network Settings
    // =========================================================================

    /** Enable NAT traversal (PCP/NAT-PMP) */
    bool getNATEnabled() const { return m_natEnabled; }
    void setNATEnabled(bool value);

    /** Maximum peer connections */
    int getMaxConnections() const { return m_maxConnections; }
    void setMaxConnections(int value);

    /** Use proxy for connections */
    bool getProxyEnabled() const { return m_proxyEnabled; }
    void setProxyEnabled(bool value);

    /** Proxy address (host:port) */
    QString getProxyAddress() const { return m_proxyAddress; }
    void setProxyAddress(const QString& value);

    /** Enable Tor */
    bool getTorEnabled() const { return m_torEnabled; }
    void setTorEnabled(bool value);

    /** Enable I2P */
    bool getI2PEnabled() const { return m_i2pEnabled; }
    void setI2PEnabled(bool value);

    // =========================================================================
    // Wallet Settings
    // =========================================================================

    /** Default fee rate (sat/vB) */
    int getDefaultFeeRate() const { return m_defaultFeeRate; }
    void setDefaultFeeRate(int value);

    /** Enable coin control features */
    bool getCoinControlEnabled() const { return m_coinControlEnabled; }
    void setCoinControlEnabled(bool value);

    /** Allow spending unconfirmed change */
    bool getSpendUnconfirmedChange() const { return m_spendUnconfirmedChange; }
    void setSpendUnconfirmedChange(bool value);

    /** Enable RBF by default for new transactions */
    bool getEnableRBF() const { return m_enableRBF; }
    void setEnableRBF(bool value);

    // =========================================================================
    // Display Settings
    // =========================================================================

    /** Display unit (INT, mINT, etc.) */
    UnitDisplayType getDisplayUnit() const { return m_displayUnit; }
    void setDisplayUnit(UnitDisplayType value);

    /** Theme (Light, Dark, System) */
    QString getTheme() const { return m_theme; }
    void setTheme(const QString& value);

    /** Number of decimal places to display */
    int getDecimalPlaces() const { return m_decimalPlaces; }
    void setDecimalPlaces(int value);

    // =========================================================================
    // Persistence
    // =========================================================================

    /** Load settings from storage */
    void load();

    /** Save settings to storage */
    void save();

    /** Reset all settings to defaults */
    void resetToDefaults();

Q_SIGNALS:
    /** Emitted when any setting changes */
    void settingChanged(const QString& key);

    /** Emitted when display unit changes */
    void displayUnitChanged(UnitDisplayType unit);

    /** Emitted when theme changes */
    void themeChanged(const QString& theme);

private:
    void init();

    // General
    bool m_startOnLogin{false};
    bool m_minimizeToTray{false};
    bool m_minimizeOnClose{false};
    QString m_language;
    bool m_notificationsEnabled{true};

    // Network
    bool m_natEnabled{true};
    int m_maxConnections{125};
    bool m_proxyEnabled{false};
    QString m_proxyAddress;
    bool m_torEnabled{false};
    bool m_i2pEnabled{false};

    // Wallet
    int m_defaultFeeRate{10};  // sat/vB
    bool m_coinControlEnabled{false};
    bool m_spendUnconfirmedChange{true};
    bool m_enableRBF{true};

    // Display
    UnitDisplayType m_displayUnit{UnitDisplayType::INT};
    QString m_theme{"system"};
    int m_decimalPlaces{4};
};

/** Get the global options model instance */
OptionsModel& GetOptionsModel();

} // namespace gui

#endif // INTCOIN_QT_OPTIONSMODEL_H
