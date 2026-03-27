// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/dialogs/coincontroldialog.h>
#include <qt/models/coincontrolmodel.h>
#include <qt/intcoinamount.h>
#include <qt/guiconstants.h>
#include <qt/guiutil.h>
#include <qt/nodeinterface.h>

#include <util/logging.h>

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QSpinBox>
#include <QTreeView>
#include <QVBoxLayout>

namespace gui {

CoinControlDialog::CoinControlDialog(INodeInterface* nodeInterface, QWidget* parent)
    : QDialog(parent)
    , m_nodeInterface(nodeInterface)
{
    setWindowTitle(tr("Coin Control"));
    setMinimumSize(800, 600);
    setupUI();

    LOG_DEBUG(logging::Category::WALLET, "Coin control dialog opened");
}

void CoinControlDialog::setupUI()
{
    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setSpacing(15);

    // Description
    QLabel* desc = new QLabel(tr("Select specific coins (UTXOs) to use in your transaction. "
        "This gives you control over which inputs are spent, useful for privacy and fee optimization."), this);
    desc->setWordWrap(true);
    mainLayout->addWidget(desc);

    // Filter row
    QHBoxLayout* filterLayout = new QHBoxLayout();

    QLabel* viewLabel = new QLabel(tr("View:"), this);
    filterLayout->addWidget(viewLabel);

    m_viewModeCombo = new QComboBox(this);
    m_viewModeCombo->addItem(tr("Tree (by address)"), true);
    m_viewModeCombo->addItem(tr("List"), false);
    connect(m_viewModeCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &CoinControlDialog::onTreeModeChanged);
    filterLayout->addWidget(m_viewModeCombo);

    filterLayout->addStretch();

    QLabel* minAmountLabel = new QLabel(tr("Min Amount:"), this);
    filterLayout->addWidget(minAmountLabel);

    m_minAmountEdit = new QLineEdit(this);
    m_minAmountEdit->setPlaceholderText("0.0000");
    m_minAmountEdit->setMaximumWidth(100);
    connect(m_minAmountEdit, &QLineEdit::editingFinished, this, &CoinControlDialog::onMinAmountChanged);
    filterLayout->addWidget(m_minAmountEdit);

    QLabel* minConfLabel = new QLabel(tr("Min Confirmations:"), this);
    filterLayout->addWidget(minConfLabel);

    m_minConfSpin = new QSpinBox(this);
    m_minConfSpin->setRange(0, 9999);
    m_minConfSpin->setValue(0);
    connect(m_minConfSpin, QOverload<int>::of(&QSpinBox::valueChanged),
            this, &CoinControlDialog::onMinConfChanged);
    filterLayout->addWidget(m_minConfSpin);

    m_showLockedCheck = new QCheckBox(tr("Show locked"), this);
    m_showLockedCheck->setChecked(true);
    connect(m_showLockedCheck, &QCheckBox::checkStateChanged, this, &CoinControlDialog::onShowLockedChanged);
    filterLayout->addWidget(m_showLockedCheck);

    mainLayout->addLayout(filterLayout);

    // Tree view
    m_model = new CoinControlModel(m_nodeInterface, this);
    connect(m_model, &CoinControlModel::selectionChanged, this, &CoinControlDialog::onSelectionChanged);

    m_treeView = new QTreeView(this);
    m_treeView->setModel(m_model);
    m_treeView->setRootIsDecorated(true);
    m_treeView->setAlternatingRowColors(true);
    m_treeView->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_treeView->setContextMenuPolicy(Qt::CustomContextMenu);
    m_treeView->setSortingEnabled(true);

    // Column sizing
    m_treeView->header()->setSectionResizeMode(CoinControlModel::Checkbox, QHeaderView::Fixed);
    m_treeView->header()->resizeSection(CoinControlModel::Checkbox, 30);
    m_treeView->header()->setSectionResizeMode(CoinControlModel::Amount, QHeaderView::ResizeToContents);
    m_treeView->header()->setSectionResizeMode(CoinControlModel::Label, QHeaderView::Stretch);
    m_treeView->header()->setSectionResizeMode(CoinControlModel::Address, QHeaderView::ResizeToContents);
    m_treeView->header()->setSectionResizeMode(CoinControlModel::Date, QHeaderView::ResizeToContents);
    m_treeView->header()->setSectionResizeMode(CoinControlModel::Confirmations, QHeaderView::ResizeToContents);
    m_treeView->header()->setSectionResizeMode(CoinControlModel::Locked, QHeaderView::ResizeToContents);

    connect(m_treeView, &QWidget::customContextMenuRequested, this, &CoinControlDialog::onContextMenu);

    mainLayout->addWidget(m_treeView, 1);

    // Action buttons
    QHBoxLayout* actionLayout = new QHBoxLayout();

    m_selectAllBtn = new QPushButton(tr("Select All"), this);
    connect(m_selectAllBtn, &QPushButton::clicked, this, &CoinControlDialog::onSelectAll);
    actionLayout->addWidget(m_selectAllBtn);

    m_selectNoneBtn = new QPushButton(tr("Select None"), this);
    connect(m_selectNoneBtn, &QPushButton::clicked, this, &CoinControlDialog::onSelectNone);
    actionLayout->addWidget(m_selectNoneBtn);

    actionLayout->addStretch();

    m_lockSelectedBtn = new QPushButton(tr("Lock Selected"), this);
    connect(m_lockSelectedBtn, &QPushButton::clicked, this, &CoinControlDialog::onLockSelected);
    actionLayout->addWidget(m_lockSelectedBtn);

    m_unlockAllBtn = new QPushButton(tr("Unlock All"), this);
    connect(m_unlockAllBtn, &QPushButton::clicked, this, &CoinControlDialog::onUnlockAll);
    actionLayout->addWidget(m_unlockAllBtn);

    mainLayout->addLayout(actionLayout);

    // Summary
    QGroupBox* summaryGroup = new QGroupBox(tr("Selection Summary"), this);
    QGridLayout* summaryLayout = new QGridLayout(summaryGroup);

    summaryLayout->addWidget(new QLabel(tr("Selected:")), 0, 0);
    m_quantityLabel = new QLabel("0", this);
    m_quantityLabel->setStyleSheet("font-weight: bold;");
    summaryLayout->addWidget(m_quantityLabel, 0, 1);

    summaryLayout->addWidget(new QLabel(tr("Amount:")), 0, 2);
    m_amountLabel = new QLabel(INTcoinAmount::FormatWithUnit(0), this);
    m_amountLabel->setStyleSheet("font-weight: bold;");
    summaryLayout->addWidget(m_amountLabel, 0, 3);

    summaryLayout->addWidget(new QLabel(tr("Est. Fee:")), 1, 0);
    m_feeLabel = new QLabel(INTcoinAmount::FormatWithUnit(0), this);
    summaryLayout->addWidget(m_feeLabel, 1, 1);

    summaryLayout->addWidget(new QLabel(tr("After Fee:")), 1, 2);
    m_afterFeeLabel = new QLabel(INTcoinAmount::FormatWithUnit(0), this);
    summaryLayout->addWidget(m_afterFeeLabel, 1, 3);

    summaryLayout->addWidget(new QLabel(tr("Change:")), 2, 0);
    m_changeLabel = new QLabel(INTcoinAmount::FormatWithUnit(0), this);
    summaryLayout->addWidget(m_changeLabel, 2, 1);

    summaryLayout->setColumnStretch(1, 1);
    summaryLayout->setColumnStretch(3, 1);

    mainLayout->addWidget(summaryGroup);

    // Dialog buttons
    QHBoxLayout* buttonLayout = new QHBoxLayout();
    buttonLayout->addStretch();

    m_cancelBtn = new QPushButton(tr("Cancel"), this);
    connect(m_cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    buttonLayout->addWidget(m_cancelBtn);

    m_okBtn = new QPushButton(tr("Use Selected"), this);
    m_okBtn->setDefault(true);
    connect(m_okBtn, &QPushButton::clicked, this, &CoinControlDialog::accept);
    buttonLayout->addWidget(m_okBtn);

    mainLayout->addLayout(buttonLayout);

    setLayout(mainLayout);
    updateSummary();
}

QSet<COutPoint> CoinControlDialog::selectedCoins() const
{
    return m_model->selectedCoins();
}

CAmount CoinControlDialog::selectedAmount() const
{
    return m_model->selectedAmount();
}

void CoinControlDialog::setRequiredAmount(CAmount amount)
{
    m_requiredAmount = amount;
    updateSummary();
}

void CoinControlDialog::accept()
{
    if (m_model->selectedCount() == 0) {
        LOG_DEBUG(logging::Category::WALLET, "Coin control: no coins selected");
    } else {
        LOG_INFO(logging::Category::WALLET,
            "Coin control: selected " + std::to_string(m_model->selectedCount()) +
            " coins, total " + INTcoinAmount::Format(m_model->selectedAmount()).toStdString() + " INT");
    }
    QDialog::accept();
}

void CoinControlDialog::onSelectAll()
{
    m_model->selectAll();
}

void CoinControlDialog::onSelectNone()
{
    m_model->selectNone();
}

void CoinControlDialog::onToggleLock()
{
    QModelIndexList selection = m_treeView->selectionModel()->selectedRows();
    for (const auto& index : selection) {
        m_model->toggleLock(index);
    }
}

void CoinControlDialog::onLockSelected()
{
    m_model->lockSelected();
    LOG_INFO(logging::Category::WALLET, "Locked selected UTXOs");
}

void CoinControlDialog::onUnlockAll()
{
    m_model->unlockSelected();
    LOG_INFO(logging::Category::WALLET, "Unlocked all UTXOs");
}

void CoinControlDialog::onTreeModeChanged(int index)
{
    bool treeMode = m_viewModeCombo->currentData().toBool();
    m_model->setTreeMode(treeMode);
    m_treeView->setRootIsDecorated(treeMode);

    if (treeMode) {
        m_treeView->expandAll();
    }
}

void CoinControlDialog::onMinAmountChanged()
{
    auto amountOpt = INTcoinAmount::Parse(m_minAmountEdit->text());
    if (amountOpt) {
        m_model->setMinAmount(*amountOpt);
    }
}

void CoinControlDialog::onMinConfChanged(int value)
{
    m_model->setMinConfirmations(value);
}

void CoinControlDialog::onShowLockedChanged(Qt::CheckState state)
{
    m_model->setShowLocked(state == Qt::CheckState::Checked);
}

void CoinControlDialog::onSelectionChanged()
{
    updateSummary();
}

void CoinControlDialog::onContextMenu(const QPoint& pos)
{
    QModelIndex index = m_treeView->indexAt(pos);
    if (!index.isValid()) return;

    QMenu menu(this);

    QAction* lockAction = menu.addAction(tr("Lock/Unlock"));
    connect(lockAction, &QAction::triggered, this, &CoinControlDialog::onToggleLock);

    QAction* copyAddressAction = menu.addAction(tr("Copy Address"));
    connect(copyAddressAction, &QAction::triggered, this, [this, index]() {
        QString address = m_model->data(index, CoinControlModel::AddressRole).toString();
        if (!address.isEmpty()) {
            QApplication::clipboard()->setText(address);
        }
    });

    QAction* copyTxidAction = menu.addAction(tr("Copy Transaction ID"));
    connect(copyTxidAction, &QAction::triggered, this, [this, index]() {
        QString outpoint = m_model->data(index, CoinControlModel::OutpointRole).toString();
        if (!outpoint.isEmpty()) {
            QString txid = outpoint.split(':').first();
            QApplication::clipboard()->setText(txid);
        }
    });

    menu.exec(m_treeView->viewport()->mapToGlobal(pos));
}

void CoinControlDialog::updateSummary()
{
    int count = m_model->selectedCount();
    CAmount amount = m_model->selectedAmount();

    // Estimate fee (rough estimate based on input count)
    // Assume ~200 vB per input, 34 vB per output, 10 vB overhead
    int estimatedSize = count * 200 + 34 * 2 + 10;  // 2 outputs (recipient + change)
    CAmount feeRate = 100;  // 1 int/vB default
    CAmount estimatedFee = (estimatedSize * feeRate) / 100;

    CAmount afterFee = amount - estimatedFee;
    CAmount change = (m_requiredAmount > 0 && amount > m_requiredAmount + estimatedFee)
        ? (amount - m_requiredAmount - estimatedFee) : 0;

    m_quantityLabel->setText(QString::number(count));
    m_amountLabel->setText(INTcoinAmount::FormatWithUnit(amount));
    m_feeLabel->setText(INTcoinAmount::FormatWithUnit(estimatedFee));
    m_afterFeeLabel->setText(INTcoinAmount::FormatWithUnit(afterFee > 0 ? afterFee : 0));
    m_changeLabel->setText(INTcoinAmount::FormatWithUnit(change));

    // Highlight if insufficient
    if (m_requiredAmount > 0) {
        if (amount < m_requiredAmount) {
            m_amountLabel->setStyleSheet(QString("font-weight: bold; color: %1;").arg(colors::ERROR_TEXT));
        } else {
            m_amountLabel->setStyleSheet(QString("font-weight: bold; color: %1;").arg(colors::SUCCESS_TEXT));
        }
    }

    // Enable/disable OK button
    m_okBtn->setEnabled(count > 0);
}

} // namespace gui
