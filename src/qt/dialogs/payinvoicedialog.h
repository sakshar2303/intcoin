// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_DIALOGS_PAYINVOICEDIALOG_H
#define INTCOIN_QT_DIALOGS_PAYINVOICEDIALOG_H

#include <qt/nodeinterface.h>

#include <QDialog>

class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;

namespace gui {

class INodeInterface;

/**
 * Dialog for paying a Lightning invoice.
 *
 * Supports both BOLT 11 invoice payment and keysend.
 */
class PayInvoiceDialog : public QDialog
{
    Q_OBJECT

public:
    explicit PayInvoiceDialog(INodeInterface* nodeInterface, QWidget* parent = nullptr);
    ~PayInvoiceDialog() override = default;

    /** Pre-fill invoice */
    void setInvoice(const QString& invoice);

Q_SIGNALS:
    /** Emitted when payment succeeds */
    void paymentSent(const QString& paymentHash, int64_t amount, int64_t fee);

private Q_SLOTS:
    void onDecodeInvoice();
    void onPayInvoice();
    void onKeysendToggled(bool checked);
    void updatePayButtonState();

private:
    void setupUI();
    void showDecodedInvoice(const LightningInvoice& invoice);
    void clearDecodedInfo();

    INodeInterface* m_nodeInterface{nullptr};

    // Invoice mode
    QPlainTextEdit* m_invoiceEdit{nullptr};
    QPushButton* m_decodeBtn{nullptr};

    // Decoded info
    QWidget* m_decodedPanel{nullptr};
    QLabel* m_amountLabel{nullptr};
    QLabel* m_descriptionLabel{nullptr};
    QLabel* m_destinationLabel{nullptr};
    QLabel* m_expiryLabel{nullptr};

    // Custom amount (for zero-amount invoices or keysend)
    QWidget* m_customAmountPanel{nullptr};
    QDoubleSpinBox* m_customAmountSpin{nullptr};

    // Keysend mode
    QWidget* m_keysendPanel{nullptr};
    QLineEdit* m_nodeIdEdit{nullptr};
    QDoubleSpinBox* m_keysendAmountSpin{nullptr};

    // Timeout
    QSpinBox* m_timeoutSpin{nullptr};

    // Buttons
    QPushButton* m_payBtn{nullptr};
    QPushButton* m_cancelBtn{nullptr};
    QPushButton* m_keysendToggleBtn{nullptr};

    // State
    bool m_isKeysendMode{false};
    std::optional<LightningInvoice> m_decodedInvoice;
};

} // namespace gui

#endif // INTCOIN_QT_DIALOGS_PAYINVOICEDIALOG_H
