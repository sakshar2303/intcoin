// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <qt/pstoperationsdialog.h>

#include <qt/nodeinterface.h>
#include <qt/walletmodel.h>

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTabWidget>
#include <QTextEdit>
#include <QVBoxLayout>

namespace gui {

PSTOperationsDialog::PSTOperationsDialog(QWidget* parent)
    : QDialog(parent)
{
    setWindowTitle(tr("PST Operations"));
    setMinimumSize(700, 500);

    createUI();
    updateButtons();
}

PSTOperationsDialog::~PSTOperationsDialog() = default;

void PSTOperationsDialog::createUI()
{
    auto* mainLayout = new QVBoxLayout(this);

    m_tabWidget = new QTabWidget(this);

    // ==========================================================================
    // Input Tab
    // ==========================================================================
    auto* inputTab = new QWidget();
    auto* inputLayout = new QVBoxLayout(inputTab);

    auto* inputLabel = new QLabel(tr("Paste or load a PST (base64 encoded):"), inputTab);
    inputLayout->addWidget(inputLabel);

    m_inputEdit = new QPlainTextEdit(inputTab);
    m_inputEdit->setPlaceholderText(tr("Paste PST here or use the buttons below to load..."));
    m_inputEdit->setMinimumHeight(200);
    inputLayout->addWidget(m_inputEdit);

    auto* inputButtonLayout = new QHBoxLayout();
    m_loadClipboardButton = new QPushButton(tr("Load from Clipboard"), inputTab);
    m_loadFileButton = new QPushButton(tr("Load from File..."), inputTab);
    auto* clearButton = new QPushButton(tr("Clear"), inputTab);

    inputButtonLayout->addWidget(m_loadClipboardButton);
    inputButtonLayout->addWidget(m_loadFileButton);
    inputButtonLayout->addWidget(clearButton);
    inputButtonLayout->addStretch();
    inputLayout->addLayout(inputButtonLayout);

    connect(m_loadClipboardButton, &QPushButton::clicked, this, &PSTOperationsDialog::loadFromClipboard);
    connect(m_loadFileButton, &QPushButton::clicked, this, &PSTOperationsDialog::loadFromFile);
    connect(clearButton, &QPushButton::clicked, this, &PSTOperationsDialog::clearPST);
    connect(m_inputEdit, &QPlainTextEdit::textChanged, this, [this]() {
        loadPST(m_inputEdit->toPlainText().trimmed());
    });

    m_tabWidget->addTab(inputTab, tr("Input"));

    // ==========================================================================
    // Analysis Tab
    // ==========================================================================
    auto* analysisTab = new QWidget();
    auto* analysisLayout = new QVBoxLayout(analysisTab);

    auto* infoGroup = new QGroupBox(tr("PST Information"), analysisTab);
    auto* infoLayout = new QGridLayout(infoGroup);

    infoLayout->addWidget(new QLabel(tr("Transaction ID:"), infoGroup), 0, 0);
    m_txidLabel = new QLabel(tr("-"), infoGroup);
    m_txidLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    infoLayout->addWidget(m_txidLabel, 0, 1);

    infoLayout->addWidget(new QLabel(tr("Status:"), infoGroup), 1, 0);
    m_statusLabel = new QLabel(tr("-"), infoGroup);
    infoLayout->addWidget(m_statusLabel, 1, 1);

    infoLayout->addWidget(new QLabel(tr("Inputs:"), infoGroup), 2, 0);
    m_inputCountLabel = new QLabel(tr("-"), infoGroup);
    infoLayout->addWidget(m_inputCountLabel, 2, 1);

    infoLayout->addWidget(new QLabel(tr("Outputs:"), infoGroup), 3, 0);
    m_outputCountLabel = new QLabel(tr("-"), infoGroup);
    infoLayout->addWidget(m_outputCountLabel, 3, 1);

    infoLayout->addWidget(new QLabel(tr("Fee:"), infoGroup), 4, 0);
    m_feeLabel = new QLabel(tr("-"), infoGroup);
    infoLayout->addWidget(m_feeLabel, 4, 1);

    infoLayout->addWidget(new QLabel(tr("Signed Inputs:"), infoGroup), 5, 0);
    m_signedLabel = new QLabel(tr("-"), infoGroup);
    infoLayout->addWidget(m_signedLabel, 5, 1);

    infoLayout->setColumnStretch(1, 1);
    analysisLayout->addWidget(infoGroup);

    auto* detailsLabel = new QLabel(tr("Detailed Analysis:"), analysisTab);
    analysisLayout->addWidget(detailsLabel);

    m_detailsEdit = new QTextEdit(analysisTab);
    m_detailsEdit->setReadOnly(true);
    analysisLayout->addWidget(m_detailsEdit);

    m_tabWidget->addTab(analysisTab, tr("Analysis"));

    // ==========================================================================
    // Operations Tab
    // ==========================================================================
    auto* operationsTab = new QWidget();
    auto* operationsLayout = new QVBoxLayout(operationsTab);

    // Sign section
    auto* signGroup = new QGroupBox(tr("Sign PST"), operationsTab);
    auto* signLayout = new QVBoxLayout(signGroup);
    auto* signDesc = new QLabel(
        tr("Sign the PST using your wallet's private keys. The wallet must be unlocked."),
        signGroup);
    signDesc->setWordWrap(true);
    signLayout->addWidget(signDesc);

    m_signButton = new QPushButton(tr("Sign with Wallet"), signGroup);
    signLayout->addWidget(m_signButton);
    operationsLayout->addWidget(signGroup);

    connect(m_signButton, &QPushButton::clicked, this, &PSTOperationsDialog::signPST);

    // Combine section
    auto* combineGroup = new QGroupBox(tr("Combine PSTs"), operationsTab);
    auto* combineLayout = new QVBoxLayout(combineGroup);
    auto* combineDesc = new QLabel(
        tr("Combine multiple PSTs for the same transaction (from different signers)."),
        combineGroup);
    combineDesc->setWordWrap(true);
    combineLayout->addWidget(combineDesc);

    m_combineButton = new QPushButton(tr("Combine with Another PST..."), combineGroup);
    combineLayout->addWidget(m_combineButton);
    operationsLayout->addWidget(combineGroup);

    connect(m_combineButton, &QPushButton::clicked, this, &PSTOperationsDialog::combinePST);

    // Finalize section
    auto* finalizeGroup = new QGroupBox(tr("Finalize and Broadcast"), operationsTab);
    auto* finalizeLayout = new QVBoxLayout(finalizeGroup);
    auto* finalizeDesc = new QLabel(
        tr("Finalize the PST and extract the signed transaction for broadcast."),
        finalizeGroup);
    finalizeDesc->setWordWrap(true);
    finalizeLayout->addWidget(finalizeDesc);

    auto* finalizeButtonLayout = new QHBoxLayout();
    m_finalizeButton = new QPushButton(tr("Finalize"), finalizeGroup);
    m_broadcastButton = new QPushButton(tr("Broadcast Transaction"), finalizeGroup);

    finalizeButtonLayout->addWidget(m_finalizeButton);
    finalizeButtonLayout->addWidget(m_broadcastButton);
    finalizeLayout->addLayout(finalizeButtonLayout);
    operationsLayout->addWidget(finalizeGroup);

    connect(m_finalizeButton, &QPushButton::clicked, this, &PSTOperationsDialog::finalizePST);
    connect(m_broadcastButton, &QPushButton::clicked, this, &PSTOperationsDialog::extractAndBroadcast);

    operationsLayout->addStretch();

    m_tabWidget->addTab(operationsTab, tr("Operations"));

    // ==========================================================================
    // Output Tab
    // ==========================================================================
    auto* outputTab = new QWidget();
    auto* outputLayout = new QVBoxLayout(outputTab);

    auto* outputLabel = new QLabel(tr("Resulting PST or Transaction:"), outputTab);
    outputLayout->addWidget(outputLabel);

    m_outputEdit = new QPlainTextEdit(outputTab);
    m_outputEdit->setReadOnly(true);
    m_outputEdit->setPlaceholderText(tr("Result will appear here after operations..."));
    outputLayout->addWidget(m_outputEdit);

    auto* outputButtonLayout = new QHBoxLayout();
    m_copyButton = new QPushButton(tr("Copy to Clipboard"), outputTab);
    m_saveButton = new QPushButton(tr("Save to File..."), outputTab);

    outputButtonLayout->addWidget(m_copyButton);
    outputButtonLayout->addWidget(m_saveButton);
    outputButtonLayout->addStretch();
    outputLayout->addLayout(outputButtonLayout);

    connect(m_copyButton, &QPushButton::clicked, this, &PSTOperationsDialog::copyToClipboard);
    connect(m_saveButton, &QPushButton::clicked, this, &PSTOperationsDialog::saveToFile);

    m_tabWidget->addTab(outputTab, tr("Output"));

    mainLayout->addWidget(m_tabWidget);

    // Dialog buttons
    auto* buttonBox = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttonBox, &QDialogButtonBox::rejected, this, &QDialog::reject);
    mainLayout->addWidget(buttonBox);
}

