// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/coincontroldialog.h>
#include <qt/coincontroltreewidget.h>
#include <qt/guiutil.h>
#include <qt/intcoinamount.h>
#include <qt/platformstyle.h>
#include <qt/walletmodel.h>

#include <functional>

#include <QApplication>
#include <QButtonGroup>
#include <QLocale>
#include <QCheckBox>
#include <QClipboard>
#include <QDialogButtonBox>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QRadioButton>
#include <QMutexLocker>
#include <QSettings>
#include <QTreeWidget>
#include <QVBoxLayout>

// Static members
QMutex CoinControlState::s_mutex;
std::set<COutPoint> CoinControlState::s_selected;
std::set<COutPoint> CoinControlState::s_locked;
QString CoinControlState::s_changeAddress;

// ============================================================================
// CoinControlState - Thread-safe static state management
// ============================================================================

bool CoinControlState::IsSelected(const COutPoint& outpoint)
{
    QMutexLocker locker(&s_mutex);
    return s_selected.count(outpoint) > 0;
}

void CoinControlState::Select(const COutPoint& outpoint)
{
    QMutexLocker locker(&s_mutex);
    s_selected.insert(outpoint);
}

void CoinControlState::Unselect(const COutPoint& outpoint)
{
    QMutexLocker locker(&s_mutex);
    s_selected.erase(outpoint);
}

void CoinControlState::Toggle(const COutPoint& outpoint)
{
    QMutexLocker locker(&s_mutex);
    if (s_selected.count(outpoint) > 0) {
        s_selected.erase(outpoint);
    } else {
        s_selected.insert(outpoint);
    }
}

void CoinControlState::Clear()
{
    QMutexLocker locker(&s_mutex);
    s_selected.clear();
}

std::set<COutPoint> CoinControlState::GetSelected()
{
    QMutexLocker locker(&s_mutex);
    return s_selected;  // Returns copy for thread safety
}

bool CoinControlState::HasSelected()
{
    QMutexLocker locker(&s_mutex);
    return !s_selected.empty();
}

void CoinControlState::SetChangeAddress(const QString& address)
{
    QMutexLocker locker(&s_mutex);
    s_changeAddress = address;
}

QString CoinControlState::GetChangeAddress()
{
    QMutexLocker locker(&s_mutex);
    return s_changeAddress;
}

bool CoinControlState::HasChangeAddress()
{
    QMutexLocker locker(&s_mutex);
    return !s_changeAddress.isEmpty();
}

void CoinControlState::ClearChangeAddress()
{
    QMutexLocker locker(&s_mutex);
    s_changeAddress.clear();
}

void CoinControlState::Lock(const COutPoint& outpoint)
{
    QMutexLocker locker(&s_mutex);
    s_locked.insert(outpoint);
    // Also unselect if it was selected
    s_selected.erase(outpoint);
}

void CoinControlState::Unlock(const COutPoint& outpoint)
{
    QMutexLocker locker(&s_mutex);
    s_locked.erase(outpoint);
}

bool CoinControlState::IsLocked(const COutPoint& outpoint)
{
    QMutexLocker locker(&s_mutex);
    return s_locked.count(outpoint) > 0;
}

std::set<COutPoint> CoinControlState::GetLocked()
{
    QMutexLocker locker(&s_mutex);
    return s_locked;  // Returns copy for thread safety
}

size_t CoinControlState::GetLockedCount()
{
    QMutexLocker locker(&s_mutex);
    return s_locked.size();
}

void CoinControlState::ClearLocked()
{
    QMutexLocker locker(&s_mutex);
    s_locked.clear();
}

void CoinControlState::SaveLocked()
{
    QMutexLocker locker(&s_mutex);
    QSettings settings;
    settings.beginGroup("CoinControl");

    // Clear existing locked coins
    settings.remove("LockedCoins");

    settings.beginWriteArray("LockedCoins");
    int index = 0;
    for (const auto& outpoint : s_locked) {
        settings.setArrayIndex(index++);
        settings.setValue("txid", QString::fromStdString(outpoint.hash.ToString()));
        settings.setValue("vout", static_cast<int>(outpoint.n));
    }
    settings.endArray();
    settings.endGroup();
}

