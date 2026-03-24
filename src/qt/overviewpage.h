// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_OVERVIEWPAGE_H
#define INTCOIN_QT_OVERVIEWPAGE_H

#include <qt/unitdisplaytype.h>

#include <consensus/amount.h>

#include <QWidget>

class QLabel;
class QListView;
class QVBoxLayout;

namespace gui {

class TransactionFilterProxy;
class TransactionTableModel;

/**
 * Overview/dashboard page widget.
 *
 * Shows wallet balance summary and recent transactions.
 */
class OverviewPage : public QWidget {
    Q_OBJECT

public:
    explicit OverviewPage(QWidget* parent = nullptr);
    ~OverviewPage() override = default;

    /**
     * Set the transaction model for recent transactions display.
     */
    void SetTransactionModel(TransactionTableModel* model);

    /**
     * Set the display unit for amounts.
     */
    void SetDisplayUnit(UnitDisplayType unit);

    /**
     * Set privacy mode (mask sensitive values).
     *
     * @param enabled True to mask balances and amounts
     */
    void SetPrivacyMode(bool enabled);

    /**
     * Check if privacy mode is enabled.
     */
    bool isPrivacyModeEnabled() const { return privacyMode_; }

public Q_SLOTS:
    /**
     * Update the balance display.
     *
     * @param balance Available (spendable) balance
     * @param unconfirmedBalance Unconfirmed balance
     * @param immatureBalance Immature (generated) balance
     * @param watchOnlyBalance Watch-only balance
     */
    void SetBalance(CAmount balance, CAmount unconfirmedBalance,
                   CAmount immatureBalance, CAmount watchOnlyBalance = 0);

    /**
     * Update sync progress.
     *
     * @param progress Progress percentage (0-100)
     * @param blocksRemaining Blocks remaining to sync
     */
    void SetSyncProgress(int progress, int blocksRemaining);

    /**
     * Update network status.
     *
     * @param connected Number of connected peers
     * @param inbound Number of inbound connections
     * @param outbound Number of outbound connections
     */
    void SetNetworkStatus(int connected, int inbound, int outbound);

    /**
     * Update mining status (if mining is enabled).
     *
     * @param mining True if currently mining
     * @param hashRate Current hash rate in H/s
     * @param blocksMined Number of blocks mined
     */
    void SetMiningStatus(bool mining, double hashRate, int blocksMined);

    /**
     * Refresh all displayed data.
     */
    void Refresh();

Q_SIGNALS:
    /**
     * Emitted when user clicks "Send" button.
     */
    void sendCoinsClicked();

    /**
     * Emitted when user clicks "Receive" button.
     */
    void receiveCoinsClicked();

    /**
     * Emitted when user clicks a recent transaction.
     */
    void transactionClicked(const QString& txid);

private:
    void SetupUI();
    void UpdateBalanceDisplay();
    QString FormatBalance(CAmount amount) const;

    // UI elements
    QVBoxLayout* mainLayout_{nullptr};

    // Balance section
    QLabel* balanceLabel_{nullptr};
    QLabel* balanceTitleLabel_{nullptr};
    QLabel* unconfirmedLabel_{nullptr};
    QLabel* immatureLabel_{nullptr};
    QLabel* totalLabel_{nullptr};

    // Recent transactions
    QLabel* recentTxLabel_{nullptr};
    QListView* recentTxView_{nullptr};

    // Status section
    QLabel* syncStatusLabel_{nullptr};
    QLabel* networkStatusLabel_{nullptr};
    QLabel* miningStatusLabel_{nullptr};

    // Data
    TransactionTableModel* txModel_{nullptr};
    TransactionFilterProxy* txFilterProxy_{nullptr};
    UnitDisplayType displayUnit_{UnitDisplayType::INT};

    CAmount balance_{0};
    CAmount unconfirmedBalance_{0};
    CAmount immatureBalance_{0};
    CAmount watchOnlyBalance_{0};

    // Privacy mode
    bool privacyMode_{false};
    static constexpr const char* MASKED_BALANCE = "########";

    // Maximum recent transactions to display
    static constexpr int MAX_RECENT_TRANSACTIONS = 5;
};

} // namespace gui

#endif // INTCOIN_QT_OVERVIEWPAGE_H
