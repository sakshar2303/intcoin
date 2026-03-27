// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_DIALOGS_CONFIRMSENDCOINSDIALOG_H
#define INTCOIN_QT_DIALOGS_CONFIRMSENDCOINSDIALOG_H

#include <qt/models/sendcoinsrecipient.h>
#include <consensus/amount.h>

#include <QDialog>
#include <vector>

class QLabel;
class QPushButton;
class QTableWidget;

namespace gui {

/**
 * Dialog to confirm a transaction before sending.
 *
 * Shows all recipients, amounts, fees, and total.
 * User must click "Confirm" to proceed.
 */
class ConfirmSendCoinsDialog : public QDialog
{
    Q_OBJECT

public:
    explicit ConfirmSendCoinsDialog(
        const std::vector<SendCoinsRecipient>& recipients,
        CAmount totalAmount,
        CAmount fee,
        int feeRate,
        QWidget* parent = nullptr);

    ~ConfirmSendCoinsDialog() override = default;

    /** Returns true if user confirmed the transaction */
    bool wasConfirmed() const { return m_confirmed; }

private Q_SLOTS:
    void onConfirmClicked();
    void onCancelClicked();

private:
    void setupUI();

    std::vector<SendCoinsRecipient> m_recipients;
    CAmount m_totalAmount;
    CAmount m_fee;
    int m_feeRate;
    bool m_confirmed{false};

    // UI elements
    QTableWidget* m_recipientTable{nullptr};
    QLabel* m_totalLabel{nullptr};
    QLabel* m_feeLabel{nullptr};
    QLabel* m_grandTotalLabel{nullptr};
    QPushButton* m_confirmBtn{nullptr};
    QPushButton* m_cancelBtn{nullptr};
};

} // namespace gui

#endif // INTCOIN_QT_DIALOGS_CONFIRMSENDCOINSDIALOG_H