void CoinControlState::LoadLocked()
{
    QMutexLocker locker(&s_mutex);
    QSettings settings;
    settings.beginGroup("CoinControl");

    int count = settings.beginReadArray("LockedCoins");
    for (int i = 0; i < count; ++i) {
        settings.setArrayIndex(i);
        QString txidStr = settings.value("txid").toString();
        uint32_t vout = static_cast<uint32_t>(settings.value("vout").toInt());

        // Skip invalid txid strings
        if (txidStr.isEmpty() || txidStr.size() != 64) {
            continue;
        }

        uint256 txid;
        txid.SetHex(txidStr.toStdString());

        // Only add if txid is non-zero (valid)
        if (!txid.IsNull()) {
            COutPoint outpoint(txid, vout);
            s_locked.insert(outpoint);
        }
    }
    settings.endArray();
    settings.endGroup();
}

// ============================================================================
// CoinControlDialog
// ============================================================================

CoinControlDialog::CoinControlDialog(const PlatformStyle* platformStyle, QWidget* parent)
    : QDialog(parent)
    , m_platformStyle(platformStyle)
{
    setWindowTitle(tr("Coin Selection"));
    setMinimumSize(800, 500);

    createUI();
}

CoinControlDialog::~CoinControlDialog() = default;

void CoinControlDialog::createUI()
{
    auto* mainLayout = new QVBoxLayout(this);

    // Summary section
    auto* summaryGroup = new QGroupBox(tr("Selection Summary"), this);
    auto* summaryLayout = new QGridLayout(summaryGroup);

    m_labelQuantity = new QLabel("0", this);
    m_labelAmount = new QLabel(gui::INTcoinAmount::FormatWithUnit(0, gui::UnitDisplayType::INT), this);
    m_labelFee = new QLabel(gui::INTcoinAmount::FormatWithUnit(0, gui::UnitDisplayType::INT), this);
    m_labelAfterFee = new QLabel(gui::INTcoinAmount::FormatWithUnit(0, gui::UnitDisplayType::INT), this);
    m_labelBytes = new QLabel("0", this);
    m_labelChange = new QLabel(gui::INTcoinAmount::FormatWithUnit(0, gui::UnitDisplayType::INT), this);

    summaryLayout->addWidget(new QLabel(tr("Quantity:")), 0, 0);
    summaryLayout->addWidget(m_labelQuantity, 0, 1);
    summaryLayout->addWidget(new QLabel(tr("Amount:")), 0, 2);
    summaryLayout->addWidget(m_labelAmount, 0, 3);
    summaryLayout->addWidget(new QLabel(tr("Fee:")), 0, 4);
    summaryLayout->addWidget(m_labelFee, 0, 5);

    summaryLayout->addWidget(new QLabel(tr("After Fee:")), 1, 0);
    summaryLayout->addWidget(m_labelAfterFee, 1, 1);
    summaryLayout->addWidget(new QLabel(tr("Bytes:")), 1, 2);
    summaryLayout->addWidget(m_labelBytes, 1, 3);
    summaryLayout->addWidget(new QLabel(tr("Change:")), 1, 4);
    summaryLayout->addWidget(m_labelChange, 1, 5);

    summaryLayout->setColumnStretch(1, 1);
    summaryLayout->setColumnStretch(3, 1);
    summaryLayout->setColumnStretch(5, 1);

    mainLayout->addWidget(summaryGroup);

    // Change address section
    auto* changeLayout = new QHBoxLayout();
    m_checkCustomChange = new QCheckBox(tr("Custom change address:"), this);
    m_labelChangeAddress = new QLabel(this);
    m_labelChangeAddress->setTextInteractionFlags(Qt::TextSelectableByMouse);
    changeLayout->addWidget(m_checkCustomChange);
    changeLayout->addWidget(m_labelChangeAddress, 1);
    mainLayout->addLayout(changeLayout);

    connect(m_checkCustomChange, &QCheckBox::toggled, [this](bool checked) {
        if (!checked) {
            CoinControlState::ClearChangeAddress();
            m_labelChangeAddress->clear();
        }
    });

    // View mode and actions
    auto* actionLayout = new QHBoxLayout();

    auto* listMode = new QRadioButton(tr("List Mode"), this);
    auto* treeMode = new QRadioButton(tr("Tree Mode"), this);
    treeMode->setChecked(true);

    m_viewModeGroup = new QButtonGroup(this);
    m_viewModeGroup->addButton(listMode, 0);
    m_viewModeGroup->addButton(treeMode, 1);

    connect(listMode, &QRadioButton::toggled, this, &CoinControlDialog::radioListMode);
    connect(treeMode, &QRadioButton::toggled, this, &CoinControlDialog::radioTreeMode);

    actionLayout->addWidget(listMode);
    actionLayout->addWidget(treeMode);
    actionLayout->addStretch();

    m_selectAllButton = new QPushButton(tr("Select All"), this);
    connect(m_selectAllButton, &QPushButton::clicked, this, &CoinControlDialog::selectAll);
    actionLayout->addWidget(m_selectAllButton);

    auto* deselectAllButton = new QPushButton(tr("Deselect All"), this);
    connect(deselectAllButton, &QPushButton::clicked, this, &CoinControlDialog::deselectAll);
    actionLayout->addWidget(deselectAllButton);

    m_toggleLockButton = new QPushButton(tr("Toggle Lock"), this);
    connect(m_toggleLockButton, &QPushButton::clicked, this, &CoinControlDialog::toggleLockState);
    actionLayout->addWidget(m_toggleLockButton);

    m_labelLocked = new QLabel(this);
    actionLayout->addWidget(m_labelLocked);

    mainLayout->addLayout(actionLayout);

    // Tree widget (custom widget with keyboard shortcuts)
    m_treeWidget = new CoinControlTreeWidget(this);
    m_treeWidget->setColumnCount(8);
    m_treeWidget->setHeaderLabels({
        "",                 // Checkbox
        tr("Amount"),
        tr("Label"),
        tr("Address"),
        tr("Date"),
        tr("Confirmations"),
        tr("Transaction ID"),
        tr("Output Index")
    });
    m_treeWidget->setAlternatingRowColors(true);
    m_treeWidget->setRootIsDecorated(true);
    m_treeWidget->setSortingEnabled(true);
    m_treeWidget->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_treeWidget->setContextMenuPolicy(Qt::CustomContextMenu);

    // Column widths
    m_treeWidget->header()->resizeSection(COLUMN_CHECKBOX, 50);
    m_treeWidget->header()->resizeSection(COLUMN_AMOUNT, 120);
    m_treeWidget->header()->resizeSection(COLUMN_LABEL, 100);
    m_treeWidget->header()->setStretchLastSection(false);
    m_treeWidget->header()->setSectionResizeMode(COLUMN_ADDRESS, QHeaderView::Stretch);

    connect(m_treeWidget, &QTreeWidget::itemChanged,
            this, &CoinControlDialog::itemChanged);
    connect(m_treeWidget, &QTreeWidget::customContextMenuRequested,
            this, &CoinControlDialog::showContextMenu);

    mainLayout->addWidget(m_treeWidget, 1);

    // Button box
    auto* buttonBox = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttonBox, &QDialogButtonBox::accepted, this, &CoinControlDialog::accept);
    connect(buttonBox, &QDialogButtonBox::rejected, this, &QDialog::reject);
    mainLayout->addWidget(buttonBox);

    // Context menu
    m_contextMenu = new QMenu(this);
    m_contextMenu->addAction(tr("Copy Address"), this, &CoinControlDialog::copyAddress);
    m_contextMenu->addAction(tr("Copy Label"), this, &CoinControlDialog::copyLabel);
    m_contextMenu->addAction(tr("Copy Amount"), this, &CoinControlDialog::copyAmount);
    m_contextMenu->addAction(tr("Copy Transaction ID"), this, &CoinControlDialog::copyTransactionHash);
    m_contextMenu->addSeparator();
    m_contextMenu->addAction(tr("Lock Coin"), this, &CoinControlDialog::lockCoin);
    m_contextMenu->addAction(tr("Unlock Coin"), this, &CoinControlDialog::unlockCoin);
}

