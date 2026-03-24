// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <qt/optionsmodel.h>
#include <qt/intcoinamount.h>

OptionsModel::OptionsModel(QObject* parent)
    : QAbstractListModel(parent)
    , m_settings("INTcoin", "INTcoin-Qt")
{
    Init();
}

OptionsModel::~OptionsModel() = default;

void OptionsModel::Init()
{
    // Load settings from storage
    m_startAtStartup = m_settings.value("fStartAtStartup", false).toBool();
    m_hideTrayIcon = m_settings.value("fHideTrayIcon", false).toBool();
    m_minimizeToTray = m_settings.value("fMinimizeToTray", false).toBool();
    m_minimizeOnClose = m_settings.value("fMinimizeOnClose", false).toBool();
    m_proxyUse = m_settings.value("fProxyUse", false).toBool();
    m_proxyIP = m_settings.value("addrProxy", "127.0.0.1").toString();
    m_proxyPort = m_settings.value("nProxyPort", 9050).toUInt();
    m_proxyUseTor = m_settings.value("fProxyUseTor", false).toBool();
    m_displayUnit = static_cast<UnitDisplayType>(
        m_settings.value("nDisplayUnit", static_cast<int>(UnitDisplayType::INT)).toInt());
    m_thirdPartyTxUrls = m_settings.value("strThirdPartyTxUrls", "").toString();
    m_language = m_settings.value("strLanguage", "").toString();
    m_coinControlFeatures = m_settings.value("fCoinControlFeatures", false).toBool();
    m_subFeeFromAmount = m_settings.value("fSubFeeFromAmount", false).toBool();
    m_threadsScriptVerif = m_settings.value("nThreadsScriptVerif", 0).toInt();
    m_spendZeroConfChange = m_settings.value("fSpendZeroConfChange", true).toBool();
    m_externalSignerPath = m_settings.value("strExternalSignerPath", "").toString();
    m_enablePSBTControls = m_settings.value("fEnablePSBTControls", false).toBool();
    m_maskValues = m_settings.value("fMaskValues", false).toBool();

    // Fee options
    m_confirmTarget = m_settings.value("nConfirmTarget", 6).toInt();
    m_payTxFee = m_settings.value("nPayTxFee", 0).toLongLong();
    m_maxTxFee = m_settings.value("nMaxTxFee", 10000000).toLongLong();  // 1000 INT default max
}

void OptionsModel::Reset()
{
    // Clear all settings
    m_settings.clear();

    // Reset to defaults
    m_startAtStartup = false;
    m_hideTrayIcon = false;
    m_minimizeToTray = false;
    m_minimizeOnClose = false;
    m_proxyUse = false;
    m_proxyIP = "127.0.0.1";
    m_proxyPort = 9050;
    m_proxyUseTor = false;
    m_displayUnit = UnitDisplayType::INT;
    m_thirdPartyTxUrls.clear();
    m_language.clear();
    m_coinControlFeatures = false;
    m_subFeeFromAmount = false;
    m_threadsScriptVerif = 0;
    m_spendZeroConfChange = true;
    m_externalSignerPath.clear();
    m_enablePSBTControls = false;
    m_maskValues = false;

    // Fee options
    m_confirmTarget = 6;
    m_payTxFee = 0;
    m_maxTxFee = 10000000;

    Q_EMIT settingsChanged();
}

int OptionsModel::rowCount(const QModelIndex& parent) const
{
    Q_UNUSED(parent);
    return OptionIDRowCount;
}

QVariant OptionsModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid()) return QVariant();

    if (role != Qt::EditRole && role != Qt::DisplayRole) {
        return QVariant();
    }

    switch (static_cast<OptionID>(index.row())) {
    case StartAtStartup:
        return m_startAtStartup;
    case HideTrayIcon:
        return m_hideTrayIcon;
    case MinimizeToTray:
        return m_minimizeToTray;
    case MinimizeOnClose:
        return m_minimizeOnClose;
    case ProxyUse:
        return m_proxyUse;
    case ProxyIP:
        return m_proxyIP;
    case ProxyPort:
        return m_proxyPort;
    case ProxyUseTor:
        return m_proxyUseTor;
    case DisplayUnit:
        return static_cast<int>(m_displayUnit);
    case ThirdPartyTxUrls:
        return m_thirdPartyTxUrls;
    case Language:
        return m_language;
    case CoinControlFeatures:
        return m_coinControlFeatures;
    case SubFeeFromAmount:
        return m_subFeeFromAmount;
    case ThreadsScriptVerif:
        return m_threadsScriptVerif;
    case SpendZeroConfChange:
        return m_spendZeroConfChange;
    case ExternalSignerPath:
        return m_externalSignerPath;
    case EnablePSBTControls:
        return m_enablePSBTControls;
    case MaskValues:
        return m_maskValues;
    case ConfirmTarget:
        return m_confirmTarget;
    case PayTxFee:
        return QVariant::fromValue(m_payTxFee);
    case MaxTxFee:
        return QVariant::fromValue(m_maxTxFee);
    default:
        return QVariant();
    }
}

