// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_SENDCOINSPAGE_H
#define INTCOIN_QT_SENDCOINSPAGE_H

#include <qt/sendcoinsentry.h>
#include <qt/unitdisplaytype.h>

#include <consensus/amount.h>

#include <QWidget>
#include <QList>
#include <QTimer>

class QLabel;
class QPushButton;
class QScrollArea;
class QVBoxLayout;
class QSlider;
class QCheckBox;
class QButtonGroup;
class WalletModel;

namespace gui {

class AddressTableModel;

/**
 * Send coins page widget.
 *
 * Allows users to construct and send transactions.
 */
class SendCoinsPage : public QWidget {
    Q_OBJECT

public:
    explicit SendCoinsPage(QWidget* parent = nullptr);
    ~SendCoinsPage() override = default;

    /**
     * Set the address book model.
     */
    void SetAddressTableModel(AddressTableModel* model);

    /**
     * Set the wallet model for address book dialog.
     */
    void SetWalletModel(::WalletModel* model);

    /**
     * Set the display unit.
     */
    void SetDisplayUnit(UnitDisplayType unit);

    /**
     * Set the available balance.
     */
    void SetBalance(CAmount balance);

    /**
     * Get all recipient entries.
     */
    QList<SendCoinsRecipient> GetRecipients() const;

    /**
     * Clear all entries.
     */
    void Clear();

    /**
     * Add a new recipient entry.
     */
    SendCoinsEntry* AddEntry();

    /**
     * Prepare the transaction for sending.
     *
     * @return true if preparation successful
     */
    bool PrepareTransaction();

    /**
     * Set recipient data (e.g., from URI or payment request).
     * Clears existing entries and creates one with the provided data.
     */
    void SetRecipient(const SendCoinsRecipient& recipient);

public Q_SLOTS:
    /**
     * Set a recipient address (e.g., from address book or URI).
     */
    void SetAddress(const QString& address);

    /**
     * Update the fee display.
     */
    void UpdateFee();

    /**
     * Handle send transaction result.
     * Re-enables UI after send completes or fails.
     *
     * @param success True if transaction was sent successfully
     * @param message Result message to display (error or txid)
     */
    void OnSendResult(bool success, const QString& message);

Q_SIGNALS:
    /**
     * Emitted when send is clicked and validated.
     */
    void sendCoins(const QList<SendCoinsRecipient>& recipients, CAmount fee);

    /**
     * Emitted when cancel is clicked.
     */
    void cancelled();

private Q_SLOTS:
    void OnAddRecipientClicked();
    void OnClearAllClicked();
    void OnSendClicked();
    void OnCancelClicked();
    void OnEntryRemoved(SendCoinsEntry* entry);
    void OnAmountChanged();
    void OnFeeSliderChanged(int value);
    void OnFeePresetClicked(int presetId);
    void OnUseRecommendedFeeToggled(bool checked);
    void OnSmartFeeUpdated();

private:
    void SetupUI();
    void UpdateTotalDisplay();
    void UpdateFeeDisplay();
    void UpdateSmartFeeEstimate();
    void UpdateConfirmationTimeLabel();
    CAmount CalculateTotalAmount() const;
    CAmount CalculateFee() const;
    int GetConfirmationTarget() const;
    int EstimateTransactionSize() const;
    QString FormatConfirmationTime(int blocks) const;

    // UI elements
    QVBoxLayout* mainLayout_{nullptr};
    QScrollArea* scrollArea_{nullptr};
    QWidget* entriesWidget_{nullptr};
    QVBoxLayout* entriesLayout_{nullptr};

    QPushButton* addRecipientButton_{nullptr};
    QPushButton* clearAllButton_{nullptr};

    QLabel* balanceLabel_{nullptr};
    QLabel* totalAmountLabel_{nullptr};
    QLabel* feeLabel_{nullptr};
    QLabel* totalWithFeeLabel_{nullptr};

    // Fee section UI
    QSlider* feeSlider_{nullptr};
    QLabel* feeRateLabel_{nullptr};
    QLabel* confirmTimeLabel_{nullptr};
    QLabel* estimatedFeeLabel_{nullptr};
    QLabel* txSizeLabel_{nullptr};
    QCheckBox* subtractFeeCheckbox_{nullptr};
    QCheckBox* useRecommendedFeeCheckbox_{nullptr};

    // Fee preset buttons
    QPushButton* economyButton_{nullptr};
    QPushButton* normalButton_{nullptr};
    QPushButton* priorityButton_{nullptr};
    QButtonGroup* feePresetGroup_{nullptr};

    QPushButton* sendButton_{nullptr};
    QPushButton* cancelButton_{nullptr};

    // Data
    QList<SendCoinsEntry*> entries_;
    AddressTableModel* addressModel_{nullptr};
    ::WalletModel* walletModel_{nullptr};
    UnitDisplayType displayUnit_{UnitDisplayType::INT};
    CAmount balance_{0};
    int feeLevel_{5};  // 1-10 scale
    bool isSending_{false};  // Prevents double-click during send

    // Smart fee state
    CAmount smartFeeRate_{0};  // Fee rate from estimatesmartfee (base units per KB)
    bool useRecommendedFee_{true};  // Use fee from estimatesmartfee
    QTimer* smartFeeTimer_{nullptr};  // Timer to refresh fee estimates
};

} // namespace gui

#endif // INTCOIN_QT_SENDCOINSPAGE_H
