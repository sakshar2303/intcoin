// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_TRANSACTIONRECORD_H
#define INTCOIN_QT_TRANSACTIONRECORD_H

#include <consensus/amount.h>

#include <QString>
#include <QDateTime>

#include <cstdint>

namespace gui {

/**
 * Transaction status information.
 */
struct TransactionStatus {
    enum Status {
        Confirmed,      // Transaction has sufficient confirmations
        Confirming,     // Transaction has confirmations but not enough
        Unconfirmed,    // Transaction in mempool, no confirmations
        NotAccepted,    // Transaction not accepted (conflict/orphan)
        Abandoned,      // Transaction abandoned by user
        Unknown         // Unknown status
    };

    Status status{Unknown};
    int depth{0};           // Block depth (confirmations)
    int64_t timeStamp{0};   // Timestamp from block or mempool acceptance
    bool inMainChain{false};
    bool isConflicted{false};
    bool isAbandoned{false};

    /**
     * Get a human-readable status string.
     */
    QString GetStatusString() const;

    /**
     * Check if transaction needs more confirmations.
     */
    bool NeedsConfirmations() const;

    /**
     * Check if transaction is finalized.
     */
    bool IsFinal() const;
};

/**
 * Record of a single transaction for GUI display.
 */
class TransactionRecord {
public:
    /**
     * Transaction type for display purposes.
     */
    enum class Type {
        Other,
        Generated,       // Coinbase/mining reward
        SendToAddress,   // Sent to an address
        SendToOther,     // Sent to unknown/other
        RecvWithAddress, // Received to our address
        RecvFromOther,   // Received from unknown
        SendToSelf,      // Sent to ourselves (change consolidation)
        WatchOnlyRecv,   // Received to watch-only address
        WatchOnlySend,   // Sent from watch-only address
    };

    TransactionRecord() = default;
    TransactionRecord(const QString& txid, int64_t time, Type type,
                     const QString& address, CAmount amount)
        : txid(txid), time(time), type(type), address(address), amount(amount) {}

    // Transaction identification
    QString txid;           // Transaction hash
    int outputIndex{0};     // Output index (for multiple outputs)

    // Transaction data
    int64_t time{0};        // Transaction time
    Type type{Type::Other}; // Transaction type
    QString address;        // Primary address involved
    QString label;          // Address label (if known)
    CAmount amount{0};      // Amount (negative = sent)
    CAmount fee{0};         // Fee (for sent transactions)
    bool isWatchOnly{false}; // Involves watch-only address

    // Status
    TransactionStatus status;

    /**
     * Get a unique key for this record.
     */
    QString GetKey() const;

    /**
     * Get display string for transaction type.
     */
    QString GetTypeString() const;

    /**
     * Check if this is a sent transaction.
     */
    bool IsSent() const;

    /**
     * Check if this is a received transaction.
     */
    bool IsReceived() const;

    /**
     * Check if this is a generated (coinbase) transaction.
     */
    bool IsGenerated() const;

    /**
     * Check if this involves a watch-only address.
     */
    bool IsWatchOnly() const { return isWatchOnly; }

    /**
     * Get the net amount (amount - fee for sent).
     */
    CAmount GetNetAmount() const;

    /**
     * Update status based on confirmation count.
     */
    void UpdateStatus(int confirmations, bool inMainChain);

    /**
     * Create a record from a txid and basic info.
     * In a real implementation, this would query the wallet.
     */
    static TransactionRecord CreateFromTxId(const QString& txid);
};

/**
 * Compare transactions by time (most recent first).
 */
inline bool operator<(const TransactionRecord& a, const TransactionRecord& b) {
    return a.time > b.time;
}

} // namespace gui

#endif // INTCOIN_QT_TRANSACTIONRECORD_H
