// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/settings/displaysettingspage.h>
#include <qt/optionsmodel.h>
#include <qt/unitdisplaytype.h>

#include <util/logging.h>

#include <QComboBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QSpinBox>
#include <QVBoxLayout>

namespace gui {

DisplaySettingsPage::DisplaySettingsPage(OptionsModel* model, QWidget* parent)
    : QWidget(parent)
    , m_model(model)
{
    setupUI();
    loadFromModel();
    LOG_DEBUG(logging::Category::WALLET, "DisplaySettingsPage initialized");
}

void DisplaySettingsPage::setupUI()
{
    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setSpacing(16);

    // Theme group
    QGroupBox* themeGroup = new QGroupBox(tr("Theme"), this);
    QFormLayout* themeLayout = new QFormLayout(themeGroup);

    m_themeCombo = new QComboBox(this);
    m_themeCombo->addItem(tr("System"), "system");
    m_themeCombo->addItem(tr("Light"), "light");
    m_themeCombo->addItem(tr("Dark"), "dark");
    m_themeCombo->setToolTip(tr("Select the color theme for the wallet interface."));
    themeLayout->addRow(tr("Color theme:"), m_themeCombo);

    mainLayout->addWidget(themeGroup);

    // Units group
    QGroupBox* unitsGroup = new QGroupBox(tr("Units"), this);
    QFormLayout* unitsLayout = new QFormLayout(unitsGroup);

    m_unitCombo = new QComboBox(this);
    m_unitCombo->addItem("INT", static_cast<int>(UnitDisplayType::INT));
    m_unitCombo->addItem("mINT (milliINT)", static_cast<int>(UnitDisplayType::mINT));
    m_unitCombo->addItem(QString::fromUtf8("\xCE\xBCINT (microINT)"), static_cast<int>(UnitDisplayType::uINT));
    m_unitCombo->addItem("Base units", static_cast<int>(UnitDisplayType::BaseUnits));
    m_unitCombo->setToolTip(tr("Select the unit to display amounts in."));
    unitsLayout->addRow(tr("Display unit:"), m_unitCombo);

    m_decimalsSpin = new QSpinBox(this);
    m_decimalsSpin->setRange(0, 4);
    m_decimalsSpin->setToolTip(tr("Number of decimal places to show (0-4)."));
    unitsLayout->addRow(tr("Decimal places:"), m_decimalsSpin);

    mainLayout->addWidget(unitsGroup);

    // Preview
    QGroupBox* previewGroup = new QGroupBox(tr("Preview"), this);
    QVBoxLayout* previewLayout = new QVBoxLayout(previewGroup);

    QLabel* previewLabel = new QLabel(
        tr("Example: 1,234.5678 INT = 1,234,567.8 mINT = 1,234,567,800 base units"),
        this);
    previewLabel->setWordWrap(true);
    previewLayout->addWidget(previewLabel);

    mainLayout->addWidget(previewGroup);

    mainLayout->addStretch();
}

void DisplaySettingsPage::loadFromModel()
{
    if (!m_model) return;

    // Theme
    QString theme = m_model->getTheme();
    int themeIndex = m_themeCombo->findData(theme);
    if (themeIndex >= 0) {
        m_themeCombo->setCurrentIndex(themeIndex);
    }

    // Unit
    int unitIndex = m_unitCombo->findData(static_cast<int>(m_model->getDisplayUnit()));
    if (unitIndex >= 0) {
        m_unitCombo->setCurrentIndex(unitIndex);
    }

    // Decimals
    m_decimalsSpin->setValue(m_model->getDecimalPlaces());
}

void DisplaySettingsPage::apply()
{
    if (!m_model) return;

    m_model->setTheme(m_themeCombo->currentData().toString());
    m_model->setDisplayUnit(static_cast<UnitDisplayType>(m_unitCombo->currentData().toInt()));
    m_model->setDecimalPlaces(m_decimalsSpin->value());

    LOG_DEBUG(logging::Category::WALLET, "Display settings applied");
}

void DisplaySettingsPage::reset()
{
    loadFromModel();
}

} // namespace gui
