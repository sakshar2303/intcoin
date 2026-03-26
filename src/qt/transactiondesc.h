// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_TRANSACTIONDESC_H
#define INTCOIN_QT_TRANSACTIONDESC_H

#include <consensus/amount.h>
#include <qt/unitdisplaytype.h>

#include <QString>
#include <QJsonObject>
#include <QJsonArray>

#include <cstdint>
#include <optional>
#include <vector>

namespace gui {

class INodeInterface;

/**
 * Input/output detail for transaction display.
 */
struct TxIODetail {
    QString address;
    QString label;
    CAmount amount{0};
    bool isMine{false};
    bool isChange{false};
    uint32_t index{0};
};

/**
 * Full transaction details for display.
 */
struct TransactionDetails {
    // Basic info
    QString txid;
    QString blockHash;
    int blockHeight{0};
    int64_t timestamp{0};
    int confirmations{0};
    bool inMempool{false};
    bool isAbandoned{false};
    bool isConflicted{false};
    bool isCoinbase{false};

    // Size info
    size_t sizeBytes{0};
    size_t virtualSize{0};

    // Amounts
    CAmount totalInput{0};
    CAmount totalOutput{0};
    CAmount fee{0};
    CAmount netAmount{0};  // Credit - Debit

    // Inputs and outputs
    std::vector<TxIODetail> inputs;
    std::vector<TxIODetail> outputs;

    // Raw data
    QString txHex;

    // Message/comment
    QString comment;
    QString message;
};

/**
 * Transaction description formatter.
 *
 * Generates rich HTML-formatted transaction details for display in the
 * transaction details dialog. Fetches comprehensive information from the
 * node via RPC.
 */
class TransactionDesc {
public:
    /**
     * Format transaction details as HTML.
     *
     * @param details Pre-fetched transaction details
     * @param unit Display unit for amounts
     * @return HTML-formatted transaction details
     */
    static QString toHTML(const TransactionDetails& details,
                          UnitDisplayType unit = UnitDisplayType::INT);

    /**
     * Fetch transaction details from the node.
     *
     * @param node Node interface for RPC calls
     * @param txid Transaction ID
     * @return Transaction details or nullopt on error
     */
    static std::optional<TransactionDetails> fetchDetails(INodeInterface* node,
                                                           const QString& txid);

    /**
     * Format transaction status as HTML.
     *
     * @param confirmations Number of confirmations
     * @param inMempool Whether transaction is in mempool
     * @param isAbandoned Whether transaction is abandoned
     * @param isConflicted Whether transaction conflicts with another
     * @param isCoinbase Whether this is a coinbase transaction
     * @return HTML-formatted status string
     */
    static QString formatStatus(int confirmations,
                                 bool inMempool,
                                 bool isAbandoned,
                                 bool isConflicted,
                                 bool isCoinbase);

    /**
     * Format date and time.
     *
     * @param timestamp Unix timestamp
     * @return Formatted date/time string
     */
    static QString formatDate(int64_t timestamp);

    /**
     * Format an amount with HTML styling.
     *
     * @param amount Amount in base units
     * @param unit Display unit
     * @param showSign Show +/- prefix
     * @param colorize Apply red/green coloring
     * @return HTML-formatted amount
     */
    static QString formatAmount(CAmount amount,
                                 UnitDisplayType unit,
                                 bool showSign = false,
                                 bool colorize = false);

    /**
     * Format a transaction ID with copy support.
     *
     * @param txid Transaction ID
     * @return HTML with txid styled as monospace
     */
    static QString formatTxId(const QString& txid);

    /**
     * Format an address with optional label.
     *
     * @param address The address
     * @param label Address label (can be empty)
     * @param isMine Whether the address belongs to our wallet
     * @param isChange Whether this is a change address
     * @return HTML-formatted address
     */
    static QString formatAddress(const QString& address,
                                  const QString& label,
                                  bool isMine,
                                  bool isChange);

    /**
     * Format transaction size.
     *
     * @param sizeBytes Raw size in bytes
     * @param virtualSize Virtual size (weight/4)
     * @return Formatted size string
     */
    static QString formatSize(size_t sizeBytes, size_t virtualSize);

    /**
     * Format fee rate.
     *
     * @param fee Fee in base units
     * @param virtualSize Virtual size in vbytes
     * @param unit Display unit
     * @return Formatted fee rate string
     */
    static QString formatFeeRate(CAmount fee,
                                  size_t virtualSize,
                                  UnitDisplayType unit);

private:
    /**
     * Generate the status section HTML.
     */
    static QString buildStatusSection(const TransactionDetails& details);

    /**
     * Generate the transaction info section HTML.
     */
    static QString buildTransactionSection(const TransactionDetails& details);

    /**
     * Generate the inputs section HTML.
     */
    static QString buildInputsSection(const TransactionDetails& details,
                                       UnitDisplayType unit);

    /**
     * Generate the outputs section HTML.
     */
    static QString buildOutputsSection(const TransactionDetails& details,
                                        UnitDisplayType unit);

    /**
     * Generate the amounts summary section HTML.
     */
    static QString buildAmountsSection(const TransactionDetails& details,
                                        UnitDisplayType unit);

    /**
     * Generate the raw transaction section HTML (collapsible).
     */
    static QString buildRawTxSection(const TransactionDetails& details);

    /**
     * Get CSS styles for the HTML document.
     */
    static QString getStyles();
};

} // namespace gui

#endif // INTCOIN_QT_TRANSACTIONDESC_H
