// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/settings/generalsettingspage.h>
#include <qt/optionsmodel.h>

#include <util/logging.h>

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QVBoxLayout>

namespace gui {

GeneralSettingsPage::GeneralSettingsPage(OptionsModel* model, QWidget* parent)
    : QWidget(parent)
    , m_model(model)
{
    setupUI();
    loadFromModel();
    LOG_DEBUG(logging::Category::WALLET, "GeneralSettingsPage initialized");
}

void GeneralSettingsPage::setupUI()
{
    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setSpacing(16);

    // Startup group
    QGroupBox* startupGroup = new QGroupBox(tr("Startup"), this);
    QVBoxLayout* startupLayout = new QVBoxLayout(startupGroup);

    m_startOnLoginCheck = new QCheckBox(tr("Start INTcoin on system login"), this);
    m_startOnLoginCheck->setToolTip(tr("Automatically start the wallet when you log in to your computer."));
    startupLayout->addWidget(m_startOnLoginCheck);

    m_minimizeToTrayCheck = new QCheckBox(tr("Minimize to system tray"), this);
    m_minimizeToTrayCheck->setToolTip(tr("When minimized, show an icon in the system tray instead of the taskbar."));
    startupLayout->addWidget(m_minimizeToTrayCheck);

    m_minimizeOnCloseCheck = new QCheckBox(tr("Minimize on close"), this);
    m_minimizeOnCloseCheck->setToolTip(tr("When closing the window, minimize to tray instead of exiting."));
    startupLayout->addWidget(m_minimizeOnCloseCheck);

    mainLayout->addWidget(startupGroup);

    // Language group
    QGroupBox* languageGroup = new QGroupBox(tr("Language"), this);
    QFormLayout* languageLayout = new QFormLayout(languageGroup);

    m_languageCombo = new QComboBox(this);
    m_languageCombo->addItem(tr("System default"), "");
    m_languageCombo->addItem("English", "en");
    m_languageCombo->addItem("Deutsch", "de");
    m_languageCombo->addItem("Español", "es");
    m_languageCombo->addItem("Français", "fr");
    m_languageCombo->addItem("日本語", "ja");
    m_languageCombo->addItem("한국어", "ko");
    m_languageCombo->addItem("Português", "pt");
    m_languageCombo->addItem("Русский", "ru");
    m_languageCombo->addItem("中文", "zh");
    m_languageCombo->setToolTip(tr("Select the language for the user interface. Changes require a restart."));
    languageLayout->addRow(tr("User interface language:"), m_languageCombo);

    mainLayout->addWidget(languageGroup);

    // Notifications group
    QGroupBox* notifyGroup = new QGroupBox(tr("Notifications"), this);
    QVBoxLayout* notifyLayout = new QVBoxLayout(notifyGroup);

    m_notificationsCheck = new QCheckBox(tr("Enable desktop notifications"), this);
    m_notificationsCheck->setToolTip(tr("Show desktop notifications for incoming transactions and other events."));
    notifyLayout->addWidget(m_notificationsCheck);

    mainLayout->addWidget(notifyGroup);

    mainLayout->addStretch();
}

void GeneralSettingsPage::loadFromModel()
{
    if (!m_model) return;

    m_startOnLoginCheck->setChecked(m_model->getStartOnLogin());
    m_minimizeToTrayCheck->setChecked(m_model->getMinimizeToTray());
    m_minimizeOnCloseCheck->setChecked(m_model->getMinimizeOnClose());
    m_notificationsCheck->setChecked(m_model->getNotificationsEnabled());

    // Find language in combo
    QString lang = m_model->getLanguage();
    int langIndex = m_languageCombo->findData(lang);
    if (langIndex >= 0) {
        m_languageCombo->setCurrentIndex(langIndex);
    }
}

void GeneralSettingsPage::apply()
{
    if (!m_model) return;

    m_model->setStartOnLogin(m_startOnLoginCheck->isChecked());
    m_model->setMinimizeToTray(m_minimizeToTrayCheck->isChecked());
    m_model->setMinimizeOnClose(m_minimizeOnCloseCheck->isChecked());
    m_model->setNotificationsEnabled(m_notificationsCheck->isChecked());
    m_model->setLanguage(m_languageCombo->currentData().toString());

    LOG_DEBUG(logging::Category::WALLET, "General settings applied");
}

void GeneralSettingsPage::reset()
{
    loadFromModel();
}

} // namespace gui