void PSTOperationsDialog::setWalletModel(WalletModel* model)
{
    m_walletModel = model;
    m_hasWallet = (model != nullptr);
    updateButtons();
}

void PSTOperationsDialog::setNodeInterface(INodeInterface* node)
{
    m_node = node;
    updateButtons();
}

void PSTOperationsDialog::loadPST(const QString& pstBase64)
{
    if (pstBase64.isEmpty()) {
        clearPST();
        return;
    }

    // Clear all labels before loading to prevent stale data on error
    m_txidLabel->setText("-");
    m_inputCountLabel->setText("-");
    m_outputCountLabel->setText("-");
    m_statusLabel->setText("-");
    m_statusLabel->setStyleSheet("");
    m_feeLabel->setText("-");
    m_signedLabel->setText("-");
    m_detailsEdit->clear();
    m_isComplete = false;

    m_currentPST = pstBase64;

    if (m_node) {
        // Decode and analyze
        auto decodeResult = m_node->DecodePST(pstBase64);
        if (decodeResult) {
            auto json = *decodeResult;
            m_txidLabel->setText(json["txid"].toString());

            if (json.contains("tx")) {
                auto tx = json["tx"].toObject();
                m_inputCountLabel->setText(QString::number(tx["vin_count"].toInt()));
                m_outputCountLabel->setText(QString::number(tx["vout_count"].toInt()));
            }

            m_isComplete = json["is_complete"].toBool();
            m_statusLabel->setText(m_isComplete ? tr("Complete") : tr("Incomplete"));
            m_statusLabel->setStyleSheet(m_isComplete ?
                "color: green; font-weight: bold;" :
                "color: orange; font-weight: bold;");

            // Fee
            if (json.contains("fee")) {
                m_feeLabel->setText(QString::number(json["fee"].toDouble() / 10000.0, 'f', 4) + " INT");
            } else {
                m_feeLabel->setText(tr("Unknown"));
            }

            // Details
            QJsonDocument doc(json);
            m_detailsEdit->setText(QString::fromUtf8(doc.toJson(QJsonDocument::Indented)));
        } else {
            showError(tr("Failed to decode PST: invalid format"));
            m_statusLabel->setText(tr("Invalid"));
            m_statusLabel->setStyleSheet("color: red; font-weight: bold;");
        }

        // Analyze for signing status
        auto analyzeResult = m_node->AnalyzePST(pstBase64);
        if (analyzeResult) {
            auto& analysis = *analyzeResult;
            m_signedLabel->setText(QString("%1 / %2")
                .arg(analysis.inputsSigned)
                .arg(analysis.inputsTotal));
        }
    }

    updateButtons();
}

