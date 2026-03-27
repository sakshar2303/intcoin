// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_DIALOGS_COINCONTROLDIALOG_H
#define INTCOIN_QT_DIALOGS_COINCONTROLDIALOG_H

#include <consensus/amount.h>
#include <primitives/transaction.h>

#include <QDialog>
#include <QSet>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QTreeView;

namespace gui {

class INodeInterface;

class CoinControlModel;

/**
 * Dialog for advanced UTXO selection (coin control).
 *
 * Allows users to manually select which unspent outputs to use
 * in a transaction, providing control over privacy and fees.
 */
class CoinControlDialog : public QDialog {
    Q_OBJECT

public:
    explicit CoinControlDialog(INodeInterface* nodeInterface, QWidget* parent = nullptr);
    ~CoinControlDialog() override = default;

    // Get selected coins
    QSet<COutPoint> selectedCoins() const;
    CAmount selectedAmount() const;

    // Set required amount for visual feedback
    void setRequiredAmount(CAmount amount);

public Q_SLOTS:
    void accept() override;

private Q_SLOTS:
    void onSelectAll();
    void onSelectNone();
    void onToggleLock();
    void onLockSelected();
    void onUnlockAll();
    void onTreeModeChanged(int index);
    void onMinAmountChanged();
    void onMinConfChanged(int value);
    void onShowLockedChanged(Qt::CheckState state);
    void onSelectionChanged();
    void onContextMenu(const QPoint& pos);

private:
    void setupUI();
    void updateSummary();

    INodeInterface* m_nodeInterface{nullptr};
    CoinControlModel* m_model{nullptr};

    // Views
    QTreeView* m_treeView{nullptr};

    // Filters
    QComboBox* m_viewModeCombo{nullptr};
    QLineEdit* m_minAmountEdit{nullptr};
    QSpinBox* m_minConfSpin{nullptr};
    QCheckBox* m_showLockedCheck{nullptr};

    // Actions
    QPushButton* m_selectAllBtn{nullptr};
    QPushButton* m_selectNoneBtn{nullptr};
    QPushButton* m_lockSelectedBtn{nullptr};
    QPushButton* m_unlockAllBtn{nullptr};

    // Summary
    QLabel* m_quantityLabel{nullptr};
    QLabel* m_amountLabel{nullptr};
    QLabel* m_feeLabel{nullptr};
    QLabel* m_afterFeeLabel{nullptr};
    QLabel* m_changeLabel{nullptr};

    // Required amount for comparison
    CAmount m_requiredAmount{0};

    // Buttons
    QPushButton* m_okBtn{nullptr};
    QPushButton* m_cancelBtn{nullptr};
};

} // namespace gui

#endif // INTCOIN_QT_DIALOGS_COINCONTROLDIALOG_H