void CoinControlDialog::setModel(WalletModel* model)
{
    m_model = model;
    if (m_model) {
        updateView();
        updateLabels();
        updateLabelLocked();
    }
}

void CoinControlDialog::updateView()
{
    if (!m_model) return;

    m_treeWidget->clear();

    auto utxosResult = m_model->node()->ListUnspent(0);
    if (!utxosResult) return;
    const auto& utxos = *utxosResult;

    if (m_treeMode) {
        // Group by address
        QMap<QString, QTreeWidgetItem*> addressItems;

        for (const auto& utxo : utxos) {
            QString addr = QString::fromStdString(utxo.address);

            QTreeWidgetItem* parent = addressItems.value(addr);
            if (!parent) {
                parent = new QTreeWidgetItem(m_treeWidget);
                parent->setText(COLUMN_ADDRESS, addr);
                parent->setText(COLUMN_LABEL, QString::fromStdString(utxo.label));
                parent->setData(COLUMN_AMOUNT, Qt::UserRole, QVariant::fromValue<int64_t>(0));
                parent->setFlags(parent->flags() | Qt::ItemIsUserCheckable);
                parent->setCheckState(COLUMN_CHECKBOX, Qt::Unchecked);
                addressItems[addr] = parent;
            }

            // Create child item for this UTXO
            COutPoint outpoint(uint256::FromHex(utxo.txid).value_or(uint256()), utxo.vout);
            bool isLocked = CoinControlState::IsLocked(outpoint);

            auto* item = createTreeItem(
                QString::fromStdString(utxo.txid),
                utxo.vout,
                utxo.amount,
                addr,
                QString::fromStdString(utxo.label),
                utxo.confirmations,
                utxo.timestamp,
                isLocked);

            parent->addChild(item);

            // Update parent amount
            int64_t parentAmount = parent->data(COLUMN_AMOUNT, Qt::UserRole).toLongLong();
            parentAmount += utxo.amount;
            parent->setData(COLUMN_AMOUNT, Qt::UserRole, QVariant::fromValue(parentAmount));
            parent->setText(COLUMN_AMOUNT, gui::INTcoinAmount::FormatWithUnit(parentAmount, gui::UnitDisplayType::INT));
        }
    } else {
        // List mode - flat list
        for (const auto& utxo : utxos) {
            COutPoint outpoint(uint256::FromHex(utxo.txid).value_or(uint256()), utxo.vout);
            bool isLocked = CoinControlState::IsLocked(outpoint);

            auto* item = createTreeItem(
                QString::fromStdString(utxo.txid),
                utxo.vout,
                utxo.amount,
                QString::fromStdString(utxo.address),
                QString::fromStdString(utxo.label),
                utxo.confirmations,
                utxo.timestamp,
                isLocked);

            m_treeWidget->addTopLevelItem(item);
        }
    }

    // Restore selection state
    for (int i = 0; i < m_treeWidget->topLevelItemCount(); ++i) {
        auto* item = m_treeWidget->topLevelItem(i);
        if (m_treeMode && item->childCount() > 0) {
            // Check children
            bool allSelected = true;
            for (int j = 0; j < item->childCount(); ++j) {
                auto* child = item->child(j);
                QString txid = child->text(COLUMN_TXHASH);
                uint32_t vout = child->text(COLUMN_VOUT_INDEX).toUInt();
                COutPoint outpoint(uint256::FromHex(txid.toStdString()).value_or(uint256()), vout);

                if (CoinControlState::IsSelected(outpoint)) {
                    child->setCheckState(COLUMN_CHECKBOX, Qt::Checked);
                } else {
                    allSelected = false;
                }
            }
            item->setCheckState(COLUMN_CHECKBOX, allSelected ? Qt::Checked : Qt::Unchecked);
        } else {
            QString txid = item->text(COLUMN_TXHASH);
            uint32_t vout = item->text(COLUMN_VOUT_INDEX).toUInt();
            COutPoint outpoint(uint256::FromHex(txid.toStdString()).value_or(uint256()), vout);

            if (CoinControlState::IsSelected(outpoint)) {
                item->setCheckState(COLUMN_CHECKBOX, Qt::Checked);
            }
        }
    }

    m_treeWidget->expandAll();
}

