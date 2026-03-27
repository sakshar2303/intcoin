// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_DIALOGS_SETTINGSDIALOG_H
#define INTCOIN_QT_DIALOGS_SETTINGSDIALOG_H

#include <QDialog>

class QListWidget;
class QPushButton;
class QStackedWidget;

namespace gui {

class DisplaySettingsPage;
class GeneralSettingsPage;
class NetworkSettingsPage;
class OptionsModel;
class WalletSettingsPage;

/**
 * Main settings/preferences dialog.
 *
 * Provides a categorized settings interface with pages for
 * general, network, wallet, and display settings.
 */
class SettingsDialog : public QDialog
{
    Q_OBJECT

public:
    explicit SettingsDialog(OptionsModel* model, QWidget* parent = nullptr);
    ~SettingsDialog() override = default;

private Q_SLOTS:
    void onCategoryChanged(int row);
    void onApplyClicked();
    void onResetClicked();
    void accept() override;

private:
    void setupUI();
    void applyAll();
    void resetAll();

    OptionsModel* m_model{nullptr};

    // Navigation
    QListWidget* m_categoryList{nullptr};
    QStackedWidget* m_pages{nullptr};

    // Pages
    GeneralSettingsPage* m_generalPage{nullptr};
    NetworkSettingsPage* m_networkPage{nullptr};
    WalletSettingsPage* m_walletPage{nullptr};
    DisplaySettingsPage* m_displayPage{nullptr};

    // Buttons
    QPushButton* m_okBtn{nullptr};
    QPushButton* m_cancelBtn{nullptr};
    QPushButton* m_applyBtn{nullptr};
    QPushButton* m_resetBtn{nullptr};
};

} // namespace gui

#endif // INTCOIN_QT_DIALOGS_SETTINGSDIALOG_H
