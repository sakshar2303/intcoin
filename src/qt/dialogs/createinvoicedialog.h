// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_DIALOGS_CREATEINVOICEDIALOG_H
#define INTCOIN_QT_DIALOGS_CREATEINVOICEDIALOG_H

#include <qt/nodeinterface.h>

#include <QDialog>

class QCheckBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;

namespace gui {

class INodeInterface;
class QRImageWidget;

/**
 * Dialog for creating a Lightning invoice.
 *
 * Allows user to specify amount, description, and expiry time.
 * Displays generated invoice with QR code.
 */
class CreateInvoiceDialog : public QDialog
{
    Q_OBJECT

public:
    explicit CreateInvoiceDialog(INodeInterface* nodeInterface, QWidget* parent = nullptr);
    ~CreateInvoiceDialog() override = default;

Q_SIGNALS:
    /** Emitted when invoice is created */
    void invoiceCreated(const QString& paymentRequest);

private Q_SLOTS:
    void onCreateInvoice();
    void onCopyInvoice();
    void updateCreateButtonState();

private:
    void setupUI();
    void showInvoice(const LightningInvoice& invoice);

    INodeInterface* m_nodeInterface{nullptr};

    // Input elements
    QDoubleSpinBox* m_amountSpin{nullptr};
    QCheckBox* m_anyAmountCheck{nullptr};
    QLineEdit* m_descriptionEdit{nullptr};
    QSpinBox* m_expirySpin{nullptr};

    // Output elements
    QWidget* m_inputPanel{nullptr};
    QWidget* m_resultPanel{nullptr};
    QPlainTextEdit* m_invoiceText{nullptr};
    QRImageWidget* m_qrCode{nullptr};
    QLabel* m_statusLabel{nullptr};

    // Buttons
    QPushButton* m_createBtn{nullptr};
    QPushButton* m_copyBtn{nullptr};
    QPushButton* m_closeBtn{nullptr};

    QString m_currentInvoice;
};

} // namespace gui

#endif // INTCOIN_QT_DIALOGS_CREATEINVOICEDIALOG_H