QTreeWidgetItem* CoinControlDialog::createTreeItem(const QString& txid, uint32_t vout,
                                                    int64_t amount, const QString& address,
                                                    const QString& label, int confirmations,
                                                    int64_t date, bool locked)
{
    auto* item = new QTreeWidgetItem();

    item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
    item->setCheckState(COLUMN_CHECKBOX, Qt::Unchecked);

    item->setText(COLUMN_AMOUNT, gui::INTcoinAmount::FormatWithUnit(amount, gui::UnitDisplayType::INT));
    item->setData(COLUMN_AMOUNT, Qt::UserRole, QVariant::fromValue(amount));
    item->setTextAlignment(COLUMN_AMOUNT, Qt::AlignRight | Qt::AlignVCenter);

    item->setText(COLUMN_LABEL, label);
    item->setText(COLUMN_ADDRESS, address);

    QDateTime dateTime = QDateTime::fromSecsSinceEpoch(date);
    item->setText(COLUMN_DATE, QLocale::system().toString(dateTime, QLocale::ShortFormat));
    item->setData(COLUMN_DATE, Qt::UserRole, QVariant::fromValue(date));

    item->setText(COLUMN_CONFIRMATIONS, QString::number(confirmations));
    item->setData(COLUMN_CONFIRMATIONS, Qt::UserRole, confirmations);

    item->setText(COLUMN_TXHASH, txid);
    item->setText(COLUMN_VOUT_INDEX, QString::number(vout));

    if (locked) {
        item->setForeground(COLUMN_ADDRESS, QColor(128, 128, 128));
    }

    return item;
}

