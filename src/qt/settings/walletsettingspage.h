// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_SETTINGS_WALLETSETTINGSPAGE_H
#define INTCOIN_QT_SETTINGS_WALLETSETTINGSPAGE_H

#include <QWidget>

class QCheckBox;
class QSlider;
class QLabel;

namespace gui {

class OptionsModel;

/**
 * Wallet settings page.
 *
 * Contains fee, coin control, and transaction settings.
 */
class WalletSettingsPage : public QWidget
{
    Q_OBJECT

public:
    explicit WalletSettingsPage(OptionsModel* model, QWidget* parent = nullptr);
    ~WalletSettingsPage() override = default;

    /** Apply settings to model */
    void apply();

    /** Reset to current model values */
    void reset();

private Q_SLOTS:
    void onFeeSliderChanged(int value);

private:
    void setupUI();
    void loadFromModel();
    void updateFeeLabel(int feeRate);

    OptionsModel* m_model{nullptr};

    // Fee
    QSlider* m_feeSlider{nullptr};
    QLabel* m_feeLabel{nullptr};

    // Options
    QCheckBox* m_coinControlCheck{nullptr};
    QCheckBox* m_spendUnconfirmedCheck{nullptr};
    QCheckBox* m_rbfCheck{nullptr};
};

} // namespace gui

#endif // INTCOIN_QT_SETTINGS_WALLETSETTINGSPAGE_H
