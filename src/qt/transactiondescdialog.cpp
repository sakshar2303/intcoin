// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/transactiondescdialog.h>
#include <qt/intcoinamount.h>
#include <qt/nodeinterface.h>
#include <qt/transactiontablemodel.h>

#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QMessageBox>
#include <QModelIndex>
#include <QPushButton>
#include <QTextBrowser>
#include <QUrl>
#include <QVBoxLayout>

// ============================================================================
// TransactionDescDialog
// ============================================================================

TransactionDescDialog::TransactionDescDialog(const QModelIndex& index,
                                               gui::INodeInterface* node,
                                               gui::UnitDisplayType unit,
                                               QWidget* parent)
    : QDialog(parent)
    , m_node(node)
    , m_unit(unit)
{
    // Extract txid from model
    m_txid = index.data(gui::TransactionTableModel::TxIdRole).toString();

    setupUI();
    loadTransaction(m_txid);
}

TransactionDescDialog::TransactionDescDialog(const QString& txid,
                                               gui::INodeInterface* node,
                                               gui::UnitDisplayType unit,
                                               QWidget* parent)
    : QDialog(parent)
    , m_node(node)
    , m_unit(unit)
    , m_txid(txid)
{
    setupUI();
    loadTransaction(m_txid);
}

TransactionDescDialog::~TransactionDescDialog() = default;

void TransactionDescDialog::setupUI()
{
    setWindowTitle(tr("Transaction Details"));
    setMinimumSize(650, 500);
    resize(700, 600);

    auto* mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(10, 10, 10, 10);
    mainLayout->setSpacing(8);

    // Text browser for HTML content
    m_textBrowser = new QTextBrowser(this);
    m_textBrowser->setOpenLinks(false);
    m_textBrowser->setOpenExternalLinks(false);
    connect(m_textBrowser, &QTextBrowser::anchorClicked,
            this, &TransactionDescDialog::onLinkClicked);
    mainLayout->addWidget(m_textBrowser, 1);

    // Button row
    auto* buttonLayout = new QHBoxLayout();
    buttonLayout->setSpacing(8);

    m_copyTxIdButton = new QPushButton(tr("Copy Transaction ID"), this);
    m_copyTxIdButton->setToolTip(tr("Copy the transaction ID to clipboard"));
    connect(m_copyTxIdButton, &QPushButton::clicked, this, &TransactionDescDialog::copyTxId);
    buttonLayout->addWidget(m_copyTxIdButton);

    m_copyRawTxButton = new QPushButton(tr("Copy Raw Transaction"), this);
    m_copyRawTxButton->setToolTip(tr("Copy the raw transaction hex to clipboard"));
    connect(m_copyRawTxButton, &QPushButton::clicked, this, &TransactionDescDialog::copyRawTx);
    buttonLayout->addWidget(m_copyRawTxButton);

    m_refreshButton = new QPushButton(tr("Refresh"), this);
    m_refreshButton->setToolTip(tr("Refresh transaction details from the node"));
    connect(m_refreshButton, &QPushButton::clicked, this, &TransactionDescDialog::refresh);
    buttonLayout->addWidget(m_refreshButton);

    buttonLayout->addStretch();

    auto* closeButton = new QPushButton(tr("Close"), this);
    connect(closeButton, &QPushButton::clicked, this, &QDialog::close);
    buttonLayout->addWidget(closeButton);

    mainLayout->addLayout(buttonLayout);
}

void TransactionDescDialog::loadTransaction(const QString& txid)
{
    if (txid.isEmpty()) {
        m_textBrowser->setHtml(
            "<html><body><p style='color: #cb2431;'>" +
            tr("No transaction ID specified.") +
            "</p></body></html>");
        m_copyRawTxButton->setEnabled(false);
        return;
    }

    if (!m_node || !m_node->IsConnected()) {
        m_textBrowser->setHtml(
            "<html><body><p style='color: #cb2431;'>" +
            tr("Not connected to node. Cannot fetch transaction details.") +
            "</p></body></html>");
        m_copyRawTxButton->setEnabled(false);
        m_refreshButton->setEnabled(false);
        return;
    }

    // Fetch details from node
    m_details = gui::TransactionDesc::fetchDetails(m_node, txid);

    updateDisplay();
}

void TransactionDescDialog::updateDisplay()
{
    if (!m_details) {
        m_textBrowser->setHtml(
            "<html><body><p style='color: #cb2431;'>" +
            tr("Failed to fetch transaction details for: %1").arg(m_txid) +
            "</p><p>" +
            tr("The transaction may not exist or the node is not responding.") +
            "</p></body></html>");
        m_copyRawTxButton->setEnabled(false);
        return;
    }

    // Generate HTML
    QString html = gui::TransactionDesc::toHTML(*m_details, m_unit);
    m_textBrowser->setHtml(html);

    // Enable/disable raw tx button
    m_copyRawTxButton->setEnabled(!m_details->txHex.isEmpty());

    // Update window title with txid
    setWindowTitle(tr("Transaction Details - %1...%2")
                       .arg(m_txid.left(8), m_txid.right(8)));
}

void TransactionDescDialog::refresh()
{
    loadTransaction(m_txid);
}

void TransactionDescDialog::copyTxId()
{
    QApplication::clipboard()->setText(m_txid);

    // Show brief feedback
    QMessageBox::information(this, tr("Copied"),
                             tr("Transaction ID copied to clipboard."),
                             QMessageBox::Ok);
}

void TransactionDescDialog::copyRawTx()
{
    if (!m_details || m_details->txHex.isEmpty()) {
        QMessageBox::warning(this, tr("Error"),
                             tr("Raw transaction data not available."),
                             QMessageBox::Ok);
        return;
    }

    QApplication::clipboard()->setText(m_details->txHex);

    // Show brief feedback
    QMessageBox::information(this, tr("Copied"),
                             tr("Raw transaction hex copied to clipboard."),
                             QMessageBox::Ok);
}

void TransactionDescDialog::onLinkClicked(const QUrl& url)
{
    // Handle special links
    QString scheme = url.scheme();

    if (scheme == "copy") {
        // copy:txid or copy:address
        QString what = url.host();
        if (what == "txid") {
            copyTxId();
        } else if (what == "rawtx") {
            copyRawTx();
        }
    } else if (scheme == "http" || scheme == "https") {
        // Open external links in browser
        QDesktopServices::openUrl(url);
    }
}