void CoinControlDialog::updateLabels()
{
    int64_t totalAmount = 0;
    int quantity = 0;

    // Helper lambda to process items recursively
    std::function<void(QTreeWidgetItem*)> processItem = [&](QTreeWidgetItem* item) {
        if (item->childCount() > 0) {
            // Parent node - process children
            for (int i = 0; i < item->childCount(); ++i) {
                processItem(item->child(i));
            }
        } else {
            // Leaf node - check if selected
            if (item->checkState(COLUMN_CHECKBOX) == Qt::Checked) {
                int64_t amount = item->data(COLUMN_AMOUNT, Qt::UserRole).toLongLong();
                totalAmount += amount;
                quantity++;
            }
        }
    };

    // Process all top-level items
    for (int i = 0; i < m_treeWidget->topLevelItemCount(); ++i) {
        processItem(m_treeWidget->topLevelItem(i));
    }

    // Update labels
    m_labelQuantity->setText(QString::number(quantity));
    m_labelAmount->setText(gui::INTcoinAmount::FormatWithUnit(totalAmount, gui::UnitDisplayType::INT));

    // Estimate transaction size (simplified)
    // Dilithium signatures are ~4627 bytes each
    int bytes = 10 + (quantity * (4627 + 40));  // Very rough estimate
    m_labelBytes->setText(QString::number(bytes));

    // Estimate fee (1 sat/byte minimum)
    int64_t fee = bytes;  // 1 sat/byte
    m_labelFee->setText(gui::INTcoinAmount::FormatWithUnit(fee, gui::UnitDisplayType::INT));

    int64_t afterFee = totalAmount - fee;
    m_labelAfterFee->setText(gui::INTcoinAmount::FormatWithUnit(afterFee > 0 ? afterFee : 0, gui::UnitDisplayType::INT));

    // Change (assuming we're sending exact amount)
    m_labelChange->setText(gui::INTcoinAmount::FormatWithUnit(0, gui::UnitDisplayType::INT));
}

void CoinControlDialog::updateLabelLocked()
{
    size_t lockedCount = CoinControlState::GetLockedCount();
    if (lockedCount == 0) {
        m_labelLocked->setText(tr("(no locked coins)"));
    } else {
        m_labelLocked->setText(tr("(%1 locked)").arg(lockedCount));
    }
}

void CoinControlDialog::accept()
{
    QDialog::accept();
}

void CoinControlDialog::showContextMenu(const QPoint& point)
{
    auto* item = m_treeWidget->itemAt(point);
    if (item) {
        m_contextMenu->exec(m_treeWidget->viewport()->mapToGlobal(point));
    }
}

void CoinControlDialog::copyAddress()
{
    auto* item = m_treeWidget->currentItem();
    if (item) {
        gui::CopyToClipboardWithAutoClear(item->text(COLUMN_ADDRESS), 30000, this);
    }
}

void CoinControlDialog::copyLabel()
{
    auto* item = m_treeWidget->currentItem();
    if (item) {
        QApplication::clipboard()->setText(item->text(COLUMN_LABEL));
    }
}

void CoinControlDialog::copyAmount()
{
    auto* item = m_treeWidget->currentItem();
    if (item) {
        QApplication::clipboard()->setText(item->text(COLUMN_AMOUNT));
    }
}

