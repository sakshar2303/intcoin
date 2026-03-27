// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/optionsmodel.h>
#include <qt/guiconstants.h>

#include <util/logging.h>

#include <QSettings>

namespace gui {

// Settings keys
namespace keys {
    // General
    constexpr const char* START_ON_LOGIN = "general/startOnLogin";
    constexpr const char* MINIMIZE_TO_TRAY = "general/minimizeToTray";
    constexpr const char* MINIMIZE_ON_CLOSE = "general/minimizeOnClose";
    constexpr const char* LANGUAGE = "general/language";
    constexpr const char* NOTIFICATIONS = "general/notifications";

    // Network
    constexpr const char* NAT_ENABLED = "network/natEnabled";
    constexpr const char* MAX_CONNECTIONS = "network/maxConnections";
    constexpr const char* PROXY_ENABLED = "network/proxyEnabled";
    constexpr const char* PROXY_ADDRESS = "network/proxyAddress";
    constexpr const char* TOR_ENABLED = "network/torEnabled";
    constexpr const char* I2P_ENABLED = "network/i2pEnabled";

    // Wallet
    constexpr const char* DEFAULT_FEE_RATE = "wallet/defaultFeeRate";
    constexpr const char* COIN_CONTROL = "wallet/coinControl";
    constexpr const char* SPEND_UNCONFIRMED = "wallet/spendUnconfirmed";
    constexpr const char* ENABLE_RBF = "wallet/enableRBF";

