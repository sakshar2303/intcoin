// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/dialogs/createinvoicedialog.h>
#include <qt/nodeinterface.h>
#include <qt/intcoinamount.h>
#include <qt/guiconstants.h>
#include <qt/qrimagewidget.h>

#include <util/logging.h>

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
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
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>

namespace gui {

CreateInvoiceDialog::CreateInvoiceDialog(INodeInterface* nodeInterface, QWidget* parent)
    : QDialog(parent)
    , m_nodeInterface(nodeInterface)
{
    setWindowTitle(tr("Create Lightning Invoice"));
    setMinimumWidth(500);
    setupUI();
    updateCreateButtonState();

    LOG_DEBUG(logging::Category::NET, "CreateInvoiceDialog created");
}

void CreateInvoiceDialog::setupUI()
{
    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setSpacing(16);

    // Input panel
    m_inputPanel = new QWidget(this);
    QVBoxLayout* inputLayout = new QVBoxLayout(m_inputPanel);
    inputLayout->setContentsMargins(0, 0, 0, 0);

    // Amount group
    QGroupBox* amountGroup = new QGroupBox(tr("Amount"), m_inputPanel);
    QVBoxLayout* amountLayout = new QVBoxLayout(amountGroup);

    QHBoxLayout* amountRow = new QHBoxLayout();
    m_amountSpin = new QDoubleSpinBox(amountGroup);
    m_amountSpin->setDecimals(4);
    m_amountSpin->setMinimum(0.0001);
    m_amountSpin->setMaximum(1000000.0);
    m_amountSpin->setValue(0.001);
    m_amountSpin->setSuffix(" INT");
    amountRow->addWidget(m_amountSpin);

    m_anyAmountCheck = new QCheckBox(tr("Any amount"), amountGroup);
    m_anyAmountCheck->setToolTip(tr("Allow payer to specify any amount"));
    amountRow->addWidget(m_anyAmountCheck);
    amountLayout->addLayout(amountRow);

    connect(m_anyAmountCheck, &QCheckBox::toggled, this, [this](bool checked) {
        m_amountSpin->setEnabled(!checked);
    });

    inputLayout->addWidget(amountGroup);

    // Description
    QFormLayout* descLayout = new QFormLayout();
    m_descriptionEdit = new QLineEdit(m_inputPanel);
    m_descriptionEdit->setPlaceholderText(tr("Payment description (optional)"));
    m_descriptionEdit->setMaxLength(639);  // BOLT 11 limit
    descLayout->addRow(tr("Description:"), m_descriptionEdit);
    inputLayout->addLayout(descLayout);

    // Expiry
    QFormLayout* expiryLayout = new QFormLayout();
    m_expirySpin = new QSpinBox(m_inputPanel);
    m_expirySpin->setMinimum(60);
    m_expirySpin->setMaximum(86400 * 30);  // 30 days max
    m_expirySpin->setValue(3600);
    m_expirySpin->setSuffix(tr(" seconds"));
    m_expirySpin->setToolTip(tr("Invoice expiry time (default: 1 hour)"));
    expiryLayout->addRow(tr("Expires in:"), m_expirySpin);
    inputLayout->addLayout(expiryLayout);

    // Quick expiry buttons
    QHBoxLayout* expiryPresets = new QHBoxLayout();
    expiryPresets->addWidget(new QLabel(tr("Quick:"), m_inputPanel));

    auto addExpiryBtn = [this, expiryPresets](const QString& label, int secs) {
        QPushButton* btn = new QPushButton(label, m_inputPanel);
        btn->setFlat(true);
        connect(btn, &QPushButton::clicked, this, [this, secs]() {
            m_expirySpin->setValue(secs);
        });
        expiryPresets->addWidget(btn);
    };

    addExpiryBtn(tr("10m"), 600);
    addExpiryBtn(tr("1h"), 3600);
    addExpiryBtn(tr("24h"), 86400);
    addExpiryBtn(tr("7d"), 604800);
    expiryPresets->addStretch();
    inputLayout->addLayout(expiryPresets);

    mainLayout->addWidget(m_inputPanel);

    // Result panel (hidden initially)
    m_resultPanel = new QWidget(this);
    QVBoxLayout* resultLayout = new QVBoxLayout(m_resultPanel);
    resultLayout->setContentsMargins(0, 0, 0, 0);

    // QR code
    m_qrCode = new QRImageWidget(m_resultPanel);
    m_qrCode->setMinimumSize(200, 200);
    m_qrCode->setMaximumSize(300, 300);
    resultLayout->addWidget(m_qrCode, 0, Qt::AlignCenter);

    // Invoice text
    m_invoiceText = new QPlainTextEdit(m_resultPanel);
    m_invoiceText->setReadOnly(true);
    m_invoiceText->setMaximumHeight(100);
    m_invoiceText->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    resultLayout->addWidget(m_invoiceText);

    // Status
    m_statusLabel = new QLabel(m_resultPanel);
    m_statusLabel->setAlignment(Qt::AlignCenter);
    resultLayout->addWidget(m_statusLabel);

    m_resultPanel->hide();
    mainLayout->addWidget(m_resultPanel);

    // Buttons
    QHBoxLayout* buttonLayout = new QHBoxLayout();

    m_closeBtn = new QPushButton(tr("Close"), this);
    connect(m_closeBtn, &QPushButton::clicked, this, &QDialog::accept);
    buttonLayout->addWidget(m_closeBtn);

    buttonLayout->addStretch();

    m_copyBtn = new QPushButton(tr("Copy Invoice"), this);
    m_copyBtn->hide();
    connect(m_copyBtn, &QPushButton::clicked, this, &CreateInvoiceDialog::onCopyInvoice);
    buttonLayout->addWidget(m_copyBtn);

    m_createBtn = new QPushButton(tr("Create Invoice"), this);
    m_createBtn->setDefault(true);
    connect(m_createBtn, &QPushButton::clicked, this, &CreateInvoiceDialog::onCreateInvoice);
    buttonLayout->addWidget(m_createBtn);

    mainLayout->addLayout(buttonLayout);
}

void CreateInvoiceDialog::updateCreateButtonState()
{
    // Always enabled - amount can be 0 for "any amount"
    m_createBtn->setEnabled(true);
}

void CreateInvoiceDialog::onCreateInvoice()
{
    int64_t amount = 0;
    if (!m_anyAmountCheck->isChecked()) {
        amount = static_cast<int64_t>(m_amountSpin->value() * COIN);
    }

    QString description = m_descriptionEdit->text().trimmed();
    uint32_t expirySecs = static_cast<uint32_t>(m_expirySpin->value());

    LOG_INFO(logging::Category::NET,
        logging::FormatLogMessage("Creating invoice: amount=%ld, expiry=%u",
            amount, expirySecs));

    m_createBtn->setEnabled(false);
    m_createBtn->setText(tr("Creating..."));

    try {
        LightningInvoice invoice = m_nodeInterface->CreateLightningInvoice(
            amount, description.toStdString(), expirySecs);

        LOG_INFO(logging::Category::NET,
            logging::FormatLogMessage("Invoice created: %s",
                invoice.paymentHash.c_str()));

        showInvoice(invoice);

        Q_EMIT invoiceCreated(QString::fromStdString(invoice.paymentRequest));

    } catch (const std::exception& e) {
        LOG_ERROR(logging::Category::NET,
            logging::FormatLogMessage("Failed to create invoice: %s", e.what()));

        QMessageBox::critical(this, tr("Error"),
            tr("Failed to create invoice:\n\n%1").arg(e.what()));

        m_createBtn->setEnabled(true);
        m_createBtn->setText(tr("Create Invoice"));
    }
}

void CreateInvoiceDialog::showInvoice(const LightningInvoice& invoice)
{
    m_currentInvoice = QString::fromStdString(invoice.paymentRequest);

    // Switch to result view
    m_inputPanel->hide();
    m_resultPanel->show();

    // Set QR code
    m_qrCode->SetQRData(m_currentInvoice);

    // Set invoice text
    m_invoiceText->setPlainText(m_currentInvoice);

    // Set status
    QDateTime expires = QDateTime::fromSecsSinceEpoch(invoice.expiresAt);
    QString amountStr = invoice.amount > 0
        ? INTcoinAmount::Format(invoice.amount)
        : tr("Any amount");

    m_statusLabel->setText(tr("Amount: %1\nExpires: %2")
        .arg(amountStr)
        .arg(expires.toString("yyyy-MM-dd hh:mm:ss")));

    // Update buttons
    m_createBtn->setText(tr("Create Another"));
    m_createBtn->setEnabled(true);
    disconnect(m_createBtn, &QPushButton::clicked, nullptr, nullptr);
    connect(m_createBtn, &QPushButton::clicked, this, [this]() {
        m_resultPanel->hide();
        m_inputPanel->show();
        m_copyBtn->hide();
        m_createBtn->setText(tr("Create Invoice"));
        disconnect(m_createBtn, &QPushButton::clicked, nullptr, nullptr);
        connect(m_createBtn, &QPushButton::clicked, this, &CreateInvoiceDialog::onCreateInvoice);
    });

    m_copyBtn->show();
}

void CreateInvoiceDialog::onCopyInvoice()
{
    QApplication::clipboard()->setText(m_currentInvoice);

    // Show feedback
    QString originalText = m_copyBtn->text();
    m_copyBtn->setText(tr("Copied!"));
    QTimer::singleShot(1500, this, [this, originalText]() {
        m_copyBtn->setText(originalText);
    });

    LOG_DEBUG(logging::Category::NET, "Invoice copied to clipboard");
}

} // namespace gui
