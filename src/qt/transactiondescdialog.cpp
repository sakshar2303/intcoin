// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <qt/transactiondescdialog.h>
#include <qt/intcoinamount.h>
#include <qt/transactiontablemodel.h>
#include <qt/unitdisplaytype.h>

#include <QDateTime>
#include <QDialogButtonBox>
#include <QLocale>
#include <QModelIndex>
#include <QTextEdit>
#include <QVBoxLayout>

// ============================================================================
// TransactionDescDialog
// ============================================================================

TransactionDescDialog::TransactionDescDialog(const QModelIndex& index, QWidget* parent)
    : QDialog(parent)
{
    setWindowTitle(tr("Transaction Details"));
    setMinimumSize(500, 400);

    auto* layout = new QVBoxLayout(this);

    m_detailText = new QTextEdit(this);
    m_detailText->setReadOnly(true);
    layout->addWidget(m_detailText);

    auto* buttonBox = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttonBox, &QDialogButtonBox::rejected, this, &QDialog::close);
    layout->addWidget(buttonBox);

    // Extract data from model
    QString txid = index.data(gui::TransactionTableModel::TxIdRole).toString();
    int confirmations = index.data(gui::TransactionTableModel::ConfirmationsRole).toInt();
    int64_t timestamp = index.data(gui::TransactionTableModel::DateRole).toLongLong();
    int64_t amount = index.data(gui::TransactionTableModel::AmountRole).toLongLong();
    QString address = index.data(gui::TransactionTableModel::AddressRole).toString();
    QString label = index.data(gui::TransactionTableModel::LabelRole).toString();

    // Generate HTML description
    QString html = TransactionDesc::toHTML(
        txid,
        confirmations,
        0,  // block height - would need additional model role
        timestamp,
        amount,
        0,  // fee - would need additional model role
        address,
        label,
        false  // isCoinbase - would need additional model role
    );

    m_detailText->setHtml(html);
}

TransactionDescDialog::~TransactionDescDialog() = default;

// ============================================================================
// TransactionDesc
// ============================================================================

QString TransactionDesc::toHTML(const QString& txid,
                                int confirmations,
                                int blockHeight,
                                int64_t timestamp,
                                int64_t amount,
                                int64_t fee,
                                const QString& address,
                                const QString& label,
                                bool isCoinbase)
{
    QString html;
    html += "<html><head/><body>";

    // Status section
    html += "<h3>" + QObject::tr("Status") + "</h3>";
    html += "<table>";
    html += "<tr><td><b>" + QObject::tr("Status:") + "</b></td><td>";
    html += getStatusDescription(confirmations);
    html += "</td></tr>";

    if (confirmations > 0) {
        html += "<tr><td><b>" + QObject::tr("Confirmations:") + "</b></td><td>";
        html += QString::number(confirmations);
        html += "</td></tr>";
    }

    if (blockHeight > 0) {
        html += "<tr><td><b>" + QObject::tr("Block Height:") + "</b></td><td>";
        html += QString::number(blockHeight);
        html += "</td></tr>";
    }

    html += "<tr><td><b>" + QObject::tr("Date:") + "</b></td><td>";
    html += formatDate(timestamp);
    html += "</td></tr>";
    html += "</table>";

    // Transaction details section
    html += "<h3>" + QObject::tr("Transaction") + "</h3>";
    html += "<table>";

    html += "<tr><td><b>" + QObject::tr("Transaction ID:") + "</b></td><td>";
    html += "<span style='font-family: monospace;'>" + txid + "</span>";
    html += "</td></tr>";

    if (!address.isEmpty()) {
        QString addrLabel = amount > 0 ? QObject::tr("From:") : QObject::tr("To:");
        html += "<tr><td><b>" + addrLabel + "</b></td><td>";
        html += "<span style='font-family: monospace;'>" + address + "</span>";
        if (!label.isEmpty()) {
            html += " (" + label + ")";
        }
        html += "</td></tr>";
    }

    html += "</table>";

    // Amount section
    html += "<h3>" + QObject::tr("Amount") + "</h3>";
    html += "<table>";

    QString amountStr = gui::INTcoinAmount::FormatWithUnit(amount, gui::UnitDisplayType::INT);
    QString amountLabel = amount > 0 ? QObject::tr("Credit:") : QObject::tr("Debit:");

    html += "<tr><td><b>" + amountLabel + "</b></td><td>";
    if (amount > 0) {
        html += "<span style='color: green;'>" + amountStr + "</span>";
    } else {
        html += "<span style='color: red;'>" + amountStr + "</span>";
    }
    html += "</td></tr>";

    if (fee != 0 && amount < 0) {
        html += "<tr><td><b>" + QObject::tr("Transaction Fee:") + "</b></td><td>";
        html += gui::INTcoinAmount::FormatWithUnit(-fee, gui::UnitDisplayType::INT);
        html += "</td></tr>";

        int64_t netAmount = amount + fee;
        html += "<tr><td><b>" + QObject::tr("Net Amount:") + "</b></td><td>";
        html += gui::INTcoinAmount::FormatWithUnit(netAmount, gui::UnitDisplayType::INT);
        html += "</td></tr>";
    }

    html += "</table>";

    // Additional info for coinbase
    if (isCoinbase) {
        html += "<h3>" + QObject::tr("Coinbase") + "</h3>";
        html += "<p>" + QObject::tr("Generated coins must mature 100 blocks before they can be spent.") + "</p>";

        if (confirmations < 100) {
            int remaining = 100 - confirmations;
            html += "<p>" + QObject::tr("Matures in %n block(s)", "", remaining) + "</p>";
        }
    }

    html += "</body></html>";

    return html;
}

QString TransactionDesc::getStatusDescription(int confirmations, int maturity)
{
    if (confirmations < 0) {
        return QObject::tr("Conflicted");
    } else if (confirmations == 0) {
        return QObject::tr("Unconfirmed, in memory pool");
    } else if (confirmations < 6) {
        return QObject::tr("%n confirmation(s)", "", confirmations);
    } else {
        return QObject::tr("Confirmed (%n confirmations)", "", confirmations);
    }
}

QString TransactionDesc::formatDate(int64_t timestamp)
{
    QDateTime dateTime = QDateTime::fromSecsSinceEpoch(timestamp);
    return QLocale::system().toString(dateTime, QLocale::LongFormat);
}