void PSTOperationsDialog::loadFromClipboard()
{
    QString text = QApplication::clipboard()->text().trimmed();
    if (text.isEmpty()) {
        showError(tr("Clipboard is empty"));
        return;
    }

    m_inputEdit->setPlainText(text);
    loadPST(text);
}

void PSTOperationsDialog::loadFromFile()
{
    QString filename = QFileDialog::getOpenFileName(
        this,
        tr("Load PST"),
        QString(),
        tr("PST Files (*.pst);;All Files (*)")
    );

    if (filename.isEmpty()) return;

    QFile file(filename);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        showError(tr("Failed to open file: %1").arg(file.errorString()));
        return;
    }

    // Check file size before reading to prevent memory exhaustion
    constexpr qint64 MAX_PST_FILE_SIZE = 1048576;  // 1 MB
    if (file.size() > MAX_PST_FILE_SIZE) {
        showError(tr("PST file too large (max %1 KB)").arg(MAX_PST_FILE_SIZE / 1024));
        file.close();
        return;
    }

    QString content = QString::fromUtf8(file.readAll()).trimmed();
    file.close();

    m_inputEdit->setPlainText(content);
    loadPST(content);
}

void PSTOperationsDialog::signPST()
{
    if (m_currentPST.isEmpty() || !m_node) return;

    if (!m_walletModel) {
        showError(tr("No wallet available for signing"));
        return;
    }

    // Check if wallet is locked
    if (m_walletModel->getEncryptionStatus() == WalletModel::EncryptionStatus::Locked) {
        showError(tr("Wallet is locked. Please unlock it first."));
        return;
    }

    auto result = m_node->SignPST(m_currentPST);
    if (result) {
        m_currentPST = *result;
        m_outputEdit->setPlainText(m_currentPST);
        m_inputEdit->setPlainText(m_currentPST);
        loadPST(m_currentPST);
        showSuccess(tr("PST signed successfully"));
        m_tabWidget->setCurrentIndex(3);  // Switch to output tab
    } else {
        showError(tr("Failed to sign PST: %1").arg(QString::fromStdString(ErrorString(result))));
    }
}