bool OptionsModel::setData(const QModelIndex& index, const QVariant& value, int role)
{
    if (!index.isValid() || role != Qt::EditRole) {
        return false;
    }

    bool changed = false;
    auto optionId = static_cast<OptionID>(index.row());

    switch (optionId) {
    case StartAtStartup:
        if (m_startAtStartup != value.toBool()) {
            m_startAtStartup = value.toBool();
            m_settings.setValue("fStartAtStartup", m_startAtStartup);
            changed = true;
        }
        break;
    case HideTrayIcon:
        if (m_hideTrayIcon != value.toBool()) {
            m_hideTrayIcon = value.toBool();
            m_settings.setValue("fHideTrayIcon", m_hideTrayIcon);
            Q_EMIT hideTrayIconChanged(m_hideTrayIcon);
            changed = true;
        }
        break;
    case MinimizeToTray:
        if (m_minimizeToTray != value.toBool()) {
            m_minimizeToTray = value.toBool();
            m_settings.setValue("fMinimizeToTray", m_minimizeToTray);
            changed = true;
        }
        break;
    case MinimizeOnClose:
        if (m_minimizeOnClose != value.toBool()) {
            m_minimizeOnClose = value.toBool();
            m_settings.setValue("fMinimizeOnClose", m_minimizeOnClose);
            changed = true;
        }
        break;
    case ProxyUse:
        if (m_proxyUse != value.toBool()) {
            m_proxyUse = value.toBool();
            m_settings.setValue("fProxyUse", m_proxyUse);
            changed = true;
        }
        break;
    case ProxyIP:
        if (m_proxyIP != value.toString()) {
            m_proxyIP = value.toString();
            m_settings.setValue("addrProxy", m_proxyIP);
            changed = true;
        }
        break;
    case ProxyPort:
        if (m_proxyPort != value.toUInt()) {
            m_proxyPort = value.toUInt();
            m_settings.setValue("nProxyPort", m_proxyPort);
            changed = true;
        }
        break;
    case ProxyUseTor:
        if (m_proxyUseTor != value.toBool()) {
            m_proxyUseTor = value.toBool();
            m_settings.setValue("fProxyUseTor", m_proxyUseTor);
            changed = true;
        }
        break;
    case DisplayUnit:
        if (static_cast<int>(m_displayUnit) != value.toInt()) {
            m_displayUnit = static_cast<UnitDisplayType>(value.toInt());
            m_settings.setValue("nDisplayUnit", static_cast<int>(m_displayUnit));
            Q_EMIT displayUnitChanged(m_displayUnit);
            changed = true;
        }
        break;
    case ThirdPartyTxUrls:
        if (m_thirdPartyTxUrls != value.toString()) {
            m_thirdPartyTxUrls = value.toString();
            m_settings.setValue("strThirdPartyTxUrls", m_thirdPartyTxUrls);
            changed = true;
        }
        break;
    case Language:
        if (m_language != value.toString()) {
            m_language = value.toString();
            m_settings.setValue("strLanguage", m_language);
            changed = true;
        }
        break;
    case CoinControlFeatures:
        if (m_coinControlFeatures != value.toBool()) {
            m_coinControlFeatures = value.toBool();
            m_settings.setValue("fCoinControlFeatures", m_coinControlFeatures);
            Q_EMIT coinControlFeaturesChanged(m_coinControlFeatures);
            changed = true;
        }
        break;
    case SubFeeFromAmount:
        if (m_subFeeFromAmount != value.toBool()) {
            m_subFeeFromAmount = value.toBool();
            m_settings.setValue("fSubFeeFromAmount", m_subFeeFromAmount);
            changed = true;
        }
        break;
    case ThreadsScriptVerif:
        if (m_threadsScriptVerif != value.toInt()) {
            m_threadsScriptVerif = value.toInt();
            m_settings.setValue("nThreadsScriptVerif", m_threadsScriptVerif);
            changed = true;
        }
        break;
    case SpendZeroConfChange:
        if (m_spendZeroConfChange != value.toBool()) {
            m_spendZeroConfChange = value.toBool();
            m_settings.setValue("fSpendZeroConfChange", m_spendZeroConfChange);
            changed = true;
        }
        break;
    case ExternalSignerPath:
        if (m_externalSignerPath != value.toString()) {
            m_externalSignerPath = value.toString();
            m_settings.setValue("strExternalSignerPath", m_externalSignerPath);
            changed = true;
        }
        break;
    case EnablePSBTControls:
        if (m_enablePSBTControls != value.toBool()) {
            m_enablePSBTControls = value.toBool();
            m_settings.setValue("fEnablePSBTControls", m_enablePSBTControls);
            changed = true;
        }
        break;
    case MaskValues:
        if (m_maskValues != value.toBool()) {
            m_maskValues = value.toBool();
            m_settings.setValue("fMaskValues", m_maskValues);
            Q_EMIT maskValuesChanged(m_maskValues);
            changed = true;
        }
        break;
    case ConfirmTarget:
        {
            int newTarget = qBound(2, value.toInt(), 144);  // Clamp to valid range
            if (m_confirmTarget != newTarget) {
                m_confirmTarget = newTarget;
                m_settings.setValue("nConfirmTarget", m_confirmTarget);
                Q_EMIT feeSettingsChanged();
                changed = true;
            }
        }
        break;
    case PayTxFee:
        {
            // Validate fee is non-negative and reasonable (max 1000 INT = 10,000,000 base units)
            constexpr int64_t MAX_CUSTOM_FEE = 10000000LL;  // 1000 INT
            int64_t newFee = qBound(0LL, value.toLongLong(), MAX_CUSTOM_FEE);
            if (m_payTxFee != newFee) {
                m_payTxFee = newFee;
                m_settings.setValue("nPayTxFee", static_cast<qlonglong>(m_payTxFee));
                Q_EMIT feeSettingsChanged();
                changed = true;
            }
        }
        break;
    case MaxTxFee:
        {
            // Validate max fee is between 0.1 INT and 10,000 INT
            constexpr int64_t MIN_MAX_FEE = 1000LL;       // 0.1 INT minimum
            constexpr int64_t MAX_MAX_FEE = 100000000LL;  // 10,000 INT maximum
            int64_t newMaxFee = qBound(MIN_MAX_FEE, value.toLongLong(), MAX_MAX_FEE);
            if (m_maxTxFee != newMaxFee) {
                m_maxTxFee = newMaxFee;
                m_settings.setValue("nMaxTxFee", static_cast<qlonglong>(m_maxTxFee));
                Q_EMIT feeSettingsChanged();
                changed = true;
            }
        }
        break;
    default:
        break;
    }

    if (changed) {
        Q_EMIT dataChanged(index, index, {role});
        Q_EMIT settingsChanged();
    }

    return changed;
}

