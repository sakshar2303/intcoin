// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_TRANSACTIONDESCDIALOG_H
#define INTCOIN_QT_TRANSACTIONDESCDIALOG_H

#include <QDialog>

QT_BEGIN_NAMESPACE
class QModelIndex;
class QTextEdit;
QT_END_NAMESPACE

/**
 * Dialog showing transaction details.
 *
 * Displays comprehensive information about a transaction including:
 * - Status and confirmations
 * - Date and time
 * - From/to addresses
 * - Amounts and fees
 * - Raw transaction data
 */
class TransactionDescDialog : public QDialog
{
    Q_OBJECT

public:
    explicit TransactionDescDialog(const QModelIndex& index, QWidget* parent = nullptr);
    ~TransactionDescDialog();

private:
    QTextEdit* m_detailText{nullptr};
};

/**
 * Transaction description formatter.
 *
 * Generates HTML-formatted transaction details for display.
 */
class TransactionDesc
{
public:
    /**
     * Format transaction details as HTML.
     *
     * @param txid Transaction ID
     * @param confirmations Number of confirmations
     * @param blockHeight Block height (0 if unconfirmed)
     * @param timestamp Transaction timestamp
     * @param amount Transaction amount (can be negative for sends)
     * @param fee Transaction fee
     * @param address Primary address involved
     * @param label Address label
     * @param isCoinbase Whether this is a coinbase transaction
     * @return HTML-formatted transaction details
     */
    static QString toHTML(const QString& txid,
                         int confirmations,
                         int blockHeight,
                         int64_t timestamp,
                         int64_t amount,
                         int64_t fee,
                         const QString& address,
                         const QString& label,
                         bool isCoinbase);

    /**
     * Get transaction status description.
     *
     * @param confirmations Number of confirmations
     * @param maturity Coinbase maturity (for coinbase only)
     * @return Status description string
     */
    static QString getStatusDescription(int confirmations, int maturity = 0);

    /**
     * Format date and time.
     *
     * @param timestamp Unix timestamp
     * @return Formatted date/time string
     */
    static QString formatDate(int64_t timestamp);
};

#endif // INTCOIN_QT_TRANSACTIONDESCDIALOG_H