void PSTOperationsDialog::combinePST()
{
    if (m_currentPST.isEmpty() || !m_node) return;

    QString filename = QFileDialog::getOpenFileName(
        this,
        tr("Select PST to Combine"),
        QString(),
        tr("PST Files (*.pst);;All Files (*)")
    );

    if (filename.isEmpty()) return;

    QFile file(filename);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        showError(tr("Failed to open file: %1").arg(file.errorString()));
        return;
    }

    // Check file size before reading to prevent memory exhaustion
    constexpr qint64 MAX_PST_FILE_SIZE = 1048576;  // 1 MB
    if (file.size() > MAX_PST_FILE_SIZE) {
        showError(tr("PST file too large (max %1 KB)").arg(MAX_PST_FILE_SIZE / 1024));
        file.close();
        return;
    }

    QString otherPST = QString::fromUtf8(file.readAll()).trimmed();
    file.close();

    QStringList psts;
    psts << m_currentPST << otherPST;

    auto result = m_node->CombinePSTs(psts);
    if (result) {
        m_currentPST = *result;
        m_outputEdit->setPlainText(m_currentPST);
        m_inputEdit->setPlainText(m_currentPST);
        loadPST(m_currentPST);
        showSuccess(tr("PSTs combined successfully"));
        m_tabWidget->setCurrentIndex(3);
    } else {
        showError(tr("Failed to combine PSTs: %1").arg(QString::fromStdString(ErrorString(result))));
    }
}

void PSTOperationsDialog::finalizePST()
{
    if (m_currentPST.isEmpty() || !m_node) return;

    auto result = m_node->FinalizePST(m_currentPST);
    if (result) {
        m_currentPST = *result;
        m_outputEdit->setPlainText(m_currentPST);
        m_inputEdit->setPlainText(m_currentPST);
        loadPST(m_currentPST);
        showSuccess(tr("PST finalized successfully"));
        m_tabWidget->setCurrentIndex(3);
    } else {
        showError(tr("Failed to finalize PST: %1").arg(QString::fromStdString(ErrorString(result))));
    }
}