Qt::ItemFlags OptionsModel::flags(const QModelIndex& index) const
{
    if (!index.isValid()) return Qt::NoItemFlags;
    return Qt::ItemIsSelectable | Qt::ItemIsEnabled | Qt::ItemIsEditable;
}

void OptionsModel::setDisplayUnit(UnitDisplayType unit)
{
    QModelIndex idx = index(DisplayUnit);
    setData(idx, static_cast<int>(unit), Qt::EditRole);
}

void OptionsModel::setConfirmTarget(int target)
{
    QModelIndex idx = index(ConfirmTarget);
    setData(idx, target, Qt::EditRole);
}

void OptionsModel::setPayTxFee(int64_t fee)
{
    QModelIndex idx = index(PayTxFee);
    setData(idx, QVariant::fromValue(fee), Qt::EditRole);
}

void OptionsModel::setMaxTxFee(int64_t maxFee)
{
    QModelIndex idx = index(MaxTxFee);
    setData(idx, QVariant::fromValue(maxFee), Qt::EditRole);
}

bool OptionsModel::getProxySettings(QString& proxyIP, quint16& proxyPort) const
{
    if (!m_proxyUse) return false;
    proxyIP = m_proxyIP;
    proxyPort = m_proxyPort;
    return true;
}

void OptionsModel::addOverriddenOption(const QString& option)
{
    Q_UNUSED(option);
    // Track command-line overridden options for UI display
}

QString OptionsModel::getOverriddenByCommandLine() const
{
    return QString();
}
