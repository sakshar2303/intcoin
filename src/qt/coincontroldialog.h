// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_COINCONTROLDIALOG_H
#define INTCOIN_QT_COINCONTROLDIALOG_H

#include <primitives/transaction.h>

#include <QAbstractButton>
#include <QDialog>
#include <QMutex>
#include <QTreeWidgetItem>

#include <set>

class CoinControlTreeWidget;
class PlatformStyle;
class WalletModel;

QT_BEGIN_NAMESPACE
class QButtonGroup;
class QCheckBox;
class QFrame;
class QLabel;
class QMenu;
class QPushButton;
class QTreeWidget;
QT_END_NAMESPACE

/**
 * Tree widget item data columns for coin control.
 */
enum CoinControlColumns {
    COLUMN_CHECKBOX = 0,
    COLUMN_AMOUNT,
    COLUMN_LABEL,
    COLUMN_ADDRESS,
    COLUMN_DATE,
    COLUMN_CONFIRMATIONS,
    COLUMN_TXHASH,
    COLUMN_VOUT_INDEX
};

/**
 * Coin control state - selected coins for transaction.
 *
 * Static class that maintains the set of selected coins across
 * the application. Used by SendCoinsDialog.
 */
class CoinControlState
{
public:
    /**
     * Check if a specific UTXO is selected.
     */
    static bool IsSelected(const COutPoint& outpoint);

    /**
     * Select a UTXO.
     */
    static void Select(const COutPoint& outpoint);

    /**
     * Unselect a UTXO.
     */
    static void Unselect(const COutPoint& outpoint);

    /**
     * Toggle selection of a UTXO.
     */
    static void Toggle(const COutPoint& outpoint);

    /**
     * Clear all selections.
     */
    static void Clear();

    /**
     * Get all selected UTXOs (returns copy for thread safety).
     */
    static std::set<COutPoint> GetSelected();

    /**
     * Check if any UTXOs are selected.
     */
    static bool HasSelected();

    /**
     * Set custom change address.
     */
    static void SetChangeAddress(const QString& address);

    /**
     * Get custom change address.
     */
    static QString GetChangeAddress();

    /**
     * Check if custom change address is set.
     */
    static bool HasChangeAddress();

    /**
     * Clear custom change address.
     */
    static void ClearChangeAddress();

    // =========================================================================
    // Coin Locking
    // =========================================================================

    /**
     * Lock a UTXO (prevent it from being spent).
     */
    static void Lock(const COutPoint& outpoint);

    /**
     * Unlock a locked UTXO.
     */
    static void Unlock(const COutPoint& outpoint);

    /**
     * Check if a UTXO is locked.
     */
    static bool IsLocked(const COutPoint& outpoint);

    /**
     * Get all locked UTXOs (returns copy for thread safety).
     */
    static std::set<COutPoint> GetLocked();

    /**
     * Get count of locked UTXOs.
     */
    static size_t GetLockedCount();

    /**
     * Clear all locked coins.
     */
    static void ClearLocked();

    // =========================================================================
    // Persistence
    // =========================================================================

    /**
     * Save locked coins to QSettings.
     * Called during application shutdown.
     */
    static void SaveLocked();

    /**
     * Load locked coins from QSettings.
     * Called during application startup.
     */
    static void LoadLocked();

private:
    static QMutex s_mutex;
    static std::set<COutPoint> s_selected;
    static std::set<COutPoint> s_locked;
    static QString s_changeAddress;
};

/**
 * Coin control dialog.
 *
 * Allows users to manually select which UTXOs to use in a transaction.
 * Provides tree view of UTXOs grouped by address with selection checkboxes.
 */
class CoinControlDialog : public QDialog
{
    Q_OBJECT

public:
    explicit CoinControlDialog(const PlatformStyle* platformStyle,
                              QWidget* parent = nullptr);
    ~CoinControlDialog();

    /**
     * Set the wallet model.
     */
    void setModel(WalletModel* model);

    /**
     * Update the UTXO list.
     */
    void updateView();

    /**
     * Update summary labels.
     */
    void updateLabels();

    /**
     * Format amount for display.
     */
    static QString formatAmount(int64_t amount);

    /**
     * Sort column comparator.
     */
    static bool sortComparator(const QTreeWidgetItem* a, const QTreeWidgetItem* b, int column);

public Q_SLOTS:
    void accept() override;

private Q_SLOTS:
    void showContextMenu(const QPoint& point);
    void copyAddress();
    void copyLabel();
    void copyAmount();
    void copyTransactionHash();
    void lockCoin();
    void unlockCoin();
    void clipboardQuantity();
    void clipboardAmount();
    void clipboardFee();
    void clipboardAfterFee();
    void clipboardBytes();
    void clipboardChange();
    void radioListMode(bool checked);
    void radioTreeMode(bool checked);
    void itemChanged(QTreeWidgetItem* item, int column);
    void selectAll();
    void deselectAll();
    void toggleLockState();
    void updateLabelLocked();

Q_SIGNALS:
    void selectionChanged();

private:
    WalletModel* m_model{nullptr};
    const PlatformStyle* m_platformStyle;

    // View mode
    bool m_treeMode{true};

    // UI elements
    CoinControlTreeWidget* m_treeWidget{nullptr};
    QButtonGroup* m_viewModeGroup{nullptr};
    QPushButton* m_selectAllButton{nullptr};
    QPushButton* m_toggleLockButton{nullptr};
    QLabel* m_labelLocked{nullptr};

    // Summary labels
    QLabel* m_labelQuantity{nullptr};
    QLabel* m_labelAmount{nullptr};
    QLabel* m_labelFee{nullptr};
    QLabel* m_labelAfterFee{nullptr};
    QLabel* m_labelBytes{nullptr};
    QLabel* m_labelChange{nullptr};

    // Change address
    QCheckBox* m_checkCustomChange{nullptr};
    QLabel* m_labelChangeAddress{nullptr};

    // Context menu
    QMenu* m_contextMenu{nullptr};

    void createUI();
    void sortView(int column, Qt::SortOrder order);
    void toggleLockForItem(QTreeWidgetItem* item);
    QTreeWidgetItem* createTreeItem(const QString& txid, uint32_t vout,
                                    int64_t amount, const QString& address,
                                    const QString& label, int confirmations,
                                    int64_t date, bool locked);
};

#endif // INTCOIN_QT_COINCONTROLDIALOG_H
