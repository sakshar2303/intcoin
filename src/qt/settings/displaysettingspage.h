// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_SETTINGS_DISPLAYSETTINGSPAGE_H
#define INTCOIN_QT_SETTINGS_DISPLAYSETTINGSPAGE_H

#include <QWidget>

class QComboBox;
class QSpinBox;

namespace gui {

class OptionsModel;

/**
 * Display settings page.
 *
 * Contains theme, unit, and decimal place settings.
 */
class DisplaySettingsPage : public QWidget
{
    Q_OBJECT

public:
    explicit DisplaySettingsPage(OptionsModel* model, QWidget* parent = nullptr);
    ~DisplaySettingsPage() override = default;

    /** Apply settings to model */
    void apply();

    /** Reset to current model values */
    void reset();

private:
    void setupUI();
    void loadFromModel();

    OptionsModel* m_model{nullptr};

    QComboBox* m_themeCombo{nullptr};
    QComboBox* m_unitCombo{nullptr};
    QSpinBox* m_decimalsSpin{nullptr};
};

} // namespace gui

#endif // INTCOIN_QT_SETTINGS_DISPLAYSETTINGSPAGE_H