void PSTOperationsDialog::extractAndBroadcast()
{
    if (m_currentPST.isEmpty() || !m_node) return;

    // First extract the transaction
    auto extractResult = m_node->ExtractPSTTransaction(m_currentPST);
    if (!extractResult) {
        showError(tr("Failed to extract transaction: %1").arg(QString::fromStdString(ErrorString(extractResult))));
        return;
    }

    QString txHex = *extractResult;
    m_outputEdit->setPlainText(txHex);

    // Confirm broadcast
    auto reply = QMessageBox::question(
        this,
        tr("Broadcast Transaction"),
        tr("Are you sure you want to broadcast this transaction?"),
        QMessageBox::Yes | QMessageBox::No
    );

    if (reply != QMessageBox::Yes) return;

    // Broadcast
    auto broadcastResult = m_node->SendRawTransaction(txHex);
    if (broadcastResult) {
        QString txid = *broadcastResult;
        showSuccess(tr("Transaction broadcast successfully!\nTxID: %1").arg(txid));
        Q_EMIT transactionBroadcast(txid);
    } else {
        showError(tr("Failed to broadcast: %1").arg(QString::fromStdString(ErrorString(broadcastResult))));
    }
}

void PSTOperationsDialog::copyToClipboard()
{
    QString text = m_outputEdit->toPlainText();
    if (text.isEmpty()) {
        text = m_currentPST;
    }

    if (!text.isEmpty()) {
        QApplication::clipboard()->setText(text);
        showSuccess(tr("Copied to clipboard"));
    }
}

void PSTOperationsDialog::saveToFile()
{
    QString text = m_outputEdit->toPlainText();
    if (text.isEmpty()) {
        text = m_currentPST;
    }

    if (text.isEmpty()) {
        showError(tr("Nothing to save"));
        return;
    }

    QString filename = QFileDialog::getSaveFileName(
        this,
        tr("Save PST"),
        QString(),
        tr("PST Files (*.pst);;All Files (*)")
    );

    if (filename.isEmpty()) return;

    QFile file(filename);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        showError(tr("Failed to save file: %1").arg(file.errorString()));
        return;
    }

    file.write(text.toUtf8());
    file.close();

    showSuccess(tr("Saved to %1").arg(filename));
}

void PSTOperationsDialog::clearPST()
{
    m_currentPST.clear();
    m_inputEdit->clear();
    m_outputEdit->clear();
    m_detailsEdit->clear();
    m_txidLabel->setText(tr("-"));
    m_statusLabel->setText(tr("-"));
    m_statusLabel->setStyleSheet("");
    m_inputCountLabel->setText(tr("-"));
    m_outputCountLabel->setText(tr("-"));
    m_feeLabel->setText(tr("-"));
    m_signedLabel->setText(tr("-"));
    m_isComplete = false;

    updateButtons();
}

void PSTOperationsDialog::updateDisplay()
{
    // Called after operations to refresh display
    loadPST(m_currentPST);
}

void PSTOperationsDialog::updateButtons()
{
    bool hasPST = !m_currentPST.isEmpty();
    bool hasNode = (m_node != nullptr);

    m_signButton->setEnabled(hasPST && hasNode && m_hasWallet && !m_isComplete);
    m_combineButton->setEnabled(hasPST && hasNode);
    m_finalizeButton->setEnabled(hasPST && hasNode);
    m_broadcastButton->setEnabled(hasPST && hasNode && m_isComplete);
    m_copyButton->setEnabled(hasPST);
    m_saveButton->setEnabled(hasPST);
}

void PSTOperationsDialog::showError(const QString& message)
{
    Q_EMIT this->message(tr("PST Error"), message, 0);
    QMessageBox::warning(this, tr("PST Error"), message);
}

void PSTOperationsDialog::showSuccess(const QString& message)
{
    Q_EMIT this->message(tr("PST"), message, 0);
    // Don't show modal for success, just update status
}

} // namespace gui
