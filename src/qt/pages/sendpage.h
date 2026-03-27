// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_PAGES_SENDPAGE_H
#define INTCOIN_QT_PAGES_SENDPAGE_H

#include <qt/models/sendcoinsrecipient.h>
#include <consensus/amount.h>
#include <primitives/transaction.h>

#include <QSet>
#include <QWidget>
#include <vector>

class QLabel;
class QPushButton;
class QScrollArea;
class QVBoxLayout;

namespace gui {

class FeeEstimationWidget;
class INodeInterface;
class SendCoinsEntry;

/**
 * Main page for sending transactions.
 *
 * Contains recipient entries, fee selection, and send controls.
 */
class SendPage : public QWidget
{
    Q_OBJECT

public:
    explicit SendPage(INodeInterface* nodeInterface, QWidget* parent = nullptr);
    ~SendPage() override = default;

    /** Clear all entries and reset to default state */
    void clear();

    /** Set balance for display */
    void setBalance(CAmount confirmed, CAmount pending, CAmount immature);

    /** Parse and fill from a intcoin: URI */
    bool handlePaymentRequest(const QString& uri);

    /** Set recipient address and optional label (for address book integration) */
    void setRecipient(const QString& address, const QString& label = QString());

Q_SIGNALS:
    /** Emitted when a transaction is successfully sent */
    void transactionSent(const QString& txid);

private Q_SLOTS:
    void onAddRecipient();
    void onRemoveEntry(SendCoinsEntry* entry);
    void onSendClicked();
    void onClearClicked();
    void onDataChanged();
    void onFeeRateChanged(int64_t feeRate);
    void onCoinControlClicked();

private:
    void setupUI();
    void updateTotalDisplay();
    bool validateEntries();
    SendCoinsEntry* addEntry();
    void updateRemovability();
    void unlockWalletIfNeeded();

    INodeInterface* m_nodeInterface{nullptr};

    // Balance display
    QLabel* m_balanceLabel{nullptr};
    CAmount m_confirmedBalance{0};
    CAmount m_pendingBalance{0};

    // Recipients
    QScrollArea* m_entriesScroll{nullptr};
    QWidget* m_entriesWidget{nullptr};
    QVBoxLayout* m_entriesLayout{nullptr};
    std::vector<SendCoinsEntry*> m_entries;

    // Fee
    FeeEstimationWidget* m_feeWidget{nullptr};

    // Totals
    QLabel* m_totalAmountLabel{nullptr};
    QLabel* m_feeEstimateLabel{nullptr};
    QLabel* m_grandTotalLabel{nullptr};

    // Buttons
    QPushButton* m_addRecipientBtn{nullptr};
    QPushButton* m_sendBtn{nullptr};
    QPushButton* m_clearBtn{nullptr};

    // Coin control
    QPushButton* m_coinControlBtn{nullptr};
    QLabel* m_coinControlLabel{nullptr};
    QSet<COutPoint> m_selectedCoins;
    bool m_useCoinControl{false};

    // State
    CAmount m_currentTotal{0};
    CAmount m_estimatedFee{0};
};

} // namespace gui

#endif // INTCOIN_QT_PAGES_SENDPAGE_H
