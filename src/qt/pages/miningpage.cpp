// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/pages/miningpage.h>
#include <qt/guiconstants.h>
#include <qt/guiutil.h>
#include <qt/intcoinamount.h>

#include <qt/nodeinterface.h>
#include <wallet/walletmanager.h>
#include <util/logging.h>

#include <QComboBox>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>

#include <thread>

namespace gui {

MiningPage::MiningPage(INodeInterface* nodeInterface, QWidget* parent)
    : QWidget(parent)
    , m_nodeInterface(nodeInterface)
{
    setupUI();
    refreshAddresses();

    // Update timer for stats
    m_updateTimer = new QTimer(this);
    connect(m_updateTimer, &QTimer::timeout, this, &MiningPage::updateStats);
    m_updateTimer->start(1000);  // Update every second

    updateStats();
    updateMiningState();
}

void MiningPage::setupUI()
{
    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setSpacing(20);
    mainLayout->setContentsMargins(20, 20, 20, 20);

    // Title
    QLabel* title = new QLabel(tr("Mining"), this);
    QFont titleFont = title->font();
    titleFont.setPointSize(18);
    titleFont.setBold(true);
    title->setFont(titleFont);
    mainLayout->addWidget(title);

    // Status indicator
    QFrame* statusFrame = new QFrame(this);
    statusFrame->setStyleSheet(
        QString("QFrame { background-color: %1; border-radius: 8px; padding: 16px; }")
        .arg(colors::BG_CARD_LIGHT));

    QHBoxLayout* statusLayout = new QHBoxLayout(statusFrame);

    QLabel* statusTitle = new QLabel(tr("Mining Status:"), this);
    statusTitle->setStyleSheet("font-weight: bold;");
    statusLayout->addWidget(statusTitle);

    m_statusLabel = new QLabel(tr("INACTIVE"), this);
    m_statusLabel->setStyleSheet(QString("color: %1; font-weight: bold; font-size: 16px;").arg(colors::ERROR_TEXT));
    statusLayout->addWidget(m_statusLabel);

    statusLayout->addStretch();

    m_hashrateLabel = new QLabel(tr("0.00 H/s"), this);
    m_hashrateLabel->setStyleSheet(QString("color: %1; font-weight: bold; font-size: 16px;").arg(colors::PURPLE));
    statusLayout->addWidget(m_hashrateLabel);

    mainLayout->addWidget(statusFrame);

    // Mining controls
    QGroupBox* controlsGroup = new QGroupBox(tr("Mining Controls"), this);
    QGridLayout* controlsLayout = new QGridLayout(controlsGroup);
    controlsLayout->setSpacing(12);

    // Mining address
    controlsLayout->addWidget(new QLabel(tr("Mining Address:"), this), 0, 0);

    m_addressCombo = new QComboBox(this);
    m_addressCombo->setMinimumWidth(400);
    controlsLayout->addWidget(m_addressCombo, 0, 1, 1, 2);

    // Thread count
    controlsLayout->addWidget(new QLabel(tr("Threads:"), this), 1, 0);

    m_threadsSlider = new QSlider(Qt::Horizontal, this);
    m_threadsSlider->setRange(1, std::max(1u, std::thread::hardware_concurrency()));
    m_threadsSlider->setValue(std::max(1u, std::thread::hardware_concurrency() / 2));
    connect(m_threadsSlider, &QSlider::valueChanged, this, &MiningPage::onThreadsChanged);
    controlsLayout->addWidget(m_threadsSlider, 1, 1);

    m_threadsSpin = new QSpinBox(this);
    m_threadsSpin->setRange(1, std::max(1u, std::thread::hardware_concurrency()));
    m_threadsSpin->setValue(m_threadsSlider->value());
    connect(m_threadsSpin, QOverload<int>::of(&QSpinBox::valueChanged), m_threadsSlider, &QSlider::setValue);
    connect(m_threadsSlider, &QSlider::valueChanged, m_threadsSpin, &QSpinBox::setValue);
    controlsLayout->addWidget(m_threadsSpin, 1, 2);

    // Buttons
    QHBoxLayout* buttonLayout = new QHBoxLayout();

    m_startBtn = new QPushButton(tr("Start Mining"), this);
    m_startBtn->setStyleSheet(
        QString("QPushButton { background-color: %1; color: white; padding: 12px 32px; "
                "font-weight: bold; border-radius: 6px; }"
                "QPushButton:disabled { background-color: #9ca3af; }"
                "QPushButton:hover:!disabled { background-color: %2; }")
        .arg(colors::SUCCESS_BG)
        .arg(colors::SUCCESS_TEXT));
    connect(m_startBtn, &QPushButton::clicked, this, &MiningPage::onStartMining);
    buttonLayout->addWidget(m_startBtn);

    m_stopBtn = new QPushButton(tr("Stop Mining"), this);
    m_stopBtn->setStyleSheet(
        QString("QPushButton { background-color: %1; color: white; padding: 12px 32px; "
                "font-weight: bold; border-radius: 6px; }"
                "QPushButton:disabled { background-color: #9ca3af; }"
                "QPushButton:hover:!disabled { background-color: %2; }")
        .arg(colors::ERROR_BG)
        .arg(colors::ERROR_TEXT));
    m_stopBtn->setEnabled(false);
    connect(m_stopBtn, &QPushButton::clicked, this, &MiningPage::onStopMining);
    buttonLayout->addWidget(m_stopBtn);

    buttonLayout->addStretch();
    controlsLayout->addLayout(buttonLayout, 2, 0, 1, 3);

    mainLayout->addWidget(controlsGroup);

    // Statistics
    QGroupBox* statsGroup = new QGroupBox(tr("Mining Statistics"), this);
    QGridLayout* statsLayout = new QGridLayout(statsGroup);
    statsLayout->setSpacing(8);

    statsLayout->addWidget(new QLabel(tr("Blocks Found:"), this), 0, 0);
    m_blocksFoundLabel = new QLabel("0", this);
    m_blocksFoundLabel->setStyleSheet("font-weight: bold;");
    statsLayout->addWidget(m_blocksFoundLabel, 0, 1);

    statsLayout->addWidget(new QLabel(tr("Last Block:"), this), 1, 0);
    m_lastBlockLabel = new QLabel(tr("Never"), this);
    statsLayout->addWidget(m_lastBlockLabel, 1, 1);

    statsLayout->addWidget(new QLabel(tr("Network Difficulty:"), this), 2, 0);
    m_networkDiffLabel = new QLabel("0", this);
    statsLayout->addWidget(m_networkDiffLabel, 2, 1);

    statsLayout->addWidget(new QLabel(tr("Network Hashrate:"), this), 3, 0);
    m_networkHashrateLabel = new QLabel("0 H/s", this);
    statsLayout->addWidget(m_networkHashrateLabel, 3, 1);

    statsLayout->setColumnStretch(1, 1);

    mainLayout->addWidget(statsGroup);

    mainLayout->addStretch();

    setLayout(mainLayout);
}

void MiningPage::onStartMining()
{
    if (!m_nodeInterface) return;

    // Get the actual address value from combo box data (not display text)
    QString address = m_addressCombo->currentData().toString();
    if (address.isEmpty()) {
        address = m_addressCombo->currentText();
    }
    if (address.isEmpty()) {
        QMessageBox::warning(this, tr("Error"),
            tr("Please select a mining address."));
        return;
    }

    int threads = m_threadsSpin->value();

    LOG_INFO(logging::Category::MINING,
        logging::FormatLogMessage("Starting mining: threads=%d, address=%s",
            threads, address.toStdString().c_str()));

    if (m_nodeInterface->StartMining(threads, address.toStdString())) {
        m_isMining = true;
        updateMiningState();
        LOG_INFO(logging::Category::MINING, "Mining started successfully");
    } else {
        LOG_ERROR(logging::Category::MINING, "Failed to start mining");
        QMessageBox::critical(this, tr("Error"),
            tr("Failed to start mining."));
    }
}

void MiningPage::onStopMining()
{
    if (!m_nodeInterface) return;

    LOG_INFO(logging::Category::MINING, "Stopping mining by user request");

    if (m_nodeInterface->StopMining()) {
        m_isMining = false;
        updateMiningState();
        LOG_INFO(logging::Category::MINING, "Mining stopped");
    } else {
        LOG_ERROR(logging::Category::MINING, "Failed to stop mining");
    }
}

void MiningPage::onThreadsChanged(int value)
{
    // If mining is active, restart with new thread count
    if (m_isMining && m_nodeInterface) {
        // Get current mining address
        QString address = m_addressCombo->currentData().toString();
        if (address.isEmpty()) {
            address = m_addressCombo->currentText();
        }

        // Stop and restart mining with new thread count
        m_nodeInterface->StopMining();
        if (m_nodeInterface->StartMining(value, address.toStdString())) {
            LOG_DEBUG(logging::Category::MINING,
                logging::FormatLogMessage("Mining threads changed to %d", value));
        }
    }
}

void MiningPage::updateStats()
{
    if (!m_nodeInterface) return;

    // Get mining info from the interface
    MiningInfo info = m_nodeInterface->GetMiningInfo();

    // Update mining state
    if (info.mining != m_isMining) {
        m_isMining = info.mining;
        updateMiningState();
    }

    // Update hashrate display
    m_hashrateLabel->setText(QString("%1 H/s").arg(info.hashrate, 0, 'f', 2));
    m_blocksFoundLabel->setText(QString::number(info.blocksFound));

    // Update network stats
    m_networkDiffLabel->setText(QString::number(info.difficulty, 'f', 4));

    // Format network hashrate
    double nethash = info.networkHashrate;
    QString hashStr;
    if (nethash >= 1e12) {
        hashStr = QString("%1 TH/s").arg(nethash / 1e12, 0, 'f', 2);
    } else if (nethash >= 1e9) {
        hashStr = QString("%1 GH/s").arg(nethash / 1e9, 0, 'f', 2);
    } else if (nethash >= 1e6) {
        hashStr = QString("%1 MH/s").arg(nethash / 1e6, 0, 'f', 2);
    } else if (nethash >= 1e3) {
        hashStr = QString("%1 KH/s").arg(nethash / 1e3, 0, 'f', 2);
    } else {
        hashStr = QString("%1 H/s").arg(nethash, 0, 'f', 2);
    }
    m_networkHashrateLabel->setText(hashStr);
}

void MiningPage::updateMiningState()
{
    if (m_isMining) {
        m_statusLabel->setText(tr("ACTIVE"));
        m_statusLabel->setStyleSheet(QString("color: %1; font-weight: bold; font-size: 16px;").arg(colors::SUCCESS_TEXT));
        m_startBtn->setEnabled(false);
        m_stopBtn->setEnabled(true);
        m_addressCombo->setEnabled(false);
    } else {
        m_statusLabel->setText(tr("INACTIVE"));
        m_statusLabel->setStyleSheet(QString("color: %1; font-weight: bold; font-size: 16px;").arg(colors::ERROR_TEXT));
        m_hashrateLabel->setText(tr("0.00 H/s"));
        m_startBtn->setEnabled(true);
        m_stopBtn->setEnabled(false);
        m_addressCombo->setEnabled(true);
    }
}

void MiningPage::refreshAddresses()
{
    m_addressCombo->clear();

    if (!m_nodeInterface || !m_nodeInterface->HasWallet()) return;

    auto addresses = m_nodeInterface->ListAddresses();
    for (const auto& addr : addresses) {
        QString display = QString::fromStdString(addr.address);
        if (!addr.label.empty()) {
            display = QString("%1 (%2)").arg(display).arg(QString::fromStdString(addr.label));
        }
        m_addressCombo->addItem(display, QString::fromStdString(addr.address));
    }

    // Generate a new address if none exist
    if (m_addressCombo->count() == 0) {
        std::string newAddr = m_nodeInterface->GetNewAddress("Mining");
        if (!newAddr.empty()) {
            m_addressCombo->addItem(QString::fromStdString(newAddr) + " (Mining)",
                                    QString::fromStdString(newAddr));
        }
    }
}

} // namespace gui
