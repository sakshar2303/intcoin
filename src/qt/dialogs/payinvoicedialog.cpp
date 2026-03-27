// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/dialogs/payinvoicedialog.h>
#include <qt/nodeinterface.h>
#include <qt/intcoinamount.h>
#include <qt/guiconstants.h>

#include <util/logging.h>

#include <QDateTime>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

namespace gui {

PayInvoiceDialog::PayInvoiceDialog(INodeInterface* nodeInterface, QWidget* parent)
    : QDialog(parent)
    , m_nodeInterface(nodeInterface)
{
    setWindowTitle(tr("Pay Lightning Invoice"));
    setMinimumWidth(550);
    setupUI();
    updatePayButtonState();

    LOG_DEBUG(logging::Category::NET, "PayInvoiceDialog created");
}

void PayInvoiceDialog::setupUI()
{
    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setSpacing(16);

    // Invoice input group
    QGroupBox* invoiceGroup = new QGroupBox(tr("Invoice"), this);
    QVBoxLayout* invoiceLayout = new QVBoxLayout(invoiceGroup);

    m_invoiceEdit = new QPlainTextEdit(invoiceGroup);
    m_invoiceEdit->setPlaceholderText(tr("Paste BOLT 11 invoice here (starts with 'int1' or 'tint1')"));
    m_invoiceEdit->setMaximumHeight(80);
    invoiceLayout->addWidget(m_invoiceEdit);

    connect(m_invoiceEdit, &QPlainTextEdit::textChanged,
            this, &PayInvoiceDialog::updatePayButtonState);

    QHBoxLayout* decodeLayout = new QHBoxLayout();
    decodeLayout->addStretch();
    m_decodeBtn = new QPushButton(tr("Decode"), invoiceGroup);
    connect(m_decodeBtn, &QPushButton::clicked, this, &PayInvoiceDialog::onDecodeInvoice);
    decodeLayout->addWidget(m_decodeBtn);
    invoiceLayout->addLayout(decodeLayout);

    mainLayout->addWidget(invoiceGroup);

    // Decoded invoice info (hidden initially)
    m_decodedPanel = new QWidget(this);
    QFormLayout* decodedLayout = new QFormLayout(m_decodedPanel);
    decodedLayout->setContentsMargins(0, 0, 0, 0);

    m_amountLabel = new QLabel(m_decodedPanel);
    decodedLayout->addRow(tr("Amount:"), m_amountLabel);

    m_descriptionLabel = new QLabel(m_decodedPanel);
    m_descriptionLabel->setWordWrap(true);
    decodedLayout->addRow(tr("Description:"), m_descriptionLabel);

    m_destinationLabel = new QLabel(m_decodedPanel);
    m_destinationLabel->setWordWrap(true);
    decodedLayout->addRow(tr("Destination:"), m_destinationLabel);

    m_expiryLabel = new QLabel(m_decodedPanel);
    decodedLayout->addRow(tr("Expires:"), m_expiryLabel);

    m_decodedPanel->hide();
    mainLayout->addWidget(m_decodedPanel);

    // Custom amount panel (for zero-amount invoices)
    m_customAmountPanel = new QWidget(this);
    QFormLayout* customLayout = new QFormLayout(m_customAmountPanel);
    customLayout->setContentsMargins(0, 0, 0, 0);

    m_customAmountSpin = new QDoubleSpinBox(m_customAmountPanel);
    m_customAmountSpin->setDecimals(4);
    m_customAmountSpin->setMinimum(0.0001);
    m_customAmountSpin->setMaximum(1000000.0);
    m_customAmountSpin->setValue(0.001);
    m_customAmountSpin->setSuffix(" INT");
    customLayout->addRow(tr("Amount to pay:"), m_customAmountSpin);

    m_customAmountPanel->hide();
    mainLayout->addWidget(m_customAmountPanel);

    // Keysend panel (hidden initially)
    m_keysendPanel = new QWidget(this);
    QVBoxLayout* keysendLayout = new QVBoxLayout(m_keysendPanel);
    keysendLayout->setContentsMargins(0, 0, 0, 0);

    QFormLayout* keysendForm = new QFormLayout();
    m_nodeIdEdit = new QLineEdit(m_keysendPanel);
    m_nodeIdEdit->setPlaceholderText(tr("Destination node ID (Dilithium5 pubkey hex)"));
    keysendForm->addRow(tr("Node ID:"), m_nodeIdEdit);

    connect(m_nodeIdEdit, &QLineEdit::textChanged,
            this, &PayInvoiceDialog::updatePayButtonState);

    m_keysendAmountSpin = new QDoubleSpinBox(m_keysendPanel);
    m_keysendAmountSpin->setDecimals(4);
    m_keysendAmountSpin->setMinimum(0.0001);
    m_keysendAmountSpin->setMaximum(1000000.0);
    m_keysendAmountSpin->setValue(0.001);
    m_keysendAmountSpin->setSuffix(" INT");
    keysendForm->addRow(tr("Amount:"), m_keysendAmountSpin);

    keysendLayout->addLayout(keysendForm);

    QLabel* keysendNote = new QLabel(tr(
        "<i>Keysend sends a spontaneous payment without an invoice. "
        "The recipient must support keysend.</i>"), m_keysendPanel);
    keysendNote->setWordWrap(true);
    keysendLayout->addWidget(keysendNote);

    m_keysendPanel->hide();
    mainLayout->addWidget(m_keysendPanel);

    // Timeout setting
    QFormLayout* timeoutLayout = new QFormLayout();
    m_timeoutSpin = new QSpinBox(this);
    m_timeoutSpin->setMinimum(10);
    m_timeoutSpin->setMaximum(600);
    m_timeoutSpin->setValue(60);
    m_timeoutSpin->setSuffix(tr(" seconds"));
    m_timeoutSpin->setToolTip(tr("Payment timeout (default: 60 seconds)"));
    timeoutLayout->addRow(tr("Timeout:"), m_timeoutSpin);
    mainLayout->addLayout(timeoutLayout);

    mainLayout->addStretch();

    // Buttons
    QHBoxLayout* buttonLayout = new QHBoxLayout();

    m_keysendToggleBtn = new QPushButton(tr("Switch to Keysend"), this);
    m_keysendToggleBtn->setCheckable(true);
    connect(m_keysendToggleBtn, &QPushButton::toggled,
            this, &PayInvoiceDialog::onKeysendToggled);
    buttonLayout->addWidget(m_keysendToggleBtn);

    buttonLayout->addStretch();

    m_cancelBtn = new QPushButton(tr("Cancel"), this);
    connect(m_cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    buttonLayout->addWidget(m_cancelBtn);

    m_payBtn = new QPushButton(tr("Pay"), this);
    m_payBtn->setDefault(true);
    connect(m_payBtn, &QPushButton::clicked, this, &PayInvoiceDialog::onPayInvoice);
    buttonLayout->addWidget(m_payBtn);

    mainLayout->addLayout(buttonLayout);
}

void PayInvoiceDialog::setInvoice(const QString& invoice)
{
    m_invoiceEdit->setPlainText(invoice);
    onDecodeInvoice();
}

void PayInvoiceDialog::onDecodeInvoice()
{
    QString invoiceText = m_invoiceEdit->toPlainText().trimmed();
    if (invoiceText.isEmpty()) {
        clearDecodedInfo();
        return;
    }

    try {
        auto decoded = m_nodeInterface->DecodeLightningInvoice(invoiceText.toStdString());
        if (!decoded) {
            clearDecodedInfo();
            QMessageBox::warning(this, tr("Invalid Invoice"),
                tr("Could not decode the invoice. Please check the format."));
            return;
        }

        m_decodedInvoice = decoded;
        showDecodedInvoice(*decoded);

        LOG_DEBUG(logging::Category::NET,
            logging::FormatLogMessage("Decoded invoice: amount=%ld, hash=%s",
                decoded->amount, decoded->paymentHash.c_str()));

    } catch (const std::exception& e) {
        LOG_ERROR(logging::Category::NET,
            logging::FormatLogMessage("Failed to decode invoice: %s", e.what()));

        clearDecodedInfo();
        QMessageBox::warning(this, tr("Decode Error"),
            tr("Failed to decode invoice:\n\n%1").arg(e.what()));
    }
}

void PayInvoiceDialog::showDecodedInvoice(const LightningInvoice& invoice)
{
    m_decodedPanel->show();

    // Amount
    if (invoice.amount > 0) {
        m_amountLabel->setText(INTcoinAmount::Format(invoice.amount));
        m_customAmountPanel->hide();
    } else {
        m_amountLabel->setText(tr("Any amount (you specify)"));
        m_customAmountPanel->show();
    }

    // Description
    m_descriptionLabel->setText(invoice.description.empty()
        ? tr("(no description)")
        : QString::fromStdString(invoice.description));

    // Destination (from payment hash, we don't have dest node ID in invoice struct)
    m_destinationLabel->setText(QString::fromStdString(
        invoice.paymentHash.substr(0, 32) + "..."));

    // Expiry
    QDateTime expires = QDateTime::fromSecsSinceEpoch(invoice.expiresAt);
    QDateTime now = QDateTime::currentDateTime();
    if (expires < now) {
        m_expiryLabel->setText(tr("<span style='color:red'>EXPIRED</span>"));
        m_payBtn->setEnabled(false);
    } else {
        int secsRemaining = now.secsTo(expires);
        QString timeStr;
        if (secsRemaining > 3600) {
            timeStr = tr("%1 hours").arg(secsRemaining / 3600);
        } else if (secsRemaining > 60) {
            timeStr = tr("%1 minutes").arg(secsRemaining / 60);
        } else {
            timeStr = tr("%1 seconds").arg(secsRemaining);
        }
        m_expiryLabel->setText(tr("%1 (%2 remaining)")
            .arg(expires.toString("yyyy-MM-dd hh:mm"))
            .arg(timeStr));
    }

    updatePayButtonState();
}

void PayInvoiceDialog::clearDecodedInfo()
{
    m_decodedPanel->hide();
    m_customAmountPanel->hide();
    m_decodedInvoice = std::nullopt;
    updatePayButtonState();
}

void PayInvoiceDialog::onKeysendToggled(bool checked)
{
    m_isKeysendMode = checked;

    if (checked) {
        m_keysendToggleBtn->setText(tr("Switch to Invoice"));
        m_invoiceEdit->parentWidget()->hide();  // Hide invoice group
        m_decodedPanel->hide();
        m_customAmountPanel->hide();
        m_keysendPanel->show();
    } else {
        m_keysendToggleBtn->setText(tr("Switch to Keysend"));
        m_invoiceEdit->parentWidget()->show();
        m_keysendPanel->hide();
        if (m_decodedInvoice) {
            m_decodedPanel->show();
        }
    }

    updatePayButtonState();
}

void PayInvoiceDialog::updatePayButtonState()
{
    bool canPay = false;

    if (m_isKeysendMode) {
        // Keysend mode: need node ID and amount
        QString nodeId = m_nodeIdEdit->text().trimmed();
        canPay = !nodeId.isEmpty() && m_keysendAmountSpin->value() > 0;
    } else {
        // Invoice mode: need decoded invoice
        if (m_decodedInvoice) {
            // Check not expired
            QDateTime expires = QDateTime::fromSecsSinceEpoch(m_decodedInvoice->expiresAt);
            if (expires > QDateTime::currentDateTime()) {
                // Check amount (either in invoice or custom)
                if (m_decodedInvoice->amount > 0 || m_customAmountSpin->value() > 0) {
                    canPay = true;
                }
            }
        }
    }

    m_payBtn->setEnabled(canPay);
}

void PayInvoiceDialog::onPayInvoice()
{
    m_payBtn->setEnabled(false);
    m_payBtn->setText(tr("Paying..."));

    try {
        LightningPayment result;
        uint32_t timeout = static_cast<uint32_t>(m_timeoutSpin->value());

        if (m_isKeysendMode) {
            // Keysend payment
            QString nodeId = m_nodeIdEdit->text().trimmed();
            int64_t amount = static_cast<int64_t>(m_keysendAmountSpin->value() * COIN);

            LOG_INFO(logging::Category::NET,
                logging::FormatLogMessage("Sending keysend: dest=%s, amount=%ld",
                    nodeId.toStdString().c_str(), amount));

            result = m_nodeInterface->SendKeysend(nodeId.toStdString(), amount, timeout);
        } else {
            // Invoice payment
            QString invoiceText = m_invoiceEdit->toPlainText().trimmed();
            int64_t amount = 0;

            // Custom amount for zero-amount invoices
            if (m_decodedInvoice && m_decodedInvoice->amount == 0) {
                amount = static_cast<int64_t>(m_customAmountSpin->value() * COIN);
            }

            LOG_INFO(logging::Category::NET,
                logging::FormatLogMessage("Paying invoice: amount=%ld, timeout=%u",
                    amount, timeout));

            result = m_nodeInterface->PayLightningInvoice(
                invoiceText.toStdString(), amount, timeout);
        }

        // Check result
        if (result.state == PaymentState::SUCCEEDED) {
            LOG_INFO(logging::Category::NET,
                logging::FormatLogMessage("Payment succeeded: hash=%s, fee=%ld",
                    result.paymentHash.c_str(), result.fee));

            Q_EMIT paymentSent(QString::fromStdString(result.paymentHash),
                               result.amount, result.fee);

            QMessageBox::information(this, tr("Payment Successful"),
                tr("Payment sent successfully!\n\n"
                   "Amount: %1\n"
                   "Fee: %2\n"
                   "Payment Hash: %3")
                .arg(INTcoinAmount::Format(result.amount))
                .arg(INTcoinAmount::Format(result.fee))
                .arg(QString::fromStdString(result.paymentHash.substr(0, 32) + "...")));

            accept();
        } else if (result.state == PaymentState::PENDING) {
            QMessageBox::information(this, tr("Payment Pending"),
                tr("Payment is in progress. Check Lightning payments for status."));
            accept();
        } else {
            throw std::runtime_error(result.failureReason.empty()
                ? "Payment failed" : result.failureReason);
        }

    } catch (const std::exception& e) {
        LOG_ERROR(logging::Category::NET,
            logging::FormatLogMessage("Payment failed: %s", e.what()));

        QMessageBox::critical(this, tr("Payment Failed"),
            tr("Failed to send payment:\n\n%1").arg(e.what()));

        m_payBtn->setEnabled(true);
        m_payBtn->setText(tr("Pay"));
    }
}

} // namespace gui
