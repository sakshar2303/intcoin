// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_SETTINGS_GENERALSETTINGSPAGE_H
#define INTCOIN_QT_SETTINGS_GENERALSETTINGSPAGE_H

#include <QWidget>

class QCheckBox;
class QComboBox;

namespace gui {

class OptionsModel;

/**
 * General settings page.
 *
 * Contains startup, language, and notification settings.
 */
class GeneralSettingsPage : public QWidget
{
    Q_OBJECT

public:
    explicit GeneralSettingsPage(OptionsModel* model, QWidget* parent = nullptr);
    ~GeneralSettingsPage() override = default;

    /** Apply settings to model */
    void apply();

    /** Reset to current model values */
    void reset();

private:
    void setupUI();
    void loadFromModel();

    OptionsModel* m_model{nullptr};

    QCheckBox* m_startOnLoginCheck{nullptr};
    QCheckBox* m_minimizeToTrayCheck{nullptr};
    QCheckBox* m_minimizeOnCloseCheck{nullptr};
    QComboBox* m_languageCombo{nullptr};
    QCheckBox* m_notificationsCheck{nullptr};
};

} // namespace gui

#endif // INTCOIN_QT_SETTINGS_GENERALSETTINGSPAGE_H
