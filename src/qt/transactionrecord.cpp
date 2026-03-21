// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <qt/transactionrecord.h>
#include <qt/guiconstants.h>

#include <QObject>

namespace gui {

QString TransactionStatus::GetStatusString() const
{
    switch (status) {
    case Confirmed:
        return QObject::tr("Confirmed (%1 confirmations)").arg(depth);
    case Confirming:
        return QObject::tr("Confirming (%1 of %2)")
            .arg(depth).arg(RECOMMENDED_CONFIRMATIONS);
    case Unconfirmed:
        return QObject::tr("Unconfirmed");
    case NotAccepted:
        if (isConflicted) {
            return QObject::tr("Conflicted");
        }
        return QObject::tr("Not accepted");
    case Abandoned:
        return QObject::tr("Abandoned");
    default:
        return QObject::tr("Unknown");
    }
}

bool TransactionStatus::NeedsConfirmations() const
{
    return status == Confirming || status == Unconfirmed;
}

bool TransactionStatus::IsFinal() const
{
    return status == Confirmed || status == Abandoned;
}

QString TransactionRecord::GetKey() const
{
    return QString("%1:%2").arg(txid).arg(outputIndex);
}

QString TransactionRecord::GetTypeString() const
{
    switch (type) {
    case Type::Generated:
        return QObject::tr("Mined");
    case Type::SendToAddress:
        return QObject::tr("Sent to");
    case Type::SendToOther:
        return QObject::tr("Sent");
    case Type::RecvWithAddress:
        return QObject::tr("Received with");
    case Type::RecvFromOther:
        return QObject::tr("Received");
    case Type::SendToSelf:
        return QObject::tr("Payment to yourself");
    case Type::WatchOnlyRecv:
        return QObject::tr("Watch-only received");
    case Type::WatchOnlySend:
        return QObject::tr("Watch-only sent");
    default:
        return QObject::tr("Unknown");
    }
}

bool TransactionRecord::IsSent() const
{
    return type == Type::SendToAddress ||
           type == Type::SendToOther ||
           type == Type::SendToSelf ||
           type == Type::WatchOnlySend;
}

bool TransactionRecord::IsReceived() const
{
    return type == Type::RecvWithAddress ||
           type == Type::RecvFromOther ||
           type == Type::Generated ||
           type == Type::WatchOnlyRecv;
}

bool TransactionRecord::IsGenerated() const
{
    return type == Type::Generated;
}

CAmount TransactionRecord::GetNetAmount() const
{
    if (IsSent()) {
        return amount - fee;
    }
    return amount;
}

void TransactionRecord::UpdateStatus(int confirmations, bool inMainChain)
{
    status.depth = confirmations;
    status.inMainChain = inMainChain;

    if (!inMainChain) {
        status.status = TransactionStatus::NotAccepted;
        status.isConflicted = true;
    } else if (status.isAbandoned) {
        status.status = TransactionStatus::Abandoned;
    } else if (confirmations >= RECOMMENDED_CONFIRMATIONS) {
        status.status = TransactionStatus::Confirmed;
    } else if (confirmations > 0) {
        status.status = TransactionStatus::Confirming;
    } else {
        status.status = TransactionStatus::Unconfirmed;
    }
}

TransactionRecord TransactionRecord::CreateFromTxId(const QString& txid)
{
    TransactionRecord record;
    record.txid = txid;
    record.outputIndex = 0;
    record.time = QDateTime::currentSecsSinceEpoch();
    record.type = Type::Other;
    record.amount = 0;
    record.status.status = TransactionStatus::Unknown;
    return record;
}

} // namespace gui
