// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/dialogs/settingsdialog.h>
#include <qt/settings/generalsettingspage.h>
#include <qt/settings/networksettingspage.h>
#include <qt/settings/walletsettingspage.h>
#include <qt/settings/displaysettingspage.h>
#include <qt/optionsmodel.h>
#include <qt/guiconstants.h>

#include <util/logging.h>

#include <QHBoxLayout>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QStackedWidget>
#include <QVBoxLayout>

namespace gui {

SettingsDialog::SettingsDialog(OptionsModel* model, QWidget* parent)
    : QDialog(parent)
    , m_model(model)
{
    setWindowTitle(tr("Settings"));
    setMinimumSize(700, 500);
    setModal(true);

    setupUI();

    LOG_DEBUG(logging::Category::WALLET, "SettingsDialog opened");
}

void SettingsDialog::setupUI()
{
    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setSpacing(16);

    // Content area (category list + pages)
    QHBoxLayout* contentLayout = new QHBoxLayout();
    contentLayout->setSpacing(16);

    // Category list
    m_categoryList = new QListWidget(this);
    m_categoryList->setFixedWidth(150);
    m_categoryList->setSpacing(4);

    m_categoryList->addItem(tr("General"));
    m_categoryList->addItem(tr("Network"));
    m_categoryList->addItem(tr("Wallet"));
    m_categoryList->addItem(tr("Display"));

    m_categoryList->setCurrentRow(0);
    connect(m_categoryList, &QListWidget::currentRowChanged,
            this, &SettingsDialog::onCategoryChanged);

    contentLayout->addWidget(m_categoryList);

    // Stacked pages
    m_pages = new QStackedWidget(this);

    m_generalPage = new GeneralSettingsPage(m_model, this);
    m_pages->addWidget(m_generalPage);

    m_networkPage = new NetworkSettingsPage(m_model, this);
    m_pages->addWidget(m_networkPage);

    m_walletPage = new WalletSettingsPage(m_model, this);
    m_pages->addWidget(m_walletPage);

    m_displayPage = new DisplaySettingsPage(m_model, this);
    m_pages->addWidget(m_displayPage);

    contentLayout->addWidget(m_pages, 1);

    mainLayout->addLayout(contentLayout, 1);

    // Button row
    QHBoxLayout* buttonLayout = new QHBoxLayout();
    buttonLayout->setSpacing(12);

    m_resetBtn = new QPushButton(tr("Reset to Defaults"), this);
    m_resetBtn->setToolTip(tr("Reset all settings to their default values."));
    connect(m_resetBtn, &QPushButton::clicked, this, &SettingsDialog::onResetClicked);
    buttonLayout->addWidget(m_resetBtn);

    buttonLayout->addStretch();

    m_applyBtn = new QPushButton(tr("Apply"), this);
    m_applyBtn->setToolTip(tr("Apply changes without closing the dialog."));
    connect(m_applyBtn, &QPushButton::clicked, this, &SettingsDialog::onApplyClicked);
    buttonLayout->addWidget(m_applyBtn);

    m_cancelBtn = new QPushButton(tr("Cancel"), this);
    connect(m_cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    buttonLayout->addWidget(m_cancelBtn);

    m_okBtn = new QPushButton(tr("OK"), this);
    m_okBtn->setDefault(true);
    m_okBtn->setStyleSheet(
        QString("QPushButton { background-color: %1; color: white; padding: 8px 24px; }"
                "QPushButton:hover { background-color: %2; }")
        .arg(colors::PURPLE)
        .arg(colors::PURPLE_DARK));
    connect(m_okBtn, &QPushButton::clicked, this, &SettingsDialog::accept);
    buttonLayout->addWidget(m_okBtn);

    mainLayout->addLayout(buttonLayout);
}

void SettingsDialog::onCategoryChanged(int row)
{
    m_pages->setCurrentIndex(row);
    LOG_DEBUG(logging::Category::WALLET,
        logging::FormatLogMessage("Settings category changed to: %d", row));
}

void SettingsDialog::onApplyClicked()
{
    applyAll();
    LOG_INFO(logging::Category::WALLET, "Settings applied");
}

void SettingsDialog::onResetClicked()
{
    QMessageBox::StandardButton reply = QMessageBox::question(this,
        tr("Reset Settings"),
        tr("Are you sure you want to reset all settings to their default values?\n\n"
           "This cannot be undone."),
        QMessageBox::Yes | QMessageBox::No);

    if (reply != QMessageBox::Yes) {
        return;
    }

    if (m_model) {
        m_model->resetToDefaults();
    }
    resetAll();

    LOG_INFO(logging::Category::WALLET, "Settings reset to defaults");
}

void SettingsDialog::accept()
{
    applyAll();
    if (m_model) {
        m_model->save();
    }
    LOG_INFO(logging::Category::WALLET, "Settings saved and dialog closed");
    QDialog::accept();
}

void SettingsDialog::applyAll()
{
    if (m_generalPage) m_generalPage->apply();
    if (m_networkPage) m_networkPage->apply();
    if (m_walletPage) m_walletPage->apply();
    if (m_displayPage) m_displayPage->apply();

    if (m_model) {
        m_model->save();
    }
}

void SettingsDialog::resetAll()
{
    if (m_generalPage) m_generalPage->reset();
    if (m_networkPage) m_networkPage->reset();
    if (m_walletPage) m_walletPage->reset();
    if (m_displayPage) m_displayPage->reset();
}

} // namespace gui
