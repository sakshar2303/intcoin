// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/transactiondesc.h>
#include <qt/intcoinamount.h>
#include <qt/nodeinterface.h>

#include <QDateTime>
#include <QJsonDocument>
#include <QLocale>

namespace gui {

QString TransactionDesc::toHTML(const TransactionDetails& details,
                                 UnitDisplayType unit)
{
    QString html;
    html.reserve(8000);

    // Start HTML document with styles
    html += "<!DOCTYPE html><html><head><meta charset=\"utf-8\">";
    html += getStyles();
    html += "</head><body>";

    // Status section
    html += buildStatusSection(details);

    // Transaction info section
    html += buildTransactionSection(details);

    // Inputs section
    if (!details.inputs.empty()) {
        html += buildInputsSection(details, unit);
    }

    // Outputs section
    if (!details.outputs.empty()) {
        html += buildOutputsSection(details, unit);
    }

    // Amounts summary
    html += buildAmountsSection(details, unit);

    // Coinbase notice
    if (details.isCoinbase) {
        html += "<div class=\"section coinbase-notice\">";
        html += "<h3>" + QObject::tr("Coinbase Transaction") + "</h3>";
        html += "<p>" + QObject::tr("Generated coins must mature 100 blocks before they can be spent.") + "</p>";
        if (details.confirmations < 100) {
            int remaining = 100 - details.confirmations;
            html += "<p class=\"matures\">" + QObject::tr("Matures in %n more block(s)", "", remaining) + "</p>";
        }
        html += "</div>";
    }

    // Raw transaction section (collapsible)
    if (!details.txHex.isEmpty()) {
        html += buildRawTxSection(details);
    }

    html += "</body></html>";
    return html;
}

std::optional<TransactionDetails> TransactionDesc::fetchDetails(INodeInterface* node,
                                                                  const QString& txid)
{
    if (!node || !node->IsConnected()) {
        return std::nullopt;
    }

    TransactionDetails details;
    details.txid = txid;

    // Fetch raw transaction with verbose output
    auto txResult = node->GetRawTransaction(txid, true);
    if (!txResult) {
        return std::nullopt;
    }

    QJsonObject txData = *txResult;

    // Parse basic info
    details.blockHash = txData.value("blockhash").toString();
    details.blockHeight = txData.value("blockheight").toInt(0);
    details.timestamp = static_cast<int64_t>(txData.value("time").toDouble(0));
    details.confirmations = txData.value("confirmations").toInt(0);
    details.sizeBytes = static_cast<size_t>(txData.value("size").toInt(0));
    details.virtualSize = static_cast<size_t>(txData.value("vsize").toInt(0));

    // If no vsize, use size
    if (details.virtualSize == 0) {
        details.virtualSize = details.sizeBytes;
    }

    // Get hex
    details.txHex = txData.value("hex").toString();

    // Check if in mempool
    if (details.confirmations == 0 && !details.isAbandoned) {
        auto mempoolResult = node->GetRawMempool();
        if (mempoolResult) {
            details.inMempool = mempoolResult->contains(txid);
        }
    }

    // Check if coinbase
    QJsonArray vinArray = txData.value("vin").toArray();
    if (!vinArray.isEmpty()) {
        QJsonObject firstInput = vinArray.first().toObject();
        details.isCoinbase = firstInput.contains("coinbase");
    }

    // Parse inputs
    for (const QJsonValue& vinVal : vinArray) {
        QJsonObject vin = vinVal.toObject();
        TxIODetail input;

        if (vin.contains("coinbase")) {
            input.address = QObject::tr("Coinbase (newly generated coins)");
            input.isMine = false;
        } else {
            QString prevTxid = vin.value("txid").toString();
            int prevVout = vin.value("vout").toInt(0);
            input.index = static_cast<uint32_t>(prevVout);

            // Try to get the previous output details
            auto prevTxResult = node->GetRawTransaction(prevTxid, true);
            if (prevTxResult) {
                QJsonArray prevVouts = prevTxResult->value("vout").toArray();
                if (prevVout < prevVouts.size()) {
                    QJsonObject prevOutput = prevVouts.at(prevVout).toObject();
                    QJsonObject scriptPubKey = prevOutput.value("scriptPubKey").toObject();

                    // Get amount
                    input.amount = static_cast<CAmount>(prevOutput.value("value").toDouble(0) * COIN);
                    details.totalInput += input.amount;

                    // Get address
                    if (scriptPubKey.contains("address")) {
                        input.address = scriptPubKey.value("address").toString();
                    } else if (scriptPubKey.contains("addresses")) {
                        QJsonArray addrs = scriptPubKey.value("addresses").toArray();
                        if (!addrs.isEmpty()) {
                            input.address = addrs.first().toString();
                        }
                    }
                }
            }
        }

        // Check if input is ours (would need wallet RPC for accurate info)
        // For now, we'll set this based on address lookup if available

        details.inputs.push_back(input);
    }

    // Parse outputs
    QJsonArray voutArray = txData.value("vout").toArray();
    for (const QJsonValue& voutVal : voutArray) {
        QJsonObject vout = voutVal.toObject();
        TxIODetail output;

        output.index = static_cast<uint32_t>(vout.value("n").toInt(0));
        output.amount = static_cast<CAmount>(vout.value("value").toDouble(0) * COIN);
        details.totalOutput += output.amount;

        QJsonObject scriptPubKey = vout.value("scriptPubKey").toObject();

        // Get address
        if (scriptPubKey.contains("address")) {
            output.address = scriptPubKey.value("address").toString();
        } else if (scriptPubKey.contains("addresses")) {
            QJsonArray addrs = scriptPubKey.value("addresses").toArray();
            if (!addrs.isEmpty()) {
                output.address = addrs.first().toString();
            }
        }

        // Check type for unspendable outputs
        QString type = scriptPubKey.value("type").toString();
        if (type == "nulldata") {
            output.address = QObject::tr("OP_RETURN (unspendable)");
        }

        details.outputs.push_back(output);
    }

    // Calculate fee (for non-coinbase transactions)
    if (!details.isCoinbase && details.totalInput > 0) {
        details.fee = details.totalInput - details.totalOutput;
    }

    // Try to get wallet-specific info via listtransactions
    auto txListResult = node->ListTransactions(100, 0);
    if (txListResult) {
        for (const auto& wtx : *txListResult) {
            if (wtx.txid == txid) {
                details.netAmount += wtx.amount;
                if (wtx.fee != 0) {
                    details.fee = -wtx.fee;  // Fee is returned as negative in listtransactions
                }
                // Get label if available
                if (!wtx.label.isEmpty()) {
                    // Find matching output and set label
                    for (auto& output : details.outputs) {
                        if (output.address == wtx.address) {
                            output.label = wtx.label;
                            output.isMine = (wtx.category == "receive" || wtx.category == "generate");
                        }
                    }
                    // Also check inputs
                    for (auto& input : details.inputs) {
                        if (input.address == wtx.address) {
                            input.label = wtx.label;
                            input.isMine = (wtx.category == "send");
                        }
                    }
                }
                // Check for abandoned/conflicted
                // These would need to be added to WalletTransaction struct
                break;
            }
        }
    }

    return details;
}

QString TransactionDesc::formatStatus(int confirmations,
                                       bool inMempool,
                                       bool isAbandoned,
                                       bool isConflicted,
                                       bool isCoinbase)
{
    QString status;
    QString statusClass;

    if (isAbandoned) {
        status = QObject::tr("Abandoned");
        statusClass = "status-abandoned";
    } else if (isConflicted) {
        status = QObject::tr("Conflicted");
        statusClass = "status-conflicted";
    } else if (confirmations < 0) {
        status = QObject::tr("Conflicted with a transaction with %1 confirmations")
                    .arg(-confirmations);
        statusClass = "status-conflicted";
    } else if (confirmations == 0) {
        if (inMempool) {
            status = QObject::tr("Unconfirmed, in memory pool");
            statusClass = "status-unconfirmed";
        } else {
            status = QObject::tr("Unconfirmed, not in memory pool");
            statusClass = "status-unconfirmed";
        }
    } else if (confirmations < 6) {
        status = QObject::tr("%n confirmation(s)", "", confirmations);
        statusClass = "status-confirming";
    } else {
        status = QObject::tr("Confirmed (%n confirmations)", "", confirmations);
        statusClass = "status-confirmed";
    }

    // Add maturity status for coinbase
    if (isCoinbase && confirmations >= 0 && confirmations < 100) {
        status += " - " + QObject::tr("Immature");
        statusClass = "status-immature";
    }

    return QString("<span class=\"%1\">%2</span>").arg(statusClass, status);
}

QString TransactionDesc::formatDate(int64_t timestamp)
{
    if (timestamp == 0) {
        return QObject::tr("Unknown");
    }
    QDateTime dateTime = QDateTime::fromSecsSinceEpoch(timestamp);
    return QLocale::system().toString(dateTime, QLocale::LongFormat);
}

QString TransactionDesc::formatAmount(CAmount amount,
                                       UnitDisplayType unit,
                                       bool showSign,
                                       bool colorize)
{
    QString formatted = INTcoinAmount::FormatWithUnit(amount, unit, true);

    if (showSign && amount > 0) {
        formatted = "+" + formatted;
    }

    if (colorize) {
        QString colorClass = amount >= 0 ? "amount-positive" : "amount-negative";
        return QString("<span class=\"%1\">%2</span>").arg(colorClass, formatted);
    }

    return formatted;
}

QString TransactionDesc::formatTxId(const QString& txid)
{
    return QString("<span class=\"txid\" title=\"%1\">%2</span>")
        .arg(txid, txid);
}

QString TransactionDesc::formatAddress(const QString& address,
                                        const QString& label,
                                        bool isMine,
                                        bool isChange)
{
    QString html = "<span class=\"address\">" + address + "</span>";

    QStringList tags;
    if (isMine) {
        tags << QObject::tr("own address");
    }
    if (isChange) {
        tags << QObject::tr("change");
    }
    if (!label.isEmpty()) {
        tags << QObject::tr("label: %1").arg(label);
    }

    if (!tags.isEmpty()) {
        html += " <span class=\"address-tags\">(" + tags.join(", ") + ")</span>";
    }

    return html;
}

QString TransactionDesc::formatSize(size_t sizeBytes, size_t virtualSize)
{
    if (sizeBytes == virtualSize || virtualSize == 0) {
        return QString("%1 bytes").arg(sizeBytes);
    }
    return QString("%1 bytes (%2 vbytes)")
        .arg(sizeBytes)
        .arg(virtualSize);
}

QString TransactionDesc::formatFeeRate(CAmount fee,
                                        size_t virtualSize,
                                        UnitDisplayType unit)
{
    if (virtualSize == 0) {
        return QObject::tr("Unknown");
    }

    // Calculate fee rate in base units per vbyte
    double feeRate = static_cast<double>(fee) / static_cast<double>(virtualSize);

    // Format based on unit
    if (unit == UnitDisplayType::INT) {
        // Show as INT/KB
        double feePerKB = feeRate * 1000.0 / static_cast<double>(COIN);
        return QString("%1 INT/KB").arg(feePerKB, 0, 'f', 8);
    } else {
        // Show as base units per vB
        return QString("%1 sat/vB").arg(feeRate, 0, 'f', 2);
    }
}

QString TransactionDesc::buildStatusSection(const TransactionDetails& details)
{
    QString html = "<div class=\"section status-section\">";
    html += "<h3>" + QObject::tr("Status") + "</h3>";
    html += "<table class=\"info-table\">";

    // Status
    html += "<tr><td class=\"label\">" + QObject::tr("Status:") + "</td><td>";
    html += formatStatus(details.confirmations, details.inMempool,
                         details.isAbandoned, details.isConflicted, details.isCoinbase);
    html += "</td></tr>";

    // Confirmations
    if (details.confirmations > 0) {
        html += "<tr><td class=\"label\">" + QObject::tr("Confirmations:") + "</td><td>";
        html += QString::number(details.confirmations);
        html += "</td></tr>";
    }

    // Date
    html += "<tr><td class=\"label\">" + QObject::tr("Date:") + "</td><td>";
    html += formatDate(details.timestamp);
    html += "</td></tr>";

    // Block info (if confirmed)
    if (details.confirmations > 0) {
        if (details.blockHeight > 0) {
            html += "<tr><td class=\"label\">" + QObject::tr("Block Height:") + "</td><td>";
            html += QString::number(details.blockHeight);
            html += "</td></tr>";
        }
        if (!details.blockHash.isEmpty()) {
            html += "<tr><td class=\"label\">" + QObject::tr("Block Hash:") + "</td><td>";
            html += "<span class=\"hash\">" + details.blockHash + "</span>";
            html += "</td></tr>";
        }
    }

    html += "</table></div>";
    return html;
}

QString TransactionDesc::buildTransactionSection(const TransactionDetails& details)
{
    QString html = "<div class=\"section transaction-section\">";
    html += "<h3>" + QObject::tr("Transaction") + "</h3>";
    html += "<table class=\"info-table\">";

    // Transaction ID
    html += "<tr><td class=\"label\">" + QObject::tr("Transaction ID:") + "</td><td>";
    html += formatTxId(details.txid);
    html += "</td></tr>";

    // Size
    if (details.sizeBytes > 0) {
        html += "<tr><td class=\"label\">" + QObject::tr("Size:") + "</td><td>";
        html += formatSize(details.sizeBytes, details.virtualSize);
        html += "</td></tr>";
    }

    // Comment/Message
    if (!details.comment.isEmpty()) {
        html += "<tr><td class=\"label\">" + QObject::tr("Comment:") + "</td><td>";
        html += details.comment.toHtmlEscaped();
        html += "</td></tr>";
    }
    if (!details.message.isEmpty()) {
        html += "<tr><td class=\"label\">" + QObject::tr("Message:") + "</td><td>";
        html += details.message.toHtmlEscaped();
        html += "</td></tr>";
    }

    html += "</table></div>";
    return html;
}

QString TransactionDesc::buildInputsSection(const TransactionDetails& details,
                                             UnitDisplayType unit)
{
    QString html = "<div class=\"section inputs-section\">";
    html += "<h3>" + QObject::tr("Inputs (%n)", "", static_cast<int>(details.inputs.size())) + "</h3>";
    html += "<table class=\"io-table\">";
    html += "<tr class=\"header\"><th>#</th><th>" + QObject::tr("Address") + "</th><th class=\"amount\">" + QObject::tr("Amount") + "</th></tr>";

    for (const auto& input : details.inputs) {
        html += "<tr>";
        html += "<td class=\"index\">" + QString::number(input.index) + "</td>";
        html += "<td class=\"address-cell\">";
        html += formatAddress(input.address, input.label, input.isMine, input.isChange);
        html += "</td>";
        html += "<td class=\"amount-cell\">";
        if (input.amount > 0) {
            html += formatAmount(input.amount, unit, false, false);
        } else if (!details.isCoinbase || !input.address.contains("Coinbase")) {
            html += QObject::tr("Unknown");
        }
        html += "</td>";
        html += "</tr>";
    }

    // Total inputs
    if (details.totalInput > 0) {
        html += "<tr class=\"total\"><td colspan=\"2\"><strong>" + QObject::tr("Total Input:") + "</strong></td>";
        html += "<td class=\"amount-cell\"><strong>" + formatAmount(details.totalInput, unit, false, false) + "</strong></td></tr>";
    }

    html += "</table></div>";
    return html;
}

QString TransactionDesc::buildOutputsSection(const TransactionDetails& details,
                                              UnitDisplayType unit)
{
    QString html = "<div class=\"section outputs-section\">";
    html += "<h3>" + QObject::tr("Outputs (%n)", "", static_cast<int>(details.outputs.size())) + "</h3>";
    html += "<table class=\"io-table\">";
    html += "<tr class=\"header\"><th>#</th><th>" + QObject::tr("Address") + "</th><th class=\"amount\">" + QObject::tr("Amount") + "</th></tr>";

    for (const auto& output : details.outputs) {
        QString rowClass = output.isMine ? "own" : "";
        if (output.isChange) {
            rowClass += " change";
        }
        html += "<tr class=\"" + rowClass.trimmed() + "\">";
        html += "<td class=\"index\">" + QString::number(output.index) + "</td>";
        html += "<td class=\"address-cell\">";
        html += formatAddress(output.address, output.label, output.isMine, output.isChange);
        html += "</td>";
        html += "<td class=\"amount-cell\">";
        html += formatAmount(output.amount, unit, false, output.isMine);
        html += "</td>";
        html += "</tr>";
    }

    // Total outputs
    html += "<tr class=\"total\"><td colspan=\"2\"><strong>" + QObject::tr("Total Output:") + "</strong></td>";
    html += "<td class=\"amount-cell\"><strong>" + formatAmount(details.totalOutput, unit, false, false) + "</strong></td></tr>";

    html += "</table></div>";
    return html;
}

QString TransactionDesc::buildAmountsSection(const TransactionDetails& details,
                                              UnitDisplayType unit)
{
    QString html = "<div class=\"section amounts-section\">";
    html += "<h3>" + QObject::tr("Amount") + "</h3>";
    html += "<table class=\"info-table\">";

    // Fee (for non-coinbase)
    if (!details.isCoinbase && details.fee > 0) {
        html += "<tr><td class=\"label\">" + QObject::tr("Transaction Fee:") + "</td><td>";
        html += formatAmount(details.fee, unit, false, false);

        // Fee rate
        if (details.virtualSize > 0) {
            html += " (" + formatFeeRate(details.fee, details.virtualSize, unit) + ")";
        }
        html += "</td></tr>";
    }

    // Net amount (wallet perspective)
    if (details.netAmount != 0) {
        QString netLabel = details.netAmount > 0 ? QObject::tr("Net Received:") : QObject::tr("Net Sent:");
        html += "<tr class=\"net-amount\"><td class=\"label\"><strong>" + netLabel + "</strong></td><td>";
        html += "<strong>" + formatAmount(details.netAmount, unit, true, true) + "</strong>";
        html += "</td></tr>";
    }

    html += "</table></div>";
    return html;
}

QString TransactionDesc::buildRawTxSection(const TransactionDetails& details)
{
    QString html = "<div class=\"section raw-section\">";
    html += "<h3 class=\"collapsible\">" + QObject::tr("Raw Transaction (click to expand)") + "</h3>";
    html += "<div class=\"raw-content collapsed\">";
    html += "<textarea class=\"raw-tx\" readonly rows=\"6\">";
    html += details.txHex.toHtmlEscaped();
    html += "</textarea>";
    html += "</div></div>";

    // Add JavaScript for collapsible functionality
    html += "<script>";
    html += "document.querySelectorAll('.collapsible').forEach(function(h) {";
    html += "  h.onclick = function() {";
    html += "    var content = this.nextElementSibling;";
    html += "    content.classList.toggle('collapsed');";
    html += "    this.classList.toggle('expanded');";
    html += "  };";
    html += "});";
    html += "</script>";

    return html;
}

QString TransactionDesc::getStyles()
{
    return R"(
<style>
body {
    font-family: -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, "Helvetica Neue", Arial, sans-serif;
    font-size: 13px;
    line-height: 1.5;
    color: #333;
    padding: 10px;
    margin: 0;
}
h3 {
    font-size: 14px;
    font-weight: 600;
    color: #444;
    margin: 15px 0 8px 0;
    padding-bottom: 4px;
    border-bottom: 1px solid #e0e0e0;
}
.section {
    margin-bottom: 15px;
}
.info-table {
    width: 100%;
    border-collapse: collapse;
}
.info-table td {
    padding: 4px 8px;
    vertical-align: top;
}
.info-table td.label {
    width: 140px;
    font-weight: 500;
    color: #666;
}
.io-table {
    width: 100%;
    border-collapse: collapse;
    margin-top: 5px;
}
.io-table th, .io-table td {
    padding: 6px 8px;
    text-align: left;
    border-bottom: 1px solid #eee;
}
.io-table th {
    background: #f8f8f8;
    font-weight: 500;
    color: #666;
}
.io-table th.amount, .io-table td.amount-cell {
    text-align: right;
    width: 150px;
}
.io-table td.index {
    width: 30px;
    text-align: center;
    color: #999;
}
.io-table tr.own {
    background: #f0f9ff;
}
.io-table tr.total {
    background: #f5f5f5;
    font-weight: 500;
}
.txid, .hash, .address {
    font-family: "SF Mono", SFMono-Regular, Consolas, "Liberation Mono", Menlo, monospace;
    font-size: 11px;
    word-break: break-all;
}
.address-tags {
    font-size: 11px;
    color: #888;
}
.amount-positive {
    color: #22863a;
}
.amount-negative {
    color: #cb2431;
}
.status-confirmed {
    color: #22863a;
    font-weight: 500;
}
.status-confirming {
    color: #0366d6;
}
.status-unconfirmed {
    color: #e36209;
}
.status-conflicted, .status-abandoned {
    color: #cb2431;
}
.status-immature {
    color: #6f42c1;
}
.net-amount td {
    padding-top: 10px !important;
    border-top: 1px solid #ddd;
}
.coinbase-notice {
    background: #fffbdd;
    border: 1px solid #f9c513;
    border-radius: 4px;
    padding: 10px;
}
.coinbase-notice h3 {
    margin-top: 0;
    border: none;
}
.collapsible {
    cursor: pointer;
    user-select: none;
}
.collapsible::before {
    content: "\25B6";
    display: inline-block;
    margin-right: 6px;
    font-size: 10px;
}
.collapsible.expanded::before {
    content: "\25BC";
}
.raw-content.collapsed {
    display: none;
}
.raw-tx {
    width: 100%;
    font-family: "SF Mono", SFMono-Regular, Consolas, monospace;
    font-size: 10px;
    padding: 8px;
    border: 1px solid #ddd;
    border-radius: 4px;
    background: #f8f8f8;
    resize: vertical;
}
</style>
)";
}

} // namespace gui