    // Display
    constexpr const char* DISPLAY_UNIT = "display/unit";
    constexpr const char* THEME = "display/theme";
    constexpr const char* DECIMAL_PLACES = "display/decimals";
}

static OptionsModel* g_optionsModel = nullptr;

OptionsModel::OptionsModel(QObject* parent)
    : QObject(parent)
{
    init();
    load();
    LOG_DEBUG(logging::Category::WALLET, "OptionsModel initialized");
}

OptionsModel::~OptionsModel()
{
    save();
}

void OptionsModel::init()
{
    // Set default values (already done in header, but explicit here for clarity)
    m_startOnLogin = false;
    m_minimizeToTray = false;
    m_minimizeOnClose = false;
    m_language = QString();
    m_notificationsEnabled = true;

    m_natEnabled = true;
    m_maxConnections = 125;
    m_proxyEnabled = false;
    m_proxyAddress = QString();
    m_torEnabled = false;
    m_i2pEnabled = false;

    m_defaultFeeRate = 10;
    m_coinControlEnabled = false;
    m_spendUnconfirmedChange = true;
    m_enableRBF = true;

    m_displayUnit = UnitDisplayType::INT;
    m_theme = "system";
    m_decimalPlaces = 4;
}

void OptionsModel::load()
{
    QSettings settings(ORG_NAME, APP_NAME);

    // General
    m_startOnLogin = settings.value(keys::START_ON_LOGIN, m_startOnLogin).toBool();
    m_minimizeToTray = settings.value(keys::MINIMIZE_TO_TRAY, m_minimizeToTray).toBool();
    m_minimizeOnClose = settings.value(keys::MINIMIZE_ON_CLOSE, m_minimizeOnClose).toBool();
    m_language = settings.value(keys::LANGUAGE, m_language).toString();
    m_notificationsEnabled = settings.value(keys::NOTIFICATIONS, m_notificationsEnabled).toBool();

    // Network
    m_natEnabled = settings.value(keys::NAT_ENABLED, m_natEnabled).toBool();
    m_maxConnections = settings.value(keys::MAX_CONNECTIONS, m_maxConnections).toInt();
    m_proxyEnabled = settings.value(keys::PROXY_ENABLED, m_proxyEnabled).toBool();
    m_proxyAddress = settings.value(keys::PROXY_ADDRESS, m_proxyAddress).toString();
    m_torEnabled = settings.value(keys::TOR_ENABLED, m_torEnabled).toBool();
    m_i2pEnabled = settings.value(keys::I2P_ENABLED, m_i2pEnabled).toBool();

    // Wallet
    m_defaultFeeRate = settings.value(keys::DEFAULT_FEE_RATE, m_defaultFeeRate).toInt();
    m_coinControlEnabled = settings.value(keys::COIN_CONTROL, m_coinControlEnabled).toBool();
    m_spendUnconfirmedChange = settings.value(keys::SPEND_UNCONFIRMED, m_spendUnconfirmedChange).toBool();
    m_enableRBF = settings.value(keys::ENABLE_RBF, m_enableRBF).toBool();

    // Display
    m_displayUnit = static_cast<UnitDisplayType>(
        settings.value(keys::DISPLAY_UNIT, static_cast<int>(m_displayUnit)).toInt());
    m_theme = settings.value(keys::THEME, m_theme).toString();
    m_decimalPlaces = settings.value(keys::DECIMAL_PLACES, m_decimalPlaces).toInt();

    LOG_DEBUG(logging::Category::WALLET, "Settings loaded from storage");
}

void OptionsModel::save()
{
    QSettings settings(ORG_NAME, APP_NAME);

    // General
    settings.setValue(keys::START_ON_LOGIN, m_startOnLogin);
    settings.setValue(keys::MINIMIZE_TO_TRAY, m_minimizeToTray);
    settings.setValue(keys::MINIMIZE_ON_CLOSE, m_minimizeOnClose);
    settings.setValue(keys::LANGUAGE, m_language);
    settings.setValue(keys::NOTIFICATIONS, m_notificationsEnabled);

    // Network
    settings.setValue(keys::NAT_ENABLED, m_natEnabled);
    settings.setValue(keys::MAX_CONNECTIONS, m_maxConnections);
    settings.setValue(keys::PROXY_ENABLED, m_proxyEnabled);
    settings.setValue(keys::PROXY_ADDRESS, m_proxyAddress);
    settings.setValue(keys::TOR_ENABLED, m_torEnabled);
    settings.setValue(keys::I2P_ENABLED, m_i2pEnabled);

    // Wallet
    settings.setValue(keys::DEFAULT_FEE_RATE, m_defaultFeeRate);
    settings.setValue(keys::COIN_CONTROL, m_coinControlEnabled);
    settings.setValue(keys::SPEND_UNCONFIRMED, m_spendUnconfirmedChange);
    settings.setValue(keys::ENABLE_RBF, m_enableRBF);

    // Display
    settings.setValue(keys::DISPLAY_UNIT, static_cast<int>(m_displayUnit));
    settings.setValue(keys::THEME, m_theme);
    settings.setValue(keys::DECIMAL_PLACES, m_decimalPlaces);

    settings.sync();
    LOG_DEBUG(logging::Category::WALLET, "Settings saved to storage");
}

void OptionsModel::resetToDefaults()
{
    LOG_INFO(logging::Category::WALLET, "Resetting all settings to defaults");
    init();
    save();
    Q_EMIT settingChanged("all");
}

// Setters with change notification

void OptionsModel::setStartOnLogin(bool value)
{
    if (m_startOnLogin != value) {
        m_startOnLogin = value;
        LOG_DEBUG(logging::Category::WALLET,
            logging::FormatLogMessage("Setting changed: startOnLogin = %s", value ? "true" : "false"));
        Q_EMIT settingChanged(keys::START_ON_LOGIN);
    }
}

void OptionsModel::setMinimizeToTray(bool value)
{
    if (m_minimizeToTray != value) {
        m_minimizeToTray = value;
        Q_EMIT settingChanged(keys::MINIMIZE_TO_TRAY);
    }
}

void OptionsModel::setMinimizeOnClose(bool value)
{
    if (m_minimizeOnClose != value) {
        m_minimizeOnClose = value;
        Q_EMIT settingChanged(keys::MINIMIZE_ON_CLOSE);
    }
}

void OptionsModel::setLanguage(const QString& value)
{
    if (m_language != value) {
        m_language = value;
        LOG_DEBUG(logging::Category::WALLET,
            logging::FormatLogMessage("Setting changed: language = %s", value.toStdString().c_str()));
        Q_EMIT settingChanged(keys::LANGUAGE);
    }
}

void OptionsModel::setNotificationsEnabled(bool value)
{
    if (m_notificationsEnabled != value) {
        m_notificationsEnabled = value;
        Q_EMIT settingChanged(keys::NOTIFICATIONS);
    }
}

void OptionsModel::setNATEnabled(bool value)
{
    if (m_natEnabled != value) {
        m_natEnabled = value;
        LOG_DEBUG(logging::Category::NET,
            logging::FormatLogMessage("Setting changed: natEnabled = %s", value ? "true" : "false"));
        Q_EMIT settingChanged(keys::NAT_ENABLED);
    }
}

void OptionsModel::setMaxConnections(int value)
{
    value = qBound(1, value, 125);
    if (m_maxConnections != value) {
        m_maxConnections = value;
        LOG_DEBUG(logging::Category::NET,
            logging::FormatLogMessage("Setting changed: maxConnections = %d", value));
        Q_EMIT settingChanged(keys::MAX_CONNECTIONS);
    }
}

void OptionsModel::setProxyEnabled(bool value)
{
    if (m_proxyEnabled != value) {
        m_proxyEnabled = value;
        LOG_DEBUG(logging::Category::NET,
            logging::FormatLogMessage("Setting changed: proxyEnabled = %s", value ? "true" : "false"));
        Q_EMIT settingChanged(keys::PROXY_ENABLED);
    }
}

void OptionsModel::setProxyAddress(const QString& value)
{
    if (m_proxyAddress != value) {
        m_proxyAddress = value;
        LOG_DEBUG(logging::Category::NET,
            logging::FormatLogMessage("Setting changed: proxyAddress = %s", value.toStdString().c_str()));
        Q_EMIT settingChanged(keys::PROXY_ADDRESS);
    }
}

void OptionsModel::setTorEnabled(bool value)
{
    if (m_torEnabled != value) {
        m_torEnabled = value;
        LOG_DEBUG(logging::Category::NET,
            logging::FormatLogMessage("Setting changed: torEnabled = %s", value ? "true" : "false"));
        Q_EMIT settingChanged(keys::TOR_ENABLED);
    }
}

void OptionsModel::setI2PEnabled(bool value)
{
    if (m_i2pEnabled != value) {
        m_i2pEnabled = value;
        LOG_DEBUG(logging::Category::NET,
            logging::FormatLogMessage("Setting changed: i2pEnabled = %s", value ? "true" : "false"));
        Q_EMIT settingChanged(keys::I2P_ENABLED);
    }
}

void OptionsModel::setDefaultFeeRate(int value)
{
    value = qBound(1, value, 10000);
    if (m_defaultFeeRate != value) {
        m_defaultFeeRate = value;
        LOG_DEBUG(logging::Category::WALLET,
            logging::FormatLogMessage("Setting changed: defaultFeeRate = %d int/vB", value));
        Q_EMIT settingChanged(keys::DEFAULT_FEE_RATE);
    }
}

void OptionsModel::setCoinControlEnabled(bool value)
{
    if (m_coinControlEnabled != value) {
        m_coinControlEnabled = value;
        Q_EMIT settingChanged(keys::COIN_CONTROL);
    }
}

void OptionsModel::setSpendUnconfirmedChange(bool value)
{
    if (m_spendUnconfirmedChange != value) {
        m_spendUnconfirmedChange = value;
        Q_EMIT settingChanged(keys::SPEND_UNCONFIRMED);
    }
}

void OptionsModel::setEnableRBF(bool value)
{
    if (m_enableRBF != value) {
        m_enableRBF = value;
        Q_EMIT settingChanged(keys::ENABLE_RBF);
    }
}

void OptionsModel::setDisplayUnit(UnitDisplayType value)
{
    if (m_displayUnit != value) {
        m_displayUnit = value;
        LOG_DEBUG(logging::Category::WALLET,
            logging::FormatLogMessage("Setting changed: displayUnit = %d", static_cast<int>(value)));
        Q_EMIT settingChanged(keys::DISPLAY_UNIT);
        Q_EMIT displayUnitChanged(value);
    }
}

void OptionsModel::setTheme(const QString& value)
{
    if (m_theme != value) {
        m_theme = value;
        LOG_DEBUG(logging::Category::WALLET,
            logging::FormatLogMessage("Setting changed: theme = %s", value.toStdString().c_str()));
        Q_EMIT settingChanged(keys::THEME);
        Q_EMIT themeChanged(value);
    }
}

void OptionsModel::setDecimalPlaces(int value)
{
    value = qBound(0, value, 4);
    if (m_decimalPlaces != value) {
        m_decimalPlaces = value;
        Q_EMIT settingChanged(keys::DECIMAL_PLACES);
    }
}

OptionsModel& GetOptionsModel()
{
    if (!g_optionsModel) {
        g_optionsModel = new OptionsModel();
    }
    return *g_optionsModel;
}

} // namespace gui
