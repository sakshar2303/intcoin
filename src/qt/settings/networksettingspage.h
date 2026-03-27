// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_SETTINGS_NETWORKSETTINGSPAGE_H
#define INTCOIN_QT_SETTINGS_NETWORKSETTINGSPAGE_H

#include <QWidget>

class QCheckBox;
class QLineEdit;
class QSpinBox;

namespace gui {

class OptionsModel;

/**
 * Network settings page.
 *
 * Contains NAT, proxy, connections, and privacy network settings.
 */
class NetworkSettingsPage : public QWidget
{
    Q_OBJECT

public:
    explicit NetworkSettingsPage(OptionsModel* model, QWidget* parent = nullptr);
    ~NetworkSettingsPage() override = default;

    /** Apply settings to model */
    void apply();

    /** Reset to current model values */
    void reset();

private Q_SLOTS:
    void onProxyToggled(bool checked);

private:
    void setupUI();
    void loadFromModel();

    OptionsModel* m_model{nullptr};

    // NAT
    QCheckBox* m_natCheck{nullptr};

    // Connections
    QSpinBox* m_maxConnectionsSpin{nullptr};

    // Proxy
    QCheckBox* m_proxyCheck{nullptr};
    QLineEdit* m_proxyAddressEdit{nullptr};

    // Privacy networks
    QCheckBox* m_torCheck{nullptr};
    QCheckBox* m_i2pCheck{nullptr};
};

} // namespace gui

#endif // INTCOIN_QT_SETTINGS_NETWORKSETTINGSPAGE_H
