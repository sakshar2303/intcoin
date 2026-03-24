// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/miningpage.h>

#include <qt/addresstablemodel.h>
#include <qt/guiconstants.h>
#include <qt/guiutil.h>
#include <qt/intcoinamount.h>
#include <qt/platformstyle.h>

#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QLineEdit>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QSpinBox>
#include <QThread>
#include <QTimer>
#include <QVBoxLayout>

namespace gui {

MiningPage::MiningPage(QWidget* parent)
    : QWidget(parent)
{
    SetupUI();

    // Set up tip change detection timer
    tipCheckTimer_ = new QTimer(this);
    tipCheckTimer_->setInterval(1000); // Check every second
    connect(tipCheckTimer_, &QTimer::timeout, this, &MiningPage::OnTipCheckTimer);
}

MiningPage::~MiningPage()
{
    // Stop timer to prevent callbacks during destruction
    if (tipCheckTimer_) {
        tipCheckTimer_->stop();
    }
}

void MiningPage::SetupUI()
{
    mainLayout_ = new QVBoxLayout(this);
    mainLayout_->setSpacing(20);
    mainLayout_->setContentsMargins(30, 30, 30, 30);

    // Title
    QLabel* titleLabel = new QLabel(tr("Mining"), this);
    titleLabel->setObjectName("titleLabel");
    QFont titleFont = titleLabel->font();
    titleFont.setPointSize(fonts::SIZE_HEADER);
    titleFont.setBold(true);
    titleLabel->setFont(titleFont);
    mainLayout_->addWidget(titleLabel);

    // Description
    QLabel* descLabel = new QLabel(
        tr("Mine INTcoin using your CPU with RandomX proof-of-work. "
           "Mining rewards are sent to the selected address."),
        this);
    descLabel->setWordWrap(true);
    mainLayout_->addWidget(descLabel);

    // IBD Warning (hidden by default, shown during sync)
    ibdWarningLabel_ = new QLabel(
        tr("Mining is disabled during Initial Block Download. "
           "Please wait until the blockchain is fully synchronized."),
        this);
    ibdWarningLabel_->setWordWrap(true);
    ibdWarningLabel_->setStyleSheet(
        QString("QLabel { background-color: %1; color: %2; padding: 12px; "
                "border-radius: 6px; font-weight: bold; }")
        .arg(colors::WARNING_BG, colors::WARNING));
    ibdWarningLabel_->setVisible(inIBD_);
    mainLayout_->addWidget(ibdWarningLabel_);

    // === Address Selection Group ===
    QGroupBox* addressGroup = new QGroupBox(tr("Mining Address"), this);
    QVBoxLayout* addressLayout = new QVBoxLayout(addressGroup);

    addressLabel_ = new QLabel(tr("Select or generate an address to receive mining rewards:"), this);
    addressLayout->addWidget(addressLabel_);

    QHBoxLayout* addressSelectLayout = new QHBoxLayout();

    addressCombo_ = new QComboBox(this);
    addressCombo_->setMinimumWidth(500);
    addressCombo_->setMinimumHeight(36);
    addressCombo_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    addressCombo_->setEditable(true);
    addressCombo_->setInsertPolicy(QComboBox::NoInsert);
    addressCombo_->setPlaceholderText(tr("Enter address or select from wallet..."));
    // Use monospace font for addresses
    QFont addrFont("Menlo, Monaco, Consolas, monospace");
    addrFont.setPointSize(11);
    addressCombo_->setFont(addrFont);
    addressCombo_->lineEdit()->setFont(addrFont);
    addressCombo_->lineEdit()->setReadOnly(false);
    addressCombo_->lineEdit()->setClearButtonEnabled(true);
    connect(addressCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &MiningPage::OnAddressSelected);
    addressSelectLayout->addWidget(addressCombo_, 1);

    addressLayout->addLayout(addressSelectLayout);
    mainLayout_->addWidget(addressGroup);

    // === Mining Configuration Group ===
    QGroupBox* configGroup = new QGroupBox(tr("Configuration"), this);
    QGridLayout* configLayout = new QGridLayout(configGroup);

    // Thread count
    int cpuCount = QThread::idealThreadCount();
    threadsLabel_ = new QLabel(tr("Mining Threads:"), this);
    configLayout->addWidget(threadsLabel_, 0, 0);

    threadSpinBox_ = new QSpinBox(this);
    threadSpinBox_->setRange(1, cpuCount * 2);
    threadSpinBox_->setValue(std::max(1, cpuCount - 1)); // Leave one core free
    threadSpinBox_->setMinimumHeight(36);
    threadSpinBox_->setMinimumWidth(80);
    threadSpinBox_->setToolTip(tr("Number of CPU threads to use for mining"));
    connect(threadSpinBox_, QOverload<int>::of(&QSpinBox::valueChanged),
            this, &MiningPage::OnThreadCountChanged);
    configLayout->addWidget(threadSpinBox_, 0, 1);

    cpuCountLabel_ = new QLabel(tr("(Detected %1 CPU cores)").arg(cpuCount), this);
    cpuCountLabel_->setStyleSheet(QString("color: %1;").arg(colors::INFO));
    configLayout->addWidget(cpuCountLabel_, 0, 2);

    configLayout->setColumnStretch(3, 1);
    mainLayout_->addWidget(configGroup);

    // === Control Section ===
    QHBoxLayout* controlLayout = new QHBoxLayout();

    startStopBtn_ = new QPushButton(QIcon(":/icons/icons/mining/start.svg"), tr("Start Mining"), this);
    startStopBtn_->setMinimumHeight(50);
    startStopBtn_->setMinimumWidth(200);
    startStopBtn_->setIconSize(QSize(24, 24));
    QFont btnFont = startStopBtn_->font();
    btnFont.setPointSize(fonts::SIZE_LARGE);
    btnFont.setBold(true);
    startStopBtn_->setFont(btnFont);
    startStopBtn_->setStyleSheet(QString(
        "QPushButton { background-color: %1; color: white; border-radius: 8px; }"
        "QPushButton:hover { background-color: %2; }"
        "QPushButton:pressed { background-color: %3; }"
    ).arg(colors::SUCCESS, colors::INFO, colors::PURPLE));
    connect(startStopBtn_, &QPushButton::clicked, this, &MiningPage::OnStartStopClicked);
    controlLayout->addWidget(startStopBtn_);

    controlLayout->addStretch();

    statusLabel_ = new QLabel(tr("Mining stopped"), this);
    QFont statusFont = statusLabel_->font();
    statusFont.setPointSize(fonts::SIZE_LARGE);
    statusLabel_->setFont(statusFont);
    controlLayout->addWidget(statusLabel_);

    mainLayout_->addLayout(controlLayout);

    // === Status Display Group ===
    QGroupBox* statusGroup = new QGroupBox(tr("Mining Status"), this);
    QGridLayout* statusLayout = new QGridLayout(statusGroup);

    // Hash rate
    statusLayout->addWidget(new QLabel(tr("Your Hash Rate:"), this), 0, 0);
    hashRateLabel_ = new QLabel(tr("0 H/s"), this);
    hashRateLabel_->setStyleSheet(QString("font-weight: bold; color: %1;").arg(colors::CYAN));
    statusLayout->addWidget(hashRateLabel_, 0, 1);

    // Network hash rate
    statusLayout->addWidget(new QLabel(tr("Network Hash Rate:"), this), 0, 2);
    networkHashRateLabel_ = new QLabel(tr("Unknown"), this);
    statusLayout->addWidget(networkHashRateLabel_, 0, 3);

    // Blocks found
    statusLayout->addWidget(new QLabel(tr("Blocks Found (Session):"), this), 1, 0);
    blocksFoundLabel_ = new QLabel(tr("0"), this);
    blocksFoundLabel_->setStyleSheet(QString("font-weight: bold; color: %1;").arg(colors::SUCCESS));
    statusLayout->addWidget(blocksFoundLabel_, 1, 1);

    // Total mined
    statusLayout->addWidget(new QLabel(tr("Total Mined:"), this), 1, 2);
    totalMinedLabel_ = new QLabel(tr("0 INT"), this);
    statusLayout->addWidget(totalMinedLabel_, 1, 3);

    // Estimated earnings (based on hash share)
    statusLayout->addWidget(new QLabel(tr("Est. Daily Earnings:"), this), 2, 0);
    estimatedEarningsLabel_ = new QLabel(tr("--"), this);
    statusLayout->addWidget(estimatedEarningsLabel_, 2, 1);

    statusLayout->setColumnStretch(4, 1);
    mainLayout_->addWidget(statusGroup);

    // === Chain Tip Display Group (Tip Change Detection) ===
    QGroupBox* tipGroup = new QGroupBox(tr("Chain Tip (Template Updates)"), this);
    QGridLayout* tipLayout = new QGridLayout(tipGroup);

    tipLayout->addWidget(new QLabel(tr("Height:"), this), 0, 0);
    tipHeightLabel_ = new QLabel(tr("--"), this);
    tipHeightLabel_->setStyleSheet("font-family: monospace;");
    tipLayout->addWidget(tipHeightLabel_, 0, 1);

    tipLayout->addWidget(new QLabel(tr("Hash:"), this), 0, 2);
    tipHashLabel_ = new QLabel(tr("--"), this);
    tipHashLabel_->setStyleSheet("font-family: monospace;");
    tipLayout->addWidget(tipHashLabel_, 0, 3);

    tipLayout->addWidget(new QLabel(tr("Time:"), this), 1, 0);
    tipTimeLabel_ = new QLabel(tr("--"), this);
    tipLayout->addWidget(tipTimeLabel_, 1, 1);

    tipLayout->addWidget(new QLabel(tr("Tip Changes:"), this), 1, 2);
    tipChangeIndicator_ = new QLabel(tr("0"), this);
    tipChangeIndicator_->setToolTip(tr("Number of times the chain tip changed while mining. "
                                        "Each change triggers a new block template."));
    tipLayout->addWidget(tipChangeIndicator_, 1, 3);

    tipLayout->setColumnStretch(4, 1);
    mainLayout_->addWidget(tipGroup);

    // Mining progress bar (shows activity)
    miningProgress_ = new QProgressBar(this);
    miningProgress_->setRange(0, 0); // Indeterminate
    miningProgress_->setVisible(false);
    miningProgress_->setTextVisible(false);
    mainLayout_->addWidget(miningProgress_);

    mainLayout_->addStretch();

    UpdateUI();
}

void MiningPage::SetAddressTableModel(AddressTableModel* model)
{
    addressModel_ = model;
    RefreshAddresses();
}

void MiningPage::SetDisplayUnit(UnitDisplayType unit)
{
    displayUnit_ = unit;
    UpdateUI();
}

void MiningPage::SetMiningStatus(bool mining, double hashRate, int blocksFound)
{
    bool wasNotMining = !isMining_ && mining;
    bool stoppedMining = isMining_ && !mining;

    isMining_ = mining;
    currentHashRate_ = hashRate;
    blocksFound_ = blocksFound;

    if (wasNotMining) {
        // Started mining - reset tip change counter and start timer
        tipChangeCount_ = 0;
        tipCheckTimer_->start();
    } else if (stoppedMining) {
        // Stopped mining - stop timer
        tipCheckTimer_->stop();
    }

    UpdateUI();
}

void MiningPage::SetChainTip(int height, const uint256& hash, int64_t time)
{
    // Tip change detection
    if (lastTipHeight_ >= 0 && (height != lastTipHeight_ || hash != lastTipHash_)) {
        tipChangeCount_++;

        // Emit signal for template refresh
        Q_EMIT tipChanged(height, hash);

        // Visual feedback for tip change
        tipChangeIndicator_->setStyleSheet(QString("font-weight: bold; color: %1;").arg(colors::WARNING));
        QTimer::singleShot(500, this, [this]() {
            tipChangeIndicator_->setStyleSheet("");
        });
    }

    lastTipHeight_ = height;
    lastTipHash_ = hash;

    // Update display
    tipHeightLabel_->setText(QString::number(height));
    tipHashLabel_->setText(QString::fromStdString(hash.ToString().substr(0, 16)) + "...");
    tipTimeLabel_->setText(QDateTime::fromSecsSinceEpoch(time).toString("yyyy-MM-dd hh:mm:ss"));
    tipChangeIndicator_->setText(QString::number(tipChangeCount_));
}

void MiningPage::SetNetworkHashRate(double networkHashRate)
{
    networkHashRate_ = networkHashRate;
    networkHashRateLabel_->setText(FormatHashRate(networkHashRate));
    UpdateEstimatedEarnings();
}

void MiningPage::SetTotalMined(CAmount totalMined)
{
    totalMined_ = totalMined;
    totalMinedLabel_->setText(FormatAmount(totalMined));
}

void MiningPage::RefreshAddresses()
{
    PopulateAddressCombo();
}

void MiningPage::SetIBDState(bool inIBD)
{
    inIBD_ = inIBD;

    // Show/hide warning
    if (ibdWarningLabel_) {
        ibdWarningLabel_->setVisible(inIBD);
    }

    // Enable/disable mining controls (but always allow address selection)
    // Address combo stays enabled so user can prepare their mining address
    if (threadSpinBox_) threadSpinBox_->setEnabled(!inIBD && !isMining_);

    // Update start button state
    if (startStopBtn_) {
        if (inIBD) {
            startStopBtn_->setEnabled(false);
            startStopBtn_->setText(tr("Mining Disabled (Syncing)"));
            startStopBtn_->setToolTip(tr("Mining is disabled during Initial Block Download"));
        } else if (!isMining_) {
            startStopBtn_->setEnabled(true);
            startStopBtn_->setText(tr("Start Mining"));
            startStopBtn_->setToolTip(tr("Start mining with the selected address"));
        }
        // Don't change button if already mining
    }
}

void MiningPage::OnStartStopClicked()
{
    QString address = addressCombo_->currentText().trimmed();

    if (!isMining_) {
        // Prevent starting during IBD
        if (inIBD_) {
            ShowWarning(this, tr("Mining Disabled"),
                       tr("Mining is disabled during Initial Block Download. "
                          "Please wait until the blockchain is fully synchronized."));
            return;
        }

        // Validate address before starting
        if (address.isEmpty()) {
            ShowWarning(this, tr("Mining Error"),
                       tr("Please enter or select a mining address."));
            return;
        }

        // Check address format (should start with "int1q" for mainnet bech32)
        if (!address.startsWith("int1q") && !address.startsWith("tint1q")) {
            ShowWarning(this, tr("Invalid Address"),
                       tr("Please enter a valid INTcoin address starting with 'int1q'."));
            return;
        }
    }

    Q_EMIT miningRequested(!isMining_, address, threadSpinBox_->value());
}

void MiningPage::OnAddressSelected(int index)
{
    Q_UNUSED(index);
    // Could add validation or preview here
}

void MiningPage::OnThreadCountChanged(int value)
{
    Q_UNUSED(value);
    // Could update estimated earnings based on thread count
    UpdateEstimatedEarnings();
}

void MiningPage::OnTipCheckTimer()
{
    // This timer fires while mining to check for tip changes
    // The actual tip update comes from SetChainTip() calls
    // This is mainly for visual feedback if needed
}

void MiningPage::UpdateUI()
{
    // Update start/stop button
    if (isMining_) {
        startStopBtn_->setIcon(QIcon(":/icons/icons/mining/stop.svg"));
        startStopBtn_->setText(tr("Stop Mining"));
        startStopBtn_->setStyleSheet(QString(
            "QPushButton { background-color: %1; color: white; border-radius: 8px; }"
            "QPushButton:hover { background-color: %2; }"
        ).arg(colors::COLOR_ERROR, colors::WARNING));
        statusLabel_->setText(tr("Mining active"));
        statusLabel_->setStyleSheet(QString("color: %1;").arg(colors::SUCCESS));
        miningProgress_->setVisible(true);

        // Disable config while mining
        addressCombo_->setEnabled(false);
        threadSpinBox_->setEnabled(false);
    } else {
        startStopBtn_->setIcon(QIcon(":/icons/icons/mining/start.svg"));
        startStopBtn_->setText(tr("Start Mining"));
        startStopBtn_->setStyleSheet(QString(
            "QPushButton { background-color: %1; color: white; border-radius: 8px; }"
            "QPushButton:hover { background-color: %2; }"
        ).arg(colors::SUCCESS, colors::INFO));
        statusLabel_->setText(tr("Mining stopped"));
        statusLabel_->setStyleSheet("");
        miningProgress_->setVisible(false);

        // Enable config
        addressCombo_->setEnabled(true);
        threadSpinBox_->setEnabled(true);
    }

    UpdateHashRateDisplay();
}

void MiningPage::UpdateHashRateDisplay()
{
    hashRateLabel_->setText(FormatHashRate(currentHashRate_));
    blocksFoundLabel_->setText(QString::number(blocksFound_));
}

void MiningPage::UpdateEstimatedEarnings()
{
    if (networkHashRate_ <= 0 || currentHashRate_ <= 0) {
        estimatedEarningsLabel_->setText(tr("--"));
        return;
    }

    // Calculate hash share
    double hashShare = currentHashRate_ / networkHashRate_;

    // Assume ~720 blocks per day (2 minute block time)
    // Block reward is 50 INT
    double blocksPerDay = 720.0;
    double blockReward = 50.0; // INT
    double dailyEarnings = hashShare * blocksPerDay * blockReward;

    estimatedEarningsLabel_->setText(QString("%1 INT/day (est.)").arg(dailyEarnings, 0, 'f', 4));
}

void MiningPage::PopulateAddressCombo()
{
    QString currentText = addressCombo_->currentText();
    addressCombo_->clear();
    walletAddresses_.clear();

    if (addressModel_) {
        // Iterate through wallet addresses
        int rowCount = addressModel_->rowCount(QModelIndex());
        for (int i = 0; i < rowCount; ++i) {
            QModelIndex labelIdx = addressModel_->index(i, AddressTableModel::Label);
            QModelIndex addrIdx = addressModel_->index(i, AddressTableModel::Address);

            QString label = addressModel_->data(labelIdx, Qt::DisplayRole).toString();
            QString address = addressModel_->data(addrIdx, Qt::DisplayRole).toString();

            if (!address.isEmpty()) {
                walletAddresses_.push_back(address);

                QString displayText = address;
                if (!label.isEmpty()) {
                    displayText = QString("%1 (%2)").arg(label, address);
                }
                addressCombo_->addItem(displayText, address);
            }
        }
    }

    // Restore previous selection if valid
    if (!currentText.isEmpty()) {
        int idx = addressCombo_->findText(currentText, Qt::MatchContains);
        if (idx >= 0) {
            addressCombo_->setCurrentIndex(idx);
        } else {
            addressCombo_->setEditText(currentText);
        }
    }
}

QString MiningPage::FormatHashRate(double hashRate) const
{
    if (hashRate <= 0) {
        return tr("0 H/s");
    } else if (hashRate < 1000) {
        return QString("%1 H/s").arg(hashRate, 0, 'f', 2);
    } else if (hashRate < 1000000) {
        return QString("%1 KH/s").arg(hashRate / 1000.0, 0, 'f', 2);
    } else if (hashRate < 1000000000) {
        return QString("%1 MH/s").arg(hashRate / 1000000.0, 0, 'f', 2);
    } else {
        return QString("%1 GH/s").arg(hashRate / 1000000000.0, 0, 'f', 2);
    }
}

QString MiningPage::FormatAmount(CAmount amount) const
{
    return INTcoinAmount::FormatWithUnit(amount, displayUnit_);
}

} // namespace gui