void CoinControlDialog::copyTransactionHash()
{
    auto* item = m_treeWidget->currentItem();
    if (item) {
        QApplication::clipboard()->setText(item->text(COLUMN_TXHASH));
    }
}

void CoinControlDialog::lockCoin()
{
    auto* item = m_treeWidget->currentItem();
    if (!item) return;

    // Get outpoint from item
    QString txid = item->text(COLUMN_TXHASH);
    uint32_t vout = item->text(COLUMN_VOUT_INDEX).toUInt();

    if (txid.isEmpty()) {
        // This is a parent node, lock all children
        for (int i = 0; i < item->childCount(); ++i) {
            auto* child = item->child(i);
            QString childTxid = child->text(COLUMN_TXHASH);
            uint32_t childVout = child->text(COLUMN_VOUT_INDEX).toUInt();
            COutPoint outpoint(uint256::FromHex(childTxid.toStdString()).value_or(uint256()), childVout);
            CoinControlState::Lock(outpoint);
            child->setForeground(COLUMN_ADDRESS, QColor(128, 128, 128));
            child->setCheckState(COLUMN_CHECKBOX, Qt::Unchecked);
        }
    } else {
        COutPoint outpoint(uint256::FromHex(txid.toStdString()).value_or(uint256()), vout);
        CoinControlState::Lock(outpoint);
        item->setForeground(COLUMN_ADDRESS, QColor(128, 128, 128));
        item->setCheckState(COLUMN_CHECKBOX, Qt::Unchecked);
    }

    updateLabelLocked();
    updateLabels();
}

void CoinControlDialog::unlockCoin()
{
    auto* item = m_treeWidget->currentItem();
    if (!item) return;

    // Get outpoint from item
    QString txid = item->text(COLUMN_TXHASH);
    uint32_t vout = item->text(COLUMN_VOUT_INDEX).toUInt();

    if (txid.isEmpty()) {
        // This is a parent node, unlock all children
        for (int i = 0; i < item->childCount(); ++i) {
            auto* child = item->child(i);
            QString childTxid = child->text(COLUMN_TXHASH);
            uint32_t childVout = child->text(COLUMN_VOUT_INDEX).toUInt();
            COutPoint outpoint(uint256::FromHex(childTxid.toStdString()).value_or(uint256()), childVout);
            CoinControlState::Unlock(outpoint);
            child->setForeground(COLUMN_ADDRESS, palette().color(QPalette::Text));
        }
    } else {
        COutPoint outpoint(uint256::FromHex(txid.toStdString()).value_or(uint256()), vout);
        CoinControlState::Unlock(outpoint);
        item->setForeground(COLUMN_ADDRESS, palette().color(QPalette::Text));
    }

    updateLabelLocked();
    updateLabels();
}

void CoinControlDialog::clipboardQuantity()
{
    QApplication::clipboard()->setText(m_labelQuantity->text());
}

void CoinControlDialog::clipboardAmount()
{
    QApplication::clipboard()->setText(m_labelAmount->text());
}

void CoinControlDialog::clipboardFee()
{
    QApplication::clipboard()->setText(m_labelFee->text());
}

void CoinControlDialog::clipboardAfterFee()
{
    QApplication::clipboard()->setText(m_labelAfterFee->text());
}

void CoinControlDialog::clipboardBytes()
{
    QApplication::clipboard()->setText(m_labelBytes->text());
}

void CoinControlDialog::clipboardChange()
{
    QApplication::clipboard()->setText(m_labelChange->text());
}

void CoinControlDialog::radioListMode(bool checked)
{
    if (checked) {
        m_treeMode = false;
        updateView();
    }
}

void CoinControlDialog::radioTreeMode(bool checked)
{
    if (checked) {
        m_treeMode = true;
        updateView();
    }
}

