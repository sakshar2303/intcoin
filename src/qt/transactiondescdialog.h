// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_TRANSACTIONDESCDIALOG_H
#define INTCOIN_QT_TRANSACTIONDESCDIALOG_H

#include <qt/transactiondesc.h>
#include <qt/unitdisplaytype.h>

#include <QDialog>
#include <QString>

#include <optional>

QT_BEGIN_NAMESPACE
class QClipboard;
class QModelIndex;
class QPushButton;
class QTextBrowser;
QT_END_NAMESPACE

namespace gui {
class INodeInterface;
}

/**
 * Dialog showing comprehensive transaction details.
 *
 * Displays detailed information about a transaction including:
 * - Status and confirmations
 * - Date, time, and block info
 * - All inputs with addresses and amounts
 * - All outputs with addresses, amounts, and ownership
 * - Transaction fee and fee rate
 * - Transaction size (bytes and vbytes)
 * - Net amount from wallet perspective
 * - Raw transaction hex (collapsible)
 *
 * The dialog fetches additional details from the node via RPC
 * to provide a comprehensive view of the transaction.
 */
class TransactionDescDialog : public QDialog
{
    Q_OBJECT

public:
    /**
     * Construct dialog from a transaction table model index.
     *
     * @param index Model index of the transaction
     * @param node Node interface for RPC calls
     * @param unit Display unit for amounts
     * @param parent Parent widget
     */
    explicit TransactionDescDialog(const QModelIndex& index,
                                    gui::INodeInterface* node,
                                    gui::UnitDisplayType unit = gui::UnitDisplayType::INT,
                                    QWidget* parent = nullptr);

    /**
     * Construct dialog from a transaction ID.
     *
     * @param txid Transaction ID
     * @param node Node interface for RPC calls
     * @param unit Display unit for amounts
     * @param parent Parent widget
     */
    explicit TransactionDescDialog(const QString& txid,
                                    gui::INodeInterface* node,
                                    gui::UnitDisplayType unit = gui::UnitDisplayType::INT,
                                    QWidget* parent = nullptr);

    ~TransactionDescDialog();

    /**
     * Get the transaction ID being displayed.
     */
    QString getTxId() const { return m_txid; }

    /**
     * Get the transaction details.
     */
    const std::optional<gui::TransactionDetails>& getDetails() const { return m_details; }

public Q_SLOTS:
    /**
     * Refresh the transaction details from the node.
     */
    void refresh();

    /**
     * Copy the transaction ID to clipboard.
     */
    void copyTxId();

    /**
     * Copy the raw transaction hex to clipboard.
     */
    void copyRawTx();

private Q_SLOTS:
    /**
     * Handle link clicks in the HTML content.
     */
    void onLinkClicked(const QUrl& url);

private:
    void setupUI();
    void loadTransaction(const QString& txid);
    void updateDisplay();

    gui::INodeInterface* m_node{nullptr};
    gui::UnitDisplayType m_unit{gui::UnitDisplayType::INT};
    QString m_txid;
    std::optional<gui::TransactionDetails> m_details;

    QTextBrowser* m_textBrowser{nullptr};
    QPushButton* m_copyTxIdButton{nullptr};
    QPushButton* m_copyRawTxButton{nullptr};
    QPushButton* m_refreshButton{nullptr};
};

#endif // INTCOIN_QT_TRANSACTIONDESCDIALOG_H
