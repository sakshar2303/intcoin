// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/settings/networksettingspage.h>
#include <qt/optionsmodel.h>

#include <util/logging.h>

#include <QCheckBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QSpinBox>
#include <QVBoxLayout>

namespace gui {

NetworkSettingsPage::NetworkSettingsPage(OptionsModel* model, QWidget* parent)
    : QWidget(parent)
    , m_model(model)
{
    setupUI();
    loadFromModel();
    LOG_DEBUG(logging::Category::NET, "NetworkSettingsPage initialized");
}

void NetworkSettingsPage::setupUI()
{
    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setSpacing(16);

    // NAT group
    QGroupBox* natGroup = new QGroupBox(tr("NAT Traversal"), this);
    QVBoxLayout* natLayout = new QVBoxLayout(natGroup);

    m_natCheck = new QCheckBox(tr("Enable automatic port mapping (PCP/NAT-PMP)"), this);
    m_natCheck->setToolTip(
        tr("Automatically configure your router to allow incoming connections.\n"
           "This requires your router to support PCP (RFC 6887) or NAT-PMP (RFC 6886).\n"
           "Enabling this improves network connectivity and helps the network."));
    natLayout->addWidget(m_natCheck);

    mainLayout->addWidget(natGroup);

    // Connections group
    QGroupBox* connGroup = new QGroupBox(tr("Connections"), this);
    QFormLayout* connLayout = new QFormLayout(connGroup);

    m_maxConnectionsSpin = new QSpinBox(this);
    m_maxConnectionsSpin->setRange(1, 125);
    m_maxConnectionsSpin->setToolTip(tr("Maximum number of peer connections (1-125)."));
    connLayout->addRow(tr("Maximum connections:"), m_maxConnectionsSpin);

    mainLayout->addWidget(connGroup);

    // Proxy group
    QGroupBox* proxyGroup = new QGroupBox(tr("Proxy"), this);
    QVBoxLayout* proxyMainLayout = new QVBoxLayout(proxyGroup);

    m_proxyCheck = new QCheckBox(tr("Connect through SOCKS5 proxy"), this);
    m_proxyCheck->setToolTip(tr("Route all connections through a SOCKS5 proxy server."));
    connect(m_proxyCheck, &QCheckBox::toggled, this, &NetworkSettingsPage::onProxyToggled);
    proxyMainLayout->addWidget(m_proxyCheck);

    QFormLayout* proxyLayout = new QFormLayout();
    m_proxyAddressEdit = new QLineEdit(this);
    m_proxyAddressEdit->setPlaceholderText(tr("host:port (e.g., 127.0.0.1:9050)"));
    m_proxyAddressEdit->setEnabled(false);
    proxyLayout->addRow(tr("Proxy address:"), m_proxyAddressEdit);
    proxyMainLayout->addLayout(proxyLayout);

    mainLayout->addWidget(proxyGroup);

    // Privacy networks group
    QGroupBox* privacyGroup = new QGroupBox(tr("Privacy Networks"), this);
    QVBoxLayout* privacyLayout = new QVBoxLayout(privacyGroup);

    m_torCheck = new QCheckBox(tr("Enable Tor network"), this);
    m_torCheck->setToolTip(
        tr("Connect to peers through the Tor anonymity network.\n"
           "Requires Tor to be running on your system."));
    privacyLayout->addWidget(m_torCheck);

    m_i2pCheck = new QCheckBox(tr("Enable I2P network"), this);
    m_i2pCheck->setToolTip(
        tr("Connect to peers through the I2P anonymity network.\n"
           "Requires an I2P router (e.g., i2pd) to be running."));
    privacyLayout->addWidget(m_i2pCheck);

    mainLayout->addWidget(privacyGroup);

    // Note
    QLabel* noteLabel = new QLabel(
        tr("<i>Note: Some network settings require a restart to take effect.</i>"), this);
    noteLabel->setWordWrap(true);
    mainLayout->addWidget(noteLabel);

    mainLayout->addStretch();
}

void NetworkSettingsPage::loadFromModel()
{
    if (!m_model) return;

    m_natCheck->setChecked(m_model->getNATEnabled());
    m_maxConnectionsSpin->setValue(m_model->getMaxConnections());
    m_proxyCheck->setChecked(m_model->getProxyEnabled());
    m_proxyAddressEdit->setText(m_model->getProxyAddress());
    m_proxyAddressEdit->setEnabled(m_model->getProxyEnabled());
    m_torCheck->setChecked(m_model->getTorEnabled());
    m_i2pCheck->setChecked(m_model->getI2PEnabled());
}

void NetworkSettingsPage::apply()
{
    if (!m_model) return;

    m_model->setNATEnabled(m_natCheck->isChecked());
    m_model->setMaxConnections(m_maxConnectionsSpin->value());
    m_model->setProxyEnabled(m_proxyCheck->isChecked());
    m_model->setProxyAddress(m_proxyAddressEdit->text());
    m_model->setTorEnabled(m_torCheck->isChecked());
    m_model->setI2PEnabled(m_i2pCheck->isChecked());

    LOG_DEBUG(logging::Category::NET, "Network settings applied");
}

void NetworkSettingsPage::reset()
{
    loadFromModel();
}

void NetworkSettingsPage::onProxyToggled(bool checked)
{
    m_proxyAddressEdit->setEnabled(checked);
}

} // namespace gui