void CoinControlDialog::itemChanged(QTreeWidgetItem* item, int column)
{
    if (column != COLUMN_CHECKBOX) return;

    bool checked = item->checkState(COLUMN_CHECKBOX) == Qt::Checked;

    // If this is a parent item with children, update all children
    if (item->childCount() > 0) {
        for (int i = 0; i < item->childCount(); ++i) {
            auto* child = item->child(i);
            child->setCheckState(COLUMN_CHECKBOX, checked ? Qt::Checked : Qt::Unchecked);
        }
    } else {
        // This is a leaf item - update selection state
        QString txid = item->text(COLUMN_TXHASH);
        uint32_t vout = item->text(COLUMN_VOUT_INDEX).toUInt();
        COutPoint outpoint(uint256::FromHex(txid.toStdString()).value_or(uint256()), vout);

        if (checked) {
            CoinControlState::Select(outpoint);
        } else {
            CoinControlState::Unselect(outpoint);
        }

        // Update parent check state if exists
        auto* parent = item->parent();
        if (parent) {
            bool allChecked = true;
            bool anyChecked = false;
            for (int i = 0; i < parent->childCount(); ++i) {
                if (parent->child(i)->checkState(COLUMN_CHECKBOX) == Qt::Checked) {
                    anyChecked = true;
                } else {
                    allChecked = false;
                }
            }

            // Block signals to prevent recursion
            m_treeWidget->blockSignals(true);
            if (allChecked) {
                parent->setCheckState(COLUMN_CHECKBOX, Qt::Checked);
            } else if (anyChecked) {
                parent->setCheckState(COLUMN_CHECKBOX, Qt::PartiallyChecked);
            } else {
                parent->setCheckState(COLUMN_CHECKBOX, Qt::Unchecked);
            }
            m_treeWidget->blockSignals(false);
        }
    }

    updateLabels();
    Q_EMIT selectionChanged();
}

void CoinControlDialog::selectAll()
{
    for (int i = 0; i < m_treeWidget->topLevelItemCount(); ++i) {
        auto* item = m_treeWidget->topLevelItem(i);
        item->setCheckState(COLUMN_CHECKBOX, Qt::Checked);
    }
}

void CoinControlDialog::deselectAll()
{
    CoinControlState::Clear();
    for (int i = 0; i < m_treeWidget->topLevelItemCount(); ++i) {
        auto* item = m_treeWidget->topLevelItem(i);
        item->setCheckState(COLUMN_CHECKBOX, Qt::Unchecked);
    }
    updateLabels();
}

void CoinControlDialog::toggleLockState()
{
    // Get selected items
    QList<QTreeWidgetItem*> selectedItems = m_treeWidget->selectedItems();
    if (selectedItems.isEmpty()) {
        // If nothing selected, use current item
        auto* current = m_treeWidget->currentItem();
        if (current) {
            selectedItems.append(current);
        }
    }

    for (auto* item : selectedItems) {
        QString txid = item->text(COLUMN_TXHASH);

        if (txid.isEmpty() && item->childCount() > 0) {
            // Parent node - toggle all children
            for (int i = 0; i < item->childCount(); ++i) {
                auto* child = item->child(i);
                toggleLockForItem(child);
            }
        } else if (!txid.isEmpty()) {
            // Leaf node
            toggleLockForItem(item);
        }
    }

    updateLabelLocked();
    updateLabels();
}

void CoinControlDialog::toggleLockForItem(QTreeWidgetItem* item)
{
    QString txid = item->text(COLUMN_TXHASH);
    uint32_t vout = item->text(COLUMN_VOUT_INDEX).toUInt();

    if (txid.isEmpty()) return;

    COutPoint outpoint(uint256::FromHex(txid.toStdString()).value_or(uint256()), vout);

    if (CoinControlState::IsLocked(outpoint)) {
        // Currently locked - unlock it
        CoinControlState::Unlock(outpoint);
        item->setForeground(COLUMN_ADDRESS, palette().color(QPalette::Text));
    } else {
        // Currently unlocked - lock it
        CoinControlState::Lock(outpoint);
        item->setForeground(COLUMN_ADDRESS, QColor(128, 128, 128));
        item->setCheckState(COLUMN_CHECKBOX, Qt::Unchecked);
    }
}

QString CoinControlDialog::formatAmount(int64_t amount)
{
    return gui::INTcoinAmount::FormatWithUnit(amount, gui::UnitDisplayType::INT);
}

bool CoinControlDialog::sortComparator(const QTreeWidgetItem* a, const QTreeWidgetItem* b, int column)
{
    switch (column) {
    case COLUMN_AMOUNT:
    case COLUMN_DATE:
    case COLUMN_CONFIRMATIONS:
        return a->data(column, Qt::UserRole).toLongLong() < b->data(column, Qt::UserRole).toLongLong();
    default:
        return a->text(column).compare(b->text(column), Qt::CaseInsensitive) < 0;
    }
}
