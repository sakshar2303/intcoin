// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_DIALOGS_TRANSACTIONDETAILSDIALOG_H
#define INTCOIN_QT_DIALOGS_TRANSACTIONDETAILSDIALOG_H

#include <primitives/uint256.h>
#include <consensus/amount.h>

#include <QDialog>

class QLabel;
class QPlainTextEdit;
class QPushButton;

namespace gui {

class INodeInterface;

/**
 * Dialog showing detailed transaction information.
 *
 * Displays transaction ID, status, inputs/outputs, fee analysis,
 * and raw transaction data with copy functionality.
 */
class TransactionDetailsDialog : public QDialog
{
    Q_OBJECT

public:
    explicit TransactionDetailsDialog(INodeInterface* nodeInterface,
                                      const uint256& txid,
                                      QWidget* parent = nullptr);
    ~TransactionDetailsDialog() override = default;

    /** Check if transaction can be abandoned */
    bool canAbandon() const;

    /** Check if transaction fee can be bumped (RBF) */
    bool canBumpFee() const;

Q_SIGNALS:
    /** Emitted if user abandons the transaction */
    void transactionAbandoned(const uint256& txid);

    /** Emitted if user bumps the fee (RBF) */
    void feeBumped(const uint256& originalTxid, const uint256& newTxid);

private Q_SLOTS:
    void onCopyTxid();
    void onCopyRawTx();
    void onAbandon();
    void onBumpFee();

private:
    void setupUI();
    void loadTransaction();
    QString formatInputs() const;
    QString formatOutputs() const;

    INodeInterface* m_nodeInterface{nullptr};
    uint256 m_txid;

    // Transaction data (cached for display)
    int64_t m_time{0};
    int m_confirmations{0};
    CAmount m_amount{0};
    CAmount m_fee{0};
    std::string m_category;
    std::string m_address;
    std::string m_label;
    bool m_abandoned{false};
    bool m_signalsRbf{false};
    std::string m_rawHex;

    // UI elements
    QLabel* m_txidLabel{nullptr};
    QLabel* m_statusLabel{nullptr};
    QLabel* m_dateLabel{nullptr};
    QLabel* m_typeLabel{nullptr};
    QLabel* m_addressLabel{nullptr};
    QLabel* m_amountLabel{nullptr};
    QLabel* m_feeLabel{nullptr};
    QLabel* m_confirmationsLabel{nullptr};
    QPlainTextEdit* m_rawTxEdit{nullptr};
    QPushButton* m_copyTxidBtn{nullptr};
    QPushButton* m_copyRawBtn{nullptr};
    QPushButton* m_abandonBtn{nullptr};
    QPushButton* m_bumpFeeBtn{nullptr};
    QPushButton* m_closeBtn{nullptr};
};

} // namespace gui

#endif // INTCOIN_QT_DIALOGS_TRANSACTIONDETAILSDIALOG_H
