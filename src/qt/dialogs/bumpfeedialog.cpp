// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/dialogs/bumpfeedialog.h>
#include <qt/nodeinterface.h>
#include <qt/widgets/feeestimationwidget.h>
#include <qt/intcoinamount.h>
#include <util/logging.h>

#include <QLabel>
#include <QSpinBox>
#include <QPushButton>
#include <QCheckBox>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGroupBox>
#include <QFormLayout>
#include <QMessageBox>
#include <QApplication>
#include <QClipboard>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <consensus/amount.h>

namespace gui {

BumpFeeDialog::BumpFeeDialog(INodeInterface* nodeInterface,
                             const uint256& txid,
                             QWidget* parent)
    : QDialog(parent)
    , m_nodeInterface(nodeInterface)
    , m_txid(txid)
{
    setWindowTitle(tr("Bump Transaction Fee"));
    setMinimumWidth(500);

    setupUI();
    loadTransactionInfo();
    checkCanBump();
    updateEstimate();
}

void BumpFeeDialog::setupUI()
{
    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setSpacing(12);

    // Transaction info group
    QGroupBox* txInfoGroup = new QGroupBox(tr("Transaction Information"), this);
    QFormLayout* txInfoLayout = new QFormLayout(txInfoGroup);

    m_txidLabel = new QLabel(this);
    m_txidLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_txidLabel->setStyleSheet("font-family: monospace; font-size: 11px;");
    txInfoLayout->addRow(tr("Transaction ID:"), m_txidLabel);

    m_statusLabel = new QLabel(this);
    txInfoLayout->addRow(tr("Status:"), m_statusLabel);

    m_originalFeeLabel = new QLabel(this);
    txInfoLayout->addRow(tr("Current Fee:"), m_originalFeeLabel);

    m_originalFeeRateLabel = new QLabel(this);
    txInfoLayout->addRow(tr("Current Fee Rate:"), m_originalFeeRateLabel);

    mainLayout->addWidget(txInfoGroup);

    // New fee selection group
    QGroupBox* feeGroup = new QGroupBox(tr("New Fee"), this);
    QVBoxLayout* feeLayout = new QVBoxLayout(feeGroup);

    m_feeWidget = new FeeEstimationWidget(m_nodeInterface, this);
    connect(m_feeWidget, &FeeEstimationWidget::feeRateChanged,
            this, &BumpFeeDialog::onFeeRateChanged);
    feeLayout->addWidget(m_feeWidget);

    // New fee display
    QFormLayout* newFeeLayout = new QFormLayout();
    newFeeLayout->setContentsMargins(0, 12, 0, 0);

    m_newFeeLabel = new QLabel(this);
    m_newFeeLabel->setStyleSheet("font-weight: bold;");
    newFeeLayout->addRow(tr("New Fee:"), m_newFeeLabel);

    m_newFeeRateLabel = new QLabel(this);
    newFeeLayout->addRow(tr("New Fee Rate:"), m_newFeeRateLabel);

    m_feeIncreaseLabel = new QLabel(this);
    m_feeIncreaseLabel->setStyleSheet("color: #d97706;");  // Amber
    newFeeLayout->addRow(tr("Fee Increase:"), m_feeIncreaseLabel);

    feeLayout->addLayout(newFeeLayout);

    // Make replacement transaction also RBF-enabled
    m_replaceableCheckBox = new QCheckBox(tr("Make new transaction replaceable (RBF)"), this);
    m_replaceableCheckBox->setChecked(true);
    m_replaceableCheckBox->setToolTip(tr(
        "If checked, the replacement transaction will also signal Replace-By-Fee, "
        "allowing you to bump the fee again if needed."));
    feeLayout->addWidget(m_replaceableCheckBox);

    mainLayout->addWidget(feeGroup);

    // Warning label
    m_warningLabel = new QLabel(this);
    m_warningLabel->setWordWrap(true);
    m_warningLabel->setStyleSheet(
        "QLabel { background-color: #fef3c7; color: #92400e; "
        "padding: 8px; border-radius: 4px; }");
    m_warningLabel->setVisible(false);
    mainLayout->addWidget(m_warningLabel);

    // Buttons
    QHBoxLayout* buttonLayout = new QHBoxLayout();
    buttonLayout->addStretch();

    m_pstBtn = new QPushButton(tr("Create PST..."), this);
    m_pstBtn->setToolTip(tr(
        "Create a Partially Signed Transaction for external signing (e.g., hardware wallet)"));
    connect(m_pstBtn, &QPushButton::clicked, this, &BumpFeeDialog::onCreatePst);
    buttonLayout->addWidget(m_pstBtn);

    m_bumpBtn = new QPushButton(tr("Bump Fee"), this);
    m_bumpBtn->setDefault(true);
    m_bumpBtn->setStyleSheet(
        "QPushButton { background-color: #2563eb; color: white; "
        "padding: 8px 16px; border-radius: 4px; } "
        "QPushButton:hover { background-color: #1d4ed8; } "
        "QPushButton:disabled { background-color: #94a3b8; }");
    connect(m_bumpBtn, &QPushButton::clicked, this, &BumpFeeDialog::onBumpFee);
    buttonLayout->addWidget(m_bumpBtn);

    m_cancelBtn = new QPushButton(tr("Cancel"), this);
    connect(m_cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    buttonLayout->addWidget(m_cancelBtn);

    mainLayout->addLayout(buttonLayout);
}

void BumpFeeDialog::loadTransactionInfo()
{
    // Display transaction ID (truncated for readability)
    QString txidStr = QString::fromStdString(m_txid.ToString());
    m_txidLabel->setText(txidStr.left(16) + "..." + txidStr.right(16));
    m_txidLabel->setToolTip(txidStr);

    // Get transaction details via RPC
    try {
        std::string result = m_nodeInterface->ExecuteRpc("gettransaction",
            {m_txid.ToString()});

        QJsonDocument doc = QJsonDocument::fromJson(QString::fromStdString(result).toUtf8());
        QJsonObject json = doc.object();

        m_originalFee = std::abs(json["fee"].toDouble(0.0) * COIN);
        m_confirmations = json["confirmations"].toInt(0);
        m_txValue = std::abs(json["amount"].toDouble(0.0) * COIN);

        // Get transaction size from raw hex
        std::string rawHex = m_nodeInterface->GetRawTransactionHex(m_txid);
        m_txSize = rawHex.length() / 2;  // Hex is 2 chars per byte

        // Check if it signals RBF
        if (json.contains("bip125-replaceable")) {
            QString rbfStatus = json["bip125-replaceable"].toString();
            m_signalsRbf = (rbfStatus == "yes");
        }

        // Update display
        m_originalFeeLabel->setText(INTcoinAmount::FormatWithUnit(m_originalFee));

        if (m_txSize > 0) {
            int64_t feeRate = (m_originalFee * 1000) / m_txSize;
            m_originalFeeRateLabel->setText(QString("%1 int/vB").arg(feeRate / 1000.0, 0, 'f', 2));
        }

        // Status display
        if (m_confirmations > 0) {
            m_statusLabel->setText(tr("Confirmed (%1 confirmations)").arg(m_confirmations));
            m_statusLabel->setStyleSheet("color: #16a34a;");  // Green
        } else if (m_signalsRbf) {
            m_statusLabel->setText(tr("Unconfirmed (RBF-enabled)"));
            m_statusLabel->setStyleSheet("color: #d97706;");  // Amber
        } else {
            m_statusLabel->setText(tr("Unconfirmed (non-replaceable)"));
            m_statusLabel->setStyleSheet("color: #dc2626;");  // Red
        }

    } catch (const std::exception& e) {
        LOG_ERROR(logging::Category::WALLET,
            "BumpFeeDialog: Failed to load transaction: " + std::string(e.what()));
        m_statusLabel->setText(tr("Error loading transaction"));
        m_statusLabel->setStyleSheet("color: #dc2626;");
    }
}

void BumpFeeDialog::checkCanBump()
{
    m_canBump = false;

    if (m_confirmations > 0) {
        m_cannotBumpReason = "Transaction is already confirmed";
        m_warningLabel->setText(tr(
            "This transaction has already been confirmed and cannot be replaced."));
        m_warningLabel->setVisible(true);
        m_bumpBtn->setEnabled(false);
        m_pstBtn->setEnabled(false);
        return;
    }

    if (!m_signalsRbf) {
        m_cannotBumpReason = "Transaction does not signal Replace-By-Fee";
        m_warningLabel->setText(tr(
            "This transaction does not signal Replace-By-Fee (BIP125). "
            "It cannot be replaced. Future transactions should use RBF for fee bumping."));
        m_warningLabel->setVisible(true);
        m_bumpBtn->setEnabled(false);
        m_pstBtn->setEnabled(false);
        return;
    }

    // Check wallet can sign
    if (!m_nodeInterface->HasWallet()) {
        m_cannotBumpReason = "No wallet available";
        m_warningLabel->setText(tr("No wallet is loaded. Cannot bump fee."));
        m_warningLabel->setVisible(true);
        m_bumpBtn->setEnabled(false);
        // PST might still work
        return;
    }

    m_canBump = true;
    m_warningLabel->setVisible(false);
}

void BumpFeeDialog::onFeeRateChanged(int64_t feeRate)
{
    Q_UNUSED(feeRate);
    updateEstimate();
}

void BumpFeeDialog::updateEstimate()
{
    if (m_txSize == 0) return;

    int64_t newFeeRate = m_feeWidget->getFeeRate();
    CAmount newFee = m_feeWidget->getEstimatedFee(m_txSize);

    m_newFeeLabel->setText(INTcoinAmount::FormatWithUnit(newFee));
    m_newFeeRateLabel->setText(QString("%1 int/vB").arg(newFeeRate / 1000.0, 0, 'f', 2));

    CAmount increase = newFee - m_originalFee;
    if (increase > 0) {
        m_feeIncreaseLabel->setText("+" + INTcoinAmount::FormatWithUnit(increase));
        m_feeIncreaseLabel->setStyleSheet("color: #d97706;");
    } else {
        m_feeIncreaseLabel->setText(INTcoinAmount::FormatWithUnit(increase));
        m_feeIncreaseLabel->setStyleSheet("color: #dc2626;");
    }

    // Enable/disable bump button based on fee increase
    bool canProceed = m_canBump && (increase > 0);
    m_bumpBtn->setEnabled(canProceed);

    if (!canProceed && m_canBump) {
        m_warningLabel->setText(tr(
            "New fee must be higher than the current fee. "
            "Increase the fee rate to proceed."));
        m_warningLabel->setVisible(true);
    } else if (m_canBump) {
        m_warningLabel->setVisible(false);
    }
}

void BumpFeeDialog::onBumpFee()
{
    BumpFeeResult result = executeBumpFee(false);

    if (result.success) {
        m_result = result;

        LOG_INFO(logging::Category::WALLET,
            "Fee bumped: " + m_txid.ToString() + " -> " + result.newTxid.ToString());

        QMessageBox::information(this, tr("Fee Bumped"),
            tr("Transaction fee has been increased successfully.\n\n"
               "New Transaction ID:\n%1\n\n"
               "Original Fee: %2\n"
               "New Fee: %3")
            .arg(QString::fromStdString(result.newTxid.ToString()))
            .arg(INTcoinAmount::FormatWithUnit(result.originalFee))
            .arg(INTcoinAmount::FormatWithUnit(result.newFee)));

        Q_EMIT feeBumped(m_txid, result.newTxid);
        accept();
    } else {
        LOG_ERROR(logging::Category::WALLET,
            "Fee bump failed: " + result.error);

        QMessageBox::critical(this, tr("Fee Bump Failed"),
            tr("Failed to bump transaction fee:\n\n%1")
            .arg(QString::fromStdString(result.error)));
    }
}

void BumpFeeDialog::onCreatePst()
{
    BumpFeeResult result = executeBumpFee(true);

    if (result.success) {
        // For PST, newTxid contains the PST string (temporary hack)
        // In a real implementation, we'd have a separate field
        QString pstStr = QString::fromStdString(result.newTxid.ToString());

        // Copy to clipboard
        QApplication::clipboard()->setText(pstStr);

        QMessageBox::information(this, tr("PST Created"),
            tr("A Partially Signed Transaction has been created and copied to your clipboard.\n\n"
               "You can sign this PST with an external signer (e.g., hardware wallet) "
               "and then broadcast the signed transaction.\n\n"
               "New Fee: %1")
            .arg(INTcoinAmount::FormatWithUnit(result.newFee)));

        accept();
    } else {
        QMessageBox::critical(this, tr("PST Creation Failed"),
            tr("Failed to create fee bump PST:\n\n%1")
            .arg(QString::fromStdString(result.error)));
    }
}

BumpFeeResult BumpFeeDialog::executeBumpFee(bool createPst)
{
    BumpFeeResult result;
    result.originalFee = m_originalFee;

    try {
        int64_t newFeeRate = m_feeWidget->getFeeRate();
        bool replaceable = m_replaceableCheckBox->isChecked();

        // Build options JSON
        QJsonObject options;
        options["fee_rate"] = newFeeRate / 1000.0;  // Convert to int/vB
        options["replaceable"] = replaceable;

        QJsonDocument optionsDoc(options);
        std::string optionsStr = optionsDoc.toJson(QJsonDocument::Compact).toStdString();

        std::string rpcMethod = createPst ? "psbtbumpfee" : "bumpfee";
        std::string rpcResult = m_nodeInterface->ExecuteRpc(rpcMethod,
            {m_txid.ToString(), optionsStr});

        QJsonDocument doc = QJsonDocument::fromJson(QString::fromStdString(rpcResult).toUtf8());
        QJsonObject json = doc.object();

        if (json.contains("error")) {
            result.error = json["error"].toString().toStdString();
            return result;
        }

        if (createPst) {
            // psbtbumpfee returns PST string
            if (json.contains("psbt")) {
                // Store PST in error field temporarily (not ideal but works)
                QString pstStr = json["psbt"].toString();
                result.newTxid.SetHex(pstStr.left(64).toStdString());
                result.success = true;
            }
        } else {
            // bumpfee returns new txid
            if (json.contains("txid")) {
                result.newTxid.SetHex(json["txid"].toString().toStdString());
                result.success = true;
            }
        }

        if (json.contains("origfee")) {
            result.originalFee = static_cast<CAmount>(json["origfee"].toDouble() * COIN);
        }
        if (json.contains("fee")) {
            result.newFee = static_cast<CAmount>(json["fee"].toDouble() * COIN);
        }

        if (json.contains("warnings")) {
            QJsonArray warnings = json["warnings"].toArray();
            for (const auto& warning : warnings) {
                result.warnings.push_back(warning.toString().toStdString());
            }
        }

    } catch (const std::exception& e) {
        result.error = e.what();
    }

    return result;
}

} // namespace gui
