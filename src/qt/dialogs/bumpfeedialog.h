// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_DIALOGS_BUMPFEEDIALOG_H
#define INTCOIN_QT_DIALOGS_BUMPFEEDIALOG_H

#include <primitives/uint256.h>
#include <consensus/amount.h>

#include <QDialog>

class QLabel;
class QSpinBox;
class QComboBox;
class QPushButton;
class QCheckBox;
class QProgressBar;

namespace gui {

class INodeInterface;
class FeeEstimationWidget;

/**
 * Result of a fee bump operation.
 */
struct BumpFeeResult {
    bool success{false};
    uint256 newTxid;
    CAmount originalFee{0};
    CAmount newFee{0};
    std::string error;
    std::vector<std::string> warnings;
};

/**
 * Dialog for bumping the fee of an unconfirmed transaction using RBF.
 *
 * Allows users to increase the fee on a transaction that signals
 * Replace-By-Fee (BIP125) to speed up confirmation.
 *
 * Supports two modes:
 * - Direct bump: Signs and broadcasts immediately
 * - PST mode: Creates unsigned PST for external signing (hardware wallets)
 */
class BumpFeeDialog : public QDialog
{
    Q_OBJECT

public:
    /**
     * Create a fee bump dialog.
     *
     * @param nodeInterface Node interface for RPC/wallet access
     * @param txid Transaction ID to bump
     * @param parent Parent widget
     */
    explicit BumpFeeDialog(INodeInterface* nodeInterface,
                           const uint256& txid,
                           QWidget* parent = nullptr);
    ~BumpFeeDialog() override = default;

    /**
     * Get the result of the bump operation after dialog closes.
     */
    const BumpFeeResult& getResult() const { return m_result; }

    /**
     * Check if transaction can be bumped (RBF-enabled, unconfirmed, is ours).
     */
    bool canBumpFee() const { return m_canBump; }

    /**
     * Get reason why transaction cannot be bumped (if canBumpFee() is false).
     */
    const std::string& getCannotBumpReason() const { return m_cannotBumpReason; }

Q_SIGNALS:
    /**
     * Emitted when fee bump is successful.
     */
    void feeBumped(const uint256& originalTxid, const uint256& newTxid);

private Q_SLOTS:
    void onBumpFee();
    void onCreatePst();
    void onFeeRateChanged(int64_t feeRate);
    void updateEstimate();

private:
    void setupUI();
    void loadTransactionInfo();
    void checkCanBump();
    BumpFeeResult executeBumpFee(bool createPst);

    INodeInterface* m_nodeInterface{nullptr};
    uint256 m_txid;
    BumpFeeResult m_result;

    // Transaction info
    CAmount m_originalFee{0};
    CAmount m_txValue{0};
    size_t m_txSize{0};
    bool m_canBump{false};
    std::string m_cannotBumpReason;
    bool m_signalsRbf{false};
    int m_confirmations{0};

    // UI elements
    QLabel* m_txidLabel{nullptr};
    QLabel* m_originalFeeLabel{nullptr};
    QLabel* m_originalFeeRateLabel{nullptr};
    QLabel* m_statusLabel{nullptr};

    FeeEstimationWidget* m_feeWidget{nullptr};

    QLabel* m_newFeeLabel{nullptr};
    QLabel* m_newFeeRateLabel{nullptr};
    QLabel* m_feeIncreaseLabel{nullptr};

    QCheckBox* m_replaceableCheckBox{nullptr};

    QPushButton* m_bumpBtn{nullptr};
    QPushButton* m_pstBtn{nullptr};
    QPushButton* m_cancelBtn{nullptr};

    QLabel* m_warningLabel{nullptr};
};

} // namespace gui

#endif // INTCOIN_QT_DIALOGS_BUMPFEEDIALOG_H
